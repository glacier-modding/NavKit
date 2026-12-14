#include "../../include/NavKit/util/AbsolutionLevel.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

#include "../../include/NavKit/util/AbsolutionResources.h"

namespace AbsolutionLevel {
    namespace {
        /// Reads serialized structures: 32-bit, with pointers stored as signed offsets from their own position.
        class View {
        public:
            explicit View(const std::vector<uint8_t>& data) : data(data) {}

            template <typename T> [[nodiscard]] T read(const size_t offset) const {
                if (offset > data.size() || sizeof(T) > data.size() - offset) {
                    throw std::runtime_error("Entity template data ends early");
                }
                T value;
                std::memcpy(&value, data.data() + offset, sizeof(T));
                return value;
            }

            /// Zero for a null pointer.
            [[nodiscard]] size_t pointer(const size_t offset) const {
                const int32_t relative = read<int32_t>(offset);
                return relative == 0 ? 0 : static_cast<size_t>(static_cast<int64_t>(offset) + relative);
            }

            /// A TArray: begin, end and allocation end pointers. Returns {begin, end}.
            [[nodiscard]] std::pair<size_t, size_t> array(const size_t offset) const {
                const size_t begin = pointer(offset);
                const size_t end = pointer(offset + 4);
                return begin == 0 || end < begin || end > data.size() ? std::pair<size_t, size_t>{0, 0}
                                                                      : std::pair{begin, end};
            }

            [[nodiscard]] std::string string(const size_t offset) const {
                const uint32_t length = read<uint32_t>(offset) & 0x3FFFFFFF;
                const size_t characters = pointer(offset + 4);
                if (characters == 0 || characters > data.size() || length > data.size() - characters) {
                    return {};
                }
                return {reinterpret_cast<const char*>(data.data() + characters), length};
            }

        private:
            const std::vector<uint8_t>& data;
        };

        // STemplateEntityFactory::subEntities and its STemplateFactorySubEntity.
        constexpr size_t subEntitiesOffset = 24;
        constexpr size_t subEntitySize = 32;
        constexpr size_t typeOffset = 4;
        constexpr size_t propertiesOffset = 8;
        constexpr size_t postInitPropertiesOffset = 20;
        // SEntityTemplateProperty: the property's ID, the index of its value's type, and the value.
        constexpr size_t propertySize = 12;
        // STemplateEntityBlueprint::subEntities and its STemplateBlueprintSubEntity.
        constexpr size_t blueprintSubEntitiesOffset = 20;
        constexpr size_t blueprintSubEntitySize = 64;
        constexpr size_t blueprintNameOffset = 8;

        // Property IDs: the CRC-32 of the properties' names.
        constexpr uint32_t transformProperty = 0x113D1A0B;
        constexpr uint32_t sizeProperty = 0x24DC3226;
        constexpr uint32_t boxTypeProperty = 0xD6AF974F;
        constexpr uint32_t regionMaskProperty = 0x676BF61E;
        constexpr uint32_t parentProperty = 0x95916441;

        constexpr uint32_t regionMaskNone = 1;

        /// The index of a type in the template's list of the types its values have: its index, -1, the length of its
        /// name with the terminating zero, and its name.
        std::optional<uint32_t> typeIndex(const std::vector<uint8_t>& data, const std::string_view name) {
            const View view(data);
            auto from = data.begin();
            while (true) {
                const auto found = std::search(from, data.end(), name.begin(), name.end());
                if (found == data.end()) {
                    return std::nullopt;
                }
                const auto offset = static_cast<size_t>(found - data.begin());
                if (offset >= 12 && view.read<int32_t>(offset - 8) == -1 &&
                    view.read<uint32_t>(offset - 4) == name.size() + 1) {
                    return view.read<uint32_t>(offset - 12);
                }
                from = found + 1;
            }
        }

        struct Transform {
            /// The axes of the entity's space, one per row.
            double axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
            double position[3] = {0, 0, 0};
        };

        Transform combine(const Transform& local, const Transform& parent) {
            Transform world;
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 3; ++column) {
                    world.axes[row][column] = 0;
                    for (int k = 0; k < 3; ++k) {
                        world.axes[row][column] += local.axes[row][k] * parent.axes[k][column];
                    }
                }
            }
            for (int column = 0; column < 3; ++column) {
                world.position[column] = parent.position[column];
                for (int k = 0; k < 3; ++k) {
                    world.position[column] += local.position[k] * parent.axes[k][column];
                }
            }
            return world;
        }

        Json::Rotation toQuaternion(const double (&axes)[3][3]) {
            // The rotation matrix for column vectors has the axes as its columns.
            const auto m = [&axes](const int row, const int column) { return axes[column][row]; };
            double x, y, z, w;
            if (const double trace = m(0, 0) + m(1, 1) + m(2, 2); trace > 0) {
                const double s = std::sqrt(trace + 1.0) * 2;
                w = s / 4;
                x = (m(2, 1) - m(1, 2)) / s;
                y = (m(0, 2) - m(2, 0)) / s;
                z = (m(1, 0) - m(0, 1)) / s;
            } else if (m(0, 0) > m(1, 1) && m(0, 0) > m(2, 2)) {
                const double s = std::sqrt(1.0 + m(0, 0) - m(1, 1) - m(2, 2)) * 2;
                w = (m(2, 1) - m(1, 2)) / s;
                x = s / 4;
                y = (m(0, 1) + m(1, 0)) / s;
                z = (m(0, 2) + m(2, 0)) / s;
            } else if (m(1, 1) > m(2, 2)) {
                const double s = std::sqrt(1.0 + m(1, 1) - m(0, 0) - m(2, 2)) * 2;
                w = (m(0, 2) - m(2, 0)) / s;
                x = (m(0, 1) + m(1, 0)) / s;
                y = s / 4;
                z = (m(1, 2) + m(2, 1)) / s;
            } else {
                const double s = std::sqrt(1.0 + m(2, 2) - m(0, 0) - m(1, 1)) * 2;
                w = (m(1, 0) - m(0, 1)) / s;
                x = (m(0, 2) + m(2, 0)) / s;
                y = (m(1, 2) + m(2, 1)) / s;
                z = s / 4;
            }
            return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w)};
        }

        /// The entities of an entity template, by index.
        class Entities {
        public:
            explicit Entities(const std::vector<uint8_t>& data) : view(data) {
                std::tie(begin, end) = view.array(subEntitiesOffset);
            }

            [[nodiscard]] size_t count() const {
                return (end - begin) / subEntitySize;
            }

            [[nodiscard]] uint32_t type(const size_t entity) const {
                return view.read<uint32_t>(begin + entity * subEntitySize + typeOffset);
            }

            /// Where the value of one of the entity's properties is, and the index of the value's type.
            [[nodiscard]] std::optional<std::pair<size_t, uint32_t>> property(
                const size_t entity, const uint32_t id) const {
                for (const size_t properties : {propertiesOffset, postInitPropertiesOffset}) {
                    const auto [first, last] = view.array(begin + entity * subEntitySize + properties);
                    for (size_t entry = first; entry + propertySize <= last; entry += propertySize) {
                        if (view.read<uint32_t>(entry) == id) {
                            if (const size_t value = view.pointer(entry + 8); value != 0) {
                                return std::pair{value, view.read<uint32_t>(entry + 4)};
                            }
                        }
                    }
                }
                return std::nullopt;
            }

            /// The entity's place in the level: its own transform, then those of the entities it is attached to.
            [[nodiscard]] Transform world(size_t entity) const {
                Transform transform = local(entity);
                for (size_t depth = 0; depth < 64; ++depth) {
                    const auto parent = property(entity, parentProperty);
                    if (!parent) {
                        break;
                    }
                    const int32_t index = view.read<int32_t>(parent->first);
                    if (index < 0 || static_cast<size_t>(index) >= count()) {
                        break;
                    }
                    entity = static_cast<size_t>(index);
                    transform = combine(transform, local(entity));
                }
                return transform;
            }

            View view;

        private:
            [[nodiscard]] Transform local(const size_t entity) const {
                Transform transform;
                if (const auto value = property(entity, transformProperty)) {
                    for (size_t k = 0; k < 9; ++k) {
                        transform.axes[k / 3][k % 3] = view.read<float>(value->first + k * 4);
                    }
                    for (size_t k = 0; k < 3; ++k) {
                        transform.position[k] = view.read<float>(value->first + (9 + k) * 4);
                    }
                }
                return transform;
            }

            size_t begin = 0;
            size_t end = 0;
        };

        /// NavKit's name for an EPathFinderBoxType. A box that has none set is a region. Empty for the types that make
        /// collision or are ignored, which none of the game's navmeshes show.
        std::string boxTypeName(const std::optional<int32_t> type) {
            switch (type.value_or(3)) {
            case 0:
                return Json::PfBoxes::INCLUDE_TYPE;
            case 1:
                return Json::PfBoxes::EXCLUDE_TYPE;
            case 3:
                return Json::PfBoxes::REGION_TYPE;
            default:
                return {};
            }
        }
    } // namespace

    uint32_t levelLibrary(const std::vector<Json::Mesh>& meshes) {
        std::map<uint32_t, size_t> counts;
        for (const Json::Mesh& mesh : meshes) {
            const std::string& id = mesh.entity.id;
            uint32_t library = 0;
            if (id.size() == 16 && std::from_chars(id.data(), id.data() + 8, library, 16).ptr == id.data() + 8) {
                ++counts[library];
            }
        }
        const auto most = std::ranges::max_element(
            counts, {}, [](const std::pair<const uint32_t, size_t>& count) { return count.second; });
        return most == counts.end() ? 0 : most->first;
    }

    std::vector<Json::Entity> parsePathfinderBoxes(
        const std::vector<uint8_t>& entityTemplate, const std::vector<uint8_t>& blueprint, const uint32_t library) {
        const Entities entities(entityTemplate);
        // The entities' types are references that nothing here names, so a box is found by the types of its values, and
        // by that its entity type, which a box with no such value also has.
        const std::optional<uint32_t> boxType = typeIndex(entityTemplate, "EPathFinderBoxType");
        const std::optional<uint32_t> maskType = typeIndex(entityTemplate, "ERegionMask");
        std::set<uint32_t> boxEntityTypes;
        for (size_t entity = 0; entity < entities.count(); ++entity) {
            const auto type = entities.property(entity, boxTypeProperty);
            const auto mask = entities.property(entity, regionMaskProperty);
            if ((type && boxType && type->second == *boxType) || (mask && maskType && mask->second == *maskType)) {
                boxEntityTypes.insert(entities.type(entity));
            }
        }

        const View names(blueprint);
        const size_t firstName = names.pointer(blueprintSubEntitiesOffset);
        std::vector<Json::Entity> boxes;
        for (size_t entity = 0; entity < entities.count(); ++entity) {
            if (!boxEntityTypes.contains(entities.type(entity))) {
                continue;
            }
            const auto type = entities.property(entity, boxTypeProperty);
            const std::string typeName =
                boxTypeName(type ? std::optional(entities.view.read<int32_t>(type->first)) : std::nullopt);
            if (typeName.empty()) {
                continue;
            }
            Json::Entity box;
            char id[17];
            std::snprintf(id, sizeof(id), "%08x%08x", library, static_cast<uint32_t>(entity));
            box.id = id;
            box.name = firstName == 0 ? std::string()
                                      : names.string(firstName + entity * blueprintSubEntitySize + blueprintNameOffset);
            const Transform transform = entities.world(entity);
            box.position = {static_cast<float>(transform.position[0]), static_cast<float>(transform.position[1]),
                static_cast<float>(transform.position[2])};
            box.rotation = toQuaternion(transform.axes);
            box.scale = {"SVector3", {1, 1, 1}};
            if (const auto size = entities.property(entity, sizeProperty)) {
                box.scale.data = {entities.view.read<float>(size->first), entities.view.read<float>(size->first + 4),
                    entities.view.read<float>(size->first + 8)};
            }
            box.type.type = "EPathFinderBoxType";
            box.type.data = typeName;
            if (typeName == Json::PfBoxes::REGION_TYPE) {
                const auto mask = entities.property(entity, regionMaskProperty);
                box.regionMask = mask ? entities.view.read<uint32_t>(mask->first) : regionMaskNone;
            }
            boxes.push_back(std::move(box));
        }
        return boxes;
    }

    Level read(const std::filesystem::path& absolutionFolder, const uint32_t library) {
        const std::map<uint64_t, AbsolutionResources::ResourceLocation> resources =
            AbsolutionResources::findResourcesOfTypes(absolutionFolder, {"TEMP", "TBLU", "PRIM", "ALOC"});
        const auto typeOf = [&resources](const uint64_t id) {
            const auto found = resources.find(id);
            return found == resources.end() ? std::string_view() : std::string_view(found->second.type);
        };

        Level level;
        // The level's entity template is the largest of those made from a blueprint in the level's library.
        const AbsolutionResources::ResourceLocation* entityTemplate = nullptr;
        const AbsolutionResources::ResourceLocation* blueprint = nullptr;
        std::map<uint64_t, std::map<uint64_t, size_t>> alocCounts;
        for (const auto& [id, resource] : resources) {
            if (resource.type != "TEMP") {
                continue;
            }
            std::set<uint64_t> prims;
            std::set<uint64_t> alocs;
            uint64_t lastBlueprint = 0;
            for (const uint64_t reference : resource.references) {
                const std::string_view type = typeOf(reference);
                if (type == "PRIM") {
                    prims.insert(reference);
                } else if (type == "ALOC") {
                    alocs.insert(reference);
                } else if (type == "TBLU") {
                    // A template references its own blueprint after those of its entities.
                    lastBlueprint = reference;
                }
            }
            if (prims.size() == 1 && alocs.size() == 1) {
                ++alocCounts[*prims.begin()][*alocs.begin()];
            }
            if (library != 0 && lastBlueprint != 0 && static_cast<uint32_t>(lastBlueprint) == library &&
                (!entityTemplate || resource.size > entityTemplate->size)) {
                entityTemplate = &resource;
                blueprint = &resources.at(lastBlueprint);
            }
        }
        for (const auto& [prim, counts] : alocCounts) {
            level.alocOfPrim[prim] =
                std::ranges::max_element(counts, {}, [](const std::pair<const uint64_t, size_t>& count) {
                    return count.second;
                })->first;
        }
        if (entityTemplate) {
            level.pathfinderBoxes = parsePathfinderBoxes(AbsolutionResources::readResource(*entityTemplate),
                AbsolutionResources::readResource(*blueprint), library);
        }
        return level;
    }
} // namespace AbsolutionLevel
