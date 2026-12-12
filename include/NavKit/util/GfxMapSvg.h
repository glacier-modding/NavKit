#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A map that GfxMap.py drew, kept in memory: the background and each layer as SVG path data in tones (the names of
// GfxMapStyle's tones), which NavKit colours as the map style says, both to show the map and to build its GFX. One unit
// is one metre, and y grows down the canvas.
namespace GfxMapSvg {
    // What starts the lines of GfxMap.py's output that hold the map's layers; GfxMap.py's GFX_LAYER_PREFIX.
    inline constexpr std::string_view LINE_PREFIX = "NAVKIT_GFX_LAYER ";

    // A path filled even-odd.
    struct Path {
        std::string tone;
        std::string data;
    };

    using Paths = std::vector<Path>;

    struct Map {
        double width = 0.0;
        double height = 0.0;
        Paths background;
        std::vector<Paths> layers; // in the order of the scene's map-space configs that are not the background

        [[nodiscard]] bool empty() const {
            return width <= 0.0 || height <= 0.0;
        }
    };

    // The colour (#rrggbb) of each tone.
    using Palette = std::map<std::string, std::string, std::less<>>;

    // Collects the map from the lines GfxMap.py prints.
    class Reader {
    public:
        // Reads a line of GfxMap.py's output. Returns whether it held a layer; throws std::runtime_error when it
        // starts like one but can't be read.
        bool read(std::string_view line);

        // The map, once every layer is read. Throws std::runtime_error when any is missing.
        Map finish();

    private:
        Map map;
        bool hasBackground = false;
        std::vector<bool> hasLayer;
    };

    // An SVG document of the canvas's size with @p paths in the colours of @p palette. A transparent rectangle the size
    // of the canvas comes first when @p transparentCanvas is true, so that FFDec keeps an empty layer and fits it to
    // the canvas. Paths of tones that the palette lacks are left out.
    std::string document(const Map& map, const Paths& paths, const Palette& palette, bool transparentCanvas);

    std::string backgroundDocument(const Map& map, const Palette& palette);

    std::string layerDocument(const Map& map, size_t layer, const Palette& palette);

    // A layer drawn over the background, as NavKit shows it.
    struct Raster {
        int width = 0;
        int height = 0;
        std::vector<unsigned char> rgba; // top row first, not premultiplied
        float pixelsPerMetre = 0.0f;
        double left = 0.0; // metres from the canvas's left and top edges to the image's top-left corner
        double top = 0.0;
    };

    // Draws the part of an SVG from (@p left, @p top), @p width by @p height units, at @p pixelsPerUnit, at most
    // @p maximumSide pixels on a side. Throws std::runtime_error when the SVG can't be drawn.
    Raster rasterize(const std::string& svg, double left, double top, double width, double height, double pixelsPerUnit,
        int maximumSide);

    // The width and height of an SVG, in its units. Throws std::runtime_error when it can't be read.
    std::pair<double, double> size(const std::string& svg);

    // An SVG that FFDec exported from a GFX, with each <use> replaced by what it uses, so that nanosvg can draw it.
    // Throws std::runtime_error when the SVG has what nanosvg can't draw, such as images, text or clipping.
    std::string inlineUses(const std::string& svg);

    // Rasterizes @p layer over the background, cropped to what the layer draws (or the whole canvas when it draws
    // nothing) with a margin, at up to @p maximumPixelsPerMetre, and at most @p maximumSide pixels wide and high and
    // @p maximumPixels pixels in all. The background's empty canvas, of the "empty" tone, is transparent, so that the
    // scene shows through it. Throws std::runtime_error when the SVG can't be drawn.
    Raster rasterizeLayer(const Map& map, size_t layer, const Palette& palette, float maximumPixelsPerMetre,
        int maximumSide, size_t maximumPixels);
} // namespace GfxMapSvg
