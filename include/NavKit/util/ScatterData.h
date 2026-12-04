#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <glm/glm.hpp>

namespace Json {
    class Scatter;
}

/// Builds the SCDA of a ZScatterContainerEntity: where each small mesh (grass, pebbles) that it scatters is.
namespace ScatterData {
    struct Instance {
        glm::vec3 position{}; // in the container's box, from 0 to 1
        glm::vec3 xAxis{1, 0, 0}; // in the container's space
        glm::vec3 yAxis{0, 1, 0};
        float scale = 1.0f;
    };

    /// The instances of one primitive of one scatter material.
    struct Kind {
        std::string prim;
        bool bend = false;
        float bendConstraint = 0.0f;
        float cutoffDistance = 0.0f;
        float scaleBeginDistance = 0.0f;
        std::vector<Instance> instances;
    };

    /// The largest scale an SCDA can hold.
    constexpr float maximumScale = 5.0f;

    /// The bytes of an SCDA. Positions, axes and scales are rounded to its precision (13, 7 and 7 bits).
    std::vector<uint8_t> encode(const std::vector<Kind>& kinds);

    /// The kinds of an SCDA, without their PRIMs, which are in the resource's references. Throws when it is malformed.
    std::vector<Kind> decode(const std::vector<uint8_t>& scda);

    /// Scatters the materials of @p scatter over the ground inside its box: the highest of @p triangles (game
    /// coordinates) at each point that is no steeper than @p maximumSlope degrees. Each material puts one plant in each
    /// cell of a grid; with @p official, the SCDA that the game has for the scatter, only in the cells where that has a
    /// plant, so that the scatter covers the same ground as the game's. The same input always gives the same result.
    std::vector<Kind> scatter(const Json::Scatter& scatter, const std::vector<std::array<glm::vec3, 3>>& triangles,
        float maximumSlope = 60.0f, const std::vector<Kind>* official = nullptr);

    /// Where @p instance of @p scatter's SCDA stands, in game coordinates.
    glm::vec3 worldPosition(const Json::Scatter& scatter, const Instance& instance);

    /// The direction that the top of @p instance of @p scatter's SCDA points in, in game coordinates.
    glm::vec3 worldUp(const Json::Scatter& scatter, const Instance& instance);

    /// The IOI path of the SCDA that NavKit builds for a scatter, from the ID of the entity that contains it.
    std::string scatterDataPath(const Json::Scatter& scatter);

    /// The runtime resource ID of an IOI path.
    std::string pathHash(std::string_view ioiPath);

    /// The .meta.json of the SCDA for Simple Mod Framework, with the PRIM of each kind as its references.
    std::string metaJson(const std::string& ioiPath, size_t size, const std::vector<Kind>& kinds);

    /// The same for an SCDA of resource ID @p hash, whose IOI path @p ioiPath may be unknown (empty).
    std::string metaJson(
        const std::string& ioiPath, const std::string& hash, size_t size, const std::vector<Kind>& kinds);

    /// The .metadata.json of the SCDA for Simple Mod Framework v3. @p id is its IOI path, or its hash when the path is
    /// not known.
    std::string metadataJson(const std::string& id, const std::vector<Kind>& kinds);

    /// Whether NavKit builds the scatter's SCDA: its container, such as that of NavKit's scatter box template, is named
    /// "NavKit...", or it is one of the game's that was converted to NavKit scatter data, and it has materials.
    bool isBuiltByNavKit(const Json::Scatter& scatter);

    /// Whether any of the scatter's materials has a mesh with a weight above 0 to scatter.
    bool hasPrimitives(const Json::Scatter& scatter);

    /// The IOI path of the SCDA that NavKit builds for @p scatter: empty for a converted container of the game's, as
    /// its SCDA keeps the game's resource ID, whose path is not known.
    std::string builtPath(const Json::Scatter& scatter);

    /// The resource ID of the SCDA that NavKit builds for @p scatter: the game's own for a converted container.
    std::string builtHash(const Json::Scatter& scatter);

    /// What converting the game's scatter containers did.
    struct Conversion {
        std::vector<std::string> converted; // the containers' names
        std::vector<std::string> withoutMaterials; // linked to an SCDA, but with no materials to rebuild it from
    };

    /// Converts the game's own scatter containers that link to an SCDA to NavKit scatter data, so that NavKit rebuilds
    /// their SCDAs like those of its own scatter boxes, under the SCDAs' own hashes. A container needs its materials,
    /// which NavKitSDKMod exports, to be rebuilt.
    Conversion convertGameScatters(std::vector<Json::Scatter>& scatters);
} // namespace ScatterData
