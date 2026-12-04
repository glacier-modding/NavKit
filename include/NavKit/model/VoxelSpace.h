#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <glm/glm.hpp>

/// The VOXL resource: a plain BIN1 resource of SVoxelSpaceData (see ResourceLib's ZHMGen.h). It is a sparse voxel
/// octree of the air in a ZVoxelSpaceEntity's box, which flying agents such as drones find their way through.
///
/// The octree's root is a cube of 2^n voxels with its corner at the box's minimum corner, in the box's own space. Each
/// node is one of:
/// - a nav leaf: a cube of free voxels, all inside the box (nData = leafFlag | leaf index);
/// - blocked: a cube with no free voxel inside the box (nData = blockedFlag);
/// - split: nData is the index of its first child, the eight children following it with x in bit 0 of the child's
///   index, y in bit 1 and z in bit 2.
/// Nodes are stored breadth first and leaves in the order of their nodes. Each leaf lists the leaves touching its faces
/// (+x, -x, +y, -y, +z, -z, each face's sorted by their position along the face) as node indices packed into
/// neighbourBitWidth bits each, least significant bit first, the lists stored
/// in descending Morton order of the leaves' corners.
namespace VoxelSpace {
    constexpr uint32_t defaultVersionType = 0x20000;
    constexpr uint32_t leafFlag = 0x80000000u;
    constexpr uint32_t blockedFlag = 0x40000000u;
    constexpr uint32_t nodeValueMask = 0x3fffffffu;
    /// A direction that is not set.
    constexpr uint16_t noDirection = 0xffff;
    /// The size of a voxel in metres when the entity's bake options are not known: what the game's VOXL uses.
    constexpr float defaultVoxelSize = 0.5f;
    /// The size of SVoxelSpaceData, before its arrays. Its SVoxelSpaceDataHeader (nVersionType, aReserved) is 0xC bytes
    /// rather than 8, and the nodes' TArray, 8-byte aligned, follows at 0x10; the game's VOXLs have zeros in between.
    constexpr size_t dataRootSize = 0x78;
    /// The size of SVoxelSVONavLeaf.
    constexpr size_t leafSize = 0x14;

    struct Leaf {
        uint16_t x = 0;
        uint16_t y = 0;
        uint16_t z = 0;
        uint8_t cellSizePow2 = 0;
        /// About how far, in voxels, the leaf's centre is from the nearest blocked voxel.
        uint8_t clearanceVoxels = 0;
        uint16_t neighbourCount = 0;
        /// The direction away from the nearest blocked voxel, octahedron-encoded with a byte per coordinate.
        uint16_t clearanceDir = noDirection;
        uint32_t firstNeighbour = 0;
        uint16_t extraDir = noDirection;

        [[nodiscard]] uint32_t size() const {
            return 1u << cellSizePow2;
        }

        bool operator==(const Leaf&) const = default;
    };

    struct Data {
        uint32_t versionType = defaultVersionType;
        uint8_t reserved = 0;
        std::vector<uint32_t> nodes;
        std::vector<Leaf> leaves;
        std::vector<uint64_t> neighbourBits;
        uint32_t neighbourBitWidth = 0;
        uint32_t neighbourCount = 0;
        /// One per neighbour.
        std::vector<uint16_t> neighbourClearance;

        /// The node index of the neighbour at @p index in the packed list.
        [[nodiscard]] uint32_t neighbourNode(size_t index) const;

        /// The leaf that the neighbour at @p index is, or nothing when its node is not a leaf.
        [[nodiscard]] std::optional<uint32_t> neighbourLeaf(size_t index) const;

        /// The voxels the leaves span, from the corner of the octree.
        [[nodiscard]] glm::uvec3 leafExtent() const;

        bool operator==(const Data&) const = default;
    };

    /// Throws when the bytes are not a valid VOXL.
    [[nodiscard]] Data read(const std::vector<uint8_t>& bytes);

    [[nodiscard]] Data readFile(const std::filesystem::path& path);

    /// Throws when the data is too large for the format.
    [[nodiscard]] std::vector<uint8_t> write(const Data& data);

    void writeFile(const Data& data, const std::filesystem::path& path);

    /// Checks that the nodes, leaves and neighbours refer to each other correctly. Throws when they don't.
    void validate(const Data& data);

    /// Which voxels of a box are blocked.
    class Grid {
    public:
        Grid() = default;

        explicit Grid(glm::uvec3 size);

        [[nodiscard]] bool blocked(uint32_t x, uint32_t y, uint32_t z) const {
            return cells[index(x, y, z)] != 0;
        }

        void setBlocked(uint32_t x, uint32_t y, uint32_t z, bool blocked = true) {
            cells[index(x, y, z)] = blocked ? 1 : 0;
        }

        [[nodiscard]] size_t index(uint32_t x, uint32_t y, uint32_t z) const {
            return (static_cast<size_t>(z) * size.y + y) * size.x + x;
        }

        [[nodiscard]] size_t blockedCount() const;

        glm::uvec3 size{0};
        std::vector<uint8_t> cells;
    };

    /// The most voxels a grid may have, to keep a build within memory: it takes about 13 bytes a voxel.
    constexpr size_t maximumGridVoxels = size_t{1} << 26;

    /// Blocks the voxels that the triangles touch. The triangles are in voxel coordinates: voxel (x, y, z) spans
    /// [x, x + 1] along x, and so on.
    void voxelize(Grid& grid, std::span<const std::array<glm::vec3, 3>> triangles);

    /// The blocked voxels of a VOXL, as far as the leaves tell: every voxel inside @p size not in a leaf.
    [[nodiscard]] Grid gridFromData(const Data& data, glm::uvec3 size);

    /// How far two grids of the same size agree about which voxels are free.
    struct GridComparison {
        size_t voxels = 0;
        size_t freeInBoth = 0;
        size_t freeOnlyInFirst = 0;
        size_t freeOnlyInSecond = 0;

        /// The share of all voxels that both grids call free or both call blocked.
        [[nodiscard]] double agreement() const;

        /// The share of the voxels free in either grid that are free in both.
        [[nodiscard]] double freeOverlap() const;
    };

    /// Throws when the grids differ in size.
    [[nodiscard]] GridComparison compare(const Grid& first, const Grid& second);

    /// Builds the octree, leaves, clearances and neighbours of a grid.
    [[nodiscard]] Data build(const Grid& grid);

    [[nodiscard]] uint16_t encodeDirection(const glm::vec3& direction);

    [[nodiscard]] glm::vec3 decodeDirection(uint16_t encoded);

    /// Where a voxel space's box is in the world, in game coordinates (z up).
    struct Placement {
        glm::mat4 objectToWorld{1.0f};
        glm::vec3 globalSize{0.0f};
        float voxelSize = defaultVoxelSize;

        /// The voxels along each side of the box.
        [[nodiscard]] glm::uvec3 gridSize() const;

        /// From voxel coordinates to game coordinates.
        [[nodiscard]] glm::mat4 voxelToWorld() const;
    };

    /// A placement for a VOXL whose box is not known: the leaves' extent around the origin.
    [[nodiscard]] Placement defaultPlacement(const Data& data);

    /// Moves @p triangles, in game coordinates, into the voxel coordinates of @p placement, keeping those that may
    /// touch its box.
    [[nodiscard]] std::vector<std::array<glm::vec3, 3>> trianglesInVoxels(
        std::span<const std::array<glm::vec3, 3>> triangles, const Placement& placement);

    /// The side of the octree's root in voxels, from the depth of its leaves; 0 when it has none.
    [[nodiscard]] uint32_t rootSize(const Data& data);

    struct Summary {
        size_t nodes = 0;
        size_t leaves = 0;
        size_t blockedNodes = 0;
        size_t neighbours = 0;
        size_t freeVoxels = 0;
        uint32_t rootSize = 0;
        glm::uvec3 extent{0};
    };

    [[nodiscard]] Summary summarize(const Data& data);
    /// The IOI path that the game names the VOXL of a voxel space by: the scene's, with "_<entity name>" added in lower
    /// case and ".voxelspace" for ".entity". The voxel space "Underground" of
    /// assembly:/_pro/scenes/missions/opulent/scene_greentini.entity has
    /// [assembly:/_pro/scenes/missions/opulent/scene_greentini_underground.voxelspace].pc_voxl. @p scenePath may be
    /// bracketed or not. Empty when it is not an .entity or the entity has no name.
    [[nodiscard]] std::string voxlPath(std::string_view scenePath, std::string_view entityName);

    /// The .meta.json of a VOXL for Simple Mod Framework. A VOXL references no other resource.
    [[nodiscard]] std::string metaJson(const std::string& ioiPath, const std::string& hash, size_t size);

    /// The .metadata.json of a VOXL for Simple Mod Framework v3.
    [[nodiscard]] std::string metadataJson(const std::string& ioiPath);
} // namespace VoxelSpace
