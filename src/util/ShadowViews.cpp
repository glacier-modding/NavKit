#include "../../include/NavKit/util/ShadowViews.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

namespace {
    // How far from a local light its shadows start, so that the lamp around it casts none.
    constexpr float nearPlane = 0.1f;

    glm::mat4 lookAlong(const glm::vec3& position, const glm::vec3& direction) {
        const glm::vec3 up = std::abs(direction.y) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        return glm::lookAt(position, position + direction, up);
    }

    glm::mat4 cascade(
        const glm::mat4& view, const glm::vec3& camera, const float halfSize, const float near, const float far) {
        // Moves in steps of an eighth of its size, so it is only drawn again now and then, and always by whole texels,
        // so that shadows don't shimmer as the camera moves.
        const float step = halfSize / 8.0f;
        const glm::vec3 local = view * glm::vec4(camera, 1.0f);
        const float x = std::round(local.x / step) * step;
        const float y = std::round(local.y / step) * step;
        return glm::ortho(x - halfSize, x + halfSize, y - halfSize, y + halfSize, near, far) * view;
    }
} // namespace

glm::vec3 ShadowViews::faceDirection(const int face) {
    glm::vec3 direction(0.0f);
    direction[face / 2] = face % 2 == 0 ? 1.0f : -1.0f;
    return direction;
}

ShadowViews::Views ShadowViews::build(
    const SceneLighting::ShaderLights& lights, const glm::vec3& camera, const Bounds& scene) {
    Views views;
    views.firstMaps.assign(lights.size(), -1);
    for (size_t i = 0; i < lights.size(); ++i) {
        if (!lights.castShadows[i]) {
            continue;
        }
        const glm::vec3& position = lights.positions[i];
        const glm::vec3& direction = lights.directions[i];
        if (lights.kinds[i] == SceneLighting::SUN) {
            if (!views.sun.empty()) {
                continue;
            }
            // Everything in the scene can cast a shadow, however far towards the sun it is.
            const glm::mat4 view = lookAlong(glm::vec3(0.0f), direction);
            float near = std::numeric_limits<float>::max();
            float far = std::numeric_limits<float>::lowest();
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 point(corner & 1 ? scene.max.x : scene.min.x, corner & 2 ? scene.max.y : scene.min.y,
                    corner & 4 ? scene.max.z : scene.min.z);
                const float depth = glm::dot(point, direction);
                near = std::min(near, depth);
                far = std::max(far, depth);
            }
            float halfSize = firstCascadeHalfSize;
            for (size_t map = 0; map < sunCascades; ++map) {
                views.sun.push_back(cascade(view, camera, halfSize, near - 1.0f, far + 1.0f));
                halfSize *= cascadeScale;
            }
            views.firstMaps[i] = 0;
            continue;
        }

        const bool isPoint = lights.kinds[i] == SceneLighting::POINT;
        if (views.local.size() + (isPoint ? 6 : 1) > localMaps) {
            continue;
        }
        views.firstMaps[i] = static_cast<int>(views.local.size());
        const float far = std::max(lights.ranges[i], nearPlane * 2.0f);
        if (isPoint) {
            // A little wider than a right angle, so that the soft edges of shadows don't stop at the edge of a face.
            const glm::mat4 projection = glm::perspective(glm::radians(92.0f), 1.0f, nearPlane, far);
            for (int face = 0; face < 6; ++face) {
                views.local.push_back(projection * lookAlong(position, faceDirection(face)));
            }
        } else if (lights.kinds[i] == SceneLighting::SPOT) {
            const float angle = 2.0f * std::acos(std::clamp(lights.cosOuter[i], -1.0f, 1.0f));
            const glm::mat4 projection =
                glm::perspective(std::min(angle * 1.05f, glm::radians(170.0f)), 1.0f, nearPlane, far);
            views.local.push_back(projection * lookAlong(position, direction));
        } else {
            // A directional light with a box: what is in the box.
            const glm::vec3& half = lights.halfSizes[i];
            const glm::mat4 view = glm::lookAt(position, position + direction, lights.axesY[i]);
            views.local.push_back(glm::ortho(-half.x, half.x, -half.y, half.y, -half.z, half.z) * view);
        }
    }
    return views;
}
