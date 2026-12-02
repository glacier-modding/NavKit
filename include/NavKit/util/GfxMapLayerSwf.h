#pragma once

#include <cstddef>
#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

// Builds and checks FFDec XML for a layered map GFX in the format the game's own map GFX files use (for example
// polarbear005.gfx): every map layer is a DefineSprite with a frame count of 0 and no ShowFrame of its own, placing
// its shapes at increasing depths with an identity matrix. The sprite is bound through SymbolClass to the template's
// ActionScript class "<package>.SLICE_NN_ZMapView", which the matching "<package>.SLICE_NN" class embeds.
namespace GfxMapLayerSwf {
    // Character IDs used for map layer `layerIndex`. Each layer defines its own background and map shape directly
    // before its sprite, like the game's map GFX files do.
    unsigned int backgroundShapeId(size_t layerIndex);
    unsigned int layerShapeId(size_t layerIndex);
    unsigned int spriteId(size_t layerIndex);

    // "SLICE_NN", with at least two digits.
    std::string sliceName(size_t layerIndex);

    // Map-space configs whose name contains "background", or is or ends with "_SAT" (a satellite background), make
    // the shared background, not a layer (case-insensitive).
    bool isBackgroundMapSpaceName(std::string_view name);

    // The package of a map layer's ZUIControlEntity m_sClassName, such as "_Scene_Mission_Polarbear_Module_005" for
    // "_Scene_Mission_Polarbear_Module_005.SLICE_00" or "scene_skunk" for "scene_skunk.F0", or an empty string when
    // the class name does not name a map layer. HITMAN 1 scenes name their layers SLICE_NN; later scenes name them by
    // floor, F0, F1 and up, with basements B1, B2 and down.
    std::string mapLayerPackage(std::string_view className);

    // The layer part of a map layer's class name ("SLICE_00", "F0" or "B1"), or an empty string when the class name
    // does not name a map layer.
    std::string mapLayerName(std::string_view className);

    // Map layer names in the order of the scene's map-space configs, from the lowest level up: the deepest basement
    // first, then F0, F1 and up; SLICE_NN layers by number.
    std::vector<std::string> orderedLayerNames(std::vector<std::string> names);

    // The settings dialog's name for a map layer FFDec exported to the folder "DefineSprite_<id>_<class>_<class>",
    // where the class is "<package>.SLICE_NN_ZMapView" or "<package>.FNN_ZMapView": "<package>: Level NN", or
    // "Level NN" without a package. Returns an empty string for a sprite that is not a map layer.
    std::string spriteLayerName(std::string_view folderName);

    // The slice number of a map layer named by spriteLayerName, or -1 for other layers.
    int layerSliceNumber(std::string_view layerName);

    // Whether `package` can replace the template's package: an ActionScript identifier without dots, since the
    // document class "<package>_Main" is in the top-level package.
    bool isValidMapPackageName(std::string_view package);

    // A position in metres.
    struct Point {
        double x = 0.0;
        double y = 0.0;
    };

    // The name in the first bytes of a MATI ("blend_gravel_a.mi"), or an empty string.
    std::string materialName(std::string_view mati);

    // Whether a mesh with the material is needed to draw a map: roads, fields, planks and water, like GfxMap.py's
    // GFX_ROAD_MATERIALS, GFX_FIELD_MATERIALS and GFX_WATER_MATERIALS, or the style's roadMaterials `extra`.
    bool isSurfaceMaterial(std::string_view name, std::string_view extra = {});

    // Whether a mesh around the level with the material is land, a building or water, rather than sky, an effect or a
    // plant, like GfxMap.py's GFX_NO_LAND_MATERIALS. Distant mountains are not, unless `mountains` is true.
    bool isLandMaterial(std::string_view name, bool mountains = false);

    // Where a map layer's canvas lies in its sprite. The game puts a layer sprite's origin on the top-left corner
    // (lowest x, highest y) of the bounds of the layer's own map-space volumes together with the background's
    // (satellite) volumes. Those differ from layer to layer, so a canvas shared by all layers sits at a different
    // place in each sprite. `canvas` and `layer` are the top-left corners of the canvas and of the layer's volumes,
    // and `background` that of the background volumes; without any volumes a layer has its canvas at the origin.
    Point layerCanvasOffset(
        const Point& canvas, const std::optional<Point>& layer, const std::optional<Point>& background);

    // Gives each layer its name by height: `names` from the lowest level up (see orderedLayerNames) and the bottom
    // of each layer's volumes, in the order of the scene's map-space configs, which need not go from the lowest level
    // up. Layers keep the order of `names` when the height of one is unknown.
    std::vector<std::string> layerNamesByHeight(
        const std::vector<std::string>& names, const std::vector<std::optional<double>>& bottoms);

    // Turns FFDec XML of a template map GFX into the XML of a GFX with `layerCount` empty map layers whose shapes
    // FFDec's -importShapes then fills from <shape id>.svg files. FFDec fits each SVG into the shape's existing
    // bounds, so the shapes are made the size of the map canvas (`canvasWidth` x `canvasHeight` units, one per
    // metre) for the map to keep its scale and proportions. A non-empty `package` replaces the template's package
    // (Generated_Map) everywhere it is named, including the document class "<package>_Main".
    // `layerNames`, when given, names the layers ("F0", "B1", ...) in place of SLICE_NN, so that the GFX defines the
    // classes the scene's map layers name; it must have `layerCount` names. `layerOffsets`, when given, are where the
    // canvas lies in each layer's sprite (see layerCanvasOffset), as in the game's map GFX files.
    std::string createMapLayerSwfXml(std::string_view templateXml, size_t layerCount, double canvasWidth,
        double canvasHeight, std::string_view package = {}, const std::vector<std::string>& layerNames = {},
        const std::vector<Point>& layerOffsets = {});

    // The width and height of an SVG document (from its viewBox, or else its width and height attributes).
    std::optional<std::pair<double, double>> svgCanvasSize(std::string_view svg);

    // Checks that FFDec XML of a built map GFX has `layerCount` map layers in the game's format. Returns an empty
    // string when it does, or a description of the first problem found.
    std::string validateMapLayerSwfXml(
        std::string_view gfxXml, size_t layerCount, const std::vector<std::string>& layerNames = {});
} // namespace GfxMapLayerSwf
