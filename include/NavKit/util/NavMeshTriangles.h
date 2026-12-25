#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <glm/glm.hpp>

namespace NavPower {
    class NavMesh;
} // namespace NavPower

/// The Navp's areas as triangles, for GfxMap.py, which reads them with numpy alone.
///
/// Layout (little endian):
///   char[4]   "NKTR"
///   uint32    version (1)
///   uint32    triangle count T
///   float     triangles[T][3][3]: game world X, Y, Z of each corner
///   uint8     stairs[T]: 1 when the triangle's area is a Steps area
///
/// Each area is fanned from its first edge's position, so an area of n edges gives n - 2 triangles.
namespace NavMeshTriangles {
    constexpr char magic[4] = {'N', 'K', 'T', 'R'};
    constexpr uint32_t version = 1;

    struct Triangle {
        std::array<glm::vec3, 3> corners;
        bool isStairs = false;
    };

    [[nodiscard]] std::vector<Triangle> of(NavPower::NavMesh& navMesh);

    /// Writes the nav mesh's triangles to path. Throws std::runtime_error when the file cannot be written.
    void write(NavPower::NavMesh& navMesh, const std::filesystem::path& path);
} // namespace NavMeshTriangles
