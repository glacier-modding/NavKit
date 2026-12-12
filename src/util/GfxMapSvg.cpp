#include "../../include/NavKit/util/GfxMapSvg.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>

#include <pugixml.hpp>
#include <simdjson.h>

// nanosvgrast.h needs what nanosvg.h declares.
// clang-format off
#include <nanosvg.h>
#include <nanosvgrast.h>
// clang-format on

namespace GfxMapSvg {
    namespace {
        std::string number(const double value) {
            std::array<char, 32> text{};
            std::snprintf(text.data(), text.size(), "%g", value);
            return text.data();
        }

        Paths readPaths(simdjson::dom::array array) {
            Paths paths;
            for (const simdjson::dom::element entry : array) {
                simdjson::dom::array pair;
                std::string_view tone;
                std::string_view data;
                if (entry.get(pair) != simdjson::SUCCESS || pair.size() != 2 ||
                    pair.at(0).get(tone) != simdjson::SUCCESS || pair.at(1).get(data) != simdjson::SUCCESS) {
                    throw std::runtime_error("A map layer's path is not a tone and its path data.");
                }
                paths.push_back({std::string(tone), std::string(data)});
            }
            return paths;
        }

        struct ImageDeleter {
            void operator()(NSVGimage* image) const {
                nsvgDelete(image);
            }
        };

        struct RasterizerDeleter {
            void operator()(NSVGrasterizer* rasterizer) const {
                nsvgDeleteRasterizer(rasterizer);
            }
        };

        using Image = std::unique_ptr<NSVGimage, ImageDeleter>;

        Image parse(std::string svg) {
            // nanosvg parses the text in place, and one unit is one pixel at 96 DPI.
            Image image(nsvgParse(svg.data(), "px", 96.0f));
            if (image == nullptr) {
                throw std::runtime_error("Could not read the map's SVG.");
            }
            return image;
        }

        std::array<int, 3> rgb(const std::string& color) {
            unsigned int value = 0;
            if (color.size() == 7 && color[0] == '#') {
                std::from_chars(color.data() + 1, color.data() + 7, value, 16);
            }
            return {static_cast<int>((value >> 16) & 0xff), static_cast<int>((value >> 8) & 0xff),
                static_cast<int>(value & 0xff)};
        }
    } // namespace

    bool Reader::read(const std::string_view line) {
        if (!line.starts_with(LINE_PREFIX)) {
            return false;
        }
        simdjson::dom::parser parser;
        simdjson::dom::object json;
        const simdjson::padded_string text(line.substr(LINE_PREFIX.size()));
        if (parser.parse(text).get(json) != simdjson::SUCCESS) {
            throw std::runtime_error("Could not read a map layer that GfxMap.py drew.");
        }
        double width = 0.0;
        double height = 0.0;
        uint64_t count = 0;
        simdjson::dom::array paths;
        if (json["width"].get(width) != simdjson::SUCCESS || json["height"].get(height) != simdjson::SUCCESS ||
            json["layers"].get(count) != simdjson::SUCCESS || json["paths"].get(paths) != simdjson::SUCCESS ||
            !(width > 0.0) || !(height > 0.0) || count > 1000) {
            throw std::runtime_error("A map layer that GfxMap.py drew lacks its size, layer count or paths.");
        }
        if (hasBackground || std::ranges::any_of(hasLayer, [](const bool has) { return has; })) {
            if (width != map.width || height != map.height || count != map.layers.size()) {
                throw std::runtime_error("The map layers that GfxMap.py drew are not of one map.");
            }
        } else {
            map.width = width;
            map.height = height;
            map.layers.assign(count, {});
            hasLayer.assign(count, false);
        }
        std::string_view name;
        uint64_t index = 0;
        if (json["layer"].get(name) == simdjson::SUCCESS && name == "background") {
            map.background = readPaths(paths);
            hasBackground = true;
        } else if (json["layer"].get(index) == simdjson::SUCCESS && index < count) {
            map.layers[index] = readPaths(paths);
            hasLayer[index] = true;
        } else {
            throw std::runtime_error("A map layer that GfxMap.py drew is neither the background nor a layer.");
        }
        return true;
    }

    Map Reader::finish() {
        if (!hasBackground) {
            throw std::runtime_error("GfxMap.py drew no map background.");
        }
        if (const auto missing = std::ranges::find(hasLayer, false); missing != hasLayer.end()) {
            throw std::runtime_error(
                "GfxMap.py did not draw map layer " + std::to_string(missing - hasLayer.begin()) + ".");
        }
        return std::move(map);
    }

    std::string document(const Map& map, const Paths& paths, const Palette& palette, const bool transparentCanvas) {
        const std::string width = number(map.width);
        const std::string height = number(map.height);
        std::string svg = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" "
                          "width=\"" +
            width + "\" height=\"" + height + "\" viewBox=\"0 0 " + width + " " + height + "\">\n";
        if (transparentCanvas) {
            svg += "<rect width=\"" + width + "\" height=\"" + height + "\" fill=\"#000000\" fill-opacity=\"0\"/>\n";
        }
        for (const Path& path : paths) {
            if (const auto color = palette.find(path.tone); color != palette.end()) {
                svg += "<path fill=\"" + color->second + "\" fill-rule=\"evenodd\" d=\"" + path.data + "\"/>\n";
            }
        }
        return svg + "</svg>\n";
    }

    std::string backgroundDocument(const Map& map, const Palette& palette) {
        return document(map, map.background, palette, false);
    }

    std::string layerDocument(const Map& map, const size_t layer, const Palette& palette) {
        return document(map, map.layers.at(layer), palette, true);
    }

    Raster rasterize(const std::string& svg, const double left, const double top, const double width,
        const double height, const double pixelsPerUnit, const int maximumSide) {
        Raster raster;
        raster.pixelsPerMetre = static_cast<float>(pixelsPerUnit);
        raster.left = left;
        raster.top = top;
        raster.width = std::clamp(static_cast<int>(std::ceil(width * pixelsPerUnit)), 1, std::max(maximumSide, 1));
        raster.height = std::clamp(static_cast<int>(std::ceil(height * pixelsPerUnit)), 1, std::max(maximumSide, 1));
        raster.rgba.assign(static_cast<size_t>(raster.width) * raster.height * 4, 0);
        const Image image = parse(svg);
        const std::unique_ptr<NSVGrasterizer, RasterizerDeleter> rasterizer(nsvgCreateRasterizer());
        if (rasterizer == nullptr) {
            throw std::runtime_error("Could not draw the map's SVG.");
        }
        nsvgRasterize(rasterizer.get(), image.get(), static_cast<float>(-left * pixelsPerUnit),
            static_cast<float>(-top * pixelsPerUnit), static_cast<float>(pixelsPerUnit), raster.rgba.data(),
            raster.width, raster.height, raster.width * 4);
        return raster;
    }

    std::pair<double, double> size(const std::string& svg) {
        const Image image = parse(svg);
        return {image->width, image->height};
    }

    std::string inlineUses(const std::string& svg) {
        pugi::xml_document document;
        if (!document.load_buffer(svg.data(), svg.size())) {
            throw std::runtime_error("Could not read a map layer's SVG.");
        }
        pugi::xml_node root = document.child("svg");
        if (!root) {
            throw std::runtime_error("A map layer's SVG has no <svg> element.");
        }
        // nanosvg draws paths, shapes, groups and gradients; a layer with anything else is drawn another way.
        constexpr std::array<std::string_view, 8> unsupported = {
            "image", "text", "clipPath", "mask", "pattern", "filter", "foreignObject", "switch"};
        std::map<std::string, pugi::xml_node, std::less<>> definitions;
        std::vector<pugi::xml_node> uses;
        for (const pugi::xpath_node& found : document.select_nodes("//*")) {
            const pugi::xml_node node = found.node();
            const std::string_view name = node.name();
            if (std::ranges::find(unsupported, name) != unsupported.end() || node.attribute("clip-path") ||
                node.attribute("mask")) {
                throw std::runtime_error("A map layer's SVG has <" + std::string(name) + ">, which NavKit can't draw.");
            }
            if (const pugi::xml_attribute id = node.attribute("id")) {
                definitions.emplace(id.value(), node);
            }
            if (name == "use") {
                uses.push_back(node);
            }
        }
        // A definition may use others in turn, so replace uses until none are left.
        for (int depth = 0; !uses.empty(); ++depth) {
            if (depth > 32) {
                throw std::runtime_error("A map layer's SVG uses its definitions too deeply.");
            }
            std::vector<pugi::xml_node> nested;
            for (pugi::xml_node use : uses) {
                std::string_view reference = use.attribute("xlink:href").value();
                if (reference.empty()) {
                    reference = use.attribute("href").value();
                }
                if (reference.starts_with('#')) {
                    reference.remove_prefix(1);
                }
                const auto definition = definitions.find(reference);
                if (definition == definitions.end()) {
                    throw std::runtime_error("A map layer's SVG uses an undefined shape.");
                }
                pugi::xml_node group = use.parent().insert_child_before("g", use);
                std::string transform = use.attribute("transform").value();
                const double x = use.attribute("x").as_double();
                const double y = use.attribute("y").as_double();
                if (x != 0.0 || y != 0.0) {
                    transform += " translate(" + number(x) + " " + number(y) + ")";
                }
                if (!transform.empty()) {
                    group.append_attribute("transform") = transform.c_str();
                }
                for (const pugi::xml_attribute attribute : use.attributes()) {
                    const std::string_view name = attribute.name();
                    if (name == "fill" || name == "opacity" || name == "fill-opacity" || name == "style") {
                        group.append_attribute(attribute.name()) = attribute.value();
                    }
                }
                // A <g> definition's contents, or the definition itself, as <use> draws it.
                const pugi::xml_node source = definition->second;
                if (std::string_view(source.name()) == "g" || std::string_view(source.name()) == "symbol") {
                    for (const pugi::xml_node child : source.children()) {
                        group.append_copy(child);
                    }
                } else {
                    group.append_copy(source).remove_attribute("id");
                }
                use.parent().remove_child(use);
                for (const pugi::xpath_node& found : group.select_nodes(".//use")) {
                    nested.push_back(found.node());
                }
            }
            uses = std::move(nested);
        }
        while (const pugi::xml_node defs = root.child("defs")) {
            root.remove_child(defs);
        }
        std::ostringstream output;
        document.save(output, "", pugi::format_raw);
        return output.str();
    }

    Raster rasterizeLayer(const Map& map, const size_t layer, const Palette& palette, const float maximumPixelsPerMetre,
        const int maximumSide, const size_t maximumPixels) {
        // Where the layer draws, with a margin, or the whole canvas.
        float left = std::numeric_limits<float>::max();
        float top = std::numeric_limits<float>::max();
        float right = std::numeric_limits<float>::lowest();
        float bottom = std::numeric_limits<float>::lowest();
        const Image layerImage = parse(document(map, map.layers.at(layer), palette, false));
        for (const NSVGshape* shape = layerImage->shapes; shape != nullptr; shape = shape->next) {
            left = std::min(left, shape->bounds[0]);
            top = std::min(top, shape->bounds[1]);
            right = std::max(right, shape->bounds[2]);
            bottom = std::max(bottom, shape->bounds[3]);
        }
        const double margin = std::max(1.0, std::max(map.width, map.height) / 100.0);
        double cropLeft = 0.0;
        double cropTop = 0.0;
        double cropRight = map.width;
        double cropBottom = map.height;
        if (left <= right && top <= bottom) {
            cropLeft = std::max(0.0, left - margin);
            cropTop = std::max(0.0, top - margin);
            cropRight = std::min(map.width, right + margin);
            cropBottom = std::min(map.height, bottom + margin);
        }
        const double cropWidth = std::max(cropRight - cropLeft, 1.0);
        const double cropHeight = std::max(cropBottom - cropTop, 1.0);
        const double scale =
            std::min({static_cast<double>(maximumPixelsPerMetre), maximumSide / std::max(cropWidth, cropHeight),
                std::sqrt(static_cast<double>(maximumPixels) / (cropWidth * cropHeight))});

        Paths paths = map.background;
        paths.insert(paths.end(), map.layers[layer].begin(), map.layers[layer].end());
        Raster raster = rasterize(
            document(map, paths, palette, false), cropLeft, cropTop, cropWidth, cropHeight, scale, maximumSide);

        // The empty canvas lets the scene show through, as on the maps NavKit shows from GFX files.
        if (const auto empty = palette.find("empty"); empty != palette.end()) {
            constexpr int tolerance = 8;
            const std::array<int, 3> backdrop = rgb(empty->second);
            for (size_t pixel = 0; pixel < raster.rgba.size(); pixel += 4) {
                const unsigned char* rgba = raster.rgba.data() + pixel;
                if (std::abs(rgba[0] - backdrop[0]) <= tolerance && std::abs(rgba[1] - backdrop[1]) <= tolerance &&
                    std::abs(rgba[2] - backdrop[2]) <= tolerance) {
                    raster.rgba[pixel + 3] = 0;
                }
            }
        }
        return raster;
    }
} // namespace GfxMapSvg
