// Based on ChunkyTriMesh from Recast's RecastDemo, Copyright (c) 2009-2010 Mikko Mononen memon@inside.org, under
// the zlib license.
#include "../../include/NavKit/model/TriangleChunkTree.h"

#include <cmath>
#include <cstdlib>
#include <utility>

namespace {
    struct BoundsItem {
        float bmin[2];
        float bmax[2];
        int i;
    };

    // qsort rather than std::sort: its order of equal items decides the order triangles are rasterized in, and the
    // navmesh must stay byte for byte the same.
    template <int Axis> int compareItems(const void* va, const void* vb) {
        const float a = static_cast<const BoundsItem*>(va)->bmin[Axis];
        const float b = static_cast<const BoundsItem*>(vb)->bmin[Axis];
        return a < b ? -1 : a > b ? 1 : 0;
    }

    void calcExtents(const BoundsItem* items, const int imin, const int imax, float* bmin, float* bmax) {
        bmin[0] = items[imin].bmin[0];
        bmin[1] = items[imin].bmin[1];
        bmax[0] = items[imin].bmax[0];
        bmax[1] = items[imin].bmax[1];
        for (int i = imin + 1; i < imax; ++i) {
            const BoundsItem& item = items[i];
            bmin[0] = item.bmin[0] < bmin[0] ? item.bmin[0] : bmin[0];
            bmin[1] = item.bmin[1] < bmin[1] ? item.bmin[1] : bmin[1];
            bmax[0] = item.bmax[0] > bmax[0] ? item.bmax[0] : bmax[0];
            bmax[1] = item.bmax[1] > bmax[1] ? item.bmax[1] : bmax[1];
        }
    }

    struct Subdivider {
        BoundsItem* items;
        int trisPerChunk;
        const int* meshTris;
        TriangleChunkTree& tree;
        int nodeCount = 0;
        int triCount = 0;

        void subdivide(const int imin, const int imax) {
            const int itemCount = imax - imin;
            const int nodeIndex = nodeCount;
            if (nodeCount >= static_cast<int>(tree.nodes.size())) {
                return;
            }
            TriangleChunk& node = tree.nodes[nodeCount++];
            calcExtents(items, imin, imax, node.bmin, node.bmax);
            if (itemCount <= trisPerChunk) {
                node.i = triCount;
                node.n = itemCount;
                for (int i = imin; i < imax; ++i) {
                    const int* source = &meshTris[items[i].i * 3];
                    int* destination = &tree.tris[static_cast<size_t>(triCount) * 3];
                    tree.triIds[triCount++] = items[i].i;
                    destination[0] = source[0];
                    destination[1] = source[1];
                    destination[2] = source[2];
                }
                return;
            }
            const bool splitAlongZ = node.bmax[1] - node.bmin[1] > node.bmax[0] - node.bmin[0];
            qsort(items + imin, static_cast<size_t>(itemCount), sizeof(BoundsItem),
                splitAlongZ ? compareItems<1> : compareItems<0>);
            const int isplit = imin + itemCount / 2;
            subdivide(imin, isplit);
            subdivide(isplit, imax);
            tree.nodes[nodeIndex].i = -(nodeCount - nodeIndex);
        }
    };

    bool overlapsRect(const float amin[2], const float amax[2], const float bmin[2], const float bmax[2]) {
        return !(amin[0] > bmax[0] || amax[0] < bmin[0]) && !(amin[1] > bmax[1] || amax[1] < bmin[1]);
    }

    bool overlapsSegment(const float p[2], const float q[2], const float bmin[2], const float bmax[2]) {
        constexpr float EPSILON = 1e-6f;
        float tmin = 0;
        float tmax = 1;
        const float d[2] = {q[0] - p[0], q[1] - p[1]};
        for (int i = 0; i < 2; i++) {
            if (std::fabs(d[i]) < EPSILON) {
                // The segment is parallel to the slab, so it misses unless it starts within it.
                if (p[i] < bmin[i] || p[i] > bmax[i]) {
                    return false;
                }
            } else {
                const float inverse = 1.0f / d[i];
                float t1 = (bmin[i] - p[i]) * inverse;
                float t2 = (bmax[i] - p[i]) * inverse;
                if (t1 > t2) {
                    std::swap(t1, t2);
                }
                tmin = t1 > tmin ? t1 : tmin;
                tmax = t2 < tmax ? t2 : tmax;
                if (tmin > tmax) {
                    return false;
                }
            }
        }
        return true;
    }

    template <typename Overlaps>
    void collectLeaves(const std::vector<TriangleChunk>& nodes, const Overlaps& overlaps, std::vector<int>& ids) {
        int i = 0;
        const int nodeCount = static_cast<int>(nodes.size());
        while (i < nodeCount) {
            const TriangleChunk& node = nodes[i];
            const bool overlap = overlaps(node);
            const bool isLeaf = node.i >= 0;
            if (isLeaf && overlap) {
                ids.push_back(i);
            }
            i += overlap || isLeaf ? 1 : -node.i;
        }
    }
} // namespace

void TriangleChunkTree::build(const float* verts, const int* meshTris, const int triCount, const int trisPerChunk) {
    const int chunkCount = (triCount + trisPerChunk - 1) / trisPerChunk;
    nodes.assign(static_cast<size_t>(chunkCount) * 4, {});
    tris.assign(static_cast<size_t>(triCount) * 3, 0);
    triIds.assign(triCount, 0);

    std::vector<BoundsItem> items(triCount);
    for (int i = 0; i < triCount; i++) {
        const int* triangle = &meshTris[i * 3];
        BoundsItem& item = items[i];
        item.i = i;
        item.bmin[0] = item.bmax[0] = verts[triangle[0] * 3 + 0];
        item.bmin[1] = item.bmax[1] = verts[triangle[0] * 3 + 2];
        for (int j = 1; j < 3; ++j) {
            const float* v = &verts[triangle[j] * 3];
            item.bmin[0] = v[0] < item.bmin[0] ? v[0] : item.bmin[0];
            item.bmin[1] = v[2] < item.bmin[1] ? v[2] : item.bmin[1];
            item.bmax[0] = v[0] > item.bmax[0] ? v[0] : item.bmax[0];
            item.bmax[1] = v[2] > item.bmax[1] ? v[2] : item.bmax[1];
        }
    }

    Subdivider subdivider{items.data(), trisPerChunk, meshTris, *this};
    subdivider.subdivide(0, triCount);
    nodes.resize(subdivider.nodeCount);

    maxTrisPerChunk = 0;
    for (const TriangleChunk& node : nodes) {
        if (node.i >= 0 && node.n > maxTrisPerChunk) {
            maxTrisPerChunk = node.n;
        }
    }
}

void TriangleChunkTree::chunksOverlappingRect(const float bmin[2], const float bmax[2], std::vector<int>& ids) const {
    collectLeaves(
        nodes, [&](const TriangleChunk& node) { return overlapsRect(bmin, bmax, node.bmin, node.bmax); }, ids);
}

void TriangleChunkTree::chunksOverlappingSegment(const float p[2], const float q[2], std::vector<int>& ids) const {
    collectLeaves(nodes, [&](const TriangleChunk& node) { return overlapsSegment(p, q, node.bmin, node.bmax); }, ids);
}
