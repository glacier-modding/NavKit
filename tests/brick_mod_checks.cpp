#include "brick_mod_checks.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>
#include <thread>

#include "../include/NavKit/bulk/BulkGenerator.h"
#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Scene.h"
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

    BrickModExport::Exported exportMod(const std::filesystem::path& modDirectory, const std::string& name) {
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
        const std::regex ownPath(R"(\[assembly:/_pro/scenes/navkit/)" + GlacierBrick::fileName(exported.sourceGame) +
            R"(/[^\]]*\]\.pc_(\w+))");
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

    void playModInHitman(
        const std::filesystem::path& hitmanDirectory, const std::string& name, const bool keepPlaying) {
        const std::filesystem::path smfDirectory = hitmanDirectory / "Simple Mod Framework";
        require(std::filesystem::is_regular_file(smfDirectory / "Deploy.exe"),
            "Simple Mod Framework is not installed in " + smfDirectory.string() + ".");
        NavKitSettings::getInstance().hitmanFolder = hitmanDirectory.string();
        const std::optional<std::filesystem::path> modDirectory =
            BrickModExport::smfModDirectory(name, Scene::getInstance().game, Scene::GAME_HM3);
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
            const BrickModExport::Exported exported = exportMod(*modDirectory, name);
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
} // namespace BrickModChecks
