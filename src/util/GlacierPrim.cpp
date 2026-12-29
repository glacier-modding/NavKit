#include "../../include/NavKit/util/GlacierPrim.h"

#include <array>
#include <cstring>
#include <stdexcept>

namespace GlacierPrim {
    namespace {
        template <typename T> T readAt(const std::vector<uint8_t>& data, const size_t offset) {
            if (offset > data.size() || sizeof(T) > data.size() - offset) {
                throw std::runtime_error("PRIM data ends early");
            }
            T value;
            std::memcpy(&value, data.data() + offset, sizeof(T));
            return value;
        }

        /// The size of the record that starts the mesh of an object and its sub mesh, with its bounds.
        constexpr size_t objectSize = 44;
        constexpr uint8_t highResolution = 8;

        /// Whether an object count and an object table's offset make sense for a header at @p headerOffset, which the
        /// table is before.
        bool objectTableFits(const uint32_t objects, const uint32_t table, const uint32_t headerOffset) {
            return objects > 0 && objects <= 4096 && table % 4 == 0 &&
                static_cast<uint64_t>(table) + 4ull * objects <= headerOffset;
        }

        SubMesh readObject(const std::vector<uint8_t>& data, const size_t offset, const bool isFirstLight,
            const bool isWeighted) {
            // 007 First Light has the mask before the properties, and in one record what HITMAN 3 has in two: the counts
            // and offsets of the vertices and indices, before how the positions are scaled.
            const auto properties = readAt<uint8_t>(data, offset + (isFirstLight ? 6 : 5));
            SubMesh mesh;
            mesh.lodMask = readAt<uint8_t>(data, offset + (isFirstLight ? 5 : 6));
            mesh.materialId = readAt<uint16_t>(data, offset + 10);
            const size_t scales = offset + objectSize + (isFirstLight ? 8 * 4 : 4);
            size_t counts = offset + objectSize;
            if (!isFirstLight) {
                constexpr uint32_t clothCage = 0x80;
                if ((readAt<uint32_t>(data, scales + 12 * 4) & clothCage) != 0) {
                    return {};
                }
                counts = readAt<uint32_t>(data, readAt<uint32_t>(data, offset + objectSize)) + objectSize;
            }
            std::array<float, 3> scale{};
            std::array<float, 3> bias{};
            for (size_t axis = 0; axis < 3; ++axis) {
                scale[axis] = readAt<float>(data, scales + axis * 4);
                bias[axis] = readAt<float>(data, scales + 16 + axis * 4);
            }
            const auto vertices = readAt<uint32_t>(data, counts);
            const auto vertexOffset = readAt<uint32_t>(data, counts + 4);
            const uint64_t indices = static_cast<uint64_t>(readAt<uint32_t>(data, counts + 8)) +
                readAt<uint32_t>(data, counts + 12);
            const auto indexOffset = readAt<uint32_t>(data, counts + 16);
            for (size_t vertex = 0; vertex < vertices; ++vertex) {
                for (size_t axis = 0; axis < 3; ++axis) {
                    const float value = (properties & highResolution) != 0
                        ? readAt<float>(data, vertexOffset + vertex * 12 + axis * 4)
                        : static_cast<float>(readAt<int16_t>(data, vertexOffset + vertex * 8 + axis * 2)) / 0x7FFF;
                    mesh.positions.push_back(value * scale[axis] + bias[axis]);
                }
            }
            // After the positions of all vertices and any bone weights, each has its normal, tangent and bitangent, of
            // four bytes each, and its texture coordinates.
            const auto uvChannels = readAt<uint8_t>(data, isFirstLight ? scales + 50 : counts + 28);
            const size_t weightSize = !isWeighted ? 0 : isFirstLight ? 8 : 12;
            const size_t rest = vertexOffset +
                static_cast<size_t>(vertices) * (((properties & highResolution) != 0 ? 12 : 8) + weightSize);
            const size_t restSize = 12 + static_cast<size_t>(uvChannels) * 4;
            for (size_t vertex = 0; vertex < vertices; ++vertex) {
                const size_t at = rest + vertex * restSize;
                for (size_t axis = 0; axis < 3; ++axis) {
                    mesh.normals.push_back(static_cast<float>(readAt<uint8_t>(data, at + axis)) / 127.5f - 1);
                }
                for (size_t axis = 0; axis < 2; ++axis) {
                    mesh.uvs.push_back(uvChannels == 0
                            ? 0
                            : static_cast<float>(readAt<int16_t>(data, at + 12 + axis * 2)) / 0x7FFF *
                                    readAt<float>(data, scales + 32 + axis * 4) +
                                readAt<float>(data, scales + 40 + axis * 4));
                }
            }
            for (size_t index = 0; index < indices / 3 * 3; ++index) {
                mesh.indices.push_back(readAt<uint16_t>(data, indexOffset + index * 2));
                if (mesh.indices.back() >= vertices) {
                    throw std::runtime_error("PRIM mesh has an index past its vertices");
                }
            }
            return mesh;
        }
    } // namespace

    std::vector<SubMesh> parse(const std::vector<uint8_t>& data) {
        const auto header = readAt<uint32_t>(data, 0);
        constexpr uint16_t objectHeader = 1;
        if (readAt<uint16_t>(data, static_cast<size_t>(header) + 2) != objectHeader) {
            throw std::runtime_error("Data is not a PRIM");
        }
        // 007 First Light's header has an offset before the object count, which HITMAN 3's lacks. The object table is
        // before the header, so only one of the two readings fits.
        const size_t fields = static_cast<size_t>(header) + 12;
        auto objects = readAt<uint32_t>(data, fields);
        auto table = readAt<uint32_t>(data, fields + 4);
        const bool isFirstLight = !objectTableFits(objects, table, header);
        if (isFirstLight) {
            objects = table;
            table = readAt<uint32_t>(data, fields + 8);
            if (objects == 0) {
                return {};
            }
            if (!objectTableFits(objects, table, header)) {
                throw std::runtime_error("PRIM data has no object table");
            }
        }
        constexpr uint32_t weightedFlag = 8;
        const bool isWeighted = (readAt<uint32_t>(data, static_cast<size_t>(header) + 4) & weightedFlag) != 0;
        std::vector<SubMesh> meshes;
        for (size_t object = 0; object < objects; ++object) {
            SubMesh mesh = readObject(
                data, readAt<uint32_t>(data, table + object * 4), isFirstLight, isWeighted);
            if (!mesh.indices.empty()) {
                meshes.push_back(std::move(mesh));
            }
        }
        return meshes;
    }
} // namespace GlacierPrim
