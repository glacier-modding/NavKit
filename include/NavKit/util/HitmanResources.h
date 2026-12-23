#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "GlacierMaterial.h"
#include "GlacierTexture.h"

/// The HITMAN 3 textures and materials of the mods that NavKit makes of another game's scenes: their files, with the
/// metadata files that Simple Mod Framework needs.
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

    /// Writes the metadata that Simple Mod Framework needs of @p file, a resource with IOI path @p path, beside it: for
    /// a file in a chunk's folder, such as content/chunk1, the .meta.json of v2, and else the .metadata.json of v3,
    /// whose mods have a folder for each partition, such as content/base. @p references are hashes or IOI paths, each
    /// with its flag. @p videoMemory is only for a resource that takes its place in memory when it is loaded, as PRIMs,
    /// MATIs, TEXTs and TEXDs do.
    void writeMetadata(const std::filesystem::path& file, const std::string& path, const std::string& type,
        const std::vector<std::pair<std::string, std::string>>& references = {},
        std::optional<uint32_t> videoMemory = std::nullopt);

    /// Whether @p content is a content folder of a Simple Mod Framework v2 mod, which are named after chunks.
    [[nodiscard]] bool isChunkFolder(const std::filesystem::path& content);

    /// Writes @p texture as the TEXT and TEXD of texturePath(@p sourceGame, @p name) to @p content.
    void writeTexture(const std::string& sourceGame, const std::string& name, const GlacierTexture::Texture& texture,
        const std::filesystem::path& content);

    /// Writes @p material as the MATI with IOI path @p path to @p content.
    void writeMaterial(
        const std::string& path, const GlacierMaterial::HitmanMaterial& material, const std::filesystem::path& content);
} // namespace HitmanResources
