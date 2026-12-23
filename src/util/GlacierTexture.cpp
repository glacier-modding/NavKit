#include "../../include/NavKit/util/GlacierTexture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "../../include/NavKit/util/AbsolutionTexture.h"

#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include <stb_dxt.h>

namespace {
    using GlacierTexture::Format;
    using GlacierTexture::Image;
    using GlacierTexture::Texture;
    using Color = std::array<uint8_t, 4>;

    constexpr size_t MAX_MIPS = 14;
    constexpr uint32_t FLAG_GAMMA = 0x08;
    constexpr uint32_t FLAG_LZ4 = 0x40;

    // STextureMapHeader of HITMAN 3 and 007 First Light. A TEXT has the smallest mips, and the TEXD it references has
    // all of them, each an LZ4 block; the offsets where the mips end, before and after compression, are in the header.
    namespace Field {
        constexpr size_t type = 2;
        constexpr size_t dataSize = 4;
        constexpr size_t flags = 8;
        constexpr size_t width = 12;
        constexpr size_t height = 14;
        constexpr size_t format = 16;
        constexpr size_t mipCount = 18;
        constexpr size_t interpretAs = 20;
        constexpr size_t dimensions = 21;
        constexpr size_t mipEnds = 24;
        constexpr size_t compressedMipEnds = mipEnds + MAX_MIPS * 4;
        constexpr size_t atlasSize = compressedMipEnds + MAX_MIPS * 4;
        constexpr size_t atlasOffset = atlasSize + 4;
        constexpr size_t unused = atlasOffset + 4; // 0xFF
        constexpr size_t textScale = unused + 1; // the first mip of the TEXT, twice
        constexpr size_t textMipCount = textScale + 2;
        constexpr size_t size = 152;
    } // namespace Field

    template <typename T> T readAt(const std::vector<uint8_t>& data, const size_t offset) {
        if (offset > data.size() || data.size() - offset < sizeof(T)) {
            throw std::runtime_error("the TEXT ends too early");
        }
        T value;
        std::memcpy(&value, data.data() + offset, sizeof(T));
        return value;
    }

    template <typename T> void writeAt(std::vector<uint8_t>& data, const size_t offset, const T value) {
        std::memcpy(data.data() + offset, &value, sizeof(T));
    }

    // 007 First Light numbers the 8-bit two channel format to BC5 three higher than HITMAN 3, and BC7 four.
    uint16_t hitmanFormat(const uint16_t format, const bool isFirstLight) {
        if (!isFirstLight || format < 55) {
            return format;
        }
        return static_cast<uint16_t>(format >= 94 ? format - 4 : format - 3);
    }

    uint16_t mipSide(const uint16_t side, const size_t mip) {
        return static_cast<uint16_t>(std::max(1, side >> mip));
    }

    // BC7. The subset of each pixel, for the 64 ways to divide a block in two and in three: one and two bits a pixel.
    constexpr std::array<uint16_t, 64> TWO_SUBSETS{0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80,
        0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00, 0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310,
        0x3100, 0x8CCE, 0x088C, 0x3110, 0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC,
        0x3C3C, 0x55AA, 0x9696, 0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4,
        0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22};
    constexpr std::array<uint32_t, 64> THREE_SUBSETS{0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000,
        0xA0A05050, 0x5555A0A0, 0x5A5A5050, 0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4,
        0xA9A59450, 0x2A0A4250, 0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000,
        0x1A1A0500, 0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200,
        0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50, 0x500AA550,
        0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600, 0xAA444444, 0x54A854A8,
        0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000, 0xAAAA1414, 0xA05050A0, 0xA0A5A5A0,
        0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254};
    // The pixels whose index has one bit less, besides the first: the second subset's, and the third's.
    constexpr std::array<uint8_t, 64> ANCHOR_OF_TWO{15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
        2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2, 15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8,
        15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};
    constexpr std::array<uint8_t, 64> SECOND_ANCHOR_OF_THREE{3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3,
        8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15, 8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5,
        5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3};
    constexpr std::array<uint8_t, 64> THIRD_ANCHOR_OF_THREE{15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8,
        15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8, 15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8,
        15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8};

    struct Bc7Mode {
        uint8_t subsets;
        uint8_t partitionBits;
        uint8_t rotationBits;
        uint8_t indexSelectionBits;
        uint8_t colorBits;
        uint8_t alphaBits;
        uint8_t endpointPBits;
        uint8_t sharedPBits;
        uint8_t indexBits;
        uint8_t secondIndexBits;
    };
    constexpr std::array<Bc7Mode, 8> BC7_MODES{{
        {3, 4, 0, 0, 4, 0, 1, 0, 3, 0},
        {2, 6, 0, 0, 6, 0, 0, 1, 3, 0},
        {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
        {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},
        {1, 0, 2, 1, 5, 6, 0, 0, 2, 3},
        {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
        {1, 0, 0, 0, 7, 7, 1, 0, 4, 0},
        {2, 6, 0, 0, 5, 5, 1, 0, 2, 0},
    }};

    uint8_t interpolate(const uint32_t from, const uint32_t to, const uint32_t index, const uint32_t bits) {
        constexpr std::array<uint32_t, 4> two{0, 21, 43, 64};
        constexpr std::array<uint32_t, 8> three{0, 9, 18, 27, 37, 46, 55, 64};
        constexpr std::array<uint32_t, 16> four{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
        const uint32_t weight = bits == 2 ? two[index] : bits == 3 ? three[index] : four[index];
        return static_cast<uint8_t>(((64 - weight) * from + weight * to + 32) >> 6);
    }

    void decodeBc7(const uint8_t* block, std::array<Color, 16>& pixels) {
        size_t position = 0;
        const auto bits = [&](const uint32_t count) {
            uint32_t value = 0;
            for (uint32_t bit = 0; bit < count; ++bit, ++position) {
                value |= static_cast<uint32_t>(block[position / 8] >> (position % 8) & 1) << bit;
            }
            return value;
        };
        size_t modeIndex = 0;
        while (modeIndex < BC7_MODES.size() && bits(1) == 0) {
            ++modeIndex;
        }
        if (modeIndex == BC7_MODES.size()) {
            pixels = {};
            return;
        }
        const Bc7Mode& mode = BC7_MODES[modeIndex];
        const uint32_t partition = bits(mode.partitionBits);
        const uint32_t rotation = bits(mode.rotationBits);
        const uint32_t indexSelection = bits(mode.indexSelectionBits);
        const size_t endpointCount = static_cast<size_t>(mode.subsets) * 2;
        std::array<std::array<uint32_t, 4>, 6> endpoints{};
        for (size_t channel = 0; channel < 4; ++channel) {
            for (size_t endpoint = 0; endpoint < endpointCount; ++endpoint) {
                endpoints[endpoint][channel] = bits(channel < 3 ? mode.colorBits : mode.alphaBits);
            }
        }
        std::array<uint32_t, 6> pBits{};
        if (mode.endpointPBits != 0) {
            for (size_t endpoint = 0; endpoint < endpointCount; ++endpoint) {
                pBits[endpoint] = bits(1);
            }
        } else if (mode.sharedPBits != 0) {
            for (size_t subset = 0; subset < mode.subsets; ++subset) {
                pBits[subset * 2] = pBits[subset * 2 + 1] = bits(1);
            }
        }
        const uint32_t hasPBit = mode.endpointPBits | mode.sharedPBits;
        for (size_t endpoint = 0; endpoint < endpointCount; ++endpoint) {
            for (size_t channel = 0; channel < 4; ++channel) {
                const uint32_t channelBits = channel < 3 ? mode.colorBits : mode.alphaBits;
                uint32_t& value = endpoints[endpoint][channel];
                if (channelBits == 0) {
                    value = 255;
                    continue;
                }
                const uint32_t total = channelBits + hasPBit;
                if (hasPBit != 0) {
                    value = value << 1 | pBits[endpoint];
                }
                value <<= 8 - total;
                value |= value >> total;
            }
        }
        const auto subsetOf = [&](const size_t pixel) -> size_t {
            return mode.subsets == 1 ? 0
                : mode.subsets == 2  ? TWO_SUBSETS[partition] >> pixel & 1
                                     : THREE_SUBSETS[partition] >> (pixel * 2) & 3;
        };
        const auto isAnchor = [&](const size_t pixel) {
            return pixel == 0 || (mode.subsets == 2 && pixel == ANCHOR_OF_TWO[partition]) ||
                (mode.subsets == 3 &&
                    (pixel == SECOND_ANCHOR_OF_THREE[partition] || pixel == THIRD_ANCHOR_OF_THREE[partition]));
        };
        std::array<uint32_t, 16> indices{};
        std::array<uint32_t, 16> secondIndices{};
        for (size_t pixel = 0; pixel < 16; ++pixel) {
            indices[pixel] = bits(mode.indexBits - (isAnchor(pixel) ? 1 : 0));
        }
        if (mode.secondIndexBits != 0) {
            for (size_t pixel = 0; pixel < 16; ++pixel) {
                secondIndices[pixel] = bits(mode.secondIndexBits - (pixel == 0 ? 1 : 0));
            }
        }
        for (size_t pixel = 0; pixel < 16; ++pixel) {
            const size_t subset = subsetOf(pixel);
            const std::array<uint32_t, 4>& from = endpoints[subset * 2];
            const std::array<uint32_t, 4>& to = endpoints[subset * 2 + 1];
            uint32_t colorIndex = indices[pixel];
            uint32_t colorBits = mode.indexBits;
            uint32_t alphaIndex = colorIndex;
            uint32_t alphaBits = colorBits;
            if (mode.secondIndexBits != 0) {
                alphaIndex = secondIndices[pixel];
                alphaBits = mode.secondIndexBits;
                if (indexSelection != 0) {
                    std::swap(colorIndex, alphaIndex);
                    std::swap(colorBits, alphaBits);
                }
            }
            for (size_t channel = 0; channel < 3; ++channel) {
                pixels[pixel][channel] = interpolate(from[channel], to[channel], colorIndex, colorBits);
            }
            pixels[pixel][3] = interpolate(from[3], to[3], alphaIndex, alphaBits);
            if (rotation != 0) {
                std::swap(pixels[pixel][3], pixels[pixel][rotation - 1]);
            }
        }
    }

    Image decodeBc7Image(const std::vector<uint8_t>& blocks, const uint32_t width, const uint32_t height) {
        Image image{width, height, std::vector<uint8_t>(static_cast<size_t>(width) * height * 4)};
        const uint32_t blocksWide = (width + 3) / 4;
        const uint32_t blocksHigh = (height + 3) / 4;
        if (blocks.size() < static_cast<size_t>(blocksWide) * blocksHigh * 16) {
            throw std::runtime_error("the texture's image ends too early");
        }
        std::array<Color, 16> pixels{};
        for (uint32_t blockY = 0; blockY < blocksHigh; ++blockY) {
            for (uint32_t blockX = 0; blockX < blocksWide; ++blockX) {
                decodeBc7(blocks.data() + (static_cast<size_t>(blockY) * blocksWide + blockX) * 16, pixels);
                for (uint32_t y = 0; y < 4 && blockY * 4 + y < height; ++y) {
                    for (uint32_t x = 0; x < 4 && blockX * 4 + x < width; ++x) {
                        std::memcpy(&image.rgba[(static_cast<size_t>(blockY * 4 + y) * width + blockX * 4 + x) * 4],
                            pixels[y * 4 + x].data(), 4);
                    }
                }
            }
        }
        return image;
    }

    const std::array<float, 256>& linearOfSrgb() {
        static const std::array<float, 256> table = [] {
            std::array<float, 256> values{};
            for (size_t i = 0; i < values.size(); ++i) {
                values[i] = GlacierTexture::toLinear(static_cast<float>(i) / 255.0f);
            }
            return values;
        }();
        return table;
    }

    std::vector<uint8_t> encodeMip(const Image& image, const Format format) {
        const uint32_t blocksWide = (image.width + 3) / 4;
        const uint32_t blocksHigh = (image.height + 3) / 4;
        const size_t blockSize = format == Format::BC1 ? 8 : 16;
        std::vector<uint8_t> blocks(static_cast<size_t>(blocksWide) * blocksHigh * blockSize);
        std::array<uint8_t, 64> pixels{};
        for (uint32_t blockY = 0; blockY < blocksHigh; ++blockY) {
            for (uint32_t blockX = 0; blockX < blocksWide; ++blockX) {
                for (uint32_t y = 0; y < 4; ++y) {
                    for (uint32_t x = 0; x < 4; ++x) {
                        const uint32_t pixelX = std::min(blockX * 4 + x, image.width - 1);
                        const uint32_t pixelY = std::min(blockY * 4 + y, image.height - 1);
                        std::memcpy(&pixels[(y * 4 + x) * 4],
                            &image.rgba[(static_cast<size_t>(pixelY) * image.width + pixelX) * 4], 4);
                    }
                }
                uint8_t* block = blocks.data() + (static_cast<size_t>(blockY) * blocksWide + blockX) * blockSize;
                if (format == Format::BC5) {
                    std::array<uint8_t, 32> redGreen{};
                    for (size_t pixel = 0; pixel < 16; ++pixel) {
                        redGreen[pixel * 2] = pixels[pixel * 4];
                        redGreen[pixel * 2 + 1] = pixels[pixel * 4 + 1];
                    }
                    stb_compress_bc5_block(block, redGreen.data());
                } else {
                    stb_compress_dxt_block(block, pixels.data(), format == Format::BC3 ? 1 : 0, STB_DXT_HIGHQUAL);
                }
            }
        }
        return blocks;
    }
} // namespace

namespace GlacierTexture {
    float toLinear(const float srgb) {
        return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
    }

    float toSrgb(const float linear) {
        const float value = std::clamp(linear, 0.0f, 1.0f);
        return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
    }

    std::vector<uint8_t> decompressLz4(const uint8_t* data, const size_t size, const size_t decompressedSize) {
        std::vector<uint8_t> out;
        out.reserve(decompressedSize);
        size_t in = 0;
        const auto next = [&]() -> uint8_t {
            if (in >= size) {
                throw std::runtime_error("the LZ4 block ends too early");
            }
            return data[in++];
        };
        const auto length = [&](size_t value) {
            if (value == 15) {
                uint8_t more = 0;
                do {
                    more = next();
                    value += more;
                } while (more == 255);
            }
            return value;
        };
        while (in < size) {
            const uint8_t token = next();
            const size_t literals = length(token >> 4);
            if (literals > size - in || out.size() + literals > decompressedSize) {
                throw std::runtime_error("the LZ4 block is malformed");
            }
            out.insert(out.end(), data + in, data + in + literals);
            in += literals;
            if (in == size) {
                break;
            }
            const size_t low = next();
            const size_t offset = low | static_cast<size_t>(next()) << 8;
            const size_t match = length(token & 15) + 4;
            if (offset == 0 || offset > out.size() || out.size() + match > decompressedSize) {
                throw std::runtime_error("the LZ4 block is malformed");
            }
            for (size_t i = 0; i < match; ++i) {
                out.push_back(out[out.size() - offset]);
            }
        }
        if (out.size() != decompressedSize) {
            throw std::runtime_error("the LZ4 block has the wrong size");
        }
        return out;
    }

    std::vector<uint8_t> compressLz4(const std::vector<uint8_t>& data) {
        std::vector<uint8_t> out;
        out.reserve(data.size() / 2 + 64);
        std::vector<uint32_t> table(1 << 16, 0); // positions + 1, by the hash of their next four bytes
        const auto word = [&](const size_t at) {
            uint32_t value = 0;
            std::memcpy(&value, data.data() + at, 4);
            return value;
        };
        const auto extraLength = [&](size_t value) {
            for (; value >= 255; value -= 255) {
                out.push_back(255);
            }
            out.push_back(static_cast<uint8_t>(value));
        };
        size_t anchor = 0;
        const auto literals = [&](const size_t end, const size_t matchNibble) {
            const size_t count = end - anchor;
            out.push_back(static_cast<uint8_t>(std::min<size_t>(count, 15) << 4 | matchNibble));
            if (count >= 15) {
                extraLength(count - 15);
            }
            out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(anchor),
                data.begin() + static_cast<std::ptrdiff_t>(end));
        };
        // The last five bytes of a block are literals, and its last match starts at least twelve bytes before its end.
        size_t at = 0;
        while (at + 12 < data.size()) {
            const uint32_t value = word(at);
            uint32_t& entry = table[value * 2654435761u >> 16];
            const size_t candidate = entry;
            entry = static_cast<uint32_t>(at + 1);
            if (candidate == 0 || at + 1 - candidate > 65535 || word(candidate - 1) != value) {
                ++at;
                continue;
            }
            const size_t from = candidate - 1;
            size_t match = 4;
            while (at + match < data.size() - 5 && data[from + match] == data[at + match]) {
                ++match;
            }
            literals(at, std::min<size_t>(match - 4, 15));
            const size_t offset = at - from;
            out.push_back(static_cast<uint8_t>(offset));
            out.push_back(static_cast<uint8_t>(offset >> 8));
            if (match - 4 >= 15) {
                extraLength(match - 4 - 15);
            }
            at += match;
            anchor = at;
        }
        literals(data.size(), 0);
        return out;
    }

    Texture read(const std::vector<uint8_t>& text, const std::vector<uint8_t>& texd, const bool isFirstLight) {
        if (readAt<uint16_t>(text, 0) != 1 || readAt<uint8_t>(text, Field::dimensions) != 0) {
            throw std::runtime_error("the TEXT is not a 2D texture");
        }
        Texture texture;
        texture.type = readAt<uint16_t>(text, Field::type);
        texture.format = hitmanFormat(readAt<uint16_t>(text, Field::format), isFirstLight);
        texture.interpretAs = readAt<uint8_t>(text, Field::interpretAs);
        const bool lz4 = (readAt<uint32_t>(text, Field::flags) & FLAG_LZ4) != 0;
        const size_t mipCount = std::min<size_t>(readAt<uint8_t>(text, Field::mipCount), MAX_MIPS);
        // Without its TEXD, a texture has only the mips of its TEXT.
        const size_t firstMip = texd.empty() ? readAt<uint8_t>(text, Field::textScale) : 0;
        const std::vector<uint8_t>& data = texd.empty() ? text : texd;
        const size_t dataStart = texd.empty() ? Field::size + readAt<uint32_t>(text, Field::atlasSize) : 0;
        texture.width = mipSide(readAt<uint16_t>(text, Field::width), firstMip);
        texture.height = mipSide(readAt<uint16_t>(text, Field::height), firstMip);
        const auto start = [&](const size_t field, const size_t mip) -> size_t {
            return mip == 0 ? 0 : readAt<uint32_t>(text, field + (mip - 1) * 4);
        };
        for (size_t mip = firstMip; mip < mipCount; ++mip) {
            const bool compressed = lz4 && start(Field::compressedMipEnds, mip + 1) != 0;
            const size_t field = compressed ? Field::compressedMipEnds : Field::mipEnds;
            const size_t size = start(Field::mipEnds, mip + 1) - start(Field::mipEnds, mip);
            const size_t storedSize = start(field, mip + 1) - start(field, mip);
            const size_t offset = dataStart + start(field, mip) - start(field, firstMip);
            if (offset > data.size() || storedSize > data.size() - offset) {
                throw std::runtime_error("the texture's images end too early");
            }
            const uint8_t* stored = data.data() + offset;
            texture.mips.push_back(compressed ? decompressLz4(stored, storedSize, size)
                                              : std::vector<uint8_t>(stored, stored + storedSize));
        }
        if (texture.mips.empty()) {
            throw std::runtime_error("the texture has no images");
        }
        return texture;
    }

    void limitSize(Texture& texture, const uint16_t side) {
        while (texture.mips.size() > 1 && std::max(texture.width, texture.height) > side) {
            texture.mips.erase(texture.mips.begin());
            texture.width = mipSide(texture.width, 1);
            texture.height = mipSide(texture.height, 1);
        }
    }

    Image decode(const Texture& texture, const size_t mip) {
        const uint16_t width = mipSide(texture.width, mip);
        const uint16_t height = mipSide(texture.height, mip);
        const std::vector<uint8_t>& data = texture.mips.at(mip);
        if (texture.format == static_cast<uint16_t>(Format::BC7)) {
            return decodeBc7Image(data, width, height);
        }
        // Hitman: Absolution numbers the other formats as HITMAN 3 does. Its images follow a shorter header.
        std::vector<uint8_t> absolution(32);
        writeAt<uint16_t>(absolution, 12, width);
        writeAt<uint16_t>(absolution, 14, height);
        writeAt<uint16_t>(absolution, 16, texture.format);
        absolution.insert(absolution.end(), data.begin(), data.end());
        AbsolutionTexture::Image image = AbsolutionTexture::decode(absolution);
        return {image.width, image.height, std::move(image.rgba)};
    }

    Image halved(const Image& image, const bool srgb) {
        Image half{std::max(1u, image.width / 2), std::max(1u, image.height / 2), {}};
        half.rgba.resize(static_cast<size_t>(half.width) * half.height * 4);
        const std::array<float, 256>& linear = linearOfSrgb();
        for (uint32_t y = 0; y < half.height; ++y) {
            for (uint32_t x = 0; x < half.width; ++x) {
                const std::array<uint32_t, 2> xs{
                    std::min(x * 2, image.width - 1), std::min(x * 2 + 1, image.width - 1)};
                const std::array<uint32_t, 2> ys{
                    std::min(y * 2, image.height - 1), std::min(y * 2 + 1, image.height - 1)};
                uint8_t* out = &half.rgba[(static_cast<size_t>(y) * half.width + x) * 4];
                for (size_t channel = 0; channel < 4; ++channel) {
                    const bool isColor = srgb && channel < 3;
                    float sum = 0;
                    for (const uint32_t fromY : ys) {
                        for (const uint32_t fromX : xs) {
                            const uint8_t value =
                                image.rgba[(static_cast<size_t>(fromY) * image.width + fromX) * 4 + channel];
                            sum += isColor ? linear[value] : static_cast<float>(value) / 255.0f;
                        }
                    }
                    sum /= 4;
                    out[channel] = static_cast<uint8_t>((isColor ? toSrgb(sum) : sum) * 255.0f + 0.5f);
                }
            }
        }
        return half;
    }

    Texture encode(const Image& image, const Format format, const bool srgb) {
        if (format != Format::BC1 && format != Format::BC3 && format != Format::BC5) {
            throw std::runtime_error("NavKit only writes BC1, BC3 and BC5 textures");
        }
        if (image.width == 0 || image.height == 0 ||
            image.rgba.size() != static_cast<size_t>(image.width) * image.height * 4) {
            throw std::runtime_error("the image is empty");
        }
        Texture texture;
        texture.width = static_cast<uint16_t>(image.width);
        texture.height = static_cast<uint16_t>(image.height);
        texture.format = static_cast<uint16_t>(format);
        Image mip = image;
        while (true) {
            texture.mips.push_back(encodeMip(mip, format));
            if ((mip.width == 1 && mip.height == 1) || texture.mips.size() == MAX_MIPS) {
                return texture;
            }
            mip = halved(mip, srgb);
        }
    }

    Resource write(const Texture& texture) {
        const size_t mipCount = std::min(texture.mips.size(), MAX_MIPS);
        if (mipCount == 0) {
            throw std::runtime_error("the texture has no images");
        }
        // The TEXT has the mips from about 128 by 128.
        const double scale = std::floor(std::log2(static_cast<double>(texture.width) * texture.height) / 2.0 - 6.5);
        const size_t textScale = std::min(static_cast<size_t>(std::max(0.0, scale)), mipCount - 1);
        Resource resource;
        resource.text.resize(Field::size);
        size_t end = 0;
        size_t textStart = 0;
        for (size_t mip = 0; mip < mipCount; ++mip) {
            if (mip == textScale) {
                textStart = resource.texd.size();
                resource.videoMemory = static_cast<uint32_t>(end);
            }
            end += texture.mips[mip].size();
            const std::vector<uint8_t> compressed = compressLz4(texture.mips[mip]);
            resource.texd.insert(resource.texd.end(), compressed.begin(), compressed.end());
            writeAt(resource.text, Field::mipEnds + mip * 4, static_cast<uint32_t>(end));
            writeAt(resource.text, Field::compressedMipEnds + mip * 4, static_cast<uint32_t>(resource.texd.size()));
        }
        writeAt<uint16_t>(resource.text, 0, 1);
        writeAt<uint16_t>(resource.text, Field::type, texture.type);
        writeAt(resource.text, Field::dataSize, static_cast<uint32_t>(resource.texd.size() + Field::size));
        writeAt(resource.text, Field::flags, FLAG_LZ4 | FLAG_GAMMA);
        writeAt(resource.text, Field::width, texture.width);
        writeAt(resource.text, Field::height, texture.height);
        writeAt(resource.text, Field::format, texture.format);
        writeAt(resource.text, Field::mipCount, static_cast<uint8_t>(mipCount));
        writeAt(resource.text, Field::interpretAs, texture.interpretAs);
        writeAt(resource.text, Field::atlasOffset, static_cast<uint32_t>(Field::size));
        writeAt<uint8_t>(resource.text, Field::unused, 0xFF);
        writeAt(resource.text, Field::textScale, static_cast<uint8_t>(textScale));
        writeAt(resource.text, Field::textScale + 1, static_cast<uint8_t>(textScale));
        writeAt(resource.text, Field::textMipCount, static_cast<uint8_t>(mipCount - textScale));
        resource.text.insert(
            resource.text.end(), resource.texd.begin() + static_cast<std::ptrdiff_t>(textStart), resource.texd.end());
        return resource;
    }

    void writePng(const Image& image, const std::filesystem::path& path) {
        AbsolutionTexture::writePng({image.width, image.height, image.rgba}, path);
    }

    void writeTga(const Image& image, const std::filesystem::path& path) {
        // Uncompressed 32-bit color with 8 bits of alpha, from the top row.
        std::vector<uint8_t> data{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, static_cast<uint8_t>(image.width),
            static_cast<uint8_t>(image.width >> 8), static_cast<uint8_t>(image.height),
            static_cast<uint8_t>(image.height >> 8), 32, 0x28};
        for (size_t at = 0; at + 4 <= image.rgba.size(); at += 4) {
            data.insert(data.end(), {image.rgba[at + 2], image.rgba[at + 1], image.rgba[at], image.rgba[at + 3]});
        }
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        file.close();
        if (!file) {
            throw std::runtime_error("could not write " + path.string());
        }
    }
} // namespace GlacierTexture
