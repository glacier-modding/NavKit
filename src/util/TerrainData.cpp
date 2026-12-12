#include "../../include/NavKit/util/TerrainData.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Rpkg.h"

namespace {
    // A BIN1's pointers count from the end of its header.
    constexpr size_t HEADER_SIZE = 16;
    constexpr size_t ARRAY_SIZE = 24; // a TArray: its start, its end and the end of its memory
    constexpr size_t RESOURCE_ID_SIZE = 8;

    template <typename T> T readAt(const std::vector<uint8_t>& data, const size_t offset) {
        if (offset > data.size() || data.size() - offset < sizeof(T)) {
            throw std::runtime_error("the TDAT ends too early");
        }
        T value;
        std::memcpy(&value, data.data() + offset, sizeof(T));
        return value;
    }

    struct Range {
        size_t start;
        size_t end;
    };

    Range arrayAt(const std::vector<uint8_t>& data, const size_t offset, const size_t elementSize) {
        const auto start = readAt<uint64_t>(data, offset);
        const auto end = readAt<uint64_t>(data, offset + sizeof(uint64_t));
        if (start > end || end > data.size() - HEADER_SIZE || (end - start) % elementSize != 0) {
            throw std::runtime_error("the TDAT has an invalid array");
        }
        return {HEADER_SIZE + static_cast<size_t>(start), HEADER_SIZE + static_cast<size_t>(end)};
    }
} // namespace

std::vector<std::vector<std::string>> TerrainData::packages(const std::vector<uint8_t>& tdat) {
    if (tdat.size() < HEADER_SIZE || std::memcmp(tdat.data(), "BIN1", 4) != 0) {
        throw std::runtime_error("the TDAT is no BIN1 file");
    }
    std::vector<std::vector<std::string>> chunks;
    const Range chunkArrays = arrayAt(tdat, HEADER_SIZE, ARRAY_SIZE);
    for (size_t chunk = chunkArrays.start; chunk < chunkArrays.end; chunk += ARRAY_SIZE) {
        std::vector<std::string>& nodes = chunks.emplace_back();
        const Range ids = arrayAt(tdat, chunk, RESOURCE_ID_SIZE);
        for (size_t id = ids.start; id < ids.end; id += RESOURCE_ID_SIZE) {
            char hash[17];
            std::snprintf(hash, sizeof(hash), "%08X%08X", readAt<uint32_t>(tdat, id), readAt<uint32_t>(tdat, id + 4));
            nodes.emplace_back(hash);
        }
    }
    return chunks;
}

std::set<std::string> TerrainData::packagesOfLevel(
    const std::vector<std::vector<std::string>>& chunks, const float pointDistance, const float wantedDistance) {
    std::set<std::string> hashes;
    for (const std::vector<std::string>& nodes : chunks) {
        // A chunk's nodes are a quadtree, level by level: 1, 4, 16...
        size_t first = 0;
        size_t count = 1;
        while (first + count + count * 4 <= nodes.size()) {
            first += count;
            count *= 4;
        }
        for (float distance = pointDistance; count > 1 && distance < wantedDistance; distance *= 2) {
            count /= 4;
            first -= count;
        }
        for (size_t node = first; node < first + count && node < nodes.size(); ++node) {
            hashes.insert(nodes[node]);
        }
    }
    return hashes;
}

bool TerrainData::extract(
    const std::vector<Json::Terrain>& terrains, const bool forCollision, const std::filesystem::path& folder) {
    bool extractedAll = true;
    for (const Json::Terrain& terrain : terrains) {
        if (terrain.terrainData.empty() || (forCollision && !terrain.hasCollision)) {
            continue;
        }
        Logger::log(NK_INFO, "Extracting terrain %s from Rpkg files.", terrain.name.c_str());
        try {
            std::filesystem::create_directories(folder);
            if (Rpkg::extractResourcesFromRpkgs({terrain.terrainData}, "TDAT", folder) != 0) {
                throw std::runtime_error("its TDAT could not be extracted");
            }
            std::ifstream file(folder / (terrain.terrainData + ".TDAT"), std::ios::binary);
            if (!file) {
                throw std::runtime_error("its TDAT " + terrain.terrainData + " is not in the game's files");
            }
            const std::vector<uint8_t> tdat{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            const std::set<std::string> hashes = packagesOfLevel(
                packages(tdat), terrain.pointDistance, forCollision ? terrain.collisionPointDistance : 0.0f);
            if (Rpkg::extractResourcesFromRpkgs({hashes.begin(), hashes.end()}, "TDPK", folder) != 0) {
                throw std::runtime_error("its TDPKs could not be extracted");
            }
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Could not extract terrain %s, so it will be missing from the scene mesh: %s.",
                terrain.name.c_str(), error.what());
            extractedAll = false;
        }
    }
    return extractedAll;
}
