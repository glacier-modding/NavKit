// Reads a level's scene from a game's files, without the game running, and writes it as a scene file for NavKit. For
// developing the offline extraction, which docs/offline-scene-extraction.md describes.

#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/OfflineScene.h"
#include "../include/NavKit/module/Rpkg.h"
#include "../include/NavKit/module/Scene.h"

#include <chrono>
#include <iostream>
#include <string>

#include <wx/init.h>

int main(const int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "Usage: NavKitOfflineScene <HM3 | KNT | HMA> <game folder> <TEMP hash of the level> "
                     "<output.nav.json>"
                  << std::endl;
        return 2;
    }
    const wxInitializer wx; // for NavKit's folders
    const std::string game = argv[1];
    NavKitSettings& settings = NavKitSettings::getInstance();
    (game == Scene::GAME_HMA       ? settings.absolutionFolder
            : game == Scene::GAME_KNT ? settings.firstLightFolder
                                      : settings.hitmanFolder) = argv[2];
    try {
        if (game != Scene::GAME_HMA) {
            Rpkg::gameVersion = game;
            Rpkg::initExtractionData();
        }
        const auto start = std::chrono::steady_clock::now();
        const TemplateResolver::Level level = OfflineScene::read(game, std::stoull(argv[3], nullptr, 16));
        const std::chrono::duration<double> duration = std::chrono::steady_clock::now() - start;
        OfflineScene::write(level, game, argv[4]);
        std::cout << level.meshes.size() << " meshes, " << level.pathfindingBoxes.size() << " pathfinding boxes, "
                  << level.rooms.size() << " rooms, " << level.gates.size() << " gates and "
                  << level.lights.size() << " lights of " << level.entities
                  << " entities in " << level.templates << " templates, in " << duration.count() << " s; "
                  << level.unresolved << " references not found" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
