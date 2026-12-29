#include "../../include/NavKit/util/AbsolutionMaterials.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <utility>

#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/NavKit/util/GlacierBrick.h"
#include "../../include/NavKit/util/HitmanResources.h"
#include "../../include/NavKit/util/Threading.h"

namespace {
    using AbsolutionTexture::MaterialProperties;
    using GlacierMaterial::Blend;
    using GlacierTexture::Format;
    using GlacierTexture::Image;
    using GlacierTexture::Texture;

    constexpr uint32_t CLASS_DECAL = 0x20;

    // The widest and highest image that NavKit carries over.
    constexpr uint32_t MAX_SIDE = 2048;

    // What to make of an Absolution texture.
    struct Recipe {
        enum class Kind {
            Color, // without its alpha
            ColorAndAlpha, // with the alpha of the mask, if there is one
            Normal,
            Specular,
        };
        Kind kind = Kind::Color;
        uint64_t texture = 0;
        uint64_t mask = 0;
        float specularPower = 0;

        [[nodiscard]] std::string name() const {
            const std::string own = AbsolutionPrim::resourceIdName(texture);
            switch (kind) {
            case Kind::ColorAndAlpha:
                return own + "_alpha" + (mask != 0 ? "_" + AbsolutionPrim::resourceIdName(mask) : "");
            case Kind::Normal:
                return own + "_normal";
            case Kind::Specular:
                return own + "_specular_" + std::to_string(std::lround(specularPower));
            default:
                return own;
            }
        }
    };

    struct Material {
        AbsolutionMaterials::Surface surface;
        Recipe diffuse;
        Recipe normal;
        Recipe specular;
        Recipe emissive;
    };

    float number(const MaterialProperties& material, const std::string& name, const float fallback) {
        const auto found = material.numbers.find(name);
        return found == material.numbers.end() || found->second.empty() ? fallback : found->second.front();
    }

    Texture cook(const Recipe& recipe, const std::map<uint64_t, AbsolutionResources::ResourceLocation>& locations) {
        const auto load = [&](const uint64_t id) {
            const auto found = locations.find(id);
            if (found == locations.end()) {
                throw std::runtime_error("it is not in the game's files");
            }
            AbsolutionTexture::Image read = AbsolutionTexture::decode(AbsolutionResources::readResource(found->second));
            Image image{read.width, read.height, std::move(read.rgba)};
            while (std::max(image.width, image.height) > MAX_SIDE) {
                image = GlacierTexture::halved(image, recipe.kind != Recipe::Kind::Normal);
            }
            return image;
        };
        Image image = load(recipe.texture);
        if (recipe.kind == Recipe::Kind::Normal) {
            Texture texture = GlacierTexture::encode(image, Format::BC5, false);
            texture.type = 1;
            return texture;
        }
        if (recipe.kind == Recipe::Kind::Specular) {
            return GlacierTexture::encode(
                AbsolutionMaterials::specularOf(image, recipe.specularPower), Format::BC1, true);
        }
        if (recipe.kind == Recipe::Kind::Color) {
            for (size_t at = 3; at < image.rgba.size(); at += 4) {
                image.rgba[at] = 255;
            }
            return GlacierTexture::encode(image, Format::BC1, true);
        }
        bool hasAlpha = false;
        for (size_t at = 3; at < image.rgba.size() && !hasAlpha; at += 4) {
            hasAlpha = image.rgba[at] < 250;
        }
        if (!hasAlpha && recipe.mask != 0) {
            const Image mask = load(recipe.mask);
            for (uint32_t y = 0; y < image.height; ++y) {
                for (uint32_t x = 0; x < image.width; ++x) {
                    const size_t from = (static_cast<size_t>(y * mask.height / image.height) * mask.width +
                                            x * mask.width / image.width) *
                        4;
                    image.rgba[(static_cast<size_t>(y) * image.width + x) * 4 + 3] = mask.rgba[from];
                    hasAlpha |= mask.rgba[from] < 250;
                }
            }
        }
        return GlacierTexture::encode(image, hasAlpha ? Format::BC3 : Format::BC1, true);
    }
} // namespace

namespace AbsolutionMaterials {
    float glossOf(const float power) {
        // The roughness, and gloss is what is left of it, that spreads a highlight as wide.
        return 1 - std::pow(2.0f / (std::max(power, 0.0f) + 2), 0.25f);
    }

    Image specularOf(const Image& image, const float power) {
        const float share = 8.0f / (std::max(power, 0.0f) + 8);
        Image out = image;
        for (size_t at = 0; at < out.rgba.size(); at += 4) {
            for (size_t channel = 0; channel < 3; ++channel) {
                const float linear = GlacierTexture::toLinear(static_cast<float>(out.rgba[at + channel]) / 255.0f);
                out.rgba[at + channel] = static_cast<uint8_t>(GlacierTexture::toSrgb(linear * share) * 255.0f + 0.5f);
            }
            out.rgba[at + 3] = 255;
        }
        return out;
    }

    Surface surfaceOf(const MaterialProperties& material) {
        Surface result;
        GlacierMaterial::Surface& surface = result.surface;
        const auto first = [&](const std::initializer_list<const char*> names) -> std::string {
            for (const char* name : names) {
                if (material.textures.contains(name)) {
                    return name;
                }
            }
            return "";
        };
        const bool isLit = (material.flags & GlacierMaterial::Material::flagLighting) != 0;
        const bool refracts = !isLit && (material.flags & GlacierMaterial::Material::flagRefraction) != 0;
        const bool cutsOut = (material.flags & GlacierMaterial::Material::flagDiscard) != 0;
        const bool reflects = std::ranges::any_of(material.textures | std::views::keys,
            [](const std::string& name) { return name.starts_with("mapTextureCube"); });
        using Mode = MaterialProperties::Blend;
        const bool adds = material.blend == Mode::Additive || material.blend == Mode::Subtractive;
        // A neon sign is a picture of its tubes that flickers, on glass.
        const bool isNeon = reflects && material.blend != Mode::None && material.textures.contains("mapTexture_01") &&
            material.numbers.contains("AnimateFrame_01_NumFrames");
        if (isNeon) {
            surface.blend = Blend::Additive;
        } else if (adds && !reflects) {
            surface.blend = Blend::Additive;
            result.isLightEffect = true;
        } else if ((material.drawClass & CLASS_DECAL) != 0 && !adds) {
            surface.blend = Blend::Decal;
        } else if (adds || refracts || (material.blend == Mode::Translucent && (reflects || !cutsOut || !isLit))) {
            // What adds a reflection is glass, as is water, which has no picture of its own.
            surface.blend = Blend::Translucent;
        }
        surface.cutsOut = surface.blend == Blend::None && cutsOut;

        // Where several textures are blended, the first is most of the surface.
        surface.diffuse = first({"mapDiffuse_01", "mapDif_01", "mapDiffuseTexturePath", "mapTexture_01",
            "mapTextureAnisotropic_01", "mapEmissive_01"});
        surface.normal = first({"mapTextureNormal_01", "mapNormal_01", "mapBumpTexturePath", "mapTextureNormal_02"});
        surface.specular = first({"mapSpecular_01", "mapSpecularTexturePath"});
        if (surface.diffuse != "mapTexture_01" && surface.blend == Blend::Decal) {
            result.mask = first({"mapTexture_01"});
        }
        if (surface.normal.starts_with("mapNormal")) {
            surface.bump = number(material, "Normal_01_BumpScale", 1);
        } else if (surface.normal.starts_with("mapTextureNormal")) {
            surface.bump = number(material, surface.normal.substr(3) + "_BumpScale", 1);
        }

        constexpr float usualSpecularPower = 20;
        result.specularPower = number(material, "Lighting_01_SpecularPower", usualSpecularPower);
        surface.setGloss(surface.specular.empty() ? GlacierMaterial::plainGloss : glossOf(result.specularPower));

        if (surface.blend == Blend::Translucent) {
            // Glass that adds its reflection to what is behind it, or refracts that, hides little of it.
            constexpr float clearOpacity = 0.25f;
            surface.opacity = adds || refracts ? clearOpacity : 1.0f;
            constexpr float glassGloss = 0.9f;
            if (reflects && surface.specular.empty()) {
                surface.setGloss(glassGloss);
            }
        } else if (surface.blend == Blend::Decal) {
            using Plain = GlacierMaterial::Surface;
            surface.decalParts = Plain::decalColor | (surface.normal.empty() ? 0 : Plain::decalNormal) |
                (surface.specular.empty() ? 0 : Plain::decalSpecular | Plain::decalGloss);
        }
        // The strongest glow of a surface that is lit too: distant trains have 100, for windows of a few pixels.
        constexpr float strongestGlow = 5;
        if (isNeon) {
            surface.emissive = surface.diffuse;
            surface.emissivePower = std::min(number(material, "Multiply_05_V2", 1), strongestGlow);
        } else if (isLit && surface.blend == Blend::None && !surface.cutsOut &&
            material.textures.contains("mapEmissive_01")) {
            surface.emissive = "mapEmissive_01";
            surface.emissivePower = std::min(number(material, "Multiply_01_V2", 1), strongestGlow);
            for (const char* name : {"ColorModulate_03_Color2", "ColorModulate_02_Color2"}) {
                if (const auto found = material.numbers.find(name);
                    found != material.numbers.end() && found->second.size() >= 3) {
                    std::copy_n(found->second.begin(), 3, surface.emissiveColor.begin());
                    break;
                }
            }
        }
        if (surface.diffuse == "mapTexture_01") {
            // An animated picture has its frames in rows and columns, of which HITMAN 3's material shows the first.
            const float columns = std::round(number(material, "UVSelectFrame_01_NumFrameColumns", 1));
            const float rows = std::round(number(material, "UVSelectFrame_01_NumFrameRows", 1));
            surface.transform[0] = 1 / std::max(columns, 1.0f);
            surface.transform[5] = 1 / std::max(rows, 1.0f);
        }
        if (!isLit && surface.blend == Blend::None && !surface.diffuse.empty()) {
            // What isn't lit shows its texture as it is.
            surface.emissive = surface.diffuse;
            surface.emissivePower = 1;
            for (const char* name : {"ColorModulate_01_Color2", "ColorModulate_01_Color1"}) {
                if (const auto found = material.numbers.find(name);
                    found != material.numbers.end() && found->second.size() >= 3) {
                    for (size_t channel = 0; channel < 3; ++channel) {
                        surface.emissiveColor[channel] *= found->second[channel];
                    }
                }
            }
        }
        return result;
    }

    Written writeMod(const std::filesystem::path& absolutionFolder, const std::set<uint64_t>& materials,
        const std::filesystem::path& content) {
        Written result;
        std::filesystem::create_directories(content);
        std::map<uint64_t, Material> read;
        std::map<std::string, Recipe> recipes;
        std::set<uint64_t> textures;
        const auto addRecipe = [&](const Recipe& recipe) {
            if (recipe.texture != 0) {
                recipes.emplace(recipe.name(), recipe);
                textures.insert(recipe.texture);
            }
            if (recipe.mask != 0) {
                textures.insert(recipe.mask);
            }
        };
        for (const auto& [id, location] : AbsolutionResources::findResources(absolutionFolder, materials)) {
            if (location.type != "MATI") {
                continue;
            }
            try {
                const MaterialProperties properties =
                    AbsolutionTexture::readMaterial(AbsolutionResources::readResource(location));
                Material material;
                material.surface = surfaceOf(properties);
                const GlacierMaterial::Surface& surface = material.surface.surface;
                const auto textureOf = [&](const std::string& name) -> uint64_t {
                    const auto found = properties.textures.find(name);
                    return found == properties.textures.end() || found->second >= location.references.size()
                        ? 0
                        : location.references[found->second];
                };
                using Kind = Recipe::Kind;
                const bool usesAlpha = surface.cutsOut || surface.blend != Blend::None;
                material.diffuse = {usesAlpha ? Kind::ColorAndAlpha : Kind::Color, textureOf(surface.diffuse),
                    textureOf(material.surface.mask)};
                material.normal = {Kind::Normal, textureOf(surface.normal)};
                material.specular = {Kind::Specular, textureOf(surface.specular), 0, material.surface.specularPower};
                material.emissive = {surface.emissive == surface.diffuse ? material.diffuse.kind : Kind::Color,
                    textureOf(surface.emissive)};
                for (const Recipe& recipe : {material.diffuse, material.normal, material.specular, material.emissive}) {
                    addRecipe(recipe);
                }
                read.emplace(id, std::move(material));
            } catch (const std::exception& error) {
                result.failures.push_back("material " + AbsolutionPrim::resourceIdName(id) + ": " + error.what());
            }
        }

        const auto locations = AbsolutionResources::findResources(absolutionFolder, textures);
        const std::vector<std::pair<std::string, Recipe>> list(recipes.begin(), recipes.end());
        std::set<std::string> written;
        std::mutex mutex;
        Threading::parallelFor(list.size(), [&](const size_t index) {
            const auto& [name, recipe] = list[index];
            try {
                HitmanResources::writeTexture(GlacierBrick::GAME_HMA, name, cook(recipe, locations), content);
                const std::lock_guard lock(mutex);
                written.insert(name);
            } catch (const std::exception& error) {
                const std::lock_guard lock(mutex);
                result.failures.push_back("texture " + name + ": " + error.what());
            }
        });
        std::ranges::sort(result.failures);
        result.textures = written.size();

        const auto pathOf = [&](const Recipe& recipe, const std::string& fallback) {
            return recipe.texture != 0 && written.contains(recipe.name())
                ? HitmanResources::texturePath(GlacierBrick::GAME_HMA, recipe.name(), "pc_texture")
                : fallback;
        };
        for (auto& [id, material] : read) {
            const std::string name = AbsolutionPrim::resourceIdName(id);
            const std::string path = HitmanResources::materialPath(GlacierBrick::GAME_HMA, name);
            const std::string specular = pathOf(material.specular, HitmanResources::black);
            HitmanResources::writeMaterial(path,
                GlacierMaterial::hitmanMaterial(name, material.surface.surface,
                    {pathOf(material.diffuse, HitmanResources::grey),
                        pathOf(material.normal, HitmanResources::flatNormal), specular,
                        pathOf(material.emissive, HitmanResources::black)}),
                content);
            result.paths[id] = path;
            if (material.surface.isLightEffect) {
                result.lightEffects.insert(id);
            }
        }
        return result;
    }
} // namespace AbsolutionMaterials
