#include "brick_mod_checks.h"

#include <GL/glew.h>
#include <SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>

#include "../include/NavKit/bulk/BulkGenerator.h"
#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/bulk/ModResources.h"
#include "../include/NavKit/module/CampaignPictures.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Rpkg.h"
#include "../include/NavKit/module/Scene.h"
#include "../include/NavKit/util/FileUtil.h"
#include "../include/NavKit/util/GlacierBrick.h"

namespace BrickModChecks {
    using namespace NavKit::LivePipeline;

    float distanceBetween(const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    }

    // Without a wxWidgets application, NavKit's CommandRunner can't start Blender.
    bool runBlenderFromTest(const std::vector<std::string>& arguments, const std::filesystem::path& logFile) {
        std::vector<std::wstring> wideArguments;
        for (const std::string& argument : arguments) {
            // The script is read from the source folder, as the tests have no copy beside them.
            const std::filesystem::path path = std::filesystem::u8path(argument);
            wideArguments.push_back(path.extension() == ".py" ? resourceFile(path.filename().string()).wstring()
                    : path.filename() == "alocgen" ? std::filesystem::u8path(NAVKIT_TEST_ALOCGEN_DIR).wstring()
                                                   : path.wstring());
        }
        unsigned long exitCode = 0;
        const CommandResult result =
            runLoggedCommand(std::filesystem::u8path(NavKitSettings::getInstance().blenderPath), wideArguments,
                logFile.parent_path(), logFile, std::chrono::minutes(30), exitCode);
        return result == CommandResult::Finished && exitCode == 0;
    }

    // Chooses what the campaign's pictures show as NavKit does, in a window that isn't shown.
    CampaignPictures::Views choosePicturesFromTest(const GlacierCampaign::Campaign& campaign) {
        SDL_SetMainReady();
        require(SDL_InitSubSystem(SDL_INIT_VIDEO) == 0, std::string("SDL could not start: ") + SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_Window* window = SDL_CreateWindow("NavKit tests", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        require(window != nullptr, std::string("There is no OpenGL window: ") + SDL_GetError());
        const SDL_GLContext context = SDL_GL_CreateContext(window);
        require(context != nullptr, std::string("There is no OpenGL context: ") + SDL_GetError());
        glewExperimental = GL_TRUE;
        require(glewInit() == GLEW_OK, "GLEW could not start.");
        // The renderer reads NavKit's shaders from beside the program.
        for (const char* file : {"vertex.glsl", "fragment.glsl", "shadow_vertex.glsl", "shadow_fragment.glsl"}) {
            std::filesystem::copy_file(resourceFile(file), FileUtil::getApplicationResourcePath(file),
                std::filesystem::copy_options::overwrite_existing);
        }
        const std::filesystem::path work =
            std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "campaign-pictures";
        CampaignPictures::Views views;
        std::string problem;
        try {
            views = CampaignPictures::chooseViews(
                campaign, work, [](const std::function<void()>& draw) { draw(); }, runBlenderFromTest);
        } catch (const std::exception& error) {
            problem = error.what();
        }
        SDL_GL_DeleteContext(context);
        SDL_DestroyWindow(window);
        require(problem.empty(), "The views of the campaign's pictures could not be chosen: " + problem);
        return views;
    }

    void readHitmanFiles(const std::filesystem::path& hitmanDirectory) {
        initRpkg(hitmanDirectory, std::filesystem::path(NavKitSettings::getInstance().blenderPath),
            std::filesystem::path(NavKitSettings::getInstance().outputFolder));
    }

    BrickModExport::Exported exportMod(const std::filesystem::path& modDirectory, const std::string& name) {
        BrickModExport::getInstance().runBlender = runBlenderFromTest;
        BrickModExport::getInstance().choosePictures = choosePicturesFromTest;
        std::cout << "[integration] Exporting the scene as a HITMAN 3 mod to " << modDirectory.string() << "...\n";
        const BrickModExport::Exported exported =
            BrickModExport::getInstance().exportMod(modDirectory, name, Scene::GAME_HM3);
        for (const std::string& warning : exported.warnings) {
            std::cout << "[integration] Warning: " << warning << '\n';
        }
        std::cout << "[integration] The mod has " << exported.meshCount << " meshes and " << exported.primsConverted
                  << " converted PRIMs (" << exported.primsNotConverted << " not converted) and " << exported.crowds
                  << " crowds.\n";
        require(exported.primsConverted > 0, "No PRIMs were converted.");
        require(exported.meshCount > 0, "The mod's brick has no meshes.");
        const std::filesystem::path content = BrickModExport::contentFolder(modDirectory, Scene::GAME_HM3);
        const size_t prims = static_cast<size_t>(std::ranges::count_if(std::filesystem::directory_iterator(content),
            [](const std::filesystem::directory_entry& entry) { return entry.path().extension() == ".PRIM"; }));
        require(prims == exported.primsConverted + exported.groundTiles + exported.outfits,
            "The mod has " + std::to_string(prims) + " PRIMs, not " +
                std::to_string(exported.primsConverted + exported.groundTiles + exported.outfits) + ".");
        // Each texture, material, ALOC and PRIM of the mod that another of its files references is in it.
        const NavKit::ModResources::Check check = NavKit::ModResources::checkContent(content);
        require(check.missing.empty(), "The mod has no " + (check.missing.empty() ? "" : check.missing.front()) + ".");
        std::cout << "[integration] The mod has " << exported.textures << " textures and " << exported.groundTiles
                  << " tiles of ground; checked " << check.references << " references.\n";
        require(exported.textures > 0, "No textures were converted.");
        std::cout << "[integration] The mod has the collision of " << exported.alocsConverted << " ALOCs.\n";
        require(exported.alocsConverted > 0, "No collision was converted.");
        std::cout << "[integration] The mod has " << exported.rigs << " rigs, " << exported.npcs << " NPCs in "
                  << exported.outfits << " outfits of their own, " << exported.targets << " targets, " << exported.exits
                  << " exits of the level, " << exported.containers << " closets and body containers, "
                  << exported.doors << " doors, a map of " << exported.mapFloors << " floors and "
                  << (exported.views ? exported.views->scenery.size() : 0) << " views for the campaign's pictures.\n";
        if (Rpkg::canExtract() && Rpkg::gameVersion == Rpkg::GAME_HM3 && Scene::getInstance().game == Scene::GAME_HMA &&
            exported.npcs > 0) {
            require(exported.outfits > 0, "No one wears their own clothes.");
        }
        std::cout << "[integration] " << exported.routines << " NPCs have a routine, with " << exported.acts
                  << " animations of Absolution's, and the mod has "
                  << (exported.hasOwnColors ? "the level's own colors.\n" : "HITMAN 3's colors.\n");
        if (Rpkg::canExtract() && Rpkg::gameVersion == Rpkg::GAME_HM3 && !Scene::getInstance().behaviors.empty() &&
            exported.npcs > 0) {
            require(exported.routines > 0 && exported.acts > 0, "No one does what they do in Absolution.");
        }
        require(exported.mapFloors > 0, "The mod has no map.");
        const auto usables = [](const auto& isOne) {
            return static_cast<size_t>(std::ranges::count_if(Scene::getInstance().usables, isOne));
        };
        require(exported.containers == usables(GlacierBrick::isContainer) &&
                exported.doors == usables(GlacierBrick::isWorkingDoor),
            "47 can't use all of the level's closets, body containers and doors.");
        // Without a grid, HITMAN 3 crashes when its NPCs react to 47.
        require(exported.npcs == 0 ||
                std::ranges::any_of(std::filesystem::directory_iterator(content),
                    [](const std::filesystem::directory_entry& entry) { return entry.path().extension() == ".AIRG"; }),
            "The mod has NPCs but no AIRG.");
        require(
            exported.views && !exported.views->scenery.empty() && exported.views->targets.size() == exported.targets,
            "NavKit chose no views for the campaign's pictures.");
        require(Scene::getInstance().terrains.empty() || exported.groundTiles > 0, "The terrain was not converted.");
        return exported;
    }

    void playModInHitman(
        const std::filesystem::path& hitmanDirectory, const std::string& name, const bool keepPlaying) {
        // The mod's people need the bones of HITMAN 3's, from its packages.
        const std::filesystem::path blender(NavKitSettings::getInstance().blenderPath);
        const std::filesystem::path output(NavKitSettings::getInstance().outputFolder);
        initRpkg(hitmanDirectory, blender, output);
        const std::filesystem::path smfDirectory = NavKitSettings::getInstance().smfV3Directory();
        require(!smfDirectory.empty(), "Simple Mod Framework v3 is not in " + hitmanDirectory.string() + ".");
        const std::optional<std::filesystem::path> modDirectory =
            BrickModExport::smfModDirectory(name, Scene::getInstance().game, Scene::GAME_HM3);
        require(modDirectory.has_value(), "There is no folder for the mod.");
        // The mod is removed afterwards, so it must not be someone's own.
        require(!std::filesystem::exists(*modDirectory),
            "There already is a mod in " + modDirectory->string() + "; give another name with --mod-name.");
        const std::filesystem::path configFile = smfDirectory / "config.json";
        const std::vector<char> originalConfig = NavKit::Bulk::readBinaryFile(configFile);
        const std::filesystem::path deployLog =
            std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "smf-deploy.log";
        bool deployed = false;
        const auto restore = [&] {
            std::ofstream(configFile, std::ios::binary | std::ios::trunc)
                .write(originalConfig.data(), static_cast<std::streamsize>(originalConfig.size()));
            std::error_code ignored;
            std::filesystem::remove_all(*modDirectory, ignored);
            if (deployed) {
                std::cout << "[integration] Deploying the mods as they were...\n";
                NavKit::Bulk::deployWithSmfV3(hitmanDirectory, smfDirectory, deployLog);
            }
        };
        try {
            BrickModExport::Exported exported = exportMod(*modDirectory, name);
            deployed = true;
            std::cout << "[integration] Deploying the mod with Simple Mod Framework v3 and starting its scene...\n";
            deployExportedModAndStartScene(
                hitmanDirectory, smfDirectory, exported, deployLog, std::chrono::minutes(15));
            const size_t wanted = GlacierCampaign::pictures(exported.targets).size();
            std::cout << "[integration] The campaign has " << exported.campaign.pictures.size() << " of " << wanted
                      << " pictures, taken in the game.\n";
            require(exported.campaign.pictures.size() == wanted, "Not all of the campaign's pictures were taken.");
            const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
            // The scene fades in, and 47 takes control, a moment after he exists.
            sleepUnlessCancelled(std::chrono::seconds(8));
            const std::array<float, 3> start = playerPosition("HITMAN", deadline);
            std::cout << "[integration] 47 is at (" << start[0] << ", " << start[1] << ", " << start[2]
                      << "); holding W...\n";
            float moved = 0.0f;
            for (int attempt = 0; attempt < 3 && moved < 0.5f; ++attempt) {
                holdKeyInHitman(hitmanDirectory, 'W', std::chrono::milliseconds(3000));
                sleepUnlessCancelled(std::chrono::milliseconds(500));
                moved = distanceBetween(start, playerPosition("HITMAN", deadline));
            }
            std::cout << "[integration] 47 moved " << moved << " m.\n";
            require(moved >= 0.5f,
                "47 did not move when W was held in the mod's scene; he moved " + std::to_string(moved) + " m.");
            (void)GameConnection::getInstance().closeConnection();
            if (keepPlaying) {
                std::cout << "[integration] HITMAN is left running in the mod's scene. Simple Mod Framework is "
                             "restored once it is closed.\n";
                while (isHitmanRunning(hitmanDirectory)) {
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                }
            } else {
                closeHitmanGame(hitmanDirectory);
            }
        } catch (...) {
            try {
                closeHitmanGame(hitmanDirectory);
                restore();
            } catch (const std::exception& error) {
                std::cerr << "[integration] Could not restore Simple Mod Framework: " << error.what() << '\n';
            }
            throw;
        }
        restore();
    }
} // namespace BrickModChecks
