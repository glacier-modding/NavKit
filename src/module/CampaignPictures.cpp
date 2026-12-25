#include "../../include/NavKit/module/CampaignPictures.h"

#include <GL/glew.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/render/Model.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/SceneLighting.h"

namespace {
    constexpr float EYE_HEIGHT = 1.7f; // metres
    constexpr float HIGH_EYE = 5.0f;
    constexpr float BEHIND_47 = 3.0f;
    constexpr float NEAR_PLANE = 0.1f;
    constexpr float FAR_PLANE = 3000.0f;
    constexpr int DIRECTIONS = 8;
    constexpr int NAVMESH_PLACES = 16;
    constexpr size_t SCENERY_VIEWS = 10;
    // The views are tried out in this size.
    constexpr int SMALL_WIDTH = 120;
    constexpr int SMALL_HEIGHT = 78;

    // As the renderer has it: in its coordinates, with y up.
    struct RenderView {
        glm::vec3 eye{0.0f};
        glm::vec3 target{0.0f, 0.0f, -1.0f};
        float score = std::numeric_limits<float>::lowest();
    };

    struct Image {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels; // RGB, from the bottom row
        std::vector<float> distances; // in metres along the view, FAR_PLANE where there is nothing
    };

    // A framebuffer of its own, so that neither the window nor what covers it is in the pictures.
    class Canvas {
    public:
        Canvas(const int width, const int height) : width(width), height(height) {
            glGenFramebuffers(1, &framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glGenRenderbuffers(2, buffers.data());
            glBindRenderbuffer(GL_RENDERBUFFER, buffers[0]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffers[0]);
            glBindRenderbuffer(GL_RENDERBUFFER, buffers[1]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
            isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        }

        Canvas(const Canvas&) = delete;
        Canvas& operator=(const Canvas&) = delete;

        ~Canvas() {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteRenderbuffers(2, buffers.data());
            glDeleteFramebuffers(1, &framebuffer);
        }

        void use() const {
            if (!isComplete) {
                throw std::runtime_error("the graphics driver has no framebuffer of that size");
            }
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glViewport(0, 0, width, height);
        }

        const int width;
        const int height;

    private:
        GLuint framebuffer = 0;
        std::array<GLuint, 2> buffers{};
        bool isComplete = false;
    };

    class PictureRenderer {
    public:
        explicit PictureRenderer(const Model& model) : model(model), lights(Scene::getInstance().lights) {
            shader.loadShaders(FileUtil::getApplicationResourcePath("vertex.glsl").string().c_str(),
                FileUtil::getApplicationResourcePath("fragment.glsl").string().c_str());
            GLint isLinked = GL_FALSE;
            glGetProgramiv(shader.ID, GL_LINK_STATUS, &isLinked);
            if (isLinked == GL_FALSE || glGetUniformLocation(shader.ID, "projection") < 0) {
                throw std::runtime_error("NavKit's shaders could not be loaded");
            }
            ShadowMaps::initShader(shader);
            const bool isDay = std::ranges::any_of(lights, [](const Json::Light& light) {
                return light.lightType == "LT_DIRECTIONAL" && light.visible && light.power > 0.0f;
            });
            sky = isDay || lights.empty() ? glm::vec3(0.62f, 0.72f, 0.82f) : glm::vec3(0.07f, 0.09f, 0.14f);
            // A mesh without a texture is a plain grey.
            glGenTextures(1, &plainTexture);
            glBindTexture(GL_TEXTURE_2D, plainTexture);
            constexpr std::array<uint8_t, 4> grey{150, 150, 150, 255};
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, grey.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        }

        PictureRenderer(const PictureRenderer&) = delete;
        PictureRenderer& operator=(const PictureRenderer&) = delete;

        ~PictureRenderer() {
            glDeleteTextures(1, &plainTexture);
            glDeleteProgram(shader.ID);
            glUseProgram(0);
        }

        /// @p gain is how many times as bright as Rendered view the picture is.
        Image render(const RenderView& view, const Canvas& canvas, const bool withShadows, const bool withDistances,
            const float gain = 4.0f) {
            canvas.use();
            const glm::mat4 projection = glm::perspective(glm::radians(CampaignPictures::FIELD_OF_VIEW),
                static_cast<float>(canvas.width) / static_cast<float>(canvas.height), NEAR_PLANE, FAR_PLANE);
            const glm::mat4 camera = glm::lookAt(view.eye, view.target, glm::vec3(0.0f, 1.0f, 0.0f));
            glClearColor(sky.r, sky.g, sky.b, 1.0f);
            glDepthMask(GL_TRUE);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glDisable(GL_CULL_FACE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glFrontFace(GL_CW);

            shader.use();
            for (const char* off : {"useFlatColor", "useVertexColor", "useTexture", "useUiTexture", "useAlphaTexture",
                     "useFog", "isGlass"}) {
                shader.setBool(off, false);
            }
            const std::set<std::string> backdrops = SceneMesh::backdropPrims();
            const SceneLighting::ShaderLights lit = SceneLighting::select(lights, view.eye);
            Renderer::setLights(shader, lit, gain * SceneLighting::exposureFor(SceneLighting::lightAt(lit, view.eye)));
            if (withShadows && lit.size() > 0) {
                shadowMaps().update(shader, lit, view.eye, model, backdrops);
            } else {
                ShadowMaps::disable(shader, lit.size());
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, plainTexture);
            shader.setInt("tileTexture", 0);
            shader.setMat4("projection", projection);
            shader.setMat4("view", camera);
            shader.setMat4("model", glm::mat4(1.0f));
            shader.setMat3("normalMatrix", glm::mat3(1.0f));
            shader.setVec4("flatColor", glm::vec4(1.0f));
            model.draw(shader, projection * camera, backdrops);

            Image image{canvas.width, canvas.height, {}, {}};
            const size_t count = static_cast<size_t>(canvas.width) * static_cast<size_t>(canvas.height);
            image.pixels.resize(count * 3);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, canvas.width, canvas.height, GL_RGB, GL_UNSIGNED_BYTE, image.pixels.data());
            if (withDistances) {
                image.distances.resize(count);
                glReadPixels(0, 0, canvas.width, canvas.height, GL_DEPTH_COMPONENT, GL_FLOAT, image.distances.data());
                for (float& distance : image.distances) {
                    distance = distance >= 1.0f ? FAR_PLANE
                                                : 2.0f * NEAR_PLANE * FAR_PLANE /
                            (FAR_PLANE + NEAR_PLANE - (2.0f * distance - 1.0f) * (FAR_PLANE - NEAR_PLANE));
                }
            }
            return image;
        }

    private:
        // The maps take a lot of memory, so there is one set, which later exports use too.
        static ShadowMaps& shadowMaps() {
            static ShadowMaps maps;
            return maps;
        }

        const Model& model;
        const std::vector<Json::Light>& lights;
        Shader shader;
        glm::vec3 sky{0.0f};
        GLuint plainTexture = 0;
    };

    float lightOf(const Image& image, const size_t pixel) {
        return (0.3f * static_cast<float>(image.pixels[pixel * 3]) +
                   0.59f * static_cast<float>(image.pixels[pixel * 3 + 1]) +
                   0.11f * static_cast<float>(image.pixels[pixel * 3 + 2])) /
            255.0f;
    }

    // How much there is to see in a view: things at some distance, in many shades, rather than a wall in front of the
    // camera, the dark, or nothing but sky.
    float scoreOf(const Image& image) {
        const auto count = static_cast<float>(image.distances.size());
        float closeBy = 0.0f;
        float nothing = 0.0f;
        float depth = 0.0f;
        float sum = 0.0f;
        float squares = 0.0f;
        for (size_t index = 0; index < image.distances.size(); ++index) {
            const float distance = image.distances[index];
            closeBy += distance < 2.5f ? 1.0f : 0.0f;
            nothing += distance >= FAR_PLANE ? 1.0f : 0.0f;
            depth += std::log(std::clamp(distance, 1.0f, 60.0f)) / std::log(60.0f);
            const float light = lightOf(image, index);
            sum += light;
            squares += light * light;
        }
        const float mean = sum / count;
        const float contrast = std::sqrt(std::max(0.0f, squares / count - mean * mean));
        return 3.0f * contrast + depth / count - 2.0f * closeBy / count -
            1.5f * std::max(0.0f, nothing / count - 0.3f) - 2.0f * std::max(0.0f, 0.3f - mean) -
            2.0f * std::max(0.0f, mean - 0.75f);
    }

    glm::vec3 directionOf(const float yaw, const float pitch) {
        return {std::cos(yaw) * std::cos(pitch), std::sin(pitch), std::sin(yaw) * std::cos(pitch)};
    }

    // The views around @p place, a point on the ground, from @p height above it and @p behind it, such as behind 47,
    // who stands where he starts.
    std::vector<RenderView> viewsFrom(PictureRenderer& renderer, const Canvas& canvas, const glm::vec3& place,
        const float height, const float behind = 0.0f) {
        std::vector<RenderView> views;
        for (int index = 0; index < DIRECTIONS; ++index) {
            const float yaw = glm::radians(360.0f) * static_cast<float>(index) / DIRECTIONS;
            RenderView view;
            view.eye = place + glm::vec3(0.0f, height, 0.0f) - directionOf(yaw, 0.0f) * behind;
            view.target = view.eye + directionOf(yaw, glm::radians(height > EYE_HEIGHT ? -15.0f : -3.0f));
            view.score = scoreOf(renderer.render(view, canvas, false, true));
            views.push_back(view);
        }
        return views;
    }

    RenderView best(const std::vector<RenderView>& views) {
        return *std::ranges::max_element(views, {}, &RenderView::score);
    }

    // The view of someone who stands at @p place, all of them, from where nothing is in between.
    RenderView portrait(
        PictureRenderer& renderer, const Canvas& canvas, const glm::vec3& place, const glm::vec3& front) {
        const glm::vec3 chest = place + glm::vec3(0.0f, 1.15f, 0.0f);
        std::vector<RenderView> views;
        for (const float away : {2.6f, 1.8f}) {
            for (int index = 0; index < DIRECTIONS * 2; ++index) {
                const float yaw = glm::radians(180.0f) * static_cast<float>(index) / DIRECTIONS;
                RenderView view;
                view.target = chest;
                view.eye = chest + directionOf(yaw, glm::radians(8.0f)) * away;
                const Image image = renderer.render(view, canvas, false, true);
                const size_t middle = static_cast<size_t>(canvas.height / 2) * canvas.width + canvas.width / 2;
                const float distance = image.distances[middle];
                // The chest is in the middle of the picture when it is seen.
                view.score = (std::abs(distance - away) < 0.6f ? 5.0f : 0.0f) + scoreOf(image) +
                    3.0f * glm::dot(directionOf(yaw, 0.0f), front);
                views.push_back(view);
            }
        }
        return best(views);
    }

    CampaignPictures::View inGame(const RenderView& view, const std::string& actor = {}) {
        const auto toGame = [](const glm::vec3& point) { return Json::Vec3{point.x, -point.z, point.y}; };
        return {toGame(view.eye), toGame(view.target), actor};
    }

    // The middle of @p screenshot in the shape of @p width by @p height, resized to that. Each pixel is the mean of
    // what it covers.
    std::vector<uint8_t> cropped(const CampaignPictures::Screenshot& screenshot, const int width, const int height) {
        const double scale =
            std::min(static_cast<double>(screenshot.width) / width, static_cast<double>(screenshot.height) / height);
        const double left = (screenshot.width - width * scale) / 2.0;
        const double top = (screenshot.height - height * scale) / 2.0;
        const auto span = [scale](const double start, const int index, const int size) {
            const int first = std::clamp(static_cast<int>(start + index * scale), 0, size - 1);
            const int last = std::clamp(static_cast<int>(std::ceil(start + (index + 1) * scale)), first + 1, size);
            return std::pair(first, last);
        };
        std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 3);
        for (int y = 0; y < height; ++y) {
            const auto [firstRow, lastRow] = span(top, y, screenshot.height);
            for (int x = 0; x < width; ++x) {
                const auto [firstColumn, lastColumn] = span(left, x, screenshot.width);
                std::array<int, 3> sums{};
                for (int row = firstRow; row < lastRow; ++row) {
                    for (int column = firstColumn; column < lastColumn; ++column) {
                        const size_t at = (static_cast<size_t>(row) * screenshot.width + column) * 3;
                        for (size_t channel = 0; channel < 3; ++channel) {
                            sums[channel] += screenshot.pixels[at + channel];
                        }
                    }
                }
                const int count = (lastRow - firstRow) * (lastColumn - firstColumn);
                for (size_t channel = 0; channel < 3; ++channel) {
                    pixels[(static_cast<size_t>(y) * width + x) * 3 + channel] =
                        static_cast<uint8_t>((sums[channel] + count / 2) / count);
                }
            }
        }
        return pixels;
    }

    // How much there is to see in a screenshot: many shades and edges, rather than the dark or one plain wall.
    float scoreOf(const CampaignPictures::Screenshot& screenshot) {
        constexpr int width = 96;
        constexpr int height = 64;
        const std::vector<uint8_t> small = cropped(screenshot, width, height);
        const auto lightAt = [&small](const int x, const int y) {
            const size_t at = (static_cast<size_t>(y) * width + x) * 3;
            return (0.3f * small[at] + 0.59f * small[at + 1] + 0.11f * small[at + 2]) / 255.0f;
        };
        float sum = 0.0f;
        float squares = 0.0f;
        float edges = 0.0f;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const float light = lightAt(x, y);
                sum += light;
                squares += light * light;
                edges += (x > 0 ? std::abs(light - lightAt(x - 1, y)) : 0.0f) +
                    (y > 0 ? std::abs(light - lightAt(x, y - 1)) : 0.0f);
            }
        }
        constexpr float count = width * height;
        const float mean = sum / count;
        const float contrast = std::sqrt(std::max(0.0f, squares / count - mean * mean));
        return 2.0f * contrast + 3.0f * edges / count - 3.0f * std::max(0.0f, 0.2f - mean) -
            2.0f * std::max(0.0f, mean - 0.75f);
    }

    void writeJpeg(
        const std::filesystem::path& file, const std::vector<uint8_t>& pixels, const int width, const int height) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const auto write = [](void* context, void* data, const int size) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), size);
        };
        if (stbi_write_jpg_to_func(write, &out, width, height, 3, pixels.data(), 90) == 0 || !out) {
            throw std::runtime_error("could not write '" + file.string() + "'");
        }
    }

    // Builds the scene mesh of the loaded Hitman: Absolution scene, with its textures, in @p work.
    std::filesystem::path buildAbsolutionGlb(
        const std::filesystem::path& work, const CampaignPictures::RunBlender& runBlender) {
        const Scene& scene = Scene::getInstance();
        std::set<std::string> prims;
        for (const Json::Mesh& mesh : scene.meshes) {
            if (mesh.isVisible && SceneMesh::hasPrim(mesh)) {
                prims.insert(mesh.primHash);
            }
        }
        std::filesystem::remove_all(work);
        std::filesystem::create_directories(work);
        Logger::log(NK_INFO, "Building the scene mesh of the campaign's pictures, with its textures...");
        AbsolutionPrim::extract(
            std::filesystem::u8path(NavKitSettings::getInstance().absolutionFolder), prims, work / "prim", true);
        const std::filesystem::path sceneFile = work / "scene.nav.json";
        std::ostringstream json;
        if (!scene.saveScene(sceneFile.string()) || !(json << std::ifstream(sceneFile, std::ios::binary).rdbuf())) {
            throw std::runtime_error("the scene could not be written");
        }
        // Glacier2Glb leaves out what has no collision, such as the people.
        std::string text = json.str();
        const std::string without = R"("hasCollision":false)";
        for (size_t at = text.find(without); at != std::string::npos; at = text.find(without, at)) {
            text.replace(at, without.size(), R"("hasCollision":true)");
        }
        std::ofstream(sceneFile, std::ios::binary | std::ios::trunc) << text;
        const std::filesystem::path glb = work / "scene.glb";
        // Absolution's PRIM GLBs carry their own textures, so Glacier2Glb doesn't apply any.
        if (!runBlender(
                {"-b", "--factory-startup", "-P", FileUtil::getApplicationResourcePath("Glacier2Glb.py").string(), "--",
                    sceneFile.string(), glb.string(), "PRIM", "10000000", "copy", "false", "false"},
                work / "build-glb.log") ||
            !std::filesystem::exists(glb)) {
            throw std::runtime_error("the scene mesh could not be built");
        }
        return glb;
    }

    // The PRIMs that only add light, that are in the scene only as helpers, or that are 47.
    std::set<std::string> hiddenPrims(const GlacierCampaign::Campaign& campaign) {
        std::set<std::string> helpers;
        std::set<std::string> seen;
        for (const Json::Mesh& mesh : Scene::getInstance().meshes) {
            const std::string& name = mesh.entity.name;
            // The pictures are of the place that 47 comes to.
            const bool isHitman = name.starts_with("Hitman_") || name.starts_with("HITMAN_");
            (isHitman || GlacierBrick::isHelperMesh(name) ? helpers : seen).insert(mesh.primHash);
        }
        std::set<std::string> hidden = campaign.hiddenPrims;
        std::ranges::set_difference(helpers, seen, std::inserter(hidden, hidden.end()));
        return hidden;
    }

    // Points on the ground to look around from.
    std::vector<glm::vec3> placesOf(const GlacierCampaign::Campaign& campaign) {
        std::vector<glm::vec3> places{SceneLighting::toRender(campaign.start.pos)};
        for (const GlacierBrick::Npc& target : campaign.targets) {
            places.push_back(SceneLighting::toRender(target.transform.t));
        }
        if (const Navp& navp = Navp::getInstance(); navp.navMesh != nullptr) {
            // Larger areas are more in the open.
            std::vector<std::pair<float, glm::vec3>> grounds;
            for (const auto& section : navp.navMesh->m_aSections) {
                for (const auto& graph : section.m_aNavGraphs) {
                    for (const auto& area : graph.m_areas) {
                        if (area.m_edges.empty()) {
                            continue;
                        }
                        glm::vec3 low(std::numeric_limits<float>::max());
                        glm::vec3 high(std::numeric_limits<float>::lowest());
                        glm::vec3 centre(0.0f);
                        for (const auto* edge : area.m_edges) {
                            const glm::vec3 point(edge->m_pos.X, edge->m_pos.Y, edge->m_pos.Z);
                            low = glm::min(low, point);
                            high = glm::max(high, point);
                            centre += point / static_cast<float>(area.m_edges.size());
                        }
                        grounds.emplace_back((high.x - low.x) * (high.y - low.y),
                            SceneLighting::toRender({centre.x, centre.y, centre.z}));
                    }
                }
            }
            std::ranges::sort(grounds, std::greater{}, [](const auto& ground) { return ground.first; });
            for (const auto& [size, centre] : grounds) {
                if (places.size() > NAVMESH_PLACES + campaign.targets.size()) {
                    break;
                }
                if (std::ranges::none_of(
                        places, [&](const glm::vec3& place) { return glm::distance(place, centre) < 8.0f; })) {
                    places.push_back(centre);
                }
            }
        }
        return places;
    }

    CampaignPictures::Views viewsOf(const GlacierCampaign::Campaign& campaign, const Model& model) {
        PictureRenderer renderer(model);
        const Canvas small(SMALL_WIDTH, SMALL_HEIGHT);
        const std::vector<glm::vec3> places = placesOf(campaign);
        std::vector<RenderView> views;
        for (const glm::vec3& place : places) {
            for (const float height : {EYE_HEIGHT, HIGH_EYE}) {
                const std::vector<RenderView> around =
                    viewsFrom(renderer, small, place, height, place == places.front() ? BEHIND_47 : 0.0f);
                views.insert(views.end(), around.begin(), around.end());
            }
        }
        std::ranges::sort(views, std::greater{}, &RenderView::score);
        if (std::ranges::all_of(renderer.render(views.front(), small, false, true).distances,
                [](const float distance) { return distance >= FAR_PLANE; })) {
            throw std::runtime_error("there is nothing to see where 47 starts or on the navmesh");
        }
        // The best ones that each show something else.
        std::vector<RenderView> chosen;
        for (const RenderView& view : views) {
            if (std::ranges::none_of(chosen, [&view](const RenderView& other) {
                    return glm::distance(view.eye, other.eye) < 10.0f &&
                        glm::dot(view.target - view.eye, other.target - other.eye) > 0.5f;
                })) {
                chosen.push_back(view);
            }
        }
        CampaignPictures::Views result;
        for (const RenderView& view : chosen) {
            if (result.scenery.size() == SCENERY_VIEWS) {
                break;
            }
            result.scenery.push_back(inGame(view));
        }
        result.entrance = inGame(best(viewsFrom(renderer, small, places.front(), EYE_HEIGHT, BEHIND_47)));
        for (size_t index = 0; index < campaign.targets.size(); ++index) {
            const GlacierBrick::Npc& target = campaign.targets[index];
            // People face along their negative Y axis.
            result.targets.push_back(
                inGame(portrait(renderer, small, places[1 + index], -SceneLighting::toRender(target.transform.y)),
                    target.actorName));
        }
        return result;
    }
} // namespace

CampaignPictures::Views CampaignPictures::chooseViews(const GlacierCampaign::Campaign& campaign,
    const std::filesystem::path& workDirectory, const OnRenderThread& onRenderThread, const RunBlender& runBlender) {
    const SceneMesh& sceneMesh = SceneMesh::getInstance();
    const bool isLoaded = sceneMesh.state.loaded && !sceneMesh.model.meshes.empty();
    Model built;
    const Model* model = &sceneMesh.model;
    std::filesystem::path glb;
    if (Scene::getInstance().game == Scene::GAME_HMA) {
        glb = buildAbsolutionGlb(workDirectory, runBlender);
        built.loadModelData(glb.string());
        std::erase_if(built.meshes,
            [hidden = hiddenPrims(campaign)](const Mesh& mesh) { return hidden.contains(mesh.primHash); });
        model = &built;
    } else if (!isLoaded) {
        throw std::runtime_error("no scene mesh is loaded; build the GLB from the scene's PRIMs, with textures, and "
                                 "export the mod again");
    }
    Views views;
    onRenderThread([&] {
        if (model == &built) {
            built.initGl();
        }
        std::exception_ptr error;
        try {
            views = viewsOf(campaign, *model);
        } catch (...) {
            error = std::current_exception();
        }
        if (model == &built) {
            built.cleanup();
        }
        if (error) {
            std::rethrow_exception(error);
        }
    });
    views.glb = glb;
    return views;
}

std::set<std::string> CampaignPictures::take(const GlacierCampaign::Campaign& campaign, const Views& views,
    const std::filesystem::path& folder, const TakeScreenshot& takeScreenshot) {
    std::string problem = "there is nothing to take pictures of";
    const auto tryToTake = [&](const View& view) -> std::optional<Screenshot> {
        try {
            Screenshot screenshot = takeScreenshot(view);
            if (screenshot.width > 0 && screenshot.height > 0 &&
                screenshot.pixels.size() == static_cast<size_t>(screenshot.width) * screenshot.height * 3) {
                return screenshot;
            }
            problem = "the game's window shows nothing";
        } catch (const std::exception& error) {
            problem = error.what();
        }
        return std::nullopt;
    };
    std::vector<std::pair<float, Screenshot>> scenery;
    for (const View& view : views.scenery) {
        if (std::optional<Screenshot> screenshot = tryToTake(view)) {
            const float score = scoreOf(*screenshot);
            scenery.emplace_back(score, std::move(*screenshot));
        }
    }
    // The views come with the best first, by how deep they are too, which a screenshot doesn't tell. Those that the
    // game shows little in go last.
    float most = 0.0f;
    for (const auto& [score, screenshot] : scenery) {
        most = std::max(most, score);
    }
    std::ranges::stable_partition(scenery, [most](const auto& picture) { return picture.first >= most * 0.5f; });
    std::set<std::string> written;
    size_t next = 0;
    std::filesystem::create_directories(folder);
    for (const GlacierCampaign::Picture& picture : GlacierCampaign::pictures(campaign.targets.size())) {
        std::optional<Screenshot> own;
        if (picture.name == GlacierCampaign::ENTRANCE_PICTURE) {
            own = tryToTake(views.entrance);
        } else if (picture.name.starts_with("target_")) {
            if (const size_t index = std::stoul(picture.name.substr(7)) - 1; index < views.targets.size()) {
                own = tryToTake(views.targets[index]);
            }
            if (!own) {
                continue; // The place is no picture of a person.
            }
        }
        if (!own && scenery.empty()) {
            continue;
        }
        const Screenshot& screenshot = own ? *own : scenery[next++ % scenery.size()].second;
        writeJpeg(folder / (picture.name + ".jpg"), cropped(screenshot, picture.width, picture.height), picture.width,
            picture.height);
        written.insert(picture.name);
    }
    if (written.empty()) {
        throw std::runtime_error(problem);
    }
    return written;
}
