#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// Works out where a level's entities are from its entity templates (TEMP and TBLU), without the game running, as
/// NavKitSDKMod reads them from the game when it is. A level's template has the templates of what is in it, down to
/// the classes (CPPT) that the game implements; this instantiates them all, gives each entity the property values that
/// win, and multiplies the transforms of its parents.
///
/// It reads the templates of Hitman: Absolution, which are 32-bit, and of HITMAN 3 and 007 First Light, which are
/// 64-bit and can override and delete entities of the bricks they are made of.
namespace TemplateResolver {
    struct Resource {
        std::string type; // such as "TEMP"
        std::vector<uint8_t> data;
        std::vector<uint64_t> references;
    };

    /// Reads a resource by its hash, or by its runtime resource ID in Hitman: Absolution, from several threads at once.
    /// Null when the game's files don't have it. The data of types other than TEMP, TBLU, CPPT and CBLU is not needed.
    using ReadResource = std::function<std::shared_ptr<const Resource>(uint64_t)>;

    enum class Format {
        Absolution, // 32-bit, with pointers relative to where they are
        Hitman3, // 64-bit, with pointers from the start of the data
        FirstLight, // as Hitman3, with longer references and the path of each template
    };

    struct Vector {
        float x = 0, y = 0, z = 0;
    };

    /// An entity's axes, each as long as its scale, and its position.
    using Transform = std::array<Vector, 4>;

    /// An entity as NavKitSDKMod names it: the outermost that it is the root of.
    struct Entity {
        std::string id;
        std::string name;
        Transform transform{};
    };

    struct Mesh : Entity {
        uint64_t prim = 0;
        uint64_t collision = 0; // an ALOC, or 0
        std::string roomId; // empty when it is in none
        std::string roomName;
        bool isVisible = true;
    };

    struct Box : Entity {
        int type = 0; // EPathFinderBoxType
        Vector size;
    };

    struct Room : Entity {
        Vector extentMin;
        Vector extentMax;
        bool isOutside = false;
    };

    /// A box that a room has, or that it hasn't, apart from its extents.
    struct RoomVolume : Entity {
        std::string roomId;
        bool isInclude = true;
        Vector size;
    };

    struct Gate : Entity {
        struct Side {
            std::string roomId; // empty when it has none
            float fadeAngleMin = 0;
            float fadeAngleMax = 30;
            float fadeLength = 1;
            float fadeStart = 0;
        };

        Vector size;
        Side left;
        Side right;
        bool disablesCulling = false;
    };

    struct Light : Entity {
        int type = 2; // ILightEntity.ELightType, an omni light
        Vector color{1, 1, 1};
        float power = 1;
        float farAttenuationEnd = 0;
        float angleStart = 0; // half of a spot's angle, in radians, where it starts to fade
        float angleEnd = 0; // and where it ends
        float aspect = 1;
        float capsuleHeight = 1;
        Vector boxSize;
        bool isVisible = true;
        bool castsShadows = true;
        /// Whether it is only for global illumination, cutscenes, smoke or fog.
        bool isSpecial = false;
    };

    struct Level {
        std::vector<Mesh> meshes;
        std::vector<Box> pathfindingBoxes;
        std::vector<Room> rooms;
        std::vector<RoomVolume> roomVolumes;
        std::vector<Gate> gates;
        std::vector<Light> lights;
        size_t templates = 0;
        size_t entities = 0;
        size_t overrides = 0;
        size_t deletedEntities = 0;
        /// References that the game's files have no entity for. Not zero when something was read wrong, or a brick is
        /// of another version of the game.
        size_t unresolved = 0;
    };

    /// Everything in the level of the template @p root. Throws std::runtime_error when it can't be read.
    Level resolve(uint64_t root, Format format, const ReadResource& read);
} // namespace TemplateResolver
