#include "../../include/NavKit/module/OfflineScene.h"

#include <array>
#include <cmath>
#include <fstream>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <iomanip>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/util/AbsolutionResources.h"

namespace {
    using TemplateResolver::Resource;

    const std::set<std::string> templateTypes = {"TEMP", "TBLU", "CPPT", "CBLU", "ASET"};

    std::shared_ptr<const Resource> readFromPackages(const uint64_t hash) {
        try {
            const std::string name = Rpkg::hashName(hash);
            RpkgFile::Resource resource = Rpkg::read(name, false);
            if (templateTypes.contains(resource.type)) {
                resource = Rpkg::read(name);
            }
            return std::make_shared<const Resource>(
                Resource{std::move(resource.type), std::move(resource.data), std::move(resource.references)});
        } catch (const std::exception&) {
            return nullptr; // a brick can name resources that the game doesn't have
        }
    }

    TemplateResolver::ReadResource absolutionReader() {
        auto resources = std::make_shared<const std::map<uint64_t, AbsolutionResources::ResourceLocation>>(
            AbsolutionResources::findResourcesOfTypes(
                std::filesystem::u8path(NavKitSettings::getInstance().absolutionFolder), templateTypes));
        return [resources](const uint64_t id) -> std::shared_ptr<const Resource> {
            const auto found = resources->find(id);
            if (found == resources->end()) {
                return nullptr;
            }
            return std::make_shared<const Resource>(Resource{
                found->second.type, AbsolutionResources::readResource(found->second), found->second.references});
        };
    }

    struct Place {
        Json::Vec3 position;
        Json::Rotation rotation;
        Json::Vec3 scale;
    };

    Place place(const TemplateResolver::Transform& transform) {
        std::array<glm::vec3, 3> axes;
        std::array<float, 3> lengths{};
        for (int axis = 0; axis < 3; ++axis) {
            const auto& [x, y, z] = transform[static_cast<size_t>(axis)];
            lengths[axis] = glm::length(glm::vec3(x, y, z));
            axes[axis] = lengths[axis] > 0 ? glm::vec3(x, y, z) / lengths[axis] : glm::vec3(0);
        }
        if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0) { // mirrored, which a rotation can't be
            lengths[0] = -lengths[0];
            axes[0] = -axes[0];
        }
        const glm::quat rotation = glm::normalize(glm::quat_cast(glm::mat3(axes[0], axes[1], axes[2])));
        const auto& position = transform[3];
        return {{position.x, position.y, position.z}, {rotation.x, rotation.y, rotation.z, rotation.w},
            {lengths[0], lengths[1], lengths[2]}};
    }

    Json::PfBoxType boxType(const int type, const bool isAbsolution) {
        // Absolution's EPathFinderBoxType doesn't have the later games' walkable collision.
        static const std::vector<std::string> absolutionNames = {
            "PFBT_INCLUDE_MESH_COLLISION", "PFBT_EXCLUDE_MESH_COLLISION", "PFBT_CREATE_MESH_COLLISION", "PFBT_REGION"};
        static const std::vector<std::string> laterNames = {"PFBT_INCLUDE_MESH_COLLISION",
            "PFBT_EXCLUDE_MESH_COLLISION", "PFBT_CREATE_MESH_COLLISION", "PFBT_CREATE_WALKABLE_MESH_COLLISION",
            "PFBT_REGION", "PFBT_INCLUDE_PORTALS", "PFBT_EXCLUDE_PORTALS", "PFBT_IGNORE"};
        const std::vector<std::string>& names = isAbsolution ? absolutionNames : laterNames;
        Json::PfBoxType named;
        named.type = "EPathFinderBoxType";
        named.data = type >= 0 && static_cast<size_t>(type) < names.size() ? names[static_cast<size_t>(type)]
                                                                           : std::to_string(type);
        return named;
    }

    Json::Vec3 vec3(const TemplateResolver::Vector& vector) {
        return {vector.x, vector.y, vector.z};
    }

    template <typename Items, typename Write>
    void writeList(std::ostream& out, const char* name, const Items& items, const Write& write) {
        out << ",\"" << name << "\":[";
        bool isFirst = true;
        for (const auto& item : items) {
            out << (isFirst ? "" : ",");
            isFirst = false;
            write(item);
        }
        out << "]";
    }
} // namespace

TemplateResolver::Level OfflineScene::read(const std::string& game, const uint64_t root) {
    if (game == Scene::GAME_HMA) {
        return resolve(root, TemplateResolver::Format::Absolution, absolutionReader());
    }
    if (game != Rpkg::gameVersion || !Rpkg::extractionDataInitComplete) {
        throw std::runtime_error("NavKit has not read the resource packages of " + Scene::gameName(game));
    }
    return resolve(root,
        game == Scene::GAME_KNT ? TemplateResolver::Format::FirstLight : TemplateResolver::Format::Hitman3,
        readFromPackages);
}

void OfflineScene::write(
    const TemplateResolver::Level& level, const std::string& game, const std::filesystem::path& path) {
    const bool isAbsolution = game == Scene::GAME_HMA;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    out << R"({"version":1,"game":")" << game << '"';
    writeList(out, "meshes", level.meshes, [&](const TemplateResolver::Mesh& mesh) {
        const Place at = place(mesh.transform);
        Json::Mesh json;
        // A live scene of Absolution doesn't name the ALOCs, which NavKit finds as it opens it.
        json.alocHash = isAbsolution || mesh.collision == 0 ? "" : Rpkg::hashName(mesh.collision);
        json.primHash = Rpkg::hashName(mesh.prim);
        json.hasCollision = mesh.collision != 0;
        json.isVisible = mesh.isVisible;
        json.roomName = mesh.roomId.empty() ? "" : mesh.roomName + " (" + mesh.roomId + ")";
        json.entity.id = mesh.id;
        json.entity.name = mesh.name;
        json.entity.position = at.position;
        json.entity.rotation = at.rotation;
        json.entity.scale = {"SVector3", at.scale};
        json.writeJson(out);
    });
    writeList(out, "pfBoxes", level.pathfindingBoxes, [&](const TemplateResolver::Box& box) {
        const Place at = place(box.transform);
        Json::PfBox(box.id, box.name, at.position, {box.size.x, box.size.y, box.size.z}, at.rotation,
            boxType(box.type, isAbsolution))
            .writeJson(out);
    });
    writeList(out, "gates", level.gates, [&](const TemplateResolver::Gate& gate) {
        const Place at = place(gate.transform);
        Json::Gate json(gate.id, gate.name, at.position, at.rotation, {},
            {gate.size.x / 2, gate.size.y / 2, gate.size.z / 2});
        const auto side = [](const TemplateResolver::Gate::Side& from) {
            return Json::Gate::Side{
                from.roomId, from.fadeAngleMin, from.fadeAngleMax, from.fadeLength, from.fadeStart};
        };
        json.left = side(gate.left);
        json.right = side(gate.right);
        json.disableCulling = gate.disablesCulling;
        json.writeJson(out);
    });
    writeList(out, "rooms", level.rooms, [&](const TemplateResolver::Room& room) {
        const Place at = place(room.transform);
        Json::Room json(room.id, room.name, at.position, at.rotation, {"SVector3", vec3(room.extentMin)},
            {"SVector3", vec3(room.extentMax)});
        if (isAbsolution) { // The live scenes of the later games don't say, and NavKit goes by the rooms' names.
            json.isOutside = room.isOutside;
        }
        json.writeJson(out);
    });
    writeList(out, "roomVolumes", level.roomVolumes, [&](const TemplateResolver::RoomVolume& volume) {
        const Place at = place(volume.transform);
        Json::RoomVolume json;
        json.id = volume.id;
        json.name = volume.name;
        json.room = volume.roomId;
        json.isInclude = volume.isInclude;
        json.position = at.position;
        json.rotation = at.rotation;
        json.size = vec3(volume.size);
        json.writeJson(out);
    });
    writeList(out, "lights", level.lights, [&](const TemplateResolver::Light& light) {
        static const std::vector<std::string> types = {"LT_DIRECTIONAL", "LT_ENVIRONMENT", "LT_OMNI", "LT_SPOT",
            "LT_SQUARESPOT", "LT_CAPSULE", "LT_AREA_QUAD"};
        constexpr float degreesPerHalfRadian = 360.0f / std::numbers::pi_v<float>;
        Json::Light json;
        json.id = light.id;
        json.name = light.name;
        json.transform.x = vec3(light.transform[0]);
        json.transform.y = vec3(light.transform[1]);
        json.transform.z = vec3(light.transform[2]);
        json.transform.t = vec3(light.transform[3]);
        json.lightType = static_cast<size_t>(light.type) < types.size() ? types[static_cast<size_t>(light.type)]
                                                                        : std::to_string(light.type);
        json.color = vec3(light.color);
        json.power = light.power;
        json.range = light.farAttenuationEnd;
        json.coneInnerAngle = light.angleStart * degreesPerHalfRadian;
        json.coneAngle = light.angleEnd * degreesPerHalfRadian;
        json.aspect = light.aspect;
        json.capsuleHeight = light.capsuleHeight;
        json.boxSize = vec3(light.boxSize);
        json.visible = light.isVisible;
        json.castsShadows = light.castsShadows;
        json.special = light.isSpecial;
        json.writeJson(out);
    });
    for (const char* name :
        {"pfSeedPoints", "matis", "primMatis", "aiAreaWorld", "aiArea", "volumeBoxes", "volumeSpheres"}) {
        out << ",\"" << name << "\":[]";
    }
    out << "}";
    out.close();
    if (!out) {
        throw std::runtime_error("Could not write " + path.string());
    }
}
