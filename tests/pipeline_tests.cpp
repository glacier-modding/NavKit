#include "../include/NavKit/bulk/BulkGenerator.h"
#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/module/BrickExport.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/Navp.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Rpkg.h"
#include "../include/NavKit/module/Scene.h"
#include "../include/NavKit/module/SceneMesh.h"
#include "../include/NavKit/util/FirstLightMaterials.h"
#include "../include/NavKit/util/GlacierBrick.h"
#include "../include/NavKit/util/TerrainData.h"
#include "brick_mod_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <regex>
#include <chrono>
#include <filesystem>
#include <optional>
#include <set>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <conio.h>
#endif
#include <wx/init.h>
#include <wx/stdpaths.h>

namespace {
    using namespace BrickModChecks;
    using namespace NavKit::LivePipeline;

    struct IntegrationArguments {
        std::filesystem::path hitmanDirectory;
        std::filesystem::path blenderExecutable;
        std::filesystem::path outputDirectory;
        std::string gameVersion = "steam";
        bool interactiveMode = false;
        std::string game = "hm3"; // hm3, or knt for 007 First Light
        /// For 007 First Light: the HITMAN 3 install its scene is played in, as a HITMAN 3 mod.
        std::filesystem::path hitman3Directory;
        /// An earlier run's folder, whose extracted scene and, for 007 First Light, NAVP are used instead of extracting
        /// the level from the running game. For HITMAN 3, only with exportOnly.
        std::filesystem::path existingRun;
        /// For 007 First Light: leave HITMAN running in the mod's scene, and restore Simple Mod Framework once it is
        /// closed.
        bool keepPlaying = false;
        /// With existingRun: only build the scene mesh with textures and, for 007 First Light, write the mod, to the
        /// folders "scene-mesh" and "mod" in the output directory.
        bool exportOnly = false;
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
        std::string hitman3;
        std::string existingRun;
        bool keepPlaying = false;
        bool exportOnly = false;
        for (int index = 1; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--keep-playing") {
                keepPlaying = true;
            } else if (argument == "--export-only") {
                exportOnly = true;
            } else if (argument == "--hitman3") {
                require(index + 1 < argc, "--hitman3 requires HITMAN 3's folder.");
                hitman3 = argv[++index];
            } else if (argument == "--existing-run") {
                require(index + 1 < argc, "--existing-run requires an earlier run's folder.");
                existingRun = argv[++index];
            } else if (argument == "--gameversion") {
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
            "[--gameversion steam] [--game hm3|knt] [--hitman3 <HITMAN 3 folder>] [--existing-run <run folder>] "
            "[--keep-playing] [--export-only] "
            "[--interactivemode true|false]");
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

        if (hitman3.empty()) {
            hitman3 = configuredPaths.hitman;
        }
        return {std::filesystem::u8path(hitman), std::filesystem::u8path(blender), std::filesystem::u8path(output),
            gameVersion, interactiveMode, game, std::filesystem::u8path(hitman3), std::filesystem::u8path(existingRun),
            keepPlaying, exportOnly};
    }

    // Exports the scene as a brick, and checks that its meshes are named by templates that the game has: each mesh's
    // factory is a TEMP, and its blueprint is the TBLU that TEMP references. First Light's are checked in its RPKGs,
    // which are the ones scanned while its scene is loaded.
    void exportAndValidateBrick(const std::filesystem::path& directory) {
        const BrickExport::Exported exported = BrickExport::getInstance().exportBrick(directory, "integration");
        require(std::filesystem::is_regular_file(exported.brickFile), "The brick was not written.");
        require(exported.meshCount > 0, "The brick has no meshes; the scene's meshes have no templates.");
        const std::vector<Json::Mesh>& meshes = Scene::getInstance().meshes;
        const size_t templated = static_cast<size_t>(std::ranges::count_if(
            meshes, [](const Json::Mesh& mesh) { return !mesh.factory.empty() && !mesh.blueprint.empty(); }));
        // NavKitSDKMod can't find the templates of some of First Light's meshes, such as those of parked vehicles,
        // and the brick leaves them out.
        const bool firstLight = Scene::getInstance().game == Scene::GAME_KNT;
        const size_t required = firstLight ? meshes.size() * 9 / 10 : meshes.size();
        require(templated >= required,
            "Only " + std::to_string(templated) + " of the scene's " + std::to_string(meshes.size()) +
                " meshes have a template" + (firstLight ? "; at least 90% should." : "."));
        std::set<std::string> checked;
        for (const Json::Mesh& mesh : meshes) {
            if (mesh.factory.empty() || mesh.blueprint.empty() || checked.size() >= 40 ||
                !checked.insert(mesh.factory).second) {
                continue;
            }
            const std::optional<NavKit::Bulk::ResourceInfo> factory = NavKit::Bulk::getResourceInfo(mesh.factory);
            require(factory.has_value() && factory->type == "TEMP",
                "Mesh " + mesh.entity.name + "'s factory " + mesh.factory + " is not a TEMP in the game.");
            require(std::ranges::any_of(factory->references,
                        [&mesh](const NavKit::Bulk::ResourceReference& reference) {
                            return reference.type == "TBLU" && reference.hash == mesh.blueprint;
                        }),
                "Mesh " + mesh.entity.name + "'s blueprint " + mesh.blueprint + " is not the TBLU of its TEMP " +
                    mesh.factory + ".");
        }
        std::cout << "[integration] The brick has " << exported.entityCount << " entities, " << exported.meshCount
                  << " of them meshes, and " << exported.resourceFiles.size() << " resources; checked "
                  << checked.size() << " mesh templates in the RPKGs.\n";
    }

    // A Simple Mod Framework mod holding the exported brick and its scene, enabled in SMF's config.json, until
    // restore() or destruction, which put config.json back, remove the mod and deploy again.
    class ScopedBrickMod {
    public:
        static constexpr const char* MOD_ID = "NavKit.IntegrationBrick";

        ScopedBrickMod(std::filesystem::path hitmanDirectory, std::filesystem::path smfDirectory,
            std::filesystem::path logDirectory) :
            hitmanDirectory(std::move(hitmanDirectory)), smfDirectory(std::move(smfDirectory)),
            logDirectory(std::move(logDirectory)),
            modDirectory(this->smfDirectory / "Mods" / "NavKitIntegrationBrick") {
            const std::vector<char> config = NavKit::Bulk::readBinaryFile(this->smfDirectory / "config.json");
            originalConfig.assign(config.begin(), config.end());
        }

        ~ScopedBrickMod() {
            try {
                restore();
            } catch (const std::exception& error) {
                std::cerr << "[integration] Could not restore Simple Mod Framework: " << error.what() << '\n';
            }
        }

        ScopedBrickMod(const ScopedBrickMod&) = delete;
        ScopedBrickMod& operator=(const ScopedBrickMod&) = delete;

        // Writes the mod with the files of @p brickDirectory in the content folder of @p chunk, with the brick's scene
        // in the packagedefinition of @p partition, and deploys it.
        void deploy(const std::filesystem::path& brickDirectory, const std::string& chunk, const std::string& partition,
            const std::string& sceneLoadPath) {
            std::filesystem::remove_all(modDirectory);
            const std::filesystem::path content = modDirectory / "content" / chunk;
            std::filesystem::create_directories(content);
            for (const auto& entry : std::filesystem::directory_iterator(brickDirectory)) {
                // The .metadata.json files are for SMF v3; SMF 2 reads the .meta.json beside them.
                if (entry.is_regular_file() && !entry.path().filename().string().ends_with(".metadata.json")) {
                    std::filesystem::copy_file(entry.path(), content / entry.path().filename());
                }
            }
            std::ofstream manifest(modDirectory / "manifest.json", std::ios::binary | std::ios::trunc);
            manifest << R"({"id":")" << MOD_ID << R"(","name":"NavKit integration brick",)"
                     << R"("description":"The brick of NavKit's integration test. It is removed after the test.",)"
                     << R"("authors":["NavKit"],"version":"1.0.0","frameworkVersion":"2.33.6",)"
                     << R"("contentFolders":["content"],"packagedefinition":[{"type":"entity","partition":")"
                     << partition << R"(","path":"[)" << sceneLoadPath << R"(].entitytemplate"}]})";
            manifest.close();
            require(static_cast<bool>(manifest), "Could not write the brick mod's manifest.json.");
            NavKit::Bulk::enableSmfMod(smfDirectory, {MOD_ID, "NavKit integration brick"});
            deployed = true;
            NavKit::Bulk::deployWithSmf(hitmanDirectory, smfDirectory, logDirectory / "smf-deploy-brick.log");
        }

        void restore() {
            if (restored) {
                return;
            }
            restored = true;
            std::ofstream config(smfDirectory / "config.json", std::ios::binary | std::ios::trunc);
            config << originalConfig;
            config.close();
            std::error_code ignored;
            std::filesystem::remove_all(modDirectory, ignored);
            if (deployed) {
                std::cout << "[integration] Deploying the mods as they were before the test...\n";
                NavKit::Bulk::deployWithSmf(hitmanDirectory, smfDirectory, logDirectory / "smf-deploy-restore.log");
            }
        }

    private:
        std::filesystem::path hitmanDirectory;
        std::filesystem::path smfDirectory;
        std::filesystem::path logDirectory;
        std::filesystem::path modDirectory;
        std::string originalConfig;
        bool deployed = false;
        bool restored = false;
    };

    // Plays the exported brick in HITMAN: deploys it with Simple Mod Framework in the partition of the mission it
    // came from, so the game has its meshes' templates, starts its scene, and checks that 47 is there and walks when
    // W is held. HITMAN must be closed. Simple Mod Framework's mods are deployed as they were afterwards.
    void playBrickInHitman(const std::filesystem::path& hitmanDirectory, const std::string_view gameVersion,
        const std::filesystem::path& brickDirectory, const std::string& missionScenePath,
        const std::filesystem::path& outputDirectory) {
        const std::filesystem::path smfDirectory = hitmanDirectory / "Simple Mod Framework";
        require(std::filesystem::is_regular_file(smfDirectory / "Deploy.exe"),
            "Simple Mod Framework is not installed in " + smfDirectory.string() + ".");
        const std::optional<NavKit::Bulk::ResourceInfo> missionScene =
            NavKit::Bulk::getResourceInfo(NavKit::Bulk::sceneTempHash(missionScenePath));
        require(missionScene.has_value(), "Could not find the mission's scene in the RPKGs.");
        const std::string partitionFile = std::filesystem::path(missionScene->partition).filename().string();
        std::smatch match;
        static const std::regex chunkPattern(R"(^chunk(\d+))", std::regex::icase);
        require(std::regex_search(partitionFile, match, chunkPattern),
            "Could not tell the chunk of the mission's partition " + missionScene->partition + ".");
        // A scene sees only its own partition and those above it. The brick's sky is in base (chunk1), so a mission
        // in super (chunk0), such as The Facility, has its brick in base, which still sees the mission's templates.
        const size_t chunkNumber = std::max<size_t>(std::stoul(match[1].str()), 1);
        const std::vector<std::string> partitions = NavKit::Bulk::readPartitionNames(hitmanDirectory);
        require(chunkNumber < partitions.size(), "The game has no partition for chunk " + match[1].str() + ".");
        const std::string sceneLoadPath = GlacierBrick::sceneLoadPath("integration");

        ScopedBrickMod mod(hitmanDirectory, smfDirectory, outputDirectory);
        std::cout << "[integration] Deploying the brick with Simple Mod Framework in partition "
                  << partitions[chunkNumber] << " (chunk" << chunkNumber << ")...\n";
        mod.deploy(brickDirectory, "chunk" + std::to_string(chunkNumber), partitions[chunkNumber], sceneLoadPath);

        {
            ScopedAutoLoadScene autoLoadScene(hitmanDirectory / "Retail" / "mods.ini", sceneLoadPath);
            const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::minutes(4);
            (void)GameConnection::getInstance().closeConnection();
            std::cout << "[integration] Starting the brick's scene in HITMAN...\n";
            launchHitmanAndWaitForNavKitSDKMod(hitmanDirectory, gameVersion, deadline);
            waitForMissionToLoad(sceneLoadPath, deadline);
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
            closeHitmanGame(hitmanDirectory);
            (void)GameConnection::getInstance().closeConnection();
            require(moved >= 0.5f,
                "47 did not move when W was held in the brick's scene; it moved " + std::to_string(moved) + " m.");
            autoLoadScene.restore();
        }
        mod.restore();
    }

    // Builds the loaded scene's PRIM scene mesh with its textures, in @p folder.
    void buildTexturedSceneMesh(const std::filesystem::path& scenePath, const std::filesystem::path& folder) {
        std::cout << "[integration] Building the scene mesh with textures in " << folder.string() << "...\n";
        std::filesystem::create_directories(folder);
        NavKitSettings::getInstance().outputFolder = folder.string();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        sceneMesh.meshTypeForBuild = PRIM;
        sceneMesh.applyTextures = sceneMesh.extractTextures = true;
        sceneMesh.extractResourcesAndStartSceneMeshBuild();
        require(!sceneMesh.errorExtracting, "Could not extract the scene mesh's resources.");
        const std::filesystem::path glb = folder / "output.glb";
        require(runBlenderFromTest({"-b", "--factory-startup", "-P", "Glacier2Glb.py", "--", scenePath.string(),
                                       glb.string(), "PRIM", "11111111", "instance", "false", "true"},
                    folder / "Glacier2Glb.log"),
            "Glacier2Glb.py failed; see its log in " + folder.string() + ".");
        // The GLB's JSON lists the images of its materials.
        const std::vector<char> data = NavKit::Bulk::readBinaryFile(glb);
        const std::string text(data.begin(), data.end());
        const std::regex image(R"("image/png")");
        const auto images = std::distance(std::sregex_iterator(text.begin(), text.end(), image), {});
        std::cout << "[integration] The scene mesh has " << images << " textures.\n";
        require(images > 0, "The scene mesh has no textures.");
    }

    // 007 First Light, which NavKit can't start in a level: the game must be running with NavKitSDKMod, or start with
    // it, and a level loaded within the timeout. The game is left running. With @p existingRun, that run's extracted
    // scene and NAVP are used instead.
    void runFirstLightIntegration(const std::filesystem::path& firstLightDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputRoot,
        const std::filesystem::path& hitmanDirectory, const std::filesystem::path& existingRun, const bool keepPlaying,
        const bool exportOnly) {
        initFirstLightRpkg(firstLightDirectory, blenderExecutable, outputRoot);
        if (!existingRun.empty()) {
            std::cout << "[integration] Loading the scene and NAVP of " << existingRun.string() << "...\n";
            loadExtractedScene(existingRun);
            require(Scene::getInstance().game == Scene::GAME_KNT, "The run's scene is not from 007 First Light.");
            Navp::getInstance().loadNavMesh((existingRun / "output.navp").string(), false);
            require(Navp::getInstance().navMesh != nullptr, "Could not load the run's NAVP.");
            if (exportOnly) {
                exportMod(outputRoot / "mod", "NavKitIntegrationFirstLight");
                buildTexturedSceneMesh(existingRun / "output.nav.json", outputRoot / "scene-mesh");
            } else {
                playModInHitman(hitmanDirectory, "NavKitIntegrationFirstLight", keepPlaying);
            }
            std::cout << "[integration] Passed.\n";
            return;
        }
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
        std::cout << "[integration] Exporting and validating the Glacier brick...\n";
        exportAndValidateBrick(outputDirectory / "brick");
        (void)GameConnection::getInstance().closeConnection();
        playModInHitman(hitmanDirectory, "NavKitIntegrationFirstLight", keepPlaying);
        std::cout << "[integration] Passed. Artifacts are in " << outputDirectory.string() << '\n';
    }

    void runIntegration(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& blenderExecutable,
        const std::filesystem::path& outputRoot, const std::string_view gameVersion,
        const std::filesystem::path& existingRun, const bool exportOnly) {
        require(
            existingRun.empty() == !exportOnly, "For HITMAN 3, --existing-run needs --export-only and the reverse.");
        initRpkg(hitmanDirectory, blenderExecutable, outputRoot);
        if (exportOnly) {
            loadExtractedScene(existingRun);
            require(Scene::getInstance().game == Scene::GAME_HM3, "The run's scene is not from HITMAN 3.");
            buildTexturedSceneMesh(existingRun / "output.nav.json", outputRoot / "scene-mesh");
            std::cout << "[integration] Passed.\n";
            return;
        }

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
        std::cout << "[integration] Exporting and validating the Glacier brick...\n";
        exportAndValidateBrick(outputDirectory / "brick");
        autoLoadScene.restore();
        std::cout << "[integration] Playing the brick in HITMAN...\n";
        playBrickInHitman(
            hitmanDirectory, std::string(gameVersion), outputDirectory / "brick", scenePath, outputDirectory);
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
                runFirstLightIntegration(arguments.hitmanDirectory, arguments.blenderExecutable,
                    arguments.outputDirectory, arguments.hitman3Directory, arguments.existingRun, arguments.keepPlaying,
                    arguments.exportOnly);
            } else {
                runIntegration(arguments.hitmanDirectory, arguments.blenderExecutable, arguments.outputDirectory,
                    arguments.gameVersion, arguments.existingRun, arguments.exportOnly);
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
