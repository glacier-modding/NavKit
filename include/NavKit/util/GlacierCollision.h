#pragma once

#include <cstdint>
#include <vector>

/// The collision meshes (ALOC) of HITMAN 3 and 007 First Light, as triangles. Hitman: Absolution's are laid out
/// otherwise: see AbsolutionCollision.
///
/// Layout (little endian):
///   uint32    shape kinds: 1 convex meshes, 2 triangle meshes, 4 boxes, spheres and capsules; 144 what shatters
///   uint32    collision type
///   char[11]  "ID", a uint32 and "PhysX"
///   for each kind the first field has, in that order: its tag ("CVX", "TRI" or "ICP", zero-terminated), a uint32 count,
///   and the shapes. The convex and triangle meshes are as PhysX 3 or 4 cooked them, so they are read to their end to
///   find the next. What shatters has a list of pieces instead, each with an "ICP" and a "CVX" block.
namespace GlacierCollision {
    constexpr uint32_t COLLISION_TYPE_RIGID_BODY = 2;

    struct Shape {
        uint32_t layer = 0;
        /// x, y and z of each vertex, in the game's coordinates (Z up).
        std::vector<float> positions;
        /// Three vertex indices per triangle, counterclockwise from outside.
        std::vector<uint32_t> indices;
    };

    struct Collision {
        uint32_t type = 0;
        std::vector<Shape> shapes;
    };

    /// Throws std::runtime_error when the data is not an ALOC, ends early or has shapes that NavKit can't read. An
    /// ALOC without shapes is no error.
    Collision parse(const std::vector<uint8_t>& data);
} // namespace GlacierCollision
