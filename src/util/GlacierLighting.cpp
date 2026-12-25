#include "../../include/NavKit/util/GlacierLighting.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "../../include/NavKit/util/GlacierTexture.h"

namespace {
    // The table is a TEXT of one image of half floats, whose tiles, four in a row, are its slices from no blue to all.
    constexpr size_t HEADER_SIZE = 152;
    constexpr size_t DATA_SIZE_FIELD = 4;
    constexpr size_t WIDTH_FIELD = 12;
    constexpr size_t FORMAT_FIELD = 16;
    constexpr size_t COMPRESSED_END_FIELD = 80;
    constexpr uint16_t HALF_FLOATS = 10; // R16G16B16A16
    constexpr size_t SIDE = 64;
    constexpr size_t IMAGE_SIZE = SIDE * SIDE * 4 * sizeof(uint16_t);

    float fromHalf(const uint16_t half) {
        const float sign = (half & 0x8000) != 0 ? -1.0f : 1.0f;
        const int exponent = half >> 10 & 0x1F;
        const auto fraction = static_cast<float>(half & 0x3FF);
        return sign *
            (exponent == 0 ? std::ldexp(fraction, -24) : std::ldexp(1.0f + fraction / 1024.0f, exponent - 15));
    }

    // Of a color, which is from 0 to 1.
    uint16_t toHalf(const float value) {
        if (value < std::ldexp(1.0f, -14)) {
            return static_cast<uint16_t>(std::lround(std::ldexp(std::max(value, 0.0f), 24)));
        }
        int exponent = 0;
        const float fraction = std::frexp(value, &exponent); // from 0.5 to 1
        // A fraction that rounds up to the next exponent carries into it.
        return static_cast<uint16_t>(((exponent + 14) << 10) + std::lround((fraction * 2.0f - 1.0f) * 1024.0f));
    }

    template <typename T> T at(const std::vector<uint8_t>& data, const size_t offset) {
        T value;
        std::memcpy(&value, data.data() + offset, sizeof(value));
        return value;
    }

    Json::Vec3 correctedBy(const Json::RenderSettings::Curves& curves, const Json::Vec3& color) {
        const auto value = [&curves](const char* name, const float x) {
            const auto found = curves.find(name);
            return found == curves.end() ? 0.0f : GlacierLighting::curveAt(found->second, x);
        };
        if (curves.empty()) {
            return color;
        }
        const auto grey = [&](const float x) {
            return curves.contains("m_Grey") ? std::clamp(value("m_Grey", x), 0.0f, 1.0f) : x;
        };
        const float red = grey(color.x);
        const float green = grey(color.y);
        const float blue = grey(color.z);
        return {value("m_RedOfRed", red) + value("m_RedOfGreen", green) + value("m_RedOfBlue", blue),
            value("m_GreenOfRed", red) + value("m_GreenOfGreen", green) + value("m_GreenOfBlue", blue),
            value("m_BlueOfRed", red) + value("m_BlueOfGreen", green) + value("m_BlueOfBlue", blue)};
    }

    bool isLit(const Json::Light& light) {
        return light.lightType == "LT_DIRECTIONAL" && light.visible && !light.special && light.power > 0.0f &&
            std::max({light.color.x, light.color.y, light.color.z}) > 0.0f;
    }

    /// The sun can be several lights, each with its part of the scene.
    bool isPartOfSun(const Json::Light& light, const Json::Light& sun) {
        const auto isNear = [](const float a, const float b) { return std::abs(a - b) < 0.01f; };
        return isNear(light.color.x, sun.color.x) && isNear(light.color.y, sun.color.y) &&
            isNear(light.color.z, sun.color.z) && isNear(light.transform.z.x, sun.transform.z.x) &&
            isNear(light.transform.z.y, sun.transform.z.y);
    }
} // namespace

namespace GlacierLighting {
    float curveAt(const std::vector<Json::RenderSettings::CurvePiece>& curve, const float x) {
        if (curve.empty()) {
            return x;
        }
        size_t index = 0;
        while (index + 1 < curve.size() && curve[index + 1][0] <= x) {
            ++index;
        }
        const Json::RenderSettings::CurvePiece& piece = curve[index];
        if (index + 1 == curve.size() || x <= piece[0]) {
            return piece[1];
        }
        const float way = (x - piece[0]) / (curve[index + 1][0] - piece[0]);
        float value = 0.0f;
        for (size_t factor = 2; factor < piece.size(); ++factor) {
            value = value * way + piece[factor];
        }
        return value;
    }

    Json::Vec3 corrected(const Json::RenderSettings& postfilter, const Json::Vec3& color) {
        const Json::Vec3 near = correctedBy(postfilter.nearCurves, color);
        const Json::Vec3 far = postfilter.farCurves.empty() ? near : correctedBy(postfilter.farCurves, color);
        Json::Vec3 result{(near.x + far.x) * 0.5f, (near.y + far.y) * 0.5f, (near.z + far.z) * 0.5f};
        const std::optional<std::vector<float>> saturation = postfilter.property("saturation");
        const float strength = saturation ? saturation->front() : 1.0f;
        const float grey = result.x * 0.2126f + result.y * 0.7152f + result.z * 0.0722f;
        for (float* channel : {&result.x, &result.y, &result.z}) {
            *channel = std::clamp(grey + (*channel - grey) * strength, 0.0f, 1.0f);
        }
        return result;
    }

    bool correctsColors(const Json::RenderSettings& postfilter) {
        const std::optional<std::vector<float>> enabled = postfilter.property("m_bColorCorrectionEnabled");
        return enabled && enabled->front() != 0.0f && !postfilter.nearCurves.empty();
    }

    std::vector<uint8_t> correctedTable(const std::vector<uint8_t>& table, const Json::RenderSettings& postfilter) {
        if (table.size() <= HEADER_SIZE || at<uint16_t>(table, WIDTH_FIELD) != SIDE ||
            at<uint16_t>(table, WIDTH_FIELD + 2) != SIDE || at<uint16_t>(table, FORMAT_FIELD) != HALF_FLOATS) {
            throw std::runtime_error("HITMAN 3's color correction table has an unknown layout");
        }
        std::vector<uint8_t> image =
            GlacierTexture::decompressLz4(table.data() + HEADER_SIZE, table.size() - HEADER_SIZE, IMAGE_SIZE);
        for (size_t pixel = 0; pixel < IMAGE_SIZE; pixel += 4 * sizeof(uint16_t)) {
            std::array<uint16_t, 3> halves{};
            std::memcpy(halves.data(), image.data() + pixel, sizeof(halves));
            // The table's colors are light, and the curves are for them as they are shown.
            const auto shown = [&](const size_t channel) {
                return GlacierTexture::toSrgb(std::clamp(fromHalf(halves[channel]), 0.0f, 1.0f));
            };
            const Json::Vec3 color = corrected(postfilter, {shown(0), shown(1), shown(2)});
            halves = {toHalf(GlacierTexture::toLinear(color.x)), toHalf(GlacierTexture::toLinear(color.y)),
                toHalf(GlacierTexture::toLinear(color.z))};
            std::memcpy(image.data() + pixel, halves.data(), sizeof(halves));
        }
        const std::vector<uint8_t> compressed = GlacierTexture::compressLz4(image);
        std::vector<uint8_t> result(table.begin(), table.begin() + HEADER_SIZE);
        const auto compressedSize = static_cast<uint32_t>(compressed.size());
        const auto size = static_cast<uint32_t>(HEADER_SIZE + compressed.size());
        std::memcpy(result.data() + COMPRESSED_END_FIELD, &compressedSize, sizeof(compressedSize));
        std::memcpy(result.data() + DATA_SIZE_FIELD, &size, sizeof(size));
        result.insert(result.end(), compressed.begin(), compressed.end());
        return result;
    }

    const Json::Light* sunOf(const std::vector<Json::Light>& lights) {
        // The area it lights, in square meters: more than a yard.
        constexpr float smallest = 1000.0f;
        const Json::Light* sun = nullptr;
        float largest = smallest;
        for (const Json::Light& light : lights) {
            const float area = light.boxSize.x * light.boxSize.y;
            if (isLit(light) && area > largest) {
                sun = &light;
                largest = area;
            }
        }
        return sun;
    }

    bool sunReaches(
        const std::vector<Json::Light>& lights, const Json::Light& sun, const std::vector<Json::Vec3>& places) {
        return std::ranges::any_of(lights, [&](const Json::Light& light) {
            if (!isLit(light) || !isPartOfSun(light, sun)) {
                return false;
            }
            return std::ranges::any_of(places, [&light](const Json::Vec3& place) {
                const Json::Transform& box = light.transform;
                const Json::Vec3 way{place.x - box.t.x, place.y - box.t.y, place.z - box.t.z};
                const auto isWithin = [&way](const Json::Vec3& axis, const float size) {
                    return std::abs(way.x * axis.x + way.y * axis.y + way.z * axis.z) <= size * 0.5f;
                };
                return isWithin(box.x, light.boxSize.x) && isWithin(box.y, light.boxSize.y) &&
                    isWithin(box.z, light.boxSize.z);
            });
        });
    }

    bool isLocalLight(const Json::Light& light, const Json::Light* sun) {
        return isLit(light) && light.boxSize.x > 0.0f && light.boxSize.y > 0.0f && light.boxSize.z > 0.0f &&
            (sun == nullptr || !isPartOfSun(light, *sun));
    }
} // namespace GlacierLighting
