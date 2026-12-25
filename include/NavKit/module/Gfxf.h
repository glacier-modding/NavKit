#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../model/ResourceState.h"
#include "../model/FileSource.h"
#include "../render/Model.h"
#include "../util/GfxMapAlignment.h"
#include "../util/GfxMapLayerSwf.h"
#include "../util/GfxMapStyle.h"
#include "../util/GfxMapSvg.h"
#include "../util/GlacierMap.h"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <wx/dialog.h>

class Gfxf {
    explicit Gfxf() = default;

public:
    // What names a map's GFX besides its drawing: the package of its classes (empty for the template's), its layers'
    // names (empty for SLICE_NN) and where the canvas lies in each layer's sprite (see
    // GfxMapLayerSwf::layerCanvasOffset). It comes from the scene the map is built from.
    struct GfxLayout {
        std::string package;
        std::vector<std::string> layerNames;
        std::vector<GfxMapLayerSwf::Point> layerOffsets;
    };

private:
    // The map NavKit built, in tones, until it is saved: its GFX is only built then, in the colours of that time.
    struct BuiltMap {
        GfxMapSvg::Map map;
        GfxLayout layout;
    };

    struct RasterResult {
        std::uint64_t generation;
        bool fresh; // a new map rather than new colours
        std::vector<GfxMapSvg::Raster> layers;
        std::string error;
    };

public:
    // Where a layer image lies: its map plane position comes from the canvas origin (the position of the uncropped
    // image's top-left corner) plus the crop, at one canvas unit per metre; its height is its floor level.
    struct LayerPlacement {
        glm::vec2 cropOffset{0.0f}; // metres from the uncropped image's top-left corner
        glm::vec2 size{0.0f}; // metres
        int slice = -1; // the SLICE_NN number, or -1
        float elevation = 0.0f; // game z
    };

    // A layer of a loaded map, ready to show.
    struct PreparedLayer {
        std::string name;
        LayerPlacement placement;
        GfxMapAlignment::LayerImage alignmentImage; // the cropped layer at FFDec's zoom, for placing it on the scene
        int width = 0;
        int height = 0;
        std::vector<unsigned char> rgba; // what is shown, sharper when drawn from SVG
    };

private:
    struct ExportResult {
        std::uint64_t generation;
        std::string sourceFile;
        std::vector<PreparedLayer> layers;
        std::vector<unsigned char> gfx; // the GFX that was loaded; empty for a SWF, which cannot be saved
        std::string error;
        bool javaMissing = false; // FFDec could not start because Java is missing
        bool fromSvg = false; // whether the layers were drawn from FFDec's SVG rather than its PNG
    };

    struct AlignmentResult {
        std::uint64_t generation;
        std::optional<glm::vec2> canvasOrigin;
        float confidence = 0.0f;
        std::vector<float> elevations;
        bool matchedImages = false; // whether the layer images were matched to the geometry, rather than only heights
    };

    std::mutex resultMutex;
    std::optional<ExportResult> completedLoad;
    std::optional<AlignmentResult> completedAlignment;
    std::optional<std::jthread> alignWorker;
    std::vector<GfxMapAlignment::LayerImage> layerImages;
    std::vector<LayerPlacement> layerPlacements;
    glm::vec2 canvasOrigin{0.0f};
    std::optional<std::jthread> backgroundWorker;
    std::optional<std::jthread> saveWorker;
    std::optional<std::jthread> buildWorker;
    std::mutex gfxDataMutex;
    std::vector<unsigned char> gfxData;
    std::uint64_t loadGeneration = 0;
    Model model;
    // The built map and the palette it is shown in, which saving uses.
    mutable std::mutex builtMapMutex;
    std::shared_ptr<const BuiltMap> builtMap;
    GfxMapSvg::Palette builtMapPalette;
    std::optional<std::jthread> rasterWorker;
    std::optional<RasterResult> completedRaster;
    bool rasterRunning = false;
    bool rasterPending = false;
    bool rasterPendingFresh = false;
    void buildGfx();

    // Shows a map NavKit built, drawing its layers from their SVG.
    void showBuiltMap(BuiltMap map);

    // Draws the built map's layers in the background, in the style's colours; a new map when @p fresh, else the same
    // map in new colours.
    void startRaster(bool fresh);

    void finalizeRaster();

    // Adds a layer's image to the model that is drawn.
    void addLayerMesh(size_t layerIndex, int width, int height, std::vector<unsigned char> rgba);

    // The GFX to save: the loaded one, or that of the built map in the colours it is shown in. Throws on failure.
    std::vector<unsigned char> gfxForSaving();

    bool startLoad(const std::string& fileName);

    void placeFromScene();

    void finalizeAlignment();

public:
    static Gfxf& getInstance() {
        static Gfxf instance;
        return instance;
    }

    ResourceState state;
    bool showGfxf = true;
    bool gfxBuilt = false;
    bool aligning = false;
    float renderScale = 1.0f;
    float renderOpacity = 1.0f;
    int offsetX = 0;
    int offsetY = 0;
    int offsetZ = 0;
    std::string loadedFile;
    FileSource source;
    std::vector<std::string> layerNames;
    size_t selectedLayerIndex = 0;

    // The style that the next map is drawn in.
    GfxMapStyle::Style mapStyle;

    static std::map<std::string, std::string> gfxfHashIoiStringMap;
    static std::mutex gfxfHashIoiStringMapMutex;
    static wxDialog* hGfxfDialog;
    static wxDialog* hGfxfSettingsDialog;

    [[nodiscard]] bool canLoad() const;
    [[nodiscard]] bool canSave() const;

    // Whether the map on screen is one NavKit built, whose colours follow the map style.
    [[nodiscard]] bool hasBuiltMap() const;

    // Draws the built map again in the map style's colours, in the background.
    void recolor();

    void handleOpenGfxfClicked();
    void handleOpenGfxClicked();

    bool loadGfxfFromFile(const std::string& fileName);
    static bool extractGfxfFromRpkgs(const std::string& hash);
    bool exportGfxfToGfxfFile(const std::string& fileName);
    bool exportGfxToGfxFile(const std::string& fileName);
    void setGfxData(std::vector<unsigned char> bytes);

    static std::vector<unsigned char> extractGfxFromGfxf(const std::vector<unsigned char>& gfxfBytes);
    static std::vector<unsigned char> loadGfxFromFile(const std::string& fileName);
    static bool packGfxToGfxfFile(const std::vector<unsigned char>& gfxBytes, const std::string& fileName);

    static char* openSaveGfxfFileDialog();
    void handleSaveGfxfClicked();
    void handleSaveGfxClicked();

    void showExtractGfxfDialog();
    void updateDialogControls(wxDialog* dialog);

    void showGfxfSettingsDialog();

    void loadSettings();

    void saveSettings() const;

    // The styles of the official maps; empty when they can't be read.
    static const std::vector<GfxMapStyle::Preset>& stylePresets();

    void resetDefaults();

    void finalizeLoad();

    void render(const class Shader& shader, const glm::mat4& view, const glm::mat4& projection) const;

    void clear();

    // Whether the scene, Navp and GLB that a map is built from are loaded and no map is being built.
    [[nodiscard]] bool canBuildGfx() const;

    void startGfxBuild();

    // The folder in a build's output folder for what extractMapResources extracts.
    static constexpr const char* MAP_RESOURCES_FOLDER_NAME = "gfx_map";

    // The file in that folder with the style of the map.
    static constexpr const char* MAP_STYLE_FILE_NAME = "style.json";

    // Extracts what GfxMap.py reads besides the scene, Navp and GLB to outputDirectory/gfx_map: the SCDAs of the loaded
    // scene's scatters (tall grass), the names of its materials, and the PRIMs of the meshes with a surface that looks
    // different on the map (roads, fields and water). Without them the map lacks those. The map's style is written
    // there too.
    static void extractMapResources(
        const std::filesystem::path& hitmanDirectory, const std::filesystem::path& outputDirectory);

    // Draws the map layers of the loaded scene, Navp and GLB with Blender, in memory; the files Blender reads are
    // written to @p outputDirectory. The layers are those of @p spaces when there are any, else the scene's own.
    // @p glb is drawn in place of the loaded GLB when it isn't empty.
    // @p runBlender runs Blender in place of NavKit's own way, writing what it prints to the log file. Throws on
    // failure.
    using RunBlender =
        std::function<bool(const std::vector<std::string>& arguments, const std::filesystem::path& logFile)>;
    static GfxMapSvg::Map renderMapLayers(const std::filesystem::path& outputDirectory,
        const GlacierMap::Spaces* spaces = nullptr, const RunBlender& runBlender = {},
        const std::filesystem::path& glb = {});

    // How the loaded scene names the GFX of a map with @p layerCount layers.
    static GfxLayout sceneGfxLayout(size_t layerCount);

    // Builds the GFX of @p map in the colours of @p palette with FFDec. Throws on failure; JavaMissingError when FFDec
    // could not start for want of Java.
    static std::vector<unsigned char> buildMapGfx(
        const GfxMapSvg::Map& map, const GfxMapSvg::Palette& palette, const GfxLayout& layout);

    // Builds output.gfx and output.gfxf in @p outputDirectory from @p map and the loaded scene, in the map style's
    // colours, and returns the GFXF's path. Throws on failure; does not show dialogs or load the result.
    std::filesystem::path buildGfxfFiles(const std::filesystem::path& outputDirectory, const GfxMapSvg::Map& map);

    // Places the loaded map on the loaded scene: on its geometry when a GLB is loaded (in the background), else
    // where the scene's map space volumes put a generated map's canvas.
    void alignToScene();
};
