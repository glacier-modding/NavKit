#include "../../include/NavKit/util/FirstLightMaterials.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>

#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/util/GlacierBrick.h"
#include "../../include/NavKit/util/HitmanResources.h"
#include "../../include/NavKit/util/Threading.h"

namespace {
    using GlacierMaterial::Blend;
    using GlacierMaterial::Material;
    using GlacierMaterial::Surface;
    using GlacierTexture::Format;
    using GlacierTexture::Image;
    using GlacierTexture::Texture;

    // The widest and highest image that NavKit carries over.
    constexpr uint16_t MAX_SIDE = 1024;
    constexpr uint16_t SCENE_MAX_SIDE = 512; // in the scene mesh, which the viewer holds whole

    constexpr uint32_t SCENE_TILE_SIDE = 1024; // the pixels to a side of a tile of the ground

    // navkit-rpkg-lib converts TEXTs to TGA. It writes a resource as it is when it is asked for a type it doesn't know,
    // and names the file so.
    constexpr const char* RAW_TEXT = "RAWT";

    std::vector<uint8_t> readFile(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            throw std::runtime_error(path.filename().string() + " is not in the game's files");
        }
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    // A surface that isn't metal reflects 4% of the light, in white, at a specular of 0.5.
    constexpr float specularReflectance = 0.08f;

    uint8_t byteOf(const float value) {
        return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
    }

    // The value of a texture, at half pixels when it is smaller than the other one it is used with.
    std::array<float, 4> sample(const Image& image, const float u, const float v) {
        const float x = u * static_cast<float>(image.width) - 0.5f;
        const float y = v * static_cast<float>(image.height) - 0.5f;
        const float left = std::floor(x);
        const float top = std::floor(y);
        const auto wrap = [](const float at, const uint32_t size) {
            const auto wrapped = static_cast<int64_t>(at) % static_cast<int64_t>(size);
            return static_cast<size_t>(wrapped < 0 ? wrapped + size : wrapped);
        };
        const std::array<size_t, 2> xs{wrap(left, image.width), wrap(left + 1, image.width)};
        const std::array<size_t, 2> ys{wrap(top, image.height), wrap(top + 1, image.height)};
        std::array<float, 4> value{};
        for (size_t row = 0; row < 2; ++row) {
            for (size_t column = 0; column < 2; ++column) {
                const float weight = (column == 0 ? 1 - (x - left) : x - left) * (row == 0 ? 1 - (y - top) : y - top);
                const uint8_t* pixel = &image.rgba[(ys[row] * image.width + xs[column]) * 4];
                for (size_t channel = 0; channel < 4; ++channel) {
                    value[channel] += weight * static_cast<float>(pixel[channel]) / 255.0f;
                }
            }
        }
        return value;
    }

    // The color of a texture as a whole.
    std::array<float, 4> average(const Image& image) {
        std::array<float, 4> sum{};
        for (size_t at = 0; at < image.rgba.size(); ++at) {
            sum[at % 4] += static_cast<float>(image.rgba[at]) / 255.0f;
        }
        for (float& channel : sum) {
            channel /= static_cast<float>(image.width) * static_cast<float>(image.height);
        }
        return sum;
    }

    // The image of @p texture, which repeats by @p transform, whose pixels are as large as the @p side ones that it is
    // painted on.
    Image repeatedImage(const Texture& texture, const std::array<float, 8>& transform, const uint32_t side) {
        const float repeats = std::max(std::hypot(transform[0], transform[4]), std::hypot(transform[1], transform[5]));
        const float texels =
            repeats * static_cast<float>(std::max(texture.width, texture.height)) / static_cast<float>(side);
        const auto mip = static_cast<size_t>(std::round(std::log2(std::max(texels, 1.0f))));
        return GlacierTexture::decode(texture, std::min(mip, texture.mips.size() - 1));
    }

    // What to make of a texture or two.
    struct Recipe {
        enum class Kind {
            Same, // the texture as it is
            Opaque, // a texture without its alpha
            WithAlpha, // a texture whose brightness is its alpha when it has none
            MetalDiffuse, // a base color without what is metal
            MetalSpecular, // the specular color and gloss of a base color and a specular, roughness and metallic
            MarbleDiffuse, // the color of a statue's marble
            MarbleSpecular, // its specular color and gloss
            VehicleDiffuse, // the color of a vehicle's paint
            VehicleSpecular, // its specular color and gloss
            InteriorDiffuse, // the color of the inside of a vehicle
            InteriorSpecular, // its specular color and gloss
        };
        Kind kind = Kind::Same;
        std::string first;
        std::string second;
        // What to paint, whose material is first
        std::optional<GlacierMaterial::Marble> marble = std::nullopt;
        std::optional<GlacierMaterial::VehiclePaint> vehicle = std::nullopt;
        std::optional<GlacierMaterial::VehicleInterior> interior = std::nullopt;

        [[nodiscard]] std::string name() const {
            switch (kind) {
            case Kind::Opaque:
                return first + "_opaque";
            case Kind::WithAlpha:
                return first + "_alpha";
            case Kind::MetalDiffuse:
                return first + "_" + second + "_diffuse";
            case Kind::MetalSpecular:
                return first + "_" + second + "_specular";
            case Kind::MarbleDiffuse:
                return first + "_marble_diffuse";
            case Kind::MarbleSpecular:
                return first + "_marble_specular";
            case Kind::VehicleDiffuse:
                return first + "_vehicle_diffuse";
            case Kind::VehicleSpecular:
                return first + "_vehicle_specular";
            case Kind::InteriorDiffuse:
                return first + "_interior_diffuse";
            case Kind::InteriorSpecular:
                return first + "_interior_specular";
            default:
                return first;
            }
        }
        [[nodiscard]] bool empty() const {
            return first.empty();
        }
    };

    struct Recipes {
        Recipe diffuse;
        Recipe normal;
        Recipe specular;
        Recipe emissive;
    };

    // How @p hash, a material that looks like @p surface, is textured.
    Recipes recipesOf(const std::string& hash, const Surface& surface, const bool forScene) {
        using Kind = Recipe::Kind;
        Recipes recipes;
        recipes.normal.first = surface.normal;
        if (surface.marble) {
            recipes.diffuse = {Kind::MarbleDiffuse, hash, "", surface.marble};
            recipes.specular = {Kind::MarbleSpecular, hash, "", surface.marble};
            return recipes;
        }
        if (surface.vehiclePaint) {
            recipes.diffuse = {Kind::VehicleDiffuse, hash, "", std::nullopt, surface.vehiclePaint};
            recipes.specular = {Kind::VehicleSpecular, hash, "", std::nullopt, surface.vehiclePaint};
            return recipes;
        }
        if (surface.vehicleInterior) {
            recipes.diffuse = {Kind::InteriorDiffuse, hash, "", std::nullopt, std::nullopt, surface.vehicleInterior};
            recipes.specular = {Kind::InteriorSpecular, hash, "", std::nullopt, std::nullopt, surface.vehicleInterior};
            return recipes;
        }
        recipes.diffuse.first = surface.diffuse;
        // Blender and the viewer cut out by the alpha of any texture, and don't blend.
        if (surface.blend == Blend::Additive || (forScene && surface.blend == Blend::Translucent)) {
            recipes.diffuse.kind = Kind::WithAlpha;
        } else if (forScene && surface.blend == Blend::None && !surface.cutsOut) {
            recipes.diffuse.kind = Kind::Opaque;
        }
        if (!forScene) {
            recipes.emissive.first = surface.emissive;
        }
        if (!surface.isMetallic) {
            recipes.specular.first = surface.specular;
        } else if (!surface.specular.empty()) {
            recipes.specular = {Kind::MetalSpecular, surface.diffuse, surface.specular};
            // Blender and the viewer show a metal best in its own color.
            if (!forScene && surface.blend != Blend::Additive) {
                recipes.diffuse = {Kind::MetalDiffuse, surface.diffuse, surface.specular};
            }
        }
        return recipes;
    }

    struct Cooked {
        Texture texture; // when it is the game's own
        Image image; // when NavKit made it
        Format format = Format::BC1;
    };

    Cooked cookMarble(const Recipe& recipe, const FirstLightMaterials::Textures& textures, const uint16_t maxSide) {
        const GlacierMaterial::Marble& marble = *recipe.marble;
        const std::array<float, 8>& transform = marble.transform;
        const Image mask = GlacierTexture::decode(textures.load(marble.mask, maxSide));
        // As detailed as the veins allow, which are finer than the mask.
        const uint32_t scale = std::max(1u, maxSide / std::max(mask.width, mask.height));
        Image out{mask.width * scale, mask.height * scale, {}};
        out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4);
        const auto load = [&](const std::string& hash) {
            return repeatedImage(
                textures.load(hash, std::numeric_limits<uint16_t>::max()), transform, std::max(out.width, out.height));
        };
        const Image veins = load(marble.veins);
        const Image roughness = load(marble.roughness);
        for (uint32_t y = 0; y < out.height; ++y) {
            for (uint32_t x = 0; x < out.width; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(out.width);
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(out.height);
                const float repeatedU = u * transform[0] + v * transform[1] + transform[2];
                const float repeatedV = u * transform[4] + v * transform[5] + transform[6];
                const GlacierMaterial::Marble::Look look = marble.at(
                    sample(veins, repeatedU, repeatedV), sample(mask, u, v), sample(roughness, repeatedU, repeatedV));
                uint8_t* pixel = &out.rgba[(static_cast<size_t>(y) * out.width + x) * 4];
                const bool isDiffuse = recipe.kind == Recipe::Kind::MarbleDiffuse;
                for (size_t channel = 0; channel < 3; ++channel) {
                    pixel[channel] = byteOf(
                        GlacierTexture::toSrgb(isDiffuse ? look.color[channel] : specularReflectance * look.specular));
                }
                pixel[3] = isDiffuse ? 255 : byteOf(1 - look.roughness);
            }
        }
        return {{}, std::move(out), recipe.kind == Recipe::Kind::MarbleDiffuse ? Format::BC1 : Format::BC3};
    }

    Cooked cookVehicle(const Recipe& recipe, const FirstLightMaterials::Textures& textures, const uint16_t maxSide) {
        using GlacierMaterial::VehiclePaint;
        const VehiclePaint& paint = *recipe.vehicle;
        const Image parts = GlacierTexture::decode(textures.load(paint.parts, maxSide));
        const Image wear = GlacierTexture::decode(textures.load(paint.wear, maxSide));
        Image out{std::max(parts.width, wear.width), std::max(parts.height, wear.height), {}};
        out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4);
        const Image black{1, 1, {0, 0, 0, 0}};
        const Image livery =
            paint.livery.empty() ? black : GlacierTexture::decode(textures.load(paint.livery, maxSide));
        const auto loadWhole = [&](const std::string& hash) {
            return textures.load(hash, std::numeric_limits<uint16_t>::max());
        };
        // What is projected on the vehicle from its sides has no place on its texture, so it is there evenly.
        const auto evenly = [&](const std::string& hash) {
            if (hash.empty()) {
                return std::array<float, 4>{};
            }
            const Texture texture = loadWhole(hash);
            return average(GlacierTexture::decode(texture, texture.mips.size() - 1));
        };
        const bool isCar = paint.kind == VehiclePaint::Kind::Car;
        const std::array<float, 8>& transform = paint.dirtTransform;
        const Image dirt = isCar && !paint.dirt.empty()
            ? repeatedImage(loadWhole(paint.dirt), transform, std::max(out.width, out.height))
            : black;
        const std::array<float, 4> evenDirt = isCar ? std::array<float, 4>{} : evenly(paint.dirt);
        const std::array<float, 4> evenSmudges = isCar ? std::array<float, 4>{} : evenly(paint.smudges);
        const bool isDiffuse = recipe.kind == Recipe::Kind::VehicleDiffuse;
        for (uint32_t y = 0; y < out.height; ++y) {
            for (uint32_t x = 0; x < out.width; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(out.width);
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(out.height);
                const std::array<float, 4> dirtTexel = isCar
                    ? sample(dirt, u * transform[0] + v * transform[1] + transform[2],
                          u * transform[4] + v * transform[5] + transform[6])
                    : evenDirt;
                const VehiclePaint::Look look =
                    paint.at(sample(wear, u, v), sample(parts, u, v), sample(livery, u, v), dirtTexel, evenSmudges);
                uint8_t* pixel = &out.rgba[(static_cast<size_t>(y) * out.width + x) * 4];
                for (size_t channel = 0; channel < 3; ++channel) {
                    pixel[channel] =
                        byteOf(GlacierTexture::toSrgb(isDiffuse ? look.color[channel] : look.specular[channel]));
                }
                pixel[3] = isDiffuse ? 255 : byteOf(look.gloss);
            }
        }
        return {{}, std::move(out), isDiffuse ? Format::BC1 : Format::BC3};
    }

    Cooked cookInterior(const Recipe& recipe, const FirstLightMaterials::Textures& textures, const uint16_t maxSide) {
        const GlacierMaterial::VehicleInterior& interior = *recipe.interior;
        if (recipe.kind == Recipe::Kind::InteriorDiffuse) {
            constexpr uint32_t side = 4; // the smallest that is stored
            Image flat{side, side, {}};
            for (size_t pixel = 0; pixel < static_cast<size_t>(side) * side; ++pixel) {
                for (const float channel : interior.color) {
                    flat.rgba.push_back(
                        byteOf(GlacierTexture::toSrgb(2 * interior.brightness * GlacierTexture::toLinear(channel))));
                }
                flat.rgba.push_back(255);
            }
            return {{}, std::move(flat), Format::BC1};
        }
        Image image = GlacierTexture::decode(textures.load(interior.surface, maxSide));
        for (size_t at = 0; at < image.rgba.size(); at += 4) {
            const float reflectance = static_cast<float>(image.rgba[at + 2]) / 255.0f;
            const float gloss = static_cast<float>(image.rgba[at + 3]) / 255.0f;
            std::fill_n(&image.rgba[at], 3, byteOf(GlacierTexture::toSrgb(reflectance)));
            image.rgba[at + 3] = byteOf(std::lerp(interior.minGloss, interior.maxGloss, gloss));
        }
        return {{}, std::move(image), Format::BC3};
    }

    Cooked cook(const Recipe& recipe, const FirstLightMaterials::Textures& textures, const uint16_t maxSide) {
        using Kind = Recipe::Kind;
        if (recipe.marble) {
            return cookMarble(recipe, textures, maxSide);
        }
        if (recipe.vehicle) {
            return cookVehicle(recipe, textures, maxSide);
        }
        if (recipe.interior) {
            return cookInterior(recipe, textures, maxSide);
        }
        Cooked cooked;
        const Texture first = textures.load(recipe.first, maxSide);
        if (recipe.kind == Kind::Same) {
            cooked.texture = first;
            return cooked;
        }
        Image base = GlacierTexture::decode(first);
        const size_t pixels = static_cast<size_t>(base.width) * base.height;
        if (recipe.kind == Kind::Opaque) {
            for (size_t pixel = 0; pixel < pixels; ++pixel) {
                base.rgba[pixel * 4 + 3] = 255;
            }
            cooked.image = std::move(base);
            return cooked;
        }
        if (recipe.kind == Kind::WithAlpha) {
            bool hasAlpha = false;
            for (size_t pixel = 0; pixel < pixels && !hasAlpha; ++pixel) {
                hasAlpha = base.rgba[pixel * 4 + 3] < 250;
            }
            for (size_t pixel = 0; pixel < pixels && !hasAlpha; ++pixel) {
                // Without alpha it is added to what is behind it, so black is nothing.
                uint8_t* rgba = &base.rgba[pixel * 4];
                rgba[3] = std::max({rgba[0], rgba[1], rgba[2]});
            }
            cooked.image = std::move(base);
            cooked.format = Format::BC3;
            return cooked;
        }
        const Image srm = GlacierTexture::decode(textures.load(recipe.second, maxSide));
        const bool sameSize = srm.width == base.width && srm.height == base.height;
        // The largest of both, as either may have the detail.
        Image out{std::max(base.width, srm.width), std::max(base.height, srm.height), {}};
        out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4);
        bool hasAlpha = false;
        for (uint32_t y = 0; y < out.height; ++y) {
            for (uint32_t x = 0; x < out.width; ++x) {
                const size_t at = (static_cast<size_t>(y) * out.width + x) * 4;
                std::array<float, 4> color{};
                std::array<float, 4> surface{};
                if (sameSize) {
                    for (size_t channel = 0; channel < 4; ++channel) {
                        color[channel] = static_cast<float>(base.rgba[at + channel]) / 255.0f;
                        surface[channel] = static_cast<float>(srm.rgba[at + channel]) / 255.0f;
                    }
                } else {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(out.width);
                    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(out.height);
                    color = sample(base, u, v);
                    surface = sample(srm, u, v);
                }
                const auto [specular, roughness, metallic, unused] = surface;
                for (size_t channel = 0; channel < 3; ++channel) {
                    const float linear = GlacierTexture::toLinear(color[channel]);
                    const float value = recipe.kind == Kind::MetalDiffuse
                        ? linear * (1 - metallic)
                        : specularReflectance * specular * (1 - metallic) + linear * metallic;
                    out.rgba[at + channel] = byteOf(GlacierTexture::toSrgb(value));
                }
                const float alpha = recipe.kind == Kind::MetalDiffuse ? color[3] : 1 - roughness;
                out.rgba[at + 3] = byteOf(alpha);
                hasAlpha |= out.rgba[at + 3] < 250;
            }
        }
        cooked.image = std::move(out);
        cooked.format = hasAlpha ? Format::BC3 : Format::BC1;
        return cooked;
    }

    // Cooks each of the recipes once, in parallel, and gives it to @p write. Returns the names of those that worked.
    template <typename Write> std::set<std::string> cookAll(const std::map<std::string, Recipe>& recipes,
        const FirstLightMaterials::Textures& textures, const uint16_t maxSide, std::vector<std::string>& failures,
        const Write& write) {
        const std::vector<std::pair<std::string, Recipe>> list(recipes.begin(), recipes.end());
        std::set<std::string> written;
        std::mutex mutex;
        Threading::parallelFor(list.size(), [&](const size_t index) {
            const auto& [name, recipe] = list[index];
            try {
                write(name, cook(recipe, textures, maxSide));
                const std::lock_guard lock(mutex);
                written.insert(name);
            } catch (const std::exception& error) {
                const std::lock_guard lock(mutex);
                failures.push_back(name + ": " + error.what());
            }
        });
        std::ranges::sort(failures);
        return written;
    }

    std::map<std::string, Recipe> allRecipes(const std::map<std::string, Recipes>& materials) {
        std::map<std::string, Recipe> recipes;
        for (const auto& [hash, material] : materials) {
            for (const Recipe& recipe : {material.diffuse, material.normal, material.specular, material.emissive}) {
                if (!recipe.empty()) {
                    recipes.emplace(recipe.name(), recipe);
                }
            }
        }
        return recipes;
    }

    // Whether Rpkg has the packages of First Light, rather than of HITMAN 3.
    bool readsFirstLight() {
        return Rpkg::gameVersion == ::Scene::GAME_KNT;
    }

    // The materials of the loaded scene's meshes.
    std::set<std::string> sceneMaterials() {
        const ::Scene& scene = ::Scene::getInstance();
        std::set<std::string> hashes;
        for (const Json::Mesh& mesh : scene.meshes) {
            if (const auto found = scene.primMatis.find(mesh.primHash); found != scene.primMatis.end()) {
                hashes.insert(found->second.matiHashes.begin(), found->second.matiHashes.end());
            }
        }
        hashes.erase("");
        return hashes;
    }

    // Extracts the textures of @p materials to @p folder, with @p work for the files of the packages.
    void extractTextures(const std::map<std::string, Material>& materials, const std::filesystem::path& folder,
        const std::filesystem::path& work) {
        const FirstLightMaterials::Textures textures(FirstLightMaterials::texturesOf(materials), work);
        for (const std::string& failure : FirstLightMaterials::writeScene(materials, textures, folder)) {
            Logger::log(NK_WARN, "Could not extract texture %s.", failure.c_str());
        }
    }

    // A normal map with the third channel, which the game's shaders work out.
    void addNormalZ(Image& image) {
        for (size_t at = 0; at < image.rgba.size(); at += 4) {
            const float x = static_cast<float>(image.rgba[at]) / 127.5f - 1;
            const float y = static_cast<float>(image.rgba[at + 1]) / 127.5f - 1;
            image.rgba[at + 2] = byteOf(std::sqrt(std::max(0.0f, 1 - x * x - y * y)) / 2 + 0.5f);
            image.rgba[at + 3] = 255;
        }
    }
} // namespace

namespace FirstLightMaterials {
    std::string texturePath(const std::string& name, const std::string& platformExtension) {
        return HitmanResources::texturePath(GlacierBrick::GAME_KNT, name, platformExtension);
    }

    std::string materialPath(const std::string& name) {
        return HitmanResources::materialPath(GlacierBrick::GAME_KNT, name);
    }

    std::map<std::string, Material> read(const std::set<std::string>& hashes, const std::filesystem::path& folder) {
        std::map<std::string, Material> materials;
        if (hashes.empty()) {
            return materials;
        }
        std::filesystem::create_directories(folder);
        const std::vector<std::string> list(hashes.begin(), hashes.end());
        Rpkg::extractResourcesFromRpkgs(list, "MATI", folder);
        std::mutex mutex;
        Threading::parallelFor(list.size(), [&](const size_t index) {
            const std::string& hash = list[index];
            try {
                const std::vector<uint8_t> mati = readFile(folder / (hash + ".MATI"));
                Material material = readsFirstLight() ? GlacierMaterial::parseFirstLight(mati, Rpkg::references(hash))
                                                      : GlacierMaterial::parseHitman(mati, Rpkg::references(hash));
                const std::lock_guard lock(mutex);
                materials.emplace(hash, std::move(material));
            } catch (const std::exception& error) {
                Logger::log(NK_WARN, "Could not read material %s: %s.", hash.c_str(), error.what());
            }
        });
        return materials;
    }

    Textures::Textures(const std::set<std::string>& hashes, std::filesystem::path folder) :
        folder(std::move(folder)), isFirstLight(readsFirstLight()) {
        if (hashes.empty()) {
            return;
        }
        std::filesystem::create_directories(this->folder);
        const std::vector<std::string> list(hashes.begin(), hashes.end());
        Rpkg::extractResourcesFromRpkgs(list, RAW_TEXT, this->folder);
        std::mutex mutex;
        std::set<std::string> neededTexds;
        Threading::parallelFor(list.size(), [&](const size_t index) {
            // A TEXT references only its TEXD, if it has one.
            const std::vector<std::string> references = Rpkg::references(list[index]);
            if (!references.empty() && !references.front().empty()) {
                const std::lock_guard lock(mutex);
                texds[list[index]] = references.front();
                neededTexds.insert(references.front());
            }
        });
        if (!neededTexds.empty()) {
            Rpkg::extractResourcesFromRpkgs({neededTexds.begin(), neededTexds.end()}, "TEXD", this->folder);
        }
    }

    Texture Textures::load(const std::string& hash, const uint16_t maxSide) const {
        std::vector<uint8_t> texd;
        if (const auto found = texds.find(hash); found != texds.end()) {
            texd = readFile(folder / (found->second + ".TEXD"));
        }
        Texture texture = GlacierTexture::read(readFile(folder / (hash + "." + RAW_TEXT)), texd, isFirstLight);
        GlacierTexture::limitSize(texture, maxSide);
        return texture;
    }

    std::set<std::string> texturesOf(const std::map<std::string, Material>& materials) {
        std::set<std::string> textures;
        for (const auto& [hash, material] : materials) {
            const Surface surface = GlacierMaterial::surfaceOf(material);
            textures.insert({surface.diffuse, surface.normal, surface.specular, surface.emissive});
            if (surface.marble) {
                textures.insert({surface.marble->veins, surface.marble->mask, surface.marble->roughness});
            }
            if (const std::optional<GlacierMaterial::VehiclePaint>& paint = surface.vehiclePaint) {
                textures.insert({paint->wear, paint->parts, paint->livery, paint->dirt, paint->smudges});
            }
            if (surface.vehicleInterior) {
                textures.insert(surface.vehicleInterior->surface);
            }
            for (const GlacierMaterial::Layer& layer : GlacierMaterial::layersOf(material)) {
                textures.insert(layer.baseColor);
            }
        }
        textures.erase("");
        return textures;
    }

    Written writeMod(const std::map<std::string, Material>& materials, const Textures& textures,
        const std::filesystem::path& content) {
        Written result;
        std::filesystem::create_directories(content);
        std::map<std::string, Recipes> recipes;
        for (const auto& [hash, material] : materials) {
            recipes[hash] = recipesOf(hash, GlacierMaterial::surfaceOf(material), false);
        }
        const std::set<std::string> written = cookAll(allRecipes(recipes), textures, MAX_SIDE, result.failures,
            [&](const std::string& name, const Cooked& cooked) {
                HitmanResources::writeTexture(GlacierBrick::GAME_KNT, name,
                    cooked.image.rgba.empty() ? cooked.texture
                                              : GlacierTexture::encode(cooked.image, cooked.format, true),
                    content);
            });
        result.textures = written.size();
        const auto pathOf = [&](const Recipe& recipe, const std::string& fallback) {
            return !recipe.empty() && written.contains(recipe.name()) ? texturePath(recipe.name(), "pc_texture")
                                                                      : fallback;
        };
        for (const auto& [hash, material] : materials) {
            const Recipes& own = recipes[hash];
            const std::string path = materialPath(hash);
            Surface surface = GlacierMaterial::surfaceOf(material);
            const std::string specular = pathOf(own.specular, HitmanResources::black);
            if (specular == HitmanResources::black) {
                surface.setGloss(GlacierMaterial::plainGloss);
            }
            HitmanResources::writeMaterial(path,
                GlacierMaterial::hitmanMaterial(hash, surface,
                    {pathOf(own.diffuse, HitmanResources::grey), pathOf(own.normal, HitmanResources::flatNormal),
                        specular, pathOf(own.emissive, HitmanResources::black)}),
                content);
            result.paths[hash] = path;
        }
        return result;
    }

    std::vector<std::string> writeScene(const std::map<std::string, Material>& materials, const Textures& textures,
        const std::filesystem::path& folder) {
        std::vector<std::string> failures;
        std::filesystem::create_directories(folder);
        std::map<std::string, Recipes> recipes;
        for (const auto& [hash, material] : materials) {
            recipes[hash] = recipesOf(hash, GlacierMaterial::surfaceOf(material), true);
        }
        std::set<std::string> normals;
        for (const auto& [hash, own] : recipes) {
            normals.insert(own.normal.name());
        }
        const std::set<std::string> written = cookAll(allRecipes(recipes), textures, SCENE_MAX_SIDE, failures,
            [&](const std::string& name, const Cooked& cooked) {
                Image image = cooked.image.rgba.empty() ? GlacierTexture::decode(cooked.texture) : cooked.image;
                if (normals.contains(name)) {
                    addNormalZ(image);
                }
                GlacierTexture::writePng(image, folder / (name + ".png"));
            });
        std::ostringstream json;
        json << "{";
        for (const auto& [hash, own] : recipes) {
            const auto name = [&](const Recipe& recipe) {
                return !recipe.empty() && written.contains(recipe.name()) ? recipe.name() : std::string();
            };
            json << (json.tellp() > 1 ? "," : "") << '"' << hash << R"(":{"diffuse":")" << name(own.diffuse)
                 << R"(","normal":")" << name(own.normal) << R"(","specular":")" << name(own.specular) << "\"}";
        }
        json << "}";
        const std::string text = json.str();
        HitmanResources::writeFile(folder / SCENE_MATERIALS_FILE, text.data(), text.size());
        return failures;
    }

    std::string terrainMaterial(const std::string& terrainData) {
        static const std::map<std::string, std::string> materials{
            {"01EB057F903D4483", "0157595B8484587B"},
            {"01FB81A410DC3C45", "01C576374A41772B"},
            {"01B4078DDD860E6D", "01C576374A41772B"},
            {"012E65AC7B6FCB3E", "0125F6C4F3E6D04E"},
            {"010C269C80BB5348", "0125F6C4F3E6D04E"},
            {"01DFDFA389F5AF7F", "01532BA91D9D52CE"},
            {"01F6121A8FC56B4A", "018A75D41EB3C0C0"},
        };
        const auto found = materials.find(terrainData);
        return found == materials.end() ? "" : found->second;
    }

    std::string terrainTileName(const std::string& terrainData, const size_t row, const size_t column) {
        return terrainData + "_" + std::to_string(row) + "_" + std::to_string(column);
    }

    void writeModTile(const std::string& name, const Image& image, const std::filesystem::path& content) {
        HitmanResources::writeTexture(
            GlacierBrick::GAME_KNT, name, GlacierTexture::encode(image, Format::BC1, true), content);
        Surface surface;
        surface.setGloss(GlacierMaterial::plainGloss);
        HitmanResources::writeMaterial(materialPath(name),
            GlacierMaterial::hitmanMaterial(name, surface,
                {texturePath(name, "pc_texture"), HitmanResources::flatNormal, HitmanResources::black,
                    HitmanResources::black}),
            content);
    }

    void extractScene(const std::filesystem::path& folder, const std::filesystem::path& terrainFolder) {
        // Earlier files may be of another scene's terrain.
        std::error_code error;
        std::filesystem::remove_all(folder, error);
        const std::filesystem::path work = folder / "packages";
        const std::map<std::string, Material> materials = read(sceneMaterials(), work);
        Logger::log(
            NK_INFO, "Extracting the textures of %zu materials from 007 First Light's packages...", materials.size());
        extractTextures(materials, folder, work);
        paintTerrains(::Scene::getInstance().terrains, terrainFolder, work, SCENE_TILE_SIDE,
            [&](const std::string& name, const Image& image) {
                GlacierTexture::writePng(image, folder / (name + ".png"));
            });
        std::filesystem::remove_all(work, error);
        Logger::log(NK_INFO, "Finished extracting the scene's textures.");
    }

    void extractHitmanScene(const std::filesystem::path& folder) {
        std::error_code error;
        std::filesystem::remove_all(folder, error); // of another scene
        const std::filesystem::path work = folder / "packages";
        std::map<std::string, Material> materials = read(sceneMaterials(), work);
        std::erase_if(materials, [](const auto& entry) {
            const Surface surface = GlacierMaterial::surfaceOf(entry.second);
            const GlacierMaterial::Property* first = entry.second.find("mapTexture2D_01");
            const bool isGlass = first != nullptr && first->isNormalMap && !surface.diffuse.empty();
            return !surface.vehiclePaint && !surface.vehicleInterior && !isGlass;
        });
        if (!materials.empty()) {
            Logger::log(
                NK_INFO, "Making the textures of the scene's %zu vehicle and glass materials...", materials.size());
            extractTextures(materials, folder, work);
        }
        std::filesystem::remove_all(work, error);
    }

    void replaceSmallTgas(const std::set<std::string>& hashes, const std::filesystem::path& folder) {
        std::set<std::string> small;
        for (const std::string& hash : hashes) {
            if (Rpkg::references(hash).empty()) {
                small.insert(hash);
            }
        }
        const std::filesystem::path work = folder / "packages";
        const Textures textures(small, work);
        for (const std::string& hash : small) {
            try {
                const Texture texture = textures.load(hash, MAX_SIDE);
                Image image = GlacierTexture::decode(texture);
                if (texture.format == static_cast<uint16_t>(Format::BC5)) {
                    addNormalZ(image);
                }
                GlacierTexture::writeTga(image, folder / (hash + ".TGA"));
            } catch (const std::exception& error) {
                Logger::log(NK_WARN, "Could not extract texture %s: %s.", hash.c_str(), error.what());
            }
        }
        std::error_code error;
        std::filesystem::remove_all(work, error);
    }

    void paintTerrains(const std::vector<Json::Terrain>& terrains, const std::filesystem::path& terrainFolder,
        const std::filesystem::path& work, const uint32_t side,
        const std::function<void(const std::string&, const Image&)>& write) {
        std::set<std::string> painted;
        for (const Json::Terrain& terrain : terrains) {
            const std::string hash = terrainMaterial(terrain.terrainData);
            if (terrain.terrainData.empty() || !painted.insert(terrain.terrainData).second) {
                continue;
            }
            if (hash.empty()) {
                Logger::log(
                    NK_WARN, "NavKit doesn't know the material of terrain %s, so it is grey.", terrain.name.c_str());
                continue;
            }
            try {
                const std::map<std::string, Material> materials = read({hash}, work);
                if (materials.empty()) {
                    continue; // logged
                }
                Logger::log(NK_INFO, "Painting the ground of terrain %s...", terrain.name.c_str());
                const Textures textures(texturesOf(materials), work);
                const TerrainPainter painter(materials.begin()->second, textures, terrain, terrainFolder);
                Threading::parallelFor(painter.rows() * painter.columns(), [&](const size_t index) {
                    const size_t row = index / painter.columns();
                    const size_t column = index % painter.columns();
                    if (const Image image = painter.paint(row, column, side); !image.rgba.empty()) {
                        write(terrainTileName(terrain.terrainData, row, column), image);
                    }
                });
            } catch (const std::exception& error) {
                Logger::log(
                    NK_WARN, "Could not paint the ground of terrain %s: %s.", terrain.name.c_str(), error.what());
            }
        }
    }

    TerrainPainter::TerrainPainter(const Material& material, const Textures& textures, const Json::Terrain& terrain,
        const std::filesystem::path& terrainFolder) : grid(TerrainData::readLayers(terrain, terrainFolder)) {
        const std::vector<GlacierMaterial::Layer> ground = GlacierMaterial::layersOf(material);
        if (ground.empty()) {
            throw std::runtime_error("its material has no layers");
        }
        layers.resize(ground.size());
        Threading::parallelFor(ground.size(), [&](const size_t index) {
            LayerImage& layer = layers[index];
            layer.transform = ground[index].transform;
            for (size_t channel = 0; channel < 3; ++channel) {
                layer.color[channel] = ground[index].color[channel] * ground[index].brightness * 2;
            }
            if (ground[index].baseColor.empty()) {
                return;
            }
            const Texture texture = textures.load(ground[index].baseColor, MAX_SIDE);
            for (size_t mip = 0; mip < texture.mips.size(); ++mip) {
                layer.mips.push_back(GlacierTexture::decode(texture, mip));
            }
        });
    }

    size_t TerrainPainter::rows() const {
        return static_cast<size_t>(std::ceil(static_cast<float>(grid.height - 1) * grid.pointDistance / tileSize));
    }

    size_t TerrainPainter::columns() const {
        return static_cast<size_t>(std::ceil(static_cast<float>(grid.width - 1) * grid.pointDistance / tileSize));
    }

    Image TerrainPainter::paint(const size_t row, const size_t column, const uint32_t side) const {
        const float pixelSize = tileSize / static_cast<float>(side);
        // A terrain is centred on its entity.
        const float originX = -static_cast<float>(grid.width - 1) * grid.pointDistance / 2;
        const float originY = -static_cast<float>(grid.height - 1) * grid.pointDistance / 2;
        // The image of each layer whose pixels are as large as the ground's.
        std::vector<const Image*> images(layers.size());
        for (size_t index = 0; index < layers.size(); ++index) {
            const LayerImage& layer = layers[index];
            if (layer.mips.empty()) {
                continue;
            }
            const float repeats = std::max(
                std::hypot(layer.transform[0], layer.transform[4]), std::hypot(layer.transform[1], layer.transform[5]));
            const float texels = repeats * pixelSize * static_cast<float>(layer.mips.front().width);
            const auto mip = static_cast<size_t>(std::max(0.0f, std::round(std::log2(std::max(texels, 1.0f)))));
            images[index] = &layer.mips[std::min(mip, layer.mips.size() - 1)];
        }
        Image out{side, side, std::vector<uint8_t>(static_cast<size_t>(side) * side * 4)};
        std::vector<float> weights(layers.size());
        std::vector<size_t> used;
        bool hasGround = false;
        for (uint32_t pixelY = 0; pixelY < side; ++pixelY) {
            for (uint32_t pixelX = 0; pixelX < side; ++pixelX) {
                const float x = static_cast<float>(column) * tileSize + (static_cast<float>(pixelX) + 0.5f) * pixelSize;
                const float y = static_cast<float>(row) * tileSize + (static_cast<float>(pixelY) + 0.5f) * pixelSize;
                const float gridX = std::min(x / grid.pointDistance, static_cast<float>(grid.width - 1));
                const float gridY = std::min(y / grid.pointDistance, static_cast<float>(grid.height - 1));
                const auto left = std::min(static_cast<size_t>(gridX), grid.width - 2);
                const auto top = std::min(static_cast<size_t>(gridY), grid.height - 2);
                const float rightShare = gridX - static_cast<float>(left);
                const float bottomShare = gridY - static_cast<float>(top);
                used.clear();
                float total = 0;
                for (size_t corner = 0; corner < 4; ++corner) {
                    const size_t cornerX = corner & 1;
                    const size_t cornerY = corner >> 1;
                    const float share =
                        (cornerX != 0 ? rightShare : 1 - rightShare) * (cornerY != 0 ? bottomShare : 1 - bottomShare);
                    const size_t point = ((top + cornerY) * grid.width + left + cornerX) * 4;
                    for (size_t slot = 0; slot < 4; ++slot) {
                        const size_t layer = grid.layers[point + slot];
                        const float weight = share * static_cast<float>(grid.weights[point + slot]);
                        if (weight <= 0 || layer >= layers.size() || images[layer] == nullptr) {
                            continue;
                        }
                        if (weights[layer] == 0) {
                            used.push_back(layer);
                        }
                        weights[layer] += weight;
                        total += weight;
                    }
                }
                std::array<float, 3> color{};
                for (const size_t index : used) {
                    const LayerImage& layer = layers[index];
                    const std::array<float, 8>& m = layer.transform;
                    const float u = (x + originX) * m[0] + (y + originY) * m[1] + m[3];
                    const float v = (x + originX) * m[4] + (y + originY) * m[5] + m[7];
                    const std::array<float, 4> texel = sample(*images[index], u, v);
                    for (size_t channel = 0; channel < 3; ++channel) {
                        // Squares and roots are close enough to sRGB's curve here, and a lot faster.
                        color[channel] +=
                            weights[index] / total * texel[channel] * texel[channel] * layer.color[channel];
                    }
                    weights[index] = 0;
                }
                hasGround |= !used.empty();
                uint8_t* pixel = &out.rgba[(static_cast<size_t>(pixelY) * side + pixelX) * 4];
                for (size_t channel = 0; channel < 3; ++channel) {
                    pixel[channel] = byteOf(std::sqrt(std::max(0.0f, color[channel])));
                }
                pixel[3] = 255;
            }
        }
        return hasGround ? out : Image{};
    }
} // namespace FirstLightMaterials
