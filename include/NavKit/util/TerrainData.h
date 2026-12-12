#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace Json {
    class Terrain;
}

/// The resources of 007 First Light's terrains. A terrain's TDAT lists the TDPKs with its heights; Glacier2Glb.py makes
/// the mesh of them.
namespace TerrainData {
    /// The folder, in the output folder, of the TDATs and TDPKs.
    constexpr const char* FOLDER_NAME = "terrain";

    /// The TDPK hashes of the nodes of each chunk that a TDAT lists. Throws std::runtime_error when it is malformed.
    std::vector<std::vector<std::string>> packages(const std::vector<uint8_t>& tdat);

    /// The TDPKs with the one level of detail of @p chunks whose points are @p wantedDistance metres apart, where those
    /// of the finest are @p pointDistance apart. The finest level when @p wantedDistance is 0.
    std::set<std::string> packagesOfLevel(
        const std::vector<std::vector<std::string>>& chunks, float pointDistance, float wantedDistance);

    /// The node of a chunk's quadtree that a TDPK has, and which of the material's layers its points show: the index
    /// and weight of four to a point, row by row (y, then x).
    struct LayerNode {
        uint32_t chunk = 0;
        uint32_t index = 0;
        std::vector<uint8_t> layers;
        std::vector<uint8_t> weights;
    };
    /// The squares to a side of a node, which has one more point.
    constexpr size_t NODE_QUADS = 128;

    /// The nodes that a TDPK has. Throws std::runtime_error when it is malformed.
    std::vector<LayerNode> layerNodes(const std::vector<uint8_t>& tdpk);

    /// The layers of a terrain in full detail: @p width by @p height points, pointDistance apart.
    struct LayerGrid {
        size_t width = 0;
        size_t height = 0;
        float pointDistance = 0;
        std::vector<uint8_t> layers; // four to a point
        std::vector<uint8_t> weights;
    };

    /// Reads the layers of @p terrain from the TDAT and TDPKs in @p folder. Parts whose files are missing have no
    /// weights. Throws std::runtime_error when there are none.
    LayerGrid readLayers(const Json::Terrain& terrain, const std::filesystem::path& folder);

    /// Extracts what Glacier2Glb.py needs of @p terrains to @p folder: for an ALOC scene mesh (@p forCollision) those
    /// with collision, in its detail, else all in full detail. Logs what could not be extracted and returns whether
    /// everything was.
    bool extract(const std::vector<Json::Terrain>& terrains, bool forCollision, const std::filesystem::path& folder);
} // namespace TerrainData
