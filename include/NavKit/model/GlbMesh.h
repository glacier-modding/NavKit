#pragma once
#include <string>
#include <vector>

struct aiScene;
struct SceneGeometry;

/// The triangles of a scene GLB in world space, which the navmesh is built from and the scene is ray cast against.
class GlbMesh {
public:
    /// Loads the GLB's triangles, replacing any loaded before, and records each node's triangle range in SceneMesh.
    bool load(const std::string& fileName);

    /// Loads the triangles of a scene mesh that NavKit has in memory, as those of its GLB.
    bool load(const SceneGeometry& geometry);

    [[nodiscard]] const float* getVerts() const {
        return verts.data();
    }

    [[nodiscard]] const int* getTris() const {
        return tris.data();
    }

    [[nodiscard]] int getVertCount() const {
        return static_cast<int>(verts.size() / 3);
    }

    [[nodiscard]] int getTriCount() const {
        return static_cast<int>(tris.size() / 3);
    }

    /// One flag per triangle: whether it is a water surface (its material is WATER_MATERIAL_NAME). Null when the
    /// mesh has no water.
    [[nodiscard]] const unsigned char* getWaterTris() const {
        return waterTriCount ? waterTris.data() : nullptr;
    }

    /// One flag per triangle: whether it is stairs (its material is STAIRS_MATERIAL_NAME). Null when the mesh does not
    /// say what is stairs: when it has neither that material nor COLLISION_MATERIAL_NAME.
    [[nodiscard]] const unsigned char* getStairsTris() const {
        return marksStairs ? stairsTris.data() : nullptr;
    }

private:
    void clear();

    /// Adds the triangles of the scene's nodes. Returns false, having logged why, when it has none.
    bool addNodes(const aiScene& scene, const std::string& name);

    std::vector<float> verts;
    std::vector<int> tris;
    std::vector<unsigned char> waterTris;
    int waterTriCount = 0;
    std::vector<unsigned char> stairsTris;
    bool marksStairs = false;
};
