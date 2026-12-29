#include "../../include/NavKit/util/TemplateResolver.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "../../include/NavKit/util/Threading.h"

namespace TemplateResolver {
    namespace {
        constexpr int maxDepth = 100; // of parents and aliases, which could go round in a circle

        /// Properties are known by the CRC-32 of their names.
        constexpr uint32_t propertyId(const std::string_view name) {
            uint32_t crc = 0xFFFFFFFF;
            for (const char character : name) {
                crc ^= static_cast<uint8_t>(character);
                for (int bit = 0; bit < 8; ++bit) {
                    crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320 : 0);
                }
            }
            return ~crc;
        }

        constexpr uint32_t transformId = propertyId("m_mTransform");
        constexpr uint32_t parentId = propertyId("m_eidParent");
        constexpr uint32_t resourceId = propertyId("m_ResourceID");
        constexpr uint32_t collisionId = propertyId("m_CollisionResourceID");
        constexpr uint32_t visibleId = propertyId("m_bVisible");
        constexpr uint32_t sizeId = propertyId("m_vGlobalSize");
        constexpr uint32_t scaleId = propertyId("m_PrimitiveScale");
        constexpr uint32_t boxTypeId = propertyId("m_eType");

        constexpr uint32_t roomMinId = propertyId("m_vRoomMin");
        constexpr uint32_t roomMaxId = propertyId("m_vRoomMax");
        constexpr uint32_t outsideId = propertyId("m_bOutside");
        constexpr uint32_t targetRoomId = propertyId("m_TargetRoom");

        constexpr uint32_t portalSizeId = propertyId("m_vPortalSize");
        constexpr uint32_t disableCullingId = propertyId("m_bDisableCulling");

        /// The properties of one side of a gate.
        struct GateSideIds {
            uint32_t room;
            uint32_t fadeAngles;
            uint32_t fadeLength;
            uint32_t fadeStart;
        };
        constexpr GateSideIds leftIds{propertyId("m_RoomLeft"), propertyId("m_vLeftFadeAngles"),
            propertyId("m_fLeftFadeLength"), propertyId("m_fLeftFadeStart")};
        constexpr GateSideIds rightIds{propertyId("m_RoomRight"), propertyId("m_vRightFadeAngles"),
            propertyId("m_fRightFadeLength"), propertyId("m_fRightFadeStart")};

        constexpr uint32_t lightTypeId = propertyId("m_eLightType");
        constexpr uint32_t colorId = propertyId("m_diffuseColor");
        constexpr uint32_t powerId = propertyId("m_fDiffusePower");
        constexpr uint32_t farAttenuationId = propertyId("m_vFarAttenuation");
        constexpr uint32_t angularAttenuationId = propertyId("m_vAngularAttenuation");
        constexpr uint32_t aspectId = propertyId("m_fAspectXByY");
        constexpr uint32_t capsuleHeightId = propertyId("m_fCapsuleHeight");
        constexpr uint32_t boxSizeId = propertyId("m_vBoxSize");
        constexpr uint32_t castShadowsId = propertyId("m_bCastShadows");
        constexpr std::array specialLightIds = {propertyId("m_bGIOnlyLight"), propertyId("m_bCutsceneLight"),
            propertyId("m_bSmolderOnlyLight"), propertyId("m_bVolumetricOnlyLight")};

        std::string lowerCase(std::string text) {
            std::ranges::transform(text, text.begin(), [](const unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });
            return text;
        }

        /// Where the fields are in a format's TEMPs and TBLUs, and how long its records are.
        struct Layout {
            size_t reference; // SEntityTemplateReference
            size_t property; // SEntityTemplateProperty
            size_t propertyValue;
            // STemplateEntityFactory
            size_t blueprint;
            size_t root;
            size_t subEntities;
            size_t overrides; // SEntityTemplatePropertyOverride
            size_t override;
            size_t bricks;
            // STemplateSubEntity
            size_t subEntity;
            size_t type;
            size_t properties;
            size_t laterProperties;
            // STemplateEntityBlueprint
            size_t blueprintSubEntities;
            size_t deleted;
            // STemplateSubEntityBlueprint
            size_t blueprintSubEntity;
            size_t id;
            size_t name;
            size_t aliases;
            size_t exposed;
            size_t interfaces;
        };

        constexpr Layout absolutionLayout = {.reference = 12, .property = 12, .propertyValue = 8, .blueprint = 0,
            .root = 4, .subEntities = 8, .overrides = 0, .override = 0, .bricks = 0, .subEntity = 32, .type = 4,
            .properties = 8, .laterProperties = 20, .blueprintSubEntities = 4, .deleted = 0, .blueprintSubEntity = 64,
            .id = 0, .name = 8, .aliases = 16, .exposed = 28, .interfaces = 40};
        constexpr Layout hitman3Layout = {.reference = 32, .property = 24, .propertyValue = 16, .blueprint = 4,
            .root = 8, .subEntities = 0x10, .overrides = 0x28, .override = 56, .bricks = 0x40, .subEntity = 112,
            .type = 0x20, .properties = 0x28, .laterProperties = 0x40, .blueprintSubEntities = 8, .deleted = 0x80,
            .blueprintSubEntity = 168, .id = 0x28, .name = 0x38, .aliases = 0x48, .exposed = 0x60, .interfaces = 0x78};
        constexpr Layout firstLightLayout = {.reference = 40, .property = 24, .propertyValue = 16, .blueprint = 4,
            .root = 8, .subEntities = 0x20, .overrides = 0x38, .override = 72, .bricks = 0x50, .subEntity = 120,
            .type = 0x28, .properties = 0x30, .laterProperties = 0x48, .blueprintSubEntities = 0x18, .deleted = 0xA8,
            .blueprintSubEntity = 176, .id = 0x30, .name = 0x58, .aliases = 0x68, .exposed = 0x80, .interfaces = 0x98};

        const Layout& layoutOf(const Format format) {
            return format == Format::Absolution ? absolutionLayout
                : format == Format::Hitman3     ? hitman3Layout
                                                : firstLightLayout;
        }

        /// Serialized data of any of the formats, checked for its bounds.
        class View {
        public:
            View(const std::vector<uint8_t>& data, const Format format) :
                data(data), isAbsolution(format == Format::Absolution) {}

            template <typename Value> [[nodiscard]] Value read(const size_t offset) const {
                if (offset > data.size() || data.size() - offset < sizeof(Value)) {
                    throw std::runtime_error("Template data ends too early");
                }
                Value value;
                std::memcpy(&value, data.data() + offset, sizeof(Value));
                return value;
            }

            /// Where the pointer at @p offset points to, or 0 for null.
            [[nodiscard]] size_t pointer(const size_t offset) const {
                if (isAbsolution) {
                    const auto relative = read<int32_t>(offset);
                    return relative == 0 ? 0 : offset + static_cast<ptrdiff_t>(relative);
                }
                const auto target = read<int64_t>(offset);
                return target < 0 ? 0 : static_cast<size_t>(target) + start;
            }

            /// The offsets of the items of the TArray at @p offset.
            [[nodiscard]] std::vector<size_t> array(const size_t offset, const size_t itemSize) const {
                const size_t begin = pointer(offset);
                const size_t end = pointer(offset + pointerSize());
                std::vector<size_t> items;
                if (begin != 0) {
                    if (end < begin || end > data.size() || (end - begin) % itemSize != 0) {
                        throw std::runtime_error("Template data has a list that isn't of what it should be");
                    }
                    for (size_t item = begin; item + itemSize <= end; item += itemSize) {
                        items.push_back(item);
                    }
                }
                return items;
            }

            /// The ZString at @p offset.
            [[nodiscard]] std::string string(const size_t offset) const {
                const size_t length = read<uint32_t>(offset) & 0x3FFFFFFF;
                const size_t text = pointer(offset + pointerSize());
                if (text == 0 || length == 0) {
                    return {};
                }
                if (text > data.size() || data.size() - text < length) {
                    throw std::runtime_error("Template string ends too early");
                }
                return {reinterpret_cast<const char*>(data.data() + text), length};
            }

            [[nodiscard]] size_t pointerSize() const {
                return isAbsolution ? 4 : 8;
            }

            static constexpr size_t start = 16; // the header

        private:
            const std::vector<uint8_t>& data;
            bool isAbsolution;
        };

        /// SEntityTemplateReference: an entity of the same template, or of one of the bricks that it is made of.
        struct Reference {
            uint64_t entityId = 0;
            int brick = -1;
            int index = -1;
            std::string exposed; // the name of an entity that it exposes, or empty for itself
        };

        Reference readReference(const View& view, const size_t offset, const Format format) {
            if (format == Format::Absolution) {
                return {0, -1, view.read<int32_t>(offset), view.string(offset + 4)};
            }
            if (format == Format::FirstLight) {
                return {view.read<uint64_t>(offset + 8), view.read<int32_t>(offset + 32), view.read<int32_t>(offset),
                    view.string(offset + 16)};
            }
            return {view.read<uint64_t>(offset), view.read<int32_t>(offset + 8), view.read<int32_t>(offset + 12),
                view.string(offset + 16)};
        }

        struct Property {
            uint32_t id = 0;
            size_t value = 0; // offset in the data, or 0
        };

        /// Another name for a property: setting it sets @p property of the entity @p index.
        struct Alias {
            int index = 0;
            uint32_t property = 0;
        };

        struct SubEntity {
            uint64_t factory = 0;
            uint64_t id = 0;
            std::string name;
            std::vector<Property> properties;
            std::unordered_map<uint32_t, std::vector<Alias>> aliases;
            std::map<std::string, std::vector<Reference>, std::less<>> exposed;
            std::map<std::string, int, std::less<>> interfaces;
        };

        struct Override {
            Reference entity;
            Property property;
        };

        /// What a template, class or set of aspects says of all its entities.
        struct Factory {
            enum class Kind { Template, Aspects, Class, Other };
            Kind kind = Kind::Other;
            uint64_t hash = 0;
            uint64_t blueprint = 0;
            std::shared_ptr<const Resource> resource;

            // A template's
            int root = 0;
            std::vector<SubEntity> subEntities;
            std::unordered_map<uint64_t, int> byId;
            std::vector<uint64_t> bricks;
            std::vector<Override> overrides;
            std::vector<Reference> deleted;

            std::vector<uint64_t> aspects;

            // A class's
            std::string className;
            std::vector<Property> defaults;

            [[nodiscard]] const Property* findDefault(const uint32_t id) const {
                const auto found = std::ranges::find(defaults, id, &Property::id);
                return found == defaults.end() ? nullptr : &*found;
            }
        };

        class FactoryReader {
        public:
            FactoryReader(const Format format, const ReadResource& read) :
                format(format), layout(layoutOf(format)), readResource(read) {}

            [[nodiscard]] Factory read(const uint64_t hash) const {
                Factory factory;
                factory.hash = hash;
                factory.resource = readResource(hash);
                if (!factory.resource) {
                    return factory;
                }
                const std::string& type = factory.resource->type;
                if (type == "TEMP") {
                    readTemplate(factory);
                } else if (type == "ASET") {
                    factory.kind = Factory::Kind::Aspects;
                    factory.aspects = factory.resource->references;
                    if (!factory.aspects.empty()) {
                        factory.aspects.pop_back(); // its blueprint
                    }
                } else if (type == "CPPT") {
                    readClass(factory);
                }
                return factory;
            }

            [[nodiscard]] std::shared_ptr<const Resource> typeOf(const uint64_t hash) const {
                return readResource(hash);
            }

        private:
            [[nodiscard]] std::vector<Property> properties(const View& view, const size_t offset) const {
                std::vector<Property> found;
                for (const size_t item : view.array(offset, layout.property)) {
                    found.push_back({view.read<uint32_t>(item), view.pointer(item + layout.propertyValue)});
                }
                return found;
            }

            static uint64_t referenceAt(const Resource& resource, const int64_t index) {
                if (index < 0 || static_cast<size_t>(index) >= resource.references.size()) {
                    throw std::runtime_error("Template names a resource that it doesn't reference");
                }
                return resource.references[static_cast<size_t>(index)];
            }

            void readTemplate(Factory& factory) const {
                factory.kind = Factory::Kind::Template;
                const Resource& resource = *factory.resource;
                const View view(resource.data, format);
                const bool isAbsolution = format == Format::Absolution;
                const size_t start = View::start;
                factory.blueprint = referenceAt(resource, view.read<int32_t>(start + layout.blueprint));
                factory.root = view.read<int32_t>(start + layout.root);
                const std::shared_ptr<const Resource> blueprintResource = readResource(factory.blueprint);
                if (!blueprintResource) {
                    throw std::runtime_error("The blueprint of an entity template is missing");
                }
                const View blueprint(blueprintResource->data, format);
                const std::vector<size_t> subs = view.array(start + layout.subEntities, layout.subEntity);
                const std::vector<size_t> blueprints =
                    blueprint.array(start + layout.blueprintSubEntities, layout.blueprintSubEntity);
                if (subs.size() != blueprints.size() || factory.root < 0 ||
                    (!subs.empty() && static_cast<size_t>(factory.root) >= subs.size())) {
                    throw std::runtime_error("An entity template doesn't match its blueprint");
                }
                factory.subEntities.resize(subs.size());
                for (size_t index = 0; index < subs.size(); ++index) {
                    SubEntity& sub = factory.subEntities[index];
                    const size_t from = subs[index];
                    const size_t named = blueprints[index];
                    sub.factory = referenceAt(resource, view.read<int32_t>(from + layout.type));
                    sub.properties = properties(view, from + layout.properties);
                    std::vector<Property> later = properties(view, from + layout.laterProperties);
                    sub.properties.insert(sub.properties.end(), later.begin(), later.end());
                    if (isAbsolution) {
                        readAbsolutionBlueprint(blueprint, named, static_cast<int>(index), sub);
                    } else {
                        readBlueprint(blueprint, named, sub);
                        factory.byId.emplace(sub.id, static_cast<int>(index));
                    }
                }
                if (!isAbsolution) {
                    for (const size_t item : view.array(start + layout.overrides, layout.override)) {
                        const size_t property = item + layout.reference;
                        factory.overrides.push_back({readReference(view, item, format),
                            {view.read<uint32_t>(property), view.pointer(property + layout.propertyValue)}});
                    }
                    for (const size_t item : view.array(start + layout.bricks, 4)) {
                        factory.bricks.push_back(referenceAt(resource, view.read<int32_t>(item)));
                    }
                    for (const size_t item : blueprint.array(start + layout.deleted, layout.reference)) {
                        factory.deleted.push_back(readReference(blueprint, item, format));
                    }
                }
            }

            void readAbsolutionBlueprint(const View& view, const size_t offset, const int own, SubEntity& sub) const {
                sub.name = view.string(offset + layout.name);
                for (const size_t item : view.array(offset + layout.aliases, 20)) {
                    const auto index = view.read<int32_t>(item + 8);
                    sub.aliases[propertyId(view.string(item))].push_back(
                        {index < 0 ? own : index, propertyId(view.string(item + 12))});
                }
                for (const size_t item : view.array(offset + layout.exposed, 20)) {
                    sub.exposed[view.string(item)] = {{0, -1, view.read<int32_t>(item + 8), view.string(item + 12)}};
                }
                for (const size_t item : view.array(offset + layout.interfaces, 12)) {
                    sub.interfaces[lowerCase(view.string(item))] = view.read<int32_t>(item + 8);
                }
            }

            void readBlueprint(const View& view, const size_t offset, SubEntity& sub) const {
                sub.id = view.read<uint64_t>(offset + layout.id);
                sub.name = view.string(offset + layout.name);
                for (const size_t item : view.array(offset + layout.aliases, 40)) {
                    sub.aliases[propertyId(view.string(item))].push_back(
                        {view.read<int32_t>(item + 16), propertyId(view.string(item + 24))});
                }
                for (const size_t item : view.array(offset + layout.exposed, 48)) {
                    std::vector<Reference>& targets = sub.exposed[view.string(item)];
                    for (const size_t target : view.array(item + 24, layout.reference)) {
                        targets.push_back(readReference(view, target, format));
                    }
                }
                for (const size_t item : view.array(offset + layout.interfaces, 24)) {
                    sub.interfaces[lowerCase(view.string(item))] = view.read<int32_t>(item + 16);
                }
            }

            void readClass(Factory& factory) const {
                factory.kind = Factory::Kind::Class;
                const View view(factory.resource->data, format);
                factory.defaults = properties(view, View::start + (format == Format::Absolution ? 4 : 8));
                if (factory.resource->references.empty()) {
                    return;
                }
                const std::shared_ptr<const Resource> blueprint = readResource(factory.resource->references.back());
                if (!blueprint) {
                    return;
                }
                factory.className = lowerCase(
                    format == Format::Absolution ? absolutionClassName(blueprint->data) : className(blueprint->data));
            }

            /// The first type that the data's table of types names, which is that of the class.
            static std::string absolutionClassName(const std::vector<uint8_t>& data) {
                constexpr std::string_view table = "\x9F\xBF\x89";
                constexpr std::string_view first("\0\0\0\0\xFF\xFF\xFF\xFF", 8);
                const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
                const size_t tableAt = text.rfind(table);
                const size_t typeAt = tableAt == std::string_view::npos ? tableAt : text.find(first, tableAt);
                if (typeAt == std::string_view::npos) {
                    return {};
                }
                const View view(data, Format::Absolution);
                const size_t length = view.read<uint32_t>(typeAt + first.size());
                const size_t name = typeAt + first.size() + 4;
                return length == 0 || length > text.size() - name ? "" : std::string(text.substr(name, length - 1));
            }

            static std::string className(const std::vector<uint8_t>& data) {
                const View view(data, Format::Hitman3);
                const auto size = view.read<uint32_t>(8);
                size_t segment = View::start +
                    ((size & 0xFF) << 24 | (size & 0xFF00) << 8 | (size >> 8 & 0xFF00) | size >> 24); // big-endian
                while (segment + 8 <= data.size()) {
                    const auto type = view.read<uint32_t>(segment);
                    const auto length = view.read<uint32_t>(segment + 4);
                    const size_t content = segment + 8;
                    if (constexpr uint32_t typeNames = 0x3989BF9F; type == typeNames) {
                        const size_t offsets = view.read<uint32_t>(content);
                        // Past the offsets of the types, and their count, is the first: its index, size and name.
                        const size_t name = content + 4 + 4 * offsets + 4;
                        const auto nameLength = view.read<uint32_t>(name + 8);
                        if (nameLength == 0 || nameLength > data.size() || name + 12 + nameLength > data.size()) {
                            return {};
                        }
                        return {reinterpret_cast<const char*>(data.data() + name + 12), nameLength - 1};
                    }
                    segment = content + length;
                }
                return {};
            }

            Format format;
            const Layout& layout;
            const ReadResource& readResource;
        };

        struct Node;

        /// A property's value: where it is, and the template whose entities a reference in it means.
        struct Value {
            const Factory* owner = nullptr;
            size_t offset = 0;
            Node* scope = nullptr;
        };

        /// One entity of the level.
        struct Node {
            const Factory* factory = nullptr;
            Node* scope = nullptr; // of the template that it is in
            int index = 0; // in it
            bool isDeleted = false;
            std::vector<Node*> children; // a template's entities, or a set's aspects
            std::vector<std::pair<uint32_t, Value>> properties;
            std::vector<Node*> bricks;
            std::optional<Transform> world;

            [[nodiscard]] const SubEntity& sub() const {
                return scope->factory->subEntities[static_cast<size_t>(index)];
            }
        };

        Vector operator+(const Vector& a, const Vector& b) {
            return {a.x + b.x, a.y + b.y, a.z + b.z};
        }

        Vector operator*(const Vector& a, const float factor) {
            return {a.x * factor, a.y * factor, a.z * factor};
        }

        Transform multiply(const Transform& local, const Transform& parent) {
            const auto turn = [&parent](const Vector& vector) {
                return parent[0] * vector.x + parent[1] * vector.y + parent[2] * vector.z;
            };
            return {turn(local[0]), turn(local[1]), turn(local[2]), turn(local[3]) + parent[3]};
        }

        class Resolver {
        public:
            Resolver(const Format format, const ReadResource& read) : format(format), reader(format, read) {}

            Level resolve(const uint64_t root) {
                readFactories(root);
                if (factories.at(root).kind != Factory::Kind::Template) {
                    throw std::runtime_error("The level's entity template is not in the game's files");
                }
                level.templates = static_cast<size_t>(std::ranges::count_if(
                    factories, [](const auto& factory) { return factory.second.kind == Factory::Kind::Template; }));
                makeBrick(root);
                for (Node* brick : order) {
                    for (Node* child : brick->children) {
                        collect(*child);
                    }
                }
                return std::move(level);
            }

        private:
            /// Reads everything that the level is made of, a generation at a time, so that the reading can be parallel.
            void readFactories(const uint64_t root) {
                std::vector<uint64_t> pending = {root};
                std::set<uint64_t> seen = {root};
                while (!pending.empty()) {
                    std::vector<Factory> read(pending.size());
                    Threading::parallelFor(
                        pending.size(), [&](const size_t index) { read[index] = reader.read(pending[index]); });
                    pending.clear();
                    const auto add = [&](const uint64_t hash) {
                        if (seen.insert(hash).second) {
                            pending.push_back(hash);
                        }
                    };
                    for (Factory& factory : read) {
                        std::ranges::for_each(factory.bricks, add);
                        std::ranges::for_each(factory.aspects, add);
                        for (const SubEntity& sub : factory.subEntities) {
                            add(sub.factory);
                        }
                        factories.emplace(factory.hash, std::move(factory));
                    }
                }
            }

            /// A brick is there once, however many others are made of it, and before them: they change it.
            Node* makeBrick(const uint64_t hash) {
                if (const auto [found, isNew] = bricks.try_emplace(hash, nullptr); !isNew) {
                    return found->second; // null when a brick is made of itself
                }
                const Factory& factory = factories.at(hash);
                std::vector<Node*> own;
                for (const uint64_t brick : factory.bricks) {
                    own.push_back(factories.at(brick).kind == Factory::Kind::Template ? makeBrick(brick) : nullptr);
                }
                Node* node = make(hash, nullptr, 0);
                node->bricks = std::move(own);
                bricks[hash] = node;
                for (const auto& [entity, property] : factory.overrides) {
                    const auto [brick, index] = inBrick(*node, entity);
                    if (brick == nullptr) {
                        ++level.unresolved;
                        continue;
                    }
                    const Value value{&factory, property.value, node};
                    ++level.overrides;
                    if (entity.exposed.empty()) {
                        setOfEntity(*brick, index, property.id, value);
                    } else if (Node* target = exposed(*brick, index, entity.exposed)) {
                        set(*target, property.id, value);
                    }
                }
                for (const Reference& entity : factory.deleted) {
                    if (const auto [brick, index] = inBrick(*node, entity); brick != nullptr) {
                        brick->children[static_cast<size_t>(index)]->isDeleted = true;
                        ++level.deletedEntities;
                    } else {
                        ++level.unresolved;
                    }
                }
                order.push_back(node);
                return node;
            }

            static std::pair<Node*, int> inBrick(const Node& node, const Reference& entity) {
                if (entity.brick < 0 || static_cast<size_t>(entity.brick) >= node.bricks.size()) {
                    return {nullptr, 0};
                }
                Node* brick = node.bricks[static_cast<size_t>(entity.brick)];
                if (brick == nullptr) {
                    return {nullptr, 0};
                }
                const auto found = brick->factory->byId.find(entity.entityId);
                return found == brick->factory->byId.end() ? std::pair<Node*, int>{nullptr, 0}
                                                           : std::pair{brick, found->second};
            }

            Node* make(const uint64_t hash, Node* scope, const int index, const int depth = 0) {
                if (depth > maxDepth) {
                    throw std::runtime_error("An entity template is made of itself");
                }
                const Factory& factory = factories.at(hash);
                Node& node = nodes.emplace_back();
                node.factory = &factory;
                node.scope = scope;
                node.index = index;
                if (factory.kind == Factory::Kind::Template) {
                    node.children.reserve(factory.subEntities.size());
                    for (size_t sub = 0; sub < factory.subEntities.size(); ++sub) {
                        node.children.push_back(
                            make(factory.subEntities[sub].factory, &node, static_cast<int>(sub), depth + 1));
                    }
                    // After what each says of itself, what the template says of it.
                    for (size_t sub = 0; sub < factory.subEntities.size(); ++sub) {
                        for (const Property& property : factory.subEntities[sub].properties) {
                            setOfEntity(node, static_cast<int>(sub), property.id, {&factory, property.value, &node});
                        }
                    }
                } else if (factory.kind == Factory::Kind::Aspects) {
                    for (const uint64_t aspect : factory.aspects) {
                        node.children.push_back(make(aspect, scope, index, depth + 1));
                    }
                }
                return &node;
            }

            static const std::vector<Alias>* aliases(const Node& scope, const int index, const uint32_t property) {
                const auto& all = scope.factory->subEntities[static_cast<size_t>(index)].aliases;
                const auto found = all.find(property);
                return found == all.end() ? nullptr : &found->second;
            }

            static bool isEntity(const Node& scope, const int index) {
                return index >= 0 && static_cast<size_t>(index) < scope.children.size();
            }

            static bool has(const Node& node, const uint32_t property, const int depth) {
                switch (node.factory->kind) {
                case Factory::Kind::Template:
                    return !node.children.empty() && entityHas(node, node.factory->root, property, depth + 1);
                case Factory::Kind::Aspects:
                    return std::ranges::any_of(
                        node.children, [&](const Node* aspect) { return has(*aspect, property, depth + 1); });
                case Factory::Kind::Class:
                    return node.factory->findDefault(property) != nullptr;
                default:
                    return true;
                }
            }

            static bool aliasHas(
                const Node& scope, const int index, const uint32_t property, const Alias& alias, const int depth) {
                if (!isEntity(scope, alias.index)) {
                    return false;
                }
                return alias.index == index && alias.property == property
                    ? has(*scope.children[static_cast<size_t>(index)], property, depth + 1)
                    : entityHas(scope, alias.index, alias.property, depth + 1);
            }

            /// Whether the entity @p index of @p scope has a property, under that name or another.
            static bool entityHas(const Node& scope, const int index, const uint32_t property, const int depth) {
                if (depth > maxDepth) {
                    return false;
                }
                if (const std::vector<Alias>* others = aliases(scope, index, property)) {
                    for (const Alias& alias : *others) {
                        if (aliasHas(scope, index, property, alias, depth)) {
                            return true;
                        }
                    }
                }
                return has(*scope.children[static_cast<size_t>(index)], property, depth + 1);
            }

            /// Sets a property of the entity @p index of @p scope, or what it is another name for. A blueprint can have
            /// names for properties that its entities don't have, which the game passes over.
            static void setOfEntity(
                Node& scope, const int index, const uint32_t property, const Value& value, const int depth = 0) {
                bool isSet = false;
                if (const std::vector<Alias>* others = aliases(scope, index, property); others && depth < maxDepth) {
                    for (const Alias& alias : *others) {
                        if (!aliasHas(scope, index, property, alias, depth)) {
                            continue;
                        }
                        isSet = true;
                        if (alias.index == index && alias.property == property) {
                            set(*scope.children[static_cast<size_t>(index)], property, value, depth + 1);
                        } else {
                            setOfEntity(scope, alias.index, alias.property, value, depth + 1);
                        }
                    }
                }
                if (!isSet) {
                    set(*scope.children[static_cast<size_t>(index)], property, value, depth + 1);
                }
            }

            static void set(Node& node, const uint32_t property, const Value& value, const int depth = 0) {
                if (node.factory->kind == Factory::Kind::Template) {
                    if (!node.children.empty() && depth < maxDepth) {
                        setOfEntity(node, node.factory->root, property, value, depth + 1);
                    }
                    return;
                }
                const auto found =
                    std::ranges::find(node.properties, property, &std::pair<uint32_t, Value>::first);
                if (found == node.properties.end()) {
                    node.properties.emplace_back(property, value);
                } else {
                    found->second = value;
                }
                if (node.factory->kind == Factory::Kind::Aspects) {
                    for (Node* aspect : node.children) {
                        set(*aspect, property, value, depth + 1);
                    }
                }
            }

            /// The entity that a template is as a whole: its root, of its root, and so on.
            static const Node& leaf(const Node& node) {
                const Node* at = &node;
                while (at->factory->kind == Factory::Kind::Template && !at->children.empty()) {
                    at = at->children[static_cast<size_t>(at->factory->root)];
                }
                return *at;
            }

            static std::optional<Value> get(const Node& whole, const uint32_t property) {
                const Node& node = leaf(whole);
                const auto found =
                    std::ranges::find(node.properties, property, &std::pair<uint32_t, Value>::first);
                if (found != node.properties.end()) {
                    return found->second.offset != 0 ? std::optional(found->second) : std::nullopt;
                }
                if (const Property* own = node.factory->findDefault(property)) {
                    return own->value != 0 ? std::optional(Value{node.factory, own->value, nullptr}) : std::nullopt;
                }
                if (node.factory->kind == Factory::Kind::Aspects) {
                    for (const Node* aspect : node.children) {
                        if (const std::optional<Value> value = get(*aspect, property)) {
                            return value;
                        }
                    }
                }
                return std::nullopt;
            }

            template <typename Type> [[nodiscard]] std::optional<Type> read(const Node& node, const uint32_t id) const {
                const std::optional<Value> value = get(node, id);
                return value ? std::optional(View(value->owner->resource->data, format).read<Type>(value->offset))
                             : std::nullopt;
            }

            Node* target(Node& scope, const Reference& reference, const int depth) {
                if (reference.brick >= 0) {
                    const auto [brick, index] = inBrick(scope, reference);
                    return brick == nullptr ? nullptr : exposed(*brick, index, reference.exposed, depth + 1);
                }
                return isEntity(scope, reference.index)
                    ? exposed(scope, reference.index, reference.exposed, depth + 1)
                    : nullptr;
            }

            /// The entity that the entity @p index of @p scope exposes as @p name, or itself without a name.
            Node* exposed(Node& scope, const int index, const std::string& name, const int depth = 0) {
                Node* node = scope.children[static_cast<size_t>(index)];
                if (name.empty() || depth > maxDepth) {
                    return node;
                }
                const SubEntity& sub = scope.factory->subEntities[static_cast<size_t>(index)];
                if (const auto found = sub.exposed.find(name); found != sub.exposed.end()) {
                    return found->second.empty() ? nullptr : target(scope, found->second.front(), depth);
                }
                if (node->factory->kind == Factory::Kind::Template && !node->children.empty()) {
                    return exposed(*node, node->factory->root, name, depth + 1);
                }
                return node;
            }

            /// The entity in a template that gives the whole its place.
            static Node* spatial(Node* node) {
                while (node->factory->kind == Factory::Kind::Template && !node->children.empty()) {
                    const SubEntity& root = node->factory->subEntities[static_cast<size_t>(node->factory->root)];
                    const auto found = root.interfaces.find("zspatialentity");
                    const int index = found != root.interfaces.end() && isEntity(*node, found->second)
                        ? found->second
                        : node->factory->root;
                    node = node->children[static_cast<size_t>(index)];
                }
                return node;
            }

            /// The entity that a property of @p node refers to.
            Node* referenced(const Node& node, const uint32_t property) {
                const std::optional<Value> value = get(node, property);
                if (!value || value->scope == nullptr) {
                    return nullptr;
                }
                const View view(value->owner->resource->data, format);
                Node* found = target(*value->scope, readReference(view, value->offset, format), 0);
                return found == nullptr ? nullptr : spatial(found);
            }

            Node* parent(const Node& node) {
                return referenced(node, parentId);
            }

            const Transform& world(Node& node, const int depth = 0) {
                if (!node.world) {
                    Transform transform = read<Transform>(node, transformId)
                                              .value_or(Transform{Vector{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}});
                    if (Node* above = parent(node); above != nullptr && above != &node && depth < maxDepth) {
                        transform = multiply(transform, world(*above, depth + 1));
                    }
                    node.world = transform;
                }
                return *node.world;
            }

            [[nodiscard]] uint64_t resource(const Node& node, const uint32_t property) const {
                const std::optional<Value> value = get(node, property);
                if (!value) {
                    return 0;
                }
                // ZRuntimeResourceID: the high half, then the index of the reference.
                const auto index = View(value->owner->resource->data, format).read<int32_t>(value->offset + 4);
                const std::vector<uint64_t>& references = value->owner->resource->references;
                return index >= 0 && static_cast<size_t>(index) < references.size()
                    ? references[static_cast<size_t>(index)]
                    : 0;
            }

            static bool isOfClass(const Node& whole, const std::string_view className) {
                const Node& node = leaf(whole);
                return node.factory->kind == Factory::Kind::Aspects
                    ? std::ranges::any_of(
                          node.children, [&](const Node* aspect) { return isOfClass(*aspect, className); })
                    : node.factory->className == className;
            }

            template <typename Of> Of describe(Node& node) {
                const Node* outer = &node;
                while (outer->scope != nullptr && outer->scope->scope != nullptr) {
                    const Factory& factory = *outer->scope->factory;
                    if (outer->index != factory.root) {
                        const auto& interfaces = factory.subEntities[static_cast<size_t>(factory.root)].interfaces;
                        const auto geometry = interfaces.find("zgeomentity");
                        if (geometry == interfaces.end() || geometry->second != outer->index) {
                            break;
                        }
                    }
                    outer = outer->scope;
                }
                Of described;
                char id[17];
                if (format == Format::Absolution) {
                    // The low half of the blueprint's ID, and the entity's index in it.
                    std::snprintf(id, sizeof(id), "%08x%08x",
                        static_cast<uint32_t>(outer->scope->factory->blueprint), static_cast<uint32_t>(outer->index));
                } else {
                    std::snprintf(
                        id, sizeof(id), "%016llx", static_cast<unsigned long long>(outer->sub().id));
                }
                described.id = id;
                described.name = outer->sub().name;
                described.transform = world(node);
                return described;
            }

            void addMesh(Node& node, const uint64_t prim) {
                Mesh mesh = describe<Mesh>(node);
                mesh.prim = prim;
                // Of its geometry alone, not of the entities in it.
                if (const std::optional<Vector> scale = read<Vector>(node, scaleId)) {
                    mesh.transform[0] = mesh.transform[0] * scale->x;
                    mesh.transform[1] = mesh.transform[1] * scale->y;
                    mesh.transform[2] = mesh.transform[2] * scale->z;
                }
                mesh.collision = resource(node, collisionId);
                if (format == Format::Absolution && !isOfClass(node, "zstaticphysicsaspect")) {
                    mesh.collision = 0;
                }
                Node* above = &node;
                for (int depth = 0; above != nullptr && depth < maxDepth; ++depth) {
                    mesh.isVisible = mesh.isVisible && read<uint8_t>(*above, visibleId).value_or(1) != 0;
                    if (mesh.roomId.empty() && isOfClass(*above, "zroomentity")) {
                        const Entity room = describe<Entity>(*above);
                        mesh.roomId = room.id;
                        mesh.roomName = room.name;
                    }
                    Node* next = parent(*above);
                    above = next == above ? nullptr : next;
                }
                level.meshes.push_back(std::move(mesh));
            }

            void addRoom(Node& node) {
                Room room = describe<Room>(node);
                room.extentMin = read<Vector>(node, roomMinId).value_or(Vector{});
                room.extentMax = read<Vector>(node, roomMaxId).value_or(Vector{});
                room.isOutside = read<uint8_t>(node, outsideId).value_or(0) != 0;
                level.rooms.push_back(std::move(room));
            }

            void addRoomVolume(Node& node, const bool isInclude) {
                RoomVolume volume = describe<RoomVolume>(node);
                volume.isInclude = isInclude;
                volume.size = read<Vector>(node, sizeId).value_or(Vector{1, 1, 1});
                Node* above = parent(node);
                for (int depth = 0; above != nullptr && depth < maxDepth; ++depth) {
                    if (isOfClass(*above, "zroomentity")) {
                        volume.roomId = describe<Entity>(*above).id;
                        break;
                    }
                    above = parent(*above);
                }
                level.roomVolumes.push_back(std::move(volume));
            }

            Gate::Side gateSide(const Node& node, const GateSideIds& ids) {
                Gate::Side side;
                Node* room = referenced(node, ids.room);
                if (room != nullptr && isOfClass(*room, "zroomproxyentity")) { // of a room in another brick
                    room = referenced(*room, targetRoomId);
                }
                if (room != nullptr && isOfClass(*room, "zroomentity")) {
                    side.roomId = describe<Entity>(*room).id;
                }
                if (const auto angles = read<std::array<float, 2>>(node, ids.fadeAngles)) {
                    side.fadeAngleMin = (*angles)[0];
                    side.fadeAngleMax = (*angles)[1];
                }
                side.fadeLength = read<float>(node, ids.fadeLength).value_or(side.fadeLength);
                side.fadeStart = read<float>(node, ids.fadeStart).value_or(side.fadeStart);
                return side;
            }

            void addGate(Node& node) {
                Gate gate = describe<Gate>(node);
                gate.size = read<Vector>(node, portalSizeId).value_or(Vector{});
                gate.left = gateSide(node, leftIds);
                gate.right = gateSide(node, rightIds);
                gate.disablesCulling = read<uint8_t>(node, disableCullingId).value_or(0) != 0;
                level.gates.push_back(std::move(gate));
            }

            void addLight(Node& node) {
                Light light = describe<Light>(node);
                light.type = read<uint8_t>(node, lightTypeId).value_or(static_cast<uint8_t>(light.type));
                light.color = read<Vector>(node, colorId).value_or(light.color);
                light.power = read<float>(node, powerId).value_or(light.power);
                if (const auto attenuation = read<std::array<float, 2>>(node, farAttenuationId)) {
                    light.farAttenuationEnd = std::max((*attenuation)[0], (*attenuation)[1]);
                }
                if (const auto angles = read<std::array<float, 2>>(node, angularAttenuationId)) {
                    light.angleStart = (*angles)[0];
                    light.angleEnd = (*angles)[1];
                }
                light.aspect = read<float>(node, aspectId).value_or(light.aspect);
                light.capsuleHeight = read<float>(node, capsuleHeightId).value_or(light.capsuleHeight);
                light.boxSize = read<Vector>(node, boxSizeId).value_or(light.boxSize);
                light.isVisible = read<uint8_t>(node, visibleId).value_or(1) != 0;
                light.castsShadows = read<uint8_t>(node, castShadowsId).value_or(1) != 0;
                light.isSpecial = std::ranges::any_of(specialLightIds,
                    [&](const uint32_t property) { return read<uint8_t>(node, property).value_or(0) != 0; });
                level.lights.push_back(std::move(light));
            }

            /// Adds what NavKit has a use for of an entity and of what is in it.
            void collect(Node& node, const Node* skipped = nullptr) {
                if (node.isDeleted) {
                    return;
                }
                if (node.factory->kind == Factory::Kind::Template) {
                    for (Node* child : node.children) {
                        collect(*child, skipped);
                    }
                    return;
                }
                if (&node == skipped) {
                    return;
                }
                ++level.entities;
                if (const uint64_t prim = resource(node, resourceId);
                    prim != 0 && (format == Format::Absolution || isPrim(prim))) {
                    addMesh(node, prim);
                } else if (isOfClass(node, "zpfboxentity")) {
                    Box box = describe<Box>(node);
                    box.type = read<int32_t>(node, boxTypeId).value_or(0);
                    box.size = read<Vector>(node, sizeId).value_or(Vector{1, 1, 1});
                    level.pathfindingBoxes.push_back(std::move(box));
                } else if (isOfClass(node, "zroomentity")) {
                    addRoom(node);
                } else if (isOfClass(node, "zroomincludeentity")) {
                    addRoomVolume(node, true);
                } else if (isOfClass(node, "zroomexcludeentity")) {
                    addRoomVolume(node, false);
                } else if (isOfClass(node, "zgateentity")) {
                    addGate(node);
                } else if (isOfClass(node, "zlightentity") || isOfClass(node, "zdarklightentity")) {
                    addLight(node);
                }
                // An aspect can be a template, whose other entities are the level's too.
                for (Node* aspect : node.children) {
                    if (aspect->factory->kind == Factory::Kind::Template) {
                        collect(*aspect, &leaf(*aspect));
                    }
                }
            }

            bool isPrim(const uint64_t hash) {
                const auto [found, isNew] = prims.try_emplace(hash, false);
                if (isNew) {
                    const std::shared_ptr<const Resource> read = reader.typeOf(hash);
                    found->second = read && read->type == "PRIM";
                }
                return found->second;
            }

            Format format;
            FactoryReader reader;
            std::unordered_map<uint64_t, Factory> factories;
            std::deque<Node> nodes; // which doesn't move them as it grows
            std::unordered_map<uint64_t, Node*> bricks;
            std::vector<Node*> order;
            std::unordered_map<uint64_t, bool> prims;
            Level level;
        };
    } // namespace

    Level resolve(const uint64_t root, const Format format, const ReadResource& read) {
        return Resolver(format, read).resolve(root);
    }
} // namespace TemplateResolver
