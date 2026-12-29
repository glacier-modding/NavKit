#pragma once
#include <memory>
#include <string>
#include <vector>

#include "GlbMesh.h"
#include "TriangleChunkTree.h"

constexpr int MAX_CONVEX_VOLUME_POINTS = 12;

/// A prism that marks the navmesh polygons inside it with an area, such as an exclusion or bridge volume.
struct ConvexVolume {
    float verts[MAX_CONVEX_VOLUME_POINTS * 3];
    float hmin;
    float hmax;
    int nverts;
    int area;
};

/// The scene mesh the navmesh is built from, with its chunk tree, the navmesh bounds and the area volumes.
class InputGeometry {
public:
    /// Loads a GLB, replacing the current mesh. On failure the geometry has no mesh.
    bool load(const std::string& filePath);

    /// Loads a scene mesh that NavKit has in memory, as load does its GLB.
    bool load(const SceneGeometry& geometry);

    [[nodiscard]] const GlbMesh* getMesh() const {
        return mesh.get();
    }

    [[nodiscard]] const TriangleChunkTree& getChunkTree() const {
        return chunkTree;
    }

    void setNavMeshBounds(const float* bmin, const float* bmax);

    [[nodiscard]] const float* getNavMeshBoundsMin() const {
        return navMeshBMin;
    }

    [[nodiscard]] const float* getNavMeshBoundsMax() const {
        return navMeshBMax;
    }

    /// Returns the index of the nearest front-facing triangle hit by the segment from src to dst, or -1, and sets
    /// tmin to the hit's fraction of the way along it.
    int raycastMesh(const float* src, const float* dst, float& tmin) const;

    [[nodiscard]] const std::vector<ConvexVolume>& getConvexVolumes() const {
        return convexVolumes;
    }

    void addConvexVolume(const float* verts, int nverts, float minh, float maxh, unsigned char area);

    void clearConvexVolumes() {
        convexVolumes.clear();
    }

private:
    template <typename Source> bool loadMesh(const Source& meshSource);

    std::unique_ptr<GlbMesh> mesh;
    TriangleChunkTree chunkTree;
    float navMeshBMin[3]{};
    float navMeshBMax[3]{};
    std::vector<ConvexVolume> convexVolumes;
};
