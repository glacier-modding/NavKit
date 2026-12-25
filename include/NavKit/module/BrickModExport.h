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
#include "../util/GlacierCampaign.h"
#include "CampaignPictures.h"

/// Exports the loaded scene, from its source game, as a Simple Mod Framework mod for a target game: a Glacier brick
/// whose meshes show the source game's PRIMs converted to the target game's, with their materials and textures, the
/// ground of the source game's terrains, the loaded navmesh as the target game's NAVP, the scene that loads the brick,
/// and a campaign of one mission in it, with a Peacock plugin, to play it from the game's menu. Games are named as
/// Scene names them: Scene::GAME_HM3 (HITMAN World of Assassination), Scene::GAME_KNT (007 First Light) and
/// Scene::GAME_HMA (Hitman: Absolution). NavKit converts from 007 First Light and Hitman: Absolution to HITMAN 3 so
/// far: canConvert says which pairs it can.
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
        size_t rigs = 0; // bone rigs of weighted PRIMs
        size_t targets = 0;
        size_t exits = 0; // of the level, rather than where 47 starts
        size_t containers = 0; // that bodies fit in, or 47
        size_t doors = 0; // that open
        size_t mapFloors = 0; // of the minimap and the menu's map; none when it couldn't be drawn
        size_t npcs = 0; // the targets among them
        size_t outfits = 0; // the source game's characters made into ones, each a PRIM
        size_t routines = 0; // of the people who do something, as dramas
        size_t acts = 0; // the source game's animations that they do it with
        bool hasOwnColors = false; // the source game's color correction
        std::vector<std::string> warnings;
        std::string description; // in the mod's manifest
        /// The campaign, which has no pictures of its own until addPictures.
        GlacierCampaign::Campaign campaign;
        /// What its pictures are to show, or nothing when NavKit couldn't choose.
        std::optional<CampaignPictures::Views> views;
    };

    /// Takes the pictures of the campaign of @p exported with @p takeScreenshot, while the target game runs the mod's
    /// scene, and adds them to the mod, which has to be deployed again to show them. Returns how many there are.
    /// Throws, leaving the mod without any, when there are none.
    static size_t addPictures(Exported& exported, const CampaignPictures::TakeScreenshot& takeScreenshot);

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
        size_t outfits = 0;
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

    /// Runs Blender with runBlender, or NavKit's CommandRunner without it.
    bool runBlenderWith(const std::vector<std::string>& arguments, const std::filesystem::path& logFile) const;

    /// Chooses what the pictures of @p campaign show, from the loaded scene. Set by the NavKit program, which has a 3D
    /// view; without it a campaign gets no pictures of its own. Called on the exporting thread.
    std::function<CampaignPictures::Views(const GlacierCampaign::Campaign& campaign)> choosePictures;

    /// Takes the targets of a Hitman: Absolution mission out of @p meshes, and 47 himself, and returns the people that
    /// HITMAN 3 has in the targets' places: those meshes of @p riggedPrims that are named a target. HITMAN 3 has no
    /// one who looks like them, so they wear one of its suits.
    [[nodiscard]] static std::vector<GlacierBrick::Npc> takeTargets(
        std::vector<Json::Mesh>& meshes, const std::set<std::string>& riggedPrims);

    struct People {
        std::vector<GlacierBrick::Npc> targets;
        size_t elsewhere = 0; // left out, for being in a part of the mission that wasn't loaded
        std::vector<GlacierBrick::Npc> others;
        /// The outfits of the mod's own that they wear.
        std::vector<GlacierBrick::Outfit> outfits;
    };

    /// The @p meshes of @p sourceGame's scene that go into a mod. HITMAN 3 does not read Absolution's ALOCs, so the
    /// collision of its meshes is made from their PRIMs, which are named as their ALOCs here. Those that are neither
    /// seen nor solid are left out, but not the @p actors': Absolution hides people whom 47 is far from. So are those
    /// of what people carry, which would float where they stand, and of the containers among @p usables, which the
    /// brick has HITMAN 3's of.
    [[nodiscard]] static std::vector<Json::Mesh> meshesToExport(std::vector<Json::Mesh> meshes,
        const std::vector<Json::Actor>& actors, const std::string& sourceGame,
        const std::vector<Json::Usable>& usables = {});

    /// Whether there is something to stand on at a place in the mod.
    using HasFloor = std::function<bool(const Json::Vec3& foot)>;

    /// Whether some of the scene's @p meshes are around @p foot. NavKitSDKMod sends the actors and exits of every part
    /// of the mission, but the meshes only of the part that was loaded: the others have no floor under them. This is
    /// for when no GLB of the scene is loaded to look for the floor in, and can take a part's edge for a loaded one.
    [[nodiscard]] static bool isInLoadedPart(const Json::Vec3& foot, const std::vector<Json::Mesh>& meshes);

    /// The @p exits of a scene where 47 can stand to leave.
    [[nodiscard]] static std::vector<Json::Exit> exitsAmong(
        const std::vector<Json::Exit>& exits, const HasFloor& hasFloor);

    /// A character's PRIM that is an outfit of HITMAN 3's in the mod.
    struct Dressed {
        std::string templatePath;
        bool isWoman = false;
    };

    /// As takeTargets, for a scene whose @p actors NavKitSDKMod sent: everyone in it who is alive becomes an NPC. The
    /// targets are those that the mission says are, or else is named one. Each wears the outfit made of their own mesh,
    /// which @p dressed has by the hash of its PRIM in upper case, or else HITMAN 3's clothes for what they are.
    /// Those who don't stand on anything, as by @p hasFloor or else isInLoadedPart, are in a part of the mission that
    /// wasn't loaded. They are left out, and counted in People::elsewhere.
    [[nodiscard]] static People takePeople(std::vector<Json::Mesh>& meshes, const std::set<std::string>& riggedPrims,
        const std::vector<Json::Actor>& actors, const std::map<std::string, Dressed>& dressed = {},
        const HasFloor& hasFloor = {});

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
        /// Those, by the same hashes, that are weighted to a bone rig.
        std::set<std::string> rigged;
        /// What each of those references, with the flags, and its bone rig in the source game, by its hash in upper
        /// case.
        std::map<std::string, std::vector<std::pair<std::string, std::string>>> riggedReferences;
        std::map<std::string, std::string> rigOf;
        size_t rigs = 0;
        size_t converted = 0;
        size_t notConverted = 0;
        size_t textures = 0;
        std::vector<std::string> warnings;
    };

    struct Outfits {
        std::map<std::string, Dressed> dressed; // for takePeople
        std::vector<std::string> warnings;
    };

    /// Makes an outfit of HITMAN 3's in @p content of each PRIM of @p meshes that is a character of Hitman:
    /// Absolution's, among those that writePrimResources converted to @p prims: its mesh on the bones of HITMAN 3's
    /// people.
    [[nodiscard]] Outfits writeOutfits(const std::vector<Json::Mesh>& meshes, const PrimResources& prims,
        const std::string& targetGame, const std::filesystem::path& content, const std::string& workName) const;

    /// Writes the campaign and the manifest of the mod.
    static void writeCampaign(const Exported& exported);

    struct Collision {
        /// The converted ALOCs' IOI paths, by the scene's ALOC hashes as they are written in the scene.
        std::map<std::string, std::string> paths;
        /// Those of the leaves of doors, by the scene's PRIM hashes.
        std::map<std::string, std::string> movingPaths;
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
    /// extracted, and those of the leaves of the doors among @p usables, which move.
    Collision writeCollision(const std::vector<Json::Mesh>& meshes, const std::vector<Json::Usable>& usables,
        const std::string& sourceGame, const std::string& targetGame, const std::filesystem::path& content,
        const std::string& workName);

    /// Draws the map of the loaded scene, navmesh and GLB for brick @p name, with a layer for each floor of the
    /// navmesh, and writes its GFXF and the resources that show it to @p content. Throws when it can't be drawn.
    [[nodiscard]] GlacierMap::Map writeMap(const std::string& name, const std::string& sourceGame,
        const std::string& targetGame, const std::filesystem::path& content, const std::filesystem::path& glb) const;

    /// Extracts the PRIMs of @p meshes from @p sourceGame's files, converts them to @p targetGame's in a work folder
    /// named @p workName in the output folder, and writes them with their .meta.json to @p content.
    PrimResources writePrimResources(const std::vector<Json::Mesh>& meshes, const std::string& sourceGame,
        const std::string& targetGame, const std::filesystem::path& content, const std::string& workName);

    /// The source game of the loaded scene, when NavKit can convert it to @p targetGame.
    [[nodiscard]] static std::optional<std::string> convertibleScene(const std::string& targetGame);

    std::optional<std::jthread> worker;
};
