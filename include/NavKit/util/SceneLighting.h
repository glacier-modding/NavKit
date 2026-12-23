#pragma once

#include <vector>
#include <glm/vec3.hpp>

#include "../model/Json.h"

// The scene's lights as NavKit's shader draws them in View > Rendered: in render coordinates (y up), with their colour
// scaled by their power and the scene's exposure.
namespace SceneLighting {
    // A sun is a directional light that lights the whole level, and the sky with it.
    enum Kind { DIRECTIONAL = 0, POINT = 1, SPOT = 2, SUN = 3 };

    // The most lights the shader takes at once.
    constexpr size_t maxLights = 32;

    struct ShaderLights {
        std::vector<glm::vec3> positions;
        std::vector<glm::vec3> directions; // where each light shines: its -z axis
        std::vector<glm::vec3> axesX; // its x and y axes, which with -direction frame a directional light's box
        std::vector<glm::vec3> axesY;
        std::vector<glm::vec3> halfSizes; // half a directional light's box along x, y and z; 0 for no box
        std::vector<glm::vec3> colors;
        std::vector<float> ranges;
        std::vector<float> cosOuter;
        std::vector<float> cosInner;
        std::vector<int> kinds;
        std::vector<bool> castShadows;

        [[nodiscard]] size_t size() const {
            return kinds.size();
        }
    };

    // A light's range when it has none: Glacier lights without a far attenuation light a room's worth.
    constexpr float defaultRange = 10.0f;

    // A directional light lights only its box. One whose box is at least this wide in metres is a sun.
    constexpr float sunBoxSize = 1000.0f;

    // Whether a light lights surfaces: it is visible and has some power, and is not an environment light, which
    // lights reflections.
    bool lightsSurfaces(const Json::Light& light);

    // The lights that light the scene around the camera, up to @p limit: those whose reach is nearest the camera
    // (its box for a directional light, its range for the others), so a sun whose box covers the level comes first.
    ShaderLights select(const std::vector<Json::Light>& lights, const glm::vec3& camera, size_t limit = maxLights);

    // What a light's power is divided by: the 90th percentile of the powers of the lights that light surfaces, so
    // that most lights are lit as they look, rather than all of them by the scene's brightest.
    float referencePower(const std::vector<Json::Light>& lights);

    // How much light reaches @p point from the selected lights, whichever way it faces: the brightness that
    // Rendered view's exposure adapts to, as the eye does in the game.
    float lightAt(const ShaderLights& lights, const glm::vec3& point);

    // The exposure for a view where @p light reaches the camera, so that a surface lit as the camera is looks
    // mid-bright.
    float exposureFor(float light);

    glm::vec3 toRender(const Json::Vec3& game);
} // namespace SceneLighting
