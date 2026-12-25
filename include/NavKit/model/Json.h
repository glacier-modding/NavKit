#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <vector>
#include <string_view>
#include "../../../extern/simdjson/simdjson.h"

enum class ECrowdFlowCandidates : int32_t;
enum class TeleportActionType : int32_t;

namespace Json {
    template <typename t> struct SimdJsonTypeMap;

    template <> struct SimdJsonTypeMap<float> {
        using type = double;
    };

    template <> struct SimdJsonTypeMap<double> {
        using type = double;
    };

    template <> struct SimdJsonTypeMap<int> {
        using type = int64_t;
    };

    template <> struct SimdJsonTypeMap<bool> {
        using type = bool;
    };

    template <> struct SimdJsonTypeMap<std::string> {
        using type = std::string_view;
    };

    std::string toString(double val);

    std::string toString(int64_t val);

    std::string toString(bool val);

    std::string toString(std::string_view val);

    struct Escaped {
        std::string_view value;
    };

    inline Escaped escaped(std::string_view value) {
        return {value};
    }

    std::ostream& operator<<(std::ostream& f, const Escaped& escaped);

    struct JsonValueProxy {
        simdjson::ondemand::object json;
        std::string field;

        template <typename t, typename = typename SimdJsonTypeMap<t>::type> operator t();
    };

    JsonValueProxy getValue(simdjson::ondemand::object json, const std::string& field);

    class Vec3 {
    public:
        Vec3() : x(0), y(0), z(0) {}

        Vec3(const float x, const float y, const float z) : x(x), y(y), z(z) {}

        float x;
        float y;
        float z;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f, const std::string& propertyName = "position") const;
    };

    class Rotation {
    public:
        Rotation() : x(0), y(0), z(0), w(0) {}

        Rotation(float x, float y, float z, float w) : x(x), y(y), z(z), w(w) {}

        float x;
        float y;
        float z;
        float w;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class PfBoxType {
    public:
        PfBoxType() : type(""), data("") {}

        std::string type{};
        std::string data{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Vec3Wrapped {
    public:
        Vec3Wrapped() {}

        Vec3Wrapped(const std::string& type, const Vec3 data) : type(type), data(data) {}

        std::string type{};
        Vec3 data{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f, std::string propertyName = "scale") const;
    };

    class Entity {
    public:
        Entity() {}

        std::string id;
        std::string name;
        Vec3 position;
        Rotation rotation;
        PfBoxType type;
        Vec3Wrapped scale;
        /// The ERegionMask that a region box of Hitman: Absolution gives the navmesh in it, or 0 for other entities.
        uint32_t regionMask = 0;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;

        void writeJsonFields(std::ostream& f) const;
    };

    class HashesAndEntity {
    public:
        HashesAndEntity() = default;

        std::string alocHash;
        std::string primHash;
        std::string roomName;
        std::string roomFolderName;
        Entity entity;

        void readJson(simdjson::ondemand::object json);
    };

    class Mesh {
    public:
        Mesh() = default;

        std::string alocHash;
        std::string primHash;
        std::string roomName;
        std::string roomFolderName;
        // A water surface, as the Editor SDK mod flags it ("isWater"). Water is kept out of the navmesh and drawn
        // as water on the map GFX.
        bool isWater = false;
        // Whether the mesh has collision, as NavKitSDKMod says of each mesh of Hitman: Absolution ("hasCollision"),
        // which does not name their ALOCs. A scene that doesn't say was extracted with those that have collision only.
        // In the other games a mesh has collision when it has an ALOC.
        bool hasCollision = true;
        // Whether the game draws the mesh, as NavKitSDKMod says of Hitman: Absolution's ("visible").
        bool isVisible = true;
        // Whether someone in Hitman: Absolution's scene has it on them or in hand, such as a holstered gun ("carried").
        bool isCarried = false;
        // The Usable of Hitman: Absolution's scene that the mesh is a part of, by its treeIndex, or -1 ("usable").
        int64_t usable = -1;
        // For a part of a door that moves with it: 1 or 2, the leaf it is of ("leaf").
        int leaf = 0;
        // The TEMP and TBLU that the mesh's entity is made from, which a Glacier brick names as its factory and
        // blueprint. Scenes extracted with NavKitSDKMod before v1.4.0 don't have them.
        std::string factory;
        std::string blueprint;
        Entity entity;
        std::string name;
        Vec3 pos{};
        Vec3Wrapped scale{};
        Rotation rotation{};

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class Meshes {
    public:
        Meshes() = default;

        Meshes(simdjson::ondemand::array meshesJson);

        std::vector<Mesh> meshes{};
    };

    class PfBox {
    public:
        PfBox() = default;

        PfBox(const std::string& id, const std::string& name, const Vec3 pos, const Vec3 scale, const Rotation rotation,
            const PfBoxType& type, const uint32_t regionMask = 0) :
            id(id), name(name), pos(pos), scale(scale), rotation(rotation), type(type), regionMask(regionMask) {}

        std::string id{};
        std::string name{};
        Vec3 pos{};
        Vec3 scale{};
        Rotation rotation{};
        PfBoxType type{};
        /// As Entity::regionMask.
        uint32_t regionMask = 0;

        void writeJson(std::ostream& f) const;
    };

    class PfBoxes {
    public:
        PfBoxes() {}

        static inline const std::string INCLUDE_TYPE = "PFBT_INCLUDE_MESH_COLLISION";
        static inline const std::string EXCLUDE_TYPE = "PFBT_EXCLUDE_MESH_COLLISION";
        static inline const std::string REGION_TYPE = "PFBT_REGION";

        static inline const std::string NO_INCLUDE_BOX_FOUND = "NO_INCLUDE_BOX_FOUND";
        static inline const std::string PLANNER_EXCLUDED_BRIDGE_NAME_PREFIX = "NavKit_PlannerExcludedBridge";

        PfBoxes(simdjson::ondemand::array);

        void readPathfindingBBoxes();

        std::vector<Entity> entities{};
    };

    class Gate {
    public:
        Gate() = default;

        Gate(const std::string& id, const std::string& name, const Vec3 position, Rotation rotation,
            const Vec3 bboxCenter, const Vec3 bboxHalfSize) :
            id(id), name(name), position(position), rotation(rotation), bboxCenter(bboxCenter),
            bboxHalfSize(bboxHalfSize) {}

        std::string id;
        std::string name;
        Vec3 position{};
        Rotation rotation{};
        Vec3 bboxCenter{};
        Vec3 bboxHalfSize{};

        // One side of the gate: its room and how what is seen through the gate fades there. The defaults are what most
        // gates of HITMAN 3's levels have.
        struct Side {
            std::string room; // the room's ID; empty in scenes that NavKitSDKMod v1.5.0 or earlier sent
            float fadeAngleMin = 0.0f;
            float fadeAngleMax = 30.0f;
            float fadeLength = 1.0f;
            float fadeStart = 0.0f;
        };

        Side left; // on the gate's +y side
        Side right;
        bool disableCulling = false;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class Gates {
    public:
        Gates() = default;

        explicit Gates(simdjson::ondemand::array gatesJson);

        std::vector<Gate> gates{};
    };

    class Room {
    public:
        Room() = default;

        Room(const std::string& id, const std::string& name, const Vec3 position, Rotation rotation,
            const Vec3Wrapped& roomExtentMin, const Vec3Wrapped& roomExtentMax) :
            id(id), name(name), position(position), rotation(rotation), roomExtentMin(roomExtentMin),
            roomExtentMax(roomExtentMax) {}

        std::string id;
        std::string name;
        Vec3 position{};
        Rotation rotation{};
        Vec3Wrapped roomExtentMin{};
        Vec3Wrapped roomExtentMax{};
        /// Whether the room is outside, for a game whose scene says so (Hitman: Absolution's). In the others, the names
        /// of the outside rooms do.
        std::optional<bool> isOutside;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class Rooms {
    public:
        Rooms() = default;

        explicit Rooms(simdjson::ondemand::array roomsJson);

        std::vector<Room> rooms{};
    };

    // A box that adds to a room (ZRoomIncludeEntity) or cuts from it (ZRoomExcludeEntity).
    class RoomVolume {
    public:
        std::string id;
        std::string name;
        std::string room; // the room's ID
        bool isInclude = true;
        Vec3 position{}; // of its centre
        Rotation rotation{};
        Vec3 size{};

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class RoomVolumes {
    public:
        RoomVolumes() = default;

        explicit RoomVolumes(simdjson::ondemand::array roomVolumesJson);

        std::vector<RoomVolume> roomVolumes{};
    };

    class AiAreaWorld {
    public:
        AiAreaWorld() = default;

        AiAreaWorld(const std::string& id, const std::string& name, const Rotation rotation) :
            id(id), name(name), rotation(rotation) {}

        std::string id;
        std::string name;
        Rotation rotation{};

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class AiAreaWorlds {
    public:
        AiAreaWorlds() = default;

        explicit AiAreaWorlds(simdjson::ondemand::array aiAreaWorldsJson);

        std::vector<AiAreaWorld> aiAreaWorlds{};
    };

    class ParentData {
    public:
        ParentData() = default;

        ParentData(const std::string& id, const std::string& name, const std::string& source, const std::string& type) :
            id(id), name(name), source(source), type(type) {}

        std::string id;
        std::string name;
        std::string source;
        std::string type;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class Parent {
    public:
        Parent() = default;

        Parent(const std::string& type, const ParentData& data) : type(type), data(data) {}

        std::string type;
        ParentData data{};
        bool hasData = true;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class AiArea {
    public:
        AiArea() = default;

        AiArea(const std::string& id, const std::string& name, const Rotation rotation, Parent parent) :
            id(id), name(name), rotation(rotation), parent(parent) {}

        std::string id;
        std::string name;
        Rotation rotation{};
        std::vector<std::string> logicalParents;
        std::vector<std::string> areaVolumeNames;
        Parent parent{};

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class AiAreas {
    public:
        AiAreas() = default;

        explicit AiAreas(simdjson::ondemand::array aiAreasJson);

        std::vector<AiArea> aiAreas{};
    };

    class Inclusions {
    public:
        Inclusions() = default;

        Inclusions(const std::string& type, const std::vector<std::string>& data) : type(type), data(data) {}

        std::string type;
        std::vector<std::string> data;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class MapSpaceConfig {
    public:
        MapSpaceConfig() = default;

        MapSpaceConfig(const std::string& id, const std::string& name, const Inclusions& inclusions) :
            id(id), name(name), inclusions(inclusions) {}

        std::string id;
        std::string name;
        Inclusions inclusions;

        // The horizontal extent of the inclusions and of the map markers the config force-includes. Scenes extracted
        // before this field existed don't have it.
        struct MapBounds {
            float minX, minY, maxX, maxY;
        };

        std::optional<MapBounds> bounds;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class MapSpaceConfigs {
    public:
        MapSpaceConfigs() = default;

        explicit MapSpaceConfigs(simdjson::ondemand::array mapSpaceConfigsJson);

        std::vector<MapSpaceConfig> mapSpaceConfigs{};
    };

    // A ZUIControlEntity from the scene. Map layers are named "<package>.SLICE_NN" by their m_sClassName.
    class UIControl {
    public:
        UIControl() = default;

        UIControl(const std::string& id, const std::string& name, const std::string& className) :
            id(id), name(name), className(className) {}

        std::string id;
        std::string name;
        std::string className;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class UIControls {
    public:
        UIControls() = default;

        explicit UIControls(simdjson::ondemand::array uiControlsJson);

        std::vector<UIControl> uiControls{};
    };

    class VolumeBoxes {
    public:
        VolumeBoxes() = default;

        explicit VolumeBoxes(simdjson::ondemand::array volumeBoxesJson);

        std::vector<Entity> volumeBoxes{};
    };

    class Radius {
    public:
        Radius() = default;

        Radius(const std::string& type, const float data) : type(type), data(data) {}

        std::string type;
        float data;

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class VolumeSphere {
    public:
        VolumeSphere() = default;

        VolumeSphere(const std::string& id, const std::string& name, const Vec3& position, const Rotation& rotation,
            const Radius& radius) : id(id), name(name), position(position), rotation(rotation), radius(radius) {}

        std::string id;
        std::string name;
        Vec3 position{};
        Rotation rotation{};
        Radius radius{};

        void writeJson(std::ostream& f) const;

        void readJson(simdjson::ondemand::object json);
    };

    class VolumeSpheres {
    public:
        VolumeSpheres() = default;

        explicit VolumeSpheres(simdjson::ondemand::array volumeSpheresJson);

        std::vector<VolumeSphere> volumeSpheres{};
    };

    class PfSeedPoint {
    public:
        PfSeedPoint() = default;

        PfSeedPoint(const std::string& id, const std::string& name, const Vec3 pos, Rotation rotation) :
            id(id), name(name), pos(pos), rotation(rotation) {}

        std::string id;
        std::string name;
        Vec3 pos{};
        Rotation rotation{};

        void writeJson(std::ostream& f) const;
    };

    class PfSeedPoints {
    public:
        PfSeedPoints() {}

        PfSeedPoints(simdjson::ondemand::array pfSeedPoints);

        std::vector<PfSeedPoint> readPfSeedPoints() const;

        std::vector<Entity> entities{};
    };

    class Transform {
    public:
        Vec3 x{1, 0, 0};
        Vec3 y{0, 1, 0};
        Vec3 z{0, 0, 1};
        Vec3 t{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class CrowdEntityIdentity {
    public:
        std::string id;
        std::string name;
        std::string tblu;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class VolumeShape : public CrowdEntityIdentity {
    public:
        Transform transform{};
        std::vector<Vec3> points{};
        float extrusionHeight = 0;
        bool flipSurfaceNormal = false;
        bool closed = true;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class VolumeShapes {
    public:
        VolumeShapes() = default;

        explicit VolumeShapes(simdjson::ondemand::array volumeShapesJson);

        std::vector<VolumeShape> volumeShapes{};
    };

    // A ZScatterMaterialPrimitiveEntity: a mesh that a scatter material scatters.
    class ScatterPrimitive {
    public:
        std::string prim;
        float minSize = 1.0f;
        float maxSize = 1.0f;
        float weight = 1.0f;
        // In degrees: the first, and up to how much is added to it.
        Vec3 baseRotation{};
        Vec3 randomRotation{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // A ZScatterMaterialEntity.
    class ScatterMaterial {
    public:
        float density = 0.0f; // there are density / 2 per metre along each side
        float cutoffDistance = 0.0f;
        float scaleBeginDistance = 0.0f;
        float surfaceAdherence = 0.0f;
        bool bend = false;
        float bendConstraint = 0.0f;
        std::vector<ScatterPrimitive> primitives;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // A ZScatterContainerEntity, which scatters small meshes such as grass over the ground inside its box. Where each
    // one is comes from its SCDA resource.
    class Scatter : public CrowdEntityIdentity {
    public:
        Transform transform{};
        Vec3 halfSize{};
        std::string scatterData; // SCDA hash, empty when it has none
        // The entity whose template the container is in, when it is in one. Scenes extracted before these fields
        // existed don't have them.
        std::string instanceId;
        std::string instanceName;
        unsigned int seed = 0;
        std::vector<ScatterMaterial> materials;
        // A container of the game's own, with an SCDA, that NavKit took over when the scene was extracted: it rebuilds
        // its SCDA from the materials like a NavKit scatter box's, under the SCDA's own hash.
        bool convertedFromScda = false;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Scatters {
    public:
        Scatters() = default;

        explicit Scatters(simdjson::ondemand::array scattersJson);

        std::vector<Scatter> scatters{};
    };

    // A ZVoxelSpaceEntity: a box of air that flying agents such as drones find their way through. The VOXL resource
    // holds the octree of that air.
    class VoxelSpace : public CrowdEntityIdentity {
    public:
        Transform transform{};
        Vec3 globalSize{};
        std::string voxelData; // VOXL hash, empty when it has none
        // From the entity's bake options; scenes extracted before they were exported don't have them.
        std::optional<float> voxelSize;
        std::optional<float> svoCellSizeX;
        std::optional<float> svoCellSizeY;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class VoxelSpaces {
    public:
        VoxelSpaces() = default;

        explicit VoxelSpaces(simdjson::ondemand::array voxelSpacesJson);

        std::vector<VoxelSpace> voxelSpaces{};
    };

    // A ZLightEntity. NavKitSDKMod sends each light with all its properties; NavKit keeps the ones it draws the scene
    // with in "Rendered" view and that the .blend export makes Blender lights of. A light shines along its -z axis.
    class Light : public CrowdEntityIdentity {
    public:
        Transform transform{};
        std::string lightType = "LT_OMNI"; // ILightEntity.ELightType: LT_DIRECTIONAL, LT_OMNI, LT_SPOT, ...
        Vec3 color{1, 1, 1}; // m_diffuseColor
        float power = 1.0f; // m_fDiffusePower
        float range = 0.0f; // m_vFarAttenuation's far end, in metres; 0 when it has none
        // A spot's full angles in degrees, from m_vAngularAttenuation's half angles in radians; 0 when it has none.
        float coneAngle = 0.0f;
        float coneInnerAngle = 0.0f;
        // m_vBoxSize: the box, centred on the light, outside which a directional light lights nothing.
        Vec3 boxSize{};
        bool visible = true; // m_bVisible
        float aspect = 1.0f; // m_fAspectXByY
        float capsuleHeight = 1.0f; // m_fCapsuleHeight
        bool castsShadows = true; // m_bCastShadows
        // Whether it is only for global illumination, cutscenes, smoke or fog, rather than lighting surfaces.
        bool special = false;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Lights {
    public:
        Lights() = default;

        explicit Lights(simdjson::ondemand::array lightsJson);

        std::vector<Light> lights{};
    };

    // A mesh an actor wears or carries, such as its body, head or a weapon, where it is now.
    class ActorMesh {
    public:
        std::string primHash;
        std::string name;
        // The materials in the order of the PRIM's, when the actor's outfit changes some of them. Otherwise empty.
        std::vector<std::string> matiHashes{};
        Transform transform{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // An NPC of HITMAN 3 where it stands now, with its outfit and the meshes it is drawn with, in the pose they are
    // modelled in: a camera sequence is framed on them. One of Hitman: Absolution's has no outfit, and its meshes,
    // which have its ID, are among the scene's.
    class Actor : public CrowdEntityIdentity {
    public:
        Transform transform{};
        std::string actorName; // m_sActorName, such as "Robert Knox"
        std::string outfit; // m_OutfitRepositoryID
        int charset = 0; // m_nOutfitCharset
        int variation = 0; // m_nOutfitVariation
        bool alive = true;
        bool isGuard = false; // of Hitman: Absolution, whose "actorType" is 1
        bool isTarget = false; // of Hitman: Absolution, whom the mission is to kill
        std::vector<ActorMesh> meshes{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Actors {
    public:
        Actors() = default;

        explicit Actors(simdjson::ondemand::array actorsJson);

        std::vector<Actor> actors{};
    };

    // A way out of Hitman: Absolution's mission. It is at the foot of a door or whatever 47 leaves by, and he stands on
    // its +x side.
    class Exit : public CrowdEntityIdentity {
    public:
        Transform transform{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Exits {
    public:
        Exits() = default;

        explicit Exits(simdjson::ondemand::array exitsJson);

        std::vector<Exit> exits{};
    };

    // What 47 can use in Hitman: Absolution's scene besides items: a closet he can hide in, a container for bodies, or
    // a door. The meshes it is made of name it by its treeIndex, its place in the scene's entity tree.
    class Usable : public CrowdEntityIdentity {
    public:
        enum class Type { Closet, BodyContainer, Door };

        Transform transform{};
        int64_t treeIndex = -1;
        Type type = Type::BodyContainer;
        std::optional<Vec3> lid; // the hinge of a container's lid or a closet's door, which is on its front or back
        std::vector<Vec3> leaves; // the hinges of a door's one or two leaves
        float angle = 90.0f; // how far a door opens, in degrees
        int openDirection = 0; // IHM5Door.EOpenDir
        int initialState = 0; // IHM5Door.EInitialState, 0 for a closed door

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Usables {
    public:
        Usables() = default;

        explicit Usables(simdjson::ondemand::array usablesJson);

        std::vector<Usable> usables{};
    };

    // What a person of Hitman: Absolution's does at its waypoints, one after the other and over again
    // (ZWaypointBehavior).
    class Behavior {
    public:
        struct Waypoint {
            std::string name; // such as Act_MR_Stand_Smoke01
            Transform transform{};
            float delay = 0.0f; // the seconds they stay there, or -1 for ever
            bool alignRotation = true;
            std::vector<std::string> networks; // of the act they do there, as runtime resource IDs of MRTNs
        };

        std::string id;
        std::string name;
        std::string actor; // the ID of the person
        bool isInitial = false;
        std::vector<std::string> conditions; // the names of what has to be so for them to do it
        std::vector<Waypoint> waypoints;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // The animations that people of Hitman: Absolution's play together (ZSequenceEntity).
    class Sequence {
    public:
        struct Clip {
            std::string animation; // the runtime resource ID of a MJBA
            float start = 0.0f;
            float duration = 0.0f;
        };

        struct Part {
            std::string actor; // the ID of the person
            std::vector<Clip> clips;
        };

        std::string id;
        std::string name;
        int loopCount = 1; // -1 for ever
        std::vector<Part> actors;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // An entity of Hitman: Absolution's that says how the scene is lit or drawn, such as its global light or its post
    // filter, by its properties. A number, flag or enum is one value, a vector two or three, and a color three.
    class RenderSettings {
    public:
        // A piece of a curve, from its x: x, y there, and the factors of a polynomial of the fifth degree, highest
        // first, over the way to the next piece.
        using CurvePiece = std::array<float, 8>;
        using Curves = std::map<std::string, std::vector<CurvePiece>>;

        std::string id;
        std::string name;
        std::map<std::string, std::vector<float>> properties;
        // The color correction of a post filter near the camera and far from it, by name, such as m_RedOfGreen.
        Curves nearCurves;
        Curves farCurves;

        [[nodiscard]] std::optional<std::vector<float>> property(const std::string& propertyName) const;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // Where Hitman: Absolution has fog.
    class FogBox {
    public:
        std::string id;
        std::string name;
        Transform transform{};
        Vec3 size{};
        Vec3 fadePositive{};
        Vec3 fadeNegative{};
        bool isNegative = false;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    // A ZTerrainEntity of 007 First Light: a landscape that is no mesh but a grid of heights, centred on the entity.
    class Terrain : public CrowdEntityIdentity {
    public:
        Transform transform{};
        std::string terrainData; // TDAT hash, empty when it has none
        unsigned int chunksX = 1;
        unsigned int chunksY = 1;
        // Metres between the terrain's points, as drawn and for collision; 0 when unknown.
        float pointDistance = 0.0f;
        float collisionPointDistance = 0.0f;
        bool hasCollision = false;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Terrains {
    public:
        Terrains() = default;

        explicit Terrains(simdjson::ondemand::array terrainsJson);

        std::vector<Terrain> terrains{};
    };

    /// The name of @p action, as the games and the scene have it.
    [[nodiscard]] const char* teleportActionName(TeleportActionType action);

    class CrowdTeleport : public CrowdEntityIdentity {
    public:
        std::optional<Entity> exitZone{};
        std::optional<Entity> enterZone{};
        TeleportActionType exitActionAmbient{};
        TeleportActionType exitActionScared{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class CrowdGroupBox : public Entity {
    public:
        int groupSize = 0;
        std::vector<size_t> exclusionBoxIndices{};
        std::vector<size_t> exclusionShapeIndices{};
        std::vector<size_t> seedPointIndices{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class CrowdSplineFlow : public CrowdEntityIdentity {
    public:
        Transform transform{};
        float flowWidth = 0;
        float lengthTessellation = 0;
        float widthTessellation = 0;
        float extrusionHeight = 0;
        bool closed = false;
        std::vector<Vec3> points{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    /// One of the characters that a Hitman: Absolution crowd is made of.
    class CrowdActorTemplate : public CrowdEntityIdentity {
    public:
        bool isMale = false;

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Crowd : public CrowdEntityIdentity {
    public:
        Transform transform{};
        Vec3 globalSize{};
        float cellSize = 0.45f;
        float navMeshShrink = 0;
        float generatorOffset = 0.25f;
        bool smoothenExitFlows = true;
        ECrowdFlowCandidates flowCandidates{};
        std::vector<size_t> exclusionBoxIndices{};
        std::vector<size_t> inclusionBoxIndices{};
        std::vector<size_t> panicOnlyBoxIndices{};
        std::vector<size_t> flowBoxIndices{};
        std::vector<size_t> flowBoxTwoWayIndices{};
        std::vector<size_t> exclusionSphereIndices{};
        std::vector<size_t> exclusionShapeIndices{};
        std::vector<size_t> inclusionShapeIndices{};
        std::vector<size_t> panicOnlyShapeIndices{};
        std::vector<CrowdTeleport> teleports{};
        std::vector<CrowdGroupBox> groupBoxes{};
        std::vector<CrowdSplineFlow> splineFlows{};
        // What only Hitman: Absolution's crowds have: how many people are in it, the part of them who stand still, and
        // its characters. The people of a HITMAN 3 crowd are only those of its groups.
        std::optional<int> crowdSize{};
        float idleRate = 0;
        std::vector<CrowdActorTemplate> actorTemplates{};

        void readJson(simdjson::ondemand::object json);

        void writeJson(std::ostream& f) const;
    };

    class Crowds {
    public:
        Crowds() = default;

        explicit Crowds(simdjson::ondemand::array crowdsJson);

        std::vector<Crowd> crowds{};
    };

    class Mati {
    public:
        Mati() = default;

        void readJsonFromMatiFile(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

        void readJsonFromScene(simdjson::ondemand::object jsonDocument);

        void writeJson(std::ostream& f) const;

        std::string hash;
        std::string diffuse;
        std::string normal;
        std::string specular;
        // The color an outfit tints the diffuse texture with, in sRGB. Empty when it has none.
        std::vector<float> color;
    };

    class Matis {
    public:
        Matis() {}

        Matis(simdjson::ondemand::array matisJson);

        std::vector<Mati> matis{};
    };

    class PrimMati {
    public:
        PrimMati() {}

        std::string primHash;
        std::vector<std::string> matiHashes{};

        void readJson(simdjson::ondemand::object jsonDocument);

        void writeJson(std::ostream& f) const;
    };

    class PrimMatis {
    public:
        PrimMatis() {}

        PrimMatis(simdjson::ondemand::array primMatisJson);

        std::vector<PrimMati> primMatis{};
    };
} // namespace Json
