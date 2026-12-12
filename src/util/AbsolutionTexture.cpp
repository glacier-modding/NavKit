// The MATI and TEXT reading here is adapted from HitmanAbsolutionEditor
// (https://github.com/pavledev/HitmanAbsolutionEditor, src/Resources/RenderMaterialInstance.cpp,
// src/Resources/Texture.cpp and include/Glacier/Render), by pavledev, licensed under the GNU General Public License
// v3.0.

#include "../../include/NavKit/util/AbsolutionTexture.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ranges>
#include <stdexcept>
#include <string>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

namespace AbsolutionTexture {
    namespace {
        class Reader {
        public:
            explicit Reader(const std::vector<uint8_t>& data, const char* what) : data(data), what(what) {}

            template <typename T> [[nodiscard]] T read(const size_t offset) const {
                require(offset, sizeof(T));
                T value;
                std::memcpy(&value, data.data() + offset, sizeof(T));
                return value;
            }

            void require(const size_t offset, const size_t size) const {
                if (offset > data.size() || size > data.size() - offset) {
                    throw std::runtime_error(std::string(what) + " data ends early");
                }
            }

            [[nodiscard]] std::string string(const size_t offset) const {
                require(offset, 1);
                const auto* begin = reinterpret_cast<const char*>(data.data() + offset);
                const auto* end = static_cast<const char*>(std::memchr(begin, 0, data.size() - offset));
                if (end == nullptr) {
                    throw std::runtime_error(std::string(what) + " has an unterminated string");
                }
                return {begin, end};
            }

        private:
            const std::vector<uint8_t>& data;
            const char* what;
        };

        // SProperty: lName, a four-character code written as a multi-character literal, lData, lSize and lType.
        constexpr size_t propertySize = 16;
        constexpr uint32_t fourcc(const char (&code)[5]) {
            return static_cast<uint32_t>(code[0]) << 24 | static_cast<uint32_t>(code[1]) << 16 |
                static_cast<uint32_t>(code[2]) << 8 | static_cast<uint32_t>(code[3]);
        }
        constexpr uint32_t propertyTexture = fourcc("TEXT");
        constexpr uint32_t propertyName = fourcc("NAME");
        constexpr uint32_t propertyTextureId = fourcc("TXID");
        constexpr uint32_t propertyBinder = fourcc("BIND");
        constexpr uint32_t propertyRenderState = fourcc("RSTA");
        constexpr uint32_t propertyNumber = fourcc("FLTV");
        constexpr uint32_t propertyColor = fourcc("COLO");
        constexpr uint32_t propertyValue = fourcc("VALU");
        constexpr uint32_t propertyBlends = fourcc("BENA");
        constexpr uint32_t propertyBlendMode = fourcc("BMOD");
        // PROPERTY_TYPE.
        constexpr uint32_t typeFloat = 0;
        constexpr uint32_t typeChar = 1;
        constexpr uint32_t typeUint32 = 2;
        constexpr uint32_t typeList = 3;
        // SRMaterialPropertyList::lPropertyList, after SRMaterialProperties' seven fields, of which lMaterialClassFlags
        // is the third.
        constexpr size_t propertyListField = 28;
        constexpr size_t materialClassFlagsField = 8;
        constexpr size_t drawClassField = 12;
        // SRMaterialProperties::MATERIAL_FLAGS::MF_DISCARD and MF_ALPHA.
        constexpr uint32_t materialDiscard = 16;
        constexpr uint32_t materialAlpha = 8192;
        // How deep a property list may nest, against looping data.
        constexpr int maxPropertyDepth = 16;

        // An SProperty.
        struct Property {
            uint32_t name = 0;
            uint32_t data = 0;
            uint32_t size = 0;
            uint32_t type = 0;

            Property(const Reader& reader, const size_t offset) :
                name(reader.read<uint32_t>(offset)), data(reader.read<uint32_t>(offset + 4)),
                size(reader.read<uint32_t>(offset + 8)), type(reader.read<uint32_t>(offset + 12)) {}

            [[nodiscard]] std::vector<Property> children(const Reader& reader) const {
                std::vector<Property> properties;
                if (type == typeList) {
                    reader.require(data, static_cast<size_t>(size) * propertySize);
                    for (size_t child = 0; child < size; ++child) {
                        properties.emplace_back(reader, data + child * propertySize);
                    }
                }
                return properties;
            }

            [[nodiscard]] uint32_t integer(const Reader& reader) const {
                // A single value is kept in lData itself.
                return size == 1 ? data : reader.read<uint32_t>(data);
            }

            [[nodiscard]] std::vector<float> floats(const Reader& reader) const {
                if (size == 1) {
                    return {std::bit_cast<float>(data)};
                }
                reader.require(data, static_cast<size_t>(size) * sizeof(float));
                std::vector<float> values(size);
                for (size_t index = 0; index < size; ++index) {
                    values[index] = reader.read<float>(data + index * sizeof(float));
                }
                return values;
            }
        };

        struct TextureProperty {
            std::string name;
            uint32_t textureId = 0xFFFFFFFF;
        };

        void collectTextures(
            const Reader& reader, const size_t offset, const int depth, std::vector<TextureProperty>& textures) {
            if (depth > maxPropertyDepth) {
                throw std::runtime_error("MATI properties nest too deeply");
            }
            const uint32_t name = reader.read<uint32_t>(offset);
            const uint32_t data = reader.read<uint32_t>(offset + 4);
            const uint32_t size = reader.read<uint32_t>(offset + 8);
            const uint32_t type = reader.read<uint32_t>(offset + 12);
            if (type != typeList) {
                return;
            }
            reader.require(data, static_cast<size_t>(size) * propertySize);
            TextureProperty texture;
            for (uint32_t child = 0; child < size; ++child) {
                const size_t childOffset = data + static_cast<size_t>(child) * propertySize;
                const uint32_t childName = reader.read<uint32_t>(childOffset);
                const uint32_t childData = reader.read<uint32_t>(childOffset + 4);
                const uint32_t childSize = reader.read<uint32_t>(childOffset + 8);
                const uint32_t childType = reader.read<uint32_t>(childOffset + 12);
                if (name == propertyTexture) {
                    if (childName == propertyName && childType == typeChar) {
                        texture.name = reader.string(childData);
                    } else if (childName == propertyTextureId && childType == typeUint32) {
                        // A single value is kept in lData itself.
                        texture.textureId = childSize == 1 ? childData : reader.read<uint32_t>(childData);
                    }
                }
                collectTextures(reader, childOffset, depth + 1, textures);
            }
            if (name == propertyTexture) {
                textures.push_back(std::move(texture));
            }
        }

        std::string lowerCase(std::string text) {
            std::ranges::transform(text, text.begin(), [](const unsigned char c) { return std::tolower(c); });
            return text;
        }

        // ERenderFormat, as Absolution numbers them: like DXGI_FORMAT up to the 8-bit formats, then shifted.
        enum Format : uint16_t {
            R8G8B8A8_UNORM = 28,
            R8G8B8A8_UNORM_SRGB = 29,
            R8G8_UNORM = 52,
            R8_UNORM = 66,
            A8_UNORM = 70,
            BC1_TYPELESS = 72,
            BC1_UNORM_SRGB = 74,
            BC2_TYPELESS = 75,
            BC2_UNORM_SRGB = 77,
            BC3_TYPELESS = 78,
            BC3_UNORM_SRGB = 80,
            BC4_TYPELESS = 81,
            BC4_SNORM = 83,
            BC5_TYPELESS = 84,
            BC5_SNORM = 86,
            LE_X8R8G8B8_UNORM = 91,
        };

        // ZTextureMap::STextureMapHeader, padded to 32 bytes; the most detailed image follows it.
        namespace HeaderField {
            constexpr size_t flags = 8;
            constexpr size_t width = 12;
            constexpr size_t height = 14;
            constexpr size_t format = 16;
            constexpr size_t interpretAs = 20;
            constexpr size_t dimensions = 21;
            constexpr size_t size = 32;
        } // namespace HeaderField

        using Color = std::array<uint8_t, 4>;

        Color color565(const uint16_t value) {
            const auto expand = [](const uint32_t bits, const uint32_t max) {
                return static_cast<uint8_t>((bits * 255 + max / 2) / max);
            };
            return {expand(value >> 11 & 31, 31), expand(value >> 5 & 63, 63), expand(value & 31, 31), 255};
        }

        Color mix(const Color& a, const Color& b, const uint32_t weightA, const uint32_t weightB) {
            Color result{};
            for (size_t i = 0; i < 3; ++i) {
                result[i] = static_cast<uint8_t>((a[i] * weightA + b[i] * weightB) / (weightA + weightB));
            }
            result[3] = 255;
            return result;
        }

        /// The 16 colors of a BC1 color block. In BC2 and BC3 the block always has four colors.
        std::array<Color, 16> decodeColorBlock(const uint8_t* block, const bool allowTransparent) {
            uint16_t c0;
            uint16_t c1;
            uint32_t indices;
            std::memcpy(&c0, block, 2);
            std::memcpy(&c1, block + 2, 2);
            std::memcpy(&indices, block + 4, 4);
            std::array<Color, 4> palette{color565(c0), color565(c1)};
            if (c0 > c1 || !allowTransparent) {
                palette[2] = mix(palette[0], palette[1], 2, 1);
                palette[3] = mix(palette[0], palette[1], 1, 2);
            } else {
                palette[2] = mix(palette[0], palette[1], 1, 1);
                palette[3] = {0, 0, 0, 0};
            }
            std::array<Color, 16> pixels{};
            for (size_t i = 0; i < 16; ++i) {
                pixels[i] = palette[indices >> (i * 2) & 3];
            }
            return pixels;
        }

        /// The 16 values of a BC3 alpha block, which BC4 and BC5 use for their channels.
        std::array<uint8_t, 16> decodeAlphaBlock(const uint8_t* block) {
            const uint32_t a0 = block[0];
            const uint32_t a1 = block[1];
            std::array<uint8_t, 8> palette{static_cast<uint8_t>(a0), static_cast<uint8_t>(a1)};
            if (a0 > a1) {
                for (uint32_t i = 1; i < 7; ++i) {
                    palette[i + 1] = static_cast<uint8_t>((a0 * (7 - i) + a1 * i) / 7);
                }
            } else {
                for (uint32_t i = 1; i < 5; ++i) {
                    palette[i + 1] = static_cast<uint8_t>((a0 * (5 - i) + a1 * i) / 5);
                }
                palette[6] = 0;
                palette[7] = 255;
            }
            uint64_t indices = 0;
            for (size_t i = 0; i < 6; ++i) {
                indices |= static_cast<uint64_t>(block[2 + i]) << (i * 8);
            }
            std::array<uint8_t, 16> values{};
            for (size_t i = 0; i < 16; ++i) {
                values[i] = palette[indices >> (i * 3) & 7];
            }
            return values;
        }

        void decodeBlocks(const Reader& reader, Image& image, const size_t blockSize,
            void (*decodeBlock)(const uint8_t* block, std::array<Color, 16>& pixels),
            const std::vector<uint8_t>& data) {
            const uint32_t blocksWide = (image.width + 3) / 4;
            const uint32_t blocksHigh = (image.height + 3) / 4;
            reader.require(HeaderField::size, static_cast<size_t>(blocksWide) * blocksHigh * blockSize);
            std::array<Color, 16> pixels{};
            for (uint32_t blockY = 0; blockY < blocksHigh; ++blockY) {
                for (uint32_t blockX = 0; blockX < blocksWide; ++blockX) {
                    const size_t offset =
                        HeaderField::size + (static_cast<size_t>(blockY) * blocksWide + blockX) * blockSize;
                    decodeBlock(data.data() + offset, pixels);
                    for (uint32_t y = 0; y < 4; ++y) {
                        for (uint32_t x = 0; x < 4; ++x) {
                            const uint32_t pixelX = blockX * 4 + x;
                            const uint32_t pixelY = blockY * 4 + y;
                            if (pixelX < image.width && pixelY < image.height) {
                                std::memcpy(&image.rgba[(static_cast<size_t>(pixelY) * image.width + pixelX) * 4],
                                    pixels[y * 4 + x].data(), 4);
                            }
                        }
                    }
                }
            }
        }

        void decodeBc1(const uint8_t* block, std::array<Color, 16>& pixels) {
            pixels = decodeColorBlock(block, true);
        }

        void decodeBc2(const uint8_t* block, std::array<Color, 16>& pixels) {
            pixels = decodeColorBlock(block + 8, false);
            for (size_t i = 0; i < 16; ++i) {
                const uint8_t alpha = block[i / 2] >> (i % 2 * 4) & 15;
                pixels[i][3] = static_cast<uint8_t>(alpha * 17);
            }
        }

        void decodeBc3(const uint8_t* block, std::array<Color, 16>& pixels) {
            pixels = decodeColorBlock(block + 8, false);
            const std::array<uint8_t, 16> alpha = decodeAlphaBlock(block);
            for (size_t i = 0; i < 16; ++i) {
                pixels[i][3] = alpha[i];
            }
        }

        void decodeBc4(const uint8_t* block, std::array<Color, 16>& pixels) {
            const std::array<uint8_t, 16> red = decodeAlphaBlock(block);
            for (size_t i = 0; i < 16; ++i) {
                pixels[i] = {red[i], red[i], red[i], 255};
            }
        }

        void decodeBc5(const uint8_t* block, std::array<Color, 16>& pixels) {
            const std::array<uint8_t, 16> red = decodeAlphaBlock(block);
            const std::array<uint8_t, 16> green = decodeAlphaBlock(block + 8);
            for (size_t i = 0; i < 16; ++i) {
                pixels[i] = {red[i], green[i], 0, 255};
            }
        }
    } // namespace

    std::vector<DiffuseCandidate> diffuseTextureCandidates(const std::vector<uint8_t>& mati) {
        const Reader reader(mati, "MATI");
        const size_t propertyList = reader.read<uint32_t>(reader.read<uint32_t>(0) + propertyListField);
        std::vector<TextureProperty> textures;
        collectTextures(reader, propertyList, 0, textures);
        // A material names its diffuse map in one of three ways: mapDiffuse_01, a name with "diffuse" or "dif" in it,
        // or one of the numbered mapTexture_NN maps, which also hold its masks and detail maps.
        std::vector<std::pair<int, DiffuseCandidate>> ranked;
        for (const TextureProperty& texture : textures) {
            if (texture.textureId == 0xFFFFFFFF) {
                continue;
            }
            const std::string name = lowerCase(texture.name);
            int rank;
            if (name == "mapdiffuse_01") {
                rank = 0;
            } else if (name.find("dif") != std::string::npos) {
                rank = 1;
            } else if (name.starts_with("maptexture_")) {
                rank = 2;
            } else {
                continue;
            }
            ranked.push_back({rank, {texture.textureId, rank < 2}});
            ranked.back().second.name = texture.name;
        }
        std::ranges::stable_sort(ranked, [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second.name < b.second.name;
        });
        std::vector<DiffuseCandidate> candidates;
        for (auto& candidate : ranked | std::views::values) {
            candidates.push_back(std::move(candidate));
        }
        return candidates;
    }

    bool usesAlpha(const std::vector<uint8_t>& mati) {
        const Reader reader(mati, "MATI");
        const uint32_t flags = reader.read<uint32_t>(reader.read<uint32_t>(0) + materialClassFlagsField);
        return (flags & (materialDiscard | materialAlpha)) != 0;
    }

    MaterialProperties readMaterial(const std::vector<uint8_t>& mati) {
        const Reader reader(mati, "MATI");
        const size_t header = reader.read<uint32_t>(0);
        MaterialProperties material;
        material.flags = reader.read<uint32_t>(header + materialClassFlagsField);
        material.drawClass = reader.read<uint32_t>(header + drawClassField);
        // The instance has a list that binds the shader's render states, textures, numbers and colors.
        const Property instance(reader, reader.read<uint32_t>(header + propertyListField));
        for (const Property& binder : instance.children(reader)) {
            if (binder.name != propertyBinder) {
                continue;
            }
            for (const Property& binding : binder.children(reader)) {
                std::string name;
                std::string blendMode;
                bool blends = false;
                uint32_t texture = 0xFFFFFFFF;
                std::vector<float> values;
                for (const Property& field : binding.children(reader)) {
                    if (field.name == propertyName && field.type == typeChar) {
                        name = reader.string(field.data);
                    } else if (field.name == propertyBlendMode && field.type == typeChar) {
                        blendMode = reader.string(field.data);
                    } else if (field.name == propertyBlends && field.type == typeUint32) {
                        blends = field.integer(reader) != 0;
                    } else if (field.name == propertyTextureId && field.type == typeUint32) {
                        texture = field.integer(reader);
                    } else if (field.name == propertyValue && field.type == typeFloat) {
                        values = field.floats(reader);
                    }
                }
                if (binding.name == propertyRenderState && blends) {
                    using enum MaterialProperties::Blend;
                    material.blend = blendMode == "ADD" ? Additive : blendMode == "SUB" ? Subtractive : Translucent;
                } else if (binding.name == propertyTexture && texture != 0xFFFFFFFF) {
                    material.textures.emplace(name, texture);
                } else if (binding.name == propertyNumber || binding.name == propertyColor) {
                    material.numbers.emplace(name, std::move(values));
                }
            }
        }
        return material;
    }

    TextureHeader readHeader(const std::vector<uint8_t>& text) {
        const Reader reader(text, "TEXT");
        TextureHeader header;
        header.flags = reader.read<uint32_t>(HeaderField::flags);
        header.width = reader.read<uint16_t>(HeaderField::width);
        header.height = reader.read<uint16_t>(HeaderField::height);
        header.format = reader.read<uint16_t>(HeaderField::format);
        header.interpretAs = reader.read<uint8_t>(HeaderField::interpretAs);
        header.dimensions = reader.read<uint8_t>(HeaderField::dimensions);
        return header;
    }

    bool TextureHeader::isColorMap() const {
        return interpretAs == interpretAsColor && dimensions == dimensions2d && (flags & flagGamma) != 0;
    }

    Image decode(const std::vector<uint8_t>& text) {
        const Reader reader(text, "TEXT");
        Image image;
        image.width = reader.read<uint16_t>(HeaderField::width);
        image.height = reader.read<uint16_t>(HeaderField::height);
        const uint16_t format = reader.read<uint16_t>(HeaderField::format);
        if (image.width == 0 || image.height == 0) {
            throw std::runtime_error("TEXT has no image");
        }
        const size_t pixelCount = static_cast<size_t>(image.width) * image.height;
        image.rgba.resize(pixelCount * 4);

        if (format >= BC1_TYPELESS && format <= BC1_UNORM_SRGB) {
            decodeBlocks(reader, image, 8, decodeBc1, text);
        } else if (format >= BC2_TYPELESS && format <= BC2_UNORM_SRGB) {
            decodeBlocks(reader, image, 16, decodeBc2, text);
        } else if (format >= BC3_TYPELESS && format <= BC3_UNORM_SRGB) {
            decodeBlocks(reader, image, 16, decodeBc3, text);
        } else if (format >= BC4_TYPELESS && format <= BC4_SNORM) {
            decodeBlocks(reader, image, 8, decodeBc4, text);
        } else if (format >= BC5_TYPELESS && format <= BC5_SNORM) {
            decodeBlocks(reader, image, 16, decodeBc5, text);
        } else if (format == R8G8B8A8_UNORM || format == R8G8B8A8_UNORM_SRGB) {
            reader.require(HeaderField::size, pixelCount * 4);
            std::memcpy(image.rgba.data(), text.data() + HeaderField::size, pixelCount * 4);
        } else if (format == LE_X8R8G8B8_UNORM) {
            reader.require(HeaderField::size, pixelCount * 4);
            for (size_t i = 0; i < pixelCount; ++i) {
                const uint8_t* pixel = text.data() + HeaderField::size + i * 4;
                image.rgba[i * 4] = pixel[2];
                image.rgba[i * 4 + 1] = pixel[1];
                image.rgba[i * 4 + 2] = pixel[0];
                image.rgba[i * 4 + 3] = 255;
            }
        } else if (format == R8G8_UNORM) {
            reader.require(HeaderField::size, pixelCount * 2);
            for (size_t i = 0; i < pixelCount; ++i) {
                image.rgba[i * 4] = text[HeaderField::size + i * 2];
                image.rgba[i * 4 + 1] = text[HeaderField::size + i * 2 + 1];
                image.rgba[i * 4 + 2] = 0;
                image.rgba[i * 4 + 3] = 255;
            }
        } else if (format == R8_UNORM || format == A8_UNORM) {
            reader.require(HeaderField::size, pixelCount);
            for (size_t i = 0; i < pixelCount; ++i) {
                const uint8_t value = text[HeaderField::size + i];
                image.rgba[i * 4] = image.rgba[i * 4 + 1] = image.rgba[i * 4 + 2] = format == A8_UNORM ? 255 : value;
                image.rgba[i * 4 + 3] = format == A8_UNORM ? value : 255;
            }
        } else {
            throw std::runtime_error("TEXT has format " + std::to_string(format) + ", which NavKit does not read");
        }
        return image;
    }

    void writePng(const Image& image, const std::filesystem::path& path) {
        if (image.rgba.size() != static_cast<size_t>(image.width) * image.height * 4 || image.width == 0) {
            throw std::runtime_error("Cannot write an empty image to " + path.string());
        }
        int length = 0;
        unsigned char* png = stbi_write_png_to_mem(image.rgba.data(), static_cast<int>(image.width * 4),
            static_cast<int>(image.width), static_cast<int>(image.height), 4, &length);
        if (png == nullptr) {
            throw std::runtime_error("Could not encode " + path.string());
        }
        FILE* file = nullptr;
#ifdef _WIN32
        _wfopen_s(&file, path.wstring().c_str(), L"wb");
#else
        file = std::fopen(path.string().c_str(), "wb");
#endif
        const bool written =
            file != nullptr && std::fwrite(png, 1, static_cast<size_t>(length), file) == static_cast<size_t>(length);
        if (file != nullptr) {
            std::fclose(file);
        }
        STBIW_FREE(png);
        if (!written) {
            throw std::runtime_error("Could not write " + path.string());
        }
    }
} // namespace AbsolutionTexture
