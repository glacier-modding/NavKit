#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace NavPower {
    class NavMesh;
} // namespace NavPower

/// A Hitman: Absolution navigation mesh: the game's NMSH resource. Absolution does not use NavPower; its navmesh is a
/// plain polygon mesh with neighbor links, which NavKit shows by converting it to a NavPower Navp (see toNavMesh).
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
///   uint16    polygon annotations[P]: RegionMask bits
///   uint16    polygon groups[P]: index into the group data
///   float     group data[G + 1][4]: group g is the plane (normal X, Y, Z, d) its polygons lie in, normal . p + d = 0,
///             numbered by first use; the last row is the mesh's bounds seen from above (min X, min Y, max X, max Y)
///
/// Polygons wind counter-clockwise seen from above. Neighbor i is the polygon across the edge from vertex i to vertex
/// i + 1, or noNeighbor for an edge on the border of the mesh.
class Nmsh {
public:
    static constexpr uint32_t magic = 0x4E4D5348;
    static constexpr uint32_t supportedVersion = 2000;
    static constexpr uint16_t noNeighbor = 0xFFFF;

    /// The bits of a polygon's annotations: the game's ERegionMask.
    enum RegionMask : uint16_t {
        RM_NONE = 1,
        RM_LOW_COVER = 2,
        RM_HIGH_COVER = 4,
        RM_STAIRS = 8,
        RM_SEPARATOR = 16,
        RM_USER_1 = 32,
        RM_USER_2 = 64,
        RM_USER_3 = 128,
        RM_USER_4 = 256,
        RM_USER_5 = 512,
        RM_USER_6 = 1024,
        RM_USER_7 = 2048,
        RM_USER_8 = 4096
    };

    struct Polygon {
        std::vector<uint16_t> vertices;
        std::vector<uint16_t> neighbors;
        /// RegionMask bits.
        uint16_t annotations = 0;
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

    /// The mesh as an NMSH resource, in the layout parse reads: parsing it gives back the same mesh, and the
    /// serialized form of a parsed resource is the resource. Throws std::runtime_error when a polygon has fewer than
    /// three vertices or not one neighbor per edge, or the mesh is too large for the 16-bit indices.
    [[nodiscard]] std::vector<uint8_t> serialize() const;

    /// Writes serialize() to @p path. Throws std::runtime_error when the file cannot be written.
    void save(const std::filesystem::path& path) const;

    /// Whether data starts with the NMSH magic, so a file can be told from a NavPower Navp without its extension.
    static bool hasMagic(const uint8_t* data, size_t size);

    /// A NavPower Navp as an NMSH: one polygon per area, wound counter-clockwise, with the areas' shared vertices
    /// merged. Each polygon gets its own group, the plane it lies in. Its annotations are the area's region mask, with
    /// RM_STAIRS for a Steps area, or RM_NONE for an area with neither.
    ///
    /// When @p original is the NMSH the nav mesh was made from (toNavMesh) and its polygons still have the same corners
    /// and neighbors, its vertices, groups and annotations are kept and only the stairs bits follow the areas, so an
    /// unchanged mesh saves back to the same NMSH. Throws std::runtime_error when the nav mesh has an area with fewer
    /// than three edges, or is too large for an NMSH.
    [[nodiscard]] static Nmsh fromNavMesh(const NavPower::NavMesh& navMesh, const Nmsh* original = nullptr);

    /// The mesh as a NavPower Navp: one area per polygon, wound clockwise as NavPower areas are, with stairs polygons
    /// made Steps areas and the other annotations as the areas' region masks. It is finalized and ready to use or
    /// write.
    [[nodiscard]] NavPower::NavMesh toNavMesh() const;
};
