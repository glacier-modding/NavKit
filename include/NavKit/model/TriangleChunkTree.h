#pragma once
#include <vector>

/// A node of a TriangleChunkTree, bounding its triangles on the x-z plane.
struct TriangleChunk {
    float bmin[2];
    float bmax[2];
    /// For a leaf, the index of its first triangle in TriangleChunkTree::tris. For an inner node, minus the number
    /// of nodes to skip to pass its subtree.
    int i;
    /// The number of triangles in a leaf.
    int n;
};

/// An x-z bounding volume tree over a mesh's triangles, with up to trisPerChunk triangles per leaf, for finding the
/// triangles near a tile or a ray. Nodes are stored depth first.
class TriangleChunkTree {
public:
    void build(const float* verts, const int* meshTris, int triCount, int trisPerChunk);

    /// Appends to ids the leaves that overlap the x-z rectangle.
    void chunksOverlappingRect(const float bmin[2], const float bmax[2], std::vector<int>& ids) const;

    /// Appends to ids the leaves that overlap the x-z segment from p to q.
    void chunksOverlappingSegment(const float p[2], const float q[2], std::vector<int>& ids) const;

    std::vector<TriangleChunk> nodes;
    /// The mesh's triangles (three vertex indices each), in leaf order.
    std::vector<int> tris;
    /// The index in the mesh of each triangle in tris, for per-triangle data such as water flags.
    std::vector<int> triIds;
    int maxTrisPerChunk = 0;
};
