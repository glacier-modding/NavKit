#include "../../include/NavKit/util/AbsolutionCollision.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "../../include/NavKit/render/Mesh.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/AbsolutionResources.h"

namespace AbsolutionCollision {
    namespace {
        using std::string_view_literals::operator""sv;

        constexpr uint32_t convexMeshes = 1;
        constexpr uint32_t triangleMeshes = 2;
        constexpr uint32_t primitives = 4;

        constexpr std::string_view convexMeshesTag = "CVX\0"sv;
        constexpr std::string_view triangleMeshesTag = "TRI\0"sv;
        constexpr std::string_view primitivesTag = "ICP\0"sv;
        constexpr std::string_view convexMeshMagic = "NXS\1CVXM"sv;
        constexpr std::string_view triangleMeshMagic = "NXS\1MESH"sv;
        constexpr std::string_view convexHullTag = "CVHL"sv;

        class Reader {
        public:
            explicit Reader(const std::vector<uint8_t>& data) : data(data) {}

            template <typename T> T read() {
                T value;
                std::memcpy(&value, take(sizeof(T)), sizeof(T));
                return value;
            }

            void skip(const size_t length) {
                take(length);
            }

            [[nodiscard]] bool startsWith(const std::string_view text) const {
                return offset <= data.size() && text.size() <= data.size() - offset &&
                    std::memcmp(data.data() + offset, text.data(), text.size()) == 0;
            }

            void expect(const std::string_view text) {
                if (!startsWith(text)) {
                    throw std::runtime_error("ALOC data is not laid out as expected");
                }
                offset += text.size();
            }

            /// Moves to the next place the text is, or returns false when it is in no later place.
            bool seek(const std::string_view text) {
                const auto found =
                    std::search(data.begin() + static_cast<std::ptrdiff_t>(std::min(offset, data.size())), data.end(),
                        text.begin(), text.end());
                if (found == data.end()) {
                    return false;
                }
                offset = static_cast<size_t>(found - data.begin());
                return true;
            }

            /// Moves past the rest of a cooked mesh, whose size is not stored, to the next one's layer.
            void seekNextMesh(const std::string_view magic) {
                if (!seek(magic) || offset < 4) {
                    throw std::runtime_error("ALOC data ends early");
                }
                offset -= 4;
            }

        private:
            const uint8_t* take(const size_t length) {
                if (offset > data.size() || length > data.size() - offset) {
                    throw std::runtime_error("ALOC data ends early");
                }
                const uint8_t* start = data.data() + offset;
                offset += length;
                return start;
            }

            const std::vector<uint8_t>& data;
            size_t offset = 0;
        };

        void readPositions(Reader& reader, const uint32_t count, Shape& shape) {
            for (uint64_t value = 0; value < static_cast<uint64_t>(count) * 3; ++value) {
                shape.positions.push_back(reader.read<float>());
            }
        }

        void readIndices(Reader& reader, const uint32_t triangles, const size_t indexSize, Shape& shape) {
            for (uint64_t value = 0; value < static_cast<uint64_t>(triangles) * 3; ++value) {
                const uint32_t index = indexSize == 1 ? reader.read<uint8_t>()
                    : indexSize == 2                  ? reader.read<uint16_t>()
                                                      : reader.read<uint32_t>();
                if (index >= shape.positions.size() / 3) {
                    throw std::runtime_error("ALOC mesh has an index past its vertices");
                }
                shape.indices.push_back(index);
            }
        }

        Shape readConvexMesh(Reader& reader) {
            Shape shape;
            shape.layer = reader.read<uint32_t>();
            reader.expect(convexMeshMagic);
            if (!reader.seek(convexHullTag)) {
                throw std::runtime_error("ALOC convex mesh has no hull");
            }
            reader.skip(convexHullTag.size() + sizeof(uint32_t));
            const auto vertices = reader.read<uint32_t>();
            const auto triangles = reader.read<uint32_t>();
            reader.skip(4 * sizeof(uint32_t)); // The number of edges and polygons, and two sizes.
            readPositions(reader, vertices, shape);
            const auto maxIndex = reader.read<uint32_t>();
            readIndices(reader, triangles, maxIndex < 0x100 ? 1 : 2, shape);
            return shape;
        }

        Shape readTriangleMesh(Reader& reader) {
            constexpr uint32_t hasMaterials = 1;
            constexpr uint32_t has8BitIndices = 8;
            constexpr uint32_t has16BitIndices = 16;
            Shape shape;
            shape.layer = reader.read<uint32_t>();
            reader.expect(triangleMeshMagic);
            reader.skip(sizeof(uint32_t)); // The version.
            const auto flags = reader.read<uint32_t>();
            reader.skip(3 * sizeof(uint32_t)); // How the mesh was cooked.
            const auto vertices = reader.read<uint32_t>();
            const auto triangles = reader.read<uint32_t>();
            readPositions(reader, vertices, shape);
            readIndices(reader, triangles,
                (flags & has8BitIndices) != 0        ? 1
                    : (flags & has16BitIndices) != 0 ? 2
                                                     : 4,
                shape);
            if ((flags & hasMaterials) != 0) {
                reader.skip(static_cast<size_t>(triangles) * sizeof(uint16_t));
            }
            return shape;
        }

        Shape readPrimitive(Reader& reader) {
            // Half the size of the shape, or of the box around it, along each axis of its own space.
            std::array<float, 3> extents{};
            if (reader.startsWith("BOX\0"sv)) {
                reader.skip(4);
                for (float& extent : extents) {
                    extent = reader.read<float>();
                }
            } else if (reader.startsWith("SPH\0"sv)) {
                reader.skip(4);
                extents.fill(reader.read<float>());
            } else {
                reader.expect("CAP\0"sv);
                const auto radius = reader.read<float>();
                const auto height = reader.read<float>();
                extents = {radius, height / 2 + radius, radius};
            }
            Shape shape;
            shape.layer = reader.read<uint32_t>();
            std::array<float, 3> position{};
            for (float& value : position) {
                value = reader.read<float>();
            }
            float axes[3][3];
            for (auto& axis : axes) {
                for (float& value : axis) {
                    value = reader.read<float>();
                }
            }
            for (int corner = 0; corner < 8; ++corner) {
                const float local[3] = {(corner & 4) != 0 ? extents[0] : -extents[0],
                    (corner & 2) != 0 ? extents[1] : -extents[1], (corner & 1) != 0 ? extents[2] : -extents[2]};
                for (size_t column = 0; column < 3; ++column) {
                    shape.positions.push_back(position[column] + local[0] * axes[0][column] +
                        local[1] * axes[1][column] + local[2] * axes[2][column]);
                }
            }
            shape.indices = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4,
                1, 5, 7, 1, 7, 3};
            return shape;
        }

        /// Writes the shapes as a GLB with a mesh for the stairs and one for the rest.
        void writeGlb(const std::vector<Shape>& shapes, const std::string& name, const std::filesystem::path& path) {
            AbsolutionPrim::SubMesh rest;
            AbsolutionPrim::SubMesh stairs;
            rest.lodMask = stairs.lodMask = 0xFF;
            stairs.materialId = 1;
            for (const Shape& shape : shapes) {
                if (shape.layer == SHOT_ONLY_LAYER) {
                    continue;
                }
                AbsolutionPrim::SubMesh& mesh = STAIRS_LAYERS.contains(shape.layer) ? stairs : rest;
                const auto firstVertex = static_cast<uint32_t>(mesh.positions.size() / 3);
                mesh.positions.insert(mesh.positions.end(), shape.positions.begin(), shape.positions.end());
                for (const uint32_t index : shape.indices) {
                    mesh.indices.push_back(firstVertex + index);
                }
            }
            AbsolutionPrim::writeGlb({rest, stairs}, name, path, {},
                {{rest.materialId, COLLISION_MATERIAL_NAME}, {stairs.materialId, STAIRS_MATERIAL_NAME}});
        }
    } // namespace

    std::vector<Shape> parse(const std::vector<uint8_t>& data) {
        Reader reader(data);
        const auto kinds = reader.read<uint32_t>();
        reader.skip(sizeof(uint32_t)); // The collision type.
        reader.expect("ID"sv);
        reader.skip(sizeof(uint32_t));
        reader.expect("PhysX"sv);
        std::vector<Shape> shapes;
        if ((kinds & convexMeshes) != 0) {
            reader.expect(convexMeshesTag);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                if (index > 0) {
                    reader.seekNextMesh(convexMeshMagic);
                }
                shapes.push_back(readConvexMesh(reader));
            }
        }
        if ((kinds & triangleMeshes) != 0) {
            if (!reader.seek(triangleMeshesTag)) {
                throw std::runtime_error("ALOC data has no triangle meshes");
            }
            reader.expect(triangleMeshesTag);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                if (index > 0) {
                    reader.seekNextMesh(triangleMeshMagic);
                }
                shapes.push_back(readTriangleMesh(reader));
            }
        }
        if ((kinds & primitives) != 0) {
            if (!reader.seek(primitivesTag)) {
                throw std::runtime_error("ALOC data has no primitive shapes");
            }
            reader.expect(primitivesTag);
            const auto count = reader.read<uint32_t>();
            for (uint32_t index = 0; index < count; ++index) {
                shapes.push_back(readPrimitive(reader));
            }
        }
        return shapes;
    }

    ExtractResult extract(const std::filesystem::path& absolutionFolder, const std::set<std::string>& alocHashes,
        const std::filesystem::path& outputFolder) {
        std::set<uint64_t> ids;
        for (const std::string& alocHash : alocHashes) {
            if (const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(alocHash)) {
                ids.insert(*id);
            }
        }
        const std::map<uint64_t, AbsolutionResources::ResourceLocation> locations =
            AbsolutionResources::findResources(absolutionFolder, ids);
        std::filesystem::create_directories(outputFolder);
        ExtractResult result;
        for (const std::string& alocHash : alocHashes) {
            const std::optional<uint64_t> id = AbsolutionPrim::parsePrimHash(alocHash);
            const auto location = id ? locations.find(*id) : locations.end();
            if (location == locations.end() || location->second.type != "ALOC") {
                result.missing.push_back(alocHash + " (not in the install)");
                continue;
            }
            try {
                const std::vector<Shape> shapes = parse(AbsolutionResources::readResource(location->second));
                // What only stops shots is not walked on, so its GLB would be empty.
                if (std::ranges::all_of(shapes, [](const Shape& shape) { return shape.layer == SHOT_ONLY_LAYER; })) {
                    continue;
                }
                writeGlb(shapes, alocHash, outputFolder / (alocHash + ".glb"));
                ++result.written;
            } catch (const std::exception& error) {
                result.missing.push_back(alocHash + " (" + error.what() + ")");
            }
        }
        return result;
    }
} // namespace AbsolutionCollision
