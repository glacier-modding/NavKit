#pragma once
#include <deque>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <mutex>
#include <string>
#include <vector>
#include <wx/dialog.h>

#include "RecastNavKitTileMesh.h"

#include "../../NavWeakness/Vec3.h"

namespace Json {
    class Vec3;
    class PfBox;
} // namespace Json

namespace NavPower {
    class Area;
    class NavMesh;
} // namespace NavPower

class InputGeometry;
struct SceneGeometry;
class SceneMeshHitTestResult;

class RecastAdapter {
    RecastAdapter();

public:
    static RecastAdapter& getInstance() {
        static RecastAdapter instance;
        return instance;
    }

    void showRecastDialog();

    [[nodiscard]] bool loadInputGeom(const std::string& fileName) const;

    /// Loads a scene mesh that NavKit has in memory, as loadInputGeom does its GLB.
    [[nodiscard]] bool loadInputGeom(const SceneGeometry& geometry) const;

    void setMeshBBox(const float* bBoxMin, const float* bBoxMax) const;

    [[nodiscard]] const float* getBBoxMin() const;

    [[nodiscard]] const float* getBBoxMax() const;

    [[nodiscard]] std::pair<int, int> getGridSize() const;

    void setSceneBBoxToMesh() const;

    /// Gives the loaded mesh to the navmesh build. A scene without a pathfinding include box is built over the mesh.
    void handleMeshChanged() const;

    [[nodiscard]] bool handleBuild() const;

    /// Unloads the mesh, keeping the scene's bounds.
    void resetMesh();

    /// Replaces the Detour nav mesh with navMesh, which the adapter then owns.
    void setNavMesh(dtNavMesh* navMesh) const;

    void resetSettings() const;

    void renderRecastNavmesh(bool useAirgColors) const;

    dtPolyRef getPoly(int tileIndex, int polyIndex) const;

    dtStatus findNearestPoly(
        const float* recastPos, dtPolyRef* polyRef, float* nearestPt, bool includeExcludedAreas) const;

    void findPfSeedPointAreas();

    void excludeNonReachableAreas() const;

    /// The built navigation mesh as a NAVP nav mesh, with the edge positions and adjacent areas set. Disabled (pruned
    /// and water) polygons are left out. Call NavPower::NavMesh::finalize on it before using or writing it.
    [[nodiscard]] NavPower::NavMesh buildNavMesh(bool isKnt) const;

    /// Merges adjacent areas with the same usage that are coplanar and stay convex together, so the navp has fewer,
    /// larger areas like the game's own, and removes vertices left partway along a straight edge. Returns how many
    /// areas were merged away.
    static int mergeCoplanarAreas(std::vector<NavPower::Area>& areas);

    [[nodiscard]] int getVertCount() const;

    [[nodiscard]] int getTriCount() const;

    /// Whether the loaded mesh has something to stand on at @p foot, which has Z up.
    [[nodiscard]] bool hasFloor(const Vec3& foot) const;

    void addConvexVolume(const Json::PfBox& pfBox, unsigned char area) const;

    static void pfBoxFootprintToRecast(const Json::PfBox& pfBox, float* verts);

    void clearConvexVolumes() const;

    dtPolyRef getPolyRefForLink(const dtLink& link) const;

    /// True when the navigation mesh allows walking between the two positions with a string-pulled path
    /// length of at most @p maxPathCost. Wall-adjacent shortcuts are not accepted: positions whose straight
    /// segment merely passes near an opening in a wall are only connected when the actual corridor between
    /// them fits the budget. Pass null for @p navQuery or @p queryFilter to use the adapter's built mesh and
    /// filter.
    bool pfWaypointsConnected(const dtNavMeshQuery* navQuery, const dtQueryFilter* queryFilter, const Vec3& recastStart,
        const Vec3& recastEnd, float maxPathCost) const;

    dtPolyRef getAdjacentPoly(dtPolyRef poly, int edgeIndex) const;

    void setMarker(const SceneMeshHitTestResult& result);

    SceneMeshHitTestResult doHitTest(int mx, int my);

    void loadSettings() const;

    void saveSettings() const;

    static Vec3 convertFromNavPowerToRecast(Vec3 pos);

    static Vec3 convertFromRecastToNavPower(Vec3 pos);

    static std::vector<Vec3> getEdges(const dtNavMeshQuery* navQuery, dtPolyRef polyRef);

    Vec3 calculateNormal(dtNavMeshQuery* navQuery, dtPolyRef polyRef) const;

    Vec3 calculateCentroid(dtNavMeshQuery* navQuery, dtPolyRef polyRef) const;

    const dtNavMesh* getNavMesh() const;

    std::vector<dtPolyRef> getClosestReachablePolys(
        dtNavMeshQuery* navQuery, Vec3 navpowerPos, dtPolyRef navpowerStart, int maxPolys) const;

    std::vector<dtPolyRef> getClosestPolys(dtNavMeshQuery* navQuery, Vec3 navPowerPos, int maxPolys) const;

    RecastNavKitTileMesh* tileMesh;
    rcContext* buildContext;
    InputGeometry* inputGeom;

    dtQueryFilter* filter;
    dtQueryFilter* filterWithExcluded;
    bool markerPositionSet;
    float markerPosition[3]{};
    std::string selectedObject;

    static wxDialog* hRecastDialog;

private:
    std::vector<dtPolyRef> pfSeedPointAreas;
};
