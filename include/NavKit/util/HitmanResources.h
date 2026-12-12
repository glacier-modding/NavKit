#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "GlacierMaterial.h"
#include "GlacierTexture.h"

/// The HITMAN 3 textures and materials of the mods that NavKit makes of another game's scenes: their files, with the
/// .meta.json files that Simple Mod Framework needs.
namespace HitmanResources {
    /// Textures of HITMAN 3's chunk0 for what a material has no texture for.
    constexpr const char* grey = "003D6525BEE360E1";
    constexpr const char* flatNormal = "0039EC1A8B799A9A";
    constexpr const char* black = "006BC76DF396C49E"; // its alpha, and so a specular texture's gloss, is 1

    /// The IOI paths of the textures and materials that NavKit makes of @p sourceGame's: a TEXT's for
    /// @p platformExtension pc_texture, its TEXD's for pc_mipblock1.
    std::string texturePath(
        const std::string& sourceGame, const std::string& name, const std::string& platformExtension);
    std::string materialPath(const std::string& sourceGame, const std::string& name);

    /// Throws std::runtime_error when it can't be written.
    void writeFile(const std::filesystem::path& path, const void* data, size_t size);

    /// Writes @p texture as the TEXT and TEXD of texturePath(@p sourceGame, @p name) to @p content.
    void writeTexture(const std::string& sourceGame, const std::string& name, const GlacierTexture::Texture& texture,
        const std::filesystem::path& content);

    /// Writes @p material as the MATI with IOI path @p path to @p content.
    void writeMaterial(
        const std::string& path, const GlacierMaterial::HitmanMaterial& material, const std::filesystem::path& content);
} // namespace HitmanResources
