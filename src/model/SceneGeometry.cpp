#include "../../include/NavKit/model/SceneGeometry.h"

#include <algorithm>
#include <array>
#include <assimp/material.h>
#include <assimp/scene.h>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

#include "../../include/NavKit/render/Mesh.h"
#include "../../include/NavKit/util/Threading.h"

void SceneGeometry::Part::add(const std::vector<float>& otherPositions, const std::vector<uint32_t>& otherIndices) {
    const auto firstVertex = static_cast<uint32_t>(positions.size() / 3);
    positions.insert(positions.end(), otherPositions.begin(), otherPositions.end());
    indices.reserve(indices.size() + otherIndices.size());
    for (const uint32_t index : otherIndices) {
        indices.push_back(firstVertex + index);
    }
}

size_t SceneGeometry::triangleCount() const {
    size_t count = 0;
    for (const Object& object : objects) {
        for (const Part& part : shapes[object.shape]) {
            count += part.indices.size() / 3;
        }
    }
    return count;
}

const char* SceneGeometry::materialName(const Surface surface) {
    switch (surface) {
    case Surface::Collision:
        return COLLISION_MATERIAL_NAME;
    case Surface::Stairs:
        return STAIRS_MATERIAL_NAME;
    case Surface::Water:
        return WATER_MATERIAL_NAME;
    default:
        return "";
    }
}

glm::mat4 SceneGeometry::toYUp(const glm::mat4& transform) {
    // (x, y, z) becomes (x, z, -y).
    const glm::mat4 yUp(1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1);
    return yUp * transform;
}

std::vector<std::string> SceneGeometry::materials() const {
    std::set<std::string> hashes;
    for (const Shape& shape : shapes) {
        for (const Part& part : shape) {
            hashes.insert(part.material);
        }
    }
    hashes.erase("");
    return {hashes.begin(), hashes.end()};
}

std::unique_ptr<aiScene> SceneGeometry::toAssimp() const {
    constexpr std::array surfaces = {Surface::Plain, Surface::Collision, Surface::Stairs, Surface::Water};
    auto scene = std::make_unique<aiScene>();
    scene->mNumMaterials = static_cast<unsigned int>(surfaces.size());
    scene->mMaterials = new aiMaterial*[scene->mNumMaterials];
    std::map<Surface, unsigned int> materials;
    for (unsigned int i = 0; i < surfaces.size(); ++i) {
        auto* material = new aiMaterial();
        if (const aiString name(materialName(surfaces[i])); name.length > 0) {
            material->AddProperty(&name, AI_MATKEY_NAME);
        }
        scene->mMaterials[i] = material;
        materials[surfaces[i]] = i;
    }
    // A glTF mesh can't be empty, so parts without triangles are left out.
    std::vector<std::vector<unsigned int>> meshesOfShape(shapes.size());
    std::vector<aiMesh*> meshes;
    for (size_t shape = 0; shape < shapes.size(); ++shape) {
        for (const Part& part : shapes[shape]) {
            if (part.indices.empty()) {
                continue;
            }
            auto* mesh = new aiMesh();
            mesh->mMaterialIndex = materials[part.surface];
            mesh->mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
            mesh->mNumVertices = static_cast<unsigned int>(part.positions.size() / 3);
            mesh->mVertices = new aiVector3D[mesh->mNumVertices];
            for (unsigned int vertex = 0; vertex < mesh->mNumVertices; ++vertex) {
                const float* position = &part.positions[static_cast<size_t>(vertex) * 3];
                mesh->mVertices[vertex] = aiVector3D(position[0], position[2], -position[1]);
            }
            mesh->mNumFaces = static_cast<unsigned int>(part.indices.size() / 3);
            mesh->mFaces = new aiFace[mesh->mNumFaces];
            for (unsigned int face = 0; face < mesh->mNumFaces; ++face) {
                const uint32_t* corners = &part.indices[static_cast<size_t>(face) * 3];
                mesh->mFaces[face].mNumIndices = 3;
                mesh->mFaces[face].mIndices = new unsigned int[3]{corners[0], corners[1], corners[2]};
            }
            meshesOfShape[shape].push_back(static_cast<unsigned int>(meshes.size()));
            meshes.push_back(mesh);
        }
    }
    scene->mNumMeshes = static_cast<unsigned int>(meshes.size());
    scene->mMeshes = new aiMesh*[meshes.size()];
    std::copy(meshes.begin(), meshes.end(), scene->mMeshes);

    scene->mRootNode = new aiNode("Scene");
    std::vector<aiNode*> nodes;
    for (const Object& object : objects) {
        // The meshes are converted already, so the node goes from Y up to the game's Z up, to its place, and back.
        const glm::mat4 matrix = toYUp(object.transform) * glm::inverse(toYUp(glm::mat4(1.0f)));
        aiMatrix4x4 transform;
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                transform[row][column] = matrix[column][row];
            }
        }
        for (const unsigned int mesh : meshesOfShape[object.shape]) {
            auto* node = new aiNode(object.name);
            node->mTransformation = transform;
            node->mParent = scene->mRootNode;
            node->mNumMeshes = 1;
            node->mMeshes = new unsigned int[1]{mesh};
            nodes.push_back(node);
            // The exporter names a mesh after itself. One that objects share has the name of the first.
            if (scene->mMeshes[mesh]->mName.length == 0) {
                scene->mMeshes[mesh]->mName = object.name;
            }
        }
    }
    scene->mRootNode->mNumChildren = static_cast<unsigned int>(nodes.size());
    scene->mRootNode->mChildren = new aiNode*[nodes.size()];
    std::copy(nodes.begin(), nodes.end(), scene->mRootNode->mChildren);
    return scene;
}

namespace {
    std::vector<uint8_t> toPng(const GlacierTexture::Image& image) {
        std::vector<uint8_t> png;
        const auto append = [](void* context, void* data, const int size) {
            auto* out = static_cast<std::vector<uint8_t>*>(context);
            const auto* bytes = static_cast<uint8_t*>(data);
            out->insert(out->end(), bytes, bytes + size);
        };
        stbi_write_png_to_func(append, &png, static_cast<int>(image.width), static_cast<int>(image.height), 4,
            image.rgba.data(), static_cast<int>(image.width) * 4);
        return png;
    }

    std::string quoted(const std::string& text) {
        std::string out = "\"";
        for (const char character : text) {
            if (character == '"' || character == '\\') {
                out += '\\';
                out += character;
            } else if (static_cast<unsigned char>(character) < 0x20) {
                out += ' ';
            } else {
                out += character;
            }
        }
        return out + "\"";
    }

    template <typename Values> std::string listOf(const Values& values) {
        std::ostringstream out;
        out.precision(9);
        for (const auto& value : values) {
            out << (out.tellp() > 0 ? "," : "[") << value;
        }
        return out.str() + "]";
    }

    /// Writes a GLB: its JSON, and one buffer that it refers to. Assimp's exporter copies the whole buffer for each
    /// mesh and image that it adds, which takes minutes for a level with textures.
    class GlbWriter {
    public:
        GlbWriter(const SceneGeometry& geometry, const SceneGeometry::Look& look) : geometry(geometry), look(look) {}

        void write(const std::filesystem::path& path) {
            addMaterials();
            addMeshes();
            addNodes();
            std::string json = R"({"asset":{"version":"2.0","generator":"NavKit"},"scene":0,"scenes":[{"nodes":[)";
            for (size_t node = 0; node < nodes.size(); ++node) {
                json += (node > 0 ? "," : "") + std::to_string(node);
            }
            json += "]}]";
            for (const auto& [name, items] :
                std::initializer_list<std::pair<const char*, const std::vector<std::string>&>>{{"nodes", nodes},
                    {"meshes", meshes}, {"materials", materials}, {"textures", textures}, {"images", images},
                    {"accessors", accessors}, {"bufferViews", views}}) {
                if (!items.empty()) { // glTF has no empty lists
                    json += std::string(",\"") + name + "\":[";
                    for (size_t item = 0; item < items.size(); ++item) {
                        json += (item > 0 ? "," : "") + items[item];
                    }
                    json += "]";
                }
            }
            json += R"(,"buffers":[{"byteLength":)" + std::to_string(buffer.size()) + "}]}";
            json.resize((json.size() + 3) / 4 * 4, ' ');
            constexpr uint64_t headers = 12 + 8 + 8;
            const uint64_t size = headers + json.size() + buffer.size();
            if (size > std::numeric_limits<uint32_t>::max()) {
                throw std::runtime_error("The scene mesh is too large for a GLB.");
            }
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            const auto writeNumber = [&file](const uint32_t number) {
                file.write(reinterpret_cast<const char*>(&number), sizeof(number));
            };
            file << "glTF";
            writeNumber(2);
            writeNumber(static_cast<uint32_t>(size));
            writeNumber(static_cast<uint32_t>(json.size()));
            file << "JSON" << json;
            writeNumber(static_cast<uint32_t>(buffer.size()));
            file.write("BIN\0", 4);
            file.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            file.close();
            if (!file) {
                throw std::runtime_error("Could not write " + path.string());
            }
        }

    private:
        static constexpr int arrayBuffer = 34962;
        static constexpr int elementBuffer = 34963;
        static constexpr int floats = 5126;
        static constexpr int unsignedInts = 5125;

        size_t addView(const void* data, const size_t size, const int target) {
            const size_t offset = buffer.size();
            const auto* bytes = static_cast<const uint8_t*>(data);
            buffer.insert(buffer.end(), bytes, bytes + size);
            buffer.resize((buffer.size() + 3) / 4 * 4);
            views.push_back(R"({"buffer":0,"byteOffset":)" + std::to_string(offset) + R"(,"byteLength":)" +
                std::to_string(size) + (target != 0 ? R"(,"target":)" + std::to_string(target) : "") + "}");
            return views.size() - 1;
        }

        template <typename Value> size_t addAccessor(const std::vector<Value>& values, const size_t components,
            const int componentType, const int target, const std::string& extra = "") {
            const size_t view = addView(values.data(), values.size() * sizeof(Value), target);
            constexpr std::array types = {"SCALAR", "VEC2", "VEC3"};
            accessors.push_back(R"({"bufferView":)" + std::to_string(view) + R"(,"componentType":)" +
                std::to_string(componentType) + R"(,"count":)" + std::to_string(values.size() / components) +
                R"(,"type":")" + types[components - 1] + "\"" + extra + "}");
            return accessors.size() - 1;
        }

        void addMaterials() {
            using Surface = SceneGeometry::Surface;
            for (const Surface surface : {Surface::Collision, Surface::Stairs, Surface::Water}) {
                surfaces[surface] = materials.size();
                materials.push_back(R"({"name":)" + quoted(SceneGeometry::materialName(surface)) + "}");
            }
            const std::vector<std::string> hashes = geometry.materials();
            std::map<std::string, size_t> textureIndices;
            std::vector<const GlacierTexture::Image*> used;
            for (const std::string& hash : hashes) {
                byHash[hash] = materials.size();
                std::string material = R"({"name":)" + quoted(hash + "_Material"); // as Glacier2Glb.py names it
                if (const auto found = look.materials.find(hash); found != look.materials.end()) {
                    const SceneGeometry::Material& own = found->second;
                    material += R"(,"pbrMetallicRoughness":{"metallicFactor":0,"baseColorFactor":)" +
                        listOf(std::array{own.tint[0], own.tint[1], own.tint[2], 1.0f});
                    if (const auto image = look.images.find(own.texture); image != look.images.end()) {
                        const auto [index, isNew] = textureIndices.try_emplace(own.texture, used.size());
                        if (isNew) {
                            used.push_back(&image->second);
                        }
                        material += R"(,"baseColorTexture":{"index":)" + std::to_string(index->second) + "}";
                    }
                    material += "}";
                    if (own.isTwoSided) {
                        material += R"(,"doubleSided":true)";
                    }
                    if (own.isBlended || own.cutsOut) {
                        material += std::string(R"(,"alphaMode":")") + (own.isBlended ? "BLEND" : "MASK") + "\"";
                    }
                }
                materials.push_back(material + "}");
            }
            std::vector<std::vector<uint8_t>> pngs(used.size());
            Threading::parallelFor(used.size(), [&](const size_t image) { pngs[image] = toPng(*used[image]); });
            images.resize(used.size());
            for (const auto& [name, index] : textureIndices) {
                images[index] = R"({"name":)" + quoted(name) + R"(,"mimeType":"image/png","bufferView":)" +
                    std::to_string(addView(pngs[index].data(), pngs[index].size(), 0)) + "}";
            }
            for (size_t image = 0; image < used.size(); ++image) {
                textures.push_back(R"({"source":)" + std::to_string(image) + "}");
            }
        }

        std::string primitiveOf(const SceneGeometry::Part& part) {
            std::vector<float> positions;
            positions.reserve(part.positions.size());
            std::array<float, 3> min;
            std::array<float, 3> max;
            min.fill(std::numeric_limits<float>::max());
            max.fill(std::numeric_limits<float>::lowest());
            const auto toYUp = [](const float* from) { return std::array{from[0], from[2], -from[1]}; };
            for (size_t at = 0; at + 2 < part.positions.size(); at += 3) {
                const std::array<float, 3> position = toYUp(&part.positions[at]);
                positions.insert(positions.end(), position.begin(), position.end());
                for (size_t axis = 0; axis < 3; ++axis) {
                    min[axis] = std::min(min[axis], position[axis]);
                    max[axis] = std::max(max[axis], position[axis]);
                }
            }
            std::string primitive = R"({"attributes":{"POSITION":)" +
                std::to_string(addAccessor(positions, 3, floats, arrayBuffer,
                    R"(,"min":)" + listOf(min) + R"(,"max":)" + listOf(max)));
            if (part.normals.size() == part.positions.size()) {
                std::vector<float> normals;
                normals.reserve(part.normals.size());
                for (size_t at = 0; at + 2 < part.normals.size(); at += 3) {
                    const std::array<float, 3> normal = toYUp(&part.normals[at]);
                    const float length = std::hypot(normal[0], normal[1], normal[2]);
                    for (size_t axis = 0; axis < 3; ++axis) {
                        normals.push_back(length > 0 ? normal[axis] / length : axis == 1 ? 1.0f : 0.0f);
                    }
                }
                primitive += R"(,"NORMAL":)" + std::to_string(addAccessor(normals, 3, floats, arrayBuffer));
            }
            if (part.uvs.size() / 2 == part.positions.size() / 3) {
                primitive += R"(,"TEXCOORD_0":)" + std::to_string(addAccessor(part.uvs, 2, floats, arrayBuffer));
            }
            primitive +=
                R"(},"indices":)" + std::to_string(addAccessor(part.indices, 1, unsignedInts, elementBuffer));
            if (!part.material.empty()) {
                primitive += R"(,"material":)" + std::to_string(byHash.at(part.material));
            } else if (const auto surface = surfaces.find(part.surface); surface != surfaces.end()) {
                primitive += R"(,"material":)" + std::to_string(surface->second);
            }
            return primitive + "}";
        }

        void addMeshes() {
            // A mesh that objects share has the name of the first.
            std::vector<const std::string*> names(geometry.shapes.size());
            for (const SceneGeometry::Object& object : geometry.objects) {
                if (names[object.shape] == nullptr) {
                    names[object.shape] = &object.name;
                }
            }
            meshOf.resize(geometry.shapes.size());
            for (size_t shape = 0; shape < geometry.shapes.size(); ++shape) {
                std::string primitives;
                for (const SceneGeometry::Part& part : geometry.shapes[shape]) {
                    if (names[shape] != nullptr && !part.indices.empty()) {
                        primitives += (primitives.empty() ? "" : ",") + primitiveOf(part);
                    }
                }
                if (!primitives.empty()) {
                    meshOf[shape] = meshes.size();
                    meshes.push_back(
                        R"({"name":)" + quoted(*names[shape]) + R"(,"primitives":[)" + primitives + "]}");
                }
            }
        }

        void addNodes() {
            for (const SceneGeometry::Object& object : geometry.objects) {
                if (const std::optional<size_t> mesh = meshOf[object.shape]) {
                    // The meshes are converted already, so the node goes from Y up to the game's Z up, to its place, and
                    // back.
                    const glm::mat4 matrix = SceneGeometry::toYUp(object.transform) *
                        glm::inverse(SceneGeometry::toYUp(glm::mat4(1.0f)));
                    std::array<float, 16> numbers;
                    std::copy_n(&matrix[0][0], numbers.size(), numbers.begin());
                    nodes.push_back(R"({"name":)" + quoted(object.name) + R"(,"mesh":)" + std::to_string(*mesh) +
                        R"(,"matrix":)" + listOf(numbers) + "}");
                }
            }
        }

        const SceneGeometry& geometry;
        const SceneGeometry::Look& look;
        std::vector<uint8_t> buffer;
        std::map<SceneGeometry::Surface, size_t> surfaces;
        std::map<std::string, size_t> byHash;
        std::vector<std::optional<size_t>> meshOf; // each shape
        std::vector<std::string> nodes, meshes, materials, textures, images, accessors, views;
    };
} // namespace

void SceneGeometry::writeGlb(const std::filesystem::path& path, const Look& look) const {
    if (triangleCount() == 0) {
        throw std::runtime_error("The scene mesh has no triangles.");
    }
    GlbWriter(*this, look).write(path);
}
