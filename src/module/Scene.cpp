#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include <algorithm>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <array>
#include <optional>
#include <sstream>
#include <stdexcept>
#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/util/GlacierMap.h"
#include "../../include/NavKit/util/AbsolutionLevel.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/module/WxApplication.h"
#include <wx/button.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/msgdlg.h>

Scene::Scene() : showBBox(true), showAxes(true), version(2) {
    resetBBoxDefaults();
}

Scene::~Scene() {}

wxDialog* Scene::hSceneDialog = nullptr;

static std::string format_float_scene(const float val) {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(2) << val;
    return ss.str();
}

char* Scene::openLoadSceneFileDialog() {
    nfdu8filteritem_t filters[1] = {{"Nav.json files", "nav.json"}};
    return FileUtil::openNfdLoadDialog(filters, 1);
}

char* Scene::openSaveSceneFileDialog() {
    nfdu8filteritem_t filters[1] = {{"Nav.json files", "nav.json"}};
    return FileUtil::openNfdSaveDialog(filters, 1, "output.nav.json");
}

void Scene::loadMeshes(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    Json::Meshes newMeshes;
    try {
        Logger::log(NK_INFO, "Loading meshes.");
        newMeshes = Json::Meshes(jsonDocument["meshes"].get_array());
    } catch (const std::exception& e) {
        recordLoadError("Meshes", e.what());
    } catch (...) {
        errorCallback();
    }
    meshes = newMeshes.meshes;
}

std::vector<Json::Entity> Scene::loadAbsolutionLevel() {
    const NavKitSettings& settings = NavKitSettings::getInstance();
    // A scene saved after this was added to it has it already.
    if (!settings.hasAbsolutionFolder() || std::ranges::any_of(meshes, &SceneMesh::hasAloc)) {
        return {};
    }
    try {
        Logger::log(NK_INFO, "Reading the level's pathfinding boxes and ALOCs from the Hitman: Absolution install.");
        AbsolutionLevel::Level level = AbsolutionLevel::read(
            std::filesystem::u8path(settings.absolutionFolder), AbsolutionLevel::levelLibrary(meshes));
        size_t alocs = 0;
        for (Json::Mesh& mesh : meshes) {
            const std::optional<uint64_t> prim = AbsolutionPrim::parsePrimHash(mesh.primHash);
            if (!mesh.hasCollision || !prim) {
                continue;
            }
            if (const auto aloc = level.alocOfPrim.find(*prim); aloc != level.alocOfPrim.end()) {
                mesh.alocHash = AbsolutionPrim::resourceIdName(aloc->second);
                ++alocs;
            }
        }
        Logger::log(
            NK_INFO, "Found the ALOCs of %zu meshes, and %zu pathfinding boxes.", alocs, level.pathfinderBoxes.size());
        return std::move(level.pathfinderBoxes);
    } catch (const std::exception& error) {
        Logger::log(NK_WARN,
            "Could not read the level from the Hitman: Absolution install, so the navmesh will have no region masks: "
            "%s",
            error.what());
        return {};
    }
}

void Scene::loadPfBoxes(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    Json::PfBoxes pfBoxes;
    try {
        Logger::log(NK_INFO, "Loading Pathfinding boxes.");
        pfBoxes = Json::PfBoxes(jsonDocument["pfBoxes"].get_array());
    } catch (const std::exception& e) {
        recordLoadError("Pathfinding boxes", e.what());
    } catch (...) {
        errorCallback();
    }
    if (game == GAME_HMA) {
        std::vector<Json::Entity> levelBoxes = loadAbsolutionLevel();
        if (pfBoxes.entities.empty()) {
            pfBoxes.entities = std::move(levelBoxes);
        }
    }
    pfBoxes.readPathfindingBBoxes();
    if (includeBox.id == Json::PfBoxes::NO_INCLUDE_BOX_FOUND) {
        if (SceneMesh::getInstance().state.loaded) {
            RecastAdapter::getInstance().setSceneBBoxToMesh();
        }
    } else {
        // Swap Y and Z to go from Hitman's Z+ = Up coordinates to Recast's Y+ = Up coordinates
        // Negate Y position to go from Hitman's Z+ = North to Recast's Y- = North
        const float pos[3] = {includeBox.pos.x, includeBox.pos.z, -includeBox.pos.y};
        const float size[3] = {includeBox.scale.x, includeBox.scale.z, includeBox.scale.y};
        setBBox(pos, size);
    }
}

void Scene::loadVersion(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    try {
        Logger::log(NK_INFO, "Checking NavKit scene version.");
        version = static_cast<int>(static_cast<uint64_t>(jsonDocument["version"]));
        Logger::log(NK_INFO, "NavKit scene version: %d", version);
    } catch (...) {
        Logger::log(NK_INFO, "Version field not found in scene, defaulting to version zero.");
        version = 0;
    }
}

void Scene::loadGame(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    std::string_view gameId;
    if (jsonDocument["game"].get_string().get(gameId) == simdjson::SUCCESS && !gameId.empty()) {
        game = std::string(gameId);
    } else {
        game = GAME_HM3;
    }
    Logger::log(NK_INFO, "Scene game: %s", gameName(game).c_str());
    Rpkg::useGame(game);
}

std::string Scene::gameName(const std::string& gameId) {
    if (gameId == GAME_HM3) {
        return "HITMAN 3";
    }
    if (gameId == GAME_KNT) {
        return "007 First Light";
    }
    if (gameId == GAME_HMA) {
        return "Hitman: Absolution";
    }
    return gameId.empty() ? "an unknown game" : gameId;
}

bool Scene::canExtractMeshesFromGameFiles(const std::string& gameId) {
    return gameId == GAME_HM3 || gameId == GAME_KNT || gameId == GAME_HMA;
}

void Scene::loadPfSeedPoints(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    Json::PfSeedPoints newPfSeedPoints;
    try {
        Logger::log(NK_INFO, "Loading Pathfinding seed points.");
        newPfSeedPoints = Json::PfSeedPoints(jsonDocument["pfSeedPoints"].get_array());
    } catch (const std::exception& e) {
        recordLoadError("Pathfinding seed points", e.what());
    } catch (...) {
        errorCallback();
    }
    pfSeedPoints = newPfSeedPoints.readPfSeedPoints();
}

void Scene::loadRoomsAndVolumes(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    gates.clear();
    rooms.clear();
    roomVolumes.clear();
    aiAreaWorlds.clear();
    aiAreas.clear();
    volumeBoxes.clear();
    volumeSpheres.clear();
    mapSpaceConfigs.clear();
    uiControls.clear();
    scatters.clear();
    voxelSpaces.clear();
    lights.clear();
    actors.clear();
    exits.clear();
    usables.clear();
    behaviors.clear();
    sequences.clear();
    postfilters.clear();
    globalLights.clear();
    fogBoxes.clear();
    terrains.clear();
    backdrops.clear();
    decorations.clear();
    std::string section = "Gates";
    try {
        Logger::log(NK_INFO, "Loading Gates.");
        gates = Json::Gates(jsonDocument["gates"].get_array()).gates;
        section = "Rooms";
        Logger::log(NK_INFO, "Loading Rooms.");
        rooms = Json::Rooms(jsonDocument["rooms"].get_array()).rooms;
        section = "Room Volumes";
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array roomVolumesJson;
            jsonDocument["roomVolumes"].get_array().get(roomVolumesJson) == simdjson::SUCCESS) {
            roomVolumes = Json::RoomVolumes(roomVolumesJson).roomVolumes;
        } else if (!rooms.empty()) {
            Logger::log(NK_INFO,
                "The scene was extracted without its room volumes and the rooms of its gates, so an exported mod's "
                "rooms may disappear from some places. Extract the scene again to get them.");
        }
        section = "AI Area Worlds";
        Logger::log(NK_INFO, "Loading AI Area Worlds.");
        aiAreaWorlds = Json::AiAreaWorlds(jsonDocument["aiAreaWorld"].get_array()).aiAreaWorlds;
        section = "AI Areas";
        Logger::log(NK_INFO, "Loading AI Areas.");
        aiAreas = Json::AiAreas(jsonDocument["aiArea"].get_array()).aiAreas;
        section = "Volume Boxes";
        Logger::log(NK_INFO, "Loading Volume Boxes.");
        volumeBoxes = Json::VolumeBoxes(jsonDocument["volumeBoxes"].get_array()).volumeBoxes;
        section = "Volume Spheres";
        Logger::log(NK_INFO, "Loading Volume Spheres.");
        volumeSpheres = Json::VolumeSpheres(jsonDocument["volumeSpheres"].get_array()).volumeSpheres;
        section = "UI Map Space Configs";
        Logger::log(NK_INFO, "Loading UI Map Space Configs.");
        // Optional: scenes without a UI map (and scenes extracted before this field existed) don't have it.
        if (simdjson::ondemand::array mapSpaceConfigsJson;
            jsonDocument["mapSpaceConfigs"].get_array().get(mapSpaceConfigsJson) == simdjson::SUCCESS) {
            mapSpaceConfigs = Json::MapSpaceConfigs(mapSpaceConfigsJson).mapSpaceConfigs;
        } else {
            Logger::log(NK_INFO, "No UI Map Space Configs found in scene file.");
        }
        section = "UI Controls";
        Logger::log(NK_INFO, "Loading UI Controls.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array uiControlsJson;
            jsonDocument["uiControls"].get_array().get(uiControlsJson) == simdjson::SUCCESS) {
            uiControls = Json::UIControls(uiControlsJson).uiControls;
        } else {
            Logger::log(NK_INFO, "No UI Controls found in scene file.");
        }
        section = "Scatters";
        Logger::log(NK_INFO, "Loading Scatters.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array scattersJson;
            jsonDocument["scatters"].get_array().get(scattersJson) == simdjson::SUCCESS) {
            scatters = Json::Scatters(scattersJson).scatters;
        } else {
            Logger::log(NK_INFO, "No Scatters found in scene file.");
        }
        section = "Voxel Spaces";
        Logger::log(NK_INFO, "Loading Voxel Spaces.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array voxelSpacesJson;
            jsonDocument["voxelSpaces"].get_array().get(voxelSpacesJson) == simdjson::SUCCESS) {
            voxelSpaces = Json::VoxelSpaces(voxelSpacesJson).voxelSpaces;
        } else {
            Logger::log(NK_INFO, "No Voxel Spaces found in scene file.");
        }
        section = "Lights";
        Logger::log(NK_INFO, "Loading Lights.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array lightsJson;
            jsonDocument["lights"].get_array().get(lightsJson) == simdjson::SUCCESS) {
            lights = Json::Lights(lightsJson).lights;
        } else {
            Logger::log(NK_INFO, "No Lights found in scene file.");
        }
        section = "Terrains";
        // Optional: only 007 First Light has them, and scenes extracted before this field existed don't.
        if (simdjson::ondemand::array terrainsJson;
            jsonDocument["terrains"].get_array().get(terrainsJson) == simdjson::SUCCESS) {
            terrains = Json::Terrains(terrainsJson).terrains;
        } else if (game == GAME_KNT) {
            Logger::log(NK_WARN,
                "The scene was extracted without its terrain, so the ground outdoors may be missing. Extract the scene "
                "again to get it.");
        }
        section = "Actors";
        // Optional: only HITMAN 3's scenes have them, and scenes extracted before this field existed don't.
        if (simdjson::ondemand::array actorsJson;
            jsonDocument["actors"].get_array().get(actorsJson) == simdjson::SUCCESS) {
            actors = Json::Actors(actorsJson).actors;
            Logger::log(NK_INFO, "Loaded %zu actors.", actors.size());
        }
        section = "Exits";
        // Optional: only Hitman: Absolution's scenes have them, and scenes extracted before this field existed don't.
        if (simdjson::ondemand::array exitsJson;
            jsonDocument["exits"].get_array().get(exitsJson) == simdjson::SUCCESS) {
            exits = Json::Exits(exitsJson).exits;
            Logger::log(NK_INFO, "Loaded %zu exits.", exits.size());
        }
        section = "Usables";
        // Optional: only Hitman: Absolution's scenes have them, and scenes extracted before this field existed don't.
        if (simdjson::ondemand::array usablesJson;
            jsonDocument["usables"].get_array().get(usablesJson) == simdjson::SUCCESS) {
            usables = Json::Usables(usablesJson).usables;
            Logger::log(NK_INFO, "Loaded %zu closets, body containers and doors.", usables.size());
        }
        section = "Hitman: Absolution's behaviors and lighting";
        // Optional: only Hitman: Absolution's scenes have them, and scenes extracted before these fields existed don't.
        const auto readList = [&jsonDocument](const char* field, auto& list) {
            simdjson::ondemand::array listJson;
            if (jsonDocument[field].get_array().get(listJson) != simdjson::SUCCESS) {
                return;
            }
            for (auto itemJson : listJson) {
                list.emplace_back().readJson(itemJson.get_object().value());
            }
            Logger::log(NK_INFO, "Loaded %zu %s.", list.size(), field);
        };
        readList("behaviors", behaviors);
        readList("sequences", sequences);
        readList("postfilters", postfilters);
        readList("globalLights", globalLights);
        readList("fogBoxes", fogBoxes);
        section = "Backdrops";
        Logger::log(NK_INFO, "Loading Backdrops.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array backdropsJson;
            jsonDocument["backdrops"].get_array().get(backdropsJson) == simdjson::SUCCESS) {
            backdrops = Json::Meshes(backdropsJson).meshes;
        } else {
            Logger::log(NK_INFO, "No Backdrops found in scene file.");
        }
        section = "Decorations";
        Logger::log(NK_INFO, "Loading Decorations.");
        // Optional: scenes extracted before this field existed don't have it.
        if (simdjson::ondemand::array decorationsJson;
            jsonDocument["decorations"].get_array().get(decorationsJson) == simdjson::SUCCESS) {
            decorations = Json::Meshes(decorationsJson).meshes;
        } else {
            Logger::log(NK_INFO, "No Decorations found in scene file.");
        }
    } catch (const std::exception& e) {
        recordLoadError(section +
                " (and every later section of gates/rooms/AI areas/volumes). Are you using the latest NavKitSDKMod?",
            e.what());
    } catch (...) {
        recordLoadError(section, "unknown error");
        errorCallback();
    }
}

void Scene::loadVolumeShapes(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    volumeShapes.clear();
    try {
        Logger::log(NK_INFO, "Loading Volume Shapes.");
        simdjson::ondemand::array volumeShapesJson;
        if (jsonDocument["volumeShapes"].get_array().get(volumeShapesJson) != simdjson::SUCCESS) {
            Logger::log(NK_INFO, "No Volume Shapes found in scene file.");
            return;
        }
        volumeShapes = Json::VolumeShapes(volumeShapesJson).volumeShapes;
    } catch (const std::exception& e) {
        recordLoadError("Volume Shapes", e.what());
    } catch (...) {
        errorCallback();
    }
}

void Scene::loadCrowds(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    crowds.clear();
    try {
        Logger::log(NK_INFO, "Loading Crowds.");
        simdjson::ondemand::array crowdsJson;
        if (jsonDocument["crowds"].get_array().get(crowdsJson) != simdjson::SUCCESS) {
            Logger::log(NK_INFO, "No Crowds found in scene file.");
            return;
        }
        crowds = Json::Crowds(crowdsJson).crowds;
        Logger::log(NK_INFO, "Loaded %zu Crowds.", crowds.size());
    } catch (const std::exception& e) {
        recordLoadError("Crowds", e.what());
    } catch (...) {
        errorCallback();
    }
}

void Scene::loadMatis(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    Logger::log(NK_INFO, "Loading Matis.");
    matis.clear();
    try {
        for (const auto matiVec = Json::Matis(jsonDocument["matis"].get_array()).matis; const auto& mati : matiVec) {
            matis[mati.hash] = mati;
        }
    } catch (const std::exception& e) {
        Logger::log(NK_INFO, "No Matis found in scene file.");
    } catch (...) {
        errorCallback();
    }
}

void Scene::loadPrimMatis(
    const std::function<void()>& errorCallback, simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument) {
    Logger::log(NK_INFO, "Loading Prim Matis.");
    primMatis.clear();
    try {
        for (const auto& primMati : Json::PrimMatis(jsonDocument["primMatis"].get_array()).primMatis) {
            primMatis[primMati.primHash] = primMati;
        }
    } catch (const std::exception& e) {
        Logger::log(NK_INFO, "No Prim Matis found in scene file.");
    } catch (...) {
        errorCallback();
    }
}

void Scene::loadScene(
    const std::string& fileName, const std::function<void()>& callback, const std::function<void()>& errorCallback) {
    state.loaded = false;
    ++revision;
    loadErrors.clear();
    Menu::updateMenuState();

    simdjson::ondemand::parser parser;
    const simdjson::padded_string json = simdjson::padded_string::load(fileName);
    auto jsonDocument = parser.iterate(json);

    loadVersion(jsonDocument);
    loadGame(jsonDocument);
    loadMeshes(errorCallback, jsonDocument);
    loadPfBoxes(errorCallback, jsonDocument);
    loadPfSeedPoints(errorCallback, jsonDocument);
    loadMatis(errorCallback, jsonDocument);
    loadRoomsAndVolumes(errorCallback, jsonDocument);
    loadVolumeShapes(errorCallback, jsonDocument);
    loadCrowds(errorCallback, jsonDocument);
    loadPrimMatis(errorCallback, jsonDocument);

    showLoadErrorsIfAny();
    callback();
}

void Scene::recordLoadError(const std::string& section, const std::string& error) {
    Logger::log(NK_ERROR, "Error loading scene section '%s': %s", section.c_str(), error.c_str());
    loadErrors.push_back(section + ": " + error);
}

void Scene::showLoadErrorsIfAny() {
    if (loadErrors.empty()) {
        return;
    }
    std::string message = "Parts of the scene failed to load and are empty. Anything built or saved from it will be "
                          "missing that data.\n";
    for (const auto& error : loadErrors) {
        message += "\n- " + error;
    }
    // Headless tools such as the demo mod generator have no main frame; the errors are already logged.
    if (!wxTheApp || getMainFrame() == nullptr) {
        return;
    }
    wxTheApp->CallAfter([message] {
        wxMessageBox(wxString::FromUTF8(message), "Scene load failed", wxOK | wxICON_ERROR, getMainFrame());
    });
}

ScatterData::Conversion Scene::convertGameScatters(const std::string& sceneFile) {
    ScatterData::Conversion conversion = ScatterData::convertGameScatters(scatters);
    if (!conversion.converted.empty() && !saveScene(sceneFile)) {
        throw std::runtime_error("Could not save the converted scatter data to " + sceneFile + ".");
    }
    return conversion;
}

bool Scene::saveScene(const std::string& fileName, const GlacierMap::Spaces* map) const {
    std::stringstream ss;
    ss << std::setprecision(std::numeric_limits<float>::max_digits10);

    ss << R"({"version":)" << version << ",";
    ss << R"("game":")" << game << R"(",)";
    ss << R"("meshes":[)";
    auto separator = "";
    for (const auto& mesh : meshes) {
        ss << separator;
        mesh.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"pfBoxes":[)";
    if (includeBox.id == Json::PfBoxes::NO_INCLUDE_BOX_FOUND) {
        separator = "";
    } else {
        includeBox.writeJson(ss);
        separator = ",";
    }
    for (const auto& pfBox : exclusionBoxes) {
        ss << separator;
        separator = ",";
        pfBox.writeJson(ss);
    }
    for (const auto& pfBox : plannerExcludedBridgeBoxes) {
        ss << separator;
        separator = ",";
        pfBox.writeJson(ss);
    }
    for (const auto& pfBox : regionBoxes) {
        ss << separator;
        separator = ",";
        pfBox.writeJson(ss);
    }

    ss << R"(],"pfSeedPoints":[)";
    separator = "";
    for (auto& pfSeedPoint : pfSeedPoints) {
        ss << separator;
        pfSeedPoint.writeJson(ss);
        separator = ",";
    }
    ss << R"(],"matis":[)";
    separator = "";
    for (const auto& mati : matis | std::views::values) {
        ss << separator;
        mati.writeJson(ss);
        separator = ",";
    }
    ss << R"(],"primMatis":[)";
    separator = "";
    for (const auto& primMati : primMatis | std::views::values) {
        ss << separator;
        primMati.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"gates":[)";
    separator = "";
    for (auto& gate : gates) {
        ss << separator;
        gate.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"rooms":[)";
    separator = "";
    for (auto& room : rooms) {
        ss << separator;
        room.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"roomVolumes":[)";
    separator = "";
    for (const auto& roomVolume : roomVolumes) {
        ss << separator;
        roomVolume.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"aiAreaWorld":[)";
    separator = "";
    for (auto& aiAreaWorld : aiAreaWorlds) {
        ss << separator;
        aiAreaWorld.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"aiArea":[)";
    separator = "";
    for (auto& aiArea : aiAreas) {
        ss << separator;
        aiArea.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"volumeBoxes":[)";
    separator = "";
    for (auto& volumeBox : map != nullptr ? map->volumeBoxes : volumeBoxes) {
        ss << separator;
        volumeBox.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"volumeSpheres":[)";
    separator = "";
    for (auto& volumeSphere : volumeSpheres) {
        ss << separator;
        volumeSphere.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"volumeShapes":[)";
    separator = "";
    for (auto& volumeShape : volumeShapes) {
        ss << separator;
        volumeShape.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"crowds":[)";
    separator = "";
    for (auto& crowd : crowds) {
        ss << separator;
        crowd.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"mapSpaceConfigs":[)";
    separator = "";
    for (auto& mapSpaceConfig : map != nullptr ? map->configs : mapSpaceConfigs) {
        ss << separator;
        mapSpaceConfig.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"uiControls":[)";
    separator = "";
    for (auto& uiControl : map != nullptr ? map->controls : uiControls) {
        ss << separator;
        uiControl.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"scatters":[)";
    separator = "";
    for (auto& scatter : scatters) {
        ss << separator;
        scatter.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"voxelSpaces":[)";
    separator = "";
    for (const auto& voxelSpace : voxelSpaces) {
        ss << separator;
        voxelSpace.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"lights":[)";
    separator = "";
    for (const auto& light : lights) {
        ss << separator;
        light.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"terrains":[)";
    separator = "";
    for (const auto& terrain : terrains) {
        ss << separator;
        terrain.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"actors":[)";
    separator = "";
    for (const auto& actor : actors) {
        ss << separator;
        actor.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"exits":[)";
    separator = "";
    for (const auto& exit : exits) {
        ss << separator;
        exit.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"usables":[)";
    separator = "";
    for (const auto& usable : usables) {
        ss << separator;
        usable.writeJson(ss);
        separator = ",";
    }

    const auto writeList = [&ss](const char* field, const auto& list) {
        ss << "],\"" << field << "\":[";
        for (size_t index = 0; index < list.size(); ++index) {
            ss << (index == 0 ? "" : ",");
            list[index].writeJson(ss);
        }
    };
    writeList("behaviors", behaviors);
    writeList("sequences", sequences);
    writeList("postfilters", postfilters);
    writeList("globalLights", globalLights);
    writeList("fogBoxes", fogBoxes);

    ss << R"(],"backdrops":[)";
    separator = "";
    for (const auto& backdrop : backdrops) {
        ss << separator;
        backdrop.writeJson(ss);
        separator = ",";
    }

    ss << R"(],"decorations":[)";
    separator = "";
    for (const auto& decoration : decorations) {
        ss << separator;
        decoration.writeJson(ss);
        separator = ",";
    }
    ss << "]}";

    std::ofstream f(fileName);
    if (f.is_open()) {
        f << ss.rdbuf();
        f.close();
        Logger::log(NK_INFO, "Done saving Scene.");
        return true;
    }
    const std::string message = "Failed to open file for saving scene: " + fileName;
    Logger::log(NK_ERROR, "%s", message.c_str());
    wxTheApp->CallAfter([message] {
        wxMessageBox(wxString::FromUTF8(message), "Scene save failed", wxOK | wxICON_ERROR, getMainFrame());
    });
    return false;
}

void Scene::handleOpenSceneClicked() {
    if (const char* fileName = openLoadSceneFileDialog()) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Scene, fileName);
        loadSceneFromFile(fileName, FileSource::disk(fileName));
    }
}

void Scene::loadSceneFromFile(const std::string& fileName, const FileSource& fileSource) {
    loadedSceneFile = fileName;
    Logger::log(NK_INFO, "Loading nav.json file: '%s'...", fileName.c_str());
    source = fileSource;
    state.loading = true;
    backgroundWorker.emplace(
        &Scene::loadScene, this, fileName,
        [fileName]() {
            Scene& scene = getInstance();
            scene.state.loaded = true;
            scene.state.loading = false;
            Menu::updateMenuState();
            Logger::log(NK_INFO, ("Done loading nav.json file: '" + fileName + "'.").c_str());
        },
        []() { Logger::log(NK_ERROR, "Error loading scene file."); });
}

void Scene::handleSaveSceneClicked() {
    if (char* fileName = openSaveSceneFileDialog()) {
        std::string fileNameStr = fileName;
        std::string msg = "Saving NavKit Scene file: '";
        msg += fileName;
        msg += "'...";
        Logger::log(NK_INFO, msg.data());
        backgroundWorker.emplace([this, fileNameStr] {
            if (saveScene(fileNameStr)) {
                Project::fileSaved([this, fileNameStr] { source = FileSource::disk(fileNameStr); });
            }
        });
    }
}

void Scene::setBBox(const float* pos, const float* scale) {
    bBoxPos[0] = pos[0];
    bBoxPos[1] = pos[1];
    bBoxPos[2] = pos[2];
    bBoxScale[0] = scale[0];
    bBoxScale[1] = scale[1];
    bBoxScale[2] = scale[2];

    const RecastAdapter& recastAdapter = RecastAdapter::getInstance();
    const float bBoxMin[3] = {
        bBoxPos[0] - bBoxScale[0] / 2, bBoxPos[1] - bBoxScale[1] / 2, bBoxPos[2] - bBoxScale[2] / 2};
    const float bBoxMax[3] = {
        bBoxPos[0] + bBoxScale[0] / 2, bBoxPos[1] + bBoxScale[1] / 2, bBoxPos[2] + bBoxScale[2] / 2};
    recastAdapter.setMeshBBox(bBoxMin, bBoxMax);
    Logger::log(NK_INFO, "Setting bbox to (%.2f, %.2f, %.2f) (%.2f, %.2f, %.2f)", pos[0], pos[1], pos[2], scale[0],
        scale[1], scale[2]);
}

void Scene::resetBBoxDefaults() {
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float scale[3] = {1000.0f, 300.0f, 1000.0f};
    setBBox(pos, scale);
}

void Scene::clear() {
    ++revision;
    state.reset();
    source = {};
    loadedSceneFile.clear();
    version = 2;
    game = GAME_HM3;
    gates.clear();
    rooms.clear();
    roomVolumes.clear();
    aiAreaWorlds.clear();
    aiAreas.clear();
    volumeBoxes.clear();
    volumeSpheres.clear();
    volumeShapes.clear();
    crowds.clear();
    uiControls.clear();
    scatters.clear();
    voxelSpaces.clear();
    lights.clear();
    actors.clear();
    exits.clear();
    usables.clear();
    behaviors.clear();
    sequences.clear();
    postfilters.clear();
    globalLights.clear();
    fogBoxes.clear();
    terrains.clear();
    backdrops.clear();
    decorations.clear();
    meshes.clear();
    prims.clear();
    includeBox = {};
    exclusionBoxes.clear();
    plannerExcludedBridgeBoxes.clear();
    regionBoxes.clear();
    pfSeedPoints.clear();
    matis.clear();
    primMatis.clear();
    resetBBoxDefaults();
    Navp& navp = Navp::getInstance();
    navp.selectedExclusionBoxIndex = -1;
    navp.selectedPfSeedPointIndex = -1;
    if (hSceneDialog) {
        updateSceneDialogControls(hSceneDialog);
    }
}

void Scene::updateSceneDialogControls(wxDialog* dialog) const {
    const std::array<int, 6> sliders = {IDC_SLIDER_BBOX_POS_X, IDC_SLIDER_BBOX_POS_Y, IDC_SLIDER_BBOX_POS_Z,
        IDC_SLIDER_BBOX_SCALE_X, IDC_SLIDER_BBOX_SCALE_Y, IDC_SLIDER_BBOX_SCALE_Z};
    const std::array<int, 6> labels = {IDC_STATIC_BBOX_POS_X_VAL, IDC_STATIC_BBOX_POS_Y_VAL, IDC_STATIC_BBOX_POS_Z_VAL,
        IDC_STATIC_BBOX_SCALE_X_VAL, IDC_STATIC_BBOX_SCALE_Y_VAL, IDC_STATIC_BBOX_SCALE_Z_VAL};
    for (int axis = 0; axis < 3; ++axis) {
        auto* position = static_cast<wxSlider*>(dialog->FindWindow(sliders[axis]));
        position->SetRange(0, 1000);
        position->SetValue(static_cast<int>(bBoxPos[axis] + 500.0f));
        dialog->FindWindow(labels[axis])->SetLabel(format_float_scene(bBoxPos[axis]));
        auto* scale = static_cast<wxSlider*>(dialog->FindWindow(sliders[axis + 3]));
        scale->SetRange(1, 800);
        scale->SetValue(static_cast<int>(bBoxScale[axis]));
        dialog->FindWindow(labels[axis + 3])->SetLabel(format_float_scene(bBoxScale[axis]));
    }
}

const Json::Mesh* Scene::findMeshByHashAndIdAndPos(
    const std::string& hash, const std::string& id, const float* pos) const {
    std::vector<const Json::Mesh*> closestMeshes;
    for (const Json::Mesh& mesh : meshes) {
        if ((mesh.alocHash == hash || mesh.primHash == hash) && mesh.entity.id == id) {
            closestMeshes.push_back(&mesh);
        }
    }
    if (closestMeshes.empty()) {
        return nullptr;
    }
    // Instances of a template share the IDs of its entities, so the meshes of every bus of a template have the same
    // hash and ID: the one nearest to the point, which is in NavKit's axes, is the one hit. The entity's position is in
    // the game's.
    Vec3 posVec = {pos[0], pos[1], pos[2]};
    const auto navKitPosition = [](const Json::Mesh* mesh) {
        const Json::Vec3& position = mesh->entity.position;
        return Vec3{position.x, position.z, -position.y};
    };
    std::ranges::sort(closestMeshes, [posVec, navKitPosition](const Json::Mesh* a, const Json::Mesh* b) {
        return posVec.DistanceSquaredTo(navKitPosition(a)) < posVec.DistanceSquaredTo(navKitPosition(b));
    });
    return closestMeshes[0];
}

void Scene::showSceneDialog() {
    if (hSceneDialog) {
        hSceneDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Scene Properties", wxDefaultPosition, wxSize(500, 330));
    hSceneDialog = dialog;
    const std::array<int, 6> sliderIds = {IDC_SLIDER_BBOX_POS_X, IDC_SLIDER_BBOX_POS_Y, IDC_SLIDER_BBOX_POS_Z,
        IDC_SLIDER_BBOX_SCALE_X, IDC_SLIDER_BBOX_SCALE_Y, IDC_SLIDER_BBOX_SCALE_Z};
    const std::array<int, 6> labelIds = {IDC_STATIC_BBOX_POS_X_VAL, IDC_STATIC_BBOX_POS_Y_VAL,
        IDC_STATIC_BBOX_POS_Z_VAL, IDC_STATIC_BBOX_SCALE_X_VAL, IDC_STATIC_BBOX_SCALE_Y_VAL,
        IDC_STATIC_BBOX_SCALE_Z_VAL};
    const std::array<const char*, 6> names = {
        "BBox Pos X:", "BBox Pos Y:", "BBox Pos Z:", "BBox Scale X:", "BBox Scale Y:", "BBox Scale Z:"};
    auto* controls = new wxFlexGridSizer(6, 3, 8, 8);
    for (int i = 0; i < 6; ++i) {
        controls->Add(new wxStaticText(dialog, wxID_ANY, names[i]), 0, wxALIGN_CENTER_VERTICAL);
        controls->Add(new wxSlider(dialog, sliderIds[i], 0, 0, 1), 1, wxEXPAND);
        controls->Add(new wxStaticText(dialog, labelIds[i], ""), 0, wxALIGN_CENTER_VERTICAL);
    }
    controls->AddGrowableCol(1, 1);
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(controls, 1, wxEXPAND | wxALL, 12);
    sizer->Add(reset, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 12);
    dialog->SetSizer(sizer);
    updateSceneDialogControls(dialog);
    for (int i = 0; i < 6; ++i) {
        dialog->Bind(
            wxEVT_SLIDER,
            [dialog, i, labelId = labelIds[i]](wxCommandEvent& event) {
                Scene& scene = Scene::getInstance();
                if (i < 3) {
                    scene.bBoxPos[i] = static_cast<float>(event.GetInt()) - 500.0f;
                    dialog->FindWindow(labelId)->SetLabel(format_float_scene(scene.bBoxPos[i]));
                } else {
                    scene.bBoxScale[i - 3] = static_cast<float>(event.GetInt());
                    dialog->FindWindow(labelId)->SetLabel(format_float_scene(scene.bBoxScale[i - 3]));
                }
                scene.setBBox(scene.bBoxPos, scene.bBoxScale);
            },
            sliderIds[i]);
    }
    reset->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) {
        Scene& scene = Scene::getInstance();
        scene.resetBBoxDefaults();
        scene.updateSceneDialogControls(dialog);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hSceneDialog == dialog) {
            hSceneDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}
