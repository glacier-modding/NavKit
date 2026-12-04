#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <ostream>
#include <vector>

/// A Hitman: Absolution navigation mesh: the game's NMSH resource. Absolution does not use NavPower; its navmesh is a
/// plain polygon mesh with neighbor links, which NavKit shows by converting it to a NavPower Navp (see writeNavpJson).
///
/// Layout (little endian, version 2000, no padding):
///   char[4]   "HSMN" ("NMSH" as a little-endian fourcc)
///   uint32    version (2000)
///   uint32    polygon count P
///   uint32    edge count E: the sum of every polygon's vertex count
///   uint32    vertex count V
///   uint32    group count G
///   uint16    edge offsets[P + 1]: polygon p uses edges offsets[p] to offsets[p + 1]
///   per polygon, in order: uint16 vertex indices[n], then uint16 neighbor polygons[n]
///   float     vertices[V][3]: game world X, Y, Z with Z up
///   uint16    polygon flags[P]: 1 flat, 8 steps, and higher bits the game sets on some polygons
///   uint16    polygon groups[P]: index into the group data
///   float     group data[G + 1][4]
///
/// Polygons wind counter-clockwise seen from above. Neighbor i is the polygon across the edge from vertex i to vertex
/// i + 1, or noNeighbor for an edge on the border of the mesh.
class Nmsh {
public:
    static constexpr uint32_t magic = 0x4E4D5348;
    static constexpr uint32_t supportedVersion = 2000;
    static constexpr uint16_t noNeighbor = 0xFFFF;
    static constexpr uint16_t flagFlat = 0x1;
    static constexpr uint16_t flagSteps = 0x8;

    struct Polygon {
        std::vector<uint16_t> vertices;
        std::vector<uint16_t> neighbors;
        uint16_t flags = 0;
        uint16_t group = 0;
    };

    uint32_t version = 0;
    std::vector<std::array<float, 3>> vertices;
    std::vector<Polygon> polygons;
    std::vector<std::array<float, 4>> groups;

    /// Reads an NMSH resource. Throws std::runtime_error when the data is not a supported NMSH.
    static Nmsh parse(const uint8_t* data, size_t size);

    static Nmsh parse(const std::vector<uint8_t>& data) {
        return parse(data.data(), data.size());
    }

    static Nmsh load(const std::filesystem::path& path);

    /// Whether data starts with the NMSH magic, so a file can be told from a NavPower Navp without its extension.
    static bool hasMagic(const uint8_t* data, size_t size);

    /// Writes the mesh as a NavKit Navp JSON (NavpJsonVersion 0.3), which NavWeakness loads as a NavPower Navp: one
    /// area per polygon, wound clockwise as NavPower areas are, with polygons flagged as steps made Steps areas.
    void writeNavpJson(std::ostream& out) const;
};
