#include "../../include/NavKit/model/Json.h"

#include <algorithm>
#include <initializer_list>
#include <type_traits>
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/ResourceLib_HM3/Generated/HM3/ZHMGen.h"

std::string Json::toString(double val) {
    return std::to_string(val);
}

std::string Json::toString(int64_t val) {
    return std::to_string(val);
}

std::string Json::toString(bool val) {
    return val ? "true" : "false";
}

std::string Json::toString(std::string_view val) {
    return std::string(val);
}

std::ostream& Json::operator<<(std::ostream& f, const Escaped& escaped) {
    static constexpr char hexDigits[] = "0123456789abcdef";
    for (const char c : escaped.value) {
        switch (c) {
        case '"':
            f << R"(\")";
            break;
        case '\\':
            f << R"(\\)";
            break;
        case '\b':
            f << R"(\b)";
            break;
        case '\f':
            f << R"(\f)";
            break;
        case '\n':
            f << R"(\n)";
            break;
        case '\r':
            f << R"(\r)";
            break;
        case '\t':
            f << R"(\t)";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                f << R"(\u00)" << hexDigits[c >> 4] << hexDigits[c & 0xF];
            } else {
                f << c;
            }
        }
    }
    return f;
}

template <typename t, typename> Json::JsonValueProxy::operator t() {
    using simdT = typename SimdJsonTypeMap<t>::type;
    simdT val;

    if (simdjson::ondemand::value jsonValue = json[field]; jsonValue.get(val) == simdjson::SUCCESS) {
        Logger::log(NK_DEBUG, "Field: %s value: %s", field.c_str(), toString(val).c_str());
        return static_cast<t>(val);
    } else if constexpr (std::is_arithmetic_v<t>) {
        std::string_view strVal;
        if (simdjson::error_code err; (err = jsonValue.get_string().get(strVal)) == simdjson::SUCCESS) {
            try {
                if constexpr (std::is_integral_v<t>) {
                    val = static_cast<simdT>(std::stoll(std::string(strVal)));
                } else if constexpr (std::is_floating_point_v<t>) {
                    val = static_cast<simdT>(std::stod(std::string(strVal)));
                }
                Logger::log(
                    NK_DEBUG, "Field: %s value (from string conversion): %s", field.c_str(), toString(val).c_str());
                return static_cast<t>(val);
            } catch (const std::exception& e) {
                Logger::log(NK_ERROR, "Error converting string '%s' to numeric type for field: %s. Exception: %s",
                    std::string(strVal).c_str(), field.c_str(), e.what());
            }
        } else {
            Logger::log(NK_ERROR,
                "Error getting value for field: %s. Not a direct numeric or string value. Simdjson error: %s",
                field.c_str(), simdjson::error_message(err));
        }
    }
    Logger::log(NK_ERROR, "Error getting value for field: %s", field.c_str());
    return {};
}

Json::JsonValueProxy Json::getValue(simdjson::ondemand::object json, const std::string& field) {
    return {json, field};
}

void Json::Vec3::readJson(simdjson::ondemand::object json) {
    x = getValue(json, "x");
    y = getValue(json, "y");
    z = getValue(json, "z");
}

void Json::Vec3::writeJson(std::ostream& f, const std::string& propertyName) const {
    f << R"(")" << escaped(propertyName) << R"(":{"x":)" << x << R"(,"y":)" << y << R"(,"z":)" << z << "}";
}

void Json::Rotation::readJson(simdjson::ondemand::object json) {
    x = getValue(json, "x");
    y = getValue(json, "y");
    z = getValue(json, "z");
    w = getValue(json, "w");
}

void Json::Rotation::writeJson(std::ostream& f) const {
    f << R"("rotation":{"x":)" << x << R"(,"y":)" << y << R"(,"z":)" << z << R"(,"w":)" << w << "}";
}

void Json::PfBoxType::readJson(simdjson::ondemand::object json) {
    type = getValue(json, "type");
    data = getValue(json, "data");
}

void Json::PfBoxType::writeJson(std::ostream& f) const {
    f << R"("type":{"type":"EPathFinderBoxType","data":")" << escaped(data) << R"("})";
}

void Json::Vec3Wrapped::readJson(simdjson::ondemand::object json) {
    type = getValue(json, "type");
    const simdjson::ondemand::object dataJson = json["data"];
    data.readJson(dataJson);
}

void Json::Vec3Wrapped::writeJson(std::ostream& f, std::string propertyName) const {
    f << R"(")" << escaped(propertyName) << R"(":{"type":")" << escaped(type) << R"(","data":{"x":)" << data.x
      << R"(,"y":)" << data.y << R"(,"z":)" << data.z << "}}";
}

void Json::Entity::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    // NavKitSDKMod v1.3.0 and earlier send no name for an entity that its defining template does not name.
    std::string_view nameValue;
    name = json["name"].get_string().get(nameValue) == simdjson::SUCCESS ? std::string(nameValue) : std::string();
    const simdjson::ondemand::object positionJson = json["position"];
    position.readJson(positionJson);
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
    if (json["type"].error() == simdjson::SUCCESS) {
        const simdjson::ondemand::object pfBoxTypeJson = json["type"];
        type.readJson(pfBoxTypeJson);
    }
    if (json["scale"].error() == simdjson::SUCCESS) {
        const simdjson::ondemand::object scaleJson = json["scale"];
        scale.readJson(scaleJson);
    }
    uint64_t regionMaskValue = 0;
    regionMask = json["regionMask"].get_uint64().get(regionMaskValue) == simdjson::SUCCESS
        ? static_cast<uint32_t>(regionMaskValue)
        : 0;
}

void Json::Entity::writeJson(std::ostream& f) const {
    f << "{";
    writeJsonFields(f);
    f << "}";
}

void Json::Entity::writeJsonFields(std::ostream& f) const {
    f << R"("id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    position.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    if (!type.data.empty()) {
        type.writeJson(f);
        f << ",";
    }
    const Vec3Wrapped scaleJson("SVector3", {scale.data.x, scale.data.y, scale.data.z});
    scaleJson.writeJson(f);
}

void Json::Mesh::readJson(simdjson::ondemand::object json) {
    alocHash = getValue(json, "alocHash");
    primHash = getValue(json, "primHash");
    roomName = getValue(json, "roomName");
    roomFolderName = getValue(json, "roomFolderName");
    // Older Editor SDK mods do not send the water flag.
    bool water = false;
    isWater = json["isWater"].get_bool().get(water) == simdjson::SUCCESS && water;
    bool flag = true;
    hasCollision = json["hasCollision"].get_bool().get(flag) != simdjson::SUCCESS || flag;
    isVisible = json["visible"].get_bool().get(flag) != simdjson::SUCCESS || flag;
    isCarried = json["carried"].get_bool().get(flag) == simdjson::SUCCESS && flag;
    if (int64_t number; json["usable"].get_int64().get(number) == simdjson::SUCCESS) {
        usable = number;
    }
    if (int64_t number; json["leaf"].get_int64().get(number) == simdjson::SUCCESS) {
        leaf = static_cast<int>(number);
    }
    std::string_view value;
    factory = json["factory"].get_string().get(value) == simdjson::SUCCESS ? std::string(value) : std::string();
    blueprint = json["blueprint"].get_string().get(value) == simdjson::SUCCESS ? std::string(value) : std::string();
    const simdjson::ondemand::object entityJson = json["entity"];
    entity.readJson(entityJson);
}

void Json::Mesh::writeJson(std::ostream& f) const {
    f << R"({"alocHash":")" << escaped(alocHash) << R"(","primHash":")" << escaped(primHash) << R"(","roomName":")"
      << escaped(roomName) << R"(","roomFolderName":")" << escaped(roomFolderName) << R"(","isWater":)"
      << (isWater ? "true" : "false");
    if (!hasCollision) {
        f << R"(,"hasCollision":false)";
    }
    if (!isVisible) {
        f << R"(,"visible":false)";
    }
    if (isCarried) {
        f << R"(,"carried":true)";
    }
    if (usable >= 0) {
        f << R"(,"usable":)" << usable;
    }
    if (leaf > 0) {
        f << R"(,"leaf":)" << leaf;
    }
    if (!factory.empty() && !blueprint.empty()) {
        f << R"(,"factory":")" << escaped(factory) << R"(","blueprint":")" << escaped(blueprint) << '"';
    }
    f << R"(,"entity":{"id":")" << escaped(entity.id) << R"(","name":")" << escaped(entity.name) << R"(",)";
    entity.position.writeJson(f);
    f << ",";
    entity.rotation.writeJson(f);
    f << ",";
    entity.scale.writeJson(f);
    f << "}}";
}

Json::Meshes::Meshes(simdjson::ondemand::array meshesJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> meshJsonResult : meshesJson) {
        simdjson::ondemand::value meshJson = meshJsonResult.value();
        Mesh mesh;
        mesh.readJson(meshJson.get_object().value());
        meshes.push_back(mesh);
    }
}

void Json::PfBox::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    pos.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    if (!type.data.empty()) {
        type.writeJson(f);
        f << ",";
    }
    if (regionMask != 0) {
        f << R"("regionMask":)" << regionMask << ",";
    }
    const Vec3Wrapped scaleJson("SVector3", scale);
    scaleJson.writeJson(f);
    f << "}";
}

Json::PfBoxes::PfBoxes(simdjson::ondemand::array pfBoxes) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> entityJsonResult : pfBoxes) {
        simdjson::ondemand::value entityJson = entityJsonResult.value();
        Entity entity;
        entity.readJson(entityJson.get_object().value());
        entities.push_back(entity);
    }
}

void Json::PfBoxes::readPathfindingBBoxes() {
    Scene& scene = Scene::getInstance();
    scene.includeBox = {};
    scene.exclusionBoxes.clear();
    scene.plannerExcludedBridgeBoxes.clear();
    scene.regionBoxes.clear();
    bool includeBoxFound = false;
    for (Entity& entity : entities) {
        if (entity.name.starts_with(PLANNER_EXCLUDED_BRIDGE_NAME_PREFIX)) {
            scene.plannerExcludedBridgeBoxes.emplace_back(
                entity.id, entity.name, entity.position, entity.scale.data, entity.rotation, entity.type);
            continue;
        }
        if (entity.type.data == REGION_TYPE) {
            if (entity.regionMask != 0) {
                scene.regionBoxes.emplace_back(entity.id, entity.name, entity.position, entity.scale.data,
                    entity.rotation, entity.type, entity.regionMask);
            }
            continue;
        }
        if (entity.id == "48b22d0153942122" && abs(entity.position.x - -26.9811001) < 0.1) {
            entity.type.data = INCLUDE_TYPE; // Workaround for bug in Sapienza's include box
        }
        if (entity.type.data == INCLUDE_TYPE) {
            std::string id = entity.id;
            std::string name = entity.name;
            Vec3 p = entity.position;
            Vec3 s = entity.scale.data;
            Rotation r = entity.rotation;
            PfBoxType type = entity.type;
            if (scene.includeBox.id.empty()) {
                scene.includeBox = {id, name, p, s, r, type};
            } else {
                // Set scene.includeBox pos, scale, and rotation to be the span of the two boxes
                float minX = std::min(scene.includeBox.pos.x - scene.includeBox.scale.x / 2.0f, p.x - s.x / 2.0f);
                float minY = std::min(scene.includeBox.pos.y - scene.includeBox.scale.y / 2.0f, p.y - s.y / 2.0f);
                float minZ = std::min(scene.includeBox.pos.z - scene.includeBox.scale.z / 2.0f, p.z - s.z / 2.0f);
                float maxX = std::max(scene.includeBox.pos.x + scene.includeBox.scale.x / 2.0f, p.x + s.x / 2.0f);
                float maxY = std::max(scene.includeBox.pos.y + scene.includeBox.scale.y / 2.0f, p.y + s.y / 2.0f);
                float maxZ = std::max(scene.includeBox.pos.z + scene.includeBox.scale.z / 2.0f, p.z + s.z / 2.0f);

                scene.includeBox.pos = {(minX + maxX) / 2.0f, (minY + maxY) / 2.0f, (minZ + maxZ) / 2.0f};
                scene.includeBox.scale = {maxX - minX, maxY - minY, maxZ - minZ};
                scene.includeBox.rotation = {0, 0, 0, 1};
            }
            includeBoxFound = true;
        }
        if (entity.type.data == EXCLUDE_TYPE) {
            std::string id = entity.id;
            std::string name = entity.name;
            Vec3 p = entity.position;
            Vec3 s = entity.scale.data;
            Rotation r = entity.rotation;
            PfBoxType type = entity.type;
            scene.exclusionBoxes.emplace_back(id, name, p, s, r, type);
        }
    }
    if (!includeBoxFound) {
        Vec3 pos(0, 0, 0);
        Vec3 scale(1000, 1000, 1000);
        Rotation r;
        std::string id = NO_INCLUDE_BOX_FOUND;
        std::string name;
        PfBoxType type;
        type.type = "EPathFinderBoxType";
        type.data = INCLUDE_TYPE;
        scene.includeBox = {id, name, pos, scale, r, type};
    }
}

Json::Gates::Gates(simdjson::ondemand::array gatesJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> gateJsonResult : gatesJson) {
        simdjson::ondemand::value gateJson = gateJsonResult.value();
        Gate gate;
        gate.readJson(gateJson.get_object().value());
        gates.push_back(gate);
    }
}

void Json::Room::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    position.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    roomExtentMin.writeJson(f, "roomExtentMin");
    f << ",";
    roomExtentMax.writeJson(f, "roomExtentMax");
    if (isOutside) {
        f << R"(,"isOutside":)" << (*isOutside ? "true" : "false");
    }
    f << "}";
}

void Json::Room::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    const simdjson::ondemand::object positionJson = json["position"];
    position.readJson(positionJson);
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
    if (bool outside = false; json["isOutside"].get_bool().get(outside) == simdjson::SUCCESS) {
        isOutside = outside;
    }
    if (json["roomExtentMin"].error() == simdjson::SUCCESS) {
        roomExtentMin.readJson(json["roomExtentMin"]);
    }
    if (json["roomExtentMax"].error() == simdjson::SUCCESS) {
        roomExtentMax.readJson(json["roomExtentMax"]);
    }
}

Json::Rooms::Rooms(simdjson::ondemand::array roomsJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> roomJsonResult : roomsJson) {
        simdjson::ondemand::value roomJson = roomJsonResult.value();
        Room room;
        room.readJson(roomJson.get_object().value());
        rooms.push_back(room);
    }
}

void Json::Gate::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    position.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    bboxCenter.writeJson(f, "bboxCenter");
    f << ",";
    bboxHalfSize.writeJson(f, "bboxHalfSize");
    const auto writeSide = [&f](const std::string& name, const Side& side) {
        if (!side.room.empty()) {
            f << R"(,"room)" << name << R"(":")" << escaped(side.room) << '"';
        }
        f << R"(,"fadeAngles)" << name << R"(":{"x":)" << side.fadeAngleMin << R"(,"y":)" << side.fadeAngleMax
          << R"(},"fadeLength)" << name << R"(":)" << side.fadeLength << R"(,"fadeStart)" << name << R"(":)"
          << side.fadeStart;
    };
    writeSide("Left", left);
    writeSide("Right", right);
    f << R"(,"disableCulling":)" << (disableCulling ? "true" : "false") << "}";
}

void Json::Gate::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    const simdjson::ondemand::object positionJson = json["position"];
    position.readJson(positionJson);
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
    if (json["bboxCenter"].error() == simdjson::SUCCESS) {
        bboxCenter.readJson(json["bboxCenter"]);
    }
    if (json["bboxHalfSize"].error() == simdjson::SUCCESS) {
        bboxHalfSize.readJson(json["bboxHalfSize"]);
    }
    // Optional: scenes extracted before these fields existed don't have them.
    const auto readSide = [&json](const std::string& name, Side& side) {
        if (std::string_view room; json["room" + name].get_string().get(room) == simdjson::SUCCESS) {
            side.room = std::string(room);
        }
        double value;
        if (simdjson::ondemand::object angles;
            json["fadeAngles" + name].get_object().get(angles) == simdjson::SUCCESS) {
            if (angles["x"].get_double().get(value) == simdjson::SUCCESS) {
                side.fadeAngleMin = static_cast<float>(value);
            }
            if (angles["y"].get_double().get(value) == simdjson::SUCCESS) {
                side.fadeAngleMax = static_cast<float>(value);
            }
        }
        if (json["fadeLength" + name].get_double().get(value) == simdjson::SUCCESS) {
            side.fadeLength = static_cast<float>(value);
        }
        if (json["fadeStart" + name].get_double().get(value) == simdjson::SUCCESS) {
            side.fadeStart = static_cast<float>(value);
        }
    };
    readSide("Left", left);
    readSide("Right", right);
    if (bool value; json["disableCulling"].get_bool().get(value) == simdjson::SUCCESS) {
        disableCulling = value;
    }
}

void Json::RoomVolume::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(","room":")" << escaped(room)
      << R"(","isInclude":)" << (isInclude ? "true" : "false") << ",";
    position.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    size.writeJson(f, "size");
    f << "}";
}

void Json::RoomVolume::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    room = getValue(json, "room");
    isInclude = json["isInclude"].get_bool().value();
    const simdjson::ondemand::object positionJson = json["position"];
    position.readJson(positionJson);
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
    size.readJson(json["size"]);
}

Json::RoomVolumes::RoomVolumes(simdjson::ondemand::array roomVolumesJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> volumeJson : roomVolumesJson) {
        RoomVolume volume;
        volume.readJson(volumeJson.get_object().value());
        roomVolumes.push_back(volume);
    }
}

void Json::AiAreaWorld::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name);
    f << R"(",)";
    rotation.writeJson(f);
    f << "}";
}

void Json::AiAreaWorld::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
}

Json::AiAreaWorlds::AiAreaWorlds(simdjson::ondemand::array aiAreaWorldsJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> aiAreaWorldJsonResult : aiAreaWorldsJson) {
        simdjson::ondemand::value aiAreaWorldJson = aiAreaWorldJsonResult.value();
        AiAreaWorld aiAreaWorld;
        aiAreaWorld.readJson(aiAreaWorldJson.get_object().value());
        aiAreaWorlds.push_back(aiAreaWorld);
    }
}

void Json::ParentData::writeJson(std::ostream& f) const {
    f << R"("data":{"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(","source":")" << escaped(source)
      << R"(","type":")" << escaped(type) << R"("})";
}

void Json::ParentData::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    source = getValue(json, "source");
    type = getValue(json, "type");
}

void Json::Parent::writeJson(std::ostream& f) const {
    f << R"("parent":{"type":")" << escaped(type) << R"(",)";
    if (hasData) {
        data.writeJson(f);
    } else {
        f << R"("data":null)";
    }
    f << "}";
}

void Json::Parent::readJson(simdjson::ondemand::object json) {
    type = getValue(json, "type");
    simdjson::ondemand::value dataJson = json["data"];
    hasData = !dataJson.is_null();
    data = {};
    if (hasData) {
        data.readJson(dataJson.get_object());
    }
}

void Json::AiArea::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    rotation.writeJson(f);
    f << R"(,"logicalParent":[)";
    auto separator = "";
    for (auto logicalParent : logicalParents) {
        f << separator;
        f << R"(")" << escaped(logicalParent) << R"(")";
        separator = ",";
    }
    f << R"(],"areaVolumeNames":[)";
    separator = "";
    for (auto areaVolumeName : areaVolumeNames) {
        f << separator;
        f << R"(")" << escaped(areaVolumeName) << R"(")";
        separator = ",";
    }
    f << R"(],)";
    parent.writeJson(f);
    f << "}";
}

void Json::AiArea::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    const simdjson::ondemand::object rotationJson = json["rotation"];
    rotation.readJson(rotationJson);
    logicalParents.clear();
    for (simdjson::ondemand::array logicalParentsJson = json["logicalParent"];
        auto logicalParentJson : logicalParentsJson) {
        logicalParents.push_back(std::string{std::string_view(logicalParentJson)});
    }
    areaVolumeNames.clear();
    for (simdjson::ondemand::array areaVolumeNamesJson = json["areaVolumeNames"];
        auto areaVolumeNameJson : areaVolumeNamesJson) {
        areaVolumeNames.push_back(std::string{std::string_view(areaVolumeNameJson)});
    }
    const simdjson::ondemand::object parentJson = json["parent"];
    parent.readJson(parentJson);
}

Json::AiAreas::AiAreas(simdjson::ondemand::array aiAreasJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> aiAreaJsonResult : aiAreasJson) {
        simdjson::ondemand::value aiAreaJson = aiAreaJsonResult.value();
        AiArea aiArea;
        aiArea.readJson(aiAreaJson.get_object().value());
        aiAreas.push_back(aiArea);
    }
}
void Json::Inclusions::writeJson(std::ostream& f) const {
    f << R"({"type":")" << escaped(type) << R"(","data":[)";
    auto separator = "";
    for (const std::string& dataItem : data) {
        f << separator << '"' << escaped(dataItem) << '"';
        separator = ",";
    }
    f << "]}";
}

void Json::Inclusions::readJson(simdjson::ondemand::object json) {
    type = getValue(json, "type");
    data.clear();
    for (simdjson::ondemand::array dataJson = json["data"]; auto dataItemJson : dataJson) {
        data.push_back(std::string{std::string_view(dataItemJson)});
    }
}

void Json::MapSpaceConfig::writeJson(std::ostream& f) const {
    f << R"({"id":")" << id << R"(","name":")" << name << R"(","inclusions":)";
    inclusions.writeJson(f);
    if (bounds) {
        f << R"(,"bounds":{"min":{"x":)" << bounds->minX << R"(,"y":)" << bounds->minY << R"(},"max":{"x":)"
          << bounds->maxX << R"(,"y":)" << bounds->maxY << "}}";
    }
    f << R"(})";
}

void Json::MapSpaceConfig::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    inclusions.readJson(json["inclusions"]);
    bounds.reset();
    if (simdjson::ondemand::object boundsJson; json["bounds"].get_object().get(boundsJson) == simdjson::SUCCESS) {
        MapBounds read{};
        simdjson::ondemand::object minimum = boundsJson["min"];
        read.minX = static_cast<float>(double(minimum["x"]));
        read.minY = static_cast<float>(double(minimum["y"]));
        simdjson::ondemand::object maximum = boundsJson["max"];
        read.maxX = static_cast<float>(double(maximum["x"]));
        read.maxY = static_cast<float>(double(maximum["y"]));
        bounds = read;
    }
}

Json::MapSpaceConfigs::MapSpaceConfigs(simdjson::ondemand::array mapSpaceConfigsJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> mapSpaceConfigJsonResult : mapSpaceConfigsJson) {
        simdjson::ondemand::value mapSpaceConfigJson = mapSpaceConfigJsonResult.value();
        MapSpaceConfig mapSpaceConfig;
        mapSpaceConfig.readJson(mapSpaceConfigJson.get_object().value());
        mapSpaceConfigs.push_back(mapSpaceConfig);
    }
}

void Json::UIControl::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name)
      << R"(","m_sClassName":{"type":"ZString","value":")" << escaped(className) << R"("}})";
}

void Json::UIControl::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    className.clear();
    // The Editor writes the property like its entity details do: {"type":"ZString","value":"..."}, with a null value
    // when the property could not be read.
    if (simdjson::ondemand::object classNameJson;
        json["m_sClassName"].get_object().get(classNameJson) == simdjson::SUCCESS) {
        if (std::string_view value; classNameJson["value"].get_string().get(value) == simdjson::SUCCESS) {
            className = std::string(value);
        }
    }
}

Json::UIControls::UIControls(simdjson::ondemand::array uiControlsJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> uiControlJsonResult : uiControlsJson) {
        simdjson::ondemand::value uiControlJson = uiControlJsonResult.value();
        UIControl uiControl;
        uiControl.readJson(uiControlJson.get_object().value());
        uiControls.push_back(uiControl);
    }
}

Json::VolumeBoxes::VolumeBoxes(simdjson::ondemand::array volumeBoxesJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> volumeBoxJsonResult : volumeBoxesJson) {
        simdjson::ondemand::value volumeBoxJson = volumeBoxJsonResult.value();
        Entity volumeBox;
        volumeBox.readJson(volumeBoxJson.get_object().value());
        volumeBoxes.push_back(volumeBox);
    }
}

void Json::Radius::writeJson(std::ostream& f) const {
    f << R"("radius":{"type":")" << escaped(type) << R"(","data":")" << data << R"("})";
}

void Json::Radius::readJson(simdjson::ondemand::object json) {
    type = getValue(json, "type");
    data = getValue(json, "data");
}

void Json::VolumeSphere::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    position.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << ",";
    radius.writeJson(f);
    f << "}";
}

void Json::VolumeSphere::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    position.readJson(json["position"]);
    rotation.readJson(json["rotation"]);
    if (json["radius"].error() == simdjson::SUCCESS) {
        radius.readJson(json["radius"]);
    }
}

Json::VolumeSpheres::VolumeSpheres(simdjson::ondemand::array volumeSpheresJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> volumeSphereJsonResult : volumeSpheresJson) {
        simdjson::ondemand::value volumeSphereJson = volumeSphereJsonResult.value();
        VolumeSphere volumeSphere;
        volumeSphere.readJson(volumeSphereJson.get_object().value());
        volumeSpheres.push_back(volumeSphere);
    }
}

void Json::PfSeedPoint::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    pos.writeJson(f);
    f << ",";
    rotation.writeJson(f);
    f << "}";
}

Json::PfSeedPoints::PfSeedPoints(simdjson::ondemand::array pfSeedPoints) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> entityJsonResult : pfSeedPoints) {
        simdjson::ondemand::value entityJson = entityJsonResult.value();
        Entity entity;
        entity.readJson(entityJson.get_object().value());
        entities.push_back(entity);
    }
}

std::vector<Json::PfSeedPoint> Json::PfSeedPoints::readPfSeedPoints() const {
    std::vector<PfSeedPoint> pfSeedPoints;
    for (const Entity& entity : entities) {
        std::string id = entity.id;
        std::string name = entity.name;
        Vec3 p = entity.position;
        Rotation r = entity.rotation;
        pfSeedPoints.emplace_back(id, name, p, r);
    }
    return pfSeedPoints;
}

namespace {
    template <typename Enum> using EnumNames = std::initializer_list<std::pair<Enum, std::string_view>>;

    const EnumNames<ECrowdFlowCandidates> crowdFlowCandidatesNames = {
        {ECrowdFlowCandidates::NONE, "NONE"},
        {ECrowdFlowCandidates::EVERYONE, "EVERYONE"},
        {ECrowdFlowCandidates::SPAWNED_ON_FLOW, "SPAWNED_ON_FLOW"},
    };

    const EnumNames<TeleportActionType> teleportActionNames = {
        {TeleportActionType::STAY, "STAY"},
        {TeleportActionType::TELEPORT, "TELEPORT"},
        {TeleportActionType::LEAVE_CROWD, "LEAVE_CROWD"},
    };

    template <typename Enum>
    void readEnum(simdjson::ondemand::object& json, const char* field, const EnumNames<Enum>& names, Enum& out) {
        std::string_view text;
        if (json[field].get_string().get(text) != simdjson::SUCCESS) {
            Logger::log(NK_ERROR, "Field: %s is missing or not a string.", field);
            return;
        }
        for (const auto& [value, name] : names) {
            if (name == text) {
                out = value;
                return;
            }
        }
        Logger::log(NK_ERROR, "Field: %s has unknown value '%s'.", field, std::string(text).c_str());
    }

    template <typename Enum> void writeEnum(std::ostream& f, const EnumNames<Enum>& names, const Enum value) {
        for (const auto& [candidate, name] : names) {
            if (candidate == value) {
                f << R"(")" << name << R"(")";
                return;
            }
        }
        f << "null";
    }

    template <typename T> void readObject(simdjson::ondemand::object& json, const char* field, T& out) {
        simdjson::ondemand::object objectJson;
        if (json[field].get_object().get(objectJson) != simdjson::SUCCESS) {
            Logger::log(NK_ERROR, "Field: %s is missing or not an object.", field);
            return;
        }
        out.readJson(objectJson);
    }

    template <typename T> std::optional<T> readNullableObject(simdjson::ondemand::object& json, const char* field) {
        simdjson::ondemand::value valueJson;
        if (json[field].get(valueJson) == simdjson::SUCCESS) {
            if (bool isNull; valueJson.is_null().get(isNull) == simdjson::SUCCESS && isNull) {
                return std::nullopt;
            }
            if (simdjson::ondemand::object objectJson; valueJson.get_object().get(objectJson) == simdjson::SUCCESS) {
                T item;
                item.readJson(objectJson);
                return item;
            }
        }
        Logger::log(NK_ERROR, "Field: %s is missing or not an object or null.", field);
        return std::nullopt;
    }

    template <typename T> std::vector<T> readArray(simdjson::ondemand::object& json, const char* field) {
        std::vector<T> items;
        simdjson::ondemand::array arrayJson;
        if (json[field].get_array().get(arrayJson) != simdjson::SUCCESS) {
            Logger::log(NK_ERROR, "Field: %s is missing or not an array.", field);
            return items;
        }
        for (auto itemResult : arrayJson) {
            simdjson::ondemand::object itemJson;
            if (itemResult.get_object().get(itemJson) == simdjson::SUCCESS) {
                T item;
                item.readJson(itemJson);
                items.push_back(item);
            } else {
                Logger::log(NK_ERROR, "Field: %s has a non-object entry, skipping it.", field);
            }
        }
        return items;
    }

    std::vector<size_t> readIndexArray(
        simdjson::ondemand::object& json, const char* field, const bool required = true) {
        std::vector<size_t> indices;
        simdjson::ondemand::array arrayJson;
        if (json[field].get_array().get(arrayJson) != simdjson::SUCCESS) {
            if (required) {
                Logger::log(NK_ERROR, "Field: %s is missing or not an array.", field);
            }
            return indices;
        }
        for (auto indexResult : arrayJson) {
            if (uint64_t index; indexResult.get_uint64().get(index) == simdjson::SUCCESS) {
                indices.push_back(static_cast<size_t>(index));
            } else {
                Logger::log(NK_ERROR, "Field: %s has a non-index entry, skipping it.", field);
            }
        }
        return indices;
    }

    void writeIndexArray(std::ostream& f, const char* key, const std::vector<size_t>& indices) {
        f << R"(,")" << Json::escaped(key) << R"(":[)";
        auto separator = "";
        for (const size_t index : indices) {
            f << separator << index;
            separator = ",";
        }
        f << "]";
    }

    void writeVec3(std::ostream& f, const Json::Vec3& vec) {
        f << R"({"x":)" << vec.x << R"(,"y":)" << vec.y << R"(,"z":)" << vec.z << "}";
    }

    void writePoints(std::ostream& f, const std::vector<Json::Vec3>& points) {
        f << R"("points":[)";
        auto separator = "";
        for (const auto& point : points) {
            f << separator;
            writeVec3(f, point);
            separator = ",";
        }
        f << "]";
    }

    template <typename T> void writeArray(std::ostream& f, const char* key, const std::vector<T>& items) {
        f << R"(,")" << Json::escaped(key) << R"(":[)";
        auto separator = "";
        for (const auto& item : items) {
            f << separator;
            item.writeJson(f);
            separator = ",";
        }
        f << "]";
    }

    void writeOptionalBox(std::ostream& f, const char* key, const std::optional<Json::Entity>& box) {
        f << R"(")" << Json::escaped(key) << R"(":)";
        if (box) {
            box->writeJson(f);
        } else {
            f << "null";
        }
    }
} // namespace

void Json::Transform::readJson(simdjson::ondemand::object json) {
    readObject(json, "x", x);
    readObject(json, "y", y);
    readObject(json, "z", z);
    readObject(json, "t", t);
}

void Json::Transform::writeJson(std::ostream& f) const {
    f << R"("transform":{)";
    x.writeJson(f, "x");
    f << ",";
    y.writeJson(f, "y");
    f << ",";
    z.writeJson(f, "z");
    f << ",";
    t.writeJson(f, "t");
    f << "}";
}

void Json::CrowdEntityIdentity::readJson(simdjson::ondemand::object json) {
    id = getValue(json, "id");
    name = getValue(json, "name");
    if (std::string_view tbluJson; json["tblu"].get_string().get(tbluJson) == simdjson::SUCCESS) {
        tblu = tbluJson;
    }
}

void Json::CrowdEntityIdentity::writeJson(std::ostream& f) const {
    f << R"("id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(",)";
    if (!tblu.empty()) {
        f << R"("tblu":")" << escaped(tblu) << R"(",)";
    }
}

void Json::VolumeShape::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    points = readArray<Vec3>(json, "points");
    extrusionHeight = getValue(json, "extrusionHeight");
    flipSurfaceNormal = getValue(json, "flipSurfaceNormal");
    closed = getValue(json, "closed");
}

void Json::VolumeShape::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << ",";
    writePoints(f, points);
    f << R"(,"extrusionHeight":)" << extrusionHeight << R"(,"flipSurfaceNormal":)"
      << (flipSurfaceNormal ? "true" : "false") << R"(,"closed":)" << (closed ? "true" : "false") << "}";
}

Json::VolumeShapes::VolumeShapes(simdjson::ondemand::array volumeShapesJson) {
    for (auto volumeShapeJsonResult : volumeShapesJson) {
        VolumeShape volumeShape;
        volumeShape.readJson(volumeShapeJsonResult.get_object().value());
        volumeShapes.push_back(volumeShape);
    }
}

void Json::ScatterPrimitive::readJson(simdjson::ondemand::object json) {
    prim = getValue(json, "prim");
    minSize = getValue(json, "minSize");
    maxSize = getValue(json, "maxSize");
    weight = getValue(json, "weight");
    readObject(json, "baseRotation", baseRotation);
    readObject(json, "randomRotation", randomRotation);
}

void Json::ScatterPrimitive::writeJson(std::ostream& f) const {
    const auto writeVector = [&f](const char* name, const Vec3& value) {
        f << ",\"" << name << R"(":{"x":)" << value.x << R"(,"y":)" << value.y << R"(,"z":)" << value.z << "}";
    };
    f << R"({"prim":")" << escaped(prim) << R"(","minSize":)" << minSize << R"(,"maxSize":)" << maxSize
      << R"(,"weight":)" << weight;
    writeVector("baseRotation", baseRotation);
    writeVector("randomRotation", randomRotation);
    f << "}";
}

void Json::ScatterMaterial::readJson(simdjson::ondemand::object json) {
    density = getValue(json, "density");
    cutoffDistance = getValue(json, "cutoffDistance");
    scaleBeginDistance = getValue(json, "scaleBeginDistance");
    surfaceAdherence = getValue(json, "surfaceAdherence");
    bend = getValue(json, "bend");
    bendConstraint = getValue(json, "bendConstraint");
    primitives = readArray<ScatterPrimitive>(json, "primitives");
}

void Json::ScatterMaterial::writeJson(std::ostream& f) const {
    f << R"({"density":)" << density << R"(,"cutoffDistance":)" << cutoffDistance << R"(,"scaleBeginDistance":)"
      << scaleBeginDistance << R"(,"surfaceAdherence":)" << surfaceAdherence << R"(,"bend":)"
      << (bend ? "true" : "false") << R"(,"bendConstraint":)" << bendConstraint << R"(,"primitives":[)";
    auto separator = "";
    for (const ScatterPrimitive& primitive : primitives) {
        f << separator;
        primitive.writeJson(f);
        separator = ",";
    }
    f << "]}";
}

void Json::Scatter::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    readObject(json, "halfSize", halfSize);
    scatterData = getValue(json, "scatterData");
    if (simdjson::ondemand::object instance; json["instance"].get_object().get(instance) == simdjson::SUCCESS) {
        instanceId = getValue(instance, "id");
        instanceName = getValue(instance, "name");
    }
    if (uint64_t value; json["seed"].get_uint64().get(value) == simdjson::SUCCESS) {
        seed = static_cast<unsigned int>(value);
    }
    if (simdjson::ondemand::array array; json["materials"].get_array().get(array) == simdjson::SUCCESS) {
        for (auto materialJson : array) {
            ScatterMaterial material;
            material.readJson(materialJson.get_object().value());
            materials.push_back(material);
        }
    }
    if (bool value; json["convertedFromScda"].get_bool().get(value) == simdjson::SUCCESS) {
        convertedFromScda = value;
    }
}

void Json::Scatter::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"halfSize":{"x":)" << halfSize.x << R"(,"y":)" << halfSize.y << R"(,"z":)" << halfSize.z
      << R"(},"scatterData":")" << escaped(scatterData) << R"(","seed":)" << seed;
    if (!instanceId.empty()) {
        f << R"(,"instance":{"id":")" << escaped(instanceId) << R"(","name":")" << escaped(instanceName) << R"("})";
    }
    f << R"(,"materials":[)";
    auto separator = "";
    for (const ScatterMaterial& material : materials) {
        f << separator;
        material.writeJson(f);
        separator = ",";
    }
    f << "]";
    if (convertedFromScda) {
        f << R"(,"convertedFromScda":true)";
    }
    f << "}";
}

Json::Scatters::Scatters(simdjson::ondemand::array scattersJson) {
    for (auto scatterJsonResult : scattersJson) {
        Scatter scatter;
        scatter.readJson(scatterJsonResult.get_object().value());
        scatters.push_back(scatter);
    }
}

void Json::VoxelSpace::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    readObject(json, "globalSize", globalSize);
    if (std::string_view value; json["voxelData"].get_string().get(value) == simdjson::SUCCESS) {
        voxelData = value;
    }
    if (double value; json["voxelSize"].get_double().get(value) == simdjson::SUCCESS) {
        voxelSize = static_cast<float>(value);
    }
    if (simdjson::ondemand::object cellSize; json["svoCellSize"].get_object().get(cellSize) == simdjson::SUCCESS) {
        if (double value; cellSize["x"].get_double().get(value) == simdjson::SUCCESS) {
            svoCellSizeX = static_cast<float>(value);
        }
        if (double value; cellSize["y"].get_double().get(value) == simdjson::SUCCESS) {
            svoCellSizeY = static_cast<float>(value);
        }
    }
}

void Json::VoxelSpace::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"globalSize":{"x":)" << globalSize.x << R"(,"y":)" << globalSize.y << R"(,"z":)" << globalSize.z
      << R"(},"voxelData":")" << escaped(voxelData) << R"(")";
    if (voxelSize) {
        f << R"(,"voxelSize":)" << *voxelSize;
    }
    if (svoCellSizeX && svoCellSizeY) {
        f << R"(,"svoCellSize":{"x":)" << *svoCellSizeX << R"(,"y":)" << *svoCellSizeY << "}";
    }
    f << "}";
}

Json::VoxelSpaces::VoxelSpaces(simdjson::ondemand::array voxelSpacesJson) {
    for (auto voxelSpaceJsonResult : voxelSpacesJson) {
        VoxelSpace voxelSpace;
        voxelSpace.readJson(voxelSpaceJsonResult.get_object().value());
        voxelSpaces.push_back(voxelSpace);
    }
}

namespace {
    std::optional<double> jsonNumber(simdjson::ondemand::value value) {
        if (double number; value.get_double().get(number) == simdjson::SUCCESS) {
            return number;
        }
        return std::nullopt;
    }

    // An SColorRGB as ResourceLib writes it ({"r","g","b"} from 0 to 1) or as an entity's "#rrggbb".
    std::optional<Json::Vec3> jsonColor(simdjson::ondemand::value value) {
        if (std::string_view hex; value.get_string().get(hex) == simdjson::SUCCESS) {
            if (hex.size() >= 7 && hex[0] == '#') {
                const auto channel = [&](const size_t at) {
                    return static_cast<float>(std::stoi(std::string(hex.substr(at, 2)), nullptr, 16)) / 255.0f;
                };
                return Json::Vec3(channel(1), channel(3), channel(5));
            }
            return std::nullopt;
        }
        simdjson::ondemand::object object;
        if (value.get_object().get(object) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        Json::Vec3 color{1, 1, 1};
        for (auto field : object) {
            std::string_view key;
            if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
                continue;
            }
            const std::optional<double> number = jsonNumber(field.value());
            if (!number) {
                continue;
            }
            if (key == "r" || key == "x") {
                color.x = static_cast<float>(*number);
            } else if (key == "g" || key == "y") {
                color.y = static_cast<float>(*number);
            } else if (key == "b" || key == "z") {
                color.z = static_cast<float>(*number);
            }
        }
        return color;
    }

    // The far end of an attenuation vector: its largest component.
    std::optional<float> jsonVectorMax(simdjson::ondemand::value value) {
        simdjson::ondemand::object object;
        if (value.get_object().get(object) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        std::optional<float> largest;
        for (auto field : object) {
            if (const std::optional<double> number = jsonNumber(field.value())) {
                largest = std::max(largest.value_or(static_cast<float>(*number)), static_cast<float>(*number));
            }
        }
        return largest;
    }
} // namespace

void Json::Light::readJson(simdjson::ondemand::object json) {
    // The SDK mod's lights have their properties as {"name":{"type":...,"data":...}}; a saved scene has the fields.
    for (auto field : json) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
            continue;
        }
        simdjson::ondemand::value value = field.value();
        if (key == "id" || key == "name" || key == "tblu") {
            if (std::string_view text; value.get_string().get(text) == simdjson::SUCCESS) {
                (key == "id" ? id : key == "name" ? name : tblu) = text;
            }
        } else if (key == "transform") {
            if (simdjson::ondemand::object object; value.get_object().get(object) == simdjson::SUCCESS) {
                transform.readJson(object);
            }
        } else if (key == "lightType") {
            if (std::string_view text; value.get_string().get(text) == simdjson::SUCCESS) {
                lightType = text;
            }
        } else if (key == "color") {
            if (const std::optional<Vec3> parsed = jsonColor(value)) {
                color = *parsed;
            }
        } else if (key == "power" || key == "range" || key == "coneAngle" || key == "coneInnerAngle" ||
            key == "aspect" || key == "capsuleHeight") {
            if (const std::optional<double> number = jsonNumber(value)) {
                (key == "power"                   ? power
                        : key == "range"          ? range
                        : key == "coneAngle"      ? coneAngle
                        : key == "coneInnerAngle" ? coneInnerAngle
                        : key == "aspect"         ? aspect
                                                  : capsuleHeight) = static_cast<float>(*number);
            }
        } else if (key == "boxSize") {
            if (simdjson::ondemand::object object; value.get_object().get(object) == simdjson::SUCCESS) {
                boxSize.readJson(object);
            }
        } else if (key == "visible" || key == "special" || key == "castsShadows") {
            if (bool flag; value.get_bool().get(flag) == simdjson::SUCCESS) {
                (key == "visible" ? visible : key == "special" ? special : castsShadows) = flag;
            }
        } else if (key == "properties") {
            simdjson::ondemand::object properties;
            if (value.get_object().get(properties) != simdjson::SUCCESS) {
                continue;
            }
            for (auto property : properties) {
                std::string_view propertyName;
                simdjson::ondemand::object propertyObject;
                if (property.unescaped_key().get(propertyName) != simdjson::SUCCESS ||
                    property.value().get_object().get(propertyObject) != simdjson::SUCCESS) {
                    continue;
                }
                simdjson::ondemand::value data;
                if (propertyObject["data"].get(data) != simdjson::SUCCESS) {
                    continue;
                }
                if (propertyName == "m_eLightType") {
                    if (std::string_view text; data.get_string().get(text) == simdjson::SUCCESS) {
                        lightType = text;
                    }
                } else if (propertyName == "m_diffuseColor") {
                    if (const std::optional<Vec3> parsed = jsonColor(data)) {
                        color = *parsed;
                    }
                } else if (propertyName == "m_fDiffusePower") {
                    if (const std::optional<double> number = jsonNumber(data)) {
                        power = static_cast<float>(*number);
                    }
                } else if (propertyName == "m_vFarAttenuation") {
                    if (const std::optional<float> farEnd = jsonVectorMax(data)) {
                        range = *farEnd;
                    }
                } else if (propertyName == "m_vAngularAttenuation") {
                    // The half angles, in radians, where a spot starts to fade (x) and where it ends (y).
                    simdjson::ondemand::object angles;
                    if (data.get_object().get(angles) == simdjson::SUCCESS) {
                        constexpr double degreesPerHalfRadian = 360.0 / 3.14159265358979323846;
                        for (auto angle : angles) {
                            std::string_view axis;
                            const std::optional<double> number = angle.unescaped_key().get(axis) == simdjson::SUCCESS
                                ? jsonNumber(angle.value())
                                : std::nullopt;
                            if (number && axis == "x") {
                                coneInnerAngle = static_cast<float>(*number * degreesPerHalfRadian);
                            } else if (number && axis == "y") {
                                coneAngle = static_cast<float>(*number * degreesPerHalfRadian);
                            }
                        }
                    }
                } else if (propertyName == "m_vBoxSize") {
                    simdjson::ondemand::object size;
                    if (data.get_object().get(size) == simdjson::SUCCESS) {
                        boxSize.readJson(size);
                    }
                } else if (propertyName == "m_bVisible" || propertyName == "m_bCastShadows") {
                    if (bool flag; data.get_bool().get(flag) == simdjson::SUCCESS) {
                        (propertyName == "m_bVisible" ? visible : castsShadows) = flag;
                    }
                } else if (propertyName == "m_fAspectXByY" || propertyName == "m_fCapsuleHeight") {
                    if (const std::optional<double> number = jsonNumber(data)) {
                        (propertyName == "m_fAspectXByY" ? aspect : capsuleHeight) = static_cast<float>(*number);
                    }
                } else if (propertyName == "m_bGIOnlyLight" || propertyName == "m_bCutsceneLight" ||
                    propertyName == "m_bSmolderOnlyLight" || propertyName == "m_bVolumetricOnlyLight") {
                    if (bool flag; data.get_bool().get(flag) == simdjson::SUCCESS) {
                        special = special || flag;
                    }
                }
            }
        }
    }
}

void Json::Light::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"lightType":")" << escaped(lightType) << R"(",)";
    color.writeJson(f, "color");
    f << R"(,"power":)" << power << R"(,"range":)" << range << R"(,"coneAngle":)" << coneAngle
      << R"(,"coneInnerAngle":)" << coneInnerAngle << ",";
    boxSize.writeJson(f, "boxSize");
    f << R"(,"visible":)" << (visible ? "true" : "false") << R"(,"aspect":)" << aspect << R"(,"capsuleHeight":)"
      << capsuleHeight << R"(,"special":)" << (special ? "true" : "false") << R"(,"castsShadows":)"
      << (castsShadows ? "true" : "false") << "}";
}

Json::Lights::Lights(simdjson::ondemand::array lightsJson) {
    for (auto lightJsonResult : lightsJson) {
        Light light;
        light.readJson(lightJsonResult.get_object().value());
        lights.push_back(light);
    }
}

void Json::Terrain::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    if (std::string_view value; json["terrainData"].get_string().get(value) == simdjson::SUCCESS) {
        terrainData = value;
    }
    if (uint64_t value; json["chunksX"].get_uint64().get(value) == simdjson::SUCCESS) {
        chunksX = static_cast<unsigned int>(value);
    }
    if (uint64_t value; json["chunksY"].get_uint64().get(value) == simdjson::SUCCESS) {
        chunksY = static_cast<unsigned int>(value);
    }
    if (double value; json["pointDistance"].get_double().get(value) == simdjson::SUCCESS) {
        pointDistance = static_cast<float>(value);
    }
    if (double value; json["collisionPointDistance"].get_double().get(value) == simdjson::SUCCESS) {
        collisionPointDistance = static_cast<float>(value);
    }
    if (bool value; json["hasCollision"].get_bool().get(value) == simdjson::SUCCESS) {
        hasCollision = value;
    }
}

void Json::Terrain::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"terrainData":")" << escaped(terrainData) << R"(","chunksX":)" << chunksX << R"(,"chunksY":)" << chunksY
      << R"(,"pointDistance":)" << pointDistance << R"(,"collisionPointDistance":)" << collisionPointDistance
      << R"(,"hasCollision":)" << (hasCollision ? "true" : "false") << "}";
}

Json::Terrains::Terrains(simdjson::ondemand::array terrainsJson) {
    for (auto terrainJsonResult : terrainsJson) {
        Terrain terrain;
        terrain.readJson(terrainJsonResult.get_object().value());
        terrains.push_back(terrain);
    }
}

void Json::ActorMesh::readJson(simdjson::ondemand::object json) {
    if (std::string_view value; json["primHash"].get_string().get(value) == simdjson::SUCCESS) {
        primHash = value;
    }
    if (std::string_view value; json["name"].get_string().get(value) == simdjson::SUCCESS) {
        name = value;
    }
    // Optional: only the meshes whose materials the outfit changes have them.
    if (simdjson::ondemand::array hashesJson; json["matiHashes"].get_array().get(hashesJson) == simdjson::SUCCESS) {
        for (auto hashJson : hashesJson) {
            matiHashes.emplace_back(std::string_view(hashJson.get_string().value()));
        }
    }
    readObject(json, "transform", transform);
}

void Json::ActorMesh::writeJson(std::ostream& f) const {
    f << R"({"primHash":")" << escaped(primHash) << R"(","name":")" << escaped(name) << R"(",)";
    if (!matiHashes.empty()) {
        f << R"("matiHashes":[)";
        for (size_t i = 0; i < matiHashes.size(); ++i) {
            f << (i ? "," : "") << '"' << escaped(matiHashes[i]) << '"';
        }
        f << "],";
    }
    transform.writeJson(f);
    f << "}";
}

void Json::Actor::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    if (std::string_view value; json["actorName"].get_string().get(value) == simdjson::SUCCESS) {
        actorName = value;
    }
    if (std::string_view value; json["outfit"].get_string().get(value) == simdjson::SUCCESS) {
        outfit = value;
    }
    if (int64_t value; json["charset"].get_int64().get(value) == simdjson::SUCCESS) {
        charset = static_cast<int>(value);
    }
    if (int64_t value; json["variation"].get_int64().get(value) == simdjson::SUCCESS) {
        variation = static_cast<int>(value);
    }
    if (bool value; json["alive"].get_bool().get(value) == simdjson::SUCCESS) {
        alive = value;
    }
    if (int64_t value; json["actorType"].get_int64().get(value) == simdjson::SUCCESS) {
        isGuard = value == 1;
    }
    if (bool value; json["isTarget"].get_bool().get(value) == simdjson::SUCCESS) {
        isTarget = value;
    }
    if (simdjson::ondemand::array meshesJson; json["meshes"].get_array().get(meshesJson) == simdjson::SUCCESS) {
        for (auto meshJson : meshesJson) {
            ActorMesh mesh;
            mesh.readJson(meshJson.get_object().value());
            meshes.push_back(mesh);
        }
    }
}

void Json::Actor::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"actorName":")" << escaped(actorName) << R"(","outfit":")" << escaped(outfit) << R"(","charset":)"
      << charset << R"(,"variation":)" << variation << R"(,"alive":)" << (alive ? "true" : "false")
      << (isGuard ? R"(,"actorType":1)" : "") << (isTarget ? R"(,"isTarget":true)" : "") << R"(,"meshes":[)";
    for (size_t i = 0; i < meshes.size(); ++i) {
        f << (i ? "," : "");
        meshes[i].writeJson(f);
    }
    f << "]}";
}

Json::Actors::Actors(simdjson::ondemand::array actorsJson) {
    for (auto actorJsonResult : actorsJson) {
        Actor actor;
        actor.readJson(actorJsonResult.get_object().value());
        actors.push_back(actor);
    }
}

void Json::Exit::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
}

void Json::Exit::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << "}";
}

Json::Exits::Exits(simdjson::ondemand::array exitsJson) {
    for (auto exitJsonResult : exitsJson) {
        Exit exit;
        exit.readJson(exitJsonResult.get_object().value());
        exits.push_back(exit);
    }
}

namespace {
    constexpr std::array USABLE_TYPES = {"closet", "bodyContainer", "door"};

    int64_t numberOr(simdjson::ondemand::object& json, const char* field, const int64_t fallback) {
        int64_t value = 0;
        return json[field].get_int64().get(value) == simdjson::SUCCESS ? value : fallback;
    }
} // namespace

void Json::Usable::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    treeIndex = numberOr(json, "treeIndex", -1);
    if (std::string_view value; json["type"].get_string().get(value) == simdjson::SUCCESS) {
        if (const auto found = std::ranges::find(USABLE_TYPES, value); found != USABLE_TYPES.end()) {
            type = static_cast<Type>(found - USABLE_TYPES.begin());
        }
    }
    if (simdjson::ondemand::object lidJson; json["lid"].get_object().get(lidJson) == simdjson::SUCCESS) {
        lid.emplace();
        lid->readJson(lidJson);
    }
    if (double value; json["angle"].get_double().get(value) == simdjson::SUCCESS) {
        angle = static_cast<float>(value);
    }
    openDirection = static_cast<int>(numberOr(json, "openDirection", 0));
    initialState = static_cast<int>(numberOr(json, "initialState", 0));
    if (simdjson::ondemand::array leavesJson; json["leaves"].get_array().get(leavesJson) == simdjson::SUCCESS) {
        for (auto leafJson : leavesJson) {
            leaves.emplace_back().readJson(leafJson.get_object().value());
        }
    }
}

void Json::Usable::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    f << R"("treeIndex":)" << treeIndex << R"(,"type":")" << USABLE_TYPES[static_cast<size_t>(type)] << R"(",)";
    transform.writeJson(f);
    if (lid) {
        f << ",";
        lid->writeJson(f, "lid");
    }
    if (type == Type::Door) {
        f << R"(,"angle":)" << angle << R"(,"openDirection":)" << openDirection << R"(,"initialState":)" << initialState
          << R"(,"leaves":[)";
        for (size_t i = 0; i < leaves.size(); ++i) {
            f << (i == 0 ? "" : ",") << R"({"x":)" << leaves[i].x << R"(,"y":)" << leaves[i].y << R"(,"z":)"
              << leaves[i].z << "}";
        }
        f << "]";
    }
    f << "}";
}

Json::Usables::Usables(simdjson::ondemand::array usablesJson) {
    for (auto usableJson : usablesJson) {
        usables.emplace_back().readJson(usableJson.get_object().value());
    }
}

namespace {
    std::string stringOr(simdjson::ondemand::object& json, const char* field, std::string fallback = {}) {
        if (std::string_view value; json[field].get_string().get(value) == simdjson::SUCCESS) {
            return std::string(value);
        }
        return fallback;
    }

    float floatOr(simdjson::ondemand::object& json, const char* field, const float fallback) {
        double value = 0.0;
        return json[field].get_double().get(value) == simdjson::SUCCESS ? static_cast<float>(value) : fallback;
    }

    bool boolOr(simdjson::ondemand::object& json, const char* field, const bool fallback) {
        bool value = false;
        return json[field].get_bool().get(value) == simdjson::SUCCESS ? value : fallback;
    }

    std::vector<std::string> stringsOf(simdjson::ondemand::object& json, const char* field) {
        std::vector<std::string> strings;
        if (simdjson::ondemand::array array; json[field].get_array().get(array) == simdjson::SUCCESS) {
            for (auto item : array) {
                if (std::string_view value; item.get_string().get(value) == simdjson::SUCCESS) {
                    strings.emplace_back(value);
                }
            }
        }
        return strings;
    }

    /// Calls @p read with each object of the array @p field.
    template <typename Read> void forEachObject(simdjson::ondemand::object& json, const char* field, const Read& read) {
        if (simdjson::ondemand::array array; json[field].get_array().get(array) == simdjson::SUCCESS) {
            for (auto item : array) {
                if (simdjson::ondemand::object object; item.get_object().get(object) == simdjson::SUCCESS) {
                    read(object);
                }
            }
        }
    }

    void writeStrings(std::ostream& f, const std::vector<std::string>& strings) {
        f << "[";
        for (size_t i = 0; i < strings.size(); ++i) {
            f << (i == 0 ? "\"" : ",\"") << Json::escaped(strings[i]) << '"';
        }
        f << "]";
    }

    /// The numbers of a property's value: a number, a flag, or the members of a vector or color in their order.
    std::vector<float> valuesOf(simdjson::ondemand::value value) {
        std::vector<float> values;
        simdjson::ondemand::json_type type{};
        if (value.type().get(type) != simdjson::SUCCESS) {
            return values;
        }
        const auto add = [&values](simdjson::ondemand::value member) {
            if (const std::optional<double> number = jsonNumber(member)) {
                values.push_back(static_cast<float>(*number));
            }
        };
        if (type == simdjson::ondemand::json_type::boolean) {
            if (bool flag; value.get_bool().get(flag) == simdjson::SUCCESS) {
                values.push_back(flag ? 1.0f : 0.0f);
            }
        } else if (type == simdjson::ondemand::json_type::number) {
            add(value);
        } else if (type == simdjson::ondemand::json_type::object) {
            for (auto field : value.get_object()) {
                add(field.value());
            }
        } else if (type == simdjson::ondemand::json_type::array) {
            for (auto item : value.get_array()) {
                add(item.value());
            }
        }
        return values;
    }

    Json::RenderSettings::Curves readCurves(simdjson::ondemand::object& json, const char* field) {
        Json::RenderSettings::Curves curves;
        simdjson::ondemand::object curvesJson;
        if (json[field].get_object().get(curvesJson) != simdjson::SUCCESS) {
            return curves;
        }
        for (auto curveJson : curvesJson) {
            std::string_view name;
            simdjson::ondemand::array pieces;
            if (curveJson.unescaped_key().get(name) != simdjson::SUCCESS ||
                curveJson.value().get_array().get(pieces) != simdjson::SUCCESS) {
                continue;
            }
            std::vector<Json::RenderSettings::CurvePiece>& curve = curves[std::string(name)];
            for (auto pieceJson : pieces) {
                const std::vector<float> values = valuesOf(pieceJson.value());
                if (Json::RenderSettings::CurvePiece piece{}; values.size() == piece.size()) {
                    std::ranges::copy(values, piece.begin());
                    curve.push_back(piece);
                }
            }
        }
        return curves;
    }

    void writeCurves(std::ostream& f, const char* field, const Json::RenderSettings::Curves& curves) {
        f << ",\"" << field << "\":{";
        const char* separator = "";
        for (const auto& [name, pieces] : curves) {
            f << separator << '"' << Json::escaped(name) << "\":[";
            for (size_t i = 0; i < pieces.size(); ++i) {
                f << (i == 0 ? "[" : ",[");
                for (size_t k = 0; k < pieces[i].size(); ++k) {
                    f << (k == 0 ? "" : ",") << pieces[i][k];
                }
                f << "]";
            }
            f << "]";
            separator = ",";
        }
        f << "}";
    }
} // namespace

void Json::Behavior::readJson(simdjson::ondemand::object json) {
    id = stringOr(json, "id");
    name = stringOr(json, "name");
    actor = stringOr(json, "actor");
    isInitial = boolOr(json, "isInitial", false);
    conditions = stringsOf(json, "conditions");
    forEachObject(json, "waypoints", [this](simdjson::ondemand::object& waypointJson) {
        Waypoint& waypoint = waypoints.emplace_back();
        waypoint.name = stringOr(waypointJson, "name");
        readObject(waypointJson, "transform", waypoint.transform);
        waypoint.delay = floatOr(waypointJson, "delay", 0.0f);
        waypoint.alignRotation = boolOr(waypointJson, "alignRotation", true);
        waypoint.networks = stringsOf(waypointJson, "networks");
    });
}

void Json::Behavior::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(","actor":")" << escaped(actor)
      << R"(","isInitial":)" << (isInitial ? "true" : "false") << R"(,"conditions":)";
    writeStrings(f, conditions);
    f << R"(,"waypoints":[)";
    for (size_t i = 0; i < waypoints.size(); ++i) {
        const Waypoint& waypoint = waypoints[i];
        f << (i == 0 ? "" : ",") << R"({"name":")" << escaped(waypoint.name) << "\",";
        waypoint.transform.writeJson(f);
        f << R"(,"delay":)" << waypoint.delay << R"(,"alignRotation":)" << (waypoint.alignRotation ? "true" : "false")
          << R"(,"networks":)";
        writeStrings(f, waypoint.networks);
        f << "}";
    }
    f << "]}";
}

void Json::Sequence::readJson(simdjson::ondemand::object json) {
    id = stringOr(json, "id");
    name = stringOr(json, "name");
    loopCount = static_cast<int>(numberOr(json, "loopCount", 1));
    forEachObject(json, "actors", [this](simdjson::ondemand::object& partJson) {
        Part& part = actors.emplace_back();
        part.actor = stringOr(partJson, "actor");
        forEachObject(partJson, "clips", [&part](simdjson::ondemand::object& clipJson) {
            part.clips.push_back({stringOr(clipJson, "animation"), floatOr(clipJson, "start", 0.0f),
                floatOr(clipJson, "duration", 0.0f)});
        });
    });
}

void Json::Sequence::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(","loopCount":)" << loopCount
      << R"(,"actors":[)";
    for (size_t i = 0; i < actors.size(); ++i) {
        f << (i == 0 ? "" : ",") << R"({"actor":")" << escaped(actors[i].actor) << R"(","clips":[)";
        for (size_t k = 0; k < actors[i].clips.size(); ++k) {
            const Clip& clip = actors[i].clips[k];
            f << (k == 0 ? "" : ",") << R"({"animation":")" << escaped(clip.animation) << R"(","start":)" << clip.start
              << R"(,"duration":)" << clip.duration << "}";
        }
        f << "]}";
    }
    f << "]}";
}

std::optional<std::vector<float>> Json::RenderSettings::property(const std::string& propertyName) const {
    const auto found = properties.find(propertyName);
    return found == properties.end() || found->second.empty() ? std::nullopt : std::optional(found->second);
}

void Json::RenderSettings::readJson(simdjson::ondemand::object json) {
    id = stringOr(json, "id");
    name = stringOr(json, "name");
    if (simdjson::ondemand::object propertiesJson;
        json["properties"].get_object().get(propertiesJson) == simdjson::SUCCESS) {
        for (auto propertyJson : propertiesJson) {
            std::string_view key;
            simdjson::ondemand::value value;
            if (propertyJson.unescaped_key().get(key) != simdjson::SUCCESS) {
                continue;
            }
            const std::string propertyName(key);
            if (propertyJson.value().get(value) != simdjson::SUCCESS) {
                continue;
            }
            // NavKitSDKMod sends a property as {"type":...,"data":...}, and a saved scene has the numbers.
            if (simdjson::ondemand::object typed; value.get_object().get(typed) == simdjson::SUCCESS) {
                if (typed["data"].get(value) != simdjson::SUCCESS) {
                    continue;
                }
            }
            properties[propertyName] = valuesOf(value);
        }
    }
    nearCurves = readCurves(json, "nearCurves");
    farCurves = readCurves(json, "farCurves");
}

void Json::RenderSettings::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << R"(","properties":{)";
    const char* separator = "";
    for (const auto& [propertyName, values] : properties) {
        f << separator << '"' << escaped(propertyName) << "\":[";
        for (size_t i = 0; i < values.size(); ++i) {
            f << (i == 0 ? "" : ",") << values[i];
        }
        f << "]";
        separator = ",";
    }
    f << "}";
    writeCurves(f, "nearCurves", nearCurves);
    writeCurves(f, "farCurves", farCurves);
    f << "}";
}

void Json::FogBox::readJson(simdjson::ondemand::object json) {
    id = stringOr(json, "id");
    name = stringOr(json, "name");
    readObject(json, "transform", transform);
    readObject(json, "size", size);
    readObject(json, "fadePositive", fadePositive);
    readObject(json, "fadeNegative", fadeNegative);
    isNegative = boolOr(json, "isNegative", false);
}

void Json::FogBox::writeJson(std::ostream& f) const {
    f << R"({"id":")" << escaped(id) << R"(","name":")" << escaped(name) << "\",";
    transform.writeJson(f);
    f << ",";
    size.writeJson(f, "size");
    f << ",";
    fadePositive.writeJson(f, "fadePositive");
    f << ",";
    fadeNegative.writeJson(f, "fadeNegative");
    f << R"(,"isNegative":)" << (isNegative ? "true" : "false") << "}";
}

const char* Json::teleportActionName(const TeleportActionType action) {
    switch (action) {
    case TeleportActionType::TELEPORT:
        return "TELEPORT";
    case TeleportActionType::LEAVE_CROWD:
        return "LEAVE_CROWD";
    default:
        return "STAY";
    }
}

void Json::CrowdTeleport::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    exitZone = readNullableObject<Entity>(json, "exitZone");
    enterZone = readNullableObject<Entity>(json, "enterZone");
    readEnum(json, "exitActionAmbient", teleportActionNames, exitActionAmbient);
    readEnum(json, "exitActionScared", teleportActionNames, exitActionScared);
}

void Json::CrowdTeleport::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    writeOptionalBox(f, "exitZone", exitZone);
    f << ",";
    writeOptionalBox(f, "enterZone", enterZone);
    f << R"(,"exitActionAmbient":)";
    writeEnum(f, teleportActionNames, exitActionAmbient);
    f << R"(,"exitActionScared":)";
    writeEnum(f, teleportActionNames, exitActionScared);
    f << "}";
}

void Json::CrowdGroupBox::readJson(simdjson::ondemand::object json) {
    Entity::readJson(json);
    if (simdjson::ondemand::object groupSizeJson;
        json["groupSize"].get_object().get(groupSizeJson) == simdjson::SUCCESS) {
        groupSize = getValue(groupSizeJson, "data");
    } else {
        Logger::log(NK_ERROR, "Field: groupSize is missing or not an object.");
    }
    exclusionBoxIndices = readIndexArray(json, "exclusionBoxes", false);
    exclusionShapeIndices = readIndexArray(json, "exclusionShapes", false);
    seedPointIndices = readIndexArray(json, "seedPoints", false);
}

void Json::CrowdGroupBox::writeJson(std::ostream& f) const {
    f << "{";
    writeJsonFields(f);
    f << R"(,"groupSize":{"type":"uint32","data":)" << groupSize << "}";
    for (const auto& [key, indices] : {std::pair{"exclusionBoxes", &exclusionBoxIndices},
             {"exclusionShapes", &exclusionShapeIndices}, {"seedPoints", &seedPointIndices}}) {
        if (!indices->empty()) {
            writeIndexArray(f, key, *indices);
        }
    }
    f << "}";
}

void Json::CrowdSplineFlow::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    flowWidth = getValue(json, "flowWidth");
    lengthTessellation = getValue(json, "lengthTessellation");
    widthTessellation = getValue(json, "widthTessellation");
    extrusionHeight = getValue(json, "extrusionHeight");
    closed = getValue(json, "closed");
    points = readArray<Vec3>(json, "points");
}

void Json::CrowdSplineFlow::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << R"(,"flowWidth":)" << flowWidth << R"(,"lengthTessellation":)" << lengthTessellation
      << R"(,"widthTessellation":)" << widthTessellation << R"(,"extrusionHeight":)" << extrusionHeight
      << R"(,"closed":)" << (closed ? "true" : "false") << ",";
    writePoints(f, points);
    f << "}";
}

void Json::CrowdActorTemplate::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    isMale = getValue(json, "isMale");
}

void Json::CrowdActorTemplate::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    f << R"("isMale":)" << (isMale ? "true" : "false") << "}";
}

void Json::Crowd::readJson(simdjson::ondemand::object json) {
    CrowdEntityIdentity::readJson(json);
    readObject(json, "transform", transform);
    readObject(json, "globalSize", globalSize);
    cellSize = getValue(json, "cellSize");
    navMeshShrink = getValue(json, "navMeshShrink");
    generatorOffset = getValue(json, "generatorOffset");
    smoothenExitFlows = getValue(json, "smoothenExitFlows");
    readEnum(json, "flowCandidates", crowdFlowCandidatesNames, flowCandidates);
    exclusionBoxIndices = readIndexArray(json, "exclusionBoxes");
    inclusionBoxIndices = readIndexArray(json, "inclusionBoxes");
    panicOnlyBoxIndices = readIndexArray(json, "panicOnlyBoxes");
    flowBoxIndices = readIndexArray(json, "flowBoxes");
    flowBoxTwoWayIndices = readIndexArray(json, "flowBoxesTwoWay");
    exclusionSphereIndices = readIndexArray(json, "exclusionSpheres");
    exclusionShapeIndices = readIndexArray(json, "exclusionShapes");
    inclusionShapeIndices = readIndexArray(json, "inclusionShapes");
    panicOnlyShapeIndices = readIndexArray(json, "panicOnlyShapes");
    teleports = readArray<CrowdTeleport>(json, "teleports");
    groupBoxes = readArray<CrowdGroupBox>(json, "groupBoxes");
    splineFlows = readArray<CrowdSplineFlow>(json, "splineFlows");
    if (int64_t value = 0; json["crowdSize"].get_int64().get(value) == simdjson::SUCCESS) {
        crowdSize = static_cast<int>(value);
        idleRate = getValue(json, "idleRate");
        actorTemplates = readArray<CrowdActorTemplate>(json, "actorTemplates");
    }
}

void Json::Crowd::writeJson(std::ostream& f) const {
    f << "{";
    CrowdEntityIdentity::writeJson(f);
    transform.writeJson(f);
    f << ",";
    globalSize.writeJson(f, "globalSize");
    f << R"(,"cellSize":)" << cellSize << R"(,"navMeshShrink":)" << navMeshShrink << R"(,"generatorOffset":)"
      << generatorOffset << R"(,"smoothenExitFlows":)" << (smoothenExitFlows ? "true" : "false")
      << R"(,"flowCandidates":)";
    writeEnum(f, crowdFlowCandidatesNames, flowCandidates);
    writeIndexArray(f, "exclusionBoxes", exclusionBoxIndices);
    writeIndexArray(f, "inclusionBoxes", inclusionBoxIndices);
    writeIndexArray(f, "panicOnlyBoxes", panicOnlyBoxIndices);
    writeIndexArray(f, "flowBoxes", flowBoxIndices);
    writeIndexArray(f, "flowBoxesTwoWay", flowBoxTwoWayIndices);
    writeIndexArray(f, "exclusionSpheres", exclusionSphereIndices);
    writeIndexArray(f, "exclusionShapes", exclusionShapeIndices);
    writeIndexArray(f, "inclusionShapes", inclusionShapeIndices);
    writeIndexArray(f, "panicOnlyShapes", panicOnlyShapeIndices);
    writeArray(f, "teleports", teleports);
    writeArray(f, "groupBoxes", groupBoxes);
    writeArray(f, "splineFlows", splineFlows);
    if (crowdSize) {
        f << R"(,"crowdSize":)" << *crowdSize << R"(,"idleRate":)" << idleRate;
        writeArray(f, "actorTemplates", actorTemplates);
    }
    f << "}";
}

Json::Crowds::Crowds(simdjson::ondemand::array crowdsJson) {
    for (auto crowdJsonResult : crowdsJson) {
        Crowd crowd;
        crowd.readJson(crowdJsonResult.get_object().value());
        crowds.push_back(crowd);
    }
}

void Json::Mati::readJsonFromMatiFile(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    hash = getValue(jsonDocument.get_object(), "id");
    simdjson::ondemand::object propertiesJson = jsonDocument["properties"];
    auto result = propertiesJson["mapTexture2D_01"];
    if (result.error() == simdjson::SUCCESS) {
        const simdjson::ondemand::object diffuseJson = propertiesJson["mapTexture2D_01"];
        diffuse = getValue(diffuseJson, "value");
    } else {
        Logger::log(NK_ERROR, "No diffuse texture found for %s", hash.c_str());
    }
    result = propertiesJson["mapTexture2DNormal_01"];
    if (result.error() == simdjson::SUCCESS) {
        simdjson::ondemand::object normalJson = propertiesJson["mapTexture2DNormal_01"];
        normal = getValue(normalJson, "value");
    }
    result = propertiesJson["mapTexture2D_03"];
    if (result.error() == simdjson::SUCCESS) {
        simdjson::ondemand::object specularJson = propertiesJson["mapTexture2D_03"];
        specular = getValue(specularJson, "value");
    }
}

void Json::Mati::readJsonFromScene(simdjson::ondemand::object json) {
    hash = getValue(json, "hash");
    diffuse = getValue(json, "diffuse");
    normal = getValue(json, "normal");
    specular = getValue(json, "specular");
    // Optional: only the materials that an outfit tints have it.
    color.clear();
    if (simdjson::ondemand::array colorJson; json["color"].get_array().get(colorJson) == simdjson::SUCCESS) {
        for (auto channel : colorJson) {
            color.push_back(static_cast<float>(channel.get_double().value()));
        }
    }
}

void Json::Mati::writeJson(std::ostream& f) const {
    f << R"({"hash":")" << escaped(hash) << R"(","diffuse":")" << escaped(diffuse) << R"(","normal":")"
      << escaped(normal) << R"(","specular":")" << escaped(specular);
    f << '"';
    if (color.size() == 3) {
        f << R"(,"color":[)" << color[0] << "," << color[1] << "," << color[2] << "]";
    }
    f << "}";
}

Json::Matis::Matis(simdjson::ondemand::array matisJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> matiJsonResult : matisJson) {
        simdjson::ondemand::value matiJson = matiJsonResult.value();
        Mati mati;
        mati.readJsonFromScene(matiJson.get_object().value());
        matis.push_back(mati);
    }
}

void Json::PrimMati::readJson(simdjson::ondemand::object json) {
    primHash = getValue(json, "primHash");
    simdjson::ondemand::array matiHashesJson = json["matiHashes"];
    matiHashes.clear();
    for (simdjson::ondemand::value matiHashJson : matiHashesJson) {
        matiHashes.push_back(std::string(std::string_view(matiHashJson)));
    }
}

void Json::PrimMati::writeJson(std::ostream& f) const {
    f << R"({"primHash":")" << escaped(primHash) << R"(","matiHashes":[)";
    bool first = true;
    for (auto matiHash : matiHashes) {
        if (!first) {
            f << ",";
        } else {
            first = false;
        }
        f << R"(")" << escaped(matiHash) << R"(")";
    }
    f << R"(]})";
}

Json::PrimMatis::PrimMatis(simdjson::ondemand::array primMatisJson) {
    for (simdjson::simdjson_result<simdjson::ondemand::value> primMatiJsonResult : primMatisJson) {
        simdjson::ondemand::value primMatiJson = primMatiJsonResult.value();
        PrimMati primMati;
        primMati.readJson(primMatiJson.get_object().value());
        primMatis.push_back(primMati);
    }
}
