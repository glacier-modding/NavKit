#include "../../include/NavKit/model/VoxelSpace.h"
#include "../../include/NavKit/util/Bin1.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <glm/gtc/matrix_transform.hpp>

namespace {
    constexpr size_t nodesOffset = 0x10;
    constexpr size_t leavesOffset = 0x28;
    constexpr size_t neighbourBitsOffset = 0x40;
    constexpr size_t neighbourBitWidthOffset = 0x58;
    constexpr size_t neighbourCountOffset = 0x5c;
    constexpr size_t neighbourClearanceOffset = 0x60;

    bool isLeaf(const uint32_t node) {
        return (node & VoxelSpace::leafFlag) != 0;
    }

    bool isBlocked(const uint32_t node) {
        return !isLeaf(node) && (node & VoxelSpace::blockedFlag) != 0;
    }

    // The faces of a leaf in the order the game lists their neighbours: +x, -x, +y, -y, +z, -z.
    struct Face {
        int axis;
        int sign;
    };

    constexpr std::array<Face, 6> faces = {{{0, 1}, {0, -1}, {1, 1}, {1, -1}, {2, 1}, {2, -1}}};

    // The two axes along a face across the given axis, in order.
    std::array<int, 2> faceAxes(const int axis) {
        return axis == 0 ? std::array{1, 2} : axis == 1 ? std::array{0, 2} : std::array{0, 1};
    }

    // Akenine-Möller's triangle and box overlap test, for a box centred at the origin.
    bool axisSeparates(const glm::vec3& axis, const glm::vec3& v0, const glm::vec3& v1, const glm::vec3& v2,
        const glm::vec3& halfSize) {
        const float p0 = glm::dot(axis, v0);
        const float p1 = glm::dot(axis, v1);
        const float p2 = glm::dot(axis, v2);
        const float radius =
            halfSize.x * std::abs(axis.x) + halfSize.y * std::abs(axis.y) + halfSize.z * std::abs(axis.z);
        return std::min({p0, p1, p2}) > radius || std::max({p0, p1, p2}) < -radius;
    }

    bool triangleTouchesBox(
        const glm::vec3& center, const glm::vec3& halfSize, const std::array<glm::vec3, 3>& triangle) {
        const glm::vec3 v0 = triangle[0] - center;
        const glm::vec3 v1 = triangle[1] - center;
        const glm::vec3 v2 = triangle[2] - center;
        const std::array<glm::vec3, 3> edges = {v1 - v0, v2 - v1, v0 - v2};
        for (const glm::vec3& edge : edges) {
            for (const glm::vec3& boxAxis : {glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, 1)}) {
                const glm::vec3 axis = glm::cross(boxAxis, edge);
                if (glm::dot(axis, axis) > 1e-12f && axisSeparates(axis, v0, v1, v2, halfSize)) {
                    return false;
                }
            }
        }
        for (int axis = 0; axis < 3; ++axis) {
            if (std::min({v0[axis], v1[axis], v2[axis]}) > halfSize[axis] ||
                std::max({v0[axis], v1[axis], v2[axis]}) < -halfSize[axis]) {
                return false;
            }
        }
        const glm::vec3 normal = glm::cross(edges[0], edges[1]);
        return glm::dot(normal, normal) <= 1e-12f || !axisSeparates(normal, v0, v1, v2, halfSize);
    }

    // Sums of blocked voxels from the grid's corner, to count those in a box at once.
    class BlockedSums {
    public:
        explicit BlockedSums(const VoxelSpace::Grid& grid) :
            sizeX(grid.size.x + 1), sizeY(grid.size.y + 1),
            sums(static_cast<size_t>(grid.size.x + 1) * (grid.size.y + 1) * (grid.size.z + 1), 0) {
            for (uint32_t z = 0; z < grid.size.z; ++z) {
                for (uint32_t y = 0; y < grid.size.y; ++y) {
                    uint32_t row = 0;
                    for (uint32_t x = 0; x < grid.size.x; ++x) {
                        row += grid.blocked(x, y, z) ? 1 : 0;
                        at(x + 1, y + 1, z + 1) = row + at(x + 1, y, z + 1) + at(x + 1, y + 1, z) - at(x + 1, y, z);
                    }
                }
            }
        }

        // The blocked voxels in [x0, x1) x [y0, y1) x [z0, z1).
        [[nodiscard]] uint64_t count(const glm::uvec3& lower, const glm::uvec3& upper) const {
            return static_cast<uint64_t>(get(upper.x, upper.y, upper.z)) - get(lower.x, upper.y, upper.z) -
                get(upper.x, lower.y, upper.z) - get(upper.x, upper.y, lower.z) + get(lower.x, lower.y, upper.z) +
                get(lower.x, upper.y, lower.z) + get(upper.x, lower.y, lower.z) - get(lower.x, lower.y, lower.z);
        }

    private:
        uint32_t& at(const uint32_t x, const uint32_t y, const uint32_t z) {
            return sums[(static_cast<size_t>(z) * sizeY + y) * sizeX + x];
        }

        [[nodiscard]] uint32_t get(const uint32_t x, const uint32_t y, const uint32_t z) const {
            return sums[(static_cast<size_t>(z) * sizeY + y) * sizeX + x];
        }

        size_t sizeX;
        size_t sizeY;
        std::vector<uint32_t> sums;
    };

    constexpr int32_t noFeature = -1;

    // The nearest blocked voxel to every voxel (its index, or noFeature), by Felzenszwalb and Huttenlocher's
    // separable distance transform: each pass along an axis keeps, for each voxel, the nearest of the features found
    // so far along the lines through it.
    std::vector<int32_t> nearestBlocked(const VoxelSpace::Grid& grid) {
        const glm::uvec3 size = grid.size;
        const size_t voxelCount = grid.cells.size();
        std::vector<int32_t> features(voxelCount, noFeature);
        for (size_t i = 0; i < voxelCount; ++i) {
            if (grid.cells[i] != 0) {
                features[i] = static_cast<int32_t>(i);
            }
        }
        const auto coordinates = [size](const size_t index) {
            const size_t x = index % size.x;
            const size_t y = index / size.x % size.y;
            const size_t z = index / (static_cast<size_t>(size.x) * size.y);
            return glm::i64vec3(static_cast<int64_t>(x), static_cast<int64_t>(y), static_cast<int64_t>(z));
        };
        const std::array<size_t, 3> strides = {1, size.x, static_cast<size_t>(size.x) * size.y};
        std::vector<int32_t> lineFeatures;
        std::vector<int64_t> lineSites;
        std::vector<double> boundaries;
        for (int axis = 0; axis < 3; ++axis) {
            const uint32_t length = size[axis];
            const int otherA = axis == 0 ? 1 : 0;
            const int otherB = axis == 2 ? 1 : 2;
            lineFeatures.resize(length);
            for (uint32_t b = 0; b < size[otherB]; ++b) {
                for (uint32_t a = 0; a < size[otherA]; ++a) {
                    const size_t start = a * strides[otherA] + b * strides[otherB];
                    // The squared distance of the voxel at q, along the line, to its feature, across the line.
                    const auto across = [&](const size_t q) {
                        const int32_t feature = features[start + q * strides[axis]];
                        glm::i64vec3 delta = coordinates(start + q * strides[axis]) - coordinates(feature);
                        delta[axis] = 0;
                        return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
                    };
                    lineSites.clear();
                    boundaries.clear();
                    for (uint32_t q = 0; q < length; ++q) {
                        lineFeatures[q] = features[start + q * strides[axis]];
                        if (lineFeatures[q] == noFeature) {
                            continue;
                        }
                        const auto parabolaMeet = [&](const int64_t site) {
                            const int64_t fq = across(q) + static_cast<int64_t>(q) * q;
                            const int64_t fs = across(static_cast<size_t>(site)) + site * site;
                            return static_cast<double>(fq - fs) / (2.0 * (static_cast<int64_t>(q) - site));
                        };
                        while (!lineSites.empty() && parabolaMeet(lineSites.back()) <= boundaries.back()) {
                            lineSites.pop_back();
                            boundaries.pop_back();
                        }
                        boundaries.push_back(lineSites.empty() ? -std::numeric_limits<double>::infinity()
                                                               : parabolaMeet(lineSites.back()));
                        lineSites.push_back(q);
                    }
                    if (lineSites.empty()) {
                        continue;
                    }
                    size_t site = 0;
                    for (uint32_t q = 0; q < length; ++q) {
                        while (site + 1 < lineSites.size() && boundaries[site + 1] < static_cast<double>(q)) {
                            ++site;
                        }
                        features[start + q * strides[axis]] = lineFeatures[static_cast<size_t>(lineSites[site])];
                    }
                }
            }
        }
        return features;
    }

    void writeLeaf(Bin1::Writer& writer, const VoxelSpace::Leaf& leaf) {
        writer.append(leaf.x);
        writer.append(leaf.y);
        writer.append(leaf.z);
        writer.append(leaf.cellSizePow2);
        writer.append(leaf.clearanceVoxels);
        writer.append(leaf.neighbourCount);
        writer.append(leaf.clearanceDir);
        writer.append(leaf.firstNeighbour);
        writer.append(leaf.extraDir);
        writer.append(uint16_t{0});
    }

    float signNotZero(const float value) {
        return value < 0.0f ? -1.0f : 1.0f;
    }
} // namespace

uint32_t VoxelSpace::Data::neighbourNode(const size_t index) const {
    if (neighbourBitWidth == 0 || neighbourBitWidth > 32) {
        throw std::runtime_error("VOXL neighbour bit width is invalid.");
    }
    const uint64_t bit = static_cast<uint64_t>(index) * neighbourBitWidth;
    const size_t word = static_cast<size_t>(bit / 64);
    const uint32_t offset = static_cast<uint32_t>(bit % 64);
    if (word >= neighbourBits.size()) {
        throw std::out_of_range("VOXL neighbour index is beyond its bits.");
    }
    uint64_t value = neighbourBits[word] >> offset;
    if (offset + neighbourBitWidth > 64) {
        if (word + 1 >= neighbourBits.size()) {
            throw std::out_of_range("VOXL neighbour index is beyond its bits.");
        }
        value |= neighbourBits[word + 1] << (64 - offset);
    }
    return static_cast<uint32_t>(value & ((uint64_t{1} << neighbourBitWidth) - 1));
}

std::optional<uint32_t> VoxelSpace::Data::neighbourLeaf(const size_t index) const {
    const uint32_t node = neighbourNode(index);
    if (node >= nodes.size() || !isLeaf(nodes[node])) {
        return std::nullopt;
    }
    return nodes[node] & nodeValueMask;
}

glm::uvec3 VoxelSpace::Data::leafExtent() const {
    glm::uvec3 extent(0);
    for (const Leaf& leaf : leaves) {
        extent = glm::max(extent, glm::uvec3(leaf.x, leaf.y, leaf.z) + glm::uvec3(leaf.size()));
    }
    return extent;
}

VoxelSpace::Data VoxelSpace::read(const std::vector<uint8_t>& bytes) {
    const uint32_t dataSize = Bin1::readDataSize(bytes, dataRootSize);
    const size_t root = Bin1::headerSize;
    const auto readArray = [&](const size_t offset, const size_t elementSize) {
        return Bin1::readArray(bytes, root + offset, dataSize, dataRootSize, elementSize);
    };
    Data data;
    data.versionType = Bin1::readLittleEndian<uint32_t>(bytes, root);
    data.reserved = Bin1::readLittleEndian<uint8_t>(bytes, root + 4);
    data.neighbourBitWidth = Bin1::readLittleEndian<uint32_t>(bytes, root + neighbourBitWidthOffset);
    data.neighbourCount = Bin1::readLittleEndian<uint32_t>(bytes, root + neighbourCountOffset);

    const Bin1::Array nodes = readArray(nodesOffset, sizeof(uint32_t));
    data.nodes.resize(nodes.count);
    for (size_t i = 0; i < nodes.count; ++i) {
        data.nodes[i] = Bin1::readLittleEndian<uint32_t>(bytes, nodes.offset + i * sizeof(uint32_t));
    }
    const Bin1::Array leaves = readArray(leavesOffset, leafSize);
    data.leaves.resize(leaves.count);
    for (size_t i = 0; i < leaves.count; ++i) {
        const size_t offset = leaves.offset + i * leafSize;
        Leaf& leaf = data.leaves[i];
        leaf.x = Bin1::readLittleEndian<uint16_t>(bytes, offset);
        leaf.y = Bin1::readLittleEndian<uint16_t>(bytes, offset + 0x2);
        leaf.z = Bin1::readLittleEndian<uint16_t>(bytes, offset + 0x4);
        leaf.cellSizePow2 = bytes[offset + 0x6];
        leaf.clearanceVoxels = bytes[offset + 0x7];
        leaf.neighbourCount = Bin1::readLittleEndian<uint16_t>(bytes, offset + 0x8);
        leaf.clearanceDir = Bin1::readLittleEndian<uint16_t>(bytes, offset + 0xa);
        leaf.firstNeighbour = Bin1::readLittleEndian<uint32_t>(bytes, offset + 0xc);
        leaf.extraDir = Bin1::readLittleEndian<uint16_t>(bytes, offset + 0x10);
    }
    const Bin1::Array bits = readArray(neighbourBitsOffset, sizeof(uint64_t));
    data.neighbourBits.resize(bits.count);
    for (size_t i = 0; i < bits.count; ++i) {
        data.neighbourBits[i] = Bin1::readLittleEndian<uint64_t>(bytes, bits.offset + i * sizeof(uint64_t));
    }
    const Bin1::Array clearance = readArray(neighbourClearanceOffset, sizeof(uint16_t));
    data.neighbourClearance.resize(clearance.count);
    for (size_t i = 0; i < clearance.count; ++i) {
        data.neighbourClearance[i] = Bin1::readLittleEndian<uint16_t>(bytes, clearance.offset + i * sizeof(uint16_t));
    }
    validate(data);
    return data;
}

VoxelSpace::Data VoxelSpace::readFile(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("Could not open VOXL file for reading: " + path.string());
    }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    return read(bytes);
}

std::vector<uint8_t> VoxelSpace::write(const Data& data) {
    Bin1::Writer writer(dataRootSize);
    writer.put(0x00, data.versionType);
    writer.put(0x04, data.reserved);
    writer.put(neighbourBitWidthOffset, data.neighbourBitWidth);
    writer.put(neighbourCountOffset, data.neighbourCount);
    writer.appendArray(nodesOffset, data.nodes.size(), alignof(uint32_t), [&] {
        for (const uint32_t node : data.nodes) {
            writer.append(node);
        }
    });
    writer.appendArray(leavesOffset, data.leaves.size(), alignof(uint32_t), [&] {
        for (const Leaf& leaf : data.leaves) {
            writeLeaf(writer, leaf);
        }
    });
    writer.appendArray(neighbourBitsOffset, data.neighbourBits.size(), alignof(uint64_t), [&] {
        for (const uint64_t word : data.neighbourBits) {
            writer.append(word);
        }
    });
    writer.appendArray(neighbourClearanceOffset, data.neighbourClearance.size(), alignof(uint16_t), [&] {
        for (const uint16_t clearance : data.neighbourClearance) {
            writer.append(clearance);
        }
    });
    // Two segments: the relocations and an empty type ID list.
    std::vector<uint8_t> file = writer.finish(alignof(uint64_t), 2);
    Bin1::appendEmptyTypeSegment(file);
    return file;
}

void VoxelSpace::writeFile(const Data& data, const std::filesystem::path& path) {
    const std::vector<uint8_t> bytes = write(data);
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw std::runtime_error("Could not open VOXL file for writing: " + path.string());
    }
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw std::runtime_error("Failed to write VOXL file: " + path.string());
    }
}

void VoxelSpace::validate(const Data& data) {
    for (size_t i = 0; i < data.nodes.size(); ++i) {
        const uint32_t node = data.nodes[i];
        if (isLeaf(node)) {
            if ((node & nodeValueMask) >= data.leaves.size()) {
                throw std::runtime_error("VOXL node " + std::to_string(i) + " refers to a leaf that does not exist.");
            }
        } else if (!isBlocked(node)) {
            if (node <= i || static_cast<size_t>(node) + 8 > data.nodes.size()) {
                throw std::runtime_error("VOXL node " + std::to_string(i) + " refers to children that do not exist.");
            }
        }
    }
    if (data.neighbourClearance.size() != data.neighbourCount) {
        throw std::runtime_error("VOXL has a different number of neighbours and neighbour clearances.");
    }
    if (data.neighbourCount != 0) {
        if (data.neighbourBitWidth == 0 || data.neighbourBitWidth > 32 ||
            static_cast<uint64_t>(data.neighbourCount) * data.neighbourBitWidth >
                static_cast<uint64_t>(data.neighbourBits.size()) * 64) {
            throw std::runtime_error("VOXL neighbour bits are too few for its neighbours.");
        }
    }
    for (size_t i = 0; i < data.leaves.size(); ++i) {
        const Leaf& leaf = data.leaves[i];
        if (leaf.cellSizePow2 > 15 ||
            static_cast<uint64_t>(leaf.firstNeighbour) + leaf.neighbourCount > data.neighbourCount) {
            throw std::runtime_error("VOXL leaf " + std::to_string(i) + " is invalid.");
        }
    }
}

VoxelSpace::Grid::Grid(const glm::uvec3 size) : size(size) {
    const uint64_t count = static_cast<uint64_t>(size.x) * size.y * size.z;
    if (size.x > 0xffff || size.y > 0xffff || size.z > 0xffff || count > maximumGridVoxels) {
        throw std::length_error("A voxel space of " + std::to_string(size.x) + " x " + std::to_string(size.y) + " x " +
            std::to_string(size.z) + " voxels is too large; use larger voxels.");
    }
    cells.assign(static_cast<size_t>(count), 0);
}

double VoxelSpace::GridComparison::agreement() const {
    return voxels == 0 ? 1.0
                       : static_cast<double>(voxels - freeOnlyInFirst - freeOnlyInSecond) / static_cast<double>(voxels);
}

double VoxelSpace::GridComparison::freeOverlap() const {
    const size_t freeInEither = freeInBoth + freeOnlyInFirst + freeOnlyInSecond;
    return freeInEither == 0 ? 1.0 : static_cast<double>(freeInBoth) / static_cast<double>(freeInEither);
}

VoxelSpace::GridComparison VoxelSpace::compare(const Grid& first, const Grid& second) {
    if (first.size != second.size) {
        throw std::invalid_argument("VOXL grids of different sizes can't be compared.");
    }
    GridComparison comparison;
    comparison.voxels = first.cells.size();
    for (size_t i = 0; i < first.cells.size(); ++i) {
        const bool firstFree = first.cells[i] == 0;
        const bool secondFree = second.cells[i] == 0;
        comparison.freeInBoth += firstFree && secondFree;
        comparison.freeOnlyInFirst += firstFree && !secondFree;
        comparison.freeOnlyInSecond += !firstFree && secondFree;
    }
    return comparison;
}

size_t VoxelSpace::Grid::blockedCount() const {
    return static_cast<size_t>(std::ranges::count_if(cells, [](const uint8_t cell) { return cell != 0; }));
}

void VoxelSpace::voxelize(Grid& grid, const std::span<const std::array<glm::vec3, 3>> triangles) {
    const glm::vec3 halfSize(0.5f);
    const glm::ivec3 last = glm::ivec3(grid.size) - 1;
    for (const std::array<glm::vec3, 3>& triangle : triangles) {
        const glm::vec3 lower = glm::min(triangle[0], glm::min(triangle[1], triangle[2]));
        const glm::vec3 upper = glm::max(triangle[0], glm::max(triangle[1], triangle[2]));
        if (!std::isfinite(lower.x) || !std::isfinite(lower.y) || !std::isfinite(lower.z) || !std::isfinite(upper.x) ||
            !std::isfinite(upper.y) || !std::isfinite(upper.z)) {
            continue;
        }
        const glm::ivec3 from = glm::max(glm::ivec3(glm::floor(glm::max(lower, glm::vec3(-1.0f)))), glm::ivec3(0));
        const glm::ivec3 to =
            glm::min(glm::ivec3(glm::floor(glm::min(upper, glm::vec3(grid.size) + glm::vec3(1.0f)))), last);
        for (int z = from.z; z <= to.z; ++z) {
            for (int y = from.y; y <= to.y; ++y) {
                for (int x = from.x; x <= to.x; ++x) {
                    if (grid.blocked(x, y, z)) {
                        continue;
                    }
                    if (triangleTouchesBox(glm::vec3(x, y, z) + halfSize, halfSize, triangle)) {
                        grid.setBlocked(x, y, z);
                    }
                }
            }
        }
    }
}

VoxelSpace::Grid VoxelSpace::gridFromData(const Data& data, const glm::uvec3 size) {
    Grid grid(size);
    std::ranges::fill(grid.cells, uint8_t{1});
    for (const Leaf& leaf : data.leaves) {
        const glm::uvec3 lower(leaf.x, leaf.y, leaf.z);
        const glm::uvec3 upper = glm::min(lower + glm::uvec3(leaf.size()), size);
        for (uint32_t z = lower.z; z < upper.z; ++z) {
            for (uint32_t y = lower.y; y < upper.y; ++y) {
                for (uint32_t x = lower.x; x < upper.x; ++x) {
                    grid.setBlocked(x, y, z, false);
                }
            }
        }
    }
    return grid;
}

VoxelSpace::Data VoxelSpace::build(const Grid& grid) {
    const glm::uvec3 size = grid.size;
    Data data;
    if (size.x == 0 || size.y == 0 || size.z == 0) {
        data.nodes.push_back(blockedFlag);
        return data;
    }
    const uint32_t root = std::bit_ceil(std::max({size.x, size.y, size.z}));

    // The octree, breadth first.
    struct Cube {
        glm::uvec3 corner;
        uint32_t side;
    };
    std::vector<Cube> cubes = {{glm::uvec3(0), root}};
    std::vector<uint32_t> leafNodes;
    {
        const BlockedSums blocked(grid);
        data.nodes.push_back(0);
        for (size_t i = 0; i < cubes.size(); ++i) {
            const auto [corner, side] = cubes[i];
            if (corner.x >= size.x || corner.y >= size.y || corner.z >= size.z) {
                data.nodes[i] = blockedFlag;
                continue;
            }
            const glm::uvec3 upper = glm::min(corner + glm::uvec3(side), size);
            const glm::u64vec3 span = glm::u64vec3(upper - corner);
            const uint64_t inside = span.x * span.y * span.z;
            const uint64_t blockedInside = blocked.count(corner, upper);
            if (blockedInside == inside) {
                data.nodes[i] = blockedFlag;
            } else if (blockedInside == 0 && inside == static_cast<uint64_t>(side) * side * side) {
                if (data.leaves.size() > nodeValueMask) {
                    throw std::length_error("The voxel space has too many leaves.");
                }
                data.nodes[i] = leafFlag | static_cast<uint32_t>(data.leaves.size());
                Leaf leaf;
                leaf.x = static_cast<uint16_t>(corner.x);
                leaf.y = static_cast<uint16_t>(corner.y);
                leaf.z = static_cast<uint16_t>(corner.z);
                leaf.cellSizePow2 = static_cast<uint8_t>(std::countr_zero(side));
                data.leaves.push_back(leaf);
                leafNodes.push_back(static_cast<uint32_t>(i));
            } else {
                if (cubes.size() + 8 > nodeValueMask) {
                    throw std::length_error("The voxel space has too many octree nodes.");
                }
                data.nodes[i] = static_cast<uint32_t>(cubes.size());
                const uint32_t half = side / 2;
                for (uint32_t child = 0; child < 8; ++child) {
                    cubes.push_back({corner + glm::uvec3(child & 1, (child >> 1) & 1, (child >> 2) & 1) * half, half});
                    data.nodes.push_back(0);
                }
            }
        }
    }
    cubes.clear();
    cubes.shrink_to_fit();

    // Clearance: how far each leaf's centre is from the nearest blocked voxel, and which way is away from it.
    if (grid.blockedCount() == 0) {
        for (Leaf& leaf : data.leaves) {
            leaf.clearanceVoxels = 0xff;
        }
    } else {
        const std::vector<int32_t> features = nearestBlocked(grid);
        for (Leaf& leaf : data.leaves) {
            const glm::uvec3 corner(leaf.x, leaf.y, leaf.z);
            const uint32_t side = leaf.size();
            const glm::vec3 center = glm::vec3(corner) + glm::vec3(static_cast<float>(side) * 0.5f);
            // The voxels around the centre: the leaf itself, or the eight that meet at its centre.
            const glm::uvec3 first = side == 1 ? corner : corner + glm::uvec3(side / 2 - 1);
            const uint32_t count = side == 1 ? 1 : 2;
            float nearest = std::numeric_limits<float>::max();
            glm::vec3 away(0.0f);
            for (uint32_t dz = 0; dz < count; ++dz) {
                for (uint32_t dy = 0; dy < count; ++dy) {
                    for (uint32_t dx = 0; dx < count; ++dx) {
                        const int32_t feature = features[grid.index(first.x + dx, first.y + dy, first.z + dz)];
                        if (feature == noFeature) {
                            continue;
                        }
                        const size_t index = static_cast<size_t>(feature);
                        const glm::vec3 blockedCenter =
                            glm::vec3(static_cast<float>(index % size.x), static_cast<float>(index / size.x % size.y),
                                static_cast<float>(index / (static_cast<size_t>(size.x) * size.y))) +
                            glm::vec3(0.5f);
                        const glm::vec3 delta = center - blockedCenter;
                        if (const float distance = glm::length(delta); distance < nearest) {
                            nearest = distance;
                            away = delta;
                        }
                    }
                }
            }
            leaf.clearanceVoxels = static_cast<uint8_t>(std::clamp(static_cast<long>(std::lround(nearest)), 1L, 255L));
            leaf.clearanceDir = encodeDirection(away);
        }
    }

    // Neighbours: the leaves touching each face.
    std::vector<int32_t> leafAt(grid.cells.size(), -1);
    for (size_t i = 0; i < data.leaves.size(); ++i) {
        const Leaf& leaf = data.leaves[i];
        for (uint32_t z = leaf.z; z < leaf.z + leaf.size(); ++z) {
            for (uint32_t y = leaf.y; y < leaf.y + leaf.size(); ++y) {
                for (uint32_t x = leaf.x; x < leaf.x + leaf.size(); ++x) {
                    leafAt[grid.index(x, y, z)] = static_cast<int32_t>(i);
                }
            }
        }
    }
    std::vector<std::vector<uint32_t>> neighbours(data.leaves.size());
    std::vector<uint32_t> faceLeaves;
    for (size_t i = 0; i < data.leaves.size(); ++i) {
        const Leaf& leaf = data.leaves[i];
        const glm::ivec3 corner(leaf.x, leaf.y, leaf.z);
        const int side = static_cast<int>(leaf.size());
        for (const auto [axis, sign] : faces) {
            const int layer = sign > 0 ? corner[axis] + side : corner[axis] - 1;
            if (layer < 0 || layer >= static_cast<int>(size[axis])) {
                continue;
            }
            const auto [u, v] = faceAxes(axis);
            faceLeaves.clear();
            glm::ivec3 cell;
            cell[axis] = layer;
            for (int a = 0; a < side; ++a) {
                cell[u] = corner[u] + a;
                int32_t previous = -1;
                for (int b = 0; b < side; ++b) {
                    cell[v] = corner[v] + b;
                    const int32_t other = leafAt[grid.index(cell.x, cell.y, cell.z)];
                    if (other >= 0 && other != previous) {
                        faceLeaves.push_back(static_cast<uint32_t>(other));
                    }
                    previous = other;
                }
            }
            std::ranges::sort(faceLeaves);
            faceLeaves.erase(std::ranges::unique(faceLeaves).begin(), faceLeaves.end());
            const auto position = [&](const uint32_t other) {
                const Leaf& neighbour = data.leaves[other];
                const std::array<uint16_t, 3> coordinates = {neighbour.x, neighbour.y, neighbour.z};
                return std::pair(coordinates[u], coordinates[v]);
            };
            std::ranges::sort(
                faceLeaves, [&](const uint32_t a, const uint32_t b) { return position(a) < position(b); });
            neighbours[i].insert(neighbours[i].end(), faceLeaves.begin(), faceLeaves.end());
        }
        if (neighbours[i].size() > 0xffff) {
            throw std::length_error("A voxel space leaf has too many neighbours.");
        }
    }
    leafAt.clear();
    leafAt.shrink_to_fit();

    // As in the game's VOXL, the lists go in descending Morton order of the leaves' corners: the reverse of a
    // depth-first walk of the octree.
    uint64_t total = 0;
    for (const auto& list : neighbours) {
        total += list.size();
    }
    if (total > std::numeric_limits<uint32_t>::max()) {
        throw std::length_error("The voxel space has too many neighbours.");
    }
    data.neighbourCount = static_cast<uint32_t>(total);
    data.neighbourBitWidth = static_cast<uint32_t>(std::bit_width(std::max<size_t>(data.nodes.size() - 1, 1)));
    data.neighbourBits.assign(static_cast<size_t>((total * data.neighbourBitWidth + 127) / 64), 0);
    data.neighbourClearance.reserve(static_cast<size_t>(total));
    const auto morton = [](const Leaf& leaf) {
        uint64_t key = 0;
        for (uint32_t b = 0; b < 16; ++b) {
            key |= static_cast<uint64_t>((leaf.x >> b) & 1) << (3 * b) |
                static_cast<uint64_t>((leaf.y >> b) & 1) << (3 * b + 1) |
                static_cast<uint64_t>((leaf.z >> b) & 1) << (3 * b + 2);
        }
        return key;
    };
    std::vector<std::pair<uint64_t, uint32_t>> listOrder;
    listOrder.reserve(data.leaves.size());
    for (size_t i = 0; i < data.leaves.size(); ++i) {
        listOrder.emplace_back(morton(data.leaves[i]), static_cast<uint32_t>(i));
    }
    std::ranges::sort(listOrder, std::greater{});
    uint64_t bit = 0;
    for (const uint32_t i : listOrder | std::views::values) {
        Leaf& leaf = data.leaves[i];
        leaf.firstNeighbour = static_cast<uint32_t>(data.neighbourClearance.size());
        leaf.neighbourCount = static_cast<uint16_t>(neighbours[i].size());
        for (const uint32_t other : neighbours[i]) {
            const uint64_t node = leafNodes[other];
            const size_t word = static_cast<size_t>(bit / 64);
            const uint32_t offset = static_cast<uint32_t>(bit % 64);
            data.neighbourBits[word] |= node << offset;
            if (offset + data.neighbourBitWidth > 64) {
                data.neighbourBits[word + 1] |= node >> (64 - offset);
            }
            bit += data.neighbourBitWidth;
            // The narrower of the two leaves' clearances: what is known to be free on the way between them.
            const uint16_t clearance = std::min(leaf.clearanceVoxels, data.leaves[other].clearanceVoxels);
            data.neighbourClearance.push_back(static_cast<uint16_t>(clearance | clearance << 8));
        }
    }
    return data;
}

uint16_t VoxelSpace::encodeDirection(const glm::vec3& direction) {
    const float sum = std::abs(direction.x) + std::abs(direction.y) + std::abs(direction.z);
    if (!(sum > 0.0f) || !std::isfinite(sum)) {
        return noDirection;
    }
    const glm::vec3 n = direction / sum;
    glm::vec2 p(n.x, n.y);
    if (n.z < 0.0f) {
        p = glm::vec2((1.0f - std::abs(n.y)) * signNotZero(n.x), (1.0f - std::abs(n.x)) * signNotZero(n.y));
    }
    const auto toByte = [](const float value) {
        return static_cast<uint16_t>(std::clamp(std::lround((value + 1.0f) * 127.5f), 0L, 255L));
    };
    return static_cast<uint16_t>(toByte(p.x) | toByte(p.y) << 8);
}

glm::vec3 VoxelSpace::decodeDirection(const uint16_t encoded) {
    glm::vec2 p(static_cast<float>(encoded & 0xff) / 127.5f - 1.0f, static_cast<float>(encoded >> 8) / 127.5f - 1.0f);
    const float z = 1.0f - std::abs(p.x) - std::abs(p.y);
    if (z < 0.0f) {
        p = glm::vec2((1.0f - std::abs(p.y)) * signNotZero(p.x), (1.0f - std::abs(p.x)) * signNotZero(p.y));
    }
    const glm::vec3 direction(p, z);
    const float length = glm::length(direction);
    return length > 0.0f ? direction / length : glm::vec3(0.0f, 0.0f, 1.0f);
}

glm::uvec3 VoxelSpace::Placement::gridSize() const {
    if (!(voxelSize > 0.0f)) {
        return glm::uvec3(0);
    }
    const glm::vec3 cells = glm::ceil(glm::max(globalSize, glm::vec3(0.0f)) / voxelSize - glm::vec3(1e-3f));
    return glm::uvec3(glm::max(cells, glm::vec3(0.0f)));
}

glm::mat4 VoxelSpace::Placement::voxelToWorld() const {
    return glm::scale(glm::translate(objectToWorld, -0.5f * globalSize), glm::vec3(voxelSize));
}

VoxelSpace::Placement VoxelSpace::defaultPlacement(const Data& data) {
    Placement placement;
    placement.globalSize = glm::vec3(data.leafExtent()) * placement.voxelSize;
    return placement;
}

std::vector<std::array<glm::vec3, 3>> VoxelSpace::trianglesInVoxels(
    const std::span<const std::array<glm::vec3, 3>> triangles, const Placement& placement) {
    const glm::mat4 toVoxels = glm::inverse(placement.voxelToWorld());
    const glm::vec3 lowest(-1.0f);
    const glm::vec3 highest = glm::vec3(placement.gridSize()) + glm::vec3(1.0f);
    std::vector<std::array<glm::vec3, 3>> result;
    for (const std::array<glm::vec3, 3>& triangle : triangles) {
        std::array<glm::vec3, 3> moved;
        for (int corner = 0; corner < 3; ++corner) {
            moved[corner] = glm::vec3(toVoxels * glm::vec4(triangle[corner], 1.0f));
        }
        const glm::vec3 lower = glm::min(moved[0], glm::min(moved[1], moved[2]));
        const glm::vec3 upper = glm::max(moved[0], glm::max(moved[1], moved[2]));
        if (glm::all(glm::lessThanEqual(lower, highest)) && glm::all(glm::greaterThanEqual(upper, lowest))) {
            result.push_back(moved);
        }
    }
    return result;
}

uint32_t VoxelSpace::rootSize(const Data& data) {
    if (data.nodes.empty()) {
        return 0;
    }
    // The depth of the first leaf found: each leaf's side times two to its depth is the root's side.
    std::vector<std::pair<uint32_t, uint32_t>> stack = {{0, 0}};
    while (!stack.empty()) {
        const auto [node, depth] = stack.back();
        stack.pop_back();
        const uint32_t value = data.nodes[node];
        if (isLeaf(value)) {
            const uint32_t pow2 = data.leaves[value & nodeValueMask].cellSizePow2 + depth;
            return pow2 < 32 ? 1u << pow2 : 0;
        }
        if (isBlocked(value) || depth > 30) {
            continue;
        }
        for (uint32_t child = 0; child < 8; ++child) {
            stack.emplace_back(value + child, depth + 1);
        }
    }
    return 0;
}

VoxelSpace::Summary VoxelSpace::summarize(const Data& data) {
    Summary summary;
    summary.nodes = data.nodes.size();
    summary.leaves = data.leaves.size();
    summary.neighbours = data.neighbourCount;
    summary.blockedNodes = static_cast<size_t>(std::ranges::count_if(data.nodes, isBlocked));
    for (const Leaf& leaf : data.leaves) {
        summary.freeVoxels += static_cast<size_t>(leaf.size()) * leaf.size() * leaf.size();
    }
    summary.rootSize = rootSize(data);
    summary.extent = data.leafExtent();
    return summary;
}

std::string VoxelSpace::voxlPath(std::string_view scenePath, const std::string_view entityName) {
    if (scenePath.starts_with('[')) {
        scenePath.remove_prefix(1);
        if (const size_t end = scenePath.find(']'); end != std::string_view::npos) {
            scenePath = scenePath.substr(0, end);
        }
    }
    constexpr std::string_view extension = ".entity";
    if (entityName.empty() || !scenePath.ends_with(extension)) {
        return {};
    }
    std::string path = "[" + std::string(scenePath.substr(0, scenePath.size() - extension.size())) + "_" +
        std::string(entityName) + ".voxelspace].pc_voxl";
    std::ranges::transform(
        path, path.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return path;
}

std::string VoxelSpace::metaJson(const std::string& ioiPath, const std::string& hash, const size_t size) {
    std::ostringstream json;
    json << R"({"hash_value":")" << hash << R"(","hash_path":")" << ioiPath << R"(","hash_offset":0,"hash_size":)"
         << 0x80000000u + static_cast<uint32_t>(size)
         << R"(,"hash_resource_type":"VOXL","hash_reference_table_size":0,"hash_reference_table_dummy":0,)"
         << R"("hash_size_final":)" << size << R"(,"hash_size_in_memory":)" << size
         << R"(,"hash_size_in_video_memory":0,"hash_reference_data":[]})";
    return json.str();
}

std::string VoxelSpace::metadataJson(const std::string& ioiPath) {
    return R"({"id":")" + ioiPath + R"(","type":"VOXL","references":[]})";
}
