#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/Navp.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Scene.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <conio.h>
#endif
#include <wx/init.h>
#include <wx/stdpaths.h>

namespace {
    using namespace NavKit::LivePipeline;

    struct IntegrationArguments {
        std::filesystem::path hitmanDirectory;
        std::filesystem::path blenderExecutable;
        std::filesystem::path outputDirectory;
        std::string gameVersion = "steam";
        bool interactiveMode = false;
        std::string game = "hm3"; // hm3, or knt for 007 First Light
    };

    std::filesystem::path makeRunDirectory(const std::filesystem::path& outputRoot) {
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const std::filesystem::path runDirectory = outputRoot / ("integration-" + std::to_string(stamp));
        std::filesystem::create_directories(runDirectory);
        return runDirectory;
    }

    IntegrationArguments resolveArguments(
        const int argc, char** argv, const std::filesystem::path& executablePath, bool& interactiveMode) {
        std::vector<std::string> positionalArguments;
        std::string gameVersion = "steam";
        std::string game = "hm3";
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--gameversion") {
                require(index + 1 < argc, "--gameversion requires a value; supported value: steam.");
                gameVersion = argv[++index];
            } else if (argument.starts_with("--gameversion=")) {
                gameVersion = argument.substr(std::string_view("--gameversion=").size());
            } else if (argument == "--game") {
                require(index + 1 < argc, "--game requires hm3 or knt.");
                game = argv[++index];
            } else if (argument.starts_with("--game=")) {
                game = argument.substr(std::string_view("--game=").size());
            } else if (argument == "--interactivemode") {
                require(index + 1 < argc, "--interactivemode requires true or false.");
                const std::string_view value(argv[++index]);
                require(value == "true" || value == "false", "--interactivemode only accepts true or false.");
                interactiveMode = value == "true";
            } else if (argument.starts_with("--interactivemode=")) {
                const std::string_view value = argument.substr(std::string_view("--interactivemode=").size());
                require(value == "true" || value == "false", "--interactivemode only accepts true or false.");
                interactiveMode = value == "true";
            } else if (argument.starts_with("--")) {
                throw std::runtime_error("Unknown option '" + std::string(argument) + "'.");
            } else {
                positionalArguments.emplace_back(argument);
            }
        }
        require(positionalArguments.size() <= 3,
            "Usage: NavKitIntegrationTests [Hitman installation directory] [blender.exe] [output directory] "
            "[--gameversion steam] [--game hm3|knt] [--interactivemode true|false]");
        require(gameVersion == "steam", "Unsupported game version '" + gameVersion + "'; only 'steam' is supported.");
        require(game == "hm3" || game == "knt", "Unsupported game '" + game + "'; use hm3 or knt.");

        const ConfiguredPaths configuredPaths = readConfiguredPaths(
            executablePath, std::filesystem::u8path(NAVKIT_TEST_SOURCE_DIR) / "src" / "resource" / "NavKit.ini");
        // For 007 First Light, the game directory is the First Light installation.
        std::string hitman = game == "knt" ? configuredPaths.firstLight : configuredPaths.hitman;
        std::string blender = configuredPaths.blender;
        std::string output = configuredPaths.output;

        if (positionalArguments.size() > 0) {
            hitman = positionalArguments[0];
        }
        if (positionalArguments.size() > 1) {
            blender = positionalArguments[1];
        }
        if (positionalArguments.size() > 2) {
            output = positionalArguments[2];
        }

        require(!hitman.empty(), "No Hitman installation path is configured in NavKit.ini or on the command line.");
        require(!blender.empty(), "No Blender executable path is configured in NavKit.ini or on the command line.");
        require(!output.empty(), "No output directory is configured in NavKit.ini or on the command line.");

        return {std::filesystem::u8path(hitman), std::filesystem::u8path(blender), std::filesystem::u8path(output),
            gameVersion, interactiveMode, game};
    }

    // 007 First Light, which NavKit can't start in a level: the game must be running with NavKitSDKMod, or start with
    // it, and a level loaded within the timeout. The game is left running.
    void runFirstLightIntegration(const std::filesystem::path& firstLightDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputRoot) {
        initFirstLightRpkg(firstLightDirectory, blenderExecutable, outputRoot);
        constexpr auto integrationTimeout = std::chrono::minutes(10);
        const Deadline deadline = std::chrono::steady_clock::now() + integrationTimeout;
        launchFirstLightAndWaitForNavKitSDKMod(firstLightDirectory, deadline);
        std::cout << "[integration] Waiting for a level to be loaded in 007 First Light...\n";
        waitForPlayer("007 First Light", deadline);

        const std::filesystem::path outputDirectory = makeRunDirectory(outputRoot);
        NavKitSettings::getInstance().outputFolder = outputDirectory.string();
        std::cout << "[integration] Extracting the level from 007 First Light...\n";
        extractSceneFromRunningGame(outputDirectory, deadline);
        require(Scene::getInstance().game == Scene::GAME_KNT,
            "The extracted scene is from " + Scene::gameName(Scene::getInstance().game) + ", not 007 First Light.");
        (void)GameConnection::getInstance().closeConnection();
        std::cout << "[integration] Extracting ALOC resources and running Glacier2Glb.py...\n";
        extractAssetsAndBuildGlb(firstLightDirectory, blenderExecutable, outputDirectory);
        std::cout << "[integration] Building and validating NAVP...\n";
        buildNavp(outputDirectory);
        require(Navp::gameOfNavp(*Navp::getInstance().navMesh) == Scene::GAME_KNT,
            "The built NAVP does not have First Light's nav graph header.");
        std::cout << "[integration] Passed. Artifacts are in " << outputDirectory.string() << '\n';
    }

    void runIntegration(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& blenderExecutable,
        const std::filesystem::path& outputRoot, const std::string_view gameVersion) {
        initRpkg(hitmanDirectory, blenderExecutable, outputRoot);

        const std::string scenePath =
            "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_intro_firsttime.entity";
        ScopedAutoLoadScene autoLoadScene(hitmanDirectory / "Retail" / "mods.ini", scenePath);
        constexpr auto integrationTimeout = std::chrono::minutes(2);
        const Deadline deadline = std::chrono::steady_clock::now() + integrationTimeout;
        launchHitmanAndWaitForNavKitSDKMod(hitmanDirectory, gameVersion, deadline);
        waitForMissionToLoad(scenePath, deadline);

        const std::filesystem::path outputDirectory = makeRunDirectory(outputRoot);
        NavKitSettings::getInstance().outputFolder = outputDirectory.string();
        std::cout << "[integration] Extracting the active mission from HITMAN...\n";
        extractSceneFromRunningGame(outputDirectory, deadline);
        closeHitmanGame(hitmanDirectory);
        std::cout << "[integration] Extracting ALOC resources and running Glacier2Glb.py...\n";
        extractAssetsAndBuildGlb(hitmanDirectory, blenderExecutable, outputDirectory);
        std::cout << "[integration] Building and validating NAVP...\n";
        buildNavp(outputDirectory);
        std::cout << "[integration] Building and validating AIRG...\n";
        buildAirg(outputDirectory);
        autoLoadScene.restore();
        std::cout << "[integration] Passed. Artifacts are in " << outputDirectory.string() << '\n';
    }
} // namespace

int main(const int argc, char** argv) {
#ifdef _WIN32
    configureConsoleWidth();
#endif
    int result = 0;
    bool interactiveMode = false;
    setResourceDirectory(std::filesystem::u8path(NAVKIT_TEST_SOURCE_DIR) / "src" / "resource");
    wxInitializer wx;
    if (!wx) {
        std::cerr << "[fail] Could not initialize wxWidgets.\n";
        result = 1;
    } else {
        try {
            const std::filesystem::path executablePath =
                std::filesystem::path(wxStandardPaths::Get().GetExecutablePath().ToStdWstring());
            const IntegrationArguments arguments = resolveArguments(argc, argv, executablePath, interactiveMode);
            std::cout << "[integration] HITMAN: " << arguments.hitmanDirectory.string() << '\n'
                      << "[integration] Blender: " << arguments.blenderExecutable.string() << '\n'
                      << "[integration] Output: " << arguments.outputDirectory.string() << '\n'
                      << "[integration] Game version: " << arguments.gameVersion << '\n';
            if (arguments.game == "knt") {
                runFirstLightIntegration(
                    arguments.hitmanDirectory, arguments.blenderExecutable, arguments.outputDirectory);
            } else {
                runIntegration(arguments.hitmanDirectory, arguments.blenderExecutable, arguments.outputDirectory,
                    arguments.gameVersion);
            }
            std::cout << "[pass] End-to-end integration test completed successfully.\n";
        } catch (const std::exception& error) {
            std::cerr << "[fail] " << error.what() << '\n';
            result = 1;
        }
    }

    if (interactiveMode) {
        std::cout << "Press any key to close" << std::flush;
#ifdef _WIN32
        _getch();
#else
        std::cin.get();
#endif
        std::cout << '\n';
    }
    return result;
}
