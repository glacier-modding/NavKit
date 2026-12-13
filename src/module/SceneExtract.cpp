#pragma once
#include <filesystem>
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/module/AbsolutionMission.h"
#include "../../include/NavKit/module/ProcessFlow.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/GameConnection.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/util/FileUtil.h"

SceneExtract::SceneExtract() {
    doneExtractingFromGame = false;
    extractingFromGame = false;
    alsoBuildGlb = false;
    alsoBuildAll = false;
}

SceneExtract::~SceneExtract() = default;

void SceneExtract::handleExtractFromGameClicked() {
    Gui& gui = Gui::getInstance();
    gui.showLog = true;
    alsoBuildGlb = false;
    alsoBuildAll = false;
    extractScene();
}

bool SceneExtract::canExtractFromGame() const {
    return !extractingFromGame && !Rpkg::unknownGameVersion;
}

bool SceneExtract::canExtractFromGameAndBuildGlb() const {
    const SceneMesh& obj = SceneMesh::getInstance();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    return canExtractFromGame() && navKitSettings.hasBlenderPath() && !obj.blenderSceneMeshBuildStarted &&
        !obj.blenderSceneMeshGenerationDone;
}

bool SceneExtract::canExtractFromGameAndBuildAll() const {
    const SceneMesh& obj = SceneMesh::getInstance();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    return canExtractFromGame() && navKitSettings.hasBlenderPath() && !obj.blenderSceneMeshBuildStarted &&
        !obj.blenderSceneMeshGenerationDone;
}

void SceneExtract::handleExtractFromGameAndBuildGlbClicked() {
    Gui& gui = Gui::getInstance();
    gui.showLog = true;
    alsoBuildGlb = true;
    SceneMesh::getInstance().state.loaded = false;
    extractScene();
}

void SceneExtract::handleExtractFromGameAndBuildAllClicked() {
    Gui& gui = Gui::getInstance();
    gui.showLog = true;
    alsoBuildAll = true;
    SceneMesh::getInstance().state.loaded = false;
    extractScene();
}

void SceneExtract::handleExtractWholeMissionClicked() {
    Gui& gui = Gui::getInstance();
    gui.showLog = true;
    alsoBuildGlb = false;
    alsoBuildAll = false;
    extractScene(true);
}

void SceneExtract::extractFromGame(
    const bool wholeMission, const std::function<void()>& callback, const std::function<void()>& errorCallback) {
    GameConnection& gameConnection = GameConnection::getInstance();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::filesystem::path scenePath =
        std::filesystem::u8path(navKitSettings.outputFolder) / Scene::OUTPUT_SCENE_FILE_NAME;
    if (!NavKit::ProcessFlow::extractScene(
            scenePath, [&gameConnection] { return gameConnection.connectToGame(); },
            [&gameConnection, wholeMission] {
                if (!wholeMission) {
                    return gameConnection.listNavKitSceneEntities();
                }
                try {
                    AbsolutionMission::extract(gameConnection);
                    return 0;
                } catch (const std::exception& error) {
                    Logger::log(NK_ERROR,
                        "Could not extract the whole mission: %s. Start the mission in Hitman: Absolution first.",
                        error.what());
                    return 1;
                }
            },
            [&gameConnection] { return gameConnection.closeConnection(); })) {
        errorCallback();
        return;
    }
    callback();
}

void SceneExtract::extractScene(const bool wholeMission) {
    Logger::log(NK_INFO, wholeMission ? "Extracting the whole mission from game..." : "Extracting scene from game...");
    GameConnection& gameConnection = GameConnection::getInstance();
    extractingFromGame = true;

    backgroundWorker.emplace(
        extractFromGame, wholeMission,
        [this] {
            Logger::log(NK_INFO, "Finished extracting scene from game to nav.json file.");
            extractingFromGame = false;
            doneExtractingFromGame = true;
            Menu::updateMenuState();
        },
        [this, &gameConnection] {
            extractingFromGame = false;
            doneExtractingFromGame = false;
            Menu::updateMenuState();
            if (gameConnection.closeConnection()) {
                Logger::log(NK_ERROR, "Error closing connection to game.");
            }
        });
}

void SceneExtract::finalizeExtractScene() {
    if (doneExtractingFromGame) {
        doneExtractingFromGame = false;
        const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
        Scene& scene = Scene::getInstance();
        const std::string sceneFile =
            (std::filesystem::u8path(navKitSettings.outputFolder) / Scene::OUTPUT_SCENE_FILE_NAME).string();
        Logger::log(NK_INFO, "Loading nav.json file: '%s'.", sceneFile.c_str());
        scene.source = FileSource::generated();

        backgroundWorker.emplace(
            &Scene::loadScene, &scene, sceneFile,
            [sceneFile, this] {
                Scene& sceneScoped = Scene::getInstance();
                SceneMesh& obj = SceneMesh::getInstance();
                sceneScoped.state.loaded = true;
                const std::string& fileNameString = sceneFile;
                sceneScoped.loadedSceneFile = sceneFile;
                try {
                    const ScatterData::Conversion conversion = sceneScoped.convertGameScatters(sceneFile);
                    for (const std::string& name : conversion.converted) {
                        Logger::log(NK_INFO,
                            "Converted scatter container '%s' to NavKit scatter data; Build SCDAs from Scene and GLB "
                            "rebuilds its SCDA.",
                            name.c_str());
                    }
                    for (const std::string& name : conversion.withoutMaterials) {
                        Logger::log(NK_WARN,
                            "Scatter container '%s' has an SCDA but no materials to rebuild it from, so it keeps the "
                            "game's.",
                            name.c_str());
                    }
                } catch (const std::exception& error) {
                    Logger::log(NK_ERROR, "%s", error.what());
                }
                if ((alsoBuildGlb || alsoBuildAll) && !obj.startedSceneMeshGeneration) {
                    if (Scene::canExtractMeshesFromGameFiles(sceneScoped.game)) {
                        obj.extractResourcesAndStartSceneMeshBuild();
                    } else {
                        Logger::log(NK_WARN, "%s", SceneMesh::meshesNotExtractableMessage(sceneScoped.game).c_str());
                        alsoBuildGlb = false;
                        alsoBuildAll = false;
                    }
                }
                Logger::log(NK_INFO, ("Done loading nav.json file: '" + fileNameString + "'.").c_str());
                Menu::updateMenuState();
            },
            [this] {
                SceneMesh& objScoped = SceneMesh::getInstance();
                Logger::log(NK_ERROR, "Error loading scene file.");
                objScoped.startedSceneMeshGeneration = false;
                extractingFromGame = false;
                alsoBuildAll = false;
                alsoBuildGlb = false;
                Menu::updateMenuState();
            });
    }
}
