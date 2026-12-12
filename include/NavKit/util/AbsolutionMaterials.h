#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "AbsolutionTexture.h"
#include "GlacierMaterial.h"
#include "GlacierTexture.h"

/// Hitman: Absolution's materials and textures as the HITMAN 3 ones of a mod that NavKit makes of a scene.
namespace AbsolutionMaterials {
    /// What a surface of an Absolution material looks like, as far as NavKit carries it over. Its textures are the
    /// names of the material's properties that have them, empty for one there is none of.
    struct Surface {
        GlacierMaterial::Surface surface;
        /// The texture whose brightness is the alpha of a diffuse texture that has none.
        std::string mask;
        /// The exponent of the specular highlight.
        float specularPower = 0;
        /// Whether the material only adds light to what is behind it, such as a glow or a beam, or takes some away.
        /// Absolution's shaders fade these by the distance, the angle and the depth behind them, which HITMAN 3's
        /// don't: there they are solid.
        bool isLightEffect = false;
    };

    Surface surfaceOf(const AbsolutionTexture::MaterialProperties& material);

    /// HITMAN 3's gloss of a highlight with exponent @p power.
    float glossOf(float power);

    /// HITMAN 3's specular texture of Absolution's: its shaders don't weaken a wide highlight, as light that reflects
    /// in more directions is, so there a color is brighter than the share of the light that it reflects.
    GlacierTexture::Image specularOf(const GlacierTexture::Image& image, float power);

    struct Written {
        /// The IOI paths of the HITMAN 3 materials, by the runtime resource ID of the Absolution material.
        std::map<uint64_t, std::string> paths;
        /// Those that are light effects.
        std::set<uint64_t> lightEffects;
        size_t textures = 0;
        std::vector<std::string> failures;
    };

    /// Writes the Absolution materials @p materials, read from the install, as HITMAN 3 materials with their textures,
    /// and the .meta.json files that Simple Mod Framework needs, to @p content. Throws std::runtime_error when the
    /// folder is not an Absolution install.
    Written writeMod(const std::filesystem::path& absolutionFolder, const std::set<uint64_t>& materials,
        const std::filesystem::path& content);
} // namespace AbsolutionMaterials
