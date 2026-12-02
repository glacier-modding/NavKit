#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../model/FileSource.h"
#include "../render/Model.h"
#include "../util/GfxMapAlignment.h"
#include "../util/GfxMapStyle.h"
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <wx/dialog.h>

class Gfxf {
    explicit Gfxf() = default;

    struct ExportResult {
        std::uint64_t generation;
        std::string sourceFile;
        std::vector<std::pair<std::string, std::vector<unsigned char>>> layers;
        std::vector<unsigned char> gfx; // the GFX that was loaded; empty for a SWF, which cannot be saved
        std::string error;
        bool javaMissing = false; // FFDec could not start because Java is missing
    };

    // Where a layer image lies: its map plane position comes from the canvas origin (the position of the uncropped
    // image's top-left corner) plus the crop, at one canvas unit per metre; its height is its floor level.
    struct LayerPlacement {
        glm::vec2 cropOffset{0.0f}; // metres from the uncropped image's top-left corner
        glm::vec2 size{0.0f}; // metres
        int slice = -1; // the SLICE_NN number, or -1
        float elevation = 0.0f; // game z
    };

    struct AlignmentResult {
        std::uint64_t generation;
        std::optional<glm::vec2> canvasOrigin;
        float confidence = 0.0f;
        std::vector<float> elevations;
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
    std::atomic_bool building = false;
    std::mutex gfxDataMutex;
    std::vector<unsigned char> gfxData;
    std::uint64_t loadGeneration = 0;
    Model model;
    void buildGfx();

    bool startLoad(const std::string& fileName);

    void placeFromScene();

    void finalizeAlignment();

public:
    static Gfxf& getInstance() {
        static Gfxf instance;
        return instance;
    }

    bool gfxfLoaded = false;
    bool showGfxf = true;
    bool loading = false;
    bool saving = false;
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

    // Draws the map layers of the loaded scene, Navp and GLB (output_background.svg and output_NN.svg) in
    // @p outputDirectory with Blender. Throws on failure.
    static void renderMapLayers(const std::filesystem::path& outputDirectory);

    // Builds output.gfx and output.gfxf in @p outputDirectory from the loaded scene and the map-layer SVGs Blender
    // wrote there (output_background.svg and output_NN.svg), and returns the GFXF's path. Throws on failure; does not
    // show dialogs or load the result.
    std::filesystem::path buildGfxfFiles(const std::filesystem::path& outputDirectory);

    // Places the loaded map on the loaded scene: on its geometry when a GLB is loaded (in the background), else
    // where the scene's map space volumes put a generated map's canvas.
    void alignToScene();
};
