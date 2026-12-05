#pragma once
#include <utility>

class dtNavMesh;
class dtNavMeshQuery;
class rcContext;
struct rcCompactHeightfield;
class InputGeometry;

/// The Recast area of a navmesh polygon.
enum RecastPolyArea : unsigned char {
    RECAST_POLYAREA_GROUND,
    RECAST_POLYAREA_WATER,
    RECAST_POLYAREA_ROAD,
    RECAST_POLYAREA_DOOR,
    RECAST_POLYAREA_GRASS,
    RECAST_POLYAREA_JUMP,
    /// The ends of a bridge volume, which keep their own regions so the bridge joins the navmesh at both ends.
    RECAST_POLYAREA_BRIDGE_PAD
};

/// The Detour flags of a navmesh polygon.
enum RecastPolyFlags : unsigned short {
    RECAST_POLYFLAGS_WALK = 0x01,
    RECAST_POLYFLAGS_SWIM = 0x02,
    RECAST_POLYFLAGS_DOOR = 0x04,
    RECAST_POLYFLAGS_JUMP = 0x08,
    /// Left out of the navp and of path queries (water, exclusion volumes).
    RECAST_POLYFLAGS_DISABLED = 0x10,
    RECAST_POLYFLAGS_ALL = 0xffff
};

/// How Recast partitions the walkable surface into regions.
enum class RecastPartitionType { Watershed, Monotone, Layers };

/// Builds a tiled Detour navmesh from an input mesh with Recast, and owns the navmesh and its query.
class RecastNavKitTileMesh {
public:
    RecastNavKitTileMesh();
    ~RecastNavKitTileMesh();
    RecastNavKitTileMesh(const RecastNavKitTileMesh&) = delete;
    RecastNavKitTileMesh& operator=(const RecastNavKitTileMesh&) = delete;

    /// @name Build settings
    ///@{
    float cellSize;
    float cellHeight;
    float agentHeight;
    float agentRadius;
    float agentMaxClimb;
    float agentMaxSlope;
    float regionMinSize;
    float regionMergeSize;
    float edgeMaxLen;
    float edgeMaxError;
    float vertsPerPoly;
    float detailSampleDist;
    float detailSampleMaxError;
    float tileSize;
    RecastPartitionType partitionType;
    bool filterLowHangingObstacles;
    bool filterLedgeSpans;
    bool filterWalkableLowHeightSpans;
    ///@}

    /// Detour's tile and polygon limits, set by updateTileLimits.
    int maxTiles = 0;
    int maxPolysPerTile = 0;

    /// Restores the default build settings.
    void resetSettings();

    /// The number of tiles along x and z that cover the bounds at the current cell and tile size.
    [[nodiscard]] std::pair<int, int> tileGrid(const float* bmin, const float* bmax) const;

    /// Sets maxTiles and maxPolysPerTile for a navmesh covering the bounds. Detour polygon refs have 22 bits for
    /// the tile and polygon index.
    void updateTileLimits(const float* bmin, const float* bmax);

    void setContext(rcContext* context) {
        this->context = context;
    }

    /// Sets the mesh to build from, and frees the navmesh built from the previous one.
    void setInputGeom(InputGeometry* geom);

    [[nodiscard]] InputGeometry* getInputGeom() const {
        return geom;
    }

    /// Builds the navmesh from the input mesh, replacing the current one.
    bool build();

    /// Replaces the navmesh with one built elsewhere, taking ownership of it.
    void setNavMesh(dtNavMesh* navMesh);

    [[nodiscard]] dtNavMesh* getNavMesh() const {
        return navMesh;
    }

    [[nodiscard]] dtNavMeshQuery* getNavMeshQuery() const {
        return navQuery;
    }

    /// Gives each connected patch of the area that region filtering left without a region its own new region, so
    /// small patches such as bridge pads are kept.
    static void assignRegionsToUnpartitionedArea(rcCompactHeightfield& compactHeightfield, unsigned char area);

private:
    rcContext* context = nullptr;
    InputGeometry* geom = nullptr;
    dtNavMesh* navMesh = nullptr;
    dtNavMeshQuery* navQuery = nullptr;

    void buildAllTiles();

    /// Builds the Detour data of one tile. Returns nullptr when the tile has no walkable surface or cannot be built.
    unsigned char* buildTile(int tileX, int tileY, const float* bmin, const float* bmax, int& dataSize) const;
};
