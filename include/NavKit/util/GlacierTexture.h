#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

/// The textures (TEXT and TEXD) of HITMAN World of Assassination and 007 First Light, which have the same layout. A
/// TEXT has a header and the smallest images, and references a TEXD with all of them.
namespace GlacierTexture {
    /// ERenderFormat, as HITMAN 3 numbers the formats that the textures of scenes have.
    enum class Format : uint16_t { BC1 = 73, BC3 = 79, BC4 = 82, BC5 = 85, BC7 = 90 };

    /// An image of 8-bit red, green, blue and alpha values, row by row from the top.
    struct Image {
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint8_t> rgba;
    };

    struct Texture {
        /// What the texture is for: 0 a color map, 1 a normal map.
        uint16_t type = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        /// As HITMAN 3 numbers it, whichever game the texture is from.
        uint16_t format = 0;
        uint8_t interpretAs = 1;
        /// The images, from the most detailed, in the texture's format.
        std::vector<std::vector<uint8_t>> mips;
    };

    struct Resource {
        std::vector<uint8_t> text;
        std::vector<uint8_t> texd;
        /// The video memory of the images that only the TEXD has, as the metadata of both states it.
        uint32_t videoMemory = 0;
    };

    float toLinear(float srgb);
    float toSrgb(float linear);

    /// Reads a 2D texture of HITMAN 3, or of 007 First Light. @p texd is empty for a texture without one. Throws
    /// std::runtime_error when it can't.
    Texture read(const std::vector<uint8_t>& text, const std::vector<uint8_t>& texd, bool isFirstLight);

    /// Leaves out the images of @p texture that are wider or higher than @p side.
    void limitSize(Texture& texture, uint16_t side);

    /// An image of the texture. Throws std::runtime_error for a format NavKit does not read.
    Image decode(const Texture& texture, size_t mip = 0);

    /// @p image at half its size. Its colors are averaged as light when it is @p srgb.
    Image halved(const Image& image, bool srgb);

    /// A texture of @p image and its mips, as BC1, which keeps no alpha, BC3, or BC5, which keeps red and green only.
    Texture encode(const Image& image, Format format, bool srgb);

    /// The HITMAN 3 resources of @p texture.
    Resource write(const Texture& texture);

    /// Throws std::runtime_error when it can't be written.
    void writePng(const Image& image, const std::filesystem::path& path);
    void writeTga(const Image& image, const std::filesystem::path& path);

    /// An LZ4 block, as the images are stored. decompressLz4 throws std::runtime_error when it is malformed.
    std::vector<uint8_t> compressLz4(const std::vector<uint8_t>& data);
    std::vector<uint8_t> decompressLz4(const uint8_t* data, size_t size, size_t decompressedSize);
} // namespace GlacierTexture
