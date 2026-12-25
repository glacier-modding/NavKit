#include "../../include/NavKit/bulk/ModResources.h"

#include "../../include/NavKit/bulk/BulkGenerator.h"
#include "../../include/NavKit/bulk/LivePipeline.h"
#include "../../include/NavKit/module/BrickModExport.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/util/GlacierBrick.h"
#include "../../include/NavKit/util/HitmanResources.h"

#include <chrono>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>

namespace NavKit::ModResources {
    namespace {
        /// Runs Blender as BrickModExport asks, so that cancelling stops it.
        bool runBlender(const std::vector<std::string>& arguments, const std::filesystem::path& logFile) {
#ifdef _WIN32
            std::vector<std::wstring> wideArguments;
            for (const std::string& argument : arguments) {
                wideArguments.push_back(std::filesystem::u8path(argument).wstring());
            }
            unsigned long exitCode = 0;
            return LivePipeline::runLoggedCommand(std::filesystem::u8path(NavKitSettings::getInstance().blenderPath),
                       wideArguments, logFile.parent_path(), logFile, std::chrono::minutes(60),
                       exitCode) == LivePipeline::CommandResult::Finished &&
                exitCode == 0;
#else
            (void)arguments;
            (void)logFile;
            throw std::runtime_error("Filling in mods is only supported on Windows.");
#endif
        }

        void loadScene(const std::filesystem::path& sceneFile) {
            Scene& scene = Scene::getInstance();
            scene.loadedSceneFile = sceneFile.string();
            scene.loadScene(
                scene.loadedSceneFile, [] {},
                [&sceneFile] { throw std::runtime_error("Could not read the scene " + sceneFile.string() + "."); });
            scene.state.loaded = true;
        }
    } // namespace

    Check checkContent(const std::filesystem::path& content) {
        std::set<std::string> files;
        const std::string metadata = HitmanResources::isChunkFolder(content) ? ".meta.json" : ".metadata.json";
        if (std::filesystem::is_directory(content)) {
            for (const auto& entry : std::filesystem::directory_iterator(content)) {
                files.insert(entry.path().filename().string());
            }
        }
        const std::regex converted(R"(\[assembly:/_pro/scenes/navkit/(?:hma|knt)/[^\]]*\]\.pc_(\w+))");
        const std::map<std::string, std::string> types{{"prim", "PRIM"}, {"aloc", "ALOC"}, {"mi", "MATI"},
            {"texture", "TEXT"}, {"mipblock1", "TEXD"}, {"borg", "BORG"}, {"mjba", "MJBA"}, {"rtn", "MRTN"}};
        Check check;
        std::set<std::string> missing;
        for (const std::string& file : files) {
            if (!file.ends_with(".json")) {
                continue;
            }
            const std::vector<char> data = Bulk::readBinaryFile(content / file);
            const std::string text(data.begin(), data.end());
            for (std::sregex_iterator match(text.begin(), text.end(), converted), end; match != end; ++match) {
                const auto type = types.find((*match)[1]);
                if (type == types.end()) {
                    continue;
                }
                ++check.references;
                const std::string path = match->str();
                const std::string name = GlacierBrick::pathHash(path, Scene::GAME_HM3) + "." + type->second;
                if (!files.contains(name) || !files.contains(name + metadata)) {
                    missing.insert(path);
                }
            }
        }
        check.missing.assign(missing.begin(), missing.end());
        return check;
    }

    std::optional<std::filesystem::path> modOfScene(const std::filesystem::path& sceneFile) {
        for (std::filesystem::path folder = sceneFile.parent_path(); !folder.empty() && folder != folder.parent_path();
            folder = folder.parent_path()) {
            if (std::filesystem::is_regular_file(folder / "manifest.json")) {
                return folder;
            }
        }
        return std::nullopt;
    }

    std::string problem(const Job& job, const Installs& installs) {
        if (!std::filesystem::is_regular_file(job.sceneFile)) {
            return "There is no scene " + job.sceneFile.string() + ".";
        }
        if (!std::filesystem::is_regular_file(job.modDirectory / "manifest.json")) {
            return job.modDirectory.string() + " is not a mod's folder: it has no manifest.json.";
        }
        if (!std::filesystem::is_regular_file(installs.blender)) {
            return "Set the Blender executable in Settings > NavKit Settings first.";
        }
        if (installs.absolution.empty() && installs.firstLight.empty()) {
            return "Set the Absolution or First Light folder in Settings > NavKit Settings first.";
        }
        return {};
    }

    Filled fill(const Job& job, const Installs& installs, const std::filesystem::path& workDirectory,
        const std::function<void(const std::string&)>& onStep) {
        LivePipeline::throwIfCancelled();
        if (const std::string reason = problem(job, installs); !reason.empty()) {
            throw std::runtime_error(reason);
        }
        std::filesystem::create_directories(workDirectory);
        onStep("Loading the scene");
        loadScene(job.sceneFile);
        const std::string game = Scene::getInstance().game;
        if (!BrickModExport::canConvert(game, Scene::GAME_HM3)) {
            throw std::runtime_error("The scene is of " + Scene::gameName(game) +
                "; only mods made of 007 First Light and Hitman: Absolution scenes need that game's files.");
        }
        NavKitSettings& settings = NavKitSettings::getInstance();
        settings.outputFolder = workDirectory.string();
        settings.blenderPath = installs.blender.string();
        if (game == Scene::GAME_HMA) {
            if (installs.absolution.empty()) {
                throw std::runtime_error("The scene is of Hitman: Absolution: set the Absolution folder in Settings > "
                                         "NavKit Settings first.");
            }
            settings.absolutionFolder = installs.absolution.string();
        } else {
            if (installs.firstLight.empty()) {
                throw std::runtime_error("The scene is of 007 First Light: set the First Light folder in Settings > "
                                         "NavKit Settings first.");
            }
            onStep("Scanning 007 First Light's files");
            LivePipeline::initFirstLightRpkg(installs.firstLight, installs.blender, workDirectory);
        }
        LivePipeline::throwIfCancelled();

        onStep("Converting " + Scene::gameName(game) + "'s files");
        BrickModExport& exporter = BrickModExport::getInstance();
        exporter.runBlender = runBlender;
        const BrickModExport::ExportedResources exported = exporter.exportResources(job.modDirectory, Scene::GAME_HM3);
        LivePipeline::throwIfCancelled();
        Filled filled{exported.primsConverted, exported.textures, exported.alocsConverted, exported.groundTiles,
            exported.warnings};

        onStep("Checking the mod");
        const Check check = checkContent(exported.directory);
        if (check.references == 0) {
            filled.warnings.push_back("No file of the mod uses the converted files. Is this the mod's folder?");
        } else if (!check.missing.empty()) {
            filled.warnings.push_back(std::to_string(check.missing.size()) +
                " files that the mod uses are still missing, such as " + check.missing.front() +
                ". Is this the scene that the mod was made of?");
        }
        return filled;
    }
} // namespace NavKit::ModResources
