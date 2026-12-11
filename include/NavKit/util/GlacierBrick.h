#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "../model/Json.h"

/// A HITMAN 3 or 007 First Light scene as a Glacier brick: a QuickEntity .entity.json of subType "brick", such as
/// Simple Mod Framework builds, laid out in the folders of the Custom Scenes empty scenario brick.
namespace GlacierBrick {
    /// The games a brick can be for, as Scene game IDs.
    inline constexpr const char* GAME_HM3 = "HM3";
    inline constexpr const char* GAME_KNT = "KNT";

    /// What of a NavKit scene goes in the brick.
    struct Scene {
        std::vector<Json::Mesh> meshes;
        std::vector<Json::Room> rooms;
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
        /// Where 47 starts in a HITMAN 3 brick. Without it, 47 starts at the first PF seed point, which the navmesh
        /// grows from, so it is somewhere he can walk.
        std::optional<Json::PfSeedPoint> heroStart;
        /// The game the brick is for: GAME_HM3 or GAME_KNT. First Light's factories and resources are named by their
        /// hashes, as QuickEntity hashes IOI paths as HITMAN 3 does, and it has no reasoning grid, voxel spaces or
        /// crowd template that NavKit knows, so those are left out of its bricks.
        std::string game = GAME_HM3;
    };

    /// The resources that the brick's entities use, as IOI paths or hashes; empty for one there is none of.
    struct Resources {
        std::string navp;
        std::string airg;
        std::vector<std::string> crowdMaps; // CRMD of each of Scene::crowds
        std::vector<std::string> voxelData; // VOXL of each of Scene::voxelSpaces
        std::vector<std::string> scatterData; // SCDA of each of Scene::scatters
    };

    struct Result {
        std::string json;
        /// The scene that loads the brick, a QuickEntity .entity.json of subType "scene" at scenePath(name); empty
        /// for a First Light brick, which has no game essentials NavKit knows to start a scene with.
        std::string sceneJson;
        size_t entityCount = 0;
        size_t meshCount = 0;
        std::vector<std::string> warnings;
    };

    /// The brick of @p scene, named @p name, whose entities use @p resources.
    [[nodiscard]] Result build(const Scene& scene, const Resources& resources, const std::string& name);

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

    /// The .metadata.json of a resource without references, for Simple Mod Framework v3.
    [[nodiscard]] std::string metadataJson(const std::string& ioiPath, const std::string& resourceType);

    /// The rotation of a QuickEntity SMatrix43 for a rotation matrix whose columns are the X, Y and Z axes, in
    /// degrees, as the ZHMModSDK Editor's QN export gives it.
    [[nodiscard]] std::array<float, 3> qnRotation(const glm::mat3& rotation);

    /// The rotation matrix of a quaternion of the scene; the identity for one that is zero.
    [[nodiscard]] glm::mat3 rotationMatrix(const Json::Rotation& rotation);
} // namespace GlacierBrick
