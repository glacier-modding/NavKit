#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/module/AbsolutionMission.h"
#include "../include/NavKit/module/Airg.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Navp.h"
#include "../include/NavKit/adapter/RecastAdapter.h"
#include "../include/NavKit/module/Scene.h"
#include "brick_mod_checks.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <conio.h>
#endif
#include <wx/init.h>
#include <wx/stdpaths.h>

/// The live-game integration test for Hitman: Absolution: launches the game into a mission through Steam, extracts
/// the scene through NavKitSDKMod, builds the GLB and .blend from the install's PRIMs, builds the NMSH, exports the
/// scene as a HITMAN 3 mod and, with --hitman3, plays that in HITMAN 3. Its output is kept in
/// <output>/absolution-integration-<time> for review.
namespace {
    using namespace NavKit::LivePipeline;

    /// A Personal Contract, the first mission.
    constexpr std::string_view defaultScene = "assembly:/scenes/l01/l01_main.entity";

    /// The Recast cell size of the NMSH build: coarse enough for what 47 can reach in l01 to fit in an NMSH.
    constexpr float absolutionCellSize = 0.25f;

    struct IntegrationArguments {
        std::filesystem::path absolutionDirectory;
        std::filesystem::path blenderExecutable;
        std::filesystem::path outputDirectory;
        std::string scenePath{defaultScene};
        /// A folder of an earlier run whose extracted scene is used instead of launching the game.
        std::filesystem::path extractedDirectory;
        /// Extract every part of the mission, rather than the one it starts in.
        bool wholeMission = true;
        /// Whether the PRIMs' diffuse textures go into the GLB.
        bool textures = true;
        /// The PRIM levels of detail the GLB is built from: the most detailed only, by default.
        std::string lodMask = "10000000";
        /// The HITMAN 3 install that the scene is played in, as a HITMAN 3 mod; empty to only write the mod, to the
        /// folder "mod" of the output.
        std::filesystem::path hitman3Directory;
        /// The name of the HITMAN 3 mod.
        std::string modName = "Absolution";
        /// The Recast cell size of the NMSH build.
        float cellSize = absolutionCellSize;
        /// Build the GLB from the install's ALOCs, rather than from its PRIMs.
        bool alocs = false;
        /// Only build the GLB and the NMSH, not the .blend or the HITMAN 3 mod.
        bool nmshOnly = false;
        /// Only extract the scene, for a later run with --extracted.
        bool extractOnly = false;
        /// Leave HITMAN running in the mod's scene, and restore Simple Mod Framework once it is closed.
        bool keepPlaying = false;
        /// Whether to play the mod in hitman3Directory, rather than only write it with that install's files.
        bool play = true;
    };

    std::filesystem::path makeRunDirectory(const std::filesystem::path& outputRoot) {
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const std::filesystem::path runDirectory = outputRoot / ("absolution-integration-" + std::to_string(stamp));
        std::filesystem::create_directories(runDirectory);
        return runDirectory;
    }

    /// The value of the option @p name, given as "--name value" or "--name=value", or false when @p argv[index] is not
    /// that option.
    bool readOption(const int argc, char** argv, int& index, const std::string_view name, std::string& value) {
        const std::string_view argument(argv[index]);
        if (argument == name) {
            require(index + 1 < argc, std::string(name) + " requires a value.");
            value = argv[++index];
            return true;
        }
        if (argument.starts_with(std::string(name) + "=")) {
            value = argument.substr(name.size() + 1);
            return true;
        }
        return false;
    }

    IntegrationArguments resolveArguments(
        const int argc, char** argv, const std::filesystem::path& executablePath, bool& interactiveMode) {
        std::vector<std::string> positionalArguments;
        IntegrationArguments arguments;
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            std::string value;
            if (argument == "--keep-playing") {
                arguments.keepPlaying = true;
            } else if (argument == "--alocs") {
                arguments.alocs = true;
            } else if (argument == "--nmsh-only") {
                arguments.nmshOnly = true;
            } else if (argument == "--extract-only") {
                arguments.extractOnly = true;
            } else if (readOption(argc, argv, index, "--hitman3", value)) {
                arguments.hitman3Directory = std::filesystem::u8path(value);
            } else if (readOption(argc, argv, index, "--play", value)) {
                require(value == "true" || value == "false", "--play only accepts true or false.");
                arguments.play = value == "true";
            } else if (readOption(argc, argv, index, "--mod-name", value)) {
                arguments.modName = value;
            } else if (readOption(argc, argv, index, "--scene", value)) {
                arguments.scenePath = value;
            } else if (readOption(argc, argv, index, "--extracted", value)) {
                arguments.extractedDirectory = std::filesystem::u8path(value);
            } else if (readOption(argc, argv, index, "--whole-mission", value)) {
                require(value == "true" || value == "false", "--whole-mission only accepts true or false.");
                arguments.wholeMission = value == "true";
            } else if (readOption(argc, argv, index, "--textures", value)) {
                require(value == "true" || value == "false", "--textures only accepts true or false.");
                arguments.textures = value == "true";
            } else if (readOption(argc, argv, index, "--cell-size", value)) {
                arguments.cellSize = std::stof(value);
            } else if (readOption(argc, argv, index, "--lods", value)) {
                arguments.lodMask = value;
            } else if (readOption(argc, argv, index, "--interactivemode", value)) {
                require(value == "true" || value == "false", "--interactivemode only accepts true or false.");
                interactiveMode = value == "true";
            } else if (argument.starts_with("--")) {
                throw std::runtime_error("Unknown option '" + std::string(argument) + "'.");
            } else {
                positionalArguments.emplace_back(argument);
            }
        }
        require(positionalArguments.size() <= 3,
            "Usage: NavKitAbsolutionIntegrationTests [Hitman: Absolution directory] [blender.exe] [output directory] "
            "[--scene assembly:/scenes/l01/l01_main.entity] [--extracted <earlier run folder>] "
            "[--whole-mission true|false] [--textures true|false] [--lods 10000000] [--hitman3 <HITMAN 3 folder> "
            "[--play true|false]] "
            "[--keep-playing] [--extract-only] [--alocs] [--nmsh-only] [--cell-size 0.25] "
            "[--interactivemode true|false]");

        const ConfiguredPaths configuredPaths = readConfiguredPaths(
            executablePath, std::filesystem::u8path(NAVKIT_TEST_SOURCE_DIR) / "src" / "resource" / "NavKit.ini");
        std::string absolution = configuredPaths.absolution;
        std::string blender = configuredPaths.blender;
        std::string output = configuredPaths.output;
        if (positionalArguments.size() > 0) {
            absolution = positionalArguments[0];
        }
        if (positionalArguments.size() > 1) {
            blender = positionalArguments[1];
        }
        if (positionalArguments.size() > 2) {
            output = positionalArguments[2];
        }

        require(!absolution.empty(),
            "No Hitman: Absolution path is configured in NavKit.ini (absolution) or on the command line.");
        require(!blender.empty(), "No Blender executable path is configured in NavKit.ini or on the command line.");
        require(!output.empty(), "No output directory is configured in NavKit.ini or on the command line.");

        arguments.absolutionDirectory = std::filesystem::u8path(absolution);
        arguments.blenderExecutable = std::filesystem::u8path(blender);
        arguments.outputDirectory = std::filesystem::u8path(output);
        return arguments;
    }

    void runIntegration(const IntegrationArguments& arguments) {
        const std::filesystem::path& absolutionDirectory = arguments.absolutionDirectory;
        require(std::filesystem::is_regular_file(arguments.blenderExecutable),
            "The supplied Blender executable does not exist.");
        NavKitSettings& settings = NavKitSettings::getInstance();
        settings.absolutionFolder = absolutionDirectory.string();
        settings.blenderPath = arguments.blenderExecutable.string();

        const std::filesystem::path outputDirectory = makeRunDirectory(arguments.outputDirectory);
        settings.outputFolder = outputDirectory.string();
        if (arguments.extractedDirectory.empty()) {
            require(!isAbsolutionRunning(absolutionDirectory),
                "Hitman: Absolution is already running; close it before running the test.");
            ScopedAbsolutionStartScene startScene(absolutionDirectory, arguments.scenePath);
            constexpr auto launchTimeout = std::chrono::minutes(5);
            const Deadline deadline = std::chrono::steady_clock::now() + launchTimeout;
            launchAbsolutionAndWaitForNavKitSDKMod(absolutionDirectory, deadline);
            waitForMissionToLoad(arguments.scenePath, deadline, std::string(ABSOLUTION_MENU_SCENE_PREFIX));
            std::cout << "[integration] Extracting the active mission from Hitman: Absolution...\n";
            if (arguments.wholeMission) {
                AbsolutionMission::extract(GameConnection::getInstance());
                require(GameConnection::getInstance().closeConnection() == 0,
                    "Could not close the NavKitSDKMod connection.");
                loadExtractedScene(outputDirectory);
            } else {
                extractSceneFromRunningGame(outputDirectory, deadline);
            }
            closeAbsolution(absolutionDirectory);
            startScene.restore();
            // Absolution has no PF seed points; NavKitSDKMod sends where 47 started, so pruning keeps what he can
            // reach.
            require(!Scene::getInstance().pfSeedPoints.empty(),
                "NavKitSDKMod sent no seed point at 47's start; is the installed NavKitSDKMod older than this test?");
        } else {
            std::cout << "[integration] Using the scene extracted in " << arguments.extractedDirectory.string()
                      << "...\n";
            std::filesystem::copy_file(arguments.extractedDirectory / "output.nav.json",
                outputDirectory / "output.nav.json", std::filesystem::copy_options::overwrite_existing);
            loadExtractedScene(outputDirectory);
        }
        if (arguments.extractOnly) {
            std::cout << "[integration] Passed. The scene is in " << outputDirectory.string() << '\n';
            return;
        }

        const std::string meshType = arguments.alocs ? "ALOC" : "PRIM";
        std::cout << "[integration] Extracting " << meshType << "s and running Glacier2Glb.py...\n";
        const std::vector<std::string> missing = arguments.alocs
            ? extractAbsolutionAlocsAndBuildGlb(absolutionDirectory, arguments.blenderExecutable, outputDirectory)
            : extractAbsolutionPrimsAndBuildGlb(absolutionDirectory, arguments.blenderExecutable, outputDirectory,
                  arguments.textures, arguments.lodMask);
        for (const std::string& mesh : missing) {
            std::cout << "[integration] Could not extract " << meshType << " " << mesh << ".\n";
        }
        if (!arguments.nmshOnly) {
            std::cout << "[integration] Building the .blend...\n";
            buildAbsolutionBlendFile(arguments.blenderExecutable, outputDirectory);
        }
        // NavKit builds exactly planar polygons, as an NMSH stores a plane per polygon. Over Absolution's uneven ground
        // that leaves mostly triangles, and at the default 0.1 cell size more edges than an NMSH can index.
        RecastAdapter::getInstance().tileMesh->cellSize = arguments.cellSize;
        std::cout << "[integration] Building and validating the NMSH...\n";
        buildNmsh(outputDirectory);
        if (arguments.nmshOnly) {
            std::cout << "[integration] Passed. Artifacts are in " << outputDirectory.string() << '\n';
            return;
        }
        // The mod has the level's own navmesh and AIRG, which the export reads from the install when none are loaded.
        Navp::getInstance().clear();
        Airg::getInstance().clear();
        const std::string& modName = arguments.modName;
        if (arguments.hitman3Directory.empty() || !arguments.play) {
            if (!arguments.hitman3Directory.empty()) {
                BrickModChecks::readHitmanFiles(arguments.hitman3Directory);
            }
            BrickModChecks::exportMod(outputDirectory / "mod", modName);
            size_t rooms = 0;
            size_t crowds = 0;
            size_t crowdMaps = 0;
            for (const auto& file : std::filesystem::directory_iterator(outputDirectory / "mod" / "content" / "base")) {
                crowdMaps += file.path().string().ends_with(".CRMD") ? 1 : 0;
                if (file.path().string().ends_with(".entity.json")) {
                    std::ifstream in(file.path(), std::ios::binary);
                    const std::string brick((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    const std::string room = "[modules:/zroomentity.class].pc_entitytype";
                    for (size_t at = brick.find(room); at != std::string::npos; at = brick.find(room, at + 1)) {
                        ++rooms;
                    }
                    const std::string crowd = "/crowd.entitytemplate].pc_entitytype";
                    for (size_t at = brick.find(crowd); at != std::string::npos; at = brick.find(crowd, at + 1)) {
                        ++crowds;
                    }
                }
            }
            if (rooms != 1) {
                throw std::runtime_error(
                    "The brick should have one room that holds the scene, not " + std::to_string(rooms) + ".");
            }
            const size_t sceneCrowds = Scene::getInstance().crowds.size();
            if (crowds != sceneCrowds || crowdMaps != sceneCrowds) {
                throw std::runtime_error("The scene has " + std::to_string(sceneCrowds) + " crowds, but the mod has " +
                    std::to_string(crowds) + " with " + std::to_string(crowdMaps) + " crowd maps.");
            }
        } else {
            BrickModChecks::playModInHitman(arguments.hitman3Directory, modName, arguments.keepPlaying);
        }
        std::cout << "[integration] Passed. Artifacts are in " << outputDirectory.string() << '\n';
    }
} // namespace

int main(const int argc, char** argv) {
#ifdef _WIN32
    configureConsoleWidth();
#endif
    // So that a log of the output has each line when it is written.
    std::cout << std::unitbuf;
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
            std::cout << "[integration] Hitman: Absolution: " << arguments.absolutionDirectory.string() << '\n'
                      << "[integration] Blender: " << arguments.blenderExecutable.string() << '\n'
                      << "[integration] Output: " << arguments.outputDirectory.string() << '\n'
                      << "[integration] Scene: " << arguments.scenePath << '\n'
                      << "[integration] Textures: " << (arguments.textures ? "yes" : "no")
                      << ", LODs: " << arguments.lodMask << '\n';
            runIntegration(arguments);
            std::cout << "[pass] Hitman: Absolution end-to-end integration test completed successfully.\n";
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
