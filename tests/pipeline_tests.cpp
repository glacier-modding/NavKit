#include "../include/NavKit/bulk/BulkGenerator.h"
#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/module/BrickExport.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/BrickModExport.h"
#include "../include/NavKit/module/Navp.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Rpkg.h"
#include "../include/NavKit/module/Scene.h"
#include "../include/NavKit/util/FirstLightMaterials.h"
#include "../include/NavKit/util/GlacierBrick.h"
#include "../include/NavKit/util/TerrainData.h"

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
        /// For 007 First Light: an earlier run's folder, whose extracted scene and NAVP are used instead of
        /// extracting the level from the running game.
        std::filesystem::path existingRun;
        /// For 007 First Light: leave HITMAN running in the mod's scene, and restore Simple Mod Framework once it is
        /// closed.
        bool keepPlaying = false;
        /// For 007 First Light: only write the mod and build the scene mesh with textures, to the
        /// folders "mod" and "scene-mesh" in the output directory.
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

    float distanceBetween(const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    }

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

    // Without a wxWidgets application, NavKit's CommandRunner can't start Blender.
    bool runBlenderFromTest(const std::vector<std::string>& arguments, const std::filesystem::path& logFile) {
        std::vector<std::wstring> wideArguments;
        for (const std::string& argument : arguments) {
            // The script is read from the source folder, as the tests have no copy beside them.
            const std::filesystem::path path = std::filesystem::u8path(argument);
            wideArguments.push_back(path.filename() == "Glacier2Glb.py" ? resourceFile("Glacier2Glb.py").wstring()
                    : path.filename() == "alocgen" ? std::filesystem::u8path(NAVKIT_TEST_ALOCGEN_DIR).wstring()
                                                   : path.wstring());
        }
        unsigned long exitCode = 0;
        const CommandResult result =
            runLoggedCommand(std::filesystem::u8path(NavKitSettings::getInstance().blenderPath), wideArguments,
                logFile.parent_path(), logFile, std::chrono::minutes(30), exitCode);
        return result == CommandResult::Finished && exitCode == 0;
    }

    // Builds the loaded 007 First Light scene's PRIM scene mesh with its textures, in @p folder.
    void buildTexturedFirstLightSceneMesh(const std::filesystem::path& scenePath, const std::filesystem::path& folder) {
        std::cout << "[integration] Building the scene mesh with textures in " << folder.string() << "...\n";
        const Scene& scene = Scene::getInstance();
        std::filesystem::create_directories(folder);
        std::set<std::string> prims;
        for (const Json::Mesh& mesh : scene.meshes) {
            prims.insert(mesh.primHash);
        }
        Rpkg::extractResourcesFromRpkgs({prims.begin(), prims.end()}, "PRIM", folder / "prim");
        TerrainData::extract(scene.terrains, false, folder / TerrainData::FOLDER_NAME);
        FirstLightMaterials::extractScene(
            folder / FirstLightMaterials::SCENE_FOLDER, folder / TerrainData::FOLDER_NAME);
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

    // Exports the loaded 007 First Light scene as a HITMAN 3 mod to @p modDirectory, and checks that the mod has what
    // its entities and resources name.
    BrickModExport::Exported exportFirstLightMod(const std::filesystem::path& modDirectory, const std::string& name) {
        BrickModExport::getInstance().runBlender = runBlenderFromTest;
        std::cout << "[integration] Exporting the scene as a HITMAN 3 mod to " << modDirectory.string() << "...\n";
        const BrickModExport::Exported exported =
            BrickModExport::getInstance().exportMod(modDirectory, name, Scene::GAME_HM3);
        for (const std::string& warning : exported.warnings) {
            std::cout << "[integration] Warning: " << warning << '\n';
        }
        std::cout << "[integration] The mod has " << exported.meshCount << " meshes and " << exported.primsConverted
                  << " converted PRIMs (" << exported.primsNotConverted << " not converted).\n";
        require(exported.primsConverted > 0, "No PRIMs were converted.");
        require(exported.meshCount > 0, "The mod's brick has no meshes.");
        const std::filesystem::path content = modDirectory / "content" / BrickModExport::contentChunk(Scene::GAME_HM3);
        const size_t prims = static_cast<size_t>(std::ranges::count_if(std::filesystem::directory_iterator(content),
            [](const std::filesystem::directory_entry& entry) { return entry.path().extension() == ".PRIM"; }));
        require(prims == exported.primsConverted + exported.groundTiles,
            "The mod has " + std::to_string(prims) + " PRIMs, not " +
                std::to_string(exported.primsConverted + exported.groundTiles) + ".");
        // Each texture, material, ALOC and PRIM of the mod that another of its files references is in it.
        std::set<std::string> files;
        for (const auto& entry : std::filesystem::directory_iterator(content)) {
            files.insert(entry.path().filename().string());
        }
        const auto requireFile = [&](const std::string& path, const std::string& type) {
            const std::string file = GlacierBrick::pathHash(path, Scene::GAME_HM3) + "." + type;
            require(files.contains(file) && files.contains(file + ".meta.json"), "The mod has no " + path + ".");
        };
        size_t references = 0;
        const std::regex ownPath(R"(\[assembly:/_pro/scenes/navkit/knt/[^\]]*\]\.pc_(\w+))");
        const std::map<std::string, std::string> types{
            {"prim", "PRIM"}, {"aloc", "ALOC"}, {"mi", "MATI"}, {"texture", "TEXT"}, {"mipblock1", "TEXD"}};
        for (const std::string& file : files) {
            if (!file.ends_with(".json")) {
                continue;
            }
            const std::vector<char> data = NavKit::Bulk::readBinaryFile(content / file);
            const std::string text(data.begin(), data.end());
            for (std::sregex_iterator match(text.begin(), text.end(), ownPath), end; match != end; ++match) {
                requireFile(match->str(), types.at((*match)[1]));
                ++references;
            }
        }
        std::cout << "[integration] The mod has " << exported.textures << " textures and " << exported.groundTiles
                  << " tiles of ground; checked " << references << " references.\n";
        require(exported.textures > 0, "No textures were converted.");
        std::cout << "[integration] The mod has the collision of " << exported.alocsConverted << " ALOCs.\n";
        require(exported.alocsConverted > 0, "No collision was converted.");
        require(Scene::getInstance().terrains.empty() || exported.groundTiles > 0, "The terrain was not converted.");
        return exported;
    }

    // Exports the loaded 007 First Light scene as a HITMAN 3 mod into HITMAN's Simple Mod Framework, deploys it, starts
    // its scene in HITMAN 3 and checks that 47 walks in it. SMF's config.json is restored, the mod removed and the mods
    // deployed again after.
    void playFirstLightSceneInHitman(const std::filesystem::path& hitmanDirectory, const bool keepPlaying) {
        const std::filesystem::path smfDirectory = hitmanDirectory / "Simple Mod Framework";
        require(std::filesystem::is_regular_file(smfDirectory / "Deploy.exe"),
            "Simple Mod Framework is not installed in " + smfDirectory.string() + ".");
        NavKitSettings::getInstance().hitmanFolder = hitmanDirectory.string();
        const std::string name = "NavKitIntegrationFirstLight";
        const std::optional<std::filesystem::path> modDirectory =
            BrickModExport::smfModDirectory(name, Scene::GAME_KNT, Scene::GAME_HM3);
        require(modDirectory.has_value(), "HITMAN's Simple Mod Framework has no Mods folder.");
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
                NavKit::Bulk::deployWithSmf(hitmanDirectory, smfDirectory, deployLog);
            }
        };
        try {
            const BrickModExport::Exported exported = exportFirstLightMod(*modDirectory, name);
            const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::minutes(15);
            deployed = true;
            std::cout << "[integration] Deploying the mod with Simple Mod Framework and starting its scene...\n";
            deploySmfModAndStartScene(
                hitmanDirectory, exported.modId, exported.modName, exported.sceneLoadPath, deployLog, deadline);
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
                exportFirstLightMod(outputRoot / "mod", "NavKitIntegrationFirstLight");
                buildTexturedFirstLightSceneMesh(existingRun / "output.nav.json", outputRoot / "scene-mesh");
            } else {
                playFirstLightSceneInHitman(hitmanDirectory, keepPlaying);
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
        playFirstLightSceneInHitman(hitmanDirectory, keepPlaying);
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
