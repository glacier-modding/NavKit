#include "../../include/NavKit/model/Nmsh.h"

#include "../../include/NavWeakness/NavPower.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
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

std::vector<uint8_t> Nmsh::serialize() const {
    size_t edgeCount = 0;
    for (const Polygon& polygon : polygons) {
        if (polygon.vertices.size() < 3 || polygon.neighbors.size() != polygon.vertices.size()) {
            throw std::runtime_error("An NMSH polygon needs three or more vertices and a neighbor per edge");
        }
        edgeCount += polygon.vertices.size();
    }
    if (polygons.size() >= noNeighbor || vertices.size() > 0xFFFF || edgeCount > 0xFFFF) {
        throw std::runtime_error("The mesh has " + std::to_string(polygons.size()) + " polygons, " +
            std::to_string(vertices.size()) + " vertices and " + std::to_string(edgeCount) +
            " edges; an NMSH can index 65535 of each");
    }
    std::vector<uint8_t> data;
    const auto write = [&data]<typename T>(const T value) {
        const size_t offset = data.size();
        data.resize(offset + sizeof(T));
        std::memcpy(data.data() + offset, &value, sizeof(T));
    };
    write(magic);
    write(version);
    write(static_cast<uint32_t>(polygons.size()));
    write(static_cast<uint32_t>(edgeCount));
    write(static_cast<uint32_t>(vertices.size()));
    write(static_cast<uint32_t>(groups.empty() ? 0 : groups.size() - 1));
    uint16_t edgeOffset = 0;
    write(edgeOffset);
    for (const Polygon& polygon : polygons) {
        edgeOffset = static_cast<uint16_t>(edgeOffset + polygon.vertices.size());
        write(edgeOffset);
    }
    for (const Polygon& polygon : polygons) {
        for (const uint16_t vertex : polygon.vertices) {
            write(vertex);
        }
        for (const uint16_t neighbor : polygon.neighbors) {
            write(neighbor);
        }
    }
    for (const auto& vertex : vertices) {
        for (const float coordinate : vertex) {
            write(coordinate);
        }
    }
    for (const Polygon& polygon : polygons) {
        write(polygon.annotations);
    }
    for (const Polygon& polygon : polygons) {
        write(polygon.group);
    }
    for (const auto& group : groups) {
        for (const float value : group) {
            write(value);
        }
    }
    return data;
}

void Nmsh::save(const std::filesystem::path& path) const {
    const std::vector<uint8_t> data = serialize();
    std::ofstream file(path, std::ios::binary);
    if (!file || !file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        throw std::runtime_error("Could not write NMSH file: " + path.string());
    }
}

Nmsh Nmsh::load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not open NMSH file: " + path.string());
    }
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return parse(data);
}

namespace {
    /// Every area of the nav mesh, in section and graph order: the order toNavMesh makes them in.
    std::vector<const NavPower::Area*> allAreas(const NavPower::NavMesh& navMesh) {
        std::vector<const NavPower::Area*> areas;
        for (const NavPower::Section& section : navMesh.m_aSections) {
            for (const NavPower::NavGraph& graph : section.m_aNavGraphs) {
                for (const NavPower::Area& area : graph.m_areas) {
                    areas.push_back(&area);
                }
            }
        }
        return areas;
    }

    /// The polygon's annotations with the stairs bit set as @p stairs says. A polygon is RM_NONE when it has no other
    /// bit, as the game's are.
    uint16_t withStairs(uint16_t annotations, const bool stairs) {
        if (stairs) {
            annotations = static_cast<uint16_t>((annotations & ~Nmsh::RM_NONE) | Nmsh::RM_STAIRS);
        } else {
            annotations = static_cast<uint16_t>(annotations & ~Nmsh::RM_STAIRS);
        }
        return annotations == 0 ? static_cast<uint16_t>(Nmsh::RM_NONE) : annotations;
    }

    bool isStairs(const NavPower::Area& area) {
        return area.m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS;
    }
} // namespace

Nmsh Nmsh::fromNavMesh(const NavPower::NavMesh& navMesh, const Nmsh* original) {
    const std::vector<const NavPower::Area*> areas = allAreas(navMesh);
    std::map<const NavPower::Binary::Area*, uint16_t> areaIndices;
    for (size_t areaIndex = 0; areaIndex < areas.size(); ++areaIndex) {
        if (areas[areaIndex]->m_edges.size() < 3) {
            throw std::runtime_error("Navp area " + std::to_string(areaIndex) + " has fewer than three edges");
        }
        areaIndices[areas[areaIndex]->m_area] = static_cast<uint16_t>(areaIndex);
    }
    if (areas.size() >= noNeighbor) {
        throw std::runtime_error("The Navp has " + std::to_string(areas.size()) + " areas, more than an NMSH can hold");
    }

    // The NMSH winding of an area: NMSH vertex m is NavPower edge (n - m) % n's start, and NMSH edge m (vertex m to
    // m + 1) is NavPower edge (n - m - 1) % n reversed, so it has that edge's neighbor. This undoes toNavMesh.
    const auto corner = [](const NavPower::Area& area, const size_t slot) {
        const size_t sides = area.m_edges.size();
        return area.m_edges[(sides - slot) % sides]->m_pos;
    };
    const auto neighbor = [&areaIndices](const NavPower::Area& area, const size_t slot) {
        const size_t sides = area.m_edges.size();
        const NavPower::Binary::Area* adjacent = area.m_edges[(sides - slot - 1) % sides]->m_pAdjArea;
        const auto found = adjacent ? areaIndices.find(adjacent) : areaIndices.end();
        return found == areaIndices.end() ? noNeighbor : found->second;
    };

    if (original && original->polygons.size() == areas.size()) {
        bool same = true;
        for (size_t polygonIndex = 0; same && polygonIndex < areas.size(); ++polygonIndex) {
            const Polygon& polygon = original->polygons[polygonIndex];
            const NavPower::Area& area = *areas[polygonIndex];
            same = polygon.vertices.size() == area.m_edges.size();
            for (size_t slot = 0; same && slot < polygon.vertices.size(); ++slot) {
                const Vec3 position = corner(area, slot);
                const auto& [x, y, z] = original->vertices[polygon.vertices[slot]];
                same = position.X == x && position.Y == y && position.Z == z &&
                    polygon.neighbors[slot] == neighbor(area, slot);
            }
        }
        if (same) {
            Nmsh mesh = *original;
            for (size_t polygonIndex = 0; polygonIndex < areas.size(); ++polygonIndex) {
                Polygon& polygon = mesh.polygons[polygonIndex];
                const bool stairs = isStairs(*areas[polygonIndex]);
                if (((polygon.annotations & RM_STAIRS) != 0) != stairs) {
                    polygon.annotations = withStairs(polygon.annotations, stairs);
                }
            }
            return mesh;
        }
    }

    Nmsh mesh;
    mesh.version = supportedVersion;
    std::map<std::array<float, 3>, uint16_t> vertexIndices;
    mesh.polygons.resize(areas.size());
    for (size_t polygonIndex = 0; polygonIndex < areas.size(); ++polygonIndex) {
        const NavPower::Area& area = *areas[polygonIndex];
        Polygon& polygon = mesh.polygons[polygonIndex];
        const size_t sides = area.m_edges.size();
        for (size_t slot = 0; slot < sides; ++slot) {
            const Vec3 position = corner(area, slot);
            const std::array<float, 3> key{position.X, position.Y, position.Z};
            auto [found, added] = vertexIndices.try_emplace(key, static_cast<uint16_t>(mesh.vertices.size()));
            if (added) {
                if (mesh.vertices.size() >= 0xFFFF) {
                    throw std::runtime_error("The Navp has more vertices than an NMSH can index");
                }
                mesh.vertices.push_back(key);
            }
            polygon.vertices.push_back(found->second);
            polygon.neighbors.push_back(neighbor(area, slot));
        }
        polygon.annotations = withStairs(area.m_regionMask != 0 ? area.m_regionMask : RM_NONE, isStairs(area));

        // The plane through the polygon, with Newell's normal, which is robust to slightly non-planar polygons.
        std::array<double, 3> normal{};
        std::array<double, 3> centroid{};
        for (size_t slot = 0; slot < sides; ++slot) {
            const auto& current = mesh.vertices[polygon.vertices[slot]];
            const auto& next = mesh.vertices[polygon.vertices[(slot + 1) % sides]];
            normal[0] += (static_cast<double>(current[1]) - next[1]) * (static_cast<double>(current[2]) + next[2]);
            normal[1] += (static_cast<double>(current[2]) - next[2]) * (static_cast<double>(current[0]) + next[0]);
            normal[2] += (static_cast<double>(current[0]) - next[0]) * (static_cast<double>(current[1]) + next[1]);
            for (size_t axis = 0; axis < 3; ++axis) {
                centroid[axis] += current[axis] / static_cast<double>(sides);
            }
        }
        const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (length > 0) {
            for (double& axis : normal) {
                axis /= length;
            }
        } else {
            normal = {0, 0, 1};
        }
        const double d = -(normal[0] * centroid[0] + normal[1] * centroid[1] + normal[2] * centroid[2]);
        polygon.group = static_cast<uint16_t>(polygonIndex);
        mesh.groups.push_back({static_cast<float>(normal[0]), static_cast<float>(normal[1]),
            static_cast<float>(normal[2]), static_cast<float>(d)});
    }

    std::array<float, 4> bounds{};
    if (!mesh.vertices.empty()) {
        bounds = {mesh.vertices[0][0], mesh.vertices[0][1], mesh.vertices[0][0], mesh.vertices[0][1]};
        for (const auto& [x, y, z] : mesh.vertices) {
            bounds = {std::min(bounds[0], x), std::min(bounds[1], y), std::max(bounds[2], x), std::max(bounds[3], y)};
        }
    }
    mesh.groups.push_back(bounds);
    return mesh;
}

NavPower::NavMesh Nmsh::toNavMesh() const {
    NavPower::NavGraph graph;
    graph.m_hdr = new NavPower::Binary::NavGraphHeaderHm();
    graph.m_areas.reserve(polygons.size());
    for (const Polygon& polygon : polygons) {
        auto* area = new NavPower::Binary::Area();
        area->m_usageFlags = (polygon.annotations & RM_STAIRS) ? NavPower::AreaUsageFlags::AREA_STEPS
                                                               : NavPower::AreaUsageFlags::AREA_FLAT;
        graph.m_areas.push_back(
            {area, {}, static_cast<uint16_t>(polygon.annotations & ~static_cast<uint32_t>(RM_NONE | RM_STAIRS))});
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
