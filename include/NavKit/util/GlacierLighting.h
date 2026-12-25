#pragma once

#include <cstdint>
#include <vector>

#include "../model/Json.h"

/// The light and the colors of Hitman: Absolution's scenes, for HITMAN 3.
namespace GlacierLighting {
    /// HITMAN 3's color correction table for its default lighting (TEXT), which NavKit's own are made of.
    inline constexpr const char* DEFAULT_TABLE = "00F3D677AE94EA21";

    /// The value of a color correction curve at @p x, which is @p x for a curve without pieces.
    [[nodiscard]] float curveAt(const std::vector<Json::RenderSettings::CurvePiece>& curve, float x);

    /// @p color, as it is shown, from 0 to 1, with the color correction of @p postfilter. That differs with the
    /// distance from the camera, which HITMAN 3's doesn't, so this is halfway.
    [[nodiscard]] Json::Vec3 corrected(const Json::RenderSettings& postfilter, const Json::Vec3& color);

    [[nodiscard]] bool correctsColors(const Json::RenderSettings& postfilter);

    /// DEFAULT_TABLE, whose file is @p table, with the color correction of @p postfilter on top. Throws
    /// std::runtime_error when it is not a table of 16 x 16 x 16 colors.
    [[nodiscard]] std::vector<uint8_t> correctedTable(
        const std::vector<uint8_t>& table, const Json::RenderSettings& postfilter);

    /// The sun of @p lights: the directional light, with a color, that lights the most of the scene. Null when none
    /// lights more than a part of it.
    [[nodiscard]] const Json::Light* sunOf(const std::vector<Json::Light>& lights);

    /// Whether @p sun, which can be several of @p lights, lights any of @p places. It doesn't when it is only there for
    /// the roofs and the upper storeys of a street.
    [[nodiscard]] bool sunReaches(
        const std::vector<Json::Light>& lights, const Json::Light& sun, const std::vector<Json::Vec3>& places);

    /// Whether @p light is a directional light that lights a place, such as what comes in by a window, in the color of
    /// something other than the sun.
    [[nodiscard]] bool isLocalLight(const Json::Light& light, const Json::Light* sun);
} // namespace GlacierLighting
