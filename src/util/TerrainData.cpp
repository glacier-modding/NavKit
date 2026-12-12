#include "../../include/NavKit/util/TerrainData.h"

#include <algorithm>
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

std::vector<TerrainData::LayerNode> TerrainData::layerNodes(const std::vector<uint8_t>& tdpk) {
    if (tdpk.size() < HEADER_SIZE || std::memcmp(tdpk.data(), "BIN1", 4) != 0) {
        throw std::runtime_error("the TDPK is no BIN1 file");
    }
    // STerrainNodeData
    constexpr size_t nodeSize = 0xA8;
    constexpr size_t layersField = 0x60;
    constexpr size_t weightsField = 0x78;
    constexpr size_t layersSize = (NODE_QUADS + 1) * (NODE_QUADS + 1) * 4;
    const auto bytes = [&](const size_t field) {
        const Range range = arrayAt(tdpk, field, 1);
        return std::vector<uint8_t>(tdpk.begin() + static_cast<std::ptrdiff_t>(range.start),
            tdpk.begin() + static_cast<std::ptrdiff_t>(range.end));
    };
    std::vector<LayerNode> nodes;
    const Range range = arrayAt(tdpk, HEADER_SIZE, nodeSize);
    for (size_t node = range.start; node < range.end; node += nodeSize) {
        LayerNode read{readAt<uint32_t>(tdpk, node), readAt<uint32_t>(tdpk, node + 4), bytes(node + layersField),
            bytes(node + weightsField)};
        if (read.layers.size() == layersSize && read.weights.size() == layersSize) {
            nodes.push_back(std::move(read));
        }
    }
    return nodes;
}

TerrainData::LayerGrid TerrainData::readLayers(const Json::Terrain& terrain, const std::filesystem::path& folder) {
    const auto readFile = [&](const std::string& name) {
        std::ifstream file(folder / name, std::ios::binary);
        return std::vector<uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    };
    const std::vector<std::vector<std::string>> chunks = packages(readFile(terrain.terrainData + ".TDAT"));
    const auto chunksX = static_cast<size_t>(terrain.chunksX);
    const auto chunksY = static_cast<size_t>(terrain.chunksY);
    if (chunks.empty() || chunks.size() != chunksX * chunksY) {
        throw std::runtime_error("the TDAT does not have the terrain's chunks");
    }
    size_t firstNode = 0;
    size_t side = 1;
    while (firstNode + side * side + side * side * 4 <= chunks.front().size()) {
        firstNode += side * side;
        side *= 2;
    }
    LayerGrid grid;
    grid.width = chunksX * side * NODE_QUADS + 1;
    grid.height = chunksY * side * NODE_QUADS + 1;
    grid.pointDistance = terrain.pointDistance;
    grid.layers.resize(grid.width * grid.height * 4);
    grid.weights.resize(grid.layers.size());
    bool found = false;
    for (const std::string& package : packagesOfLevel(chunks, terrain.pointDistance, 0)) {
        const std::vector<uint8_t> tdpk = readFile(package + ".TDPK");
        if (tdpk.empty()) {
            continue;
        }
        for (const LayerNode& node : layerNodes(tdpk)) {
            if (node.chunk >= chunks.size() || node.index < firstNode || node.index >= firstNode + side * side) {
                continue;
            }
            const size_t inLevel = node.index - firstNode;
            const size_t row = (node.chunk / chunksX * side + inLevel / side) * NODE_QUADS;
            const size_t column = (node.chunk % chunksX * side + inLevel % side) * NODE_QUADS;
            constexpr size_t rowSize = (NODE_QUADS + 1) * 4;
            for (size_t y = 0; y <= NODE_QUADS; ++y) {
                const size_t to = ((row + y) * grid.width + column) * 4;
                std::copy_n(node.layers.begin() + static_cast<std::ptrdiff_t>(y * rowSize), rowSize,
                    grid.layers.begin() + static_cast<std::ptrdiff_t>(to));
                std::copy_n(node.weights.begin() + static_cast<std::ptrdiff_t>(y * rowSize), rowSize,
                    grid.weights.begin() + static_cast<std::ptrdiff_t>(to));
            }
            found = true;
        }
    }
    if (!found) {
        throw std::runtime_error("none of its TDPKs have layers");
    }
    return grid;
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
