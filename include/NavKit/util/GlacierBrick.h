#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "../model/Json.h"
#include "GlacierActs.h"
#include "GlacierMap.h"

/// A HITMAN 3 or 007 First Light scene as a Glacier brick: a QuickEntity .entity.json of subType "brick", such as
/// Simple Mod Framework builds, laid out in the folders of the Custom Scenes empty scenario brick.
namespace GlacierBrick {
    /// The games a brick can be for, as Scene game IDs.
    inline constexpr const char* GAME_HM3 = "HM3";
    inline constexpr const char* GAME_KNT = "KNT";
    inline constexpr const char* GAME_HMA = "HMA";

    /// A person of a HITMAN 3 brick, who stands where they are put.
    struct Npc {
        std::string id; // the scene's entity ID
        std::string name; // the entity's
        std::string actorName; // as the game shows it
        /// The person's own ID in the game's repository, a UUID, which a contract names its targets by.
        std::string repositoryId;
        /// The repository ID of their outfit, which a brick of Resources::outfitBricks has.
        std::string outfit;
        int charset = 0;
        int variation = 0;
        Json::Transform transform{};
    };

    /// Clothes of a HITMAN 3 mod's own, with who is in them: one mesh of a whole person.
    struct Outfit {
        std::string repositoryId; // a UUID
        std::string name;
        std::string templatePath; // outfitPath's
        bool isWoman = false;
        bool isGuard = false;
    };

    /// What a mission needs in its HITMAN 3 brick to be started, planned and left. The IDs are UUIDs.
    struct Exit {
        std::string id;
        std::string name;
        /// At the foot of what 47 leaves by. He stands on its -y side, as HITMAN 3's exits have it.
        Json::Transform transform;
    };

    struct Mission {
        std::string entranceId;
        std::vector<Exit> exits;
        /// The planning contract, a JSON resource, as a hash or IOI path.
        std::string planningContract;
    };

    /// What of a NavKit scene goes in the brick.
    struct Scene {
        std::vector<Json::Mesh> meshes;
        std::vector<Json::Room> rooms;
        std::vector<Json::RoomVolume> roomVolumes;
        std::vector<Json::Gate> gates;
        std::vector<Json::AiAreaWorld> aiAreaWorlds;
        std::vector<Json::AiArea> aiAreas;
        std::vector<Json::Entity> volumeBoxes;
        std::vector<Json::VolumeSphere> volumeSpheres;
        std::optional<Json::PfBox> includeBox;
        std::vector<Json::PfBox> exclusionBoxes;
        std::vector<Json::PfSeedPoint> pfSeedPoints;
        std::vector<Json::Crowd> crowds;
        std::vector<Json::VoxelSpace> voxelSpaces;
        std::vector<Json::Scatter> scatters;
        std::vector<Npc> npcs; // of a HITMAN 3 brick
        /// What 47 can use of Hitman: Absolution's: a container is a set piece of HITMAN 3's in its place, so its own
        /// meshes don't belong in meshes, and a door is one of HITMAN 3's with the meshes of its leaves.
        std::vector<Json::Usable> usables;
        std::optional<GlacierMap::Map> map; // of a HITMAN 3 brick
        std::optional<Mission> mission; // of a HITMAN 3 brick; without it 47 can't leave
        /// Where 47 starts in a HITMAN 3 brick. Without it, 47 starts at the first PF seed point, which the navmesh
        /// grows from, so it is somewhere he can walk.
        std::optional<Json::PfSeedPoint> heroStart;
        /// Whether a HITMAN 3 brick lights each of its rooms with fill lights: directional lights without shadows, and
        /// an ambient global light. HITMAN 3 lights a room only with the lights in it, and the
        /// brick's sun is outside, so without it the rooms, such as a building's, are black: the scene's own lights
        /// are not in the brick.
        bool fillLight = true;
        /// The scene's own lights, to put the lamps and spotlights among them in a HITMAN 3 brick. Its sun, sky and
        /// reflections are the brick's own.
        std::vector<Json::Light> lights;
        /// How Hitman: Absolution lights and draws the scene. With a postfilter, the brick has the scene's own sun, the
        /// colors of its global light, its fog and its effects, instead of a clear noon.
        std::optional<Json::RenderSettings> postfilter;
        std::optional<Json::RenderSettings> globalLight;
        std::vector<Json::FogBox> fogBoxes;
        /// What the npcs do, in a HITMAN 3 brick. The others stand where they are put.
        std::vector<GlacierActs::Routine> routines;
        /// The luminance a HITMAN 3 brick's exposure is fixed for: the lower, the brighter it is drawn.
        float exposureLuminance = 100.0f;
        float sunPower = 500.0f;
        /// The game the brick is for: GAME_HM3 or GAME_KNT. First Light's factories and resources are named by their
        /// hashes, as QuickEntity hashes IOI paths as HITMAN 3 does, and it has no reasoning grid, voxel spaces or
        /// crowd template that NavKit knows, so those are left out of its bricks.
        std::string game = GAME_HM3;
        /// Whether to swap the rooms of a gate whose left room is on its -y side: 007 First Light sees through such a
        /// gate, but HITMAN 3 doesn't.
        bool turnGates = false;
    };

    /// A part of the ground of a 007 First Light terrain, as NavKit converted it for HITMAN 3.
    struct GroundTile {
        std::string name;
        std::string prim; // IOI path
        std::string aloc; // IOI path, empty when it has no collision
        Json::Transform transform;
        /// The bounds of the PRIM.
        glm::vec3 low{0.0f};
        glm::vec3 high{0.0f};
    };

    /// The resources that the brick's entities use, as IOI paths or hashes; empty for one there is none of.
    struct Resources {
        std::string navp;
        std::string airg;
        std::vector<std::string> crowdMaps; // CRMD of each of Scene::crowds
        std::vector<std::string> voxelData; // VOXL of each of Scene::voxelSpaces
        std::vector<std::string> scatterData; // SCDA of each of Scene::scatters
        /// The HITMAN 3 PRIMs that NavKit converted from the scene's own, as IOI paths, by the scene's PRIM hash: a 007
        /// First Light scene's, which a HITMAN 3 brick can't name. When there are any, each mesh is a geometry entity
        /// of its own that shows its converted PRIM, and a mesh whose PRIM wasn't converted is left out.
        std::map<std::string, std::string> prims;
        /// The HITMAN 3 ALOCs that NavKit converted from the scene's own, as IOI paths, by the scene's ALOC hash. A
        /// mesh that shows a converted PRIM has collision when its ALOC was converted.
        std::map<std::string, std::string> alocs;
        /// The ALOCs of the leaves of doors, which move, as IOI paths, by the scene's PRIM hash.
        std::map<std::string, std::string> movingAlocs;
        /// The PRIMs, by their hash in the scene, that are not to be seen.
        std::set<std::string> hiddenPrims;
        /// The PRIMs, by their hash in the scene, that are weighted to a bone rig, such as characters. HITMAN 3 draws
        /// them only as linked entities. They have no collision, and stand as they are modelled.
        std::set<std::string> riggedPrims;
        /// The IOI paths of the game's bricks that have the outfits of Scene::npcs.
        std::vector<std::string> outfitBricks;
        /// The color correction table (TEXT) of a HITMAN 3 brick, as a hash or IOI path.
        std::string colorTable;
        /// The templates of the acts that NavKit made of Hitman: Absolution's, by GlacierActs::Stop::source. A stop
        /// whose act is in neither game's is left out.
        std::map<std::string, std::string> acts;
        /// The ground of the scene's terrains, in a HITMAN 3 brick.
        std::vector<GroundTile> ground;
    };

    struct Result {
        std::string json;
        /// The scene that loads the brick, a QuickEntity .entity.json of subType "scene" at scenePath(name); empty
        /// for a First Light brick, which has no game essentials NavKit knows to start a scene with.
        std::string sceneJson;
        size_t entityCount = 0;
        size_t meshCount = 0;
        size_t npcCount = 0;
        size_t containerCount = 0; // that bodies fit in, or 47
        size_t doorCount = 0; // that open
        size_t routineCount = 0; // of the npcs
        /// The IOI paths of the game's own resources that the brick uses and that only some of the game's chunks have,
        /// which a mod with the brick has to bring into its own chunk: what its crowds of Hitman: Absolution's are made
        /// of.
        std::vector<std::string> gameResources;
        std::vector<std::string> warnings;
    };

    /// @p crowd of a Hitman: Absolution scene as one that HITMAN 3 fills with as many people. The people of a HITMAN 3
    /// crowd are those of its groups, so those that are in no group are put in one that is all over the crowd. That is
    /// its first, as a crowd map gives a cell to the last group that is there.
    [[nodiscard]] Json::Crowd crowdWithEveryoneInGroups(Json::Crowd crowd);

    /// Where 47 starts in the brick of @p scene, when it says so.
    [[nodiscard]] std::optional<Json::PfSeedPoint> heroStart(const Scene& scene);

    /// Whether HITMAN 3 has a set piece for @p usable, which takes the place of its meshes.
    [[nodiscard]] bool isContainer(const Json::Usable& usable);

    /// Whether @p usable is a door that NavKit makes one of HITMAN 3's of: a closed one, whose leaves the scene has.
    [[nodiscard]] bool isWorkingDoor(const Json::Usable& usable);

    /// The index in @p meshes of the one that leaf @p leaf, 1 or 2, of @p door turns with, which is at its hinge, or
    /// nothing when none is.
    [[nodiscard]] std::optional<size_t> leafMesh(
        const std::vector<Json::Mesh>& meshes, const Json::Usable& door, int leaf);

    /// The IOI path of the TEMP of the outfit that NavKit makes of @p sourceGame's character PRIM @p primHash.
    [[nodiscard]] std::string outfitPath(const std::string& sourceGame, const std::string& primHash);

    /// The .entity.json of the template at @p path, an outfitPath: someone whose only body part is the PRIM @p
    /// primPath, which is weighted to the bones of HITMAN 3's men or women.
    [[nodiscard]] std::string outfitJson(const std::string& path, const std::string& primPath, bool isWoman);

    /// The .entity.json of the template at @p paths, of an act that plays its network.
    [[nodiscard]] std::string actJson(const GlacierActs::Paths& paths);

    /// The IOI path of the brick of the outfits of @p brickName's people, and its .entity.json.
    [[nodiscard]] std::string outfitBrickPath(const std::string& brickName);
    [[nodiscard]] std::string outfitBrickJson(const std::string& brickName, const std::vector<Outfit>& outfits);

    /// The entries of @p outfits in the game's repository, as repositoryEntries.
    [[nodiscard]] std::string outfitEntries(const std::vector<Outfit>& outfits);

    /// Whether a mesh named @p name is not seen in its game: one that hides what is behind it from the renderer, only
    /// lights its surroundings, or only has collision. The scene doesn't say so in any other way.
    [[nodiscard]] bool isHelperMesh(const std::string& name);

    /// Whether a mesh named @p name only notices what happens in it, such as a shot near Hitman: Absolution's pigeons:
    /// nothing is seen of it, and 47 walks through it.
    [[nodiscard]] bool isSensorMesh(const std::string& name);

    /// The NPCs of @p actors for the brick of a HITMAN 3 scene. 47, whom NavKitSDKMod sends too, isn't one.
    [[nodiscard]] std::vector<Npc> npcsOf(const std::vector<Json::Actor>& actors);

    /// The entries of @p npcs in the game's repository, for the .repository.json of a mod. @p image is the path of
    /// their picture among the game's images, by their repository ID; one without has none.
    [[nodiscard]] std::string repositoryEntries(
        const std::vector<Npc>& npcs, const std::map<std::string, std::string>& images = {});

    /// A UUID, of version 4, as Simple Mod Framework wants them, that is always the same for @p seed.
    [[nodiscard]] std::string uuid(const std::string& seed);

    /// The brick of @p scene, named @p name, whose entities use @p resources.
    [[nodiscard]] Result build(const Scene& scene, const Resources& resources, const std::string& name);

    /// An SMatrix43 as a planning contract has it: the nine numbers of its rotation, then its position.
    [[nodiscard]] std::string planningTransform(const Json::PfSeedPoint& point);
    [[nodiscard]] std::string planningTransform(const Json::Transform& transform);

    /// Where HITMAN 3 has @p exit of Hitman: Absolution, whose +x side is the one that 47 stands on.
    [[nodiscard]] Json::Transform exitTransform(const Json::Exit& exit);

    /// An exit at @p start, for a scene that has none.
    [[nodiscard]] Json::Transform exitTransform(const Json::PfSeedPoint& start);

    /// @p name as the file and folder names in the brick's IOI paths use it: lower case letters, digits and
    /// underscores, and "navkit" when nothing of it is left.
    [[nodiscard]] std::string fileName(const std::string& name);

    /// The IOI path of a resource of brick @p brickName, such as
    /// [assembly:/_pro/scenes/navkit/<brick>/<file>.navp].pc_navp for @p extension "navp".
    [[nodiscard]] std::string resourcePath(
        const std::string& brickName, const std::string& file, const std::string& extension);

    /// The IOI paths of the brick's own TEMP and TBLU.
    [[nodiscard]] std::string templatePath(const std::string& brickName);
    [[nodiscard]] std::string blueprintPath(const std::string& brickName);

    /// The IOI path of the scene that loads brick @p brickName, such as
    /// [assembly:/_pro/scenes/navkit/<brick>/scene_<brick>.entity].pc_entitytemplate, and its path as HITMAN's
    /// auto_load_scene and a Simple Mod Framework packagedefinition name it, without the brackets and extension.
    [[nodiscard]] std::string scenePath(const std::string& brickName);
    [[nodiscard]] std::string sceneLoadPath(const std::string& brickName);

    /// The runtime resource ID of @p ioiPath in @p game. HITMAN 3 hashes the path as it is; 007 First Light hashes
    /// it without the pc_ of its extension and tags the ID 01, for its platform.
    [[nodiscard]] std::string pathHash(const std::string& ioiPath, const std::string& game);

    /// The .meta.json of a resource without references, for Simple Mod Framework.
    [[nodiscard]] std::string metaJson(
        const std::string& ioiPath, const std::string& resourceType, size_t size, const std::string& game = GAME_HM3);

    /// The .meta.json of a HITMAN 3 PRIM, for Simple Mod Framework, that uses @p materials, MATIs as hashes or IOI
    /// paths, in the order of its objects' material slots.
    [[nodiscard]] std::string primMetaJson(
        const std::string& ioiPath, size_t size, const std::vector<std::string>& materials);

    /// The .meta.json of a HITMAN 3 resource that takes its place in memory when it is loaded, as PRIMs, MATIs, TEXTs
    /// and TEXDs do, with its @p references: hashes or IOI paths, each with its flag.
    [[nodiscard]] std::string referencingMetaJson(const std::string& ioiPath, const std::string& resourceType,
        size_t size, uint32_t videoMemory, const std::vector<std::pair<std::string, std::string>>& references);

    /// The IOI path of what NavKit converts from @p sourceGame, such as
    /// [assembly:/_pro/scenes/navkit/knt/<folder>/<file>.<extension>].<platformExtension>.
    [[nodiscard]] std::string convertedPath(const std::string& sourceGame, const std::string& folder,
        const std::string& file, const std::string& extension, const std::string& platformExtension);

    /// The IOI path of the PRIM that NavKit converts from @p sourceGame's PRIM @p primHash, such as
    /// [assembly:/_pro/scenes/navkit/knt/prims/<hash>.prim].pc_prim for a 007 First Light PRIM. It depends only on the
    /// source PRIM, so a released brick finds the PRIMs that anyone converts from their own copy of the game.
    [[nodiscard]] std::string convertedPrimPath(const std::string& sourceGame, const std::string& primHash);

    /// The manifest.json of a Simple Mod Framework v3 mod for HITMAN 3, @p id and @p name, whose content folder
    /// "content" has a folder for each partition it adds to. It packs only what a scene that the
    /// game loads uses, so the mod also needs a contract, as GlacierCampaign has. @p extraData is further members of
    /// its "data", each after a comma.
    [[nodiscard]] std::string smfManifestJson(const std::string& id, const std::string& name,
        const std::string& description, const std::string& extraData = {});

    /// The .metadata.json of a resource for Simple Mod Framework v3, with its @p references: hashes or IOI paths, each
    /// with its flag as in a .meta.json.
    [[nodiscard]] std::string metadataJson(const std::string& ioiPath, const std::string& resourceType,
        const std::vector<std::pair<std::string, std::string>>& references = {});

    /// The rotation of a QuickEntity SMatrix43 for a rotation matrix whose columns are the X, Y and Z axes, in
    /// degrees, as the ZHMModSDK Editor's QN export gives it.
    [[nodiscard]] std::array<float, 3> qnRotation(const glm::mat3& rotation);

    /// The rotation matrix of a quaternion of the scene; the identity for one that is zero.
    [[nodiscard]] glm::mat3 rotationMatrix(const Json::Rotation& rotation);
} // namespace GlacierBrick
