#pragma once

#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "SceneLighting.h"

// The views that the scene is drawn from to find what each light's shadows fall on, for View > Cast Shadows. Render
// coordinates (y up), and OpenGL's clip space.
namespace ShadowViews {
    // A sun has a shadow map for each of several boxes around the camera, each four times the size of the one before,
    // so that shadows are sharp nearby and reach far away.
    constexpr size_t sunCascades = 4;
    constexpr float firstCascadeHalfSize = 12.8f; // metres
    constexpr float cascadeScale = 4.0f;

    // How many shadow maps the other lights share. A light that shines all around takes six of them.
    constexpr size_t localMaps = 12;

    struct Bounds {
        glm::vec3 min{0.0f};
        glm::vec3 max{0.0f};
    };

    struct Views {
        std::vector<glm::mat4> sun; // one for each cascade, or none when no sun casts shadows
        std::vector<glm::mat4> local;
        // For each light: the first of its maps, in sun for a sun and otherwise in local, or -1 when it casts none.
        std::vector<int> firstMaps;
    };

    // The faces of a light that shines all around, in the order of the shader's face(): +x, -x, +y, -y, +z, -z.
    glm::vec3 faceDirection(int face);

    // The views of the lights that cast shadows. The first sun gets the cascades, and the other lights share the local
    // maps in the order of @p lights, which is by how near the camera they reach.
    Views build(const SceneLighting::ShaderLights& lights, const glm::vec3& camera, const Bounds& scene);
} // namespace ShadowViews
