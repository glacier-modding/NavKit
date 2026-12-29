#pragma once

#include <cstdint>
#include <vector>

/// The meshes of HITMAN 3's and 007 First Light's render primitives (PRIM), for the
/// scene meshes that NavKit builds itself. Hitman: Absolution's are laid out otherwise: see AbsolutionPrim.
namespace GlacierPrim {
    struct SubMesh {
        /// Which levels of detail the mesh is drawn at: bit 0 is the most detailed.
        uint8_t lodMask = 0;
        /// Which of the PRIM's references is its material.
        uint16_t materialId = 0;
        /// x, y and z of each vertex, in the game's coordinates (Z up).
        std::vector<float> positions;
        /// x, y and z of each vertex's normal.
        std::vector<float> normals;
        /// u and v of each vertex, of the first channel.
        std::vector<float> uvs;
        /// Three vertex indices per triangle.
        std::vector<uint32_t> indices;
    };

    /// Leaves out the cages that cloth is simulated with, which the game doesn't draw. Throws std::runtime_error when the
    /// data is not a PRIM or ends early.
    std::vector<SubMesh> parse(const std::vector<uint8_t>& data);
} // namespace GlacierPrim
