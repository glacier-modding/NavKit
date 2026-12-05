// Based on Sample_TileMesh from the RecastDemo of Recast & Detour, Copyright (c) 2009-2010 Mikko Mononen
// memon@inside.org, used under the zlib license. This is an altered version.

#include "../../include/NavKit/adapter/RecastNavKitTileMesh.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/model/InputGeometry.h"

namespace {
    // While a tile with water is rasterized, walkable triangles are marked with these areas instead of
    // RC_WALKABLE_AREA. Where spans merge, Recast keeps the larger area, so a water surface wins over a floor just
    // under it (a fountain basin, the shallows along a bank) instead of the floor showing through as walkable.
    constexpr unsigned char RASTER_GROUND_AREA = RC_WALKABLE_AREA - 1;
    constexpr unsigned char RASTER_WATER_AREA = RC_WALKABLE_AREA;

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

    // Turns the raster areas back into RC_WALKABLE_AREA and RECAST_POLYAREA_WATER, and makes the bed under each
    // water span (the span right below it: a river bed, the bottom of a pool) water too, so that it is not walkable
    // either. Only the bed is marked, so floors further down, such as a room under a rooftop pool, are kept.
    void resolveWaterAreas(const rcHeightfield& heightfield) {
        for (int column = 0; column < heightfield.width * heightfield.height; ++column) {
            rcSpan* below = nullptr;
            for (rcSpan* span = heightfield.spans[column]; span; span = span->next) {
                if (span->area == RASTER_GROUND_AREA) {
                    span->area = RC_WALKABLE_AREA;
                } else if (span->area == RASTER_WATER_AREA) {
                    span->area = RECAST_POLYAREA_WATER;
                    if (below && below->area != RC_NULL_AREA) {
                        below->area = RECAST_POLYAREA_WATER;
                    }
                }
                below = span;
            }
        }
    }
} // namespace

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
    vertsPerPoly = 3.0f;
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
    config.borderSize = config.walkableRadius + 3;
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

    std::vector<unsigned char> triAreas(chunkTree.maxTrisPerChunk);
    for (const int chunkId : chunkIds) {
        const TriangleChunk& node = chunkTree.nodes[chunkId];
        const int* chunkTris = &chunkTree.tris[static_cast<size_t>(node.i) * 3];
        const int chunkTriCount = node.n;

        std::fill_n(triAreas.begin(), chunkTriCount, 0);
        rcMarkWalkableTriangles(
            context, config.walkableSlopeAngle, verts, vertCount, chunkTris, chunkTriCount, triAreas.data());
        if (tileHasWater) {
            const int* chunkTriIds = &chunkTree.triIds[node.i];
            for (int j = 0; j < chunkTriCount; ++j) {
                if (triAreas[j] == RC_WALKABLE_AREA) {
                    triAreas[j] = waterTris[chunkTriIds[j]] ? RASTER_WATER_AREA : RASTER_GROUND_AREA;
                }
            }
        }
        if (!rcRasterizeTriangles(
                context, verts, vertCount, chunkTris, triAreas.data(), chunkTriCount, *solid, config.walkableClimb)) {
            return nullptr;
        }
    }
    if (tileHasWater) {
        resolveWaterAreas(*solid);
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

    // Exclusion and bridge volumes.
    for (const ConvexVolume& volume : geom->getConvexVolumes()) {
        rcMarkConvexPolyArea(context, volume.verts, volume.nverts, volume.hmin, volume.hmax,
            static_cast<unsigned char>(volume.area), *compact);
    }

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
    if (!rcBuildContours(context, *compact, config.maxSimplificationError, config.maxEdgeLen, *contours)) {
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
    if (!rcBuildPolyMesh(context, *contours, config.maxVertsPerPoly, *polyMesh)) {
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
        switch (polyMesh->areas[i]) {
        case RECAST_POLYAREA_GROUND:
        case RECAST_POLYAREA_GRASS:
        case RECAST_POLYAREA_ROAD:
        case RECAST_POLYAREA_BRIDGE_PAD:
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
