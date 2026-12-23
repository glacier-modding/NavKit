#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

/// 007 First Light's and HITMAN World of Assassination's material instances (MATI), and those of HITMAN's that NavKit
/// makes of First Light's.
namespace GlacierMaterial {
    /// A property of a material: textures, or numbers. A layered material, such as a terrain's, has a value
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
        static constexpr uint32_t flagRefraction = 0x02;
        // How the material is drawn over what is behind it
        static constexpr uint32_t classTranslucent = 0x02;
        static constexpr uint32_t classAdditive = 0x04;
        static constexpr uint32_t classDecal = 0x10;

        uint32_t flags = 0;
        uint32_t drawClass = 0;
        /// What a decal changes of the surface under it, as Surface::decalColor and so on.
        uint32_t decalParts = 0;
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

    /// Reads a HITMAN 3 MATI whose references, in order, are @p references. Throws std::runtime_error when it is
    /// malformed.
    Material parseHitman(const std::vector<uint8_t>& mati, const std::vector<std::string>& references);

    /// How a surface is drawn over what is behind it.
    enum class Blend {
        None,
        Translucent, // glass
        Additive, // light
        Decal, // on the surface under it
    };

    /// The marble of First Light's statues, whose textures are masks: its shader makes its color and gloss of them. The
    /// textures are hashes.
    struct Marble {
        /// The veins, which repeat: how bright they are in red, and how much they darken the dirt in green.
        std::string veins;
        /// Where the statue is dirty, reflects and is greasy: red, green and blue.
        std::string mask;
        /// How rough the marble is, in red. Repeats as the veins do.
        std::string roughness;
        /// The texture coordinate transform of what repeats, by rows of which the third number is the offset.
        std::array<float, 8> transform{1, 0, 0, 0, 0, 1, 0, 0};
        /// Colors, in sRGB.
        std::array<float, 3> color{1, 1, 1};
        std::array<float, 3> dirtColor{1, 1, 1};
        float brightness = 0.5f; // 0.5 leaves the color as it is
        float dirt = 0;
        float minRoughness = 0;
        float maxRoughness = 1;
        float dirtRoughness = 1;
        float greaseRoughness = 0;

        /// What it looks like where its textures are these colors: a color as linear light, how much it reflects, as
        /// First Light's specular, and its roughness.
        struct Look {
            std::array<float, 3> color{};
            float specular = 0;
            float roughness = 0;
        };
        [[nodiscard]] Look at(const std::array<float, 4>& veinsTexel, const std::array<float, 4>& maskTexel,
            const std::array<float, 4>& roughnessTexel) const;
    };

    /// The paint of cars, aircraft and other vehicles, whose textures are masks: the shaders of both games make its
    /// color and gloss of them. The textures are hashes, empty for one there is none of.
    struct VehiclePaint {
        enum class Kind {
            Car, // has a livery, and dirt that is painted on the vehicle's own texture coordinates
            Vehicle, // may have a second paint, and its dirt is projected on it from the sides
            Aircraft, // as Vehicle, with a livery instead of the second paint
        };
        /// What a part of the vehicle is coated with.
        struct Coat {
            std::array<float, 3> color{}; // in sRGB
            float brightness = 1; // what the color is multiplied by, as light
            std::array<float, 3> reflectance{}; // in sRGB
            float gloss = 0;
        };
        Kind kind = Kind::Car;
        /// Where the vehicle is worn, hollow and in the light: red, green and alpha.
        std::string wear;
        /// Which part is painted, chrome, plastic and chassis: red, green, blue and alpha.
        std::string parts;
        /// Where the livery has its second, third and fourth paint: red, green and blue.
        std::string livery;
        std::string dirt;
        std::string smudges; // of a Vehicle and an Aircraft; a Car's are in the blue of its dirt
        /// The texture coordinate transform of a Car's dirt, by rows of which the third number is the offset.
        std::array<float, 8> dirtTransform{1, 0, 0, 0, 0, 1, 0, 0};
        std::array<Coat, 4> paints;
        /// Whether what is less than half red in parts has the second paint, as a Vehicle's.
        bool hasSecondPaint = false;
        Coat chrome;
        Coat plastic;
        Coat chassis;
        Coat dirtCoat;
        float edgeWear = 0;
        float edgeSharpness = 1;
        float dirtBase = 0; // how dirty it is everywhere
        float dirtInHollows = 0; // how much dirtier a Car's hollows are
        float dirtContrast = 1;
        float dirtSharpness = 1;
        float dirtPower = 1;
        float dirtOffEdges = 0; // how much cleaner the edges are
        float smudge = 0; // how much the smudges take of the gloss
        float smudgeBase = 0;
        float smudgeContrast = 1;
        float smudgeSharpness = 1;
        float smudgePower = 1;

        /// What it looks like where its textures are these colors: the light it scatters and reflects, and its gloss.
        struct Look {
            std::array<float, 3> color{};
            std::array<float, 3> specular{};
            float gloss = 0;
        };
        using Texel = std::array<float, 4>;
        [[nodiscard]] Look at(const Texel& wearTexel, const Texel& partsTexel, const Texel& liveryTexel,
            const Texel& dirtTexel, const Texel& smudgesTexel) const;
    };

    /// The inside of a vehicle, which has no color texture: its colors are numbers, and the meshes' vertex colors say
    /// which of four is where. This is the first one, which the others are painted on.
    struct VehicleInterior {
        std::array<float, 3> color{}; // in sRGB
        float brightness = 0.5f; // 0.5 leaves the color as it is
        /// The hash of its surface: a normal map in red and green, how much it reflects in blue and its gloss in alpha.
        std::string surface;
        float minGloss = 0;
        float maxGloss = 1;
    };

    /// What a surface of a material looks like, as far as NavKit carries it over. The textures are hashes,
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
        Blend blend = Blend::None;
        /// How much a translucent surface hides, times its diffuse texture's alpha.
        float opacity = 1;
        /// What a translucent surface's specular color is multiplied by.
        float specularScale = 1;
        /// What a decal changes of the surface under it.
        static constexpr uint32_t decalColor = 0x01;
        static constexpr uint32_t decalNormal = 0x02;
        static constexpr uint32_t decalSpecular = 0x04;
        static constexpr uint32_t decalGloss = 0x08;
        static constexpr uint32_t decalEmissive = 0x10;
        uint32_t decalParts = 0;
        /// The light the surface gives off: a texture, times a color and a power. Empty when it gives off none.
        std::string emissive;
        std::array<float, 3> emissiveColor{1, 1, 1};
        float emissivePower = 0;
        std::array<float, 3> color{1, 1, 1};
        /// What the color is multiplied by: 0.5 leaves it as it is.
        float brightness = 0.5f;
        float minGloss = 0;
        float maxGloss = 1;
        float bump = 1;
        /// What to paint the color and gloss of, instead of the diffuse and specular textures.
        std::optional<Marble> marble;
        std::optional<VehiclePaint> vehiclePaint;
        std::optional<VehicleInterior> vehicleInterior;
        /// The 2 by 4 texture coordinate transform, by rows.
        std::array<float, 8> transform{1, 0, 0, 0, 0, 1, 0, 0};

        void setGloss(const float gloss) {
            minGloss = maxGloss = gloss;
        }
    };

    /// The gloss of a surface that has no specular texture. HITMAN's black texture has a gloss of 1, which would make
    /// the surface a mirror.
    constexpr float plainGloss = 0.2f;

    /// How much stronger a surface glows in a HITMAN 3 material than in First Light, whose exposure is for dimmer
    /// light, as NavKit's brick makes First Light's lamps, and the strongest glow, as in HITMAN 3's own materials.
    constexpr float glowScale = 30.0f;
    constexpr float strongestGlow = 1000.0f;

    Surface surfaceOf(const Material& material);

    /// Whether @p material only adds light to what is behind it, such as a glow or a beam. First Light's shaders fade
    /// these by the distance, the angle and the depth behind them, which HITMAN's don't: there they are solid.
    bool isLightEffect(const Material& material);

    /// A layer of a terrain's material. Its texture repeats by @p transform of the metres on the ground.
    struct Layer {
        std::string baseColor;
        std::array<float, 3> color{1, 1, 1};
        float brightness = 0.5f;
        std::array<float, 8> transform{1, 0, 0, 0, 0, 1, 0, 0};
    };

    /// How a HITMAN material is drawn.
    struct HitmanRenderState {
        bool isBlended = false; // with what is behind it, as glass and glows are
        bool isTwoSided = false; // rather than only from the front
    };

    HitmanRenderState hitmanRenderState(const std::vector<uint8_t>& mati);

    /// The layers of a terrain's material; none when it is no layered material.
    std::vector<Layer> layersOf(const Material& material);

    /// A HITMAN 3 MATI with its references, as hashes or IOI paths, each with its flag, in order.
    struct HitmanMaterial {
        std::vector<uint8_t> data;
        std::vector<std::pair<std::string, std::string>> references;
    };

    /// The textures of a HITMAN 3 material, as IOI paths or hashes.
    struct HitmanTextures {
        std::string diffuse;
        std::string normal;
        std::string specular;
        std::string emissive;
    };

    /// A HITMAN 3 material named @p name that draws @p surface with @p textures. It uses a shader that all HITMAN 3
    /// scenes have loaded. A surface that is cut out doesn't glow, as HITMAN 3 has no such plain shader.
    HitmanMaterial hitmanMaterial(const std::string& name, const Surface& surface, const HitmanTextures& textures);
} // namespace GlacierMaterial
