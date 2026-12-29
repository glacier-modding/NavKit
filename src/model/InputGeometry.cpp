#include "../../include/NavKit/model/InputGeometry.h"

#include <algorithm>
#include <cstring>

#include "../../include/NavKit/module/Logger.h"

namespace {
    constexpr int TRIS_PER_CHUNK = 256;

    void subtract(float* out, const float* a, const float* b) {
        out[0] = a[0] - b[0];
        out[1] = a[1] - b[1];
        out[2] = a[2] - b[2];
    }

    void cross(float* out, const float* a, const float* b) {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    float dot(const float* a, const float* b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    // The segment from sp to sq against triangle abc, from the front only (Real-Time Collision Detection, 5.3.6).
    bool intersectSegmentTriangle(
        const float* sp, const float* sq, const float* a, const float* b, const float* c, float& t) {
        float ab[3], ac[3], qp[3], ap[3], normal[3], e[3];
        subtract(ab, b, a);
        subtract(ac, c, a);
        subtract(qp, sp, sq);
        cross(normal, ab, ac);
        // At or below zero, the segment is parallel to the triangle or points away from it.
        const float d = dot(qp, normal);
        if (d <= 0.0f) {
            return false;
        }
        subtract(ap, sp, a);
        t = dot(ap, normal);
        if (t < 0.0f || t > d) {
            return false;
        }
        cross(e, qp, ap);
        const float v = dot(ac, e);
        if (v < 0.0f || v > d) {
            return false;
        }
        const float w = -dot(ab, e);
        if (w < 0.0f || v + w > d) {
            return false;
        }
        t /= d;
        return true;
    }
} // namespace

template <typename Source> bool InputGeometry::loadMesh(const Source& meshSource) {
    convexVolumes.clear();
    chunkTree = {};
    mesh = std::make_unique<GlbMesh>();
    if (!mesh->load(meshSource)) {
        mesh.reset();
        return false;
    }
    chunkTree.build(mesh->getVerts(), mesh->getTris(), mesh->getTriCount(), TRIS_PER_CHUNK);
    return true;
}

bool InputGeometry::load(const std::string& filePath) {
    return loadMesh(filePath);
}

bool InputGeometry::load(const SceneGeometry& geometry) {
    return loadMesh(geometry);
}

void InputGeometry::setNavMeshBounds(const float* bmin, const float* bmax) {
    std::copy_n(bmin, 3, navMeshBMin);
    std::copy_n(bmax, 3, navMeshBMax);
}

int InputGeometry::raycastMesh(const float* src, const float* dst, float& tmin) const {
    tmin = 1.0f;
    if (!mesh) {
        return -1;
    }
    std::vector<int> chunkIds;
    const float p[2] = {src[0], src[2]};
    const float q[2] = {dst[0], dst[2]};
    chunkTree.chunksOverlappingSegment(p, q, chunkIds);
    const float* verts = mesh->getVerts();
    int hit = -1;
    for (const int chunkId : chunkIds) {
        const TriangleChunk& chunk = chunkTree.nodes[chunkId];
        for (int i = chunk.i; i < chunk.i + chunk.n; ++i) {
            const int* triangle = &chunkTree.tris[static_cast<size_t>(i) * 3];
            float t = 1;
            if (!intersectSegmentTriangle(
                    src, dst, &verts[triangle[0] * 3], &verts[triangle[1] * 3], &verts[triangle[2] * 3], t)) {
                continue;
            }
            // Ties go to the lowest mesh index, as when every triangle was tested in order.
            if (const int triId = chunkTree.triIds[i]; t < tmin || (t == tmin && hit != -1 && triId < hit)) {
                tmin = t;
                hit = triId;
            }
        }
    }
    return hit;
}

void InputGeometry::addConvexVolume(
    const float* verts, const int nverts, const float minh, const float maxh, const unsigned char area) {
    ConvexVolume& volume = convexVolumes.emplace_back();
    std::memset(&volume, 0, sizeof(ConvexVolume));
    std::memcpy(volume.verts, verts, sizeof(float) * 3 * std::min(nverts, MAX_CONVEX_VOLUME_POINTS));
    volume.hmin = minh;
    volume.hmax = maxh;
    volume.nverts = std::min(nverts, MAX_CONVEX_VOLUME_POINTS);
    volume.area = area;
}
