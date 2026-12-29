#pragma once
#include <string>
#include <vector>
#include <assimp/types.h>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "Shader.h"

// The material Glacier2Glb gives water surfaces in the scene mesh. Water is drawn as WATER_COLOR and is kept out of
// the navmesh.
inline constexpr const char* WATER_MATERIAL_NAME = "NavKitWater";
// The start of the names of the objects of a scene's NPCs, which a scene GLB has for camera sequences to be framed on.
// They are no part of the level, so the navmesh and what is built from the scene mesh leave them out.
inline constexpr const char* ACTOR_OBJECT_NAME_PREFIX = "NavKitActor_";
inline constexpr glm::vec4 WATER_COLOR{0.2f, 0.45f, 0.95f, 1.0f};
// The materials of a scene mesh made of Hitman: Absolution's ALOCs, which say what is stairs. The navmesh of a scene
// mesh with either has its stairs there, rather than where the ground is steep.
inline constexpr const char* STAIRS_MATERIAL_NAME = "NavKitStairs";
inline constexpr const char* COLLISION_MATERIAL_NAME = "NavKitCollision";

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec4 color;
    glm::vec2 texCoords;
};

struct Texture {
    unsigned int id;
    std::string type;
    aiString path;
    std::vector<unsigned char> data;
    int width = 0;
    int height = 0;
    int bpp = 0;
    unsigned int internalFormat = 0;
    unsigned int uploadFormat = 0;
    bool loaded = false;
    bool hasBlendedAlpha = false;
};

class Mesh {
public:
    std::vector<Vertex> vertices;
    std::vector<unsigned int> indices;
    std::vector<Texture> textures;
    unsigned int VAO, VBO, EBO;
    size_t indexCount = 0; // that the graphics card has
    std::string primHash; // the start of its name, which in a GLB of a scene is the hash of its PRIM
    std::string material; // the name of its material, which there starts with the hash of its MATI
    glm::vec3 aabbMin;
    glm::vec3 aabbMax;

    bool isTransparent = false;
    bool isBlended = false;
    // Whether the material is see-through but has no alpha of its own. The game's glass has data for its shader in
    // place of a diffuse texture, and is drawn as clear glass without it.
    bool isGlass = false;
    bool castsShadow = true; // not water, glass and the like
    bool isTwoSided = true; // whether its back casts a shadow too
    // Multiplies the lit colour, as for water surfaces.
    bool tinted = false;
    glm::vec4 tint{1.0f};

    Mesh(const std::vector<Vertex>& vertices, const std::vector<unsigned int>& indices,
        const std::vector<Texture>& textures);

    void draw(const Shader& shader, bool asGlass) const;

    // Draws only its depth, with the shader of the shadow maps.
    void drawDepth(const Shader& shader) const;

    void setupMesh();

    // Frees the vertices, which the graphics card has once setupMesh was called. For meshes that are only drawn.
    void releaseVertices();

    void cleanup();
};
