#include "../../include/NavKit/util/ScatterData.h"

#include "../../include/NavKit/model/Json.h"
#include "../../include/QuickDigest/quickdigest5.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>

#include <glm/gtc/constants.hpp>

namespace ScatterData {
    namespace {
        constexpr uint32_t scdaVersion = 2;
        constexpr size_t instanceSize = 11;
        constexpr size_t kindSize = 20;
        constexpr float positionSteps = 8192.0f; // 13 bits
        constexpr float axisSteps = 63.5f; // 7 bits from -1 to 1
        constexpr float scaleSteps = 127.0f / maximumScale; // 7 bits
        // The cells that triangles are looked up by, in metres.
        constexpr float cellSize = 2.0f;

        void appendUint(std::vector<uint8_t>& bytes, const uint32_t value) {
            for (int byte = 0; byte < 4; ++byte) {
                bytes.push_back(static_cast<uint8_t>(value >> (8 * byte)));
            }
        }

        void appendFloat(std::vector<uint8_t>& bytes, const float value) {
            uint32_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            appendUint(bytes, bits);
        }

        uint32_t readUint(const std::vector<uint8_t>& bytes, const size_t offset) {
            if (offset + 4 > bytes.size()) {
                throw std::runtime_error("The SCDA is too short.");
            }
            return static_cast<uint32_t>(bytes[offset]) | static_cast<uint32_t>(bytes[offset + 1]) << 8 |
                static_cast<uint32_t>(bytes[offset + 2]) << 16 | static_cast<uint32_t>(bytes[offset + 3]) << 24;
        }

        float readFloat(const std::vector<uint8_t>& bytes, const size_t offset) {
            const uint32_t bits = readUint(bytes, offset);
            float value;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }

        // An instance is 88 bits, the first of them the highest of the first byte.
        class BitWriter {
        public:
            explicit BitWriter(uint8_t* data) : bytes(data) {}

            void write(const int count, const float value) {
                const auto limit = static_cast<float>((1 << count) - 1);
                const auto bits = static_cast<uint32_t>(std::clamp(value, 0.0f, limit));
                for (int bit = count - 1; bit >= 0; --bit, ++position) {
                    bytes[position / 8] |= static_cast<uint8_t>((bits >> bit & 1) << (7 - position % 8));
                }
            }

        private:
            uint8_t* bytes;
            int position = 0;
        };

        class BitReader {
        public:
            explicit BitReader(const uint8_t* data) : bytes(data) {}

            float read(const int count) {
                uint32_t bits = 0;
                for (int bit = 0; bit < count; ++bit, ++position) {
                    bits = bits << 1 | (bytes[position / 8] >> (7 - position % 8) & 1);
                }
                return static_cast<float>(bits);
            }

        private:
            const uint8_t* bytes;
            int position = 0;
        };

        glm::vec3 toGlm(const Json::Vec3& value) {
            return {value.x, value.y, value.z};
        }

        struct Hit {
            float height;
            glm::vec3 normal;
        };

        // The ground of a container: the triangles in its box, in its space.
        class Ground {
        public:
            Ground(const Json::Scatter& scatter, const std::vector<std::array<glm::vec3, 3>>& world,
                const float maximumSlope) :
                minimumNormal(std::cos(glm::radians(maximumSlope))), half(toGlm(scatter.halfSize)),
                columns(static_cast<int>(std::ceil(2 * half.x / cellSize)) + 1),
                rows(static_cast<int>(std::ceil(2 * half.y / cellSize)) + 1),
                cells(static_cast<size_t>(columns) * rows) {
                const glm::vec3 x = toGlm(scatter.transform.x), y = toGlm(scatter.transform.y),
                                z = toGlm(scatter.transform.z), origin = toGlm(scatter.transform.t);
                for (const auto& triangle : world) {
                    std::array<glm::vec3, 3> local;
                    for (int corner = 0; corner < 3; ++corner) {
                        const glm::vec3 offset = triangle[corner] - origin;
                        local[corner] = {glm::dot(offset, x), glm::dot(offset, y), glm::dot(offset, z)};
                    }
                    const glm::vec3 lower = glm::min(local[0], glm::min(local[1], local[2]));
                    const glm::vec3 upper = glm::max(local[0], glm::max(local[1], local[2]));
                    if (glm::any(glm::greaterThan(lower, half)) || glm::any(glm::lessThan(upper, -half))) {
                        continue;
                    }
                    const auto index = static_cast<uint32_t>(triangles.size());
                    triangles.push_back(local);
                    for (int row = cell(lower.y, half.y, rows); row <= cell(upper.y, half.y, rows); ++row) {
                        for (int column = cell(lower.x, half.x, columns); column <= cell(upper.x, half.x, columns);
                            ++column) {
                            cells[static_cast<size_t>(row) * columns + column].push_back(index);
                        }
                    }
                }
            }

            /// The ground at (x, y): the highest surface in the box, or, given the height a plant of the official SCDA
            /// stands at there, the surface nearest it, as under a balcony the ground below is where it grows.
            [[nodiscard]] std::optional<Hit> at(
                const float x, const float y, const std::optional<float> near = std::nullopt) const {
                std::optional<Hit> chosen;
                for (const uint32_t index :
                    cells[static_cast<size_t>(cell(y, half.y, rows)) * columns + cell(x, half.x, columns)]) {
                    const auto& [a, b, c] = triangles[index];
                    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                    if (std::abs(area) < 1e-9f) {
                        continue;
                    }
                    const float u = ((b.x - x) * (c.y - y) - (b.y - y) * (c.x - x)) / area;
                    const float v = ((c.x - x) * (a.y - y) - (c.y - y) * (a.x - x)) / area;
                    const float w = 1.0f - u - v;
                    if (u < 0 || v < 0 || w < 0) {
                        continue;
                    }
                    const float height = u * a.z + v * b.z + w * c.z;
                    if (std::abs(height) > half.z) {
                        continue;
                    }
                    if (chosen &&
                        (near ? std::abs(chosen->height - *near) <= std::abs(height - *near)
                              : chosen->height >= height)) {
                        continue;
                    }
                    chosen = Hit{height, glm::normalize(glm::cross(b - a, c - a))};
                }
                // What lies on top decides, so nothing grows under a wall or a ceiling.
                return chosen && chosen->normal.z >= minimumNormal ? chosen : std::nullopt;
            }

        private:
            static int cell(const float value, const float halfLength, const int count) {
                return std::clamp(static_cast<int>(std::floor((value + halfLength) / cellSize)), 0, count - 1);
            }

            float minimumNormal; // the height of the steepest ground's normal
            glm::vec3 half;
            int columns, rows;
            std::vector<std::array<glm::vec3, 3>> triangles;
            std::vector<std::vector<uint32_t>> cells;
        };

        glm::mat3 rotation(const glm::vec3& degrees) {
            const glm::vec3 angle = glm::radians(degrees);
            const glm::vec3 c = glm::cos(angle), s = glm::sin(angle);
            const glm::mat3 aboutX(1, 0, 0, 0, c.x, s.x, 0, -s.x, c.x);
            const glm::mat3 aboutY(c.y, 0, -s.y, 0, 1, 0, s.y, 0, c.y);
            const glm::mat3 aboutZ(c.z, s.z, 0, -s.z, c.z, 0, 0, 0, 1);
            return aboutZ * aboutY * aboutX;
        }

        // Turns up into the direction.
        glm::mat3 tilt(const glm::vec3& direction) {
            const glm::vec3 x = glm::normalize(glm::vec3(1, 0, 0) - direction * direction.x);
            return {x, glm::cross(direction, x), direction};
        }
    } // namespace

    std::vector<uint8_t> encode(const std::vector<Kind>& kinds) {
        std::vector<uint8_t> bytes;
        appendUint(bytes, scdaVersion);
        appendUint(bytes, static_cast<uint32_t>(kinds.size()));
        for (const Kind& kind : kinds) {
            appendUint(bytes, static_cast<uint32_t>(kind.instances.size()));
            appendUint(bytes, kind.bend ? 1 : 0);
            appendFloat(bytes, kind.bendConstraint);
            appendFloat(bytes, kind.cutoffDistance);
            appendFloat(bytes, kind.scaleBeginDistance);
        }
        for (const Kind& kind : kinds) {
            for (const Instance& instance : kind.instances) {
                bytes.resize(bytes.size() + instanceSize);
                BitWriter writer(bytes.data() + bytes.size() - instanceSize);
                for (const float value : {instance.position.x, instance.position.z, instance.position.y}) {
                    writer.write(13, value * positionSteps);
                }
                for (const glm::vec3& axis : {instance.xAxis, instance.yAxis}) {
                    for (int component = 0; component < 3; ++component) {
                        writer.write(7, std::round((axis[component] + 1.0f) * axisSteps));
                    }
                }
                writer.write(7, instance.scale * scaleSteps);
            }
        }
        return bytes;
    }

    std::vector<Kind> decode(const std::vector<uint8_t>& scda) {
        if (readUint(scda, 0) != scdaVersion) {
            throw std::runtime_error("The SCDA's version is unknown.");
        }
        const size_t kindCount = readUint(scda, 4);
        size_t offset = 8 + kindCount * kindSize;
        if (kindCount > scda.size() || offset > scda.size()) {
            throw std::runtime_error("The SCDA is too short.");
        }
        std::vector<Kind> kinds(kindCount);
        for (size_t index = 0; index < kindCount; ++index) {
            Kind& kind = kinds[index];
            const size_t start = 8 + index * kindSize;
            const size_t count = readUint(scda, start);
            if (count > (scda.size() - offset) / instanceSize) {
                throw std::runtime_error("The SCDA is too short.");
            }
            kind.bend = readUint(scda, start + 4) != 0;
            kind.bendConstraint = readFloat(scda, start + 8);
            kind.cutoffDistance = readFloat(scda, start + 12);
            kind.scaleBeginDistance = readFloat(scda, start + 16);
            kind.instances.resize(count);
            for (Instance& instance : kind.instances) {
                BitReader reader(scda.data() + offset);
                offset += instanceSize;
                instance.position.x = reader.read(13) / positionSteps;
                instance.position.z = reader.read(13) / positionSteps;
                instance.position.y = reader.read(13) / positionSteps;
                for (glm::vec3* axis : {&instance.xAxis, &instance.yAxis}) {
                    for (int component = 0; component < 3; ++component) {
                        (*axis)[component] = reader.read(7) / axisSteps - 1.0f;
                    }
                }
                instance.scale = reader.read(7) / scaleSteps;
            }
        }
        return kinds;
    }

    std::vector<Kind> scatter(const Json::Scatter& scatter, const std::vector<std::array<glm::vec3, 3>>& triangles,
        const float maximumSlope, const std::vector<Kind>* official) {
        const glm::vec3 half = toGlm(scatter.halfSize);
        std::vector<Kind> kinds;
        if (half.x <= 0 || half.y <= 0 || half.z <= 0) {
            return kinds;
        }
        const Ground ground(scatter, triangles, maximumSlope);
        // std's distributions differ between standard libraries, its generators do not.
        std::mt19937 generator(scatter.seed);
        const auto random = [&generator] { return static_cast<float>(generator() >> 8) / static_cast<float>(1 << 24); };
        for (const Json::ScatterMaterial& material : scatter.materials) {
            float weight = 0.0f;
            const size_t firstKind = kinds.size();
            for (const Json::ScatterPrimitive& primitive : material.primitives) {
                weight += std::max(primitive.weight, 0.0f);
                kinds.push_back({primitive.prim, material.bend, material.bend ? material.bendConstraint : 0.0f,
                    material.cutoffDistance, material.scaleBeginDistance, {}});
            }
            if (material.density <= 0 || weight <= 0) {
                continue;
            }
            // One plant somewhere in each cell of a grid, as the game's own scatters have.
            const float spacing = 2.0f / material.density;
            const auto columns = static_cast<int>(std::ceil(2 * half.x / spacing));
            const auto rows = static_cast<int>(std::ceil(2 * half.y / spacing));
            // The cells where the official SCDA has a plant, with the height it stands at.
            std::vector<std::optional<float>> officialCells;
            if (official != nullptr) {
                officialCells.assign(static_cast<size_t>(columns) * rows, std::nullopt);
                for (const Kind& kind : *official) {
                    for (const Instance& instance : kind.instances) {
                        const int column =
                            std::clamp(static_cast<int>(instance.position.x * 2 * half.x / spacing), 0, columns - 1);
                        const int row =
                            std::clamp(static_cast<int>(instance.position.y * 2 * half.y / spacing), 0, rows - 1);
                        std::optional<float>& cell = officialCells[static_cast<size_t>(row) * columns + column];
                        if (!cell) {
                            cell = (instance.position.z * 2.0f - 1.0f) * half.z;
                        }
                    }
                }
            }
            for (int row = 0; row < rows; ++row) {
                for (int column = 0; column < columns; ++column) {
                    const float x = (static_cast<float>(column) + random()) * spacing - half.x;
                    const float y = (static_cast<float>(row) + random()) * spacing - half.y;
                    float choice = random() * weight;
                    size_t index = 0;
                    while (index + 1 < material.primitives.size() &&
                        choice >= std::max(material.primitives[index].weight, 0.0f)) {
                        choice -= std::max(material.primitives[index].weight, 0.0f);
                        ++index;
                    }
                    const Json::ScatterPrimitive& primitive = material.primitives[index];
                    const float size = primitive.minSize + (primitive.maxSize - primitive.minSize) * random();
                    const glm::vec3 turn = toGlm(primitive.baseRotation) +
                        toGlm(primitive.randomRotation) * glm::vec3(random(), random(), random());
                    if (x >= half.x || y >= half.y) {
                        continue;
                    }
                    // After the random numbers, so that the cells that are kept get the same plants either way.
                    std::optional<float> officialHeight;
                    if (!officialCells.empty()) {
                        officialHeight = officialCells[static_cast<size_t>(row) * columns + column];
                        if (!officialHeight) {
                            continue;
                        }
                    }
                    const std::optional<Hit> hit = ground.at(x, y, officialHeight);
                    if (!hit) {
                        continue;
                    }
                    const glm::vec3 up = glm::normalize(
                        glm::mix(glm::vec3(0, 0, 1), hit->normal, std::clamp(material.surfaceAdherence, 0.0f, 1.0f)));
                    const glm::mat3 axes = tilt(up) * rotation(turn);
                    kinds[firstKind + index].instances.push_back(
                        {(glm::vec3(x, y, hit->height) / half + 1.0f) * 0.5f, axes[0], axes[1], size});
                }
            }
        }
        std::erase_if(kinds, [](const Kind& kind) { return kind.instances.empty(); });
        return kinds;
    }

    glm::vec3 worldPosition(const Json::Scatter& scatter, const Instance& instance) {
        const glm::vec3 local = (instance.position * 2.0f - 1.0f) * toGlm(scatter.halfSize);
        return toGlm(scatter.transform.t) + toGlm(scatter.transform.x) * local.x +
            toGlm(scatter.transform.y) * local.y + toGlm(scatter.transform.z) * local.z;
    }

    glm::vec3 worldUp(const Json::Scatter& scatter, const Instance& instance) {
        const glm::vec3 up = glm::cross(instance.xAxis, instance.yAxis);
        const glm::vec3 world =
            toGlm(scatter.transform.x) * up.x + toGlm(scatter.transform.y) * up.y + toGlm(scatter.transform.z) * up.z;
        const float length = glm::length(world);
        return length > 1e-6f ? world / length : glm::vec3(0, 0, 1);
    }

    std::string scatterDataPath(const Json::Scatter& scatter) {
        const std::string& id = scatter.instanceId.empty() ? scatter.id : scatter.instanceId;
        return "[assembly:/navkit/scatter/" + id + ".scatterdata].pc_scatterdata";
    }

    std::string pathHash(const std::string_view ioiPath) {
        std::string lowerPath(ioiPath);
        std::ranges::transform(
            lowerPath, lowerPath.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::vector<uint8_t> digest = QuickDigest5::digestString(lowerPath);
        std::ostringstream hash;
        hash << "00" << std::hex << std::uppercase << std::setfill('0');
        for (size_t i = 1; i < 8; ++i) {
            hash << std::setw(2) << static_cast<int>(digest[i]);
        }
        return hash.str();
    }

    std::string metaJson(const std::string& ioiPath, const size_t size, const std::vector<Kind>& kinds) {
        return metaJson(ioiPath, pathHash(ioiPath), size, kinds);
    }

    std::string metaJson(
        const std::string& ioiPath, const std::string& hash, const size_t size, const std::vector<Kind>& kinds) {
        std::ostringstream json;
        json << R"({"hash_value":")" << hash << R"(","hash_path":")" << ioiPath << R"(","hash_offset":0,"hash_size":)"
             << 0x80000000u + static_cast<uint32_t>(size)
             << R"(,"hash_resource_type":"SCDA","hash_reference_table_size":)"
             << (kinds.empty() ? 0 : 4 + 9 * kinds.size()) << R"(,"hash_reference_table_dummy":0,"hash_size_final":)"
             << size << R"(,"hash_size_in_memory":)" << size
             << R"(,"hash_size_in_video_memory":0,"hash_reference_data":[)";
        auto separator = "";
        for (const Kind& kind : kinds) {
            json << separator << R"({"hash":")" << kind.prim << R"(","flag":"1F"})";
            separator = ",";
        }
        json << "]}";
        return json.str();
    }

    std::string metadataJson(const std::string& ioiPath, const std::vector<Kind>& kinds) {
        std::string json = R"({"id":")" + ioiPath + R"(","type":"SCDA","references":[)";
        auto separator = "";
        for (const Kind& kind : kinds) {
            json += separator + ("\"" + kind.prim) + "\"";
            separator = ",";
        }
        return json + "]}";
    }

    bool isBuiltByNavKit(const Json::Scatter& scatter) {
        return (scatter.name.starts_with("NavKit") || scatter.convertedFromScda) && !scatter.materials.empty();
    }

    bool hasPrimitives(const Json::Scatter& scatter) {
        return std::ranges::any_of(scatter.materials, [](const Json::ScatterMaterial& material) {
            return material.density > 0 &&
                std::ranges::any_of(
                    material.primitives, [](const Json::ScatterPrimitive& primitive) { return primitive.weight > 0; });
        });
    }

    std::string builtPath(const Json::Scatter& scatter) {
        return scatter.convertedFromScda ? std::string() : scatterDataPath(scatter);
    }

    std::string builtHash(const Json::Scatter& scatter) {
        if (!scatter.convertedFromScda) {
            return pathHash(scatterDataPath(scatter));
        }
        std::string hash = scatter.scatterData;
        std::ranges::transform(
            hash, hash.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return hash;
    }

    Conversion convertGameScatters(std::vector<Json::Scatter>& scatters) {
        Conversion conversion;
        for (Json::Scatter& scatter : scatters) {
            if (scatter.convertedFromScda || scatter.scatterData.empty() || scatter.name.starts_with("NavKit")) {
                continue;
            }
            if (scatter.materials.empty()) {
                conversion.withoutMaterials.push_back(scatter.name);
                continue;
            }
            scatter.convertedFromScda = true;
            conversion.converted.push_back(scatter.name);
        }
        return conversion;
    }
} // namespace ScatterData
