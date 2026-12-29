// The PRIM reading here is adapted from HitmanAbsolutionEditor (https://github.com/pavledev/HitmanAbsolutionEditor,
// src/Resources/RenderPrimitive.cpp and include/Glacier/RenderPrimitive), by pavledev, licensed under the GNU General
// Public License v3.0.

#include "../../include/NavKit/util/AbsolutionPrim.h"

#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/NavKit/util/AbsolutionTexture.h"
#include "../../include/NavKit/util/Threading.h"

#include <assimp/Exporter.hpp>
#include <assimp/GltfMaterial.h>
#include <assimp/material.h>
#include <assimp/scene.h>

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <ranges>
#include <stdexcept>

namespace AbsolutionPrim {
    namespace {
        // SPrimHeader::EPrimType.
        constexpr uint16_t primTypeObjectHeader = 1;
        constexpr uint16_t primTypeMesh = 2;

        // SPrimObject::SUBTYPE.
        constexpr uint8_t subTypeStandard = 0;
        constexpr uint8_t subTypeLinked = 1;
        constexpr uint8_t subTypeWeighted = 2;
        constexpr uint8_t subTypeStandardUv4 = 5;

        // SPrimObjectHeader::PROPERTY_FLAGS::HAS_HIRES_POSITIONS.
        constexpr uint32_t hasHighResolutionPositions = 512;

        // Offsets of the fields read, in the 32-bit structures of include/Glacier/RenderPrimitive. Every one starts
        // with SPrimHeader: lDrawDestination, lPackType and the 16-bit lType.
        namespace ObjectHeaderField {
            constexpr size_t type = 2;
            constexpr size_t propertyFlags = 4;
            constexpr size_t numObjects = 12;
            constexpr size_t objectTable = 16;
        } // namespace ObjectHeaderField
        // SPrimObject, which SPrimMesh and SPrimSubMesh extend.
        namespace ObjectField {
            constexpr size_t type = 2;
            constexpr size_t subType = 4;
            constexpr size_t lodMask = 6;
            constexpr size_t materialId = 10;
            constexpr size_t size = 44;
        } // namespace ObjectField
        namespace MeshField {
            constexpr size_t subMeshTable = ObjectField::size;
            constexpr size_t posScale = ObjectField::size + 12;
            constexpr size_t posBias = ObjectField::size + 28;
            constexpr size_t texScale = ObjectField::size + 44;
            constexpr size_t texBias = ObjectField::size + 52;
        } // namespace MeshField
        namespace SubMeshField {
            constexpr size_t numVertices = ObjectField::size;
            constexpr size_t vertices = ObjectField::size + 4;
            constexpr size_t numIndices = ObjectField::size + 8;
            constexpr size_t indices = ObjectField::size + 12;
            constexpr size_t numUvChannels = ObjectField::size + 22;
        } // namespace SubMeshField

        class Reader {
        public:
            explicit Reader(const std::vector<uint8_t>& data) : data(data) {}

            template <typename T> [[nodiscard]] T read(const size_t offset) const {
                if (offset > data.size() || sizeof(T) > data.size() - offset) {
                    throw std::runtime_error("PRIM data ends early");
                }
                T value;
                std::memcpy(&value, data.data() + offset, sizeof(T));
                return value;
            }

        private:
            const std::vector<uint8_t>& data;
        };

        /// A quantized position: four shorts, scaled and biased, as RenderPrimitive::Mesh::ReadVertexPosition reads
        /// them.
        float dequantize(const int16_t value, const float scale, const float bias) {
            return static_cast<float>(value) * scale / std::numeric_limits<int16_t>::max() + bias;
        }

        SubMesh readMesh(
            const Reader& reader, const size_t meshOffset, const uint8_t subType, const bool highResolution) {
            SubMesh mesh;
            mesh.lodMask = reader.read<uint8_t>(meshOffset + ObjectField::lodMask);
            mesh.materialId = reader.read<uint16_t>(meshOffset + ObjectField::materialId);
            const size_t subMeshTable = reader.read<uint32_t>(meshOffset + MeshField::subMeshTable);
            const size_t subMeshOffset = reader.read<uint32_t>(subMeshTable);
            const uint32_t vertexCount = reader.read<uint32_t>(subMeshOffset + SubMeshField::numVertices);
            const size_t verticesOffset = reader.read<uint32_t>(subMeshOffset + SubMeshField::vertices);
            const uint32_t indexCount = reader.read<uint32_t>(subMeshOffset + SubMeshField::numIndices);
            const size_t indicesOffset = reader.read<uint32_t>(subMeshOffset + SubMeshField::indices);
            uint32_t uvChannels = reader.read<uint8_t>(subMeshOffset + SubMeshField::numUvChannels);
            // lNumUVChannels is 0 in some PRIMs that have UV coordinates.
            if (uvChannels == 0) {
                uvChannels = 1;
            }

            float scale[4];
            float bias[4];
            for (size_t i = 0; i < 4; ++i) {
                scale[i] = reader.read<float>(meshOffset + MeshField::posScale + i * 4);
                bias[i] = reader.read<float>(meshOffset + MeshField::posBias + i * 4);
            }

            float textureScale[2];
            float textureBias[2];
            for (size_t i = 0; i < 2; ++i) {
                textureScale[i] = reader.read<float>(meshOffset + MeshField::texScale + i * 4);
                textureBias[i] = reader.read<float>(meshOffset + MeshField::texBias + i * 4);
            }

            const size_t positionSize = highResolution ? 12 : 8;
            // A standard mesh interleaves each vertex's position with its normal, color, tangent, binormal and UVs. A
            // linked or weighted mesh keeps all of the positions first, then a weighted mesh's bone weights, then each
            // vertex's normal, tangent, binormal, UVs and color.
            const bool interleaved = subType != subTypeLinked && subType != subTypeWeighted;
            const size_t stride = interleaved ? positionSize + 16 + 4 * uvChannels : positionSize;
            size_t uvOffset = verticesOffset + positionSize + 16;
            size_t uvStride = stride;
            if (!interleaved) {
                uvOffset = verticesOffset + static_cast<size_t>(vertexCount) * positionSize + 12;
                if (subType == subTypeWeighted) {
                    uvOffset += static_cast<size_t>(vertexCount) * 8;
                }
                uvStride = 12 + 4 * uvChannels + 4;
            }

            mesh.positions.reserve(static_cast<size_t>(vertexCount) * 3);
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex) {
                const size_t position = verticesOffset + vertex * stride;
                for (size_t axis = 0; axis < 3; ++axis) {
                    mesh.positions.push_back(highResolution
                            ? reader.read<float>(position + axis * 4)
                            : dequantize(reader.read<int16_t>(position + axis * 2), scale[axis], bias[axis]));
                }
            }

            mesh.uvs.reserve(static_cast<size_t>(vertexCount) * 2);
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex) {
                const size_t uv = uvOffset + vertex * uvStride;
                for (size_t axis = 0; axis < 2; ++axis) {
                    mesh.uvs.push_back(
                        dequantize(reader.read<int16_t>(uv + axis * 2), textureScale[axis], textureBias[axis]));
                }
                // The normal is 12 bytes before them, or 16 with a color between.
                const size_t normal = uv - (interleaved ? 16 : 12);
                for (size_t axis = 0; axis < 3; ++axis) {
                    mesh.normals.push_back(static_cast<float>(reader.read<uint8_t>(normal + axis)) / 127.5f - 1);
                }
            }

            mesh.indices.reserve(indexCount - indexCount % 3);
            for (uint32_t index = 0; index + 2 < indexCount; index += 3) {
                const uint32_t a = reader.read<uint16_t>(indicesOffset + index * 2);
                const uint32_t b = reader.read<uint16_t>(indicesOffset + (index + 1) * 2);
                const uint32_t c = reader.read<uint16_t>(indicesOffset + (index + 2) * 2);
                if (a >= vertexCount || b >= vertexCount || c >= vertexCount) {
                    throw std::runtime_error("PRIM mesh has an index past its vertices");
                }
                mesh.indices.insert(mesh.indices.end(), {a, b, c});
            }
            return mesh;
        }
    } // namespace

    std::vector<SubMesh> parse(const std::vector<uint8_t>& data) {
        const Reader reader(data);
        const size_t headerOffset = reader.read<uint32_t>(0);
        if (reader.read<uint16_t>(headerOffset + ObjectHeaderField::type) != primTypeObjectHeader) {
            throw std::runtime_error("PRIM data does not start with an object header");
        }
        const bool highResolution =
            (reader.read<uint32_t>(headerOffset + ObjectHeaderField::propertyFlags) & hasHighResolutionPositions) != 0;
        const uint32_t objectCount = reader.read<uint32_t>(headerOffset + ObjectHeaderField::numObjects);
        const size_t objectTable = reader.read<uint32_t>(headerOffset + ObjectHeaderField::objectTable);

        std::vector<SubMesh> meshes;
        for (uint32_t object = 0; object < objectCount; ++object) {
            const size_t objectOffset = reader.read<uint32_t>(objectTable + object * 4);
            if (reader.read<uint16_t>(objectOffset + ObjectField::type) != primTypeMesh) {
                continue;
            }
            const uint8_t subType = reader.read<uint8_t>(objectOffset + ObjectField::subType);
            if (subType > subTypeStandardUv4) {
                continue;
            }
            meshes.push_back(readMesh(reader, objectOffset, subType, highResolution));
        }
        return meshes;
    }

    std::string subMeshNodeName(const std::string& primName, const size_t index, const uint8_t lodMask) {
        char lod[3];
        std::snprintf(lod, sizeof(lod), "%02X", lodMask);
        return primName + "_" + std::to_string(index) + "_lod" + lod;
    }

    void writeGlb(const std::vector<SubMesh>& subMeshes, const std::string& primName, const std::filesystem::path& path,
        const std::map<uint16_t, MeshTexture>& textures, const std::map<uint16_t, std::string>& materialNames) {
        std::vector<const SubMesh*> written;
        for (const SubMesh& subMesh : subMeshes) {
            if (!subMesh.indices.empty()) {
                written.push_back(&subMesh);
            }
        }
        // Material 0 has no texture and no name; each material ID with either gets its own.
        std::map<uint16_t, unsigned int> materialIndices;
        for (const SubMesh* subMesh : written) {
            if ((textures.contains(subMesh->materialId) || materialNames.contains(subMesh->materialId)) &&
                !materialIndices.contains(subMesh->materialId)) {
                materialIndices.emplace(subMesh->materialId, static_cast<unsigned int>(materialIndices.size() + 1));
            }
        }
        auto scene = std::make_unique<aiScene>();
        scene->mRootNode = new aiNode(primName);
        scene->mNumMaterials = static_cast<unsigned int>(materialIndices.size() + 1);
        scene->mMaterials = new aiMaterial*[scene->mNumMaterials];
        scene->mMaterials[0] = new aiMaterial();
        for (const auto& [materialId, index] : materialIndices) {
            auto* material = new aiMaterial();
            scene->mMaterials[index] = material;
            if (const auto plainName = materialNames.find(materialId); plainName != materialNames.end()) {
                const aiString name(plainName->second);
                material->AddProperty(&name, AI_MATKEY_NAME);
                continue;
            }
            const MeshTexture& texture = textures.at(materialId);
            const aiString name(std::filesystem::u8path(texture.path).stem().string());
            material->AddProperty(&name, AI_MATKEY_NAME);
            const aiString file(texture.path);
            material->AddProperty(&file, AI_MATKEY_TEXTURE_DIFFUSE(0));
            if (texture.alphaMask) {
                const aiString mask("MASK");
                material->AddProperty(&mask, AI_MATKEY_GLTF_ALPHAMODE);
                constexpr float cutoff = 0.5f;
                material->AddProperty(&cutoff, 1, AI_MATKEY_GLTF_ALPHACUTOFF);
                constexpr int twoSided = 1;
                material->AddProperty(&twoSided, 1, AI_MATKEY_TWOSIDED);
            }
        }
        const auto count = static_cast<unsigned int>(written.size());
        scene->mNumMeshes = count;
        scene->mMeshes = new aiMesh*[count];
        scene->mRootNode->mNumChildren = count;
        scene->mRootNode->mChildren = new aiNode*[count];
        for (unsigned int i = 0; i < count; ++i) {
            const SubMesh& subMesh = *written[i];
            const std::string name = subMeshNodeName(primName, i, subMesh.lodMask);
            auto* mesh = new aiMesh();
            scene->mMeshes[i] = mesh;
            mesh->mName = name;
            const auto material = materialIndices.find(subMesh.materialId);
            mesh->mMaterialIndex = material == materialIndices.end() ? 0 : material->second;
            mesh->mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
            mesh->mNumVertices = static_cast<unsigned int>(subMesh.positions.size() / 3);
            mesh->mVertices = new aiVector3D[mesh->mNumVertices];
            for (unsigned int vertex = 0; vertex < mesh->mNumVertices; ++vertex) {
                const float* position = &subMesh.positions[vertex * 3];
                // The game's Z up becomes glTF's Y up, as Blender's importer expects.
                mesh->mVertices[vertex] = aiVector3D(position[0], position[2], -position[1]);
            }
            if (subMesh.uvs.size() == static_cast<size_t>(mesh->mNumVertices) * 2) {
                mesh->mNumUVComponents[0] = 2;
                mesh->mTextureCoords[0] = new aiVector3D[mesh->mNumVertices];
                for (unsigned int vertex = 0; vertex < mesh->mNumVertices; ++vertex) {
                    // Assimp's v is up from the bottom of the texture, and its glTF exporter turns it back.
                    mesh->mTextureCoords[0][vertex] =
                        aiVector3D(subMesh.uvs[vertex * 2], 1.0f - subMesh.uvs[vertex * 2 + 1], 0.0f);
                }
            }
            mesh->mNumFaces = static_cast<unsigned int>(subMesh.indices.size() / 3);
            mesh->mFaces = new aiFace[mesh->mNumFaces];
            for (unsigned int face = 0; face < mesh->mNumFaces; ++face) {
                mesh->mFaces[face].mNumIndices = 3;
                mesh->mFaces[face].mIndices = new unsigned int[3]{
                    subMesh.indices[face * 3], subMesh.indices[face * 3 + 1], subMesh.indices[face * 3 + 2]};
            }
            auto* node = new aiNode(name);
            node->mParent = scene->mRootNode;
            node->mNumMeshes = 1;
            node->mMeshes = new unsigned int[1]{i};
            scene->mRootNode->mChildren[i] = node;
        }
        Assimp::Exporter exporter;
        if (exporter.Export(scene.get(), "glb2", path.string()) != AI_SUCCESS) {
            throw std::runtime_error("Could not write " + path.string() + ": " + exporter.GetErrorString());
        }
    }

    std::string resourceIdName(const uint64_t resourceId) {
        char name[17];
        std::snprintf(name, sizeof(name), "%016llX", static_cast<unsigned long long>(resourceId));
        return name;
    }

    std::optional<uint64_t> parsePrimHash(const std::string& primHash) {
        if (primHash.size() != 16) {
            return std::nullopt;
        }
        uint64_t value = 0;
        const auto [end, error] = std::from_chars(primHash.data(), primHash.data() + primHash.size(), value, 16);
        if (error != std::errc{} || end != primHash.data() + primHash.size()) {
            return std::nullopt;
        }
        return value;
    }

    std::map<uint64_t, DiffuseTexture> readDiffuseTextures(const std::filesystem::path& absolutionFolder,
        const std::set<uint64_t>& matiIds,
        const std::function<void(uint64_t textId, AbsolutionTexture::Image image)>& use,
        std::vector<std::string>& missing) {
        // Each material's textures that may be its diffuse map, most likely first.
        std::map<uint64_t, std::vector<std::pair<uint64_t, bool>>> matiCandidates;
        std::set<uint64_t> alphaMatis;
        std::set<uint64_t> candidateIds;
        for (const auto& [matiId, location] : AbsolutionResources::findResources(absolutionFolder, matiIds)) {
            if (location.type != "MATI") {
                continue;
            }
            try {
                const std::vector<uint8_t> mati = AbsolutionResources::readResource(location);
                if (AbsolutionTexture::usesAlpha(mati)) {
                    alphaMatis.insert(matiId);
                }
                for (const AbsolutionTexture::DiffuseCandidate& candidate :
                    AbsolutionTexture::diffuseTextureCandidates(mati)) {
                    if (candidate.reference < location.references.size()) {
                        const uint64_t textId = location.references[candidate.reference];
                        matiCandidates[matiId].emplace_back(textId, candidate.named);
                        candidateIds.insert(textId);
                    }
                }
            } catch (const std::runtime_error& error) {
                missing.push_back("material " + resourceIdName(matiId) + ": " + error.what());
            }
        }
        const std::map<uint64_t, AbsolutionResources::ResourceLocation> textLocations =
            AbsolutionResources::findResources(absolutionFolder, candidateIds);
        // Whether each numbered texture is a color map, read once.
        std::map<uint64_t, bool> colorMaps;
        const auto isColorMap = [&](const uint64_t textId) {
            if (const auto known = colorMaps.find(textId); known != colorMaps.end()) {
                return known->second;
            }
            bool colorMap = false;
            if (const auto location = textLocations.find(textId);
                location != textLocations.end() && location->second.type == "TEXT") {
                try {
                    colorMap = AbsolutionTexture::readHeader(AbsolutionResources::readResource(location->second))
                                   .isColorMap();
                } catch (const std::runtime_error&) {
                }
            }
            colorMaps[textId] = colorMap;
            return colorMap;
        };
        std::map<uint64_t, uint64_t> matiTextures;
        for (const auto& [matiId, candidates] : matiCandidates) {
            for (const auto& [textId, named] : candidates) {
                if (named || isColorMap(textId)) {
                    matiTextures[matiId] = textId;
                    break;
                }
            }
        }
        std::set<uint64_t> textIds;
        for (const auto& textId : matiTextures | std::views::values) {
            textIds.insert(textId);
        }
        // Of each texture, whether it has pixels to cut out.
        std::map<uint64_t, bool> alphaMasks;
        std::mutex mutex;
        const std::vector<uint64_t> texts(textIds.begin(), textIds.end());
        Threading::parallelFor(texts.size(), [&](const size_t index) {
            const uint64_t textId = texts[index];
            std::string problem;
            if (const auto location = textLocations.find(textId);
                location == textLocations.end() || location->second.type != "TEXT") {
                problem = "not found in the install";
            } else {
                try {
                    AbsolutionTexture::Image image =
                        AbsolutionTexture::decode(AbsolutionResources::readResource(location->second));
                    bool alphaMask = false;
                    for (size_t alpha = 3; alpha < image.rgba.size() && !alphaMask; alpha += 4) {
                        alphaMask = image.rgba[alpha] < 128;
                    }
                    use(textId, std::move(image));
                    const std::lock_guard lock(mutex);
                    alphaMasks[textId] = alphaMask;
                } catch (const std::runtime_error& error) {
                    problem = error.what();
                }
            }
            if (!problem.empty()) {
                const std::lock_guard lock(mutex);
                missing.push_back("texture " + resourceIdName(textId) + ": " + problem);
            }
        });
        std::map<uint64_t, DiffuseTexture> textures;
        for (const auto& [matiId, textId] : matiTextures) {
            if (const auto alphaMask = alphaMasks.find(textId); alphaMask != alphaMasks.end()) {
                // The texture has cut-out pixels, and the material draws them as such.
                textures[matiId] = {textId, alphaMask->second && alphaMatis.contains(matiId)};
            }
        }
        return textures;
    }

    namespace {
        struct ParsedPrim {
            std::string name;
            std::vector<SubMesh> meshes;
            std::vector<uint64_t> references;
        };

        /// The PNG of each mesh's diffuse texture, by material ID, for every PRIM, relative to the PRIM folder.
        std::map<std::string, std::map<uint16_t, MeshTexture>> extractTextures(
            const std::filesystem::path& absolutionFolder, const std::vector<ParsedPrim>& prims,
            const std::filesystem::path& outputFolder, ExtractResult& result) {
            std::set<uint64_t> matiIds;
            for (const ParsedPrim& prim : prims) {
                for (const SubMesh& mesh : prim.meshes) {
                    if (mesh.materialId < prim.references.size()) {
                        matiIds.insert(prim.references[mesh.materialId]);
                    }
                }
            }
            const std::filesystem::path textureFolder = outputFolder / TEXTURE_FOLDER_NAME;
            std::filesystem::create_directories(textureFolder);
            std::atomic<size_t> written = 0;
            const std::map<uint64_t, DiffuseTexture> matiTextures = readDiffuseTextures(
                absolutionFolder, matiIds,
                [&](const uint64_t textId, const AbsolutionTexture::Image& image) {
                    AbsolutionTexture::writePng(image, textureFolder / (resourceIdName(textId) + ".png"));
                    ++written;
                },
                result.missingTextures);
            result.texturesWritten += written;
            std::map<std::string, std::map<uint16_t, MeshTexture>> primTextures;
            for (const ParsedPrim& prim : prims) {
                for (const SubMesh& mesh : prim.meshes) {
                    if (mesh.materialId >= prim.references.size()) {
                        continue;
                    }
                    if (const auto texture = matiTextures.find(prim.references[mesh.materialId]);
                        texture != matiTextures.end()) {
                        primTextures[prim.name][mesh.materialId] = {
                            TEXTURE_FOLDER_NAME + "/" + resourceIdName(texture->second.textId) + ".png",
                            texture->second.cutsOut};
                    }
                }
            }
            return primTextures;
        }
    } // namespace

    ExtractResult extract(const std::filesystem::path& absolutionFolder, const std::set<std::string>& primHashes,
        const std::filesystem::path& outputFolder, const bool withTextures) {
        ExtractResult result;
        std::set<uint64_t> ids;
        std::map<uint64_t, std::string> names;
        for (const std::string& primHash : primHashes) {
            if (const auto id = parsePrimHash(primHash)) {
                ids.insert(*id);
                names[*id] = primHash;
            } else {
                result.missing.push_back(primHash);
            }
        }
        const std::map<uint64_t, AbsolutionResources::ResourceLocation> locations =
            AbsolutionResources::findResources(absolutionFolder, ids);
        std::filesystem::create_directories(outputFolder);
        std::vector<ParsedPrim> prims;
        for (const auto& [id, name] : names) {
            const auto location = locations.find(id);
            if (location == locations.end() || location->second.type != "PRIM") {
                result.missing.push_back(name);
                continue;
            }
            try {
                prims.push_back(
                    {name, parse(AbsolutionResources::readResource(location->second)), location->second.references});
            } catch (const std::runtime_error&) {
                result.missing.push_back(name + " (could not be read)");
            }
        }
        const std::map<std::string, std::map<uint16_t, MeshTexture>> primTextures = withTextures
            ? extractTextures(absolutionFolder, prims, outputFolder, result)
            : std::map<std::string, std::map<uint16_t, MeshTexture>>{};
        for (const ParsedPrim& prim : prims) {
            try {
                const auto textures = primTextures.find(prim.name);
                writeGlb(prim.meshes, prim.name, outputFolder / (prim.name + ".glb"),
                    textures == primTextures.end() ? std::map<uint16_t, MeshTexture>{} : textures->second);
                ++result.written;
            } catch (const std::runtime_error&) {
                result.missing.push_back(prim.name + " (could not be written)");
            }
        }
        return result;
    }
} // namespace AbsolutionPrim
