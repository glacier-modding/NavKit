#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../model/Json.h"
#include "../util/GlacierBrick.h"

/// Exports the loaded scene, from its source game, as a Simple Mod Framework mod for a target game: a Glacier brick
/// whose meshes show the source game's PRIMs converted to the target game's, with their materials and textures, the
/// ground of the source game's terrains, the loaded navmesh as the target game's
/// NAVP, and the scene that loads the brick. Games are named as Scene names them: Scene::GAME_HM3 (HITMAN World of
/// Assassination), Scene::GAME_KNT (007 First Light) and Scene::GAME_HMA (Hitman: Absolution). NavKit converts from 007
/// First Light and Hitman: Absolution to HITMAN 3 so far: canConvert says which pairs it can.
class BrickModExport {
public:
    static BrickModExport& getInstance() {
        static BrickModExport instance;
        return instance;
    }

    /// Whether NavKit can convert a scene's resources from @p sourceGame to @p targetGame.
    [[nodiscard]] static bool canConvert(const std::string& sourceGame, const std::string& targetGame);

    /// The partition a mod for @p targetGame adds its scene to. For HITMAN 3: base, chunk1, which has the brick's sky
    /// and the geometry template of its meshes.
    [[nodiscard]] static std::string partition(const std::string& targetGame);

    /// The folder of the files that the mod in @p modDirectory adds to that partition: content/base for HITMAN 3, or
    /// content/chunk1 when its manifest.json is of Simple Mod Framework v2.
    [[nodiscard]] static std::filesystem::path contentFolder(
        const std::filesystem::path& modDirectory, const std::string& targetGame);

    /// The material in @p targetGame of what has none that NavKit could convert. For
    /// HITMAN 3: [assembly:/_pro/environment/materials/generic/wall/plaster_stucco_paint_gray_a.mi].pc_mi, in super
    /// (chunk0).
    [[nodiscard]] static std::string defaultMaterial(const std::string& targetGame);

    struct Exported {
        std::filesystem::path modDirectory;
        std::string sourceGame;
        std::string targetGame;
        std::string modId;
        std::string modName;
        /// The scene's path, as the target game's auto_load_scene names it.
        std::string sceneLoadPath;
        size_t primsConverted = 0;
        size_t primsNotConverted = 0;
        size_t textures = 0;
        size_t alocsConverted = 0;
        size_t groundTiles = 0;
        size_t meshCount = 0;
        size_t crowds = 0;
        std::vector<std::string> warnings;
    };

    /// Whether the loaded scene can be exported as a mod for @p targetGame: a scene NavKit can convert to it and a
    /// navmesh are loaded, the scene's game's files can be read, Blender is set, and nothing is being exported.
    [[nodiscard]] bool canExport(const std::string& targetGame) const;

    /// The ID and name of the mod of brick @p name made from a @p sourceGame scene. The ID is one that Simple Mod
    /// Framework v3 accepts, such as NavKit.KNTMuseumGala.
    [[nodiscard]] static std::string modId(const std::string& name, const std::string& sourceGame);
    [[nodiscard]] static std::string modName(const std::string& name, const std::string& sourceGame);

    /// The folder of the mod of brick @p name, made from a @p sourceGame scene, in the Simple Mod Framework v3
    /// that NavKit deploys to @p targetGame with, or nothing when it has none.
    [[nodiscard]] static std::optional<std::filesystem::path> smfModDirectory(
        const std::string& name, const std::string& sourceGame, const std::string& targetGame);

    /// Exports the loaded scene as the mod of brick @p name for @p targetGame to @p modDirectory, replacing its
    /// content. Throws when it can't be written.
    Exported exportMod(
        const std::filesystem::path& modDirectory, const std::string& name, const std::string& targetGame);

    struct ExportedResources {
        /// The folder the PRIMs were written to.
        std::filesystem::path directory;
        size_t primsConverted = 0;
        size_t primsNotConverted = 0;
        size_t textures = 0;
        size_t alocsConverted = 0;
        size_t groundTiles = 0;
        std::vector<std::string> warnings;
    };

    /// Whether the loaded scene's resources can be exported for @p targetGame: a scene NavKit can convert to it is
    /// loaded, its game's files can be read, Blender is set, and nothing is being exported.
    [[nodiscard]] bool canExportResources(const std::string& targetGame) const;

    /// Writes only the source game's resources that a @p targetGame mod of the loaded scene needs, extracted from the
    /// source game's install and converted, without the brick, scene, navmesh or manifest: for a mod released without
    /// the game's files, whose players make them from their own copy. Into @p directory, or, when it is a mod folder
    /// (it has a manifest.json), into its content chunk folder. Files already there are kept. Throws when they can't be
    /// written.
    ExportedResources exportResources(const std::filesystem::path& directory, const std::string& targetGame);

    /// Asks for the mod's name, exports it for @p targetGame to Simple Mod Framework's Mods folder in the background,
    /// then offers to deploy it and start its scene with deployAndPlay.
    void handleExportClicked(const std::string& targetGame);

    /// Asks for a folder and exports the resources for @p targetGame there in the background.
    void handleExportResourcesClicked(const std::string& targetGame);

    /// Runs Blender with @p arguments (after the executable) to convert the PRIMs, logging to @p logFile, and returns
    /// whether it finished. By default NavKit's CommandRunner, which needs the wxWidgets application; the integration
    /// tests run it their own way.
    std::function<bool(const std::vector<std::string>& arguments, const std::filesystem::path& logFile)> runBlender;

    /// Deploys the exported mod with Simple Mod Framework and starts its scene in the target game, in the background.
    /// Set by the NavKit program, which has the Bulk Generation Tool's game pipeline.
    std::function<void(const Exported&)> deployAndPlay;

    std::atomic_bool exporting = false;

private:
    BrickModExport() = default;

    /// Writes the crowd map of each of @p crowds, a Hitman: Absolution scene's, to @p content, and turns them into ones
    /// for the brick. A crowd that the navmesh doesn't reach is left out.
    static void writeCrowdMaps(std::vector<Json::Crowd>& crowds, const std::string& targetGame,
        const std::filesystem::path& content, const std::string& name, GlacierBrick::Resources& resources,
        Exported& exported);

    struct PrimResources {
        /// The converted PRIMs' IOI paths, by the scene's PRIM hashes, as they are written in the scene and upper case.
        std::map<std::string, std::string> paths;
        /// Those, by the same hashes, whose materials are all light effects.
        std::set<std::string> lightEffects;
        size_t converted = 0;
        size_t notConverted = 0;
        size_t textures = 0;
        std::vector<std::string> warnings;
    };

    struct Collision {
        /// The converted ALOCs' IOI paths, by the scene's ALOC hashes as they are written in the scene.
        std::map<std::string, std::string> paths;
        size_t converted = 0;
        std::vector<std::string> warnings;
    };

    struct Ground {
        std::vector<GlacierBrick::GroundTile> tiles;
        std::vector<std::string> warnings;
    };

    /// The folder in the output folder for the files an export named @p workName makes on the way.
    [[nodiscard]] static std::filesystem::path workFolder(
        const std::string& sourceGame, const std::string& targetGame, const std::string& workName);

    /// Writes the ground of @p terrains, in tiles, as PRIMs with their textures and, for terrains with collision,
    /// ALOCs, to @p content.
    Ground writeGround(const std::vector<Json::Terrain>& terrains, const std::string& sourceGame,
        const std::string& targetGame, const std::filesystem::path& content, const std::string& workName);

    /// Extracts the ALOCs of @p meshes from @p sourceGame's packages, converts the static ones to @p targetGame's and
    /// writes them with their .meta.json to @p content. Makes Hitman: Absolution's of the PRIMs that writePrimResources
    /// extracted.
    Collision writeCollision(const std::vector<Json::Mesh>& meshes, const std::string& sourceGame,
        const std::string& targetGame, const std::filesystem::path& content, const std::string& workName);

    /// Extracts the PRIMs of @p meshes from @p sourceGame's files, converts them to @p targetGame's in a work folder
    /// named @p workName in the output folder, and writes them with their .meta.json to @p content.
    PrimResources writePrimResources(const std::vector<Json::Mesh>& meshes, const std::string& sourceGame,
        const std::string& targetGame, const std::filesystem::path& content, const std::string& workName);

    /// The source game of the loaded scene, when NavKit can convert it to @p targetGame.
    [[nodiscard]] static std::optional<std::string> convertibleScene(const std::string& targetGame);

    std::optional<std::jthread> worker;
};
