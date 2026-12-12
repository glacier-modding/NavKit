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

    /// Extracts what Glacier2Glb.py needs of @p terrains to @p folder: for an ALOC scene mesh (@p forCollision) those
    /// with collision, in its detail, else all in full detail. Logs what could not be extracted and returns whether
    /// everything was.
    bool extract(const std::vector<Json::Terrain>& terrains, bool forCollision, const std::filesystem::path& folder);
} // namespace TerrainData
