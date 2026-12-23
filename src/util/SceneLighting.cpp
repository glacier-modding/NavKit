#include "../../include/NavKit/util/SceneLighting.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <ranges>
#include <glm/geometric.hpp>

namespace {
    bool isDirectional(const Json::Light& light) {
        return light.lightType == "LT_DIRECTIONAL";
    }

    bool isSpot(const Json::Light& light) {
        return light.lightType == "LT_SPOT" || light.lightType == "LT_SQUARESPOT";
    }

    float rangeOf(const Json::Light& light) {
        return light.range > 0.0f ? light.range : SceneLighting::defaultRange;
    }

    glm::vec3 halfSizeOf(const Json::Light& light) {
        // The box is in the light's own space, which its transform may scale.
        const Json::Transform& t = light.transform;
        return glm::vec3(light.boxSize.x * glm::length(glm::vec3(t.x.x, t.x.y, t.x.z)),
                   light.boxSize.y * glm::length(glm::vec3(t.y.x, t.y.y, t.y.z)),
                   light.boxSize.z * glm::length(glm::vec3(t.z.x, t.z.y, t.z.z))) *
            0.5f;
    }

    bool hasBox(const Json::Light& light) {
        return light.boxSize.x > 0.0f && light.boxSize.y > 0.0f && light.boxSize.z > 0.0f;
    }

    SceneLighting::Kind kindOf(const Json::Light& light) {
        if (!isDirectional(light)) {
            return isSpot(light) ? SceneLighting::SPOT : SceneLighting::POINT;
        }
        const glm::vec3 half = halfSizeOf(light);
        return !hasBox(light) || std::max({half.x, half.y, half.z}) * 2.0f >= SceneLighting::sunBoxSize
            ? SceneLighting::SUN
            : SceneLighting::DIRECTIONAL;
    }

    // How far the camera is outside a light's reach, so that the lights around it come first.
    float distanceOutside(const Json::Light& light, const glm::vec3& camera) {
        const float distance = glm::length(SceneLighting::toRender(light.transform.t) - camera);
        if (!isDirectional(light)) {
            return distance - rangeOf(light);
        }
        return hasBox(light) ? distance - glm::length(halfSizeOf(light)) : -std::numeric_limits<float>::infinity();
    }

    glm::vec3 unit(const glm::vec3& vector, const glm::vec3& fallback) {
        const float length = glm::length(vector);
        return length > 0.0f ? vector / length : fallback;
    }
} // namespace

bool SceneLighting::lightsSurfaces(const Json::Light& light) {
    return light.visible && light.power > 0.0f && light.lightType != "LT_ENVIRONMENT" &&
        (light.color.x > 0.0f || light.color.y > 0.0f || light.color.z > 0.0f);
}

glm::vec3 SceneLighting::toRender(const Json::Vec3& game) {
    // From game coordinates (z up) to NavKit's render coordinates (y up).
    return {game.x, game.z, -game.y};
}

float SceneLighting::referencePower(const std::vector<Json::Light>& lights) {
    std::vector<float> powers;
    for (const Json::Light& light : lights) {
        if (lightsSurfaces(light)) {
            powers.push_back(light.power);
        }
    }
    if (powers.empty()) {
        return 1.0f;
    }
    const auto at = powers.begin() + static_cast<std::ptrdiff_t>((powers.size() - 1) * 9 / 10);
    std::ranges::nth_element(powers, at);
    return *at;
}

float SceneLighting::lightAt(const ShaderLights& lights, const glm::vec3& point) {
    float total = 0.0f;
    for (size_t i = 0; i < lights.size(); ++i) {
        const glm::vec3& color = lights.colors[i];
        const float brightness = (color.r + color.g + color.b) / 3.0f;
        const glm::vec3 offset = point - lights.positions[i];
        float attenuation = 1.0f;
        if (lights.kinds[i] == DIRECTIONAL || lights.kinds[i] == SUN) {
            const glm::vec3& half = lights.halfSizes[i];
            if (half.x > 0.0f) {
                const glm::vec3 local = glm::abs(glm::vec3(glm::dot(offset, lights.axesX[i]),
                    glm::dot(offset, lights.axesY[i]), glm::dot(offset, lights.directions[i])));
                attenuation = local.x <= half.x && local.y <= half.y && local.z <= half.z ? 1.0f : 0.0f;
            }
        } else {
            const float falloff = std::clamp(1.0f - glm::length(offset) / lights.ranges[i], 0.0f, 1.0f);
            attenuation = falloff * falloff;
        }
        total += brightness * attenuation;
    }
    return total;
}

float SceneLighting::exposureFor(const float light) {
    // Adapts between a hundredth and a hundred times the reference light, like the game's eye adaptation.
    return 1.0f / std::clamp(light, 0.01f, 100.0f);
}

SceneLighting::ShaderLights SceneLighting::select(
    const std::vector<Json::Light>& lights, const glm::vec3& camera, const size_t limit) {
    std::vector<std::pair<float, const Json::Light*>> candidates;
    for (const Json::Light& light : lights) {
        if (lightsSurfaces(light)) {
            candidates.emplace_back(distanceOutside(light, camera), &light);
        }
    }
    std::ranges::stable_sort(candidates, [](const auto& a, const auto& b) { return a.first < b.first; });

    const float exposure = 1.0f / referencePower(lights);
    ShaderLights selected;
    for (const Json::Light* light : candidates | std::views::values) {
        if (selected.size() >= limit) {
            break;
        }
        const glm::vec3 zAxis = unit(toRender(light->transform.z), glm::vec3(0.0f, 1.0f, 0.0f));
        selected.positions.push_back(toRender(light->transform.t));
        selected.directions.push_back(-zAxis);
        selected.axesX.push_back(unit(toRender(light->transform.x), glm::vec3(1.0f, 0.0f, 0.0f)));
        selected.axesY.push_back(unit(toRender(light->transform.y), glm::vec3(0.0f, 0.0f, -1.0f)));
        selected.halfSizes.push_back(isDirectional(*light) && hasBox(*light) ? halfSizeOf(*light) : glm::vec3(0.0f));
        selected.colors.push_back(glm::vec3(light->color.x, light->color.y, light->color.z) * light->power * exposure);
        selected.ranges.push_back(rangeOf(*light));
        constexpr float radiansPerDegree = std::numbers::pi_v<float> / 180.0f;
        const float outer = std::clamp(light->coneAngle > 0.0f ? light->coneAngle : 90.0f, 1.0f, 179.0f);
        const float inner =
            light->coneInnerAngle > 0.0f && light->coneInnerAngle < outer ? light->coneInnerAngle : outer * 0.8f;
        selected.cosOuter.push_back(std::cos(outer * 0.5f * radiansPerDegree));
        selected.cosInner.push_back(std::cos(inner * 0.5f * radiansPerDegree));
        selected.kinds.push_back(kindOf(*light));
        selected.castShadows.push_back(light->castsShadows);
    }
    return selected;
}
