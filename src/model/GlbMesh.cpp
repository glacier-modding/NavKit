#include "../../include/NavKit/model/GlbMesh.h"

#include <algorithm>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <cctype>
#include <string_view>

#include "../../include/NavKit/model/SceneGeometry.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/SceneMesh.h"

void GlbMesh::clear() {
    verts.clear();
    tris.clear();
    waterTris.clear();
    waterTriCount = 0;
    stairsTris.clear();
    marksStairs = false;
}

bool GlbMesh::load(const SceneGeometry& geometry) {
    clear();
    return addNodes(*geometry.toAssimp(), "scene mesh");
}

bool GlbMesh::load(const std::string& fileName) {
    clear();

    const size_t extensionPos = fileName.find_last_of('.');
    std::string extension = extensionPos == std::string::npos ? std::string() : fileName.substr(extensionPos);
    std::ranges::transform(
        extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension != ".glb") {
        Logger::log(NK_ERROR, "'%s' is not a GLB.", fileName.c_str());
        return false;
    }
    // No aiProcess_PreTransformVertices: it joins every mesh that shares a material into one, and the scene GLB's
    // meshes have no material, so the whole level became one mesh with one name and every hit reported the same
    // object. It also drops the node names, which are what carry each entity's hash and ID. Instead the nodes are
    // walked here and each node's transform is applied to its meshes.
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(fileName, aiProcess_Triangulate);
    if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !scene->mRootNode) {
        Logger::log(NK_ERROR, "Failed to import GLB '%s': %s", fileName.c_str(), importer.GetErrorString());
        return false;
    }
    return addNodes(*scene, fileName);
}

bool GlbMesh::addNodes(const aiScene& scene, const std::string& name) {
    auto& ranges = SceneMesh::getInstance().objectTriangleRanges;
    ranges.clear();
    int skippedActorNodes = 0;
    std::vector<std::pair<const aiNode*, aiMatrix4x4>> pending{{scene.mRootNode, aiMatrix4x4()}};
    while (!pending.empty()) {
        const auto [node, parentTransform] = pending.back();
        pending.pop_back();
        const aiMatrix4x4 transform = parentTransform * node->mTransformation;
        // The scene's NPCs, and what they wear, are no part of the level.
        if (std::string_view(node->mName.C_Str()).starts_with(ACTOR_OBJECT_NAME_PREFIX)) {
            ++skippedActorNodes;
            continue;
        }
        // Children are pushed in reverse so that they are visited in the file's order.
        for (unsigned int childIndex = node->mNumChildren; childIndex-- > 0;) {
            pending.emplace_back(node->mChildren[childIndex], transform);
        }
        for (unsigned int nodeMeshIndex = 0; nodeMeshIndex < node->mNumMeshes; ++nodeMeshIndex) {
            const unsigned int meshIndex = node->mMeshes[nodeMeshIndex];
            if (meshIndex >= scene.mNumMeshes) {
                continue;
            }
            const aiMesh* mesh = scene.mMeshes[meshIndex];
            const int vertexOffset = getVertCount();
            // The node's name is the object's (for scene meshes, <ALOC or PRIM hash>_<entity ID>). Its mesh may be
            // shared by many nodes, so the mesh's name is only a fallback.
            std::string objectName = "Mesh " + std::to_string(meshIndex + 1);
            if (node->mName.length) {
                objectName = node->mName.C_Str();
            } else if (mesh->mName.length) {
                objectName = mesh->mName.C_Str();
            }
            const int firstTriangle = getTriCount();
            const aiString material = mesh->mMaterialIndex < scene.mNumMaterials
                ? scene.mMaterials[mesh->mMaterialIndex]->GetName()
                : aiString();
            const bool isWater = material == aiString(WATER_MATERIAL_NAME);
            const bool isStairs = material == aiString(STAIRS_MATERIAL_NAME);
            marksStairs = marksStairs || isStairs || material == aiString(COLLISION_MATERIAL_NAME);
            for (unsigned int vertexIndex = 0; vertexIndex < mesh->mNumVertices; ++vertexIndex) {
                const aiVector3D vertex = transform * mesh->mVertices[vertexIndex];
                verts.insert(verts.end(), {vertex.x, vertex.y, vertex.z});
            }
            for (unsigned int faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex) {
                const aiFace& face = mesh->mFaces[faceIndex];
                if (face.mNumIndices != 3) {
                    continue;
                }
                tris.insert(tris.end(),
                    {vertexOffset + static_cast<int>(face.mIndices[0]),
                        vertexOffset + static_cast<int>(face.mIndices[1]),
                        vertexOffset + static_cast<int>(face.mIndices[2])});
            }
            const int triCount = getTriCount();
            waterTris.resize(triCount, isWater ? 1 : 0);
            stairsTris.resize(triCount, isStairs ? 1 : 0);
            if (isWater) {
                waterTriCount += triCount - firstTriangle;
            }
            if (triCount == firstTriangle) {
                continue;
            }
            if (!ranges.empty() && ranges.back().first == objectName && ranges.back().second.second == firstTriangle) {
                ranges.back().second.second = triCount;
            } else {
                ranges.emplace_back(objectName, std::make_pair(firstTriangle, triCount));
            }
        }
    }
    if (skippedActorNodes) {
        Logger::log(NK_INFO, "Left the %d meshes of the scene's actors out of the scene mesh.", skippedActorNodes);
    }
    if (waterTriCount) {
        Logger::log(NK_INFO, "Loaded %d water triangles from '%s'.", waterTriCount, name.c_str());
    }
    if (verts.empty() || tris.empty()) {
        Logger::log(NK_ERROR, "'%s' contains no usable triangle geometry.", name.c_str());
        return false;
    }
    return true;
}
