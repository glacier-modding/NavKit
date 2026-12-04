//
// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This source has been modified from the original by Daniel Bierek for use
// in NavKit.

#include "../../include/RecastDemo/MeshLoaderGlb.h"
#include <cctype>
#include <math.h>
#include <algorithm>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include "../../../include/NavKit/module/Logger.h"
#include "../../../include/NavKit/module/SceneMesh.h"

rcMeshLoaderGlb::rcMeshLoaderGlb() :
    m_scale(1.0f), m_verts(0), m_tris(0), m_normals(0), m_vertCount(0), m_triCount(0), m_waterTriCount(0) {}

rcMeshLoaderGlb::~rcMeshLoaderGlb() {
    delete[] m_verts;
    delete[] m_normals;
    delete[] m_tris;
}

void rcMeshLoaderGlb::addVertex(float x, float y, float z, int& cap) {
    if (m_vertCount + 1 > cap) {
        cap = !cap ? 8 : cap * 2;
        float* nv = new float[cap * 3];
        if (m_vertCount)
            memcpy(nv, m_verts, m_vertCount * 3 * sizeof(float));
        delete[] m_verts;
        m_verts = nv;
    }
    float* dst = &m_verts[m_vertCount * 3];
    *dst++ = x * m_scale;
    *dst++ = y * m_scale;
    *dst++ = z * m_scale;
    m_vertCount++;
}

void rcMeshLoaderGlb::addTriangle(int a, int b, int c, int& cap) {
    if (m_triCount + 1 > cap) {
        cap = !cap ? 8 : cap * 2;
        int* nv = new int[cap * 3];
        if (m_triCount)
            memcpy(nv, m_tris, m_triCount * 3 * sizeof(int));
        delete[] m_tris;
        m_tris = nv;
    }
    int* dst = &m_tris[m_triCount * 3];
    *dst++ = a;
    *dst++ = b;
    *dst++ = c;
    m_triCount++;
}

bool rcMeshLoaderGlb::load(const std::string& filename) {
    auto calculateNormals = [this]() {
        m_normals = new float[m_triCount * 3];
        for (int i = 0; i < m_triCount * 3; i += 3) {
            const float* v0 = &m_verts[m_tris[i] * 3];
            const float* v1 = &m_verts[m_tris[i + 1] * 3];
            const float* v2 = &m_verts[m_tris[i + 2] * 3];
            float e0[3], e1[3];
            for (int j = 0; j < 3; ++j) {
                e0[j] = v1[j] - v0[j];
                e1[j] = v2[j] - v0[j];
            }
            float* n = &m_normals[i];
            n[0] = e0[1] * e1[2] - e0[2] * e1[1];
            n[1] = e0[2] * e1[0] - e0[0] * e1[2];
            n[2] = e0[0] * e1[1] - e0[1] * e1[0];
            float d = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (d > 0) {
                d = 1.0f / d;
                n[0] *= d;
                n[1] *= d;
                n[2] *= d;
            }
        }
    };
    const size_t extensionPos = filename.find_last_of('.');
    std::string extension = extensionPos == std::string::npos ? std::string() : filename.substr(extensionPos);
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(tolower(c)); });
    if (extension != ".glb")
        return false;
    // No aiProcess_PreTransformVertices: it joins every mesh that shares a material into one, and the scene GLB's
    // meshes have no material, so the whole level became one mesh with one name and every hit reported the same
    // object. It also drops the node names, which are what carry each entity's hash and ID. Instead the nodes are
    // walked here and each node's transform is applied to its meshes.
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(filename, aiProcess_Triangulate);
    if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !scene->mRootNode) {
        Logger::log(NK_ERROR, "Failed to import GLB '%s' for Recast: %s", filename.c_str(), importer.GetErrorString());
        return false;
    }

    int vertexCapacity = 0;
    int triangleCapacity = 0;
    SceneMesh& sceneMesh = SceneMesh::getInstance();
    sceneMesh.objectTriangleRanges.clear();
    std::vector<std::pair<const aiNode*, aiMatrix4x4>> pending{{scene->mRootNode, aiMatrix4x4()}};
    while (!pending.empty()) {
        const auto [node, parentTransform] = pending.back();
        pending.pop_back();
        const aiMatrix4x4 transform = parentTransform * node->mTransformation;
        // Children are pushed in reverse so that they are visited in the file's order.
        for (unsigned int childIndex = node->mNumChildren; childIndex-- > 0;) {
            pending.emplace_back(node->mChildren[childIndex], transform);
        }
        for (unsigned int nodeMeshIndex = 0; nodeMeshIndex < node->mNumMeshes; ++nodeMeshIndex) {
            const unsigned int meshIndex = node->mMeshes[nodeMeshIndex];
            if (meshIndex >= scene->mNumMeshes)
                continue;
            const aiMesh* mesh = scene->mMeshes[meshIndex];
            const int vertexOffset = m_vertCount;
            // The node's name is the object's (for scene meshes, <ALOC or PRIM hash>_<entity ID>). Its mesh may be
            // shared by many nodes, so the mesh's name is only a fallback.
            std::string objectName = "Mesh " + std::to_string(meshIndex + 1);
            if (node->mName.length) {
                objectName = node->mName.C_Str();
            } else if (mesh->mName.length) {
                objectName = mesh->mName.C_Str();
            }
            const int firstTriangle = m_triCount;
            const bool isWater = mesh->mMaterialIndex < scene->mNumMaterials &&
                scene->mMaterials[mesh->mMaterialIndex]->GetName() == aiString(WATER_MATERIAL_NAME);
            for (unsigned int vertexIndex = 0; vertexIndex < mesh->mNumVertices; ++vertexIndex) {
                const aiVector3D vertex = transform * mesh->mVertices[vertexIndex];
                addVertex(vertex.x, vertex.y, vertex.z, vertexCapacity);
            }
            for (unsigned int faceIndex = 0; faceIndex < mesh->mNumFaces; ++faceIndex) {
                const aiFace& face = mesh->mFaces[faceIndex];
                if (face.mNumIndices != 3)
                    continue;
                addTriangle(vertexOffset + static_cast<int>(face.mIndices[0]),
                    vertexOffset + static_cast<int>(face.mIndices[1]),
                    vertexOffset + static_cast<int>(face.mIndices[2]), triangleCapacity);
            }
            m_waterTris.resize(m_triCount, isWater ? 1 : 0);
            if (isWater)
                m_waterTriCount += m_triCount - firstTriangle;
            if (m_triCount == firstTriangle)
                continue;
            auto& ranges = sceneMesh.objectTriangleRanges;
            if (!ranges.empty() && ranges.back().first == objectName && ranges.back().second.second == firstTriangle) {
                ranges.back().second.second = m_triCount;
            } else {
                ranges.emplace_back(objectName, std::make_pair(firstTriangle, m_triCount));
            }
        }
    }
    if (m_waterTriCount)
        Logger::log(NK_INFO, "Loaded %d water triangles from glTF '%s'.", m_waterTriCount, filename.c_str());
    if (m_vertCount == 0 || m_triCount == 0) {
        Logger::log(NK_ERROR, "GLB '%s' contains no usable triangle geometry.", filename.c_str());
        return false;
    }
    calculateNormals();
    m_filename = filename;
    return true;
}
