#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

/// Hitman: Absolution's materials (MATI) and textures (TEXT), as far as NavKit needs them to texture the GLBs of PRIMs:
/// which texture a material draws as its diffuse color, and that texture's most detailed image.
///
/// The formats are adapted from HitmanAbsolutionEditor (https://github.com/pavledev/HitmanAbsolutionEditor,
/// src/Resources/RenderMaterialInstance.cpp and Texture.cpp), by pavledev, licensed under the GNU General Public
/// License v3.0.
namespace AbsolutionTexture {
    /// A texture of a material that may be its diffuse map.
    struct DiffuseCandidate {
        /// Which of the material's resource references the texture is.
        uint32_t reference = 0;
        /// Whether the property is named for a diffuse map, rather than being one of the numbered maps.
        bool named = false;
        std::string name;
    };

    /// The material's textures that may be its diffuse map, most likely first: its "mapDiffuse_01", then those named
    /// for a diffuse map, then its numbered "mapTexture_NN" maps, which also hold masks and detail maps; the first of
    /// those that is a color map (see TextureHeader::isColorMap) is taken to be the diffuse map. Normal, cube and
    /// specular maps are left out. Throws std::runtime_error when the data is not a material or ends early.
    std::vector<DiffuseCandidate> diffuseTextureCandidates(const std::vector<uint8_t>& mati);

    /// Whether the material cuts out or blends by its texture's alpha: its SRMaterialProperties::MATERIAL_FLAGS
    /// include MF_DISCARD or MF_ALPHA. Throws std::runtime_error when the data is not a material or ends early.
    bool usesAlpha(const std::vector<uint8_t>& mati);

    /// A material's properties, as far as NavKit needs them to make a HITMAN 3 material of it.
    struct MaterialProperties {
        /// How the material is drawn over what is behind it.
        enum class Blend { None, Translucent, Additive, Subtractive };

        // As GlacierMaterial::Material's flags and classes.
        uint32_t flags = 0;
        uint32_t drawClass = 0;
        Blend blend = Blend::None;
        /// Which of the material's resource references each texture is, by the property's name. Leaves out those the
        /// material has none for.
        std::map<std::string, uint32_t> textures;
        /// The numbers and colors, by the property's name.
        std::map<std::string, std::vector<float>> numbers;
    };

    /// Throws std::runtime_error when the data is not a material or ends early.
    MaterialProperties readMaterial(const std::vector<uint8_t>& mati);

    /// The fields of a texture's header that say what it holds.
    struct TextureHeader {
        // ZTextureMap::ETextureFlags::TEXF_GAMMA, EInterpretAs::INTERPRET_AS_COLOR and EDimensions::DIMENSIONS_2D.
        static constexpr uint32_t flagGamma = 8;
        static constexpr uint8_t interpretAsColor = 0;
        static constexpr uint8_t dimensions2d = 0;

        uint32_t flags = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        uint16_t format = 0;
        uint8_t interpretAs = 0;
        uint8_t dimensions = 0;

        /// A gamma-corrected 2D color image, as diffuse maps are, rather than a normal map, a mask or a cube map.
        [[nodiscard]] bool isColorMap() const;
    };

    /// Throws std::runtime_error when the data is too short for a texture header.
    TextureHeader readHeader(const std::vector<uint8_t>& text);

    /// An image of 8-bit red, green, blue and alpha values, row by row from the top.
    struct Image {
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint8_t> rgba;
    };

    /// The texture's most detailed image. Reads BC1 to BC5 compressed textures and 8-bit uncompressed ones. Throws
    /// std::runtime_error when the data is not a texture, ends early, or has a format it does not read.
    Image decode(const std::vector<uint8_t>& text);

    /// Writes the image as a PNG. Throws std::runtime_error when it cannot be written.
    void writePng(const Image& image, const std::filesystem::path& path);
} // namespace AbsolutionTexture
