#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

/// 007 First Light's material instances (MATI), and HITMAN World of Assassination's that NavKit makes of them.
namespace GlacierMaterial {
    /// A property of a First Light material: textures, or numbers. A layered material, such as a terrain's, has a value
    /// for each layer.
    struct Property {
        /// The hashes of the textures; empty for one the material doesn't have.
        std::vector<std::string> textures;
        bool isNormalMap = false;
        std::vector<float> values;
    };

    struct Material {
        // SRMaterialProperties::MATERIAL_FLAGS
        static constexpr uint32_t flagLighting = 0x04;
        static constexpr uint32_t flagDiscard = 0x10;

        uint32_t flags = 0;
        /// By their names in lower case, as First Light's materials write some either way.
        std::map<std::string, Property> properties;

        [[nodiscard]] const Property* find(const std::string& name) const;
        [[nodiscard]] float number(const std::string& name, float fallback) const;
        [[nodiscard]] bool cutsOut() const {
            return (flags & flagDiscard) != 0;
        }
    };

    /// Reads a First Light MATI whose references, in order, are @p references. Throws std::runtime_error when it is
    /// malformed.
    Material parseFirstLight(const std::vector<uint8_t>& mati, const std::vector<std::string>& references);

    /// What a surface of a First Light material looks like, as far as NavKit carries it over. The textures are hashes,
    /// empty for one there is none of.
    struct Surface {
        std::string diffuse;
        std::string normal;
        /// HITMAN's specular color and, in its alpha, gloss, or First Light's specular, roughness and metallic.
        std::string specular;
        /// Whether diffuse is a base color and specular First Light's specular, roughness and metallic.
        bool isMetallic = false;
        /// Whether the pixels with little alpha are not drawn.
        bool cutsOut = false;
        /// Whether First Light blends it with what is behind it, as glass and decals. NavKit has no shader for that, so
        /// it is cut out.
        bool isBlended = false;
        std::array<float, 3> color{1, 1, 1};
        /// What the color is multiplied by: 0.5 leaves it as it is.
        float brightness = 0.5f;
        float minGloss = 0;
        float maxGloss = 1;
        float bump = 1;
        /// The 2 by 4 texture coordinate transform, by rows.
        std::array<float, 8> transform{1, 0, 0, 0, 0, 1, 0, 0};
    };

    Surface surfaceOf(const Material& material);

    /// A layer of a terrain's material. Its texture repeats by @p transform of the metres on the ground.
    struct Layer {
        std::string baseColor;
        std::array<float, 3> color{1, 1, 1};
        float brightness = 0.5f;
        std::array<float, 8> transform{1, 0, 0, 0, 0, 1, 0, 0};
    };

    /// The layers of a terrain's material; none when it is no layered material.
    std::vector<Layer> layersOf(const Material& material);

    /// A HITMAN 3 MATI with its references, as hashes or IOI paths, each with its flag, in order.
    struct HitmanMaterial {
        std::vector<uint8_t> data;
        std::vector<std::pair<std::string, std::string>> references;
    };

    /// A HITMAN 3 material named @p name that draws @p surface with the textures @p diffuse, @p normal and
    /// @p specular, as IOI paths or hashes. It uses a shader that all HITMAN 3 scenes have loaded.
    HitmanMaterial hitmanMaterial(const std::string& name, const Surface& surface, const std::string& diffuse,
        const std::string& normal, const std::string& specular);
} // namespace GlacierMaterial
