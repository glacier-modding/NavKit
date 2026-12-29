#include "../../include/NavKit/module/SceneMeshSource.h"

#include <algorithm>
#include <mutex>
#include <set>
#include <stdexcept>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/NavKit/util/FirstLightMaterials.h"

namespace {
    using SceneGeometryAssembly::Kind;

    // The widest and highest texture of an Absolution scene mesh, which the viewer holds whole.
    constexpr uint32_t MAX_SIDE = 512;

    std::vector<std::string> namesOf(const std::vector<uint64_t>& ids) {
        std::vector<std::string> names;
        names.reserve(ids.size());
        for (const uint64_t id : ids) {
            names.push_back(Rpkg::hashName(id));
        }
        return names;
    }

    void addId(std::set<uint64_t>& ids, const std::string& hash) {
        if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(hash)) {
            ids.insert(*id);
        }
    }
} // namespace

SceneMeshSource::SceneMeshSource(const Scene& scene, const Options& options) :
    game(scene.game), meshes(scene.meshes), backdrops(scene.backdrops), actors(scene.actors),
    absolutionFolder(std::filesystem::u8path(NavKitSettings::getInstance().absolutionFolder)),
    lodMask(options.lodMask) {
    if (options.filterToIncludeBox && !scene.includeBox.id.empty() &&
        scene.includeBox.id != Json::PfBoxes::NO_INCLUDE_BOX_FOUND) {
        includeBox = scene.includeBox;
    }
    for (const auto& [hash, mati] : scene.matis) {
        if (mati.color.size() >= 3) {
            tints[hash] = mati.color;
        }
    }
}

std::string SceneMeshSource::unavailableReason(const std::string& game) {
    if (!Scene::canExtractMeshesFromGameFiles(game)) {
        return SceneMesh::meshesNotExtractableMessage(game);
    }
    if (game == Scene::GAME_HMA) {
        return NavKitSettings::getInstance().absolutionFolder.empty()
            ? "Set the Hitman: Absolution directory in NavKit Settings to read the scene's meshes."
            : "";
    }
    if (game != Rpkg::gameVersion || !Rpkg::canExtract()) {
        return "NavKit is not reading " + Scene::gameName(game) +
            "'s resource packages. Set its directory in NavKit Settings to read the scene's meshes.";
    }
    return "";
}

std::shared_ptr<const SceneGeometry> SceneMeshSource::build(const Kind kind) const {
    const bool isAbsolution = game == Scene::GAME_HMA;
    std::map<uint64_t, AbsolutionResources::ResourceLocation> locations;
    if (isAbsolution) {
        std::set<uint64_t> ids;
        if (kind == Kind::Alocs) {
            for (const std::string& aloc : SceneMesh::collidableAlocs(meshes)) {
                addId(ids, aloc);
            }
            if (ids.empty()) {
                throw std::runtime_error("The scene's ALOCs are not known. Set the Hitman: Absolution directory in "
                                         "NavKit Settings and open the scene again, or use its PRIMs.");
            }
        }
        for (const std::vector<Json::Mesh>* list : {&meshes, &backdrops}) {
            for (const Json::Mesh& mesh : *list) {
                if (kind != Kind::Alocs || mesh.isWater) {
                    addId(ids, mesh.primHash);
                }
            }
        }
        locations = AbsolutionResources::findResources(absolutionFolder, ids);
    }
    const auto reader = [&](const std::string& type) -> SceneGeometryAssembly::ReadResource {
        if (isAbsolution) {
            return [&locations, type](const std::string& hash) {
                const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(hash);
                const auto location = id ? locations.find(*id) : locations.end();
                if (location == locations.end() || location->second.type != type) {
                    throw std::runtime_error("it is not in the game's files");
                }
                return SceneGeometryAssembly::Resource{
                    AbsolutionResources::readResource(location->second), namesOf(location->second.references)};
            };
        }
        return [type](const std::string& hash) {
            RpkgFile::Resource resource = Rpkg::read(hash);
            if (resource.type != type) {
                throw std::runtime_error("it is no " + type);
            }
            return SceneGeometryAssembly::Resource{std::move(resource.data), namesOf(resource.references)};
        };
    };
    const SceneGeometryAssembly::Input input{.kind = kind,
        .meshes = meshes,
        .backdrops = backdrops,
        .actors = actors,
        .includeBox = includeBox,
        .lodMask = lodMask,
        .isAbsolution = isAbsolution,
        .readAloc = reader("ALOC"),
        .readPrim = reader("PRIM")};
    SceneGeometryAssembly::Result result = SceneGeometryAssembly::build(input);
    for (const std::string& problem : result.problems) {
        Logger::log(NK_WARN, "Could not read mesh %s. It will be missing from the scene mesh.", problem.c_str());
    }
    if (result.outsideIncludeBox > 0) {
        Logger::log(NK_INFO, "Left out %zu meshes outside the include box.", result.outsideIncludeBox);
    }
    const size_t triangles = result.geometry.triangleCount();
    if (triangles == 0) {
        throw std::runtime_error(
            kind == Kind::Alocs ? "The scene has no meshes with collision." : "The scene has no PRIMs to show.");
    }
    Logger::log(NK_INFO, "Read %zu %s from the game's files: %zu objects, %zu triangles.",
        result.geometry.shapes.size(), kind == Kind::Alocs ? "ALOCs" : "PRIMs", result.geometry.objects.size(),
        triangles);
    return std::make_shared<const SceneGeometry>(std::move(result.geometry));
}

SceneGeometry::Look SceneMeshSource::absolutionLook(const std::vector<std::string>& materials) const {
    SceneGeometry::Look look;
    std::set<uint64_t> ids;
    for (const std::string& material : materials) {
        addId(ids, material);
    }
    std::mutex mutex;
    std::vector<std::string> missing;
    const auto textures = AbsolutionPrim::readDiffuseTextures(
        absolutionFolder, ids,
        [&](const uint64_t textId, AbsolutionTexture::Image read) {
            GlacierTexture::Image image{read.width, read.height, std::move(read.rgba)};
            while (std::max(image.width, image.height) > MAX_SIDE) {
                image = GlacierTexture::halved(image, true);
            }
            const std::lock_guard lock(mutex);
            look.images.emplace(AbsolutionPrim::resourceIdName(textId), std::move(image));
        },
        missing);
    // The alpha of a texture that nothing is cut out by holds something else, such as gloss.
    std::set<uint64_t> cutOut;
    for (const auto& [mati, texture] : textures) {
        look.materials[AbsolutionPrim::resourceIdName(mati)] = {
            .texture = AbsolutionPrim::resourceIdName(texture.textId), .cutsOut = texture.cutsOut};
        if (texture.cutsOut) {
            cutOut.insert(texture.textId);
        }
    }
    for (auto& [name, image] : look.images) {
        if (!cutOut.contains(*AbsolutionPrim::parsePrimHash(name))) {
            for (size_t alpha = 3; alpha < image.rgba.size(); alpha += 4) {
                image.rgba[alpha] = 255;
            }
        }
    }
    for (const std::string& problem : missing) {
        Logger::log(NK_WARN, "Could not read %s.", problem.c_str());
    }
    return look;
}

SceneGeometry::Look SceneMeshSource::look(const SceneGeometry& geometry) const {
    const std::vector<std::string> materials = geometry.materials();
    SceneGeometry::Look look;
    if (game == Scene::GAME_HMA) {
        look = absolutionLook(materials);
    } else {
        FirstLightMaterials::SceneMaterials read =
            FirstLightMaterials::readScene({materials.begin(), materials.end()});
        for (const std::string& failure : read.failures) {
            Logger::log(NK_WARN, "Could not read texture %s.", failure.c_str());
        }
        for (const auto& [hash, material] : read.materials) {
            look.materials[hash] = {.texture = material.texture,
                .isBlended = material.blend != GlacierMaterial::Blend::None,
                .cutsOut = material.cutsOut,
                .isTwoSided = material.isTwoSided};
        }
        look.images = std::move(read.images);
    }
    for (const auto& [hash, tint] : tints) {
        if (const auto found = look.materials.find(hash); found != look.materials.end()) {
            found->second.tint = {tint[0], tint[1], tint[2]};
        }
    }
    Logger::log(NK_INFO, "Read %zu materials and %zu textures from the game's files.", look.materials.size(),
        look.images.size());
    return look;
}
