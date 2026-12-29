#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <glm/mat4x4.hpp>

#include "../util/GlacierTexture.h"

struct aiScene;

/// The meshes of a scene and where each stands, in memory: what a scene GLB has, without the file. NavKit builds the
/// navmesh from it and draws it as it does a GLB, and writes it as one only when it is saved.
///
/// Everything here is in the game's coordinates (Z up). What reads it converts to the GLB's (Y up).
struct SceneGeometry {
    /// What a part's triangles are, which a GLB says with the name of their material.
    enum class Surface { Plain, Collision, Stairs, Water };

    struct Part {
        Surface surface = Surface::Plain;
        /// The hash of the MATI it is drawn with, or empty for collision, which has none.
        std::string material;
        /// x, y and z of each vertex.
        std::vector<float> positions;
        /// Three vertex indices per triangle.
        std::vector<uint32_t> indices;
        /// x, y and z of each vertex's normal, and u and v of its texture coordinates, v down from the top. Collision
        /// has neither.
        std::vector<float> normals;
        std::vector<float> uvs;

        void add(const std::vector<float>& otherPositions, const std::vector<uint32_t>& otherIndices);
    };

    /// The parts of one ALOC or PRIM. Many objects may use it.
    using Shape = std::vector<Part>;

    struct Object {
        /// Such as "<ALOC or PRIM hash>_<entity ID>", as Glacier2Glb.py names the nodes of its GLBs.
        std::string name;
        size_t shape = 0;
        glm::mat4 transform{1.0f};
    };

    /// What a material looks like.
    struct Material {
        /// The name of its texture in Look::images, or empty for one without.
        std::string texture;
        bool isBlended = false;
        /// Whether what is transparent in its texture is left out.
        bool cutsOut = false;
        bool isTwoSided = true;
        /// What the texture is multiplied by, in sRGB.
        std::array<float, 3> tint{1, 1, 1};
    };

    /// The materials and textures of the parts that have a material, by the hash of the MATI. They are apart from the
    /// geometry as they take much more memory, and only drawing and saving need them.
    struct Look {
        std::map<std::string, Material> materials;
        std::map<std::string, GlacierTexture::Image> images;
    };

    std::vector<Shape> shapes;
    std::vector<Object> objects;

    [[nodiscard]] size_t triangleCount() const;

    /// The material name of @p surface, or an empty string for Plain.
    [[nodiscard]] static const char* materialName(Surface surface);

    /// @p transform for vertices that are converted to the GLB's coordinates.
    [[nodiscard]] static glm::mat4 toYUp(const glm::mat4& transform);

    /// The scene as Assimp has it: a node to each part of each object, which share their meshes.
    /// It has no textures.
    [[nodiscard]] std::unique_ptr<aiScene> toAssimp() const;

    /// Throws std::runtime_error when the GLB can't be written.
    void writeGlb(const std::filesystem::path& path, const Look& look = {}) const;

    /// The MATIs of its parts.
    [[nodiscard]] std::vector<std::string> materials() const;
};
