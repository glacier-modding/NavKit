#include "../../include/NavKit/module/BrickExport.h"

#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/model/InputGeometry.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/OutfitBricks.h"
#include "../../include/NavKit/util/ScatterData.h"

#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#include <algorithm>
#include <functional>

namespace {
    void writeText(const std::filesystem::path& file, const std::string& text) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            throw std::runtime_error("could not write '" + file.string() + "'");
        }
    }

    // Writes a resource of @p game with @p write, named by the hash of @p ioiPath, with its files for Simple Mod
    // Framework. Returns how the brick refers to it, its IOI path for HITMAN 3 and its hash for First Light, or
    // nothing when it wasn't written.
    std::optional<std::string> writeResource(BrickExport::Exported& exported, const std::filesystem::path& directory,
        const std::string& ioiPath, const std::string& type, const std::string& game,
        const std::function<bool(const std::string&)>& write) {
        const std::string hash = GlacierBrick::pathHash(ioiPath, game);
        const std::filesystem::path file = directory / (hash + "." + type);
        std::error_code error;
        std::filesystem::remove(file, error);
        if (!write(file.string()) || !std::filesystem::exists(file)) {
            exported.warnings.push_back("Could not write the " + type + " " + ioiPath + ".");
            return std::nullopt;
        }
        const auto size = static_cast<size_t>(std::filesystem::file_size(file));
        writeText(file.string() + ".meta.json", GlacierBrick::metaJson(ioiPath, type, size, game));
        writeText(file.string() + ".metadata.json", GlacierBrick::metadataJson(ioiPath, type));
        exported.resourceFiles.push_back(file);
        return game == GlacierBrick::GAME_KNT ? hash : ioiPath;
    }

    std::string uniqueName(const std::string& name, std::map<std::string, int>& used) {
        const std::string file = GlacierBrick::fileName(name);
        const int count = used[file]++;
        return count == 0 ? file : file + "_" + std::to_string(count + 1);
    }
} // namespace

bool BrickExport::canExport() const {
    const Scene& scene = Scene::getInstance();
    return scene.state.loaded && !scene.state.loading &&
        (scene.game == Scene::GAME_HM3 || scene.game == Scene::GAME_KNT) && !exporting;
}

GlacierBrick::Scene BrickExport::brickScene(const Scene& scene) {
    GlacierBrick::Scene brick;
    brick.meshes = scene.meshes;
    // Backdrops are visible meshes that the navmesh leaves out, such as distant buildings.
    brick.meshes.insert(brick.meshes.end(), scene.backdrops.begin(), scene.backdrops.end());
    brick.meshes.insert(brick.meshes.end(), scene.decorations.begin(), scene.decorations.end());
    brick.rooms = scene.rooms;
    brick.roomVolumes = scene.roomVolumes;
    brick.gates = scene.gates;
    brick.aiAreaWorlds = scene.aiAreaWorlds;
    brick.aiAreas = scene.aiAreas;
    brick.volumeBoxes = scene.volumeBoxes;
    brick.volumeSpheres = scene.volumeSpheres;
    if (scene.includeBox.id != Json::PfBoxes::NO_INCLUDE_BOX_FOUND && !scene.includeBox.id.empty()) {
        brick.includeBox = scene.includeBox;
    }
    brick.exclusionBoxes = scene.exclusionBoxes;
    brick.pfSeedPoints = scene.pfSeedPoints;
    brick.crowds = scene.crowds;
    brick.voxelSpaces = scene.voxelSpaces;
    brick.scatters = scene.scatters;
    if (scene.game == Scene::GAME_HM3) {
        brick.npcs = GlacierBrick::npcsOf(scene.actors);
    }
    brick.game = scene.game == Scene::GAME_KNT ? GlacierBrick::GAME_KNT : GlacierBrick::GAME_HM3;
    return brick;
}

BrickExport::Outfits BrickExport::dressNpcs(
    std::vector<GlacierBrick::Npc>& npcs, const std::filesystem::path& workDirectory) {
    Outfits outfits;
    if (npcs.empty()) {
        return outfits;
    }
    if (!Rpkg::canExtract() || Rpkg::gameVersion != Rpkg::GAME_HM3) {
        outfits.warnings.emplace_back("HITMAN 3's files are not read, so NavKit doesn't know which bricks have the "
                                      "outfits of the scene's NPCs. Set the Hitman directory in NavKit Settings.");
        return outfits;
    }
    std::map<std::string, std::string> pathOfHash;
    std::vector<std::string> hashes;
    for (const std::string& path : OutfitBricks::all()) {
        hashes.push_back(GlacierBrick::pathHash(path, GlacierBrick::GAME_HM3));
        pathOfHash[hashes.back()] = path;
    }
    std::filesystem::create_directories(workDirectory);
    Rpkg::extractResourcesFromRpkgs(hashes, "TEMP", workDirectory);
    std::set<std::string> wanted;
    for (const GlacierBrick::Npc& npc : npcs) {
        wanted.insert(npc.outfit);
    }
    std::set<std::string> found;
    std::set<std::string> bricks;
    for (const auto& [hash, path] : pathOfHash) {
        std::ifstream file(workDirectory / (hash + ".TEMP"), std::ios::binary);
        const std::vector<uint8_t> brick{std::istreambuf_iterator<char>(file), {}};
        for (const std::string& outfit : wanted) {
            if (!found.contains(outfit) && OutfitBricks::hasOutfit(brick, outfit)) {
                found.insert(outfit);
                bricks.insert(path);
            }
        }
    }
    size_t redressed = 0;
    for (GlacierBrick::Npc& npc : npcs) {
        if (!found.contains(npc.outfit)) {
            npc.outfit = OutfitBricks::SUIT;
            npc.charset = 0;
            npc.variation = 0;
            bricks.insert(OutfitBricks::SUIT_BRICK);
            ++redressed;
        }
    }
    if (redressed > 0) {
        outfits.warnings.push_back("NavKit doesn't know which bricks have the outfits of " + std::to_string(redressed) +
            " of the scene's " + std::to_string(npcs.size()) + " NPCs, so they wear a suit instead.");
    }
    outfits.bricks.assign(bricks.begin(), bricks.end());
    return outfits;
}

BrickExport::Exported BrickExport::exportBrick(const std::filesystem::path& directory, const std::string& name) {
    std::filesystem::create_directories(directory);
    Exported exported;
    GlacierBrick::Scene brick = brickScene(Scene::getInstance());
    GlacierBrick::Resources resources;
    Outfits outfits =
        dressNpcs(brick.npcs, std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "outfit-bricks");
    resources.outfitBricks = std::move(outfits.bricks);
    exported.warnings = std::move(outfits.warnings);
    resources.crowdMaps.resize(brick.crowds.size());
    resources.voxelData.resize(brick.voxelSpaces.size());
    resources.scatterData.resize(brick.scatters.size());

    // First Light has no AIRGs or voxel spaces, and NavKit doesn't know its crowd template, so their resources
    // are left out of its bricks.
    const std::string& game = brick.game;
    const bool isKnt = game == GlacierBrick::GAME_KNT;
    if (Navp& navp = Navp::getInstance(); navp.state.loaded) {
        if (const auto written = writeResource(exported, directory, GlacierBrick::resourcePath(name, name, "navp"),
                "NAVP", game, [&navp](const std::string& file) { return navp.saveNavMesh(file, "NAVP"); })) {
            resources.navp = *written;
        }
    }
    // A Hitman: Absolution grid is not one HITMAN 3 reads.
    if (Airg& airg = Airg::getInstance(); airg.canSave() && !isKnt && !airg.reasoningGrid->isAbsolution()) {
        if (const auto written = writeResource(exported, directory, GlacierBrick::resourcePath(name, name, "airg"),
                "AIRG", game, [&airg](const std::string& file) { return Airg::saveAirg(&airg, file); })) {
            resources.airg = *written;
        }
    }

    // Each crowd's crowd map: the one built or loaded for it, or the only one there is for the only crowd.
    std::map<std::string, int> usedNames;
    const Crmd& crmd = Crmd::getInstance();
    const std::vector<CrmdSource> crowdMapSources = crmd.crowdMapSources();
    for (size_t crowdIndex = 0; crowdIndex < (isKnt ? 0 : brick.crowds.size()); ++crowdIndex) {
        const std::string key = Crmd::crowdKey(brick.crowds[crowdIndex]);
        std::optional<size_t> mapIndex;
        for (size_t index = 0; index < crowdMapSources.size(); ++index) {
            if (!key.empty() && crowdMapSources[index].crowdKey == key) {
                mapIndex = index;
            }
        }
        if (!mapIndex && brick.crowds.size() == 1 && crowdMapSources.size() == 1) {
            mapIndex = 0;
        }
        if (!mapIndex) {
            continue;
        }
        const std::string path =
            GlacierBrick::resourcePath(name, uniqueName(name + "_" + brick.crowds[crowdIndex].name, usedNames), "crmd");
        if (const auto written =
                writeResource(exported, directory, path, "CRMD", game, [&crmd, mapIndex](const std::string& file) {
                    crmd.saveCrmd(file, *mapIndex);
                    return true;
                })) {
            resources.crowdMaps[crowdIndex] = *written;
        }
    }

    // Each voxel space's VOXL: the one built for it or using its resource.
    const Voxl& voxl = Voxl::getInstance();
    const std::vector<VoxlSource> voxlSources = voxl.voxelSpaceSources();
    for (size_t index = 0; index < (isKnt ? 0 : voxlSources.size()); ++index) {
        const Json::VoxelSpace* voxelSpace =
            Voxl::findVoxelSpace(brick.voxelSpaces, voxlSources[index].resourceHash, voxlSources[index].entityId);
        if (voxelSpace == nullptr) {
            continue;
        }
        const size_t spaceIndex = static_cast<size_t>(voxelSpace - brick.voxelSpaces.data());
        // A voxel space's IOI path ends in .voxelspace].pc_voxl, as the game's do.
        const std::string path =
            GlacierBrick::resourcePath(name, uniqueName(name + "_" + voxelSpace->name, usedNames), "voxelspace");
        const std::string voxlPath = path.substr(0, path.rfind(".pc_")) + ".pc_voxl";
        if (const auto written =
                writeResource(exported, directory, voxlPath, "VOXL", game, [&voxl, index](const std::string& file) {
                    voxl.saveVoxl(file, index);
                    return true;
                })) {
            resources.voxelData[spaceIndex] = *written;
        }
    }

    // The SCDAs of the NavKit scatter boxes, built from the GLB; the game's own keep theirs. NavKit builds SCDAs
    // for HITMAN 3 only.
    std::map<std::string, Scda::Built> builtScdas;
    const InputGeometry* inputGeometry = RecastAdapter::getInstance().inputGeom;
    const bool anyBuiltByNavKit = std::ranges::any_of(brick.scatters, ScatterData::isBuiltByNavKit);
    if (anyBuiltByNavKit && isKnt) {
        exported.warnings.push_back("NavKit builds SCDAs for HITMAN 3 only, so the NavKit scatter boxes of this 007 "
                                    "First Light brick have none.");
    } else if (anyBuiltByNavKit && inputGeometry != nullptr && inputGeometry->getMesh() != nullptr) {
        const Scda& scda = Scda::getInstance();
        Scda::Result built = scda.build(brick.scatters, scda.groundTriangles(*inputGeometry->getMesh()), directory);
        for (Scda::Built& one : built.built) {
            exported.resourceFiles.push_back(one.file);
            builtScdas[one.hash] = std::move(one);
        }
        for (std::string& warning : built.warnings) {
            // The brick sets the boxes' m_ScatterData itself.
            if (!warning.starts_with("Set m_ScatterData")) {
                exported.warnings.push_back(std::move(warning));
            }
        }
    } else if (anyBuiltByNavKit) {
        exported.warnings.push_back("Load a GLB to build the SCDAs of the NavKit scatter boxes.");
    }
    for (size_t index = 0; index < brick.scatters.size(); ++index) {
        const Json::Scatter& scatter = brick.scatters[index];
        if (ScatterData::isBuiltByNavKit(scatter)) {
            if (const auto built = builtScdas.find(ScatterData::builtHash(scatter)); built != builtScdas.end()) {
                resources.scatterData[index] = built->second.path.empty() ? built->second.hash : built->second.path;
                continue;
            }
        }
        resources.scatterData[index] = scatter.scatterData;
    }

    GlacierBrick::Result result = GlacierBrick::build(brick, resources, name);
    exported.brickFile = directory / (GlacierBrick::fileName(name) + ".entity.json");
    writeText(exported.brickFile, result.json);
    if (!result.sceneJson.empty()) {
        exported.sceneFile = directory / ("scene_" + GlacierBrick::fileName(name) + ".entity.json");
        writeText(exported.sceneFile, result.sceneJson);
    }
    if (!brick.npcs.empty()) {
        // The game knows a person by their entry in its repository.
        writeText(directory / (GlacierBrick::fileName(name) + ".repository.json"),
            "{" + GlacierBrick::repositoryEntries(brick.npcs) + "}");
    }
    exported.npcCount = result.npcCount;
    exported.entityCount = result.entityCount;
    exported.meshCount = result.meshCount;
    exported.warnings.insert(exported.warnings.end(), result.warnings.begin(), result.warnings.end());
    return exported;
}

void BrickExport::handleExportBrickClicked() {
    if (!canExport()) {
        return;
    }
    const std::optional<std::string> folder = FileUtil::openNfdFolderDialog();
    if (!folder) {
        return;
    }
    const std::filesystem::path directory = std::filesystem::u8path(*folder);
    const std::string name = GlacierBrick::fileName(directory.filename().string());
    exporting = true;
    Gui::getInstance().showLog = true;
    Menu::updateMenuState();
    worker.emplace([this, directory, name] {
        Logger::log(
            NK_INFO, "Exporting the scene as Glacier brick '%s' to '%s'...", name.c_str(), directory.string().c_str());
        try {
            const Exported exported = exportBrick(directory, name);
            for (const std::string& warning : exported.warnings) {
                Logger::log(NK_WARN, "%s", warning.c_str());
            }
            Logger::log(NK_INFO,
                "Exported brick '%s' with %zu entities, %zu of them meshes and %zu NPCs, and %zu resources.",
                exported.brickFile.string().c_str(), exported.entityCount, exported.meshCount, exported.npcCount,
                exported.resourceFiles.size());
            if (!exported.sceneFile.empty()) {
                Logger::log(NK_INFO,
                    "To play it, put the files in the content folder of the partition of the mission it came from (in "
                    "base "
                    "for a mission in super, as the brick's sky is in base) of a Simple Mod Framework v3 mod, and load "
                    "%s.",
                    GlacierBrick::sceneLoadPath(name).c_str());
            }
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Failed to export the brick: %s", error.what());
            ErrorHandler::openErrorDialog(std::string("Error exporting the brick: ") + error.what());
        }
        exporting = false;
        Menu::updateMenuState();
    });
}
