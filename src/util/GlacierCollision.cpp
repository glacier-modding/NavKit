#include "../../include/NavKit/util/GlacierCollision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <set>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>

namespace GlacierCollision {
    namespace {
        using std::string_view_literals::operator""sv;

        constexpr uint32_t convexMeshes = 1;
        constexpr uint32_t triangleMeshes = 2;
        constexpr uint32_t primitives = 4;
        constexpr uint32_t shatters = 144;
        constexpr size_t headerSize = 19; // all that an ALOC without shapes has
        constexpr size_t firstShape = 23;

        class Reader {
        public:
            Reader(const uint8_t* data, const size_t size) : data(data), size(size) {}

            template <typename T> T read() {
                T value;
                std::memcpy(&value, take(sizeof(T)), sizeof(T));
                return value;
            }

            uint32_t readBigEndian() {
                const uint8_t* bytes = take(4);
                return static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
                    static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
            }

            glm::vec3 readVec3() {
                const auto x = read<float>();
                const auto y = read<float>();
                const auto z = read<float>();
                return {x, y, z};
            }

            glm::quat readQuat() {
                const auto x = read<float>();
                const auto y = read<float>();
                const auto z = read<float>();
                const auto w = read<float>();
                return {w, x, y, z};
            }

            void skip(const uint64_t length) {
                take(length);
            }

            [[nodiscard]] bool startsWith(const std::string_view text) const {
                return text.size() <= size - offset && std::memcmp(data + offset, text.data(), text.size()) == 0;
            }

            void expect(const std::string_view text) {
                if (!startsWith(text)) {
                    throw std::runtime_error("ALOC data is not laid out as expected");
                }
                offset += text.size();
            }

            void skipString() {
                const auto* end = static_cast<const uint8_t*>(std::memchr(data + offset, 0, size - offset));
                if (end == nullptr) {
                    throw std::runtime_error("ALOC data ends early");
                }
                offset = static_cast<size_t>(end - data) + 1;
            }

            const uint8_t* take(const uint64_t length) {
                if (length > size - offset) {
                    throw std::runtime_error("ALOC data ends early");
                }
                const uint8_t* start = data + offset;
                offset += static_cast<size_t>(length);
                return start;
            }

            [[nodiscard]] bool atEnd() const {
                return offset == size;
            }

        private:
            const uint8_t* data;
            size_t size;
            size_t offset = 0;
        };

        void addVertex(Shape& shape, const glm::vec3& vertex) {
            shape.positions.insert(shape.positions.end(), {vertex.x, vertex.y, vertex.z});
        }

        glm::vec3 vertexOf(const Shape& shape, const uint32_t index) {
            return {shape.positions[index * 3], shape.positions[index * 3 + 1], shape.positions[index * 3 + 2]};
        }

        glm::mat4 placement(const glm::vec3& position, const glm::quat& rotation) {
            const float length = glm::length(rotation);
            glm::mat4 matrix = length > 0 ? glm::mat4_cast(rotation / length) : glm::mat4(1.0f);
            matrix[3] = glm::vec4(position, 1.0f);
            return matrix;
        }

        void place(Shape& shape, const glm::mat4& matrix) {
            for (size_t i = 0; i < shape.positions.size(); i += 3) {
                const glm::vec4 vertex =
                    matrix * glm::vec4(shape.positions[i], shape.positions[i + 1], shape.positions[i + 2], 1.0f);
                shape.positions[i] = vertex.x;
                shape.positions[i + 1] = vertex.y;
                shape.positions[i + 2] = vertex.z;
            }
        }

        /// The data between a cooked convex mesh's hull and its end: its bounds, mass and, for large ones, its map from
        /// directions to vertices.
        void skipConvexMeshEnd(Reader& reader) {
            reader.skip(4 + 6 * 4); // A zero and the bounds.
            reader.skip(4 + 9 * 4 + 3 * 4); // The mass, inertia and centre of mass.
            if (reader.read<float>() == 1.0f) {
                reader.skip(24); // "ICE", 1, "SUPM" and "ICE", 1, "GAUS" with their versions.
                reader.skip(4);
                reader.skip(static_cast<uint64_t>(reader.read<uint32_t>()) * 2);
                reader.expect("ICE\1VALE"sv);
                reader.skip(4);
                const auto vertices = reader.read<uint32_t>();
                const auto adjacentVertices = reader.read<uint32_t>();
                const auto maxIndex = reader.read<uint32_t>();
                reader.skip(static_cast<uint64_t>(vertices) * (maxIndex <= 0xFF ? 1 : 2));
                reader.skip(adjacentVertices);
            }
            reader.skip(4 * 4); // The radius and extents.
        }

        Shape readConvexMesh(Reader& reader, const bool placed) {
            Shape shape;
            shape.layer = reader.read<uint32_t>();
            reader.skip(4);
            const glm::vec3 position = reader.readVec3();
            const glm::quat rotation = reader.readQuat();
            reader.expect("NXS\1"sv);
            reader.skip(12); // "VCXM" or "CVXM", its version and flags.
            while (reader.startsWith("ICE\1"sv)) {
                reader.skip(12);
            }
            const auto vertexCount = reader.read<uint32_t>();
            const auto edges = reader.read<uint32_t>();
            const uint32_t edgeCount = edges & 0x7FFF;
            const bool hasEdgeData = (edges & 0x8000) != 0;
            const auto polygonCount = reader.read<uint32_t>();
            const auto cornerCount = reader.read<uint32_t>();
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex) {
                addVertex(shape, reader.readVec3());
            }
            struct Polygon {
                glm::vec3 normal;
                size_t firstCorner;
                size_t corners;
            };
            std::vector<Polygon> polygons;
            for (uint32_t polygon = 0; polygon < polygonCount; ++polygon) {
                const glm::vec3 normal = reader.readVec3();
                reader.skip(4); // The plane's distance.
                const auto firstCorner = reader.read<uint16_t>();
                const auto corners = reader.read<uint8_t>();
                reader.skip(1);
                polygons.push_back({normal, firstCorner, corners});
            }
            const uint8_t* corners = reader.take(cornerCount);
            for (const auto& [normal, firstCorner, count] : polygons) {
                if (firstCorner + count > cornerCount) {
                    throw std::runtime_error("ALOC convex mesh has a polygon past its corners");
                }
                const uint8_t* polygon = corners + firstCorner;
                if (std::any_of(polygon, polygon + count, [&](const uint8_t index) { return index >= vertexCount; })) {
                    throw std::runtime_error("ALOC convex mesh has an index past its vertices");
                }
                for (size_t corner = 2; corner < count; ++corner) {
                    std::array<uint32_t, 3> triangle = {polygon[0], polygon[corner - 1], polygon[corner]};
                    const glm::vec3 a = vertexOf(shape, triangle[0]);
                    const glm::vec3 facing =
                        glm::cross(vertexOf(shape, triangle[1]) - a, vertexOf(shape, triangle[2]) - a);
                    if (glm::dot(facing, normal) < 0) {
                        std::swap(triangle[1], triangle[2]);
                    }
                    shape.indices.insert(shape.indices.end(), triangle.begin(), triangle.end());
                }
            }
            reader.skip(static_cast<uint64_t>(edgeCount) * 2 + static_cast<uint64_t>(vertexCount) * 3);
            if (hasEdgeData) {
                reader.skip(static_cast<uint64_t>(edgeCount) * 8);
            }
            skipConvexMeshEnd(reader);
            // The convex meshes of an ALOC's own list are in its space already; those of a piece that shatters are not.
            if (placed) {
                place(shape, placement(position, rotation));
            }
            return shape;
        }

        /// The data between a cooked triangle mesh's triangles and its end, for ray casts and the GPU.
        void skipTriangleMeshEnd(
            Reader& reader, const uint32_t flags, const uint64_t triangles, const uint64_t indexSize) {
            constexpr uint32_t hasMaterials = 1;
            constexpr uint32_t hasFaceRemap = 2;
            constexpr uint32_t hasAdjacencies = 16;
            constexpr uint32_t hasGpuData = 32;
            if ((flags & hasMaterials) != 0) {
                reader.skip(triangles * 2);
            }
            if ((flags & hasFaceRemap) != 0) {
                const auto maxId = reader.read<uint32_t>();
                reader.skip(triangles * (maxId <= 0xFF ? 1 : maxId <= 0xFFFF ? 2 : 4));
            }
            if ((flags & hasAdjacencies) != 0) {
                reader.skip(triangles * 3 * 4);
            }
            reader.expect("BV4"sv);
            reader.skip(1);
            // HITMAN 3's version is 1, big-endian, and 007 First Light's is 3, little-endian.
            const auto version = reader.read<uint32_t>();
            const bool isBigEndian = version == 0x01000000;
            if (!isBigEndian && version != 3) {
                throw std::runtime_error("ALOC triangle mesh has an unknown BV4 version");
            }
            reader.skip(4 * 4 + 4 + 6 * 4); // The tree's bounds and quantization.
            if (isBigEndian) {
                reader.skip(static_cast<uint64_t>(reader.readBigEndian()) * 16);
            } else {
                const bool isQuantized = reader.read<uint32_t>() != 0;
                reader.skip(static_cast<uint64_t>(reader.read<uint32_t>()) * (isQuantized ? 16 : 28));
            }
            reader.skip(4 + 6 * 4); // The epsilon and bounds.
            reader.skip(reader.read<uint32_t>());
            if ((flags & hasGpuData) != 0) {
                reader.skip(triangles * 3 * indexSize + triangles * 4 * 4 + triangles * 4);
                reader.skip(8 + 4 * 4 + 4); // "BV32", its version, the bounds and what the tree starts with.
                if (isBigEndian) {
                    // No ALOC of HITMAN 3 is known to have this.
                    throw std::runtime_error("ALOC triangle mesh has GPU data of an unknown layout");
                }
                const auto nodes = reader.read<uint32_t>();
                for (uint32_t node = 0; node < nodes; ++node) {
                    reader.skip(static_cast<uint64_t>(reader.read<uint32_t>()) * (4 + 16 + 16));
                }
            }
        }

        Shape readTriangleMesh(Reader& reader) {
            constexpr uint32_t has8BitIndices = 4;
            constexpr uint32_t has16BitIndices = 8;
            Shape shape;
            shape.layer = reader.read<uint32_t>();
            reader.skip(4);
            reader.expect("NXS\1MESH"sv);
            reader.skip(4 + 4); // The version and which structure ray casts use.
            const auto flags = reader.read<uint32_t>();
            const auto vertices = reader.read<uint32_t>();
            const auto triangles = reader.read<uint32_t>();
            for (uint32_t vertex = 0; vertex < vertices; ++vertex) {
                addVertex(shape, reader.readVec3());
            }
            const int indexSize = (flags & has8BitIndices) != 0 ? 1 : (flags & has16BitIndices) != 0 ? 2 : 4;
            for (uint64_t corner = 0; corner < static_cast<uint64_t>(triangles) * 3; ++corner) {
                const uint32_t index = indexSize == 1 ? reader.read<uint8_t>()
                    : indexSize == 2                  ? reader.read<uint16_t>()
                                                      : reader.read<uint32_t>();
                if (index >= vertices) {
                    throw std::runtime_error("ALOC triangle mesh has an index past its vertices");
                }
                shape.indices.push_back(index);
            }
            skipTriangleMeshEnd(reader, flags, triangles, indexSize);
            return shape;
        }

        Shape box(const glm::vec3& halfSize) {
            Shape shape;
            for (int corner = 0; corner < 8; ++corner) {
                addVertex(shape,
                    {(corner & 4) != 0 ? halfSize.x : -halfSize.x, (corner & 2) != 0 ? halfSize.y : -halfSize.y,
                        (corner & 1) != 0 ? halfSize.z : -halfSize.z});
            }
            shape.indices = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4,
                1, 5, 7, 1, 7, 3};
            return shape;
        }

        /// A capsule along the X axis, or a sphere when @p halfLength is 0.
        Shape capsule(const float radius, const float halfLength) {
            constexpr uint32_t segments = 32;
            constexpr uint32_t rings = 16; // from pole to pole
            Shape shape;
            addVertex(shape, {-halfLength - radius, 0, 0});
            // The ring around the middle is there twice, at each end of the cylinder.
            std::vector<std::pair<float, float>> ringsAlongX; // x and radius
            for (uint32_t ring = 1; ring < rings; ++ring) {
                const float angle = std::numbers::pi_v<float> * static_cast<float>(ring) / rings;
                const float x = -std::cos(angle) * radius;
                const float ringRadius = std::sin(angle) * radius;
                if (ring <= rings / 2) {
                    ringsAlongX.emplace_back(x - halfLength, ringRadius);
                }
                if (ring >= rings / 2 && (ring > rings / 2 || halfLength > 0)) {
                    ringsAlongX.emplace_back(x + halfLength, ringRadius);
                }
            }
            for (const auto& [x, ringRadius] : ringsAlongX) {
                for (uint32_t segment = 0; segment < segments; ++segment) {
                    const float angle = 2 * std::numbers::pi_v<float> * static_cast<float>(segment) / segments;
                    addVertex(shape, {x, std::cos(angle) * ringRadius, std::sin(angle) * ringRadius});
                }
            }
            addVertex(shape, {halfLength + radius, 0, 0});
            const auto ringCount = static_cast<uint32_t>(ringsAlongX.size());
            const uint32_t last = 1 + ringCount * segments;
            const auto at = [](const uint32_t ring, const uint32_t segment) {
                return 1 + ring * segments + segment % segments;
            };
            for (uint32_t segment = 0; segment < segments; ++segment) {
                shape.indices.insert(shape.indices.end(), {0, at(0, segment + 1), at(0, segment)});
                for (uint32_t ring = 0; ring + 1 < ringCount; ++ring) {
                    shape.indices.insert(shape.indices.end(),
                        {at(ring, segment), at(ring, segment + 1), at(ring + 1, segment + 1), at(ring, segment),
                            at(ring + 1, segment + 1), at(ring + 1, segment)});
                }
                shape.indices.insert(
                    shape.indices.end(), {last, at(ringCount - 1, segment), at(ringCount - 1, segment + 1)});
            }
            return shape;
        }

        Shape readPrimitive(Reader& reader) {
            Shape shape;
            if (reader.startsWith("BOX\0"sv)) {
                reader.skip(4);
                shape = box(reader.readVec3());
            } else if (reader.startsWith("SPH\0"sv)) {
                reader.skip(4);
                shape = capsule(reader.read<float>(), 0);
            } else {
                reader.expect("CAP\0"sv);
                const auto radius = reader.read<float>();
                shape = capsule(radius, reader.read<float>());
            }
            shape.layer = static_cast<uint32_t>(reader.read<uint64_t>());
            const glm::vec3 position = reader.readVec3();
            place(shape, placement(position, reader.readQuat()));
            return shape;
        }

        void readPrimitives(Reader& reader, std::vector<Shape>& shapes) {
            reader.expect("ICP\0"sv);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                shapes.push_back(readPrimitive(reader));
            }
        }

        void readConvexMeshes(Reader& reader, std::vector<Shape>& shapes, const bool placed) {
            reader.expect("CVX\0"sv);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                shapes.push_back(readConvexMesh(reader, placed));
            }
        }

        /// A piece of what shatters: its bone, the bone of the piece it is a part of, and its shapes.
        struct Piece {
            uint32_t bone = 0;
            uint32_t parent = 0;
            std::vector<Shape> shapes;
        };

        /// @p beforeEffect and @p afterShapes are the sizes of what the games have at those places. Throws when the
        /// pieces don't end with the data, as only one of the two layouts does.
        std::vector<Piece> readPieces(
            const std::vector<uint8_t>& data, const size_t beforeEffect, const size_t afterShapes) {
            Reader reader(data.data(), data.size());
            reader.skip(firstShape);
            const auto count = reader.read<uint32_t>();
            std::vector<Piece> pieces;
            for (uint32_t index = 0; index < count; ++index) {
                Piece piece;
                piece.bone = reader.read<uint32_t>();
                piece.parent = reader.read<uint32_t>();
                reader.skipString(); // The bone's name.
                reader.skip(beforeEffect);
                reader.skipString(); // The effect's path.
                reader.skip(static_cast<uint64_t>(reader.read<uint32_t>()) * 4); // The pieces it touches.
                const auto primitivesSize = reader.read<uint32_t>();
                const auto convexSize = reader.read<uint32_t>();
                if (primitivesSize > 0) {
                    Reader block(reader.take(primitivesSize), primitivesSize);
                    readPrimitives(block, piece.shapes);
                }
                if (convexSize > 0) {
                    Reader block(reader.take(convexSize), convexSize);
                    readConvexMeshes(block, piece.shapes, true);
                }
                reader.skip(afterShapes);
                pieces.push_back(std::move(piece));
            }
            if (!reader.atEnd()) {
                throw std::runtime_error("ALOC data has more than its pieces");
            }
            return pieces;
        }

        /// The shapes of what shatters while it is intact: of the pieces that aren't a part of another, or of the parts
        /// of one without shapes.
        std::vector<Shape> intactShapes(const std::vector<Piece>& pieces) {
            std::set<uint32_t> bones;
            for (const Piece& piece : pieces) {
                bones.insert(piece.bone);
            }
            std::vector<const Piece*> left;
            for (const Piece& piece : pieces) {
                if (!bones.contains(piece.parent) || piece.parent == piece.bone) {
                    left.push_back(&piece);
                }
            }
            std::vector<Shape> shapes;
            std::set<uint32_t> seen;
            for (size_t next = 0; next < left.size(); ++next) {
                const Piece& piece = *left[next];
                if (!seen.insert(piece.bone).second) {
                    continue;
                }
                if (!piece.shapes.empty()) {
                    shapes.insert(shapes.end(), piece.shapes.begin(), piece.shapes.end());
                    continue;
                }
                for (const Piece& part : pieces) {
                    if (part.parent == piece.bone) {
                        left.push_back(&part);
                    }
                }
            }
            return shapes;
        }
    } // namespace

    Collision parse(const std::vector<uint8_t>& data) {
        Reader reader(data.data(), data.size());
        const auto kinds = reader.read<uint32_t>();
        Collision collision;
        collision.type = reader.read<uint32_t>();
        reader.expect("ID"sv);
        reader.skip(4);
        reader.expect("PhysX"sv);
        if (kinds == 0 || data.size() == headerSize) {
            return collision;
        }
        if (kinds == shatters) {
            std::vector<Piece> pieces;
            try {
                pieces = readPieces(data, 12, 0); // HITMAN 3
            } catch (const std::runtime_error&) {
                pieces = readPieces(data, 20, 24); // 007 First Light
            }
            collision.shapes = intactShapes(pieces);
            return collision;
        }
        if ((kinds & ~(convexMeshes | triangleMeshes | primitives)) != 0) {
            throw std::runtime_error("ALOC data has shapes of an unknown kind, " + std::to_string(kinds));
        }
        if ((kinds & convexMeshes) != 0) {
            readConvexMeshes(reader, collision.shapes, false);
        }
        if ((kinds & triangleMeshes) != 0) {
            reader.expect("TRI\0"sv);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                collision.shapes.push_back(readTriangleMesh(reader));
            }
        }
        if ((kinds & primitives) != 0) {
            readPrimitives(reader, collision.shapes);
        }
        return collision;
    }
} // namespace GlacierCollision
