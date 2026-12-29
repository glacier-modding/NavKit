#include "../../include/NavKit/util/GlacierMaterial.h"
#include "../../include/NavKit/util/GlacierTexture.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {
    using GlacierMaterial::Blend;
    using GlacierMaterial::Layer;
    using GlacierMaterial::Marble;
    using GlacierMaterial::Material;
    using GlacierMaterial::Property;
    using GlacierMaterial::Surface;
    using GlacierMaterial::VehicleInterior;
    using GlacierMaterial::VehiclePaint;

    std::string lowerCase(std::string text) {
        std::ranges::transform(
            text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    template <typename T> T readAt(const std::vector<uint8_t>& data, const size_t offset) {
        if (offset > data.size() || data.size() - offset < sizeof(T)) {
            throw std::runtime_error("the MATI ends too early");
        }
        T value;
        std::memcpy(&value, data.data() + offset, sizeof(T));
        return value;
    }

    // The kinds of property a First Light MATI has; the others are numbers.
    constexpr uint32_t KIND_TEXTURE = 0;
    constexpr uint32_t KIND_INTEGER = 6;

    // One of a First Light MATI's properties: its name's offset in the names, its kind and where its values are.
    struct RawProperty {
        uint16_t name;
        uint32_t kind;
        size_t data;
        size_t words;
    };

    std::optional<std::string> textureOf(const Material& material, const std::string& name) {
        const Property* property = material.find(name);
        if (property == nullptr || property->textures.empty() || property->textures.front().empty()) {
            return std::nullopt;
        }
        return property->textures.front();
    }

    std::string firstTexture(const Material& material, const std::vector<std::string>& names, const bool normalMap) {
        for (const std::string& name : names) {
            if (const std::optional<std::string> texture = textureOf(material, name);
                texture && material.find(name)->isNormalMap == normalMap) {
                return *texture;
            }
        }
        return "";
    }

    template <size_t Size>
    void setValues(std::array<float, Size>& target, const Property* property, const size_t first = 0) {
        if (property != nullptr && property->values.size() >= first + Size) {
            std::copy_n(property->values.begin() + static_cast<std::ptrdiff_t>(first), Size, target.begin());
        }
    }

    // First Light's ground and its other metallic materials name a property by the layer or part it is for, and what
    // it is: mapTex_Basecolor, mapRED_Tex_Basecolor, mapc0_Tex_Basecolor.
    constexpr const char* BASE_COLOR = "tex_basecolor";

    std::optional<std::string> metallicPrefix(const Material& material) {
        std::optional<std::string> prefix;
        for (const auto& [name, property] : material.properties) {
            if (name.starts_with("map") && name.ends_with(BASE_COLOR) && !property.textures.empty() &&
                !property.textures.front().empty()) {
                std::string found = name.substr(3, name.size() - 3 - std::strlen(BASE_COLOR));
                if (!prefix || found.size() < prefix->size()) {
                    prefix = std::move(found);
                }
            }
        }
        return prefix;
    }

    // The marble shader is told by its dirt, which the game spells so.
    std::optional<Marble> marbleOf(const Material& material) {
        const std::optional<std::string> veins = textureOf(material, "mapTexture2D_01");
        const std::optional<std::string> mask = textureOf(material, "mapTexture2D_02");
        const std::optional<std::string> roughness = textureOf(material, "mapTexture2D_03");
        if (material.find("DirtAmmount") == nullptr || !veins || !mask || !roughness) {
            return std::nullopt;
        }
        Marble marble{*veins, *mask, *roughness};
        setValues(marble.transform, material.find("gm_mTransform2D_01"));
        setValues(marble.color, material.find("ConstantColorRGB_03_Value"));
        setValues(marble.dirtColor, material.find("DirtColor"));
        marble.brightness = material.number("BaseColor", marble.brightness);
        marble.dirt = material.number("DirtAmmount", marble.dirt);
        marble.minRoughness = material.number("ConstantVector1D_06_Value", marble.minRoughness);
        marble.maxRoughness = material.number("ConstantVector1D_07_Value", marble.maxRoughness);
        marble.dirtRoughness = material.number("DirtRoughness", marble.dirtRoughness);
        marble.greaseRoughness = material.number("RoughnessGrease", marble.greaseRoughness);
        return marble;
    }

    VehiclePaint::Coat coatOf(const Material& material, const std::string& color, const std::string& reflectance,
        const std::string& gloss, const std::string& brightness = "") {
        VehiclePaint::Coat coat;
        setValues(coat.color, material.find("ConstantColorRGB_" + color + "_Value"));
        setValues(coat.reflectance, material.find("ConstantColorRGB_" + reflectance + "_Value"));
        coat.gloss = material.number("ConstantVector1D_" + gloss + "_Value", 0);
        coat.brightness = brightness.empty() ? 1 : material.number("ConstantVector1D_" + brightness + "_Value", 1);
        return coat;
    }

    // The properties of the vehicles' shaders have no names of their own, so they are told by which there are: no other
    // shader of either game has these together.
    std::optional<VehiclePaint> vehiclePaintOf(const Material& material) {
        const auto hasAll = [&](const std::initializer_list<const char*> names) {
            return std::ranges::all_of(names, [&](const char* name) { return material.find(name) != nullptr; });
        };
        const auto number = [&](const std::string& index, const float fallback) {
            return material.number("ConstantVector1D_" + index + "_Value", fallback);
        };
        const bool isCar = hasAll({"LOD_SpecColor", "ConstantColorRGB_18_Value", "ConstantColorRGB_19_Value",
            "ConstantColorRGB_20_Value", "ConstantColorRGB_25_Value", "mapTexture2D_04"});
        const bool isVehicle = hasAll({"BoxMap_01_Scale", "ConstantColorRGB_11_Value", "ConstantVector1D_05_Value",
            "ConstantVector1D_12_Value", "ConstantVector1D_18_Value", "ConstantVector1D_20_Value",
            "ConstantVector3D_01_Value", "mapTexture2D_04"});
        const std::optional<std::string> wear = textureOf(material, "mapTexture2D_01");
        const std::optional<std::string> parts = textureOf(material, "mapTexture2D_03");
        if ((!isCar && !isVehicle) || !wear || !parts) {
            return std::nullopt;
        }
        VehiclePaint paint;
        paint.wear = *wear;
        paint.parts = *parts;
        paint.dirt = textureOf(material, "mapTexture2D_02").value_or("");
        paint.edgeWear = number("19", 0);
        paint.dirtBase = number("10", 0);
        if (isCar) {
            paint.livery = textureOf(material, "mapTexture2D_04").value_or("");
            setValues(paint.dirtTransform, material.find("gm_mTransform2D_01"));
            paint.paints = {coatOf(material, "01", "05", "01", "05"), coatOf(material, "20", "23", "01"),
                coatOf(material, "19", "24", "01"), coatOf(material, "18", "25", "01")};
            paint.chrome = coatOf(material, "02", "06", "02");
            paint.plastic = coatOf(material, "03", "07", "03");
            paint.chassis = coatOf(material, "04", "08", "04");
            paint.dirtCoat = coatOf(material, "09", "", "08");
            paint.dirtInHollows = number("23", 0);
            paint.dirtContrast = number("06", 1);
            paint.smudge = number("14", 0);
            return paint;
        }
        paint.smudges = textureOf(material, "mapTexture2D_04").value_or("");
        const bool isAircraft = material.find("ConstantColorRGB_15_Value") != nullptr;
        if (isAircraft) {
            paint.kind = VehiclePaint::Kind::Aircraft;
            paint.livery = textureOf(material, "mapTexture2D_05").value_or("");
            paint.paints = {coatOf(material, "15", "05", "01", "23"), coatOf(material, "01", "16", "01", "05"),
                coatOf(material, "13", "17", "01", "21"), coatOf(material, "14", "18", "01", "22")};
        } else {
            paint.kind = VehiclePaint::Kind::Vehicle;
            paint.hasSecondPaint = material.find("ConstantColorRGB_10_Value") != nullptr;
            paint.paints[0] = coatOf(material, "01", "05", "01", "05");
            paint.paints[1] = coatOf(material, "10", "05", "01", "27");
        }
        paint.chrome = coatOf(material, "02", "06", "02", isAircraft ? "26" : "");
        paint.plastic = coatOf(material, "03", "07", "03", isAircraft ? "25" : "");
        paint.chassis = coatOf(material, "04", "08", "04", isAircraft ? "24" : "");
        paint.dirtCoat = coatOf(material, "09", "11", "08");
        paint.edgeSharpness = number("20", 1);
        paint.dirtContrast = number("11", 1);
        paint.dirtSharpness = number("13", 1);
        paint.dirtPower = number("17", 1);
        paint.dirtOffEdges = number("18", 0);
        paint.smudge = number("12", 0);
        paint.smudgeBase = number("07", 0);
        paint.smudgeContrast = number("15", 1);
        paint.smudgeSharpness = number("14", 1);
        paint.smudgePower = number("16", 1);
        return paint;
    }

    std::optional<VehicleInterior> vehicleInteriorOf(const Material& material) {
        const std::optional<std::string> surface = textureOf(material, "mapTexture2DCompoundNormal_02");
        for (const char* name : {"mapTexture2DCompoundNormal_01", "mapTexture2DCompoundNormal_03", "Multiply_22_V2",
                 "ConstantColorRGB_05_Value", "ConstantVector1D_09_Value", "ConstantVector1D_12_Value",
                 "ConstantVector1D_16_Value"}) {
            if (material.find(name) == nullptr) {
                return std::nullopt;
            }
        }
        if (!surface) {
            return std::nullopt;
        }
        VehicleInterior interior;
        interior.surface = *surface;
        setValues(interior.color, material.find("ConstantColorRGB_01_Value"));
        interior.brightness = material.number("ConstantVector1D_12_Value", interior.brightness);
        interior.minGloss = material.number("ConstantVector1D_01_Value", interior.minGloss);
        interior.maxGloss = material.number("ConstantVector1D_02_Value", interior.maxGloss);
        return interior;
    }

    float saturate(const float value) {
        return std::clamp(value, 0.0f, 1.0f);
    }

    // value / divisor from 0 to 1, as a shader has it when the divisor is 0.
    float saturatedRatio(const float value, const float divisor) {
        if (divisor == 0) {
            return value > 0 ? 1.0f : 0.0f;
        }
        return saturate(value / divisor);
    }

    // An entry of the property tree of a HITMAN 3 MATI, as TreeWriter writes them.
    struct TreeEntry {
        std::string tag;
        uint32_t value = 0;
        uint32_t count = 0;
        uint32_t type = 0;
    };

    std::vector<TreeEntry> readTree(const std::vector<uint8_t>& mati, const size_t offset, const size_t count) {
        constexpr size_t entrySize = 16;
        if (offset > mati.size() || count > (mati.size() - offset) / entrySize) {
            throw std::runtime_error("the MATI ends too early");
        }
        std::vector<TreeEntry> entries;
        for (size_t index = 0; index < count; ++index) {
            const size_t at = offset + index * entrySize;
            const auto* tag = reinterpret_cast<const char*>(&mati[at]);
            entries.push_back({{std::reverse_iterator(tag + 4), std::reverse_iterator(tag)},
                readAt<uint32_t>(mati, at + 4), readAt<uint32_t>(mati, at + 8), readAt<uint32_t>(mati, at + 12)});
        }
        return entries;
    }

    std::string textAt(const std::vector<uint8_t>& mati, const TreeEntry& entry) {
        if (entry.value > mati.size() || entry.count > mati.size() - entry.value) {
            throw std::runtime_error("the MATI ends too early");
        }
        const auto start = mati.begin() + static_cast<std::ptrdiff_t>(entry.value);
        const auto end = start + static_cast<std::ptrdiff_t>(entry.count);
        return {start, std::find(start, end, uint8_t{0})};
    }

    const TreeEntry* entryOf(const std::vector<TreeEntry>& entries, const std::string_view tag, const uint32_t type) {
        const auto found = std::ranges::find_if(
            entries, [&](const TreeEntry& entry) { return entry.tag == tag && entry.type == type; });
        return found == entries.end() ? nullptr : &*found;
    }

    // Writes the property tree of a HITMAN 3 MATI: entries of a tag, a value, a count and a type, whose strings, lists
    // and longer values are elsewhere in the file.
    class TreeWriter {
    public:
        struct Entry {
            std::string tag;
            uint32_t value;
            uint32_t count;
            uint32_t type;
        };
        static constexpr uint32_t typeFloat = 0;
        static constexpr uint32_t typeString = 1;
        static constexpr uint32_t typeInteger = 2;
        static constexpr uint32_t typeList = 3;

        std::vector<uint8_t> data = std::vector<uint8_t>(16);

        uint32_t addString(const std::string& text) {
            const uint32_t offset = align();
            data.insert(data.end(), text.begin(), text.end());
            data.push_back(0);
            return offset;
        }
        Entry string(const std::string& tag, const std::string& text) {
            return {tag, addString(text), static_cast<uint32_t>(text.size() + 1), typeString};
        }
        static Entry integer(const std::string& tag, const uint32_t value) {
            return {tag, value, 1, typeInteger};
        }
        static Entry number(const std::string& tag, const float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            return {tag, bits, 1, typeFloat};
        }
        template <size_t Size> Entry numbers(const std::string& tag, const std::array<float, Size>& values) {
            const uint32_t offset = align();
            append(values.data(), sizeof(values));
            return {tag, offset, Size, typeFloat};
        }
        Entry list(const std::string& tag, const std::vector<Entry>& entries) {
            const uint32_t offset = align();
            for (const Entry& entry : entries) {
                // A tag is stored as a number, so its letters are the wrong way round in the file.
                data.insert(data.end(), entry.tag.rbegin(), entry.tag.rend());
                append(&entry.value, 4);
                append(&entry.count, 4);
                append(&entry.type, 4);
            }
            return {tag, offset, static_cast<uint32_t>(entries.size()), typeList};
        }
        uint32_t align() {
            data.resize((data.size() + 15) / 16 * 16);
            return static_cast<uint32_t>(data.size());
        }
        void append(const void* value, const size_t size) {
            const auto* bytes = static_cast<const uint8_t*>(value);
            data.insert(data.end(), bytes, bytes + size);
        }
    };
} // namespace

namespace GlacierMaterial {
    const Property* Material::find(const std::string& name) const {
        const auto found = properties.find(lowerCase(name));
        return found == properties.end() ? nullptr : &found->second;
    }

    float Material::number(const std::string& name, const float fallback) const {
        const Property* property = find(name);
        return property == nullptr || property->values.empty() ? fallback : property->values.front();
    }

    Marble::Look Marble::at(const std::array<float, 4>& veinsTexel, const std::array<float, 4>& maskTexel,
        const std::array<float, 4>& roughnessTexel) const {
        using GlacierTexture::toLinear;
        const float vein = toLinear(veinsTexel[0]);
        const float dirtVein = toLinear(veinsTexel[1]);
        const float dirtiness = toLinear(maskTexel[0]) * dirt;
        Look look;
        for (size_t channel = 0; channel < 3; ++channel) {
            const float clean = 2 * brightness * vein * toLinear(color[channel]);
            const float dirty = toLinear(dirtColor[channel]) * dirtVein;
            look.color[channel] = std::clamp(clean * (1 + dirtiness * (dirty - 1)), 0.0f, 1.0f);
        }
        look.specular = toLinear(maskTexel[1]);
        float rough = std::lerp(minRoughness, maxRoughness, toLinear(roughnessTexel[0]));
        rough = std::lerp(rough, dirtRoughness, dirtiness * dirtVein);
        rough = std::lerp(rough, greaseRoughness, toLinear(maskTexel[2]));
        look.roughness = std::clamp(rough, 0.0f, 1.0f);
        return look;
    }

    Material parseFirstLight(const std::vector<uint8_t>& mati, const std::vector<std::string>& references) {
        Material material;
        material.flags = readAt<uint32_t>(mati, 0);
        material.drawClass = readAt<uint32_t>(mati, 4);
        const size_t namesStart = readAt<uint32_t>(mati, 8);
        const size_t namesSize = readAt<uint32_t>(mati, 12);
        const size_t propertyCount = readAt<uint16_t>(mati, 18);
        if (namesStart > mati.size() || namesSize > mati.size() - namesStart) {
            throw std::runtime_error("the MATI's names are not in it");
        }
        constexpr uint32_t decalPartsShift = 3;
        constexpr uint32_t allDecalParts = 0x1F;
        material.decalParts = readAt<uint32_t>(mati, 28) >> decalPartsShift & allDecalParts;
        std::vector<RawProperty> raw;
        size_t offset = (namesStart + namesSize + 3) / 4 * 4;
        for (size_t index = 0; index < propertyCount; ++index) {
            const RawProperty property{readAt<uint16_t>(mati, offset), readAt<uint32_t>(mati, offset + 4), offset + 8,
                readAt<uint16_t>(mati, offset + 2)};
            offset = property.data + property.words * 4;
            if (offset > mati.size()) {
                throw std::runtime_error("the MATI's properties end too early");
            }
            raw.push_back(property);
        }
        // A few bytes, which vary, come before the names: the names are where each property's starts after a zero.
        const size_t namesEnd = namesStart + namesSize;
        const auto isNameAt = [&](const size_t at) {
            return at > 0 && at < namesEnd && mati[at - 1] == 0 && std::isgraph(mati[at]) != 0;
        };
        size_t names = namesStart;
        while (names < namesEnd &&
            !std::ranges::all_of(raw, [&](const RawProperty& property) { return isNameAt(names + property.name); })) {
            ++names;
        }
        if (names == namesEnd) {
            throw std::runtime_error("the MATI's properties have no names");
        }
        for (const RawProperty& entry : raw) {
            const size_t start = names + entry.name;
            const auto end = std::find(mati.begin() + static_cast<std::ptrdiff_t>(start),
                mati.begin() + static_cast<std::ptrdiff_t>(namesEnd), uint8_t{0});
            const std::string name(mati.begin() + static_cast<std::ptrdiff_t>(start), end);
            Property property;
            if (entry.kind == KIND_TEXTURE) {
                const size_t count = readAt<uint16_t>(mati, entry.data);
                if (4 + count * 2 > entry.words * 4) {
                    throw std::runtime_error("the MATI has an invalid texture property");
                }
                property.isNormalMap = readAt<uint16_t>(mati, entry.data + 2) == 1;
                for (size_t texture = 0; texture < count; ++texture) {
                    const size_t reference = readAt<uint16_t>(mati, entry.data + 4 + texture * 2);
                    property.textures.push_back(reference < references.size() ? references[reference] : "");
                }
            } else {
                for (size_t word = 0; word < entry.words; ++word) {
                    property.values.push_back(entry.kind == KIND_INTEGER
                            ? static_cast<float>(readAt<int32_t>(mati, entry.data + word * 4))
                            : readAt<float>(mati, entry.data + word * 4));
                }
            }
            material.properties.emplace(lowerCase(name), std::move(property));
        }
        return material;
    }

    Material parseHitman(const std::vector<uint8_t>& mati, const std::vector<std::string>& references) {
        Material material;
        const size_t header = readAt<uint32_t>(mati, 0);
        material.flags = readAt<uint32_t>(mati, header + 8);
        material.drawClass = readAt<uint32_t>(mati, header + 12);
        const std::vector<TreeEntry> root = readTree(mati, readAt<uint32_t>(mati, header + 28), 1);
        const TreeEntry* instance = entryOf(root, "INST", TreeWriter::typeList);
        if (instance == nullptr) {
            throw std::runtime_error("the MATI has no instance");
        }
        const std::vector<TreeEntry> parts = readTree(mati, instance->value, instance->count);
        const TreeEntry* binder = entryOf(parts, "BIND", TreeWriter::typeList);
        if (binder == nullptr) {
            throw std::runtime_error("the MATI has no properties");
        }
        for (const TreeEntry& binding : readTree(mati, binder->value, binder->count)) {
            const bool isTexture = binding.tag == "TEXT";
            if (binding.type != TreeWriter::typeList ||
                (!isTexture && binding.tag != "FLTV" && binding.tag != "COLO")) {
                continue; // the render state
            }
            const std::vector<TreeEntry> fields = readTree(mati, binding.value, binding.count);
            const TreeEntry* nameEntry = entryOf(fields, "NAME", TreeWriter::typeString);
            if (nameEntry == nullptr) {
                throw std::runtime_error("the MATI has a property without a name");
            }
            const std::string name = lowerCase(textAt(mati, *nameEntry));
            Property property;
            if (isTexture) {
                const TreeEntry* reference = entryOf(fields, "TXID", TreeWriter::typeInteger);
                const TreeEntry* type = entryOf(fields, "TYPE", TreeWriter::typeString);
                property.isNormalMap = type != nullptr && textAt(mati, *type) == "AsNormalMap";
                property.textures.push_back(
                    reference != nullptr && reference->value < references.size() ? references[reference->value] : "");
            } else if (const TreeEntry* value = entryOf(fields, "VALU", TreeWriter::typeFloat); value != nullptr) {
                if (value->count == 1) {
                    property.values.push_back(std::bit_cast<float>(value->value));
                } else {
                    for (size_t index = 0; index < value->count; ++index) {
                        property.values.push_back(readAt<float>(mati, value->value + index * sizeof(float)));
                    }
                }
            }
            material.properties.emplace(name, std::move(property));
        }
        return material;
    }

    VehiclePaint::Look VehiclePaint::at(const Texel& wearTexel, const Texel& partsTexel, const Texel& liveryTexel,
        const Texel& dirtTexel, const Texel& smudgesTexel) const {
        using GlacierTexture::toLinear;
        // An alpha is no color, so it is as it is.
        const auto linear = [](const Texel& texel) {
            return Texel{toLinear(texel[0]), toLinear(texel[1]), toLinear(texel[2]), texel[3]};
        };
        const auto [edge, hollow, unused, light] = linear(wearTexel);
        const auto [painted, chromed, plasticShare, chassisShare] = linear(partsTexel);
        const Texel stripes = linear(liveryTexel);
        const Texel grime = linear(dirtTexel);

        // How dirty it is, for each channel of the color.
        std::array<float, 3> dirtiness{};
        // The hollows and what the light doesn't reach get dirty first.
        const float hidden = 1 - light + hollow;
        const float reached = saturate(hidden - dirtOffEdges * edge);
        if (kind == Kind::Car) {
            const float amount = saturate(dirtBase + dirtInHollows * std::pow(std::abs(hidden), dirtContrast));
            dirtiness.fill(amount * grime[0]);
        } else {
            const float amount =
                std::lerp(dirtBase, 1.0f, saturatedRatio(std::pow(reached, dirtContrast), dirtSharpness));
            for (size_t channel = 0; channel < 3; ++channel) {
                dirtiness[channel] = std::pow(grime[channel], dirtPower) * amount;
            }
        }

        const auto blend = [&](const std::array<float, 4>& paintValues, const float chromeValue,
                               const float plasticValue, const float chassisValue) {
            float value = paintValues[0];
            if (hasSecondPaint) {
                value = painted > 0.5f ? paintValues[0] : painted > 0 ? paintValues[1] : 0;
            } else {
                if (kind != Kind::Vehicle) {
                    for (size_t stripe = 0; stripe < 3; ++stripe) {
                        value = std::lerp(value, paintValues[stripe + 1], stripes[stripe]);
                    }
                }
                value *= painted;
            }
            value = std::lerp(value, chromeValue, chromed);
            value = std::lerp(value, plasticValue, plasticShare);
            return std::lerp(value, chassisValue, chassisShare);
        };
        const auto colorOf = [](const Coat& coat, const size_t channel) {
            return toLinear(coat.color[channel]) * coat.brightness;
        };
        const auto reflectanceOf = [](const Coat& coat, const size_t channel) {
            return toLinear(coat.reflectance[channel]);
        };
        Look look;
        // A car's dirt hides how its surface reflects sooner than its color.
        constexpr float carDirtHiding = 2.2222f;
        constexpr float carDirtReflectance = 0.033f;
        const float carDirt = saturate(carDirtHiding * dirtiness[0]);
        for (size_t channel = 0; channel < 3; ++channel) {
            float color = blend({colorOf(paints[0], channel), colorOf(paints[1], channel), colorOf(paints[2], channel),
                                    colorOf(paints[3], channel)},
                colorOf(chrome, channel), colorOf(plastic, channel), colorOf(chassis, channel));
            float specular = light *
                blend({reflectanceOf(paints[0], channel), reflectanceOf(paints[1], channel),
                          reflectanceOf(paints[2], channel), reflectanceOf(paints[3], channel)},
                    reflectanceOf(chrome, channel), reflectanceOf(plastic, channel), reflectanceOf(chassis, channel));
            const float dirtColor = toLinear(dirtCoat.color[channel]);
            if (kind == Kind::Car) {
                color += edge * (1 - color) * light * edgeWear;
                color = std::lerp(color, dirtColor * grime[1], dirtiness[channel]);
                specular = std::lerp(specular, carDirtReflectance, carDirt);
            } else {
                color = std::lerp(color, dirtColor, dirtiness[channel]);
                // The hollows are darker and the edges lighter, most where there is little light.
                constexpr float evenShade = 0.21f;
                const float shade = evenShade - hollow + edge;
                if (kind == Kind::Aircraft) {
                    color *= 1 + (1 - light) * (shade - 1);
                } else {
                    const float shaded = color * shade;
                    color = shaded * (1 + (1 - light) * (shaded - 1));
                }
                color += edgeWear * saturatedRatio(edge, edgeSharpness);
                specular = std::lerp(specular, reflectanceOf(dirtCoat, channel), dirtiness[channel]);
            }
            look.color[channel] = saturate(color);
            look.specular[channel] = saturate(specular);
        }
        if (kind == Kind::Car) {
            const float paintGloss = saturate(paints[0].gloss) - smudge * grime[2];
            const float gloss =
                blend({paintGloss, paintGloss, paintGloss, paintGloss}, chrome.gloss, plastic.gloss, chassis.gloss);
            look.gloss = saturate(std::lerp(gloss, dirtCoat.gloss, carDirt));
            return look;
        }
        const float clean = blend({paints[0].gloss, paints[1].gloss, paints[2].gloss, paints[3].gloss}, chrome.gloss,
            plastic.gloss, chassis.gloss);
        const float smudged = std::pow(toLinear(smudgesTexel[0]), smudgePower) *
            std::lerp(smudgeBase, 1.0f, saturatedRatio(std::pow(1 - reached, smudgeContrast), smudgeSharpness));
        look.gloss = saturate(std::lerp(clean, dirtCoat.gloss, dirtiness[0]) - edgeWear * edge - smudge * smudged);
        return look;
    }

    Surface surfaceOf(const Material& material) {
        Surface surface;
        const bool isLit = (material.flags & Material::flagLighting) != 0;
        const bool refracts = (material.flags & Material::flagRefraction) != 0;
        if ((material.drawClass & Material::classAdditive) != 0) {
            surface.blend = Blend::Additive;
        } else if ((material.drawClass & Material::classDecal) != 0 && isLit) {
            surface.blend = Blend::Decal;
            surface.decalParts = material.decalParts;
        } else if ((material.drawClass & Material::classTranslucent) != 0 || (!isLit && refracts)) {
            // Frosted plastic, such as the curtains of a tent, blurs what is behind it until nothing can be made out.
            // HITMAN's glass can't blur, so there it would be clear.
            constexpr float hidingBlur = 4.0f;
            if (material.number("Blur_Scale", 0) < hidingBlur) {
                surface.blend = Blend::Translucent;
            }
        }
        surface.cutsOut = surface.blend == Blend::None && material.cutsOut();
        surface.marble = marbleOf(material);
        if (surface.marble) {
            surface.normal = firstTexture(material, {"mapTexture2DNormal_01"}, true);
            surface.bump = material.number("ConstantVector1D_08_Value", surface.bump);
            return surface; // only the marble repeats, not the normal map
        }
        surface.vehiclePaint = vehiclePaintOf(material);
        if (surface.vehiclePaint) {
            surface.normal = firstTexture(material, {"mapTexture2DNormal_01"}, true);
            if (surface.vehiclePaint->kind != VehiclePaint::Kind::Car) {
                surface.bump = material.number("ConstantVector1D_06_Value", surface.bump);
            }
            return surface; // only the dirt repeats
        }
        surface.vehicleInterior = vehicleInteriorOf(material);
        if (surface.vehicleInterior) {
            surface.normal = surface.vehicleInterior->surface;
            setValues(surface.transform, material.find("gm_mTransform2D_02"));
            return surface;
        }
        const std::optional<std::string> prefix = metallicPrefix(material);
        if (prefix) {
            surface.isMetallic = true;
            surface.diffuse = *textureOf(material, "map" + *prefix + BASE_COLOR);
            surface.specular = textureOf(material, "map" + *prefix + "Tex_SRM").value_or("");
            surface.normal = textureOf(material, "map" + *prefix + "Tex_Normal").value_or("");
            surface.emissive = textureOf(material, "map" + *prefix + "Tex_Emissive").value_or("");
            const auto number = [&](const std::string& name, const float fallback) {
                return material.number(*prefix + name, material.number(name, fallback));
            };
            surface.brightness = number("BaseColor_Multiplier", surface.brightness);
            surface.minGloss = 1 - number("Roughness_Max", 1);
            surface.maxGloss = 1 - number("Roughness_Min", 0);
            surface.bump = number("Normal_Bump_Scale", surface.bump);
            surface.emissivePower = number("Emissive_Intensity", 0);
            surface.opacity = number("Alpha_Scale", surface.opacity);
            surface.specularScale = number("Reflectance", surface.specularScale);
            setValues(surface.color, material.find(*prefix + "BaseColor_Modulate"));
            setValues(surface.emissiveColor, material.find(*prefix + "Emissive_Color"));
            setValues(surface.transform, material.find("gm_mBaseCoords"));
        } else if (!isLit && material.find("Diff_Albedo_Value") != nullptr) {
            // The glass of HITMAN's shaders too, whose textures are in an order of their own.
            surface.diffuse = textureOf(material, "mapTexture2D_03").value_or("");
            surface.specular = textureOf(material, "mapTexture2D_04").value_or("");
            surface.normal = firstTexture(material, {"mapTexture2D_01"}, true);
            surface.brightness = material.number("Diff_Albedo_Value", surface.brightness);
            surface.opacity = material.number("ConstantVector1D_07_Value", surface.opacity);
            surface.specularScale = material.number("ConstantVector1D_08_Value", surface.specularScale);
            surface.minGloss = material.number("ConstantVector1D_04_Value", surface.minGloss);
            surface.maxGloss = material.number("ConstantVector1D_06_Value", surface.maxGloss);
            surface.bump = material.number("ConstantVector1D_05_Value", surface.bump);
            setValues(surface.color, material.find("ConstantColorRGB_02_Value"));
            setValues(surface.transform, material.find("gm_mTransform2D_01"));
        } else {
            surface.diffuse = firstTexture(material,
                {"mapTexture2D_01", "mapDiffuse_01", "mapTexture2D_02", "mapBaseColor", "mapBaseColorTexture",
                    "mapTexture_01"},
                false);
            surface.normal =
                firstTexture(material, {"mapTexture2DNormal_01", "mapTextureNormal_01", "mapTexture2DNormal_02"}, true);
            surface.specular = firstTexture(material, {"mapTexture2D_03", "mapSpecular_01"}, false);
            if (textureOf(material, "mapTexture2D_01") && textureOf(material, "mapTexture2D_03")) {
                surface.brightness = material.number("ConstantVector1D_01_Value", surface.brightness);
                surface.minGloss = material.number("ConstantVector1D_04_Value", surface.minGloss);
                surface.maxGloss = material.number("ConstantVector1D_05_Value", surface.maxGloss);
                surface.bump = material.number("ConstantVector1D_06_Value", surface.bump);
                if (surface.blend == Blend::Translucent) {
                    // Glass that refracts what is behind it hides little of it.
                    constexpr float refractingOpacity = 0.25f;
                    surface.opacity =
                        refracts ? refractingOpacity : material.number("ConstantVector1D_02_Value", surface.opacity);
                } else if (material.find("ConstantColorRGB_01_Value") != nullptr) {
                    surface.emissive = textureOf(material, "mapTexture2D_04").value_or("");
                    surface.emissivePower = material.number("ConstantVector1D_07_Value", 0);
                    setValues(surface.emissiveColor, material.find("ConstantColorRGB_01_Value"));
                }
            }
            setValues(surface.transform, material.find("gm_mTransform2D_01"));
        }
        if (surface.emissivePower <= 0) {
            surface.emissive.clear();
        }
        if (surface.emissive.empty() && (surface.blend == Blend::Additive || (!isLit && !refracts && !prefix))) {
            // What isn't lit shows its texture as it is.
            if (surface.blend != Blend::Translucent) {
                surface.emissive = surface.diffuse;
                surface.emissivePower = material.number("EmissiveIntensity", 1);
            }
        }
        if (surface.emissive.empty()) {
            surface.emissivePower = 0;
        }
        if (surface.specular.empty()) {
            surface.setGloss(plainGloss);
        }
        surface.minGloss = std::clamp(surface.minGloss, 0.0f, 1.0f);
        surface.maxGloss = std::clamp(surface.maxGloss, 0.0f, 1.0f);
        return surface;
    }

    bool isLightEffect(const Material& material) {
        return (material.drawClass & Material::classAdditive) != 0 && (material.flags & Material::flagLighting) == 0;
    }

    std::vector<Layer> layersOf(const Material& material) {
        // c0_ is the layers' color channel: the only one that terrains have.
        const Property* baseColors = material.find("mapc0_Tex_Basecolor");
        std::vector<Layer> layers;
        if (baseColors == nullptr) {
            return layers;
        }
        const Property* brightness = material.find("c0_BaseColor_Multiplier");
        const Property* colors = material.find("c0_BaseColor_Modulate");
        const Property* transforms = material.find("gm_mc0_BaseCoords");
        for (size_t index = 0; index < baseColors->textures.size(); ++index) {
            Layer layer;
            layer.baseColor = baseColors->textures[index];
            // A shader's array has four numbers to an element, however many of them it uses.
            if (brightness != nullptr && index * 4 < brightness->values.size()) {
                layer.brightness = brightness->values[index * 4];
            }
            setValues(layer.color, colors, index * 4);
            setValues(layer.transform, transforms, index * 8);
            layers.push_back(std::move(layer));
        }
        return layers;
    }

    HitmanMaterial hitmanMaterial(const std::string& name, const Surface& surface, const HitmanTextures& textures) {
        // Shaders of HITMAN 3's, in chunk0, that draw a diffuse, normal and specular texture: the one that most of its
        // plain materials use, the same with the pixels cut out whose alpha is below a threshold, the one that most of
        // all its materials use, which can also glow, be added to what is behind it and be a decal, and one for glass.
        constexpr const char* plainShader = "00362137ADBD9F4B";
        constexpr const char* cutOutShader = "00F550EEA9656598";
        constexpr const char* glowShader = "00E7D648A187A9C1";
        constexpr const char* glassShader = "0011D085A2D735D9";
        // The effects of what hits the surface, as most materials of those shaders have them.
        constexpr const char* surfaceEffects = "007956B710BC19D2";
        // The flags and classes that vanilla materials of those shaders have.
        constexpr uint32_t plainFlags = 0x4444; // lit, on static meshes
        constexpr uint32_t glowFlags = 0x644C;
        constexpr uint32_t glassFlags = 0x26448;
        constexpr uint32_t plainClass = 0x408;
        constexpr uint32_t glassClass = 0x40A;
        constexpr uint32_t additiveClass = 0x40C;
        constexpr uint32_t decalClass = 0x420;
        // Without this in its class, HITMAN 3 draws no glow of what is solid, however strong.
        constexpr uint32_t glowClass = 0x1;

        const bool isGlass = surface.blend == Blend::Translucent;
        const bool isAdditive = surface.blend == Blend::Additive;
        const bool isDecal = surface.blend == Blend::Decal;
        const bool usesGlowShader = isAdditive || isDecal || (surface.emissivePower > 0 && !surface.cutsOut);
        const std::string shader = isGlass ? glassShader
            : usesGlowShader               ? glowShader
            : surface.cutsOut              ? cutOutShader
                                           : plainShader;
        const uint32_t flags = isGlass ? glassFlags
            : usesGlowShader           ? glowFlags
            : surface.cutsOut          ? plainFlags | Material::flagDiscard
                                       : plainFlags;
        const uint32_t solidGlow = usesGlowShader && surface.emissivePower > 0 ? glowClass : 0;
        const uint32_t drawClass = isGlass ? glassClass
            : isAdditive                   ? additiveClass
            : isDecal                      ? decalClass | solidGlow
                                           : plainClass | solidGlow;
        const uint32_t shaderReference = usesGlowShader ? 4 : 3;

        TreeWriter tree;
        using Entry = TreeWriter::Entry;
        const auto texture = [&](const std::string& property, const uint32_t reference, const std::string& type) {
            const Entry nameEntry = tree.string("NAME", property);
            return tree.list("TEXT",
                {nameEntry, TreeWriter::integer("ENAB", 1), TreeWriter::integer("TXID", reference),
                    tree.string("TILU", ""), tree.string("TILV", ""), tree.string("TYPE", type)});
        };
        const auto number = [&](const std::string& property, const float value) {
            const Entry nameEntry = tree.string("NAME", property);
            return tree.list("FLTV", {nameEntry, TreeWriter::integer("ENAB", 1), TreeWriter::number("VALU", value)});
        };
        const Entry nameEntry = tree.string("NAME", name);
        const Entry tagsEntry = tree.string("TAGS", "");
        const Entry stateName = tree.string("NAME", "RenderState");
        const Entry culling = tree.string("CULL", surface.cutsOut ? "TwoSided" : "DontCare");
        std::vector<Entry> state{stateName, TreeWriter::integer("ENAB", 1)};
        if (isGlass || isAdditive) {
            state.push_back(tree.string("BMOD", isGlass ? "TRANS_PREMULTIPLIED_ALPHA" : "ADD"));
            state.push_back(TreeWriter::number("OPAC", 1));
        }
        state.push_back(TreeWriter::integer("BENA", isGlass || isAdditive ? 1 : 0));
        const uint32_t decalParts = isDecal ? surface.decalParts : 0;
        const std::array<std::pair<const char*, uint32_t>, 5> decalTags{
            {{"DBDE", Surface::decalColor}, {"DBNE", Surface::decalNormal}, {"DBSE", Surface::decalSpecular},
                {"DBRE", Surface::decalGloss}, {"DBEE", surface.emissivePower > 0 ? Surface::decalEmissive : 0}}};
        for (const auto& [tag, part] : decalTags) {
            state.push_back(TreeWriter::integer(tag, (decalParts & part) != 0 ? 1 : 0));
        }
        state.push_back(TreeWriter::integer("ATST", 0));
        state.push_back(TreeWriter::integer("AREF", 255));
        state.push_back(TreeWriter::integer("FENA", 1));
        state.push_back(culling);
        state.push_back(TreeWriter::integer("ZBIA", 0));
        for (const char* tag : {"ZOFF", "SSVR", "SSVG", "SSVB", "SSBW"}) {
            state.push_back(TreeWriter::number(tag, 0));
        }
        std::vector<Entry> bindings{tree.list("RSTA", state)};
        bindings.push_back(texture("mapTexture2DNormal_01", 0, "AsNormalMap"));
        const auto color = [&](const std::string& property, const std::array<float, 3>& value) {
            const Entry nameEntry = tree.string("NAME", property);
            const Entry values = tree.numbers("VALU", value);
            return tree.list("COLO", {nameEntry, TreeWriter::integer("ENAB", 1), values});
        };
        bindings.push_back(number("ConstantVector1D_06_Value", surface.bump));
        bindings.push_back(texture("mapTexture2D_03", 1, "AsColorMap"));
        bindings.push_back(number("ConstantVector1D_04_Value", surface.minGloss));
        bindings.push_back(number("ConstantVector1D_05_Value", surface.maxGloss));
        bindings.push_back(number("ConstantVector1D_01_Value", surface.brightness));
        bindings.push_back(texture("mapTexture2D_01", 2, "AsColorMap"));
        if (!isGlass) {
            const Entry property = tree.string("NAME", "gm_mTransform2D_01");
            const Entry values = tree.numbers("VALU", surface.transform);
            bindings.push_back(tree.list("FLTV", {property, TreeWriter::integer("ENAB", 1), values}));
        }
        if (isGlass) {
            bindings.push_back(number("ConstantVector1D_02_Value", surface.specularScale));
            bindings.push_back(number("ConstantVector1D_03_Value", surface.opacity));
        } else if (usesGlowShader) {
            // What is added to what is behind it gives off its color, and reflects none.
            bindings.push_back(
                color("ConstantColorRGB_02_Value", isAdditive ? std::array<float, 3>{0, 0, 0} : surface.color));
            bindings.push_back(number("Specular_Multiplier_Value", isAdditive ? 0.0f : 1.0f));
            bindings.push_back(
                number("ConstantVector1D_07_Value", std::min(surface.emissivePower * glowScale, strongestGlow)));
            bindings.push_back(color("ConstantColorRGB_01_Value", surface.emissiveColor));
            bindings.push_back(texture("mapTexture2D_04", 3, "AsColorMap"));
            // Farther away than this, in metres, it shows one specular color instead of its texture.
            bindings.push_back(number("ShaderLOD_Distance", 100));
            bindings.push_back(number("ShaderLOD_FadeLength", 5));
            bindings.push_back(color("ShaderLOD_Speccolor", {0.2196078f, 0.2196078f, 0.2196078f}));
            bindings.push_back(number("ShaderLOD_Gloss", (surface.minGloss + surface.maxGloss) / 2));
        } else {
            bindings.push_back(number("ConstantVector1D_03_Value", 1));
            bindings.push_back(color("Diffuse_Color_01_Value", surface.color));
            bindings.push_back(number("Diffuse_Saturation_01_Value", 1));
            bindings.push_back(number("Diffuse_Hue_Shift_01_Value", 0));
        }
        if (surface.cutsOut) {
            bindings.push_back(number("ConstantVector1D_02_Value", 0.5f)); // the threshold
        }
        const Entry binder = tree.list("BIND", bindings);
        const Entry instance = tree.list("INST", {nameEntry, tagsEntry, binder});
        const uint32_t className = tree.addString("Standard");
        const uint32_t root = tree.list("", {instance}).value;
        const uint32_t header = tree.align();
        for (const uint32_t field :
            {className, shaderReference, flags, drawClass, shaderReference + 1, 0u, 0u, root, 3u, 0u, 0u, 0u}) {
            tree.append(&field, 4);
        }
        std::memcpy(tree.data.data(), &header, 4);
        HitmanMaterial material{
            std::move(tree.data), {{textures.normal, "5F"}, {textures.specular, "5F"}, {textures.diffuse, "5F"}}};
        if (usesGlowShader) {
            material.references.emplace_back(textures.emissive, "5F");
        }
        material.references.emplace_back(shader, "1F");
        material.references.emplace_back(surfaceEffects, "5F");
        return material;
    }

    HitmanRenderState hitmanRenderState(const std::vector<uint8_t>& mati) {
        // The value of a property of the render state comes after its name, which is backwards.
        const auto valueOf = [&mati](const std::string_view name) {
            const auto property = std::ranges::search(mati, name).begin();
            uint32_t value = 0;
            if (mati.end() - property >= 8) {
                std::memcpy(&value, &property[4], sizeof(value));
            }
            return value;
        };
        // Whether it blends is a number, and which sides it has is where a text is.
        constexpr std::string_view twoSided = "TwoSided";
        const size_t sides = valueOf("LLUC");
        return {valueOf("ANEB") != 0,
            sides + twoSided.size() <= mati.size() && std::equal(twoSided.begin(), twoSided.end(), &mati[sides])};
    }
} // namespace GlacierMaterial
