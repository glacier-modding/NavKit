#pragma once
#include "Mesh.h"
#include <future>
#include <map>
#include <set>
#include <string>
#include <assimp/scene.h>
#include <glm/mat4x4.hpp>

#include "../model/SceneGeometry.h"
#include "../util/ShadowViews.h"

struct SortContext {
    std::vector<unsigned int> drawOrder;
    std::future<std::vector<unsigned int>> sortFuture;
};

class Model {
public:
    std::vector<Mesh> meshes;

    void initGl();

    static std::map<const Model*, SortContext> sortContexts;
    std::vector<Texture> texturesLoaded;
    std::string directory;

    static Mesh processBatchedMeshes(const std::vector<aiMesh*>& batch, const aiScene* scene,
        const std::string& directory, std::vector<Texture>& texturesLoaded);

    void loadModelData(std::string const& path);

    /// Loads the meshes of a scene that NavKit has in memory, as loadModelData does those of its GLB.
    /// Takes the images of @p look, which are uploaded by initGl.
    void loadModelData(const SceneGeometry& geometry, SceneGeometry::Look look = {});

    void cleanup();

    // Of the meshes that are glass by their material, those of the PRIMs in @p backdrops are the sky, which isn't
    // clear.
    void draw(const Shader& shader, const glm::mat4& viewProj, const std::set<std::string>& backdrops) const;

    // Draws the depth of the meshes that cast shadows, but not those of the PRIMs in @p without.
    void drawDepth(const Shader& shader, const glm::mat4& viewProj, const std::set<std::string>& without) const;

    [[nodiscard]] ShadowViews::Bounds bounds(const std::set<std::string>& without) const;

    // Changes whenever the meshes that are drawn do.
    unsigned int revision = 0;

private:
    static std::vector<Texture> loadMaterialTexturesStatic(aiMaterial* mat, aiTextureType type, std::string typeName,
        const aiScene* scene, const std::string& directory, std::vector<Texture>& texturesLoaded);
};
