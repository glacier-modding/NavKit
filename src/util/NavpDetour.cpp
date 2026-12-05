#include "../../include/NavKit/util/NavpDetour.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <ranges>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <DetourAlloc.h>
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>

#include "../../include/NavWeakness/NavPower.h"
#include "../../include/NavKit/adapter/RecastNavKitTileMesh.h"

namespace NavpDetour {
    namespace {
        constexpr int MAX_VERTS_PER_POLY = DT_VERTS_PER_POLYGON;
        constexpr unsigned short NULL_INDEX = 0xffff;
        // Polygon indices of a tile are stored + 1 with the top bit marking portals, so a tile holds at most 0x7ffe.
        constexpr int MAX_POLYS_PER_TILE = 0x7ffe;
        // Detour poly refs are 32 bits: the salt needs at least 10 of them, the tile and polygon indices the rest.
        constexpr int MAX_TILE_AND_POLY_BITS = 22;
        constexpr int MAX_QUANTIZED = 65000;
        constexpr float MIN_POLY_AREA = 1e-6f;

        struct Point {
            float x, y, z;
        };

        /// An area in Recast space, wound as Detour expects. neighbours[i] is the index of the area across the edge
        /// from points[i] to the next point, or -1.
        struct SourceArea {
            std::vector<Point> points;
            std::vector<int> neighbours;
        };

        enum class EdgeKind { Original, TileBorder, Internal };

        /// The edge starting at a vertex: an edge of the source area (value: the area across it, or -1), a tile
        /// border made by clipping, or the diagonal to another polygon of the same split area (value: its index in
        /// the tile).
        struct Edge {
            EdgeKind kind;
            int value;
        };

        struct Vertex {
            Point point;
            Edge edge;
        };

        struct Polygon {
            int area;
            std::vector<Vertex> vertices;
        };

        struct Tile {
            std::vector<Polygon> polygons;
            /// The polygons of each area in the tile.
            std::unordered_map<int, std::vector<int>> areaPolygons;
            float minY = std::numeric_limits<float>::max();
            float maxY = std::numeric_limits<float>::lowest();
        };

        float signedArea2D(const std::vector<Point>& points) {
            float area = 0.0f;
            for (size_t i = 0; i < points.size(); ++i) {
                const Point& a = points[i];
                const Point& b = points[(i + 1) % points.size()];
                area += a.x * b.z - b.x * a.z;
            }
            return area * 0.5f;
        }

        float signedArea2D(const std::vector<Vertex>& vertices) {
            float area = 0.0f;
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Point& a = vertices[i].point;
                const Point& b = vertices[(i + 1) % vertices.size()].point;
                area += a.x * b.z - b.x * a.z;
            }
            return area * 0.5f;
        }

        std::vector<SourceArea> readAreas(const NavPower::NavMesh& navMesh) {
            std::unordered_map<const NavPower::Binary::Area*, int> areaIndices;
            std::vector<const NavPower::Area*> areas;
            for (const NavPower::Section& section : navMesh.m_aSections) {
                for (const NavPower::NavGraph& graph : section.m_aNavGraphs) {
                    for (const NavPower::Area& area : graph.m_areas) {
                        if (area.m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED ||
                            area.m_edges.size() < 3) {
                            continue;
                        }
                        areaIndices.emplace(area.m_area, static_cast<int>(areas.size()));
                        areas.push_back(&area);
                    }
                }
            }
            std::vector<SourceArea> sourceAreas;
            sourceAreas.reserve(areas.size());
            for (const NavPower::Area* area : areas) {
                SourceArea source;
                for (const NavPower::Binary::Edge* edge : area->m_edges) {
                    // NavPower (X, Y, Z) with Z up is Recast (X, Z, -Y) with y up.
                    source.points.push_back({edge->m_pos.X, edge->m_pos.Z, -edge->m_pos.Y});
                    const auto neighbour = areaIndices.find(edge->m_pAdjArea);
                    source.neighbours.push_back(neighbour == areaIndices.end() ? -1 : neighbour->second);
                }
                if (signedArea2D(source.points) > 0.0f) {
                    // Reversed, edge k runs from old point n-1-k to old point n-2-k: the old edge n-2-k.
                    const int count = static_cast<int>(source.points.size());
                    std::ranges::reverse(source.points);
                    std::vector<int> neighbours(count);
                    for (int k = 0; k < count; ++k) {
                        neighbours[k] = source.neighbours[(2 * count - 2 - k) % count];
                    }
                    source.neighbours = std::move(neighbours);
                }
                sourceAreas.push_back(std::move(source));
            }
            return sourceAreas;
        }

        /// The point where the segment crosses the plane axis = value. The endpoints are ordered first, so the two
        /// areas sharing an edge get the same point.
        Point intersect(Point a, Point b, const int axis, const float value) {
            if (std::tie(a.x, a.y, a.z) > std::tie(b.x, b.y, b.z)) {
                std::swap(a, b);
            }
            const float aValue = axis == 0 ? a.x : a.z;
            const float bValue = axis == 0 ? b.x : b.z;
            const float t = bValue == aValue ? 0.0f : (value - aValue) / (bValue - aValue);
            Point point = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            (axis == 0 ? point.x : point.z) = value;
            return point;
        }

        /// Sutherland-Hodgman clipping to the half-plane axis >= value (keepAbove) or axis <= value, keeping the kind
        /// of each edge. The edge along the plane is a tile border.
        std::vector<Vertex> clip(
            const std::vector<Vertex>& vertices, const int axis, const float value, const bool keepAbove) {
            std::vector<Vertex> result;
            if (vertices.empty()) {
                return result;
            }
            const auto inside = [&](const Point& point) {
                const float coordinate = axis == 0 ? point.x : point.z;
                return keepAbove ? coordinate >= value : coordinate <= value;
            };
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Vertex& current = vertices[i];
                const Vertex& next = vertices[(i + 1) % vertices.size()];
                const bool currentInside = inside(current.point);
                const bool nextInside = inside(next.point);
                if (currentInside) {
                    result.push_back(current);
                    if (!nextInside) {
                        result.push_back(
                            {intersect(current.point, next.point, axis, value), {EdgeKind::TileBorder, -1}});
                    }
                } else if (nextInside) {
                    result.push_back({intersect(current.point, next.point, axis, value), current.edge});
                }
            }
            return result;
        }

        /// Removes the vertices starting zero-length edges.
        void removeDuplicateVertices(std::vector<Vertex>& vertices) {
            std::vector<Vertex> result;
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Point& a = vertices[i].point;
                const Point& b = vertices[(i + 1) % vertices.size()].point;
                if (a.x != b.x || a.y != b.y || a.z != b.z) {
                    result.push_back(vertices[i]);
                }
            }
            vertices = std::move(result);
        }

        /// Splits a convex polygon into a fan of polygons of at most MAX_VERTS_PER_POLY vertices, added to the tile.
        void addPolygons(Tile& tile, const int area, const std::vector<Vertex>& vertices) {
            const int count = static_cast<int>(vertices.size());
            std::vector<int>& areaPolygons = tile.areaPolygons[area];
            for (const Vertex& vertex : vertices) {
                tile.minY = std::min(tile.minY, vertex.point.y);
                tile.maxY = std::max(tile.maxY, vertex.point.y);
            }
            if (count <= MAX_VERTS_PER_POLY) {
                areaPolygons.push_back(static_cast<int>(tile.polygons.size()));
                tile.polygons.push_back({area, vertices});
                return;
            }
            for (int start = 1; start < count - 1;) {
                const int end = std::min(start + MAX_VERTS_PER_POLY - 2, count - 1);
                const int index = static_cast<int>(tile.polygons.size());
                Polygon polygon{area, {}};
                polygon.vertices.push_back(
                    {vertices[0].point, start == 1 ? vertices[0].edge : Edge{EdgeKind::Internal, index - 1}});
                for (int i = start; i < end; ++i) {
                    polygon.vertices.push_back(vertices[i]);
                }
                polygon.vertices.push_back(
                    {vertices[end].point, end == count - 1 ? vertices[end].edge : Edge{EdgeKind::Internal, index + 1}});
                areaPolygons.push_back(index);
                tile.polygons.push_back(std::move(polygon));
                start = end;
            }
        }

        float distanceToSegmentSquared(const Point& point, const Point& a, const Point& b) {
            const float pt[3] = {point.x, point.y, point.z};
            const float pa[3] = {a.x, a.y, a.z};
            const float pb[3] = {b.x, b.y, b.z};
            float ab[3], ap[3];
            dtVsub(ab, pb, pa);
            dtVsub(ap, pt, pa);
            const float lengthSquared = dtVdot(ab, ab);
            const float t = lengthSquared > 0.0f ? dtClamp(dtVdot(ap, ab) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            float closest[3];
            dtVmad(closest, pa, ab, t);
            return dtVdistSqr(closest, pt);
        }

        /// The polygon of the area in the tile with the edge nearest the midpoint of the segment, or -1.
        int findNeighbourPolygon(const Tile& tile, const int area, const Point& a, const Point& b) {
            const auto polygons = tile.areaPolygons.find(area);
            if (polygons == tile.areaPolygons.end()) {
                return -1;
            }
            if (polygons->second.size() == 1) {
                return polygons->second[0];
            }
            const Point midpoint = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
            int best = -1;
            float bestDistance = std::numeric_limits<float>::max();
            for (const int index : polygons->second) {
                const std::vector<Vertex>& vertices = tile.polygons[index].vertices;
                for (size_t i = 0; i < vertices.size(); ++i) {
                    const float distance = distanceToSegmentSquared(
                        midpoint, vertices[i].point, vertices[(i + 1) % vertices.size()].point);
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = index;
                    }
                }
            }
            return best;
        }

        int bitsFor(const int count) {
            return static_cast<int>(dtIlog2(dtNextPow2(static_cast<unsigned int>(std::max(count, 1)))));
        }

        /// Builds the nav mesh with square tiles of the given width, or returns nullptr if they do not fit Detour.
        dtNavMesh* buildWithTileWidth(
            const std::vector<SourceArea>& areas, const float bmin[3], const float bmax[3], const float tileWidth) {
            const int tilesX = std::max(1, static_cast<int>(std::ceil((bmax[0] - bmin[0]) / tileWidth)));
            const int tilesZ = std::max(1, static_cast<int>(std::ceil((bmax[2] - bmin[2]) / tileWidth)));
            if (static_cast<long long>(tilesX) * tilesZ > (1 << MAX_TILE_AND_POLY_BITS)) {
                return nullptr;
            }
            // One cell size for x, y and z (the BV tree quantizes heights with it too) that fits every tile.
            const float cellSize = std::max(tileWidth, bmax[1] - bmin[1]) / MAX_QUANTIZED;
            const int cellsPerTile = static_cast<int>(std::lround(tileWidth / cellSize));
            // Edges crossing tiles must meet within this height; shared edges differ only by quantization.
            const float climb = cellSize * 4.0f + 0.01f;

            // A vertex closer to a tile line than a cell would be quantized onto it, leaving a polygon of no area in
            // the tile beyond, so it is moved onto the line before clipping.
            const auto snapToTileLine = [&](float& value, const int axis) {
                const float line = bmin[axis] + std::round((value - bmin[axis]) / tileWidth) * tileWidth;
                if (std::abs(value - line) < cellSize) {
                    value = line;
                }
            };
            std::unordered_map<int, Tile> tiles;
            const auto tileIndex = [&](const float value, const int axis, const int tileCount) {
                return std::clamp(static_cast<int>(std::floor((value - bmin[axis]) / tileWidth)), 0, tileCount - 1);
            };
            for (int area = 0; area < static_cast<int>(areas.size()); ++area) {
                const SourceArea& source = areas[area];
                std::vector<Vertex> vertices;
                float minX = std::numeric_limits<float>::max();
                float maxX = std::numeric_limits<float>::lowest();
                float minZ = minX;
                float maxZ = maxX;
                for (size_t i = 0; i < source.points.size(); ++i) {
                    Point point = source.points[i];
                    snapToTileLine(point.x, 0);
                    snapToTileLine(point.z, 2);
                    minX = std::min(minX, point.x);
                    maxX = std::max(maxX, point.x);
                    minZ = std::min(minZ, point.z);
                    maxZ = std::max(maxZ, point.z);
                    vertices.push_back({point, {EdgeKind::Original, source.neighbours[i]}});
                }
                const int tx0 = tileIndex(minX, 0, tilesX);
                const int tx1 = tileIndex(maxX, 0, tilesX);
                const int tz0 = tileIndex(minZ, 2, tilesZ);
                const int tz1 = tileIndex(maxZ, 2, tilesZ);
                for (int tz = tz0; tz <= tz1; ++tz) {
                    for (int tx = tx0; tx <= tx1; ++tx) {
                        std::vector<Vertex> clipped = vertices;
                        if (tx0 != tx1) {
                            const float x0 = bmin[0] + static_cast<float>(tx) * tileWidth;
                            clipped = clip(clip(clipped, 0, x0, true), 0, x0 + tileWidth, false);
                        }
                        if (tz0 != tz1) {
                            const float z0 = bmin[2] + static_cast<float>(tz) * tileWidth;
                            clipped = clip(clip(clipped, 2, z0, true), 2, z0 + tileWidth, false);
                        }
                        removeDuplicateVertices(clipped);
                        if (clipped.size() < 3 || std::abs(signedArea2D(clipped)) < MIN_POLY_AREA) {
                            continue;
                        }
                        addPolygons(tiles[tz * tilesX + tx], area, clipped);
                    }
                }
            }
            if (tiles.empty()) {
                return nullptr;
            }

            int maxPolys = 0;
            for (const auto& tile : tiles | std::views::values) {
                maxPolys = std::max(maxPolys, static_cast<int>(tile.polygons.size()));
            }
            if (maxPolys > MAX_POLYS_PER_TILE ||
                bitsFor(static_cast<int>(tiles.size())) + bitsFor(maxPolys) > MAX_TILE_AND_POLY_BITS) {
                return nullptr;
            }
            dtNavMesh* navMesh = dtAllocNavMesh();
            if (!navMesh) {
                return nullptr;
            }
            dtNavMeshParams navMeshParams{};
            dtVcopy(navMeshParams.orig, bmin);
            navMeshParams.tileWidth = tileWidth;
            navMeshParams.tileHeight = tileWidth;
            navMeshParams.maxTiles = static_cast<int>(tiles.size());
            navMeshParams.maxPolys = maxPolys;
            if (dtStatusFailed(navMesh->init(&navMeshParams))) {
                dtFreeNavMesh(navMesh);
                return nullptr;
            }

            for (const auto& [index, tile] : tiles) {
                const int tx = index % tilesX;
                const int tz = index / tilesX;
                const float tileMin[3] = {bmin[0] + static_cast<float>(tx) * tileWidth, tile.minY,
                    bmin[2] + static_cast<float>(tz) * tileWidth};
                const auto quantize = [&](const float value, const float origin, const int max) {
                    return static_cast<unsigned short>(
                        std::clamp(static_cast<int>(std::lround((value - origin) / cellSize)), 0, max));
                };
                std::vector<unsigned short> verts;
                std::unordered_map<unsigned long long, unsigned short> vertexIndices;
                std::vector<unsigned short> polys(tile.polygons.size() * 2 * MAX_VERTS_PER_POLY, NULL_INDEX);
                for (size_t p = 0; p < tile.polygons.size(); ++p) {
                    const std::vector<Vertex>& vertices = tile.polygons[p].vertices;
                    unsigned short* poly = &polys[p * 2 * MAX_VERTS_PER_POLY];
                    std::array<std::array<unsigned short, 3>, MAX_VERTS_PER_POLY> quantized{};
                    for (size_t v = 0; v < vertices.size(); ++v) {
                        const Point& point = vertices[v].point;
                        quantized[v] = {quantize(point.x, tileMin[0], cellsPerTile),
                            quantize(point.y, tileMin[1], MAX_QUANTIZED), quantize(point.z, tileMin[2], cellsPerTile)};
                        const unsigned long long key = static_cast<unsigned long long>(quantized[v][0]) << 32 |
                            static_cast<unsigned long long>(quantized[v][1]) << 16 | quantized[v][2];
                        auto [vertex, added] =
                            vertexIndices.try_emplace(key, static_cast<unsigned short>(verts.size() / 3));
                        if (added) {
                            if (verts.size() / 3 >= NULL_INDEX - 1) {
                                dtFreeNavMesh(navMesh);
                                return nullptr;
                            }
                            verts.insert(verts.end(), quantized[v].begin(), quantized[v].end());
                        }
                        poly[v] = vertex->second;
                    }
                    for (size_t v = 0; v < vertices.size(); ++v) {
                        const auto& a = quantized[v];
                        const auto& b = quantized[(v + 1) % vertices.size()];
                        unsigned short portal = NULL_INDEX;
                        if (a[0] == 0 && b[0] == 0) {
                            portal = 0x8000 | 0;
                        } else if (a[2] == cellsPerTile && b[2] == cellsPerTile) {
                            portal = 0x8000 | 1;
                        } else if (a[0] == cellsPerTile && b[0] == cellsPerTile) {
                            portal = 0x8000 | 2;
                        } else if (a[2] == 0 && b[2] == 0) {
                            portal = 0x8000 | 3;
                        }
                        const Edge& edge = vertices[v].edge;
                        unsigned short neighbour = NULL_INDEX;
                        if (edge.kind == EdgeKind::Internal) {
                            neighbour = static_cast<unsigned short>(edge.value);
                        } else if (edge.kind == EdgeKind::TileBorder) {
                            neighbour = portal;
                        } else if (edge.value >= 0) {
                            const int polygon = findNeighbourPolygon(
                                tile, edge.value, vertices[v].point, vertices[(v + 1) % vertices.size()].point);
                            // An edge shared with an area clipped away from this tile lies on the tile's border.
                            neighbour = polygon >= 0 ? static_cast<unsigned short>(polygon) : portal;
                        }
                        poly[MAX_VERTS_PER_POLY + v] = neighbour;
                    }
                }
                std::vector<unsigned short> flags(tile.polygons.size(), RECAST_POLYFLAGS_WALK);
                std::vector<unsigned char> polyAreas(tile.polygons.size(), RECAST_POLYAREA_GROUND);

                dtNavMeshCreateParams params{};
                params.verts = verts.data();
                params.vertCount = static_cast<int>(verts.size() / 3);
                params.polys = polys.data();
                params.polyFlags = flags.data();
                params.polyAreas = polyAreas.data();
                params.polyCount = static_cast<int>(tile.polygons.size());
                params.nvp = MAX_VERTS_PER_POLY;
                params.walkableHeight = 1.8f;
                params.walkableRadius = 0.0f;
                params.walkableClimb = climb;
                params.tileX = tx;
                params.tileY = tz;
                params.tileLayer = 0;
                dtVcopy(params.bmin, tileMin);
                params.bmax[0] = tileMin[0] + tileWidth;
                params.bmax[1] = std::max(tile.maxY, tile.minY + cellSize);
                params.bmax[2] = tileMin[2] + tileWidth;
                params.cs = cellSize;
                params.ch = cellSize;
                params.buildBvTree = true;
                unsigned char* data = nullptr;
                int dataSize = 0;
                if (!dtCreateNavMeshData(&params, &data, &dataSize)) {
                    dtFreeNavMesh(navMesh);
                    return nullptr;
                }
                if (dtStatusFailed(navMesh->addTile(data, dataSize, DT_TILE_FREE_DATA, 0, nullptr))) {
                    dtFree(data);
                    dtFreeNavMesh(navMesh);
                    return nullptr;
                }
            }
            return navMesh;
        }
    } // namespace

    float signedArea2D(const float* vertices, const int vertexCount) {
        std::vector<Point> points;
        for (int i = 0; i < vertexCount; ++i) {
            points.push_back({vertices[i * 3], vertices[i * 3 + 1], vertices[i * 3 + 2]});
        }
        return signedArea2D(points);
    }

    dtNavMesh* build(const NavPower::NavMesh& navMesh) {
        const std::vector<SourceArea> areas = readAreas(navMesh);
        if (areas.empty()) {
            return nullptr;
        }
        float bmin[3] = {
            std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        float bmax[3] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest()};
        for (const SourceArea& area : areas) {
            for (const Point& point : area.points) {
                const float position[3] = {point.x, point.y, point.z};
                dtVmin(bmin, position);
                dtVmax(bmax, position);
            }
        }
        // Small tiles keep vertices precise; larger ones are tried when there are too many tiles for a poly ref.
        for (const float tileWidth : {64.0f, 32.0f, 128.0f, 16.0f, 256.0f, 512.0f, 1024.0f, 2048.0f}) {
            if (dtNavMesh* result = buildWithTileWidth(areas, bmin, bmax, tileWidth)) {
                return result;
            }
        }
        return nullptr;
    }
} // namespace NavpDetour
