// What NavKit reads from the games' files into memory: resource packages, entity templates, and the GLBs it writes
// itself. The files here are made by the tests, as the games' own can't be in the repository.

#include "../include/NavKit/adapter/RecastAdapter.h"
#include "../include/NavKit/model/SceneGeometry.h"
#include "../include/NavKit/render/Model.h"
#include "../include/NavKit/util/RpkgFile.h"
#include "../include/NavKit/util/TemplateResolver.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
    void check(const bool condition, const std::string_view message) {
        if (!condition) {
            throw std::runtime_error(std::string(message));
        }
    }

    bool isNear(const float a, const float b) {
        return std::abs(a - b) < 0.0005f;
    }

    void run(const std::string_view name, const std::function<void()>& test) {
        test();
        std::cout << "[pass] " << name << std::endl;
    }

    class TempFile {
    public:
        explicit TempFile(const std::string& name) :
            path(std::filesystem::temp_directory_path() /
                (std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + name)) {}
        ~TempFile() {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
        TempFile(const TempFile&) = delete;
        TempFile& operator=(const TempFile&) = delete;

        const std::filesystem::path path;
    };

    template <typename Value> void append(std::vector<uint8_t>& data, const Value& value) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
        data.insert(data.end(), bytes, bytes + sizeof(Value));
    }

    void testResourcePackage() {
        constexpr uint64_t plain = 0x00A3CA4AFEFA7814;
        constexpr uint64_t scrambled = 0x00AE6F920626B627;
        const std::string plainData = "plain data";
        std::string scrambledData = "scrambled";
        constexpr uint8_t key[] = {0xDC, 0x45, 0xA6, 0x9C, 0xD3, 0x72, 0x4C, 0xAB};

        std::vector<uint8_t> headers;
        const auto addHeader = [&](const char* type, const uint32_t size, const std::vector<uint64_t>& references) {
            headers.insert(headers.end(), type, type + 4);
            append(headers, static_cast<uint32_t>(references.empty() ? 0 : 4 + references.size() * 9));
            append(headers, uint32_t{0}); // states
            append(headers, size);
            append(headers, uint32_t{0}); // memory
            append(headers, uint32_t{0}); // video memory
            if (!references.empty()) {
                append(headers, static_cast<uint32_t>(references.size() | 0x40000000)); // the flags come first
                headers.insert(headers.end(), references.size(), 0x1F);
                for (const uint64_t reference : references) {
                    append(headers, reference);
                }
            }
        };
        addHeader("MIRP", static_cast<uint32_t>(plainData.size()), {scrambled, 7}); // types are stored backwards
        addHeader("COLA", static_cast<uint32_t>(scrambledData.size()), {});

        std::vector<uint8_t> package;
        for (const char character : std::string_view("2KPR")) {
            package.push_back(static_cast<uint8_t>(character));
        }
        append(package, uint32_t{1});
        package.insert(package.end(), {0, 0, 1, 'x', 'x'}); // patch 1
        append(package, uint32_t{2});
        append(package, uint32_t{40});
        append(package, static_cast<uint32_t>(headers.size()));
        append(package, uint32_t{1}); // which takes a resource away
        append(package, uint64_t{99});
        const uint64_t data = package.size() + 40 + headers.size();
        append(package, plain);
        append(package, data);
        append(package, uint32_t{0});
        append(package, scrambled);
        append(package, data + plainData.size());
        append(package, uint32_t{0x80000000});
        package.insert(package.end(), headers.begin(), headers.end());
        package.insert(package.end(), plainData.begin(), plainData.end());
        for (size_t index = 0; index < scrambledData.size(); ++index) {
            package.push_back(static_cast<uint8_t>(scrambledData[index]) ^ key[index % sizeof(key)]);
        }

        const TempFile file("chunk0patch1.rpkg");
        std::ofstream(file.path, std::ios::binary)
            .write(reinterpret_cast<const char*>(package.data()), static_cast<std::streamsize>(package.size()));
        const RpkgFile rpkg(file.path);
        check(rpkg.contains(plain) && rpkg.contains(scrambled) && !rpkg.contains(99),
            "a package should list its resources");
        const RpkgFile::Resource prim = rpkg.read(plain);
        check(prim.type == "PRIM" && std::string(prim.data.begin(), prim.data.end()) == plainData,
            "a resource should be read as it is");
        check(prim.references == std::vector<uint64_t>{scrambled, 7}, "a resource should have its references in order");
        const RpkgFile::Resource aloc = rpkg.read(scrambled);
        check(aloc.type == "ALOC" && std::string(aloc.data.begin(), aloc.data.end()) == scrambledData,
            "a scrambled resource should be unscrambled");
        check(rpkg.read(plain, false).data.empty(), "a resource can be read without its data");
        bool isRefused = false;
        try {
            std::ofstream(file.path, std::ios::binary | std::ios::trunc) << "not a package, but long enough to be one";
            const RpkgFile notOne(file.path);
        } catch (const std::runtime_error&) {
            isRefused = true;
        }
        check(isRefused, "a file that isn't a package should be refused");
    }

    SceneGeometry sampleGeometry() {
        SceneGeometry geometry;
        SceneGeometry::Part floor;
        floor.surface = SceneGeometry::Surface::Collision;
        floor.positions = {0, 0, 0, 2, 0, 0, 2, 3, 0, 0, 3, 0};
        floor.indices = {0, 1, 2, 0, 2, 3};
        SceneGeometry::Part drawn = floor;
        drawn.surface = SceneGeometry::Surface::Plain;
        drawn.material = "00DD3014256B1DC0";
        drawn.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
        drawn.uvs = {0, 0, 1, 0, 1, 1, 0, 1};
        geometry.shapes = {{floor}, {drawn}};
        geometry.objects.push_back({"floor_1", 0, glm::translate(glm::mat4(1.0f), glm::vec3(10, 20, 30))});
        geometry.objects.push_back({"floor_2", 0, glm::mat4(1.0f)});
        geometry.objects.push_back({"drawn \"3\"", 1, glm::mat4(1.0f)});
        return geometry;
    }

    void testGeometryGlb() {
        const SceneGeometry geometry = sampleGeometry();
        SceneGeometry::Look look;
        SceneGeometry::Material material;
        material.texture = "wood";
        look.materials[geometry.materials().front()] = material;
        look.images["wood"] = {2, 2, std::vector<uint8_t>(16, 200)};

        const TempFile file("scene.glb");
        geometry.writeGlb(file.path, look);

        const RecastAdapter& recast = RecastAdapter::getInstance();
        check(recast.loadInputGeom(geometry), "Recast should take a scene mesh in memory");
        const int verticesInMemory = recast.getVertCount();
        check(recast.loadInputGeom(file.path.string()), "Recast should take the scene mesh's GLB");
        check(verticesInMemory == recast.getVertCount() && verticesInMemory == 12,
            "Recast should have the same vertices of a scene mesh and its GLB");

        const auto describe = [](const Model& model) {
            size_t indices = 0;
            size_t textured = 0;
            glm::vec3 min(1000);
            glm::vec3 max(-1000);
            for (const Mesh& mesh : model.meshes) {
                indices += mesh.indices.size();
                textured += mesh.textures.empty() ? 0 : mesh.indices.size();
                for (const Vertex& vertex : mesh.vertices) {
                    min = glm::min(min, vertex.position);
                    max = glm::max(max, vertex.position);
                    check(isNear(vertex.normal.y, 1), "the floors should face up, in the GLB's coordinates");
                }
            }
            check(indices == 18 && textured == 6, "a model should have every triangle, and textures where they belong");
            check(isNear(min.x, 0) && isNear(min.y, 0) && isNear(min.z, -23) && isNear(max.x, 12) &&
                    isNear(max.y, 30) && isNear(max.z, 0),
                "a model should be in the GLB's coordinates, Y up");
        };
        Model inMemory;
        inMemory.loadModelData(geometry, look);
        describe(inMemory);
        Model fromFile;
        fromFile.loadModelData(file.path.string());
        describe(fromFile);

        bool isRefused = false;
        try {
            SceneGeometry().writeGlb(file.path);
        } catch (const std::runtime_error&) {
            isRefused = true;
        }
        check(isRefused, "a scene mesh without triangles should not be written");
    }

    /// Serialized data of HITMAN 3: pointers are from the end of the 16-byte header.
    class Bin1 {
    public:
        explicit Bin1(const size_t rootSize) {
            allocate(rootSize);
        }

        size_t allocate(const size_t size) {
            const size_t offset = data.size() - 16;
            data.resize(data.size() + (size + 7) / 8 * 8, 0xFF); // null pointers
            return offset;
        }

        template <typename Value> void put(const size_t offset, const Value& value) {
            std::memcpy(data.data() + 16 + offset, &value, sizeof(Value));
        }

        void string(const size_t offset, const std::string& text) {
            const size_t at = allocate(text.size() + 1);
            std::memcpy(data.data() + 16 + at, text.c_str(), text.size() + 1);
            put(offset, static_cast<uint64_t>(text.size() | 0x40000000));
            put(offset + 8, static_cast<uint64_t>(at));
        }

        size_t array(const size_t offset, const size_t count, const size_t itemSize) {
            const size_t begin = allocate(count * itemSize);
            put(offset, static_cast<uint64_t>(begin));
            put(offset + 8, static_cast<uint64_t>(begin + count * itemSize));
            put(offset + 16, static_cast<uint64_t>(begin + count * itemSize));
            return begin;
        }

        void reference(const size_t offset, const uint64_t id, const int brick, const int index) {
            put(offset, id);
            put(offset + 8, brick);
            put(offset + 12, index);
            string(offset + 16, "");
        }

        std::vector<uint8_t> data = std::vector<uint8_t>(16);
    };

    uint32_t crc(const std::string_view text) {
        uint32_t value = ~0u;
        for (const char character : text) {
            value ^= static_cast<uint8_t>(character);
            for (int bit = 0; bit < 8; ++bit) {
                value = value >> 1 ^ ((value & 1) != 0 ? 0xEDB88320 : 0);
            }
        }
        return ~value;
    }

    struct Property {
        std::string name;
        std::function<size_t(Bin1&)> write; // returns where the value is
    };

    struct Sub {
        int factory; // index of the reference
        uint64_t id;
        std::string name;
        std::vector<Property> properties;
    };

    Property placed(const float x, const float y, const float z, const float scale = 1) {
        return {"m_mTransform", [=](Bin1& bin) {
                    const size_t at = bin.allocate(48);
                    const float rows[12] = {scale, 0, 0, 0, scale, 0, 0, 0, scale, x, y, z};
                    for (size_t index = 0; index < 12; ++index) {
                        bin.put(at + index * 4, rows[index]);
                    }
                    return at;
                }};
    }

    Property childOf(const int index) {
        return {"m_eidParent", [=](Bin1& bin) {
                    const size_t at = bin.allocate(32);
                    bin.reference(at, 0, -1, index);
                    return at;
                }};
    }

    Property resource(const std::string& name, const uint32_t reference) {
        return {name, [=](Bin1& bin) {
                    const size_t at = bin.allocate(8);
                    bin.put(at, uint32_t{0});
                    bin.put(at + 4, reference);
                    return at;
                }};
    }

    void putProperty(Bin1& bin, const size_t at, const Property& property) {
        bin.put(at, crc(property.name));
        const size_t value = property.write(bin);
        bin.put(at + 16, static_cast<uint64_t>(value));
    }

    using Files = std::map<uint64_t, std::shared_ptr<const TemplateResolver::Resource>>;

    struct Changes {
        std::vector<int> bricks; // indices of the references
        std::vector<std::pair<uint64_t, Property>> overrides; // of entities of the first brick
        std::vector<uint64_t> deleted;
    };

    void addTemplate(Files& files, const uint64_t hash, std::vector<uint64_t> references, const std::vector<Sub>& subs,
        const Changes& changes = {}) {
        Bin1 temp(0x58);
        temp.put(4, static_cast<int32_t>(references.size())); // the blueprint
        temp.put(8, 0); // the root
        Bin1 blueprint(0xC8);
        const size_t factories = temp.array(0x10, subs.size(), 112);
        const size_t blueprints = blueprint.array(8, subs.size(), 168);
        for (size_t index = 0; index < subs.size(); ++index) {
            const size_t from = factories + index * 112;
            temp.put(from + 0x20, subs[index].factory);
            const size_t properties = temp.array(from + 0x28, subs[index].properties.size(), 24);
            for (size_t property = 0; property < subs[index].properties.size(); ++property) {
                putProperty(temp, properties + property * 24, subs[index].properties[property]);
            }
            const size_t to = blueprints + index * 168;
            blueprint.put(to + 0x28, subs[index].id);
            blueprint.string(to + 0x38, subs[index].name);
        }
        if (!changes.bricks.empty()) {
            const size_t bricks = temp.array(0x40, changes.bricks.size(), 4);
            for (size_t index = 0; index < changes.bricks.size(); ++index) {
                temp.put(bricks + index * 4, changes.bricks[index]);
            }
        }
        const size_t overrides = temp.array(0x28, changes.overrides.size(), 56);
        for (size_t index = 0; index < changes.overrides.size(); ++index) {
            temp.reference(overrides + index * 56, changes.overrides[index].first, 0, -1);
            putProperty(temp, overrides + index * 56 + 32, changes.overrides[index].second);
        }
        const size_t deleted = blueprint.array(0x80, changes.deleted.size(), 32);
        for (size_t index = 0; index < changes.deleted.size(); ++index) {
            blueprint.reference(deleted + index * 32, changes.deleted[index], 0, -1);
        }
        const uint64_t blueprintHash = hash | 0x1000;
        references.push_back(blueprintHash);
        files[hash] = std::make_shared<TemplateResolver::Resource>(
            TemplateResolver::Resource{"TEMP", std::move(temp.data), std::move(references)});
        files[blueprintHash] = std::make_shared<TemplateResolver::Resource>(
            TemplateResolver::Resource{"TBLU", std::move(blueprint.data), {}});
    }

    /// A class with the properties of a mesh.
    void addClass(Files& files, const uint64_t hash, const std::string& className = "") {
        Bin1 cppt(0x20);
        const std::vector<std::string> names = {
            "m_mTransform", "m_eidParent", "m_ResourceID", "m_CollisionResourceID", "m_PrimitiveScale"};
        const size_t properties = cppt.array(8, names.size(), 24);
        for (size_t index = 0; index < names.size(); ++index) {
            cppt.put(properties + index * 24, crc(names[index]));
        }
        std::vector<uint64_t> references;
        if (!className.empty()) {
            // Its blueprint, whose types follow its data: a segment of their offsets, count, and names.
            const std::string name = className + '\0';
            std::vector<uint8_t> cblu(16);
            append(cblu, uint32_t{0x3989BF9F});
            append(cblu, static_cast<uint32_t>(4 + 4 + 4 + 12 + name.size()));
            append(cblu, uint32_t{1});
            append(cblu, uint32_t{0});
            append(cblu, uint32_t{1});
            append(cblu, uint64_t{0});
            append(cblu, static_cast<uint32_t>(name.size()));
            cblu.insert(cblu.end(), name.begin(), name.end());
            references.push_back(hash | 0x1000);
            files[hash | 0x1000] = std::make_shared<TemplateResolver::Resource>(
                TemplateResolver::Resource{"CBLU", std::move(cblu), {}});
        }
        files[hash] = std::make_shared<TemplateResolver::Resource>(
            TemplateResolver::Resource{"CPPT", std::move(cppt.data), std::move(references)});
    }

    template <typename Value> Property valued(const std::string& name, const Value& value) {
        return {name, [=](Bin1& bin) {
                    const size_t at = bin.allocate(sizeof(Value));
                    bin.put(at, value);
                    return at;
                }};
    }

    void testRoomsAndLights() {
        constexpr uint64_t room = 1, gate = 2, include = 3, light = 4, level = 0x30;
        using Vector = TemplateResolver::Vector;
        Files files;
        addClass(files, room, "ZRoomEntity");
        addClass(files, gate, "ZGateEntity");
        addClass(files, include, "ZRoomIncludeEntity");
        addClass(files, light, "ZLightEntity");
        const auto refers = [](const std::string& name, const int index) {
            return Property{name, childOf(index).write};
        };
        addTemplate(files, level, {room, gate, include, light},
            {{0, 0xA1, "Hall",
                 {placed(10, 0, 0), valued("m_vRoomMin", Vector{-1, -2, -3}), valued("m_vRoomMax", Vector{4, 5, 6}),
                     valued("m_bOutside", uint8_t{1})}},
                {1, 0xA2, "Door",
                    {placed(14, 0, 0), valued("m_vPortalSize", Vector{2, 0.1f, 3}), refers("m_RoomLeft", 0),
                        valued("m_vLeftFadeAngles", std::array<float, 2>{5, 50})}},
                {2, 0xA3, "Alcove", {placed(0, 3, 0), childOf(0), valued("m_vGlobalSize", Vector{1, 2, 3})}},
                {3, 0xA4, "Lamp",
                    {placed(0, 0, 2), childOf(0), valued("m_eLightType", int32_t{3}),
                        valued("m_diffuseColor", Vector{1, 0.5f, 0.25f}), valued("m_fDiffusePower", 7.0f),
                        valued("m_vFarAttenuation", std::array<float, 2>{2, 9}), valued("m_bCastShadows", uint8_t{0}),
                        valued("m_bGIOnlyLight", uint8_t{1})}}});
        const TemplateResolver::Level resolved = TemplateResolver::resolve(level, TemplateResolver::Format::Hitman3,
            [&files](const uint64_t hash) -> std::shared_ptr<const TemplateResolver::Resource> {
                const auto found = files.find(hash);
                return found == files.end() ? nullptr : found->second;
            });
        check(resolved.rooms.size() == 1 && resolved.gates.size() == 1 && resolved.roomVolumes.size() == 1 &&
                resolved.lights.size() == 1,
            "a level should have its rooms, gates, room volumes and lights");
        const TemplateResolver::Room& hall = resolved.rooms.front();
        check(isNear(hall.extentMin.z, -3) && isNear(hall.extentMax.y, 5) && hall.isOutside,
            "a room should have its extents, and whether it is outside");
        const TemplateResolver::Gate& door = resolved.gates.front();
        check(isNear(door.size.x, 2) && isNear(door.size.z, 3) && door.left.roomId == hall.id &&
                door.right.roomId.empty(),
            "a gate should have its size and the rooms of its sides, or none");
        check(isNear(door.left.fadeAngleMin, 5) && isNear(door.left.fadeAngleMax, 50) &&
                isNear(door.right.fadeAngleMax, 30),
            "a side of a gate should have its own fade, or the usual one");
        const TemplateResolver::RoomVolume& alcove = resolved.roomVolumes.front();
        check(alcove.isInclude && alcove.roomId == hall.id && isNear(alcove.size.y, 2) &&
                isNear(alcove.transform[3].x, 10) && isNear(alcove.transform[3].y, 3),
            "a room volume should be of the room it is in, and placed by it");
        const TemplateResolver::Light& lamp = resolved.lights.front();
        check(lamp.type == 3 && isNear(lamp.color.y, 0.5f) && isNear(lamp.power, 7) &&
                isNear(lamp.farAttenuationEnd, 9) && !lamp.castsShadows && lamp.isSpecial && lamp.isVisible &&
                isNear(lamp.transform[3].x, 10) && isNear(lamp.transform[3].z, 2),
            "a light should have its properties, and be placed by its parent");
    }

    void testTemplates() {
        constexpr uint64_t geometry = 1, prim = 2, aloc = 3, prop = 0x10, brick = 0x20, level = 0x30;
        Files files;
        addClass(files, geometry);
        for (const auto& [hash, type] : {std::pair{prim, "PRIM"}, {aloc, "ALOC"}}) {
            files[hash] = std::make_shared<TemplateResolver::Resource>(TemplateResolver::Resource{type, {}, {}});
        }
        // A chair with a cushion half a metre above it.
        addTemplate(files, prop, {geometry, prim, aloc},
            {{0, 0xA1, "Chair", {resource("m_ResourceID", 1), resource("m_CollisionResourceID", 2)}},
                {0, 0xA2, "Cushion", {placed(0, 0, 0.5f), childOf(0), resource("m_ResourceID", 1)}}});
        const Property doubled{"m_PrimitiveScale", [](Bin1& bin) {
                                   const size_t at = bin.allocate(12);
                                   for (size_t axis = 0; axis < 3; ++axis) {
                                       bin.put(at + axis * 4, 2.0f);
                                   }
                                   return at;
                               }};
        addTemplate(files, brick, {geometry, prop},
            {{0, 0xB1, "Root", {placed(100, 0, 0)}}, {1, 0xB2, "Chair_01", {placed(1, 0, 0), childOf(0)}},
                {1, 0xB3, "Chair_02", {placed(2, 0, 0), childOf(0), doubled}},
                {1, 0xB4, "Chair_03", {placed(3, 0, 0), childOf(0)}}});
        addTemplate(files, level, {geometry, brick}, {{0, 0xC1, "Level", {}}},
            {.bricks = {1}, .overrides = {{0xB2, placed(1, 7, 0)}}, .deleted = {0xB4}});

        const TemplateResolver::ReadResource read =
            [&files](const uint64_t hash) -> std::shared_ptr<const TemplateResolver::Resource> {
            const auto found = files.find(hash);
            return found == files.end() ? nullptr : found->second;
        };
        const TemplateResolver::Level resolved =
            TemplateResolver::resolve(level, TemplateResolver::Format::Hitman3, read);
        check(resolved.unresolved == 0 && resolved.overrides == 1 && resolved.deletedEntities == 1,
            "a level's overrides and deletions of its bricks' entities should all be found");
        std::map<std::string, std::vector<TemplateResolver::Mesh>> byId;
        for (const TemplateResolver::Mesh& mesh : resolved.meshes) {
            byId[mesh.id].push_back(mesh);
        }
        check(resolved.meshes.size() == 4 && !byId.contains("00000000000000b4"),
            "a level should have the meshes of its bricks, but not those it deletes");
        const auto isAt = [](const TemplateResolver::Mesh& mesh, const float x, const float y, const float z) {
            return isNear(mesh.transform[3].x, x) && isNear(mesh.transform[3].y, y) && isNear(mesh.transform[3].z, z);
        };
        const std::vector<TemplateResolver::Mesh>& moved = byId["00000000000000b2"];
        check(moved.size() == 1 && moved[0].name == "Chair_01" && isAt(moved[0], 101, 7, 0),
            "a mesh should be where its level moves it, under its parent, with the name of the outermost entity");
        check(moved[0].prim == prim && moved[0].collision == aloc, "a mesh should have its PRIM and ALOC");
        const std::vector<TemplateResolver::Mesh>& scaled = byId["00000000000000b3"];
        check(scaled.size() == 1 && isNear(scaled[0].transform[0].x, 2) && isAt(scaled[0], 102, 0, 0),
            "a mesh's own scale should apply to its geometry");
        const std::vector<TemplateResolver::Mesh>& cushions = byId["00000000000000a2"];
        check(cushions.size() == 2, "each use of a template should have its entities");
        for (const TemplateResolver::Mesh& cushion : cushions) {
            check((isAt(cushion, 101, 7, 0.5f) || isAt(cushion, 102, 0, 0.5f)) && isNear(cushion.transform[0].x, 1) &&
                    cushion.collision == 0,
                "an entity should be placed by its parent in its own copy of the template, without its mesh's scale");
        }

        bool isRefused = false;
        try {
            TemplateResolver::resolve(level, TemplateResolver::Format::FirstLight, read);
        } catch (const std::runtime_error&) {
            isRefused = true;
        }
        check(isRefused, "templates of another layout should be refused rather than read as an empty level");
    }
} // namespace

void runOfflineTests() {
    run("Resource package reading", testResourcePackage);
    run("Scene mesh in memory and as a GLB", testGeometryGlb);
    run("Levels from entity templates", testTemplates);
    run("Rooms, gates and lights from entity templates", testRoomsAndLights);
}
