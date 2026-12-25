#include "../../include/NavKit/module/BrickModExport.h"

#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/BrickExport.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/AbsolutionMaterials.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/NavKit/util/CommandRunner.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/FirstLightMaterials.h"
#include "../../include/NavKit/util/GlacierActs.h"
#include "../../include/NavKit/util/GlacierBrick.h"
#include "../../include/NavKit/util/GlacierCampaign.h"
#include "../../include/NavKit/util/GlacierLighting.h"
#include "../../include/NavKit/util/GlacierMap.h"
#include "../../include/NavKit/util/GlacierMaterial.h"
#include "../../include/NavKit/util/HitmanResources.h"
#include "../../include/NavKit/util/NavMeshTriangles.h"
#include "../../include/NavKit/util/OutfitBricks.h"
#include "../../include/NavKit/util/TerrainData.h"
#include "../../include/NavKit/util/Threading.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

#include <wx/msgdlg.h>
#include <wx/textdlg.h>

namespace {
    constexpr uint32_t GROUND_TILE_SIDE = 2048; // the pixels to a side of 256 metres of ground

    void writeText(const std::filesystem::path& file, const std::string& text) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            throw std::runtime_error("could not write '" + file.string() + "'");
        }
    }

    std::vector<uint8_t> readBytes(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            throw std::runtime_error("could not read '" + file.string() + "'");
        }
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    std::string upper(std::string value) {
        std::ranges::transform(
            value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return value;
    }

    struct Converted {
        std::map<std::string, size_t> slots; // how many resources a PRIM uses, by its hash in the source game
        std::map<std::string, size_t> rigSlots; // which of them is its bone rig, for the weighted ones
        std::map<std::string, size_t> chosenRigs; // which of its rigs a character was fitted to
        std::set<std::string> rigs;
        std::vector<std::string> failures;
    };

    // The results Glacier2Glb.py's --convert-prims writes to navkit_converted_prims.txt.
    Converted readConversionResults(const std::filesystem::path& resultsFile) {
        std::ifstream in(resultsFile);
        if (!in) {
            throw std::runtime_error("Blender did not finish converting the PRIMs; see the log.");
        }
        Converted converted;
        for (std::string line; std::getline(in, line);) {
            std::istringstream fields(line);
            std::string tag;
            std::string file;
            fields >> tag >> file;
            const std::string hash = upper(std::filesystem::path(file).stem().string());
            if (tag == "NAVKIT_PRIM_CONVERTED") {
                size_t slots = 1;
                fields >> slots;
                converted.slots[hash] = std::max<size_t>(slots, 1);
                if (size_t rigSlot = 0; fields >> rigSlot) {
                    converted.rigSlots[hash] = rigSlot;
                    if (size_t chosen = 0; fields >> chosen) {
                        converted.chosenRigs[hash] = chosen;
                    }
                }
            } else if (tag == "NAVKIT_PRIM_RIG_CONVERTED") {
                converted.rigs.insert(hash);
            } else if (tag == "NAVKIT_PRIM_FAILED") {
                std::string reason;
                std::getline(fields, reason);
                converted.failures.push_back(hash + ":" + reason);
            }
        }
        return converted;
    }

    bool runBlenderWithCommandRunner(const std::vector<std::string>& arguments, const std::filesystem::path&) {
        std::string command = "\"" + NavKitSettings::getInstance().blenderPath + "\"";
        for (const std::string& argument : arguments) {
            command += argument.starts_with("-") ? " " + argument : " \"" + argument + "\"";
        }
        bool failed = false;
        size_t done = 0;
        CommandRunner::getInstance().runCommandReadingLines(
            command, [] {}, [&failed] { failed = true; },
            [&done](const std::string& line) {
                if (!line.starts_with("NAVKIT_PRIM_")) {
                    return false;
                }
                if (++done % 250 == 0) {
                    Logger::log(NK_INFO, "Converted %zu PRIMs...", done);
                }
                return true;
            });
        return !failed;
    }

    // Converts the @p sourceGame PRIMs and bone rigs @p prims to @p targetGame's of the same names in
    // @p outputDirectory, with Glacier2Glb.py in Blender. After a character's PRIM can be the @p rigs it is fitted
    // with, each after a |, as Glacier2Glb.py's convert_prim_list has them.
    Converted convertPrims(const std::string& sourceGame, const std::string& targetGame,
        const std::vector<std::filesystem::path>& prims, const std::filesystem::path& workDirectory,
        const std::filesystem::path& outputDirectory,
        const std::function<bool(const std::vector<std::string>&, const std::filesystem::path&)>& runBlender,
        const std::map<std::filesystem::path, std::vector<std::filesystem::path>>& rigs = {}) {
        const std::filesystem::path listFile = workDirectory / "prims.txt";
        std::ostringstream list;
        for (const std::filesystem::path& prim : prims) {
            list << prim.string();
            if (const auto found = rigs.find(prim); found != rigs.end()) {
                for (const std::filesystem::path& rig : found->second) {
                    list << '|' << rig.string();
                }
            }
            list << '\n';
        }
        writeText(listFile, list.str());
        const std::vector<std::string> arguments{"-b", "--factory-startup", "-P",
            FileUtil::getApplicationResourcePath("Glacier2Glb.py").string(), "--", "--convert-prims", sourceGame,
            targetGame, listFile.string(), outputDirectory.string(),
            std::to_string(std::max(1u, Threading::getMaxThreads()))};
        const std::filesystem::path log = workDirectory / "convert-prims.log";
        if (!(runBlender ? runBlender(arguments, log) : runBlenderWithCommandRunner(arguments, log))) {
            throw std::runtime_error("Blender could not convert the PRIMs; see the log.");
        }
        return readConversionResults(outputDirectory / "navkit_converted_prims.txt");
    }
    // Writes the Hitman: Absolution PRIMs @p hashes, from the install, to @p outputDirectory. Returns their references,
    // the first of which are what they use, in slot order.
    std::map<std::string, std::vector<std::string>> extractAbsolutionPrims(
        const std::filesystem::path& absolutionFolder, const std::vector<std::string>& hashes,
        const std::filesystem::path& outputDirectory) {
        std::set<uint64_t> ids;
        for (const std::string& hash : hashes) {
            if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(hash)) {
                ids.insert(*id);
            }
        }
        std::map<std::string, std::vector<std::string>> references;
        for (const auto& [id, location] : AbsolutionResources::findResources(absolutionFolder, ids)) {
            const std::string name = AbsolutionPrim::resourceIdName(id);
            try {
                const std::vector<uint8_t> data = AbsolutionResources::readResource(location);
                HitmanResources::writeFile(outputDirectory / (name + ".PRIM"), data.data(), data.size());
            } catch (const std::exception& error) {
                Logger::log(NK_WARN, "Could not extract PRIM %s: %s.", name.c_str(), error.what());
                continue;
            }
            for (const uint64_t reference : location.references) {
                references[name].push_back(AbsolutionPrim::resourceIdName(reference));
            }
        }
        return references;
    }

    // Writes the Hitman: Absolution bone rigs @p hashes, from the install, to @p outputDirectory.
    void extractAbsolutionRigs(const std::filesystem::path& absolutionFolder, const std::set<std::string>& hashes,
        const std::filesystem::path& outputDirectory) {
        std::set<uint64_t> ids;
        for (const std::string& hash : hashes) {
            if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(hash)) {
                ids.insert(*id);
            }
        }
        for (const auto& [id, location] : AbsolutionResources::findResources(absolutionFolder, ids)) {
            const std::string name = AbsolutionPrim::resourceIdName(id);
            try {
                const std::vector<uint8_t> data = AbsolutionResources::readResource(location);
                HitmanResources::writeFile(outputDirectory / (name + ".BORG"), data.data(), data.size());
            } catch (const std::exception& error) {
                Logger::log(NK_WARN, "Could not extract bone rig %s: %s.", name.c_str(), error.what());
            }
        }
    }

    // Whether @p name, of a mesh of Hitman: Absolution's, has @p word in it, between underscores.
    bool hasWord(const std::string& name, const std::string& word) {
        std::istringstream words(upper(name));
        for (std::string one; std::getline(words, one, '_');) {
            if (one == word) {
                return true;
            }
        }
        return false;
    }

    // Whether Hitman: Absolution's name of a character, such as CHAR_Asian_Market_Vendor_Female_01, is a woman's.
    bool isWomansName(const std::string& name) {
        return std::ranges::any_of(
            std::array{"WOMAN", "FEMALE", "F", "NUN", "STRIPPER", "WAITRESS", "MAID", "SECRETARY"},
            [&name](const char* word) { return hasWord(name, word); });
    }

    // What Hitman: Absolution's name of a character is to a player: "Arms Dealer" for CHAR_Arms_Dealer_02_TARGET.
    std::string characterName(const std::string& name) {
        std::string text;
        std::istringstream words(name);
        for (std::string word; std::getline(words, word, '_');) {
            const std::string upperWord = upper(word);
            if (word.empty() || upperWord == "CHAR" || upperWord == "TARGET" ||
                std::ranges::all_of(word, [](const unsigned char c) { return std::isdigit(c); })) {
                continue;
            }
            text += (text.empty() ? "" : " ") + word;
        }
        return text.empty() ? "Target" : text;
    }

    // The target game's materials that NavKit wrote, by the hashes of the source game's.
    struct Materials {
        std::map<std::string, std::string> paths;
        std::set<std::string> lightEffects;
        size_t textures = 0;
        std::vector<std::string> failures;
    };

    Materials writeFirstLightMaterials(
        const std::set<std::string>& hashes, const std::filesystem::path& work, const std::filesystem::path& content) {
        const auto materials = FirstLightMaterials::read(hashes, work);
        const FirstLightMaterials::Textures textures(FirstLightMaterials::texturesOf(materials), work);
        FirstLightMaterials::Written written = FirstLightMaterials::writeMod(materials, textures, content);
        Materials result{std::move(written.paths), {}, written.textures, std::move(written.failures)};
        for (const auto& [hash, material] : materials) {
            if (GlacierMaterial::isLightEffect(material)) {
                result.lightEffects.insert(hash);
            }
        }
        return result;
    }

    Materials writeAbsolutionMaterials(const std::filesystem::path& absolutionFolder,
        const std::set<std::string>& hashes, const std::filesystem::path& content) {
        std::set<uint64_t> ids;
        for (const std::string& hash : hashes) {
            if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(hash)) {
                ids.insert(*id);
            }
        }
        const AbsolutionMaterials::Written written = AbsolutionMaterials::writeMod(absolutionFolder, ids, content);
        Materials result{{}, {}, written.textures, written.failures};
        for (const auto& [id, path] : written.paths) {
            result.paths[AbsolutionPrim::resourceIdName(id)] = path;
        }
        for (const uint64_t id : written.lightEffects) {
            result.lightEffects.insert(AbsolutionPrim::resourceIdName(id));
        }
        return result;
    }
    // Writes the acts of @p routines that are Hitman: Absolution's own to @p content: for each a template, a network
    // like one of HITMAN 3's, and its three clips, which AbsolutionAnimations.py makes in Blender. Returns the
    // templates by GlacierActs::Stop::source.
    std::map<std::string, std::string> writeActs(const std::vector<GlacierActs::Routine>& routines,
        const std::filesystem::path& work, const std::filesystem::path& content, const BrickModExport& blender,
        std::vector<std::string>& warnings) {
        std::map<std::string, bool> sources; // whether each is a clip
        for (const GlacierActs::Routine& routine : routines) {
            for (const GlacierActs::Stop& stop : routine.stops) {
                if (!stop.source.empty()) {
                    sources.emplace(stop.source, stop.isClip);
                }
            }
        }
        if (sources.empty()) {
            return {};
        }
        Logger::log(NK_INFO, "Converting the animations of %zu acts...", sources.size());
        const std::filesystem::path sourceFolder = work / "source";
        const std::filesystem::path targetFolder = work / "target";
        std::filesystem::remove_all(work);
        std::filesystem::create_directories(sourceFolder);
        std::filesystem::create_directories(targetFolder);

        Rpkg::extractResourcesFromRpkgs({GlacierActs::NETWORK}, "MRTN", sourceFolder);
        std::vector<uint8_t> network = readBytes(sourceFolder / (std::string(GlacierActs::NETWORK) + ".MRTN"));
        // The network's own ID, which is after its Morpheme header.
        constexpr size_t idOffset = 0x70;
        constexpr size_t idSize = 16;
        if (network.size() < idOffset + idSize) {
            throw std::runtime_error("HITMAN 3's network of acts could not be read");
        }

        const std::filesystem::path absolutionFolder =
            std::filesystem::u8path(NavKitSettings::getInstance().absolutionFolder);
        std::set<uint64_t> ids;
        for (const auto& [source, isClip] : sources) {
            if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(source)) {
                ids.insert(*id);
            }
        }
        const auto networks = AbsolutionResources::findResources(absolutionFolder, ids);
        ids.clear();
        for (const auto& [id, location] : networks) {
            ids.insert(id);
            ids.insert(location.references.begin(), location.references.end());
        }
        const auto resources = AbsolutionResources::findResources(absolutionFolder, ids);
        std::filesystem::path rig;
        std::map<uint64_t, std::filesystem::path> files;
        for (const auto& [id, location] : resources) {
            if (location.type != "MRTN" && location.type != "MJBA" && location.type != "MRTR") {
                continue;
            }
            const std::filesystem::path file =
                sourceFolder / (AbsolutionPrim::resourceIdName(id) + "." + location.type);
            const std::vector<uint8_t> data = AbsolutionResources::readResource(location);
            HitmanResources::writeFile(file, data.data(), data.size());
            files[id] = file;
            if (location.type == "MRTR") {
                rig = file;
            }
        }

        // Only what comes out of Blender says what was converted, so an act that lacks a file goes there too.
        std::string list;
        for (const auto& [source, isClip] : sources) {
            const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(source);
            if (!id || !files.contains(*id)) {
                continue;
            }
            list += source + "|" + (isClip ? "" : files[*id].string());
            if (isClip) {
                list += "|" + files[*id].string();
            } else {
                for (const uint64_t reference : resources.at(*id).references) {
                    if (const auto clip = files.find(reference);
                        clip != files.end() && clip->second.extension() == ".MJBA") {
                        list += "|" + clip->second.string();
                    }
                }
            }
            list += "\n";
        }
        if (rig.empty() || list.empty()) {
            throw std::runtime_error("Hitman: Absolution's animations could not be read");
        }
        const std::filesystem::path listFile = work / "acts.txt";
        writeText(listFile, list);
        if (!blender.runBlenderWith({"-b", "--factory-startup", "--python-exit-code", "1", "-P",
                                        FileUtil::getApplicationResourcePath("AbsolutionAnimations.py").string(), "--",
                                        rig.string(), listFile.string(), targetFolder.string()},
                work / "convert-acts.log")) {
            throw std::runtime_error("Blender could not convert the animations; see the log");
        }

        std::map<std::string, std::string> acts;
        for (const auto& [source, isClip] : sources) {
            const GlacierActs::Paths paths = GlacierActs::pathsOf(source);
            const std::array clips{
                std::pair{"enter", &paths.enter}, std::pair{"loop", &paths.loop}, std::pair{"exit", &paths.exit}};
            const auto converted = [&](const char* part) { return targetFolder / (source + "_" + part + ".MJBA"); };
            if (!std::ranges::all_of(
                    clips, [&](const auto& clip) { return std::filesystem::exists(converted(clip.first)); })) {
                continue;
            }
            for (const auto& [part, path] : clips) {
                const std::filesystem::path file =
                    content / (GlacierBrick::pathHash(*path, GlacierBrick::GAME_HM3) + ".MJBA");
                std::filesystem::copy_file(converted(part), file, std::filesystem::copy_options::overwrite_existing);
                HitmanResources::writeMetadata(file, *path, "MJBA", {{GlacierActs::PEOPLES_RIG, "1F"}});
            }
            const std::string networkId = GlacierBrick::uuid(paths.network);
            size_t digit = 0;
            for (size_t index = 0; index < idSize; ++index) {
                digit += networkId[digit] == '-' ? 1 : 0;
                network[idOffset + index] = static_cast<uint8_t>(std::stoi(networkId.substr(digit, 2), nullptr, 16));
                digit += 2;
            }
            const std::filesystem::path file =
                content / (GlacierBrick::pathHash(paths.network, GlacierBrick::GAME_HM3) + ".MRTN");
            HitmanResources::writeFile(file, network.data(), network.size());
            HitmanResources::writeMetadata(file, paths.network, "MRTN", GlacierActs::networkReferences(paths));
            writeText(content / ("act_" + source + ".entity.json"), GlacierBrick::actJson(paths));
            acts[source] = paths.templatePath;
        }
        if (acts.size() < sources.size()) {
            warnings.push_back(std::to_string(sources.size() - acts.size()) + " of the " +
                std::to_string(sources.size()) +
                " animations that people do things with could not be converted, so they don't do those.");
        }
        return acts;
    }

    // Writes HITMAN 3's color correction table with that of @p postfilter to @p content, and returns its path.
    std::string writeColorTable(const Json::RenderSettings& postfilter, const std::filesystem::path& work,
        const std::filesystem::path& content) {
        std::filesystem::create_directories(work);
        Rpkg::extractResourcesFromRpkgs({GlacierLighting::DEFAULT_TABLE}, "RAWT", work);
        const std::vector<uint8_t> table = GlacierLighting::correctedTable(
            readBytes(work / (std::string(GlacierLighting::DEFAULT_TABLE) + ".RAWT")), postfilter);
        // Named after what it does, as it is the same in every mod that has it.
        std::ostringstream settings;
        postfilter.writeJson(settings);
        const std::string path = GlacierBrick::convertedPath(
            GlacierBrick::GAME_HMA, "colors", GlacierBrick::uuid(settings.str()), "texture", "pc_texture");
        const std::filesystem::path file = content / (GlacierBrick::pathHash(path, GlacierBrick::GAME_HM3) + ".TEXT");
        HitmanResources::writeFile(file, table.data(), table.size());
        // It takes the place of its uncompressed image: 64 x 64 of four half floats.
        HitmanResources::writeMetadata(file, path, "TEXT", {}, 64 * 64 * 8);
        return path;
    }
} // namespace

bool BrickModExport::runBlenderWith(
    const std::vector<std::string>& arguments, const std::filesystem::path& logFile) const {
    return runBlender ? runBlender(arguments, logFile) : runBlenderWithCommandRunner(arguments, logFile);
}

bool BrickModExport::canConvert(const std::string& sourceGame, const std::string& targetGame) {
    return (sourceGame == Scene::GAME_KNT || sourceGame == Scene::GAME_HMA) && targetGame == Scene::GAME_HM3;
}

std::string BrickModExport::partition(const std::string& targetGame) {
    if (targetGame == Scene::GAME_HM3) {
        return "base";
    }
    throw std::runtime_error("NavKit can't make mods for " + Scene::gameName(targetGame));
}

std::filesystem::path BrickModExport::contentFolder(
    const std::filesystem::path& modDirectory, const std::string& targetGame) {
    std::ifstream manifest(modDirectory / "manifest.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(manifest)), std::istreambuf_iterator<char>());
    static const std::regex v2(R"(["']?frameworkVersion["']?\s*:\s*["']2\.)");
    return modDirectory / "content" / (std::regex_search(text, v2) ? "chunk1" : partition(targetGame));
}

std::string BrickModExport::defaultMaterial(const std::string& targetGame) {
    if (targetGame == Scene::GAME_HM3) {
        return "00719D4976B733B9";
    }
    throw std::runtime_error("NavKit can't make mods for " + Scene::gameName(targetGame));
}

std::optional<std::string> BrickModExport::convertibleScene(const std::string& targetGame) {
    const Scene& scene = Scene::getInstance();
    if (!scene.state.loaded || scene.state.loading || !canConvert(scene.game, targetGame)) {
        return std::nullopt;
    }
    return scene.game;
}

bool BrickModExport::canExportResources(const std::string& targetGame) const {
    const std::optional<std::string> sourceGame = convertibleScene(targetGame);
    const NavKitSettings& settings = NavKitSettings::getInstance();
    // Absolution's resources are not in packages that Rpkg reads.
    const bool canReadGame = sourceGame &&
        (*sourceGame == Scene::GAME_HMA ? settings.hasAbsolutionFolder()
                                        : Rpkg::gameVersion == *sourceGame && Rpkg::extractionDataInitComplete);
    return canReadGame && settings.hasBlenderPath() && settings.hasOutputFolder() && !exporting;
}

bool BrickModExport::canExport(const std::string& targetGame) const {
    const Navp& navp = Navp::getInstance();
    // The navmesh of an Absolution scene's level is read from the install when none is loaded.
    return canExportResources(targetGame) && !navp.state.busy() &&
        (Scene::getInstance().game == Scene::GAME_HMA || (navp.state.loaded && navp.navMesh != nullptr));
}

std::string BrickModExport::modId(const std::string& name, const std::string& sourceGame) {
    std::string id = "NavKit." + sourceGame;
    bool startsWord = true;
    for (const char c : GlacierBrick::fileName(name)) {
        if (c != '_') {
            id += startsWord ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        }
        startsWord = c == '_';
    }
    return id;
}

std::string BrickModExport::modName(const std::string& name, const std::string& sourceGame) {
    return name + " (" + Scene::gameName(sourceGame) + ")";
}

std::optional<std::filesystem::path> BrickModExport::smfModDirectory(
    const std::string& name, const std::string& sourceGame, const std::string& targetGame) {
    const NavKitSettings& settings = NavKitSettings::getInstance();
    // NavKit's HITMAN Directory setting is the only target game install it knows.
    if (targetGame != Scene::GAME_HM3 || !settings.hasHitmanFolder()) {
        return std::nullopt;
    }
    const std::filesystem::path smf = settings.smfV3Directory();
    if (smf.empty()) {
        return std::nullopt;
    }
    return smf / "Mods" / modId(name, sourceGame);
}

std::filesystem::path BrickModExport::workFolder(
    const std::string& sourceGame, const std::string& targetGame, const std::string& workName) {
    return std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "brick-mods" /
        (GlacierBrick::fileName(sourceGame) + "-to-" + GlacierBrick::fileName(targetGame)) / workName;
}

BrickModExport::PrimResources BrickModExport::writePrimResources(const std::vector<Json::Mesh>& meshes,
    const std::string& sourceGame, const std::string& targetGame, const std::filesystem::path& content,
    const std::string& workName) {
    PrimResources result;
    std::set<std::string> primHashes;
    for (const Json::Mesh& mesh : meshes) {
        if (SceneMesh::hasPrim(mesh)) {
            primHashes.insert(upper(mesh.primHash));
        }
    }

    const std::filesystem::path work = workFolder(sourceGame, targetGame, workName);
    const std::filesystem::path sourcePrims = work / "source-prims";
    const std::filesystem::path targetPrims = work / "target-prims";
    std::filesystem::remove_all(work);
    std::filesystem::create_directories(sourcePrims);
    std::filesystem::create_directories(targetPrims);

    const bool isAbsolution = sourceGame == Scene::GAME_HMA;
    const std::filesystem::path absolutionFolder =
        std::filesystem::u8path(NavKitSettings::getInstance().absolutionFolder);
    const std::string sourceName = Scene::gameName(sourceGame);
    Logger::log(NK_INFO, "Extracting the scene's %zu PRIMs from %s's files...", primHashes.size(), sourceName.c_str());
    const std::vector<std::string> hashes(primHashes.begin(), primHashes.end());
    // The PRIMs' first references are their materials, in slot order.
    std::map<std::string, std::vector<std::string>> primMaterials;
    if (isAbsolution) {
        primMaterials = extractAbsolutionPrims(absolutionFolder, hashes, sourcePrims);
    } else {
        Rpkg::extractResourcesFromRpkgs(hashes, "PRIM", sourcePrims);
        for (const auto& [hash, primMati] : Scene::getInstance().primMatis) {
            primMaterials[upper(hash)] = primMati.matiHashes;
        }
    }
    std::vector<std::filesystem::path> extracted;
    for (const std::string& hash : hashes) {
        if (const std::filesystem::path file = sourcePrims / (hash + ".PRIM"); std::filesystem::exists(file)) {
            extracted.push_back(file);
        }
    }
    if (extracted.size() < hashes.size()) {
        result.warnings.push_back(std::to_string(hashes.size() - extracted.size()) + " of the scene's " +
            std::to_string(hashes.size()) + " PRIMs could not be extracted from " + sourceName + "'s files.");
    }

    Logger::log(NK_INFO, "Converting %zu PRIMs to %s's...", extracted.size(), Scene::gameName(targetGame).c_str());
    Converted converted = convertPrims(sourceGame, targetGame, extracted, work, targetPrims, runBlender);

    // The bone rigs of the weighted PRIMs, which the game doesn't draw without them.
    std::map<std::string, std::string> rigOf;
    std::set<std::string> rigHashes;
    for (const auto& [hash, slot] : converted.rigSlots) {
        // The materials of a First Light scene's PRIMs are listed without their rigs.
        std::vector<std::string>& used = primMaterials[hash];
        const std::vector<std::string> references = isAbsolution ? used : Rpkg::references(hash);
        if (slot < references.size()) {
            rigOf[hash] = upper(references[slot]);
            rigHashes.insert(rigOf[hash]);
        }
        if (isAbsolution && slot < used.size()) {
            used.erase(used.begin() + static_cast<std::ptrdiff_t>(slot));
        }
    }
    if (!rigHashes.empty()) {
        Logger::log(NK_INFO, "Converting %zu bone rigs of weighted PRIMs...", rigHashes.size());
        const std::filesystem::path rigWork = work / "rigs";
        const std::filesystem::path sourceRigs = rigWork / "source";
        const std::filesystem::path targetRigs = rigWork / "target";
        std::filesystem::create_directories(sourceRigs);
        std::filesystem::create_directories(targetRigs);
        if (isAbsolution) {
            extractAbsolutionRigs(absolutionFolder, rigHashes, sourceRigs);
        } else {
            Rpkg::extractResourcesFromRpkgs({rigHashes.begin(), rigHashes.end()}, "BORG", sourceRigs);
        }
        std::vector<std::filesystem::path> rigFiles;
        for (const std::string& hash : rigHashes) {
            if (const std::filesystem::path file = sourceRigs / (hash + ".BORG"); std::filesystem::exists(file)) {
                rigFiles.push_back(file);
            }
        }
        if (!rigFiles.empty()) {
            const Converted rigs = convertPrims(sourceGame, targetGame, rigFiles, rigWork, targetRigs, runBlender);
            converted.failures.insert(converted.failures.end(), rigs.failures.begin(), rigs.failures.end());
            std::filesystem::create_directories(content);
            for (const std::string& hash : rigs.rigs) {
                const std::string path = GlacierBrick::convertedPath(sourceGame, "rigs", hash, "borg", "pc_borg");
                const std::filesystem::path file = content / (GlacierBrick::pathHash(path, targetGame) + ".BORG");
                std::filesystem::copy_file(
                    targetRigs / (hash + ".BORG"), file, std::filesystem::copy_options::overwrite_existing);
                HitmanResources::writeMetadata(file, path, "BORG");
                converted.rigs.insert(hash);
            }
        }
        for (const auto& [hash, slot] : converted.rigSlots) {
            if (!rigOf.contains(hash) || !converted.rigs.contains(rigOf[hash])) {
                converted.slots.erase(hash);
                converted.failures.push_back(hash + ": its bone rig couldn't be converted");
            }
        }
        result.rigs = converted.rigs.size();
    }
    if (!converted.failures.empty()) {
        std::string examples;
        for (size_t index = 0; index < std::min<size_t>(converted.failures.size(), 3); ++index) {
            examples += (index == 0 ? " " : "; ") + converted.failures[index];
        }
        result.warnings.push_back(std::to_string(converted.failures.size()) +
            " PRIMs could not be converted:" + examples + (converted.failures.size() > 3 ? "; ..." : "") + ".");
    }

    std::filesystem::create_directories(content);
    std::set<std::string> materialHashes;
    for (const auto& [hash, slots] : converted.slots) {
        const std::vector<std::string>& materials = primMaterials[hash];
        const size_t count = slots - converted.rigSlots.count(hash);
        materialHashes.insert(
            materials.begin(), materials.begin() + static_cast<std::ptrdiff_t>(std::min(count, materials.size())));
    }
    Logger::log(NK_INFO, "Converting %zu materials and their textures...", materialHashes.size());
    const Materials written = isAbsolution ? writeAbsolutionMaterials(absolutionFolder, materialHashes, content)
                                           : writeFirstLightMaterials(materialHashes, work / "textures", content);
    result.textures = written.textures;
    if (!written.failures.empty()) {
        result.warnings.push_back(std::to_string(written.failures.size()) +
            " textures or materials could not be converted, such as " + written.failures.front() + ".");
    }

    const std::string plainMaterial = defaultMaterial(targetGame);
    for (const auto& [hash, slots] : converted.slots) {
        const std::filesystem::path source = targetPrims / (hash + ".PRIM");
        const std::string path = GlacierBrick::convertedPrimPath(sourceGame, hash);
        const std::string resourceHash = GlacierBrick::pathHash(path, targetGame);
        const std::filesystem::path file = content / (resourceHash + ".PRIM");
        std::filesystem::copy_file(source, file, std::filesystem::copy_options::overwrite_existing);
        const bool isRigged = converted.rigSlots.contains(hash);
        const size_t materialSlots = slots - (isRigged ? 1 : 0);
        std::vector<std::pair<std::string, std::string>> slotMaterials(materialSlots, {plainMaterial, "5F"});
        const std::vector<std::string>& sourceMaterials = primMaterials[hash];
        for (size_t slot = 0; slot < std::min(materialSlots, sourceMaterials.size()); ++slot) {
            if (const auto found = written.paths.find(sourceMaterials[slot]); found != written.paths.end()) {
                slotMaterials[slot].first = found->second;
            }
        }
        if (isRigged) {
            slotMaterials.insert(slotMaterials.begin() + static_cast<std::ptrdiff_t>(converted.rigSlots.at(hash)),
                {GlacierBrick::convertedPath(sourceGame, "rigs", rigOf[hash], "borg", "pc_borg"), "1F"});
            result.rigged.insert(hash);
            result.riggedReferences[hash] = slotMaterials;
            result.rigOf[hash] = rigOf[hash];
        }
        HitmanResources::writeMetadata(file, path, "PRIM", slotMaterials, 0xFFFFFFFF);
        result.paths[hash] = path;
        if (materialSlots > 0 && sourceMaterials.size() >= materialSlots &&
            std::all_of(sourceMaterials.begin(), sourceMaterials.begin() + static_cast<std::ptrdiff_t>(materialSlots),
                [&](const std::string& material) { return written.lightEffects.contains(material); })) {
            result.lightEffects.insert(hash);
        }
        ++result.converted;
    }
    result.notConverted = hashes.size() - result.converted;
    // The brick looks meshes up by the scene's PRIM hashes as they are written.
    for (const Json::Mesh& mesh : meshes) {
        if (const auto found = result.paths.find(upper(mesh.primHash));
            found != result.paths.end() && mesh.primHash != found->first) {
            result.paths.emplace(mesh.primHash, found->second);
            if (result.lightEffects.contains(found->first)) {
                result.lightEffects.insert(mesh.primHash);
            }
            if (result.rigged.contains(found->first)) {
                result.rigged.insert(mesh.primHash);
            }
        }
    }
    return result;
}

BrickModExport::Collision BrickModExport::writeCollision(const std::vector<Json::Mesh>& meshes,
    const std::vector<Json::Usable>& usables, const std::string& sourceGame, const std::string& targetGame,
    const std::filesystem::path& content, const std::string& workName) {
    Collision collision;
    std::set<std::string> hashes;
    std::set<std::string> movingPrims;
    for (const Json::Usable& door : usables) {
        for (int leaf = 1; GlacierBrick::isWorkingDoor(door) && leaf <= static_cast<int>(door.leaves.size()); ++leaf) {
            if (const std::optional<size_t> mesh = GlacierBrick::leafMesh(meshes, door, leaf)) {
                movingPrims.insert(upper(meshes[*mesh].primHash));
            }
        }
    }
    for (const Json::Mesh& mesh : meshes) {
        if (SceneMesh::hasAloc(mesh)) {
            hashes.insert(upper(mesh.alocHash));
        }
    }
    if (hashes.empty() && movingPrims.empty()) {
        return collision;
    }
    // An Absolution mesh's collision is the shape of its PRIM, which writePrimResources extracted.
    const bool isAbsolution = sourceGame == Scene::GAME_HMA;
    const std::filesystem::path work = workFolder(sourceGame, targetGame, workName);
    const std::filesystem::path source = work / (isAbsolution ? "source-prims" : "source-alocs");
    const std::filesystem::path target = work / "target-alocs";
    std::filesystem::create_directories(source);
    std::filesystem::create_directories(target);
    std::filesystem::create_directories(content);
    const std::string type = isAbsolution ? "PRIM" : "ALOC";
    Logger::log(NK_INFO, "Converting the collision of the scene's meshes, in %zu %ss...", hashes.size(), type.c_str());
    if (!isAbsolution) {
        Rpkg::extractResourcesFromRpkgs({hashes.begin(), hashes.end()}, type, source);
    }
    std::ostringstream list;
    for (const std::string& hash : hashes) {
        if (const std::filesystem::path file = source / (hash + "." + type); std::filesystem::exists(file)) {
            list << file.string() << '\n';
        }
    }
    for (const std::string& hash : movingPrims) {
        if (const std::filesystem::path file = source / (hash + ".PRIM"); std::filesystem::exists(file)) {
            list << "moving " << file.string() << '\n';
        }
    }
    const std::filesystem::path listFile = work / "alocs.txt";
    writeText(listFile, list.str());
    const std::vector<std::string> arguments{"-b", "--factory-startup", "-P",
        FileUtil::getApplicationResourcePath("Glacier2Glb.py").string(), "--", "--convert-alocs", listFile.string(),
        target.string(), FileUtil::getApplicationResourcePath("alocgen").string()};
    const std::filesystem::path log = work / "convert-alocs.log";
    if (!(runBlender ? runBlender(arguments, log) : runBlenderWithCommandRunner(arguments, log))) {
        throw std::runtime_error("Blender could not convert the collision; see the log.");
    }

    std::ifstream results(target / "navkit_converted_alocs.txt");
    if (!results) {
        throw std::runtime_error("Blender did not finish converting the collision; see the log.");
    }
    std::vector<std::string> failures;
    for (std::string line; std::getline(results, line);) {
        std::istringstream fields(line);
        std::string tag;
        std::string rest;
        fields >> tag;
        std::getline(fields >> std::ws, rest);
        if (tag == "FAILED") {
            failures.push_back(rest);
        } else if (tag == "CONVERTED") {
            constexpr std::string_view movingSuffix = "_MOVING";
            std::string hash = upper(std::filesystem::path(rest).stem().string());
            const std::string path = GlacierBrick::convertedPath(sourceGame, "alocs", hash, "aloc", "pc_aloc");
            const std::filesystem::path file = content / (GlacierBrick::pathHash(path, targetGame) + ".ALOC");
            std::filesystem::copy_file(target / rest, file, std::filesystem::copy_options::overwrite_existing);
            HitmanResources::writeMetadata(file, path, "ALOC");
            if (hash.ends_with(movingSuffix)) {
                hash.erase(hash.size() - movingSuffix.size());
                collision.movingPaths[hash] = path;
            } else {
                collision.paths[hash] = path;
            }
            ++collision.converted;
        }
    }
    if (!failures.empty()) {
        collision.warnings.push_back(std::to_string(failures.size()) +
            " problems converting the meshes' collision, such as: " + failures.front() + ".");
    }
    // The brick looks meshes up by the scene's ALOC hashes as they are written.
    for (const Json::Mesh& mesh : meshes) {
        if (const auto found = collision.paths.find(upper(mesh.alocHash));
            found != collision.paths.end() && mesh.alocHash != found->first) {
            collision.paths.emplace(mesh.alocHash, found->second);
        }
        if (const auto found = collision.movingPaths.find(upper(mesh.primHash));
            found != collision.movingPaths.end() && mesh.primHash != found->first) {
            collision.movingPaths.emplace(mesh.primHash, found->second);
        }
    }
    return collision;
}

BrickModExport::Ground BrickModExport::writeGround(const std::vector<Json::Terrain>& terrains,
    const std::string& sourceGame, const std::string& targetGame, const std::filesystem::path& content,
    const std::string& workName) {
    Ground ground;
    if (std::ranges::none_of(terrains, [](const Json::Terrain& terrain) { return !terrain.terrainData.empty(); })) {
        return ground;
    }
    const std::filesystem::path work = workFolder(sourceGame, targetGame, workName) / "terrain";
    const std::filesystem::path source = work / "source";
    const std::filesystem::path target = work / "target";
    std::filesystem::create_directories(target);
    std::filesystem::create_directories(content);
    if (!TerrainData::extract(terrains, false, source)) {
        ground.warnings.emplace_back("Some of the scene's terrain could not be extracted; see the log.");
    }

    Logger::log(NK_INFO, "Converting the ground of %zu terrains to PRIMs and ALOCs...", terrains.size());
    std::ostringstream json;
    json << R"({"terrains":[)";
    for (size_t index = 0; index < terrains.size(); ++index) {
        json << (index == 0 ? "" : ",");
        terrains[index].writeJson(json);
    }
    json << "]}";
    const std::filesystem::path terrainFile = work / "terrains.json";
    writeText(terrainFile, json.str());
    const std::vector<std::string> arguments{"-b", "--factory-startup", "-P",
        FileUtil::getApplicationResourcePath("Glacier2Glb.py").string(), "--", "--convert-terrains",
        terrainFile.string(), source.string(), target.string(),
        FileUtil::getApplicationResourcePath("alocgen").string()};
    const std::filesystem::path log = work / "convert-terrains.log";
    if (!(runBlender ? runBlender(arguments, log) : runBlenderWithCommandRunner(arguments, log))) {
        throw std::runtime_error("Blender could not convert the terrains; see the log.");
    }

    Logger::log(NK_INFO, "Painting the ground...");
    std::set<std::string> painted;
    std::mutex mutex;
    FirstLightMaterials::paintTerrains(terrains, source, work / "textures", GROUND_TILE_SIDE,
        [&](const std::string& name, const GlacierTexture::Image& image) {
            FirstLightMaterials::writeModTile(name, image, content);
            const std::lock_guard lock(mutex);
            painted.insert(name);
        });

    std::ifstream results(target / "navkit_converted_terrains.txt");
    if (!results) {
        throw std::runtime_error("Blender did not finish converting the terrains; see the log.");
    }
    for (std::string line; std::getline(results, line);) {
        std::istringstream fields(line);
        std::string tag;
        fields >> tag;
        if (tag == "FAILED") {
            std::string reason;
            std::getline(fields >> std::ws, reason);
            ground.warnings.push_back(reason + ".");
            continue;
        }
        size_t terrainIndex = 0;
        size_t row = 0;
        size_t column = 0;
        bool hasCollision = false;
        GlacierBrick::GroundTile tile;
        fields >> terrainIndex >> row >> column >> tile.low.x >> tile.low.y >> tile.low.z >> tile.high.x >>
            tile.high.y >> tile.high.z >> hasCollision;
        if (tag != "TILE" || !fields || terrainIndex >= terrains.size()) {
            continue;
        }
        const Json::Terrain& terrain = terrains[terrainIndex];
        const std::string name = FirstLightMaterials::terrainTileName(terrain.terrainData, row, column);
        tile.name = terrain.name + " " + std::to_string(row) + " " + std::to_string(column);
        tile.transform = terrain.transform;
        const auto copy = [&](const std::string& type) {
            const std::filesystem::path file =
                content / (GlacierBrick::pathHash(type == "PRIM" ? tile.prim : tile.aloc, targetGame) + "." + type);
            std::filesystem::copy_file(
                target / (name + "." + type), file, std::filesystem::copy_options::overwrite_existing);
            return file;
        };
        tile.prim = GlacierBrick::convertedPath(sourceGame, "terrain", name, "prim", "pc_prim");
        const std::filesystem::path prim = copy("PRIM");
        HitmanResources::writeMetadata(prim, tile.prim, "PRIM",
            {{painted.contains(name) ? FirstLightMaterials::materialPath(name) : defaultMaterial(targetGame), "5F"}},
            0xFFFFFFFF);
        if (hasCollision) {
            tile.aloc = GlacierBrick::convertedPath(sourceGame, "terrain", name, "aloc", "pc_aloc");
            const std::filesystem::path aloc = copy("ALOC");
            HitmanResources::writeMetadata(aloc, tile.aloc, "ALOC");
        }
        ground.tiles.push_back(std::move(tile));
    }
    return ground;
}

BrickModExport::ExportedResources BrickModExport::exportResources(
    const std::filesystem::path& directory, const std::string& targetGame) {
    const std::optional<std::string> sourceGame = convertibleScene(targetGame);
    if (!sourceGame) {
        throw std::runtime_error("NavKit can't convert the loaded scene to " + Scene::gameName(targetGame));
    }
    ExportedResources exported;
    exported.directory = std::filesystem::is_regular_file(directory / "manifest.json")
        ? contentFolder(directory, targetGame)
        : directory;
    const std::vector<Json::Mesh> meshes = meshesToExport(
        Scene::getInstance().meshes, Scene::getInstance().actors, *sourceGame, Scene::getInstance().usables);
    const PrimResources prims = writePrimResources(meshes, *sourceGame, targetGame, exported.directory, "resources");
    exported.primsConverted = prims.converted;
    exported.primsNotConverted = prims.notConverted;
    exported.textures = prims.textures;
    exported.warnings = prims.warnings;
    if (*sourceGame == Scene::GAME_HMA) {
        const Outfits outfits = writeOutfits(meshes, prims, targetGame, exported.directory, "resources");
        exported.outfits = outfits.dressed.size();
        exported.warnings.insert(exported.warnings.end(), outfits.warnings.begin(), outfits.warnings.end());

        const Scene& scene = Scene::getInstance();
        const std::filesystem::path work = workFolder(*sourceGame, targetGame, "resources");
        std::vector<GlacierActs::Person> persons;
        for (const Json::Actor& actor : scene.actors) {
            persons.push_back({actor.id, actor.transform.t, actor.isGuard, isWomansName(actor.name)});
        }
        try {
            writeActs(GlacierActs::routinesOf(persons, scene.behaviors, scene.sequences), work / "acts",
                exported.directory, *this, exported.warnings);
            if (!scene.postfilters.empty() && GlacierLighting::correctsColors(scene.postfilters.front())) {
                writeColorTable(scene.postfilters.front(), work / "colors", exported.directory);
            }
        } catch (const std::exception& error) {
            exported.warnings.push_back(
                std::string("NavKit could not write the scene's animations and colors: ") + error.what() + ".");
        }
    }
    const Collision collision =
        writeCollision(meshes, Scene::getInstance().usables, *sourceGame, targetGame, exported.directory, "resources");
    exported.alocsConverted = collision.converted;
    exported.warnings.insert(exported.warnings.end(), collision.warnings.begin(), collision.warnings.end());
    const Ground ground =
        writeGround(Scene::getInstance().terrains, *sourceGame, targetGame, exported.directory, "resources");
    exported.groundTiles = ground.tiles.size();
    exported.warnings.insert(exported.warnings.end(), ground.warnings.begin(), ground.warnings.end());
    return exported;
}

void BrickModExport::writeCrowdMaps(std::vector<Json::Crowd>& crowds, const std::string& targetGame,
    const std::filesystem::path& content, const std::string& name, GlacierBrick::Resources& resources,
    Exported& exported) {
    std::vector<Json::Crowd> written;
    for (const Json::Crowd& loaded : crowds) {
        const Json::Crowd crowd = GlacierBrick::crowdWithEveryoneInGroups(loaded);
        Logger::log(NK_INFO, "Building the crowd map of %s...", crowd.name.c_str());
        const std::string path =
            GlacierBrick::resourcePath(name, name + "_crowd_" + std::to_string(written.size() + 1), "crmd");
        const std::filesystem::path file = content / (GlacierBrick::pathHash(path, targetGame) + ".CRMD");
        try {
            const CrowdMapBuilder::Report report = Crmd::getInstance().writeCrmdForCrowd(crowd, file.string());
            if (report.walkableCells == 0) {
                throw std::runtime_error("the navmesh is nowhere in it");
            }
        } catch (const std::exception& error) {
            std::error_code ignored;
            std::filesystem::remove(file, ignored);
            exported.warnings.push_back("The crowd " + crowd.name + " is not in the brick: " + error.what());
            continue;
        }
        HitmanResources::writeMetadata(file, path, "CRMD");
        resources.crowdMaps.push_back(path);
        written.push_back(crowd);
    }
    crowds = std::move(written);
    exported.crowds = crowds.size();
}

std::vector<Json::Mesh> BrickModExport::meshesToExport(std::vector<Json::Mesh> meshes,
    const std::vector<Json::Actor>& actors, const std::string& sourceGame, const std::vector<Json::Usable>& usables) {
    if (sourceGame != Scene::GAME_HMA) {
        return meshes;
    }
    std::set<std::string> people;
    for (const Json::Actor& actor : actors) {
        people.insert(upper(actor.id));
    }
    std::set<int64_t> containers;
    for (const Json::Usable& usable : usables) {
        if (GlacierBrick::isContainer(usable)) {
            containers.insert(usable.treeIndex);
        }
    }
    std::erase_if(meshes, [&](const Json::Mesh& mesh) {
        return ((!mesh.isVisible && !mesh.hasCollision) || mesh.isCarried ||
                   (mesh.usable >= 0 && containers.contains(mesh.usable))) &&
            !people.contains(upper(mesh.entity.id));
    });
    for (Json::Mesh& mesh : meshes) {
        mesh.alocHash = mesh.hasCollision ? mesh.primHash : "";
    }
    return meshes;
}

namespace {
    /// Where 47 stands to leave by @p exit: on its +X side, as the exit itself can be in a door or a wall.
    Json::Vec3 standingPlace(const Json::Exit& exit) {
        constexpr float reach = 0.8f;
        const Json::Transform& at = exit.transform;
        return {at.t.x + at.x.x * reach, at.t.y + at.x.y * reach, at.t.z + at.x.z * reach};
    }
} // namespace

bool BrickModExport::isInLoadedPart(const Json::Vec3& foot, const std::vector<Json::Mesh>& meshes) {
    // In Rosewood, those of the loaded part have 12 or more within 5 m, and the others up to 4, such as elevator doors.
    constexpr float reach = 5.0f;
    constexpr std::ptrdiff_t fewest = 5;
    return std::ranges::count_if(meshes, [&foot](const Json::Mesh& mesh) {
        const Json::Vec3& at = mesh.entity.position;
        return std::hypot(at.x - foot.x, at.y - foot.y, at.z - foot.z) <= reach;
    }) >= fewest;
}

std::vector<Json::Exit> BrickModExport::exitsAmong(const std::vector<Json::Exit>& exits, const HasFloor& hasFloor) {
    std::vector<Json::Exit> found;
    std::ranges::copy_if(exits, std::back_inserter(found),
        [&hasFloor](const Json::Exit& exit) { return hasFloor(standingPlace(exit)); });
    return found;
}

BrickModExport::Outfits BrickModExport::writeOutfits(const std::vector<Json::Mesh>& meshes, const PrimResources& prims,
    const std::string& targetGame, const std::filesystem::path& content, const std::string& workName) const {
    Outfits outfits;
    std::set<std::string> hashes;
    for (const Json::Mesh& mesh : meshes) {
        // 47 is no NPC.
        if (const std::string hash = upper(mesh.primHash);
            prims.riggedReferences.contains(hash) && !upper(mesh.entity.name).starts_with("HITMAN")) {
            hashes.insert(hash);
        }
    }
    if (hashes.empty()) {
        return outfits;
    }
    const std::string standIns = " So the NPCs wear clothes of HITMAN 3's Miami.";
    if (!Rpkg::canExtract() || Rpkg::gameVersion != Rpkg::GAME_HM3) {
        outfits.warnings.push_back("HITMAN 3's files are not read, so NavKit can't fit Hitman: Absolution's people to "
                                   "its bones. Set the Hitman directory in NavKit Settings." +
            standIns);
        return outfits;
    }
    const std::filesystem::path work = workFolder(Scene::GAME_HMA, targetGame, workName);
    const std::filesystem::path outfitWork = work / "outfits";
    const std::filesystem::path target = outfitWork / "target";
    std::filesystem::create_directories(target);
    const std::array<std::string, 2> bones{OutfitBricks::MANS_BONES, OutfitBricks::WOMANS_BONES};
    Rpkg::extractResourcesFromRpkgs({bones.begin(), bones.end()}, "BORG", outfitWork);
    std::vector<std::filesystem::path> targetRigs;
    for (const std::string& bone : bones) {
        targetRigs.push_back(outfitWork / (bone + ".BORG"));
        if (!std::filesystem::exists(targetRigs.back())) {
            outfits.warnings.push_back("The bones of HITMAN 3's people could not be extracted." + standIns);
            return outfits;
        }
    }

    std::vector<std::filesystem::path> files;
    std::map<std::filesystem::path, std::vector<std::filesystem::path>> rigs;
    for (const std::string& hash : hashes) {
        const std::filesystem::path file = work / "source-prims" / (hash + ".PRIM");
        const std::filesystem::path rig = work / "rigs" / "source" / (prims.rigOf.at(hash) + ".BORG");
        if (std::filesystem::exists(file) && std::filesystem::exists(rig)) {
            files.push_back(file);
            rigs[file] = {rig, targetRigs[0], targetRigs[1]};
        }
    }
    if (files.empty()) {
        return outfits;
    }
    Logger::log(NK_INFO, "Making outfits of %zu characters...", files.size());
    const Converted converted = convertPrims(Scene::GAME_HMA, targetGame, files, outfitWork, target, runBlender, rigs);
    for (const std::string& failure : converted.failures) {
        // Such as a bird, which stays the mesh it is.
        Logger::log(NK_INFO, "No outfit is made of %s.", failure.c_str());
    }
    for (const auto& [hash, chosen] : converted.chosenRigs) {
        const std::string prim = GlacierBrick::convertedPath(Scene::GAME_HMA, "outfits", hash, "prim", "pc_prim");
        const std::filesystem::path file = content / (GlacierBrick::pathHash(prim, targetGame) + ".PRIM");
        std::filesystem::copy_file(target / (hash + ".PRIM"), file, std::filesystem::copy_options::overwrite_existing);
        std::vector<std::pair<std::string, std::string>> references = prims.riggedReferences.at(hash);
        references.at(converted.rigSlots.at(hash)).first = bones.at(chosen);
        HitmanResources::writeMetadata(file, prim, "PRIM", references, 0xFFFFFFFF);
        const Dressed dressed{GlacierBrick::outfitPath(Scene::GAME_HMA, hash), chosen == 1};
        std::string name = hash;
        std::ranges::transform(
            name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        writeText(content / ("outfit_" + name + ".entity.json"),
            GlacierBrick::outfitJson(dressed.templatePath, prim, dressed.isWoman));
        outfits.dressed[hash] = dressed;
    }
    return outfits;
}

std::vector<GlacierBrick::Npc> BrickModExport::takeTargets(
    std::vector<Json::Mesh>& meshes, const std::set<std::string>& riggedPrims) {
    std::vector<GlacierBrick::Npc> targets;
    std::vector<Json::Vec3> places;
    const auto distance = [](const Json::Vec3& a, const Json::Vec3& b) {
        return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
    };
    for (const Json::Mesh& mesh : meshes) {
        // A target's meshes, such as a body and a head, are in one place.
        const Json::Vec3& position = mesh.entity.position;
        if (!mesh.isVisible || !riggedPrims.contains(mesh.primHash) || !hasWord(mesh.entity.name, "TARGET") ||
            std::ranges::any_of(places, [&](const Json::Vec3& place) { return distance(place, position) < 0.5f; })) {
            continue;
        }
        places.push_back(position);
        const std::string& name = mesh.entity.name;
        const bool isWoman = isWomansName(name);
        const glm::mat3 axes = GlacierBrick::rotationMatrix(mesh.entity.rotation);
        GlacierBrick::Npc target{mesh.entity.id, name, characterName(name),
            GlacierBrick::uuid("navkit/hma/target/" + upper(mesh.entity.id) + "/" + name),
            isWoman ? OutfitBricks::WOMANS_SUIT : OutfitBricks::SUIT, 0, 0, {}};
        target.transform.x = {axes[0].x, axes[0].y, axes[0].z};
        target.transform.y = {axes[1].x, axes[1].y, axes[1].z};
        target.transform.z = {axes[2].x, axes[2].y, axes[2].z};
        target.transform.t = position;
        targets.push_back(std::move(target));
    }
    std::erase_if(meshes, [&](const Json::Mesh& mesh) {
        // 47 himself is in the scene, where he was when it was extracted.
        return riggedPrims.contains(mesh.primHash) &&
            (upper(mesh.entity.name).starts_with("HITMAN") ||
                (hasWord(mesh.entity.name, "TARGET") && std::ranges::any_of(places, [&](const Json::Vec3& place) {
                    return distance(place, mesh.entity.position) < 0.5f;
                })));
    });
    return targets;
}

BrickModExport::People BrickModExport::takePeople(std::vector<Json::Mesh>& meshes,
    const std::set<std::string>& riggedPrims, const std::vector<Json::Actor>& actors,
    const std::map<std::string, Dressed>& dressed, const HasFloor& hasFloor) {
    People people;
    // The PRIM of each person who has an outfit made of it, by their entity.
    std::map<std::string, std::string> primOf;
    for (const Json::Mesh& mesh : meshes) {
        if (const std::string prim = upper(mesh.primHash); dressed.contains(prim)) {
            primOf.emplace(upper(mesh.entity.id), prim);
        }
    }
    const auto dress = [&](GlacierBrick::Npc& npc, const bool isGuard) {
        const auto found = primOf.find(upper(npc.id));
        if (found == primOf.end()) {
            return;
        }
        npc.outfit = GlacierBrick::uuid("navkit/hma/outfit/" + found->second + (isGuard ? "/guard" : "/civilian"));
        npc.variation = 0;
        npc.charset = 0;
        if (std::ranges::find(people.outfits, npc.outfit, &GlacierBrick::Outfit::repositoryId) ==
            people.outfits.end()) {
            const Dressed& clothes = dressed.at(found->second);
            people.outfits.push_back(
                {npc.outfit, characterName(npc.name), clothes.templatePath, clothes.isWoman, isGuard});
        }
    };
    if (actors.empty()) {
        people.targets = takeTargets(meshes, riggedPrims);
        for (GlacierBrick::Npc& target : people.targets) {
            dress(target, false);
        }
        return people;
    }
    std::set<std::string> ids;
    const bool isMarked = std::ranges::any_of(actors, &Json::Actor::isTarget);
    for (const Json::Actor& actor : actors) {
        ids.insert(upper(actor.id));
        if (!actor.alive) {
            continue;
        }
        if (hasFloor ? !hasFloor(actor.transform.t) : !isInLoadedPart(actor.transform.t, meshes)) {
            ++people.elsewhere;
            continue;
        }
        const bool isTarget = isMarked ? actor.isTarget : hasWord(actor.name, "TARGET");
        const auto ownPrim = primOf.find(upper(actor.id));
        const bool isWoman = ownPrim != primOf.end() ? dressed.at(ownPrim->second).isWoman : isWomansName(actor.name);
        const int index = static_cast<int>(people.others.size());
        GlacierBrick::Npc npc{actor.id, actor.name,
            actor.actorName.empty() ? characterName(actor.name) : actor.actorName,
            GlacierBrick::uuid("navkit/hma/actor/" + upper(actor.id) + "/" + actor.name), {}, 0, 0, actor.transform};
        if (isTarget) {
            npc.outfit = isWoman ? OutfitBricks::WOMANS_SUIT : OutfitBricks::SUIT;
        } else if (actor.isGuard) {
            npc.outfit = isWoman ? OutfitBricks::WOMAN_GUARD : OutfitBricks::GUARD;
            npc.variation = index % (isWoman ? OutfitBricks::WOMAN_GUARD_VARIATIONS : OutfitBricks::GUARD_VARIATIONS);
        } else {
            npc.outfit = isWoman ? OutfitBricks::WOMAN_CIVILIAN : OutfitBricks::CIVILIAN;
            npc.variation = index % OutfitBricks::CIVILIAN_VARIATIONS;
        }
        // A target is a civilian, whatever Hitman: Absolution has them as: a guard would shoot at 47.
        dress(npc, actor.isGuard && !isTarget);
        (isTarget ? people.targets : people.others).push_back(std::move(npc));
    }
    // An actor's mesh is of the actor's own entity. 47 is no actor.
    std::erase_if(meshes, [&](const Json::Mesh& mesh) {
        return riggedPrims.contains(mesh.primHash) &&
            (ids.contains(upper(mesh.entity.id)) || upper(mesh.entity.name).starts_with("HITMAN"));
    });
    return people;
}

void BrickModExport::writeCampaign(const Exported& exported) {
    for (const auto& [path, text] : GlacierCampaign::files(exported.campaign)) {
        const std::filesystem::path file = exported.modDirectory / path;
        std::filesystem::create_directories(file.parent_path());
        writeText(file, text);
    }
    writeText(exported.modDirectory / "manifest.json",
        GlacierBrick::smfManifestJson(
            exported.modId, exported.modName, exported.description, GlacierCampaign::manifestData(exported.campaign)));
}

size_t BrickModExport::addPictures(Exported& exported, const CampaignPictures::TakeScreenshot& takeScreenshot) {
    if (!exported.views) {
        throw std::runtime_error("NavKit has not chosen what they show");
    }
    const std::filesystem::path folder = exported.modDirectory / GlacierCampaign::pictureFolder(exported.campaign);
    std::filesystem::remove_all(folder);
    exported.campaign.pictures = CampaignPictures::take(exported.campaign, *exported.views, folder, takeScreenshot);
    writeCampaign(exported);
    return exported.campaign.pictures.size();
}

GlacierMap::Map BrickModExport::writeMap(const std::string& name, const std::string& sourceGame,
    const std::string& targetGame, const std::filesystem::path& content, const std::filesystem::path& glb) const {
    const std::optional<GlacierMap::Map> map =
        GlacierMap::mapOf(name, NavMeshTriangles::of(*Navp::getInstance().navMesh));
    if (!map) {
        throw std::runtime_error("The navmesh is empty.");
    }
    const GlacierMap::Spaces spaces = GlacierMap::spacesOf(*map);
    const GfxMapSvg::Map drawing =
        Gfxf::renderMapLayers(workFolder(sourceGame, targetGame, GlacierBrick::fileName(name)) / "map", &spaces,
            runBlender, SceneMesh::getInstance().loadedGlbFile.empty() ? glb : std::filesystem::path{});
    if (drawing.layers.size() != map->floors.size()) {
        throw std::runtime_error("Not each of its floors was drawn.");
    }
    Gfxf::GfxLayout layout;
    layout.package = map->package;
    for (const GlacierMap::Floor& floor : map->floors) {
        layout.layerNames.push_back(floor.layer);
        layout.layerOffsets.emplace_back(); // each is as wide as the background
    }
    const std::vector<unsigned char> gfx =
        Gfxf::buildMapGfx(drawing, GfxMapStyle::palette(Gfxf::getInstance().mapStyle), layout);
    const std::filesystem::path gfxf = content / (GlacierBrick::pathHash(map->gfxf, targetGame) + ".GFXF");
    if (!Gfxf::packGfxToGfxfFile(gfx, gfxf.string())) {
        throw std::runtime_error("Its GFXF could not be written.");
    }
    HitmanResources::writeMetadata(gfxf, map->gfxf, "GFXF");
    for (const GlacierMap::Resource& resource : GlacierMap::resourcesOf(*map)) {
        const std::filesystem::path file =
            content / (GlacierBrick::pathHash(resource.path, targetGame) + "." + resource.type);
        HitmanResources::writeFile(file, resource.data.data(), resource.data.size());
        HitmanResources::writeMetadata(file, resource.path, resource.type, resource.references, 0xFFFFFFFF);
    }
    return *map;
}

BrickModExport::Exported BrickModExport::exportMod(
    const std::filesystem::path& modDirectory, const std::string& name, const std::string& targetGame) {
    const std::optional<std::string> sourceGame = convertibleScene(targetGame);
    if (!sourceGame) {
        throw std::runtime_error("NavKit can't convert the loaded scene to " + Scene::gameName(targetGame));
    }
    Navp& navp = Navp::getInstance();
    if (!navp.state.loaded && *sourceGame == Scene::GAME_HMA) {
        navp.loadFromAbsolutionLevel();
    }
    if (!navp.state.loaded || navp.navMesh == nullptr) {
        throw std::runtime_error("no navmesh is loaded");
    }
    Exported exported;
    exported.modDirectory = modDirectory;
    exported.sourceGame = *sourceGame;
    exported.targetGame = targetGame;
    exported.modId = modId(name, *sourceGame);
    exported.modName = modName(name, *sourceGame);
    exported.sceneLoadPath = GlacierBrick::sceneLoadPath(name);
    const std::string sourceName = Scene::gameName(*sourceGame);
    const std::string targetName = Scene::gameName(targetGame);

    // The brick is the target game's. The source game's scatters and voxel spaces use its own resources, which the
    // target game can't, so they are left out. Hitman: Absolution's crowds are ones of the target game's people.
    GlacierBrick::Scene brick = BrickExport::brickScene(Scene::getInstance());
    brick.game = targetGame;
    brick.usables = Scene::getInstance().usables;
    brick.meshes = meshesToExport(brick.meshes, Scene::getInstance().actors, *sourceGame, brick.usables);
    if (*sourceGame == Scene::GAME_HMA && brick.usables.empty()) {
        exported.warnings.emplace_back(
            "The scene has no closets, body containers or doors that 47 can use. If its level has them, extract it "
            "again with a NavKitSDKMod later than v1.11.1, which also leaves out what people carry.");
    }
    brick.lights = Scene::getInstance().lights;
    brick.turnGates = *sourceGame == Scene::GAME_KNT;
    // The textures of both games are darker than HITMAN's.
    brick.exposureLuminance = 20.0f;
    brick.sunPower = 250.0f;
    const bool hasCrowds = *sourceGame == Scene::GAME_HMA;
    if (!brick.scatters.empty() || (!hasCrowds && !brick.crowds.empty()) || !brick.voxelSpaces.empty()) {
        exported.warnings.push_back(std::string("The scene's scatters") + (hasCrowds ? "" : ", crowds") +
            " and voxel spaces use " + sourceName + "'s resources, so they are not in the " + targetName + " brick.");
    }
    brick.scatters.clear();
    if (!hasCrowds) {
        brick.crowds.clear();
    }
    brick.voxelSpaces.clear();

    // Hitman: Absolution draws what is in no room wherever the camera is, and each of its rooms has such meshes in it,
    // such as a deck in a garden's. HITMAN 3 draws a room without them, so its brick is one room that holds the scene.
    if (*sourceGame == Scene::GAME_HMA) {
        brick.rooms.clear();
        brick.roomVolumes.clear();
        brick.gates.clear();
    }

    // The mod's content, replaced.
    const std::filesystem::path content = modDirectory / "content" / partition(targetGame);
    std::filesystem::remove_all(modDirectory / "content");
    std::filesystem::create_directories(content);

    GlacierBrick::Resources resources;
    const PrimResources prims =
        writePrimResources(brick.meshes, *sourceGame, targetGame, content, GlacierBrick::fileName(name));
    resources.prims = prims.paths;
    resources.hiddenPrims = prims.lightEffects;
    resources.riggedPrims = prims.rigged;
    exported.rigs = prims.rigs;
    exported.primsConverted = prims.converted;
    exported.primsNotConverted = prims.notConverted;
    exported.textures = prims.textures;
    exported.warnings.insert(exported.warnings.end(), prims.warnings.begin(), prims.warnings.end());
    const Collision collision =
        writeCollision(brick.meshes, brick.usables, *sourceGame, targetGame, content, GlacierBrick::fileName(name));
    resources.alocs = collision.paths;
    resources.movingAlocs = collision.movingPaths;
    exported.alocsConverted = collision.converted;
    exported.warnings.insert(exported.warnings.end(), collision.warnings.begin(), collision.warnings.end());
    Ground ground =
        writeGround(Scene::getInstance().terrains, *sourceGame, targetGame, content, GlacierBrick::fileName(name));
    exported.groundTiles = ground.tiles.size();
    exported.warnings.insert(exported.warnings.end(), ground.warnings.begin(), ground.warnings.end());
    resources.ground = std::move(ground.tiles);

    Logger::log(NK_INFO, "Writing the navmesh as %s's...", targetName.c_str());
    const std::string navpPath = GlacierBrick::resourcePath(name, name, "navp");
    const std::filesystem::path navpFile = content / (GlacierBrick::pathHash(navpPath, targetGame) + ".NAVP");
    Navp::writeNavp(*navp.navMesh, navpFile, targetGame);
    HitmanResources::writeMetadata(navpFile, navpPath, "NAVP");
    resources.navp = navpPath;

    writeCrowdMaps(brick.crowds, targetGame, content, name, resources, exported);

    // The GLB of only what is in the include box has no floor outside it, and one of another scene has none anywhere.
    const Scene& scene = Scene::getInstance();
    const auto standsOnGlb = [](const auto& one) {
        const Json::Vec3& foot = one.transform.t;
        return RecastAdapter::getInstance().hasFloor({foot.x, foot.y, foot.z});
    };
    HasFloor hasFloor = [&brick](const Json::Vec3& foot) { return isInLoadedPart(foot, brick.meshes); };
    if (!(SceneMesh::getInstance().filterToIncludeBox && brick.includeBox) &&
        (std::ranges::any_of(scene.actors, standsOnGlb) || std::ranges::any_of(scene.exits, standsOnGlb))) {
        hasFloor = [](const Json::Vec3& foot) {
            return RecastAdapter::getInstance().hasFloor({foot.x, foot.y, foot.z});
        };
    }

    People people;
    if (*sourceGame == Scene::GAME_HMA) {
        Outfits outfits = writeOutfits(brick.meshes, prims, targetGame, content, GlacierBrick::fileName(name));
        exported.warnings.insert(exported.warnings.end(), outfits.warnings.begin(), outfits.warnings.end());
        exported.outfits = outfits.dressed.size();
        people =
            takePeople(brick.meshes, resources.riggedPrims, Scene::getInstance().actors, outfits.dressed, hasFloor);
        if (people.elsewhere > 0) {
            exported.warnings.push_back(std::to_string(people.elsewhere) +
                " people are in parts of the mission that weren't loaded, where the mod has no floor, so they are left "
                "out. Extract the whole mission to have them.");
        }
        brick.npcs = people.targets;
        brick.npcs.insert(brick.npcs.end(), people.others.begin(), people.others.end());
        if (!people.outfits.empty()) {
            resources.outfitBricks.push_back(GlacierBrick::outfitBrickPath(name));
            writeText(content / ("outfits_" + GlacierBrick::fileName(name) + ".entity.json"),
                GlacierBrick::outfitBrickJson(name, people.outfits));
        }
        if (std::ranges::any_of(brick.npcs, [&](const GlacierBrick::Npc& npc) {
                return std::ranges::find(people.outfits, npc.outfit, &GlacierBrick::Outfit::repositoryId) ==
                    people.outfits.end();
            })) {
            resources.outfitBricks.emplace_back(OutfitBricks::SUIT_BRICK);
        }
    }
    exported.targets = people.targets.size();
    exported.npcs = brick.npcs.size();

    // What the people do, and how the scene is lit. The mod is as good without either as it was before them.
    if (*sourceGame == Scene::GAME_HMA) {
        const std::filesystem::path work = workFolder(*sourceGame, targetGame, GlacierBrick::fileName(name));
        std::vector<GlacierActs::Person> persons;
        for (const GlacierBrick::Npc& npc : brick.npcs) {
            const auto clothes = std::ranges::find(people.outfits, npc.outfit, &GlacierBrick::Outfit::repositoryId);
            const bool isOwn = clothes != people.outfits.end();
            persons.push_back({npc.id, npc.transform.t,
                isOwn ? clothes->isGuard : npc.outfit == OutfitBricks::GUARD || npc.outfit == OutfitBricks::WOMAN_GUARD,
                isOwn ? clothes->isWoman
                      : npc.outfit == OutfitBricks::WOMANS_SUIT || npc.outfit == OutfitBricks::WOMAN_GUARD ||
                        npc.outfit == OutfitBricks::WOMAN_CIVILIAN});
        }
        brick.routines = GlacierActs::routinesOf(persons, scene.behaviors, scene.sequences);
        try {
            resources.acts = writeActs(brick.routines, work / "acts", content, *this, exported.warnings);
        } catch (const std::exception& error) {
            exported.warnings.push_back(
                std::string("NavKit could not bring over what the people do, so those who do something of Hitman: "
                            "Absolution's own only stand: ") +
                error.what() + ".");
        }
        exported.acts = resources.acts.size();
        if (scene.behaviors.empty() && !brick.npcs.empty()) {
            exported.warnings.emplace_back(
                "The scene doesn't say what its people do, so they only stand. Extract it again with a NavKitSDKMod "
                "later than v1.11.1 to have it.");
        }
        if (!scene.postfilters.empty()) {
            brick.postfilter = scene.postfilters.front();
        }
        if (!scene.globalLights.empty()) {
            brick.globalLight = scene.globalLights.front();
        }
        brick.fogBoxes = scene.fogBoxes;
        if (brick.postfilter && GlacierLighting::correctsColors(*brick.postfilter)) {
            try {
                resources.colorTable = writeColorTable(*brick.postfilter, work / "colors", content);
                exported.hasOwnColors = true;
            } catch (const std::exception& error) {
                exported.warnings.push_back(
                    std::string("The mod doesn't have the level's color correction: ") + error.what() + ".");
            }
        }
    }

    // HITMAN's NPCs need a grid to react to 47: the loaded one, the one of the scene's level, or a new one.
    if (targetGame == Scene::GAME_HM3) {
        Airg& airg = Airg::getInstance();
        if (!airg.state.loaded && !airg.loadFromAbsolutionLevel() && !brick.npcs.empty()) {
            Logger::log(NK_INFO, "Building an AIRG for the mod's NPCs...");
            airg.buildNow();
        }
        if (airg.canSave() && !airg.reasoningGrid->m_WaypointList.empty()) {
            const std::string airgPath = GlacierBrick::resourcePath(name, name, "airg");
            const std::filesystem::path airgFile = content / (GlacierBrick::pathHash(airgPath, targetGame) + ".AIRG");
            bool written = false;
            if (airg.reasoningGrid->isAbsolution()) {
                ReasoningGrid::fromAbsolution({*airg.reasoningGrid}).writeAirg(airgFile);
                written = true;
            } else {
                written = Airg::saveAirg(&airg, airgFile.string());
            }
            if (written) {
                HitmanResources::writeMetadata(airgFile, airgPath, "AIRG");
                resources.airg = airgPath;
            }
        }
    }
    GlacierCampaign::Campaign campaign{exported.modId, exported.modName, *sourceGame, sourceName, name,
        exported.sceneLoadPath, people.targets, people.others, people.outfits,
        GlacierBrick::heroStart(brick).value_or(Json::PfSeedPoint{}), {}};
    if (!GlacierBrick::heroStart(brick) && brick.includeBox) {
        campaign.start.pos = brick.includeBox->pos; // as the brick has it
    }
    campaign.exits = exitsAmong(Scene::getInstance().exits, hasFloor);
    exported.exits = campaign.exits.size();
    if (campaign.exits.empty() && *sourceGame == Scene::GAME_HMA) {
        exported.warnings.emplace_back(Scene::getInstance().exits.empty()
                ? "The scene has no exits, so 47 leaves where he starts. Extract it again with a NavKitSDKMod later "
                  "than v1.11.1 to have the level's own."
                : "None of the level's exits are in this part of the mission, so 47 leaves where he starts.");
    }
    campaign.hiddenPrims = resources.hiddenPrims;
    brick.mission = GlacierCampaign::mission(campaign);
    // The pictures are taken in the game, once it runs the mod.
    std::filesystem::remove_all(modDirectory / GlacierCampaign::pictureFolder(campaign));
    if (choosePictures) {
        Logger::log(NK_INFO, "Choosing what the campaign's pictures show...");
        try {
            exported.views = choosePictures(campaign);
        } catch (const std::exception& error) {
            exported.warnings.push_back(std::string("NavKit could not choose what the campaign's pictures show: ") +
                error.what() + ". It shows one of the game's instead.");
        }
    }

    // A scene is often exported without its GLB having been loaded, but then the pictures' one was built.
    Logger::log(NK_INFO, "Drawing the mod's map...");
    try {
        brick.map = writeMap(name, *sourceGame, targetGame, content, exported.views ? exported.views->glb : "");
        exported.mapFloors = brick.map->floors.size();
    } catch (const std::exception& error) {
        exported.warnings.push_back(
            std::string("NavKit could not draw the minimap, so the mod has none: ") + error.what());
    }

    const GlacierBrick::Result result = GlacierBrick::build(brick, resources, name);
    writeText(content / (GlacierBrick::fileName(name) + ".entity.json"), result.json);
    writeText(content / ("scene_" + GlacierBrick::fileName(name) + ".entity.json"), result.sceneJson);
    exported.meshCount = result.meshCount;
    exported.containers = result.containerCount;
    exported.doors = result.doorCount;
    exported.routines = result.routineCount;
    exported.warnings.insert(exported.warnings.end(), result.warnings.begin(), result.warnings.end());

    Logger::log(NK_INFO, "Writing the mod's campaign and its Peacock plugin...");
    exported.description = sourceName + "'s " + name + ", exported from NavKit as a " + targetName + " brick, with " +
        sourceName +
        (*sourceGame == Scene::GAME_KNT ? "'s meshes, textures, ground and static collision."
                                        : "'s meshes, textures and static collision.");
    exported.campaign = std::move(campaign);
    writeCampaign(exported);
    return exported;
}

void BrickModExport::handleExportClicked(const std::string& targetGame) {
    if (!canExport(targetGame)) {
        return;
    }
    const Scene& scene = Scene::getInstance();
    const std::string sourceGame = scene.game;
    const std::string targetName = Scene::gameName(targetGame);
    std::string suggested = std::filesystem::u8path(scene.loadedSceneFile).stem().stem().string();
    if (suggested.empty() || suggested == "output") {
        suggested = "NavKitScene";
    }
    const wxString entered = wxGetTextFromUser("The name of the " + targetName + " mod and its scene:",
        "Export Scene as " + targetName + " Mod", wxString::FromUTF8(suggested), getMainFrame());
    if (entered.IsEmpty()) {
        return;
    }
    const std::string name = entered.utf8_string();
    std::filesystem::path modDirectory;
    if (const std::optional<std::filesystem::path> smf = smfModDirectory(name, sourceGame, targetGame)) {
        modDirectory = *smf;
    } else {
        const std::optional<std::string> folder = FileUtil::openNfdFolderDialog();
        if (!folder) {
            return;
        }
        modDirectory = std::filesystem::u8path(*folder);
    }

    exporting = true;
    Gui::getInstance().showLog = true;
    Menu::updateMenuState();
    if (worker && worker->joinable()) {
        worker->join();
    }
    worker.emplace([this, modDirectory, name, targetGame, targetName] {
        Logger::log(NK_INFO, "Exporting the scene as %s mod '%s' to '%s'...", targetName.c_str(), name.c_str(),
            modDirectory.string().c_str());
        try {
            const Exported exported = exportMod(modDirectory, name, targetGame);
            for (const std::string& warning : exported.warnings) {
                Logger::log(NK_WARN, "%s", warning.c_str());
            }
            Logger::log(NK_INFO,
                "Exported %s mod %s with %zu meshes, %zu converted PRIMs, %zu textures, %zu ALOCs and %zu tiles of "
                "ground. It has %zu NPCs in %zu outfits of their own, and a campaign with %zu targets. "
                "47 can use %zu closets and body containers and %zu doors, and its map has %zu floors. "
                "%zu NPCs have a routine, with %zu animations of the scene's game. Its scene is %s, in partition %s.",
                targetName.c_str(), exported.modId.c_str(), exported.meshCount, exported.primsConverted,
                exported.textures, exported.alocsConverted, exported.groundTiles, exported.npcs, exported.outfits,
                exported.targets, exported.containers, exported.doors, exported.mapFloors, exported.routines,
                exported.acts, exported.sceneLoadPath.c_str(), partition(targetGame).c_str());
            if (deployAndPlay && wxTheApp != nullptr) {
                wxTheApp->CallAfter([this, exported, targetName] {
                    if (wxMessageBox("Deploy the mod with Simple Mod Framework v3 and start its scene in " +
                                targetName +
                                "?\n\nThis enables the mod in Simple Mod Framework, deploys every enabled mod, and "
                                "starts " +
                                targetName + " with the NavKitSDKMod's auto_load_scene set to the mod's scene." +
                                (exported.views ? " It does so twice: first to take the pictures of the mod's "
                                                  "campaign in the game, then to play with them in the mod."
                                                : ""),
                            targetName + " mod exported", wxYES_NO | wxICON_QUESTION, getMainFrame()) == wxYES) {
                        deployAndPlay(exported);
                    }
                });
            }
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Failed to export the %s mod: %s", targetName.c_str(), error.what());
            ErrorHandler::openErrorDialog("Error exporting the " + targetName + " mod: " + error.what());
        }
        exporting = false;
        Menu::updateMenuState();
    });
}

void BrickModExport::handleExportResourcesClicked(const std::string& targetGame) {
    if (!canExportResources(targetGame)) {
        return;
    }
    const std::optional<std::string> folder = FileUtil::openNfdFolderDialog();
    if (!folder) {
        return;
    }
    const std::filesystem::path directory = std::filesystem::u8path(*folder);
    const std::string targetName = Scene::gameName(targetGame);
    exporting = true;
    Gui::getInstance().showLog = true;
    Menu::updateMenuState();
    if (worker && worker->joinable()) {
        worker->join();
    }
    worker.emplace([this, directory, targetGame, targetName] {
        Logger::log(NK_INFO, "Exporting the %s mod resources of the scene to '%s'...", targetName.c_str(),
            directory.string().c_str());
        try {
            const ExportedResources exported = exportResources(directory, targetGame);
            for (const std::string& warning : exported.warnings) {
                Logger::log(NK_WARN, "%s", warning.c_str());
            }
            Logger::log(NK_INFO, "Wrote %zu converted PRIMs, %zu textures, %zu ALOCs and %zu tiles of ground to '%s'.",
                exported.primsConverted, exported.textures, exported.alocsConverted, exported.groundTiles,
                exported.directory.string().c_str());
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Failed to export the %s mod resources: %s", targetName.c_str(), error.what());
            ErrorHandler::openErrorDialog("Error exporting the " + targetName + " mod resources: " + error.what());
        }
        exporting = false;
        Menu::updateMenuState();
    });
}
