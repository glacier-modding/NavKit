#include "../../include/NavKit/model/Nmsh.h"

#include "../../include/NavWeakness/NavPower.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {
    class Reader {
    public:
        Reader(const uint8_t* data, const size_t size) : data(data), size(size) {}

        template <typename T> T read() {
            require(sizeof(T));
            T value;
            std::memcpy(&value, data + offset, sizeof(T));
            offset += sizeof(T);
            return value;
        }

        [[nodiscard]] size_t remaining() const {
            return size - offset;
        }

    private:
        void require(const size_t bytes) const {
            if (bytes > size - offset) {
                throw std::runtime_error("NMSH data ends early at byte " + std::to_string(offset));
            }
        }

        const uint8_t* data;
        size_t size;
        size_t offset = 0;
    };
} // namespace

bool Nmsh::hasMagic(const uint8_t* data, const size_t size) {
    if (size < sizeof(uint32_t)) {
        return false;
    }
    uint32_t value;
    std::memcpy(&value, data, sizeof(value));
    return value == magic;
}

Nmsh Nmsh::parse(const uint8_t* data, const size_t size) {
    if (!hasMagic(data, size)) {
        throw std::runtime_error("Not an NMSH resource: the data does not start with NMSH");
    }
    Reader reader(data, size);
    reader.read<uint32_t>();
    Nmsh mesh;
    mesh.version = reader.read<uint32_t>();
    if (mesh.version != supportedVersion) {
        throw std::runtime_error("Unsupported NMSH version " + std::to_string(mesh.version) + ", expected " +
            std::to_string(supportedVersion));
    }
    const uint32_t polygonCount = reader.read<uint32_t>();
    const uint32_t edgeCount = reader.read<uint32_t>();
    const uint32_t vertexCount = reader.read<uint32_t>();
    const uint32_t groupCount = reader.read<uint32_t>();
    // Every polygon has at least three edges and two uint16s per edge, which bounds the counts before allocating.
    if (static_cast<uint64_t>(polygonCount) * 3 > edgeCount ||
        static_cast<uint64_t>(edgeCount) * 4 + static_cast<uint64_t>(vertexCount) * 12 > reader.remaining()) {
        throw std::runtime_error("NMSH counts do not fit the data: " + std::to_string(polygonCount) + " polygons, " +
            std::to_string(edgeCount) + " edges, " + std::to_string(vertexCount) + " vertices");
    }

    std::vector<uint16_t> edgeOffsets(polygonCount + 1);
    for (uint16_t& edgeOffset : edgeOffsets) {
        edgeOffset = reader.read<uint16_t>();
    }
    if (edgeOffsets.front() != 0 || edgeOffsets.back() != edgeCount) {
        throw std::runtime_error("NMSH edge offsets do not cover the edges");
    }

    mesh.polygons.resize(polygonCount);
    for (uint32_t polygonIndex = 0; polygonIndex < polygonCount; ++polygonIndex) {
        if (edgeOffsets[polygonIndex + 1] < edgeOffsets[polygonIndex] + 3) {
            throw std::runtime_error("NMSH polygon " + std::to_string(polygonIndex) + " has fewer than three edges");
        }
        const size_t sides = edgeOffsets[polygonIndex + 1] - edgeOffsets[polygonIndex];
        Polygon& polygon = mesh.polygons[polygonIndex];
        polygon.vertices.resize(sides);
        polygon.neighbors.resize(sides);
        for (uint16_t& vertex : polygon.vertices) {
            vertex = reader.read<uint16_t>();
            if (vertex >= vertexCount) {
                throw std::runtime_error("NMSH polygon " + std::to_string(polygonIndex) + " uses vertex " +
                    std::to_string(vertex) + " of " + std::to_string(vertexCount));
            }
        }
        for (uint16_t& neighbor : polygon.neighbors) {
            neighbor = reader.read<uint16_t>();
            if (neighbor != noNeighbor && neighbor >= polygonCount) {
                throw std::runtime_error("NMSH polygon " + std::to_string(polygonIndex) + " neighbors polygon " +
                    std::to_string(neighbor) + " of " + std::to_string(polygonCount));
            }
        }
    }

    mesh.vertices.resize(vertexCount);
    for (auto& vertex : mesh.vertices) {
        for (float& coordinate : vertex) {
            coordinate = reader.read<float>();
        }
    }
    for (Polygon& polygon : mesh.polygons) {
        polygon.annotations = reader.read<uint16_t>();
    }
    for (Polygon& polygon : mesh.polygons) {
        polygon.group = reader.read<uint16_t>();
    }
    if (reader.remaining() >= (static_cast<uint64_t>(groupCount) + 1) * 16) {
        mesh.groups.resize(static_cast<size_t>(groupCount) + 1);
        for (auto& group : mesh.groups) {
            for (float& value : group) {
                value = reader.read<float>();
            }
        }
    }
    return mesh;
}

Nmsh Nmsh::load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not open NMSH file: " + path.string());
    }
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return parse(data);
}

NavPower::NavMesh Nmsh::toNavMesh() const {
    NavPower::NavGraph graph;
    graph.m_hdr = new NavPower::Binary::NavGraphHeaderHm();
    graph.m_areas.reserve(polygons.size());
    for (const Polygon& polygon : polygons) {
        auto* area = new NavPower::Binary::Area();
        area->m_usageFlags = (polygon.annotations & RM_STAIRS) ? NavPower::AreaUsageFlags::AREA_STEPS
                                                               : NavPower::AreaUsageFlags::AREA_FLAT;
        graph.m_areas.push_back({area, {}});
    }
    for (size_t polygonIndex = 0; polygonIndex < polygons.size(); ++polygonIndex) {
        const Polygon& polygon = polygons[polygonIndex];
        NavPower::Area& area = graph.m_areas[polygonIndex];
        // NavPower areas wind clockwise. Walking the polygon backwards from its first vertex, the edge from vertex k to
        // vertex k - 1 is the polygon's edge k - 1 reversed, so it keeps that edge's neighbor.
        const size_t sides = polygon.vertices.size();
        area.m_edges.reserve(sides);
        for (size_t side = 0; side < sides; ++side) {
            const size_t vertexSlot = (sides - side) % sides;
            const size_t edgeSlot = (sides - side - 1) % sides;
            const auto& [x, y, z] = vertices[polygon.vertices[vertexSlot]];
            auto* edge = new NavPower::Binary::Edge();
            edge->m_pos = {x, y, z};
            if (const uint16_t neighbor = polygon.neighbors[edgeSlot]; neighbor != noNeighbor) {
                edge->m_pAdjArea = graph.m_areas[neighbor].m_area;
            }
            area.m_edges.push_back(edge);
        }
    }

    NavPower::Section section;
    section.m_hdr = new NavPower::Binary::SectionHeader();
    section.m_setHdr = new NavPower::Binary::NavSetHeader();
    section.m_aNavGraphs.push_back(graph);
    NavPower::NavMesh navMesh;
    navMesh.m_hdr = new NavPower::Binary::Header();
    navMesh.m_aSections.push_back(section);
    navMesh.finalize();
    return navMesh;
}
