// Based on Sample_TileMesh from the RecastDemo of Recast & Detour, Copyright (c) 2009-2010 Mikko Mononen
// memon@inside.org, used under the zlib license. This is an altered version.

#include "../../include/NavKit/adapter/RecastNavKitTileMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/model/InputGeometry.h"

namespace {
    struct HeightfieldDeleter {
        void operator()(rcHeightfield* heightfield) const {
            rcFreeHeightField(heightfield);
        }
    };
    struct CompactHeightfieldDeleter {
        void operator()(rcCompactHeightfield* heightfield) const {
            rcFreeCompactHeightfield(heightfield);
        }
    };
    struct ContourSetDeleter {
        void operator()(rcContourSet* contours) const {
            rcFreeContourSet(contours);
        }
    };
    struct PolyMeshDeleter {
        void operator()(rcPolyMesh* polyMesh) const {
            rcFreePolyMesh(polyMesh);
        }
    };
    struct PolyMeshDetailDeleter {
        void operator()(rcPolyMeshDetail* detailMesh) const {
            rcFreePolyMeshDetail(detailMesh);
        }
    };

    unsigned int nextPow2(unsigned int v) {
        v--;
        v |= v >> 1;
        v |= v >> 2;
        v |= v >> 4;
        v |= v >> 8;
        v |= v >> 16;
        v++;
        return v;
    }

    unsigned int ilog2(unsigned int v) {
        unsigned int r = (v > 0xffff) << 4;
        v >>= r;
        unsigned int shift = (v > 0xff) << 3;
        v >>= shift;
        r |= shift;
        shift = (v > 0xf) << 2;
        v >>= shift;
        r |= shift;
        shift = (v > 0x3) << 1;
        v >>= shift;
        r |= shift;
        r |= v >> 1;
        return r;
    }
} // namespace

bool RecastNavKitTileMesh::addWaterSurfaces(rcContext* context, rcHeightfield& solid, const rcHeightfield& water) {
    struct WaterSpan {
        int x;
        int z;
        unsigned short smin;
        unsigned short smax;
    };
    std::vector<WaterSpan> surfacesToAdd;
    for (int z = 0; z < water.height; ++z) {
        for (int x = 0; x < water.width; ++x) {
            const int column = x + z * water.width;
            for (const rcSpan* surface = water.spans[column]; surface; surface = surface->next) {
                if (surface->area == RC_NULL_AREA) {
                    continue;
                }
                rcSpan* highestBelow = nullptr;
                for (rcSpan* span = solid.spans[column]; span && span->smin <= surface->smax; span = span->next) {
                    highestBelow = span;
                }
                if (highestBelow && highestBelow->smax > surface->smax) {
                    continue;
                }
                if (highestBelow && highestBelow->smax >= surface->smin) {
                    highestBelow->area = RECAST_POLYAREA_WATER;
                    continue;
                }
                if (highestBelow && highestBelow->area != RC_NULL_AREA) {
                    highestBelow->area = RECAST_POLYAREA_WATER;
                }
                surfacesToAdd.push_back(
                    {x, z, static_cast<unsigned short>(surface->smin), static_cast<unsigned short>(surface->smax)});
            }
        }
    }
    for (const WaterSpan& surface : surfacesToAdd) {
        if (!rcAddSpan(context, solid, surface.x, surface.z, surface.smin, surface.smax, RECAST_POLYAREA_WATER, 0)) {
            return false;
        }
    }
    return true;
}

void RecastNavKitTileMesh::assignRegionsToUnpartitionedArea(
    rcCompactHeightfield& compactHeightfield, const unsigned char area) {
    const int width = compactHeightfield.width;
    std::vector<int> pending;
    for (int y = 0; y < compactHeightfield.height; ++y) {
        for (int x = 0; x < width; ++x) {
            const rcCompactCell& cell = compactHeightfield.cells[x + y * width];
            for (int i = static_cast<int>(cell.index); i < static_cast<int>(cell.index + cell.count); ++i) {
                if (compactHeightfield.areas[i] != area || compactHeightfield.spans[i].reg != 0) {
                    continue;
                }
                if (compactHeightfield.maxRegions + 1 >= RC_BORDER_REG) {
                    return;
                }
                const unsigned short region = ++compactHeightfield.maxRegions;
                compactHeightfield.spans[i].reg = region;
                pending.assign(1, x | y << 16);
                pending.push_back(i);
                while (!pending.empty()) {
                    const int spanIndex = pending.back();
                    pending.pop_back();
                    const int packedCell = pending.back();
                    pending.pop_back();
                    const int spanX = packedCell & 0xffff;
                    const int spanY = packedCell >> 16;
                    const rcCompactSpan& span = compactHeightfield.spans[spanIndex];
                    for (int direction = 0; direction < 4; ++direction) {
                        if (rcGetCon(span, direction) == RC_NOT_CONNECTED) {
                            continue;
                        }
                        const int neighbourX = spanX + rcGetDirOffsetX(direction);
                        const int neighbourY = spanY + rcGetDirOffsetY(direction);
                        const int neighbourIndex =
                            static_cast<int>(compactHeightfield.cells[neighbourX + neighbourY * width].index) +
                            rcGetCon(span, direction);
                        if (compactHeightfield.areas[neighbourIndex] != area ||
                            compactHeightfield.spans[neighbourIndex].reg != 0) {
                            continue;
                        }
                        compactHeightfield.spans[neighbourIndex].reg = region;
                        pending.push_back(neighbourX | neighbourY << 16);
                        pending.push_back(neighbourIndex);
                    }
                }
            }
        }
    }
}

namespace {
    int stairsWindowCells(const float cellSize) {
        return std::max(1, static_cast<int>(std::ceil(RecastNavKitTileMesh::STAIRS_WINDOW_RADIUS / cellSize)));
    }

    int stairsFilterCells(const float cellSize) {
        return static_cast<int>(std::ceil(RecastNavKitTileMesh::STAIRS_FILTER_RADIUS / cellSize));
    }

    /// Walks up to steps spans from a span in one direction over the connected walkable surface. Returns the height
    /// reached, and sets walked to the number of spans walked.
    int walkSurface(
        const rcCompactHeightfield& chf, int x, int z, int span, const int direction, const int steps, int& walked) {
        walked = 0;
        while (walked < steps) {
            const int connection = rcGetCon(chf.spans[span], direction);
            if (connection == RC_NOT_CONNECTED) {
                break;
            }
            x += rcGetDirOffsetX(direction);
            z += rcGetDirOffsetY(direction);
            const int next = static_cast<int>(chf.cells[x + z * chf.width].index) + connection;
            if (chf.areas[next] == RC_NULL_AREA) {
                break;
            }
            span = next;
            ++walked;
        }
        return chf.spans[span].y;
    }

    /// The rise of the surface per cell along an axis, in cell heights, from the heights walked to on either side of a
    /// span, or nothing when less than half of the window can be walked.
    std::optional<float> surfaceGradient(const rcCompactHeightfield& chf, const int x, const int z, const int span,
        const int backward, const int forward, const int window) {
        int walkedBackward = 0;
        int walkedForward = 0;
        const int heightBackward = walkSurface(chf, x, z, span, backward, window, walkedBackward);
        const int heightForward = walkSurface(chf, x, z, span, forward, window, walkedForward);
        if (walkedBackward + walkedForward < window) {
            return std::nullopt;
        }
        return static_cast<float>(heightForward - heightBackward) / static_cast<float>(walkedBackward + walkedForward);
    }

    /// The candidate spans within radius steps of a seed span, walking between candidate spans only. The seeds are
    /// included whether or not they are candidates.
    std::vector<char> dilate(const rcCompactHeightfield& chf, const std::vector<char>& candidates,
        const std::vector<char>& seeds, const int radius, const std::vector<int>& spanX,
        const std::vector<int>& spanZ) {
        std::vector<int> distance(chf.spanCount, -1);
        std::vector<char> reached(chf.spanCount, 0);
        std::vector<int> queue;
        for (int i = 0; i < chf.spanCount; ++i) {
            if (seeds[i]) {
                distance[i] = 0;
                reached[i] = 1;
                queue.push_back(i);
            }
        }
        for (size_t head = 0; head < queue.size(); ++head) {
            const int span = queue[head];
            if (distance[span] >= radius) {
                continue;
            }
            for (int direction = 0; direction < 4; ++direction) {
                const int connection = rcGetCon(chf.spans[span], direction);
                if (connection == RC_NOT_CONNECTED) {
                    continue;
                }
                const int x = spanX[span] + rcGetDirOffsetX(direction);
                const int z = spanZ[span] + rcGetDirOffsetY(direction);
                const int neighbor = static_cast<int>(chf.cells[x + z * chf.width].index) + connection;
                if (!candidates[neighbor] || distance[neighbor] >= 0) {
                    continue;
                }
                distance[neighbor] = distance[span] + 1;
                reached[neighbor] = 1;
                queue.push_back(neighbor);
            }
        }
        return reached;
    }

    /// ERegionMask's none and stairs.
    constexpr unsigned char NO_MASK_AREA = regionMaskArea(1);
    constexpr unsigned char STAIRS_MASK_AREA = regionMaskArea(8);

    /// Whether ground in the area is stairs where the surface is: the ground of no region box, or of one whose mask is
    /// a higher bit than that of stairs.
    bool canBecomeStairs(const unsigned char area) {
        return area == RC_WALKABLE_AREA || (area > STAIRS_MASK_AREA && area <= RECAST_POLYAREA_REGION_MASK_LAST);
    }

    /// Makes the areas of the region boxes that only say whether their ground is stairs plain ground and stairs.
    void resolveStairsRegions(rcCompactHeightfield& compactHeightfield) {
        for (int i = 0; i < compactHeightfield.spanCount; ++i) {
            if (compactHeightfield.areas[i] == NO_MASK_AREA) {
                compactHeightfield.areas[i] = RC_WALKABLE_AREA;
            } else if (compactHeightfield.areas[i] == STAIRS_MASK_AREA) {
                compactHeightfield.areas[i] = RECAST_POLYAREA_STAIRS;
            }
        }
    }
} // namespace

void RecastNavKitTileMesh::markStairsSurfaces(
    rcCompactHeightfield& compactHeightfield, const rcHeightfield& stairs, const int climb) {
    for (int cell = 0; cell < compactHeightfield.width * compactHeightfield.height; ++cell) {
        if (!stairs.spans[cell]) {
            continue;
        }
        const rcCompactCell& spans = compactHeightfield.cells[cell];
        for (int i = static_cast<int>(spans.index); i < static_cast<int>(spans.index + spans.count); ++i) {
            if (!canBecomeStairs(compactHeightfield.areas[i])) {
                continue;
            }
            const int floor = compactHeightfield.spans[i].y;
            for (const rcSpan* span = stairs.spans[cell]; span; span = span->next) {
                if (std::abs(static_cast<int>(span->smax) - floor) <= climb) {
                    compactHeightfield.areas[i] = RECAST_POLYAREA_STAIRS;
                    break;
                }
            }
        }
    }
}

void RecastNavKitTileMesh::markStairsArea(
    rcCompactHeightfield& compactHeightfield, const int windowRadius, const int filterRadius) {
    rcCompactHeightfield& chf = compactHeightfield;
    const int spanCount = chf.spanCount;
    const float rise = std::tan(STAIRS_MIN_SLOPE_ANGLE / 180.0f * RC_PI) * chf.cs / chf.ch;
    std::vector<int> spanX(spanCount);
    std::vector<int> spanZ(spanCount);
    std::vector<char> candidates(spanCount, 0);
    std::vector<char> stairs(spanCount, 0);
    for (int z = 0; z < chf.height; ++z) {
        for (int x = 0; x < chf.width; ++x) {
            const rcCompactCell& cell = chf.cells[x + z * chf.width];
            for (int i = static_cast<int>(cell.index); i < static_cast<int>(cell.index + cell.count); ++i) {
                spanX[i] = x;
                spanZ[i] = z;
                if (!canBecomeStairs(chf.areas[i])) {
                    continue;
                }
                candidates[i] = 1;
                // Directions 0 and 2 are -x and +x, 3 and 1 are -z and +z.
                const std::optional<float> gradientX = surfaceGradient(chf, x, z, i, 0, 2, windowRadius);
                const std::optional<float> gradientZ = surfaceGradient(chf, x, z, i, 3, 1, windowRadius);
                const float gx = gradientX.value_or(0.0f);
                const float gz = gradientZ.value_or(0.0f);
                stairs[i] = (gradientX || gradientZ) && gx * gx + gz * gz >= rise * rise;
            }
        }
    }

    // Opening, then closing, removes strips of either kind narrower than 2 * filterRadius + 1 cells. Each step looks
    // only filterRadius cells away, so the result depends only on the surface near a span.
    if (filterRadius > 0) {
        const auto complement = [&](const std::vector<char>& mask) {
            std::vector<char> result(spanCount, 0);
            for (int i = 0; i < spanCount; ++i) {
                result[i] = candidates[i] && !mask[i];
            }
            return result;
        };
        const auto erode = [&](const std::vector<char>& mask) {
            return complement(dilate(chf, candidates, complement(mask), filterRadius, spanX, spanZ));
        };
        const auto grow = [&](const std::vector<char>& mask) {
            return dilate(chf, candidates, mask, filterRadius, spanX, spanZ);
        };
        stairs = erode(grow(grow(erode(stairs))));
    }

    for (int i = 0; i < spanCount; ++i) {
        if (stairs[i]) {
            chf.areas[i] = RECAST_POLYAREA_STAIRS;
        }
    }
}

RecastNavKitTileMesh::RecastNavKitTileMesh() : navQuery(dtAllocNavMeshQuery()) {
    resetSettings();
}

RecastNavKitTileMesh::~RecastNavKitTileMesh() {
    dtFreeNavMeshQuery(navQuery);
    dtFreeNavMesh(navMesh);
}

void RecastNavKitTileMesh::resetSettings() {
    cellSize = 0.1f;
    cellHeight = 0.1f;
    agentHeight = 1.8f;
    agentRadius = 0.2f;
    agentMaxClimb = 0.30f;
    agentMaxSlope = 45.0f;
    regionMinSize = 25;
    regionMergeSize = 30;
    edgeMaxLen = 5.0f;
    edgeMaxError = 1.4f;
    vertsPerPoly = 6.0f;
    detailSampleDist = 1.5f;
    detailSampleMaxError = 1.4f;
    tileSize = 64;
    partitionType = RecastPartitionType::Watershed;
    filterLowHangingObstacles = true;
    filterLedgeSpans = true;
    filterWalkableLowHeightSpans = true;
}

std::pair<int, int> RecastNavKitTileMesh::tileGrid(const float* bmin, const float* bmax) const {
    int gridWidth = 0;
    int gridHeight = 0;
    rcCalcGridSize(bmin, bmax, cellSize, &gridWidth, &gridHeight);
    const int tileCells = static_cast<int>(tileSize);
    return {(gridWidth + tileCells - 1) / tileCells, (gridHeight + tileCells - 1) / tileCells};
}

void RecastNavKitTileMesh::updateTileLimits(const float* bmin, const float* bmax) {
    const auto [tilesX, tilesZ] = tileGrid(bmin, bmax);
    const int tileBits = rcMin(static_cast<int>(ilog2(nextPow2(tilesX * tilesZ))), 14);
    const int polyBits = 22 - tileBits;
    maxTiles = 1 << tileBits;
    maxPolysPerTile = 1 << polyBits;
}

void RecastNavKitTileMesh::setInputGeom(InputGeometry* geom) {
    this->geom = geom;
    dtFreeNavMesh(navMesh);
    navMesh = nullptr;
}

void RecastNavKitTileMesh::setNavMesh(dtNavMesh* navMesh) {
    dtFreeNavMesh(this->navMesh);
    this->navMesh = navMesh;
    if (navMesh) {
        navQuery->init(navMesh, 2048);
    }
}

bool RecastNavKitTileMesh::build() {
    if (!geom || !geom->getMesh()) {
        context->log(RC_LOG_ERROR, "buildTiledNavigation: No vertices and triangles.");
        return false;
    }

    dtFreeNavMesh(navMesh);
    navMesh = dtAllocNavMesh();
    if (!navMesh) {
        context->log(RC_LOG_ERROR, "buildTiledNavigation: Could not allocate navmesh.");
        return false;
    }

    dtNavMeshParams params{};
    rcVcopy(params.orig, geom->getNavMeshBoundsMin());
    params.tileWidth = tileSize * cellSize;
    params.tileHeight = tileSize * cellSize;
    params.maxTiles = maxTiles;
    params.maxPolys = maxPolysPerTile;

    if (dtStatusFailed(navMesh->init(&params))) {
        context->log(RC_LOG_ERROR, "buildTiledNavigation: Could not init navmesh.");
        return false;
    }
    if (dtStatusFailed(navQuery->init(navMesh, 65533))) {
        context->log(RC_LOG_ERROR, "buildTiledNavigation: Could not init Detour navmesh query");
        return false;
    }

    buildAllTiles();
    return true;
}

void RecastNavKitTileMesh::buildAllTiles() {
    const float* bmin = geom->getNavMeshBoundsMin();
    const float* bmax = geom->getNavMeshBoundsMax();
    const auto [tilesX, tilesZ] = tileGrid(bmin, bmax);
    const float tileWidth = tileSize * cellSize;

    Logger::log(NK_INFO,
        ("Building tiles. Number of rows (y): " + std::to_string(tilesZ) +
            ". Number of columns (x):" + std::to_string(tilesX))
            .c_str());

    for (int y = 0; y < tilesZ; ++y) {
        Logger::log(NK_INFO, ("Building tile row: " + std::to_string(y) + " / " + std::to_string(tilesZ)).c_str());
        for (int x = 0; x < tilesX; ++x) {
            const float tileBmin[3] = {bmin[0] + x * tileWidth, bmin[1], bmin[2] + y * tileWidth};
            const float tileBmax[3] = {bmin[0] + (x + 1) * tileWidth, bmax[1], bmin[2] + (y + 1) * tileWidth};

            int dataSize = 0;
            if (unsigned char* data = buildTile(x, y, tileBmin, tileBmax, dataSize)) {
                navMesh->removeTile(navMesh->getTileRefAt(x, y, 0), nullptr, nullptr);
                // The navmesh owns and frees the data.
                if (dtStatusFailed(navMesh->addTile(data, dataSize, DT_TILE_FREE_DATA, 0, nullptr))) {
                    dtFree(data);
                }
            }
        }
    }
}

unsigned char* RecastNavKitTileMesh::buildTile(
    const int tileX, const int tileY, const float* bmin, const float* bmax, int& dataSize) const {
    if (!geom || !geom->getMesh()) {
        context->log(RC_LOG_ERROR, "buildNavigation: Input mesh is not specified.");
        return nullptr;
    }

    const float* verts = geom->getMesh()->getVerts();
    const int vertCount = geom->getMesh()->getVertCount();
    const int triCount = geom->getMesh()->getTriCount();
    const TriangleChunkTree& chunkTree = geom->getChunkTree();

    rcConfig config{};
    config.cs = cellSize;
    config.ch = cellHeight;
    config.walkableSlopeAngle = agentMaxSlope;
    config.walkableHeight = static_cast<int>(ceilf(agentHeight / config.ch));
    config.walkableClimb = static_cast<int>(floorf(agentMaxClimb / config.ch));
    config.walkableRadius = static_cast<int>(ceilf(agentRadius / config.cs));
    config.maxEdgeLen = static_cast<int>(edgeMaxLen / cellSize);
    config.maxSimplificationError = edgeMaxError;
    config.minRegionArea = static_cast<int>(rcSqr(regionMinSize));
    config.mergeRegionArea = static_cast<int>(rcSqr(regionMergeSize));
    config.maxVertsPerPoly = static_cast<int>(vertsPerPoly);
    config.tileSize = static_cast<int>(tileSize);
    // The filters leave the outer walkableRadius + 1 cells of the border unwalkable, and stairs are marked from the
    // surface around each span, so the border also covers that much more for neighbouring tiles to mark the spans
    // along their shared border the same way, and so to meet along the same edges.
    config.borderSize =
        config.walkableRadius + 3 + stairsBorderSize(stairsWindowCells(config.cs), stairsFilterCells(config.cs));
    config.width = config.tileSize + config.borderSize * 2;
    config.height = config.tileSize + config.borderSize * 2;
    config.detailSampleDist = detailSampleDist < 0.9f ? 0 : cellSize * detailSampleDist;
    config.detailSampleMaxError = cellHeight * detailSampleMaxError;

    // Rasterize the tile with a border of neighbouring geometry, so tiles connect at their edges and obstacles near
    // an edge are eroded correctly. No polygons are made in the border.
    rcVcopy(config.bmin, bmin);
    rcVcopy(config.bmax, bmax);
    config.bmin[0] -= config.borderSize * config.cs;
    config.bmin[2] -= config.borderSize * config.cs;
    config.bmax[0] += config.borderSize * config.cs;
    config.bmax[2] += config.borderSize * config.cs;

    context->log(RC_LOG_PROGRESS, "Building navigation:");
    context->log(RC_LOG_PROGRESS, " - %d x %d cells", config.width, config.height);
    context->log(RC_LOG_PROGRESS, " - %.1fK verts, %.1fK tris", vertCount / 1000.0f, triCount / 1000.0f);

    std::unique_ptr<rcHeightfield, HeightfieldDeleter> solid(rcAllocHeightfield());
    if (!solid) {
        context->log(RC_LOG_ERROR, "buildNavigation: Out of memory 'solid'.");
        return nullptr;
    }
    if (!rcCreateHeightfield(
            context, *solid, config.width, config.height, config.bmin, config.bmax, config.cs, config.ch)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could not create solid heightfield.");
        return nullptr;
    }

    float chunkBmin[2] = {config.bmin[0], config.bmin[2]};
    float chunkBmax[2] = {config.bmax[0], config.bmax[2]};
    std::vector<int> chunkIds;
    chunkTree.chunksOverlappingRect(chunkBmin, chunkBmax, chunkIds);
    if (chunkIds.empty()) {
        return nullptr;
    }

    // Water surfaces (flagged by the scene mesh's water material) become RECAST_POLYAREA_WATER, whose polygons are
    // disabled and left out of the navp.
    const unsigned char* waterTris = geom->getMesh()->getWaterTris();
    bool tileHasWater = false;
    if (waterTris) {
        for (size_t i = 0; i < chunkIds.size() && !tileHasWater; ++i) {
            const TriangleChunk& node = chunkTree.nodes[chunkIds[i]];
            for (int j = 0; j < node.n && !tileHasWater; ++j) {
                tileHasWater = waterTris[chunkTree.triIds[node.i + j]] != 0;
            }
        }
    }

    // In a tile with water, the walkable water triangles go into a heightfield of their own, and are added to the
    // solid one afterwards by addWaterSurfaces.
    std::unique_ptr<rcHeightfield, HeightfieldDeleter> water;
    if (tileHasWater) {
        water.reset(rcAllocHeightfield());
        if (!water ||
            !rcCreateHeightfield(
                context, *water, config.width, config.height, config.bmin, config.bmax, config.cs, config.ch)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not create water heightfield.");
            return nullptr;
        }
    }

    // The stairs of a mesh that says what they are go into a heightfield of their own too, beside the solid one.
    const unsigned char* stairsTris = geom->getMesh()->getStairsTris();
    std::unique_ptr<rcHeightfield, HeightfieldDeleter> stairs;
    if (stairsTris) {
        stairs.reset(rcAllocHeightfield());
        if (!stairs ||
            !rcCreateHeightfield(
                context, *stairs, config.width, config.height, config.bmin, config.bmax, config.cs, config.ch)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not create stairs heightfield.");
            return nullptr;
        }
    }

    std::vector<unsigned char> triAreas(chunkTree.maxTrisPerChunk);
    std::vector<int> groundTris;
    std::vector<int> waterSurfaceTris;
    std::vector<unsigned char> groundAreas;
    std::vector<unsigned char> waterSurfaceAreas;
    for (const int chunkId : chunkIds) {
        const TriangleChunk& node = chunkTree.nodes[chunkId];
        const int* chunkTris = &chunkTree.tris[static_cast<size_t>(node.i) * 3];
        const int chunkTriCount = node.n;

        std::fill_n(triAreas.begin(), chunkTriCount, 0);
        rcMarkWalkableTriangles(
            context, config.walkableSlopeAngle, verts, vertCount, chunkTris, chunkTriCount, triAreas.data());
        if (stairs) {
            for (int j = 0; j < chunkTriCount; ++j) {
                const int* tri = chunkTris + j * 3;
                if (stairsTris[chunkTree.triIds[node.i + j]] != 0 && triAreas[j] == RC_WALKABLE_AREA &&
                    !rcRasterizeTriangle(context, &verts[tri[0] * 3], &verts[tri[1] * 3], &verts[tri[2] * 3],
                        RC_WALKABLE_AREA, *stairs, config.walkableClimb)) {
                    return nullptr;
                }
            }
        }
        if (!tileHasWater) {
            if (!rcRasterizeTriangles(context, verts, vertCount, chunkTris, triAreas.data(), chunkTriCount, *solid,
                    config.walkableClimb)) {
                return nullptr;
            }
            continue;
        }
        groundTris.clear();
        waterSurfaceTris.clear();
        groundAreas.clear();
        waterSurfaceAreas.clear();
        const int* chunkTriIds = &chunkTree.triIds[node.i];
        for (int j = 0; j < chunkTriCount; ++j) {
            const bool isWaterSurface = triAreas[j] == RC_WALKABLE_AREA && waterTris[chunkTriIds[j]] != 0;
            std::vector<int>& tris = isWaterSurface ? waterSurfaceTris : groundTris;
            tris.insert(tris.end(), chunkTris + j * 3, chunkTris + j * 3 + 3);
            (isWaterSurface ? waterSurfaceAreas : groundAreas).push_back(triAreas[j]);
        }
        if (!groundAreas.empty() &&
            !rcRasterizeTriangles(context, verts, vertCount, groundTris.data(), groundAreas.data(),
                static_cast<int>(groundAreas.size()), *solid, config.walkableClimb)) {
            return nullptr;
        }
        if (!waterSurfaceAreas.empty() &&
            !rcRasterizeTriangles(context, verts, vertCount, waterSurfaceTris.data(), waterSurfaceAreas.data(),
                static_cast<int>(waterSurfaceAreas.size()), *water, config.walkableClimb)) {
            return nullptr;
        }
    }
    if (water) {
        if (!addWaterSurfaces(context, *solid, *water)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not add the water surfaces.");
            return nullptr;
        }
        water.reset();
    }

    // Remove overhangs left by the conservative rasterization, and spans the agent cannot stand on.
    if (filterLowHangingObstacles) {
        rcFilterLowHangingWalkableObstacles(context, config.walkableClimb, *solid);
    }
    if (filterLedgeSpans) {
        rcFilterLedgeSpans(context, config.walkableHeight, config.walkableClimb, *solid);
    }
    if (filterWalkableLowHeightSpans) {
        rcFilterWalkableLowHeightSpans(context, config.walkableHeight, *solid);
    }

    std::unique_ptr<rcCompactHeightfield, CompactHeightfieldDeleter> compact(rcAllocCompactHeightfield());
    if (!compact) {
        context->log(RC_LOG_ERROR, "buildNavigation: Out of memory 'chf'.");
        return nullptr;
    }
    if (!rcBuildCompactHeightfield(context, config.walkableHeight, config.walkableClimb, *solid, *compact)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could not build compact data.");
        return nullptr;
    }
    solid.reset();

    if (!rcErodeWalkableArea(context, config.walkableRadius, *compact)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could not erode.");
        return nullptr;
    }

    // Region, exclusion and bridge volumes.
    for (const ConvexVolume& volume : geom->getConvexVolumes()) {
        rcMarkConvexPolyArea(context, volume.verts, volume.nverts, volume.hmin, volume.hmax,
            static_cast<unsigned char>(volume.area), *compact);
    }

    // Stairs get their own area, so that their regions, and the polygons made from them, lie along the flight.
    if (stairs) {
        markStairsSurfaces(*compact, *stairs, config.walkableClimb);
        stairs.reset();
    } else {
        markStairsArea(*compact, stairsWindowCells(config.cs), stairsFilterCells(config.cs));
    }
    resolveStairsRegions(*compact);

    // Watershed partitioning makes the best polygons and suits a precomputed navmesh. Monotone is the fastest but
    // makes long, thin polygons. Layers sits between them.
    switch (partitionType) {
    case RecastPartitionType::Watershed:
        if (!rcBuildDistanceField(context, *compact)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not build distance field.");
            return nullptr;
        }
        if (!rcBuildRegions(context, *compact, config.borderSize, config.minRegionArea, config.mergeRegionArea)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not build watershed regions.");
            return nullptr;
        }
        break;
    case RecastPartitionType::Monotone:
        if (!rcBuildRegionsMonotone(
                context, *compact, config.borderSize, config.minRegionArea, config.mergeRegionArea)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not build monotone regions.");
            return nullptr;
        }
        break;
    case RecastPartitionType::Layers:
        if (!rcBuildLayerRegions(context, *compact, config.borderSize, config.minRegionArea)) {
            context->log(RC_LOG_ERROR, "buildNavigation: Could not build layer regions.");
            return nullptr;
        }
        break;
    }

    assignRegionsToUnpartitionedArea(*compact, RECAST_POLYAREA_BRIDGE_PAD);

    std::unique_ptr<rcContourSet, ContourSetDeleter> contours(rcAllocContourSet());
    if (!contours) {
        context->log(RC_LOG_ERROR, "buildNavigation: Out of memory 'cset'.");
        return nullptr;
    }
    // Tessellate contour edges where their height changes so polygons follow stairs and ramps instead of cutting
    // through them. The navp uses the polygon vertices directly, with no detail mesh to correct the heights.
    if (!rcBuildContours(context, *compact, config.maxSimplificationError, config.maxEdgeLen, *contours,
            RC_CONTOUR_TESS_WALL_EDGES)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could not create contours.");
        return nullptr;
    }
    if (contours->nconts == 0) {
        return nullptr;
    }

    const std::unique_ptr<rcPolyMesh, PolyMeshDeleter> polyMesh(rcAllocPolyMesh());
    if (!polyMesh) {
        context->log(RC_LOG_ERROR, "buildNavigation: Out of memory 'pmesh'.");
        return nullptr;
    }
    // The navp uses the polygons directly, and its areas are exactly planar, as the game's own are, so triangles are
    // only merged into larger polygons whose vertices all lie exactly on one plane.
    if (!rcBuildPolyMesh(context, *contours, config.maxVertsPerPoly, 0.0f, *polyMesh)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could not triangulate contours.");
        return nullptr;
    }

    const std::unique_ptr<rcPolyMeshDetail, PolyMeshDetailDeleter> detailMesh(rcAllocPolyMeshDetail());
    if (!detailMesh) {
        context->log(RC_LOG_ERROR, "buildNavigation: Out of memory 'dmesh'.");
        return nullptr;
    }
    if (!rcBuildPolyMeshDetail(
            context, *polyMesh, *compact, config.detailSampleDist, config.detailSampleMaxError, *detailMesh)) {
        context->log(RC_LOG_ERROR, "buildNavigation: Could build polymesh detail.");
        return nullptr;
    }
    compact.reset();
    contours.reset();

    if (config.maxVertsPerPoly > DT_VERTS_PER_POLYGON) {
        return nullptr;
    }
    if (polyMesh->nverts >= 0xffff) {
        // The vertex indices are ushorts, and cannot point to more than 0xffff vertices.
        context->log(RC_LOG_ERROR, "Too many vertices per tile %d (max: %d).", polyMesh->nverts, 0xffff);
        return nullptr;
    }

    for (int i = 0; i < polyMesh->npolys; ++i) {
        if (polyMesh->areas[i] == RC_WALKABLE_AREA) {
            polyMesh->areas[i] = RECAST_POLYAREA_GROUND;
        }
        if (regionMaskOfArea(polyMesh->areas[i]) != 0) {
            polyMesh->flags[i] = RECAST_POLYFLAGS_WALK;
            continue;
        }
        switch (polyMesh->areas[i]) {
        case RECAST_POLYAREA_GROUND:
        case RECAST_POLYAREA_GRASS:
        case RECAST_POLYAREA_ROAD:
        case RECAST_POLYAREA_BRIDGE_PAD:
        case RECAST_POLYAREA_STAIRS:
            polyMesh->flags[i] = RECAST_POLYFLAGS_WALK;
            break;
        case RECAST_POLYAREA_WATER:
            polyMesh->flags[i] = RECAST_POLYFLAGS_DISABLED;
            break;
        case RECAST_POLYAREA_DOOR:
            polyMesh->flags[i] = RECAST_POLYFLAGS_WALK | RECAST_POLYFLAGS_DOOR;
            break;
        default:
            break;
        }
    }

    dtNavMeshCreateParams params{};
    params.verts = polyMesh->verts;
    params.vertCount = polyMesh->nverts;
    params.polys = polyMesh->polys;
    params.polyAreas = polyMesh->areas;
    params.polyFlags = polyMesh->flags;
    params.polyCount = polyMesh->npolys;
    params.nvp = polyMesh->nvp;
    params.detailMeshes = detailMesh->meshes;
    params.detailVerts = detailMesh->verts;
    params.detailVertsCount = detailMesh->nverts;
    params.detailTris = detailMesh->tris;
    params.detailTriCount = detailMesh->ntris;
    params.walkableHeight = agentHeight;
    params.walkableRadius = agentRadius;
    params.walkableClimb = agentMaxClimb;
    params.tileX = tileX;
    params.tileY = tileY;
    params.tileLayer = 0;
    rcVcopy(params.bmin, polyMesh->bmin);
    rcVcopy(params.bmax, polyMesh->bmax);
    params.cs = config.cs;
    params.ch = config.ch;
    params.buildBvTree = true;

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) {
        context->log(RC_LOG_ERROR, "Could not build Detour navmesh.");
        return nullptr;
    }
    context->log(RC_LOG_PROGRESS, ">> Polymesh: %d vertices  %d polygons", polyMesh->nverts, polyMesh->npolys);

    dataSize = navDataSize;
    return navData;
}
