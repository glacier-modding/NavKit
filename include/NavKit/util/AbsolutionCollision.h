#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

/// Hitman: Absolution's collision meshes (ALOC), and the GLBs of them that NavKit builds a scene's mesh from.
///
/// Layout (little endian):
///   uint32    shape kinds: 1 convex meshes, 2 triangle meshes, 4 boxes, spheres and capsules
///   uint32    collision type
///   char[11]  "ID", a uint32 and "PhysX"
///   for each kind the first field has, in that order: its tag ("CVX", "TRI" or "ICP", zero-terminated), a uint32
///   count, and the shapes. A convex or triangle mesh is its uint32 collision layer and the mesh as PhysX 2.8 cooked it
///   ("NXS", 1, then "CVXM" or "MESH"). A box, sphere or capsule is its tag ("BOX", "SPH" or "CAP", zero-terminated),
///   its size, its uint32 collision layer, its position and the three axes of its space.
namespace AbsolutionCollision {
    /// The game's collision layers of what people walk up and down stairs on: the slopes that stand in for the steps of
    /// 47 and of the other characters, and the stairs that have none.
    inline const std::set<uint32_t> STAIRS_LAYERS = {3, 12, 13};
    /// Only stops shots. The game's navmeshes ignore it.
    inline constexpr uint32_t SHOT_ONLY_LAYER = 4;

    struct Shape {
        uint32_t layer = 0;
        /// x, y and z of each vertex, in the game's coordinates (Z up).
        std::vector<float> positions;
        /// Three vertex indices per triangle.
        std::vector<uint32_t> indices;
    };

    /// The shapes of an ALOC resource's data as triangles. Spheres and capsules become the boxes around them. Throws
    /// std::runtime_error when the data is not an ALOC or ends early.
    std::vector<Shape> parse(const std::vector<uint8_t>& data);

    /// The result of extracting a scene's ALOCs.
    struct ExtractResult {
        size_t written = 0;
        /// The ALOCs no header library of the install lists, or that could not be read.
        std::vector<std::string> missing;
    };

    /// Writes "<alocHash>.glb" to @p outputFolder for each ALOC, read from the Absolution install, with its stairs in
    /// the material STAIRS_MATERIAL_NAME and the rest in COLLISION_MATERIAL_NAME. Leaves out the shapes that only stop
    /// shots. Throws std::runtime_error when the folder is not an Absolution install.
    ExtractResult extract(const std::filesystem::path& absolutionFolder, const std::set<std::string>& alocHashes,
        const std::filesystem::path& outputFolder);
} // namespace AbsolutionCollision
