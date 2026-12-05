#pragma once

class dtNavMesh;

namespace NavPower {
    class NavMesh;
} // namespace NavPower

namespace NavpDetour {
    /// Builds a Detour nav mesh from the areas of a NAVP nav mesh, keeping their shapes and adjacency, so the AIRG
    /// can be generated from a NAVP without rebuilding it with Recast. Planner-excluded areas are left out. As Detour
    /// tiles hold at most 32767 polygons, the areas are clipped to a grid of tiles, and areas with more than six
    /// vertices are split into convex polygons of at most six. Returns nullptr if the NAVP has no areas or the nav
    /// mesh cannot be built. Free the result with dtFreeNavMesh.
    dtNavMesh* build(const NavPower::NavMesh& navMesh);

    /// The signed area of a polygon in Recast space (x, y, z with y up), on the x-z plane. Detour polygons, as Recast
    /// builds them, have a negative area.
    float signedArea2D(const float* vertices, int vertexCount);
} // namespace NavpDetour
