#pragma once
#include <utility>

class dtNavMesh;
class dtNavMeshQuery;
class rcContext;
struct rcCompactHeightfield;
struct rcHeightfield;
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
    RECAST_POLYAREA_BRIDGE_PAD,
    /// Stairs and slopes too steep to count as flat ground, which become Steps areas in the navp.
    RECAST_POLYAREA_STAIRS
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

    /// Adds the water surfaces, rasterized on their own into water, to solid. In each column the highest solid span
    /// that starts at or below a water surface decides what happens:
    /// - Its top is above the surface: it stands out of the water (a pier, the beams under its deck, a bank), so it
    ///   stays dry, even when the water is only a step below its top.
    /// - Its top meets the surface (a fountain basin, the shallows along a bank): it becomes RECAST_POLYAREA_WATER.
    /// - Its top is further down (a river bed, the bottom of a pool): the surface is added as a water span and the
    ///   bed becomes water too, so that it is not walkable either. Only the bed is marked, so floors further down,
    ///   such as a room under a rooftop pool, are kept.
    /// Water is rasterized apart because Recast keeps the larger area where spans within a step of each other merge,
    /// which would let a water surface take over a dry floor up to a step above it.
    static bool addWaterSurfaces(rcContext* context, rcHeightfield& solid, const rcHeightfield& water);

    /// Gives each connected patch of the area that region filtering left without a region its own new region, so
    /// small patches such as bridge pads are kept.
    static void assignRegionsToUnpartitionedArea(rcCompactHeightfield& compactHeightfield, unsigned char area);

    /// The slope from which walkable ground counts as stairs, in degrees.
    static constexpr float STAIRS_MIN_SLOPE_ANGLE = 18.0f;
    /// How far either side of a span its slope is measured: more than a stair's tread, so that a flight reads as one
    /// slope rather than as flat treads and risers, and less than two steps, so that a kerb is not stairs.
    static constexpr float STAIRS_WINDOW_RADIUS = 0.5f;
    /// Half the width below which strips of stairs, or of ground among stairs, take the kind around them.
    static constexpr float STAIRS_FILTER_RADIUS = 0.2f;

    /// Marks the walkable ground (RC_WALKABLE_AREA) of stairs and steep slopes as RECAST_POLYAREA_STAIRS, before the
    /// regions are built, so that no region holds both a flight of stairs and the flat ground around it. Each span's
    /// slope is the rise of the surface windowRadius cells either side of it, walked along x and z, so that a flight
    /// reads as one slope rather than as flat treads and risers. Strips of either kind narrower than
    /// 2 * filterRadius + 1 cells then take the kind around them.
    ///
    /// Whether a span is marked depends only on the surface within stairsBorderSize(windowRadius, filterRadius) cells
    /// of it, so neighbouring tiles mark the spans along their shared border the same way when their border is that
    /// much wider than the filters need.
    static void markStairsArea(rcCompactHeightfield& compactHeightfield, int windowRadius, int filterRadius);

    /// How far from a span the surface can change whether markStairsArea marks it, in cells.
    static constexpr int stairsBorderSize(const int windowRadius, const int filterRadius) {
        return windowRadius + 4 * filterRadius;
    }

private:
    rcContext* context = nullptr;
    InputGeometry* geom = nullptr;
    dtNavMesh* navMesh = nullptr;
    dtNavMeshQuery* navQuery = nullptr;

    void buildAllTiles();

    /// Builds the Detour data of one tile. Returns nullptr when the tile has no walkable surface or cannot be built.
    unsigned char* buildTile(int tileX, int tileY, const float* bmin, const float* bmax, int& dataSize) const;
};
