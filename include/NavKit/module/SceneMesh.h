#pragma once
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <wx/dialog.h>
#include <set>
#include <GL/glew.h>

#include "../render/Model.h"
#include "../render/Shader.h"
#include "../model/FileSource.h"
#include "../model/ResourceState.h"
#include "../model/SceneGeometry.h"
#include "../model/Json.h"
#include "SceneMeshSource.h"

enum MeshType { ALOC, PRIM };

enum SceneMeshBuildType { INSTANCE, COPY };

/// What the 3D view draws of the scene. The navmesh is built from the scene mesh whichever it is.
enum class SceneView {
    Mesh, // the scene mesh that was loaded or built
    Alocs, // the scene's collision, read from the game's files
    Prims, // what the game draws, with its textures, read from the game's files
};

class SceneMesh {
    explicit SceneMesh();

    static GLuint tileTextureId;

    static void loadTileTexture();

    static void updateSceneMeshDialogControls(wxDialog* dialog);

public:
    static SceneMesh& getInstance() {
        static SceneMesh instance;
        return instance;
    }

    /// The GLB file that was loaded or built. While builtGeometry is set, it isn't written yet: ensureGlbFile does that.
    std::string loadedGlbFile;
    /// The scene mesh that NavKit built itself, until a GLB is loaded or built in its place.
    std::shared_ptr<const SceneGeometry> builtGeometry;
    /// What the 3D view is to draw. It keeps drawing what it did until that is read.
    SceneView view = SceneView::Mesh;
    std::string generatedGlbName;
    ResourceState state;
    bool showGlb;
    bool loadGlb;
    std::vector<std::string> files;
    std::string glbToLoad;
    std::vector<bool> glbLoadDone;
    std::atomic_bool glbLoadFailed = false;
    FileSource source;
    bool startedSceneMeshGeneration;
    bool blenderSceneMeshBuildStarted;
    bool blenderSceneMeshGenerationDone;
    bool blendFileOnlyBuild;
    bool blendFileAndGlbBuild;
    bool filterToIncludeBox;
    bool errorBuilding;
    bool skipExtractingAlocsOrPrims;
    bool errorExtracting;
    bool extractingResources;
    bool doneExtractingAlocsOrPrims;
    // Each GLB node's name and its [first, end) triangles, in load order. Names can repeat: generic GLBs may reuse
    // them, and a node whose geometry is split across meshes gets one range per run of triangles.
    std::vector<std::pair<std::string, std::pair<int, int>>> objectTriangleRanges;
    bool doGlbHitTest;
    MeshType meshTypeForBuild;
    SceneMeshBuildType sceneMeshBuildType;
    bool primLods[8];
    bool blendFileBuilt;
    bool extractTextures;
    bool applyTextures;
    /// Whether NavKit builds the scene's GLB itself, in memory, rather than with Blender from extracted files.
    bool buildInMemory = true;
    static wxDialog* hSceneMeshDialog;
    Model model;

    static char* openSetBlenderFileDialog();

    void loadSettings();

    void loadGlbMesh();

    /// Finds which meshes are glass and which cast shadows, by their MATIs in the scanned HITMAN packages.
    void applyRenderStates();

    /// The PRIMs of the scene's backdrops, such as its sky.
    static std::set<std::string> backdropPrims();

    void handleBuildBlendAndGlbFromSceneClicked();

    static bool copyFile(const std::string& from, const std::string& to, const std::string& filetype);

    void saveGlbMesh(const std::string& sourcePath, const std::string& destinationPath);

    void saveBlendMesh(std::string blendToCopy, std::string newFileName);

    void buildGlbFromNavp(bool alsoLoadIntoUi, bool includePlannerExcludedAreas);

    void buildSceneMeshFromScene();

    /// Whether NavKit builds the scene's GLB itself, in memory: when buildInMemory is set, unless the scene has the
    /// terrain of 007 First Light. Blender builds the others, and every .blend.
    [[nodiscard]] bool canBuildInMemory() const;

    /// Draws @p newView from now on, and reads it from the game's files first when it hasn't been.
    void setView(SceneView newView);

    /// What to draw of the scene now, or null for nothing.
    [[nodiscard]] const Model* drawnModel() const;

    /// Reads what the view is to draw, and uploads it when it is read. For the main thread, each frame.
    void updateViews();

    /// Writes the GLB of a scene mesh that is only in memory to loadedGlbFile, for what reads the file. Returns false,
    /// having logged why, when it can't.
    bool ensureGlbFile();

    void finalizeSceneMeshBuild();

    void renderGlb() const;

    static char* openLoadGlbFileDialog();

    static char* openSaveGlbFileDialog();

    static char* openSaveBlendFileDialog();

    void handleOpenGlbClicked();

    void loadGlbFromFile(const std::string& fileName, const FileSource& fileSource);

    [[nodiscard]] bool isLoadingGlb() const;

    void handleSaveGlbClicked();

    void handleSaveBlendClicked();

    [[nodiscard]] bool canLoad() const;

    static bool canBuildGlbFromNavp();

    [[nodiscard]] bool canBuildGlbFromScene() const;

    bool canSaveBlend() const;

    [[nodiscard]] bool canBuildBlendFromScene() const;

    [[nodiscard]] bool canBuildBlendAndGlbFromScene() const;

    void handleBuildGlbFromSceneClicked();

    void handleBuildBlendFromSceneClicked();

    void handleBuildGlbFromNavpClicked();

    void finalizeLoad();

    [[nodiscard]] std::string buildPrimLodsString() const;

    void saveSceneMeshSettings() const;

    void resetDefaults();

    void clear();

    void showSceneMeshDialog();

    std::optional<std::jthread> backgroundWorker;

    void finalizeExtractResources();

    bool shouldExtractTextures() const;

    void extractResourcesAndStartSceneMeshBuild();

    // Writes a GLB of each of the Absolution scene's PRIMs to the output folder's prim folder.
    void extractAbsolutionPrims();

    // Writes a GLB of each of the Absolution scene's ALOCs to the output folder's aloc folder.
    void extractAbsolutionAlocs();

    // Why NavKit cannot build a GLB for a scene from the game.
    static std::string meshesNotExtractableMessage(const std::string& gameId);

    /// Whether @p mesh has collision. The scene has every mesh, for the brick export and PRIM scene meshes;
    /// NavKitSDKMod sends an empty or "null" ALOC hash for one without, which an ALOC scene mesh leaves out.
    static bool hasAloc(const Json::Mesh& mesh);

    /// The PRIMs of the meshes of a Hitman: Absolution scene that have collision, which its scene mesh is built of.
    static std::set<std::string> collidablePrims(const std::vector<Json::Mesh>& meshes);

    /// The ALOCs of the meshes of a Hitman: Absolution scene that have collision.
    static std::set<std::string> collidableAlocs(const std::vector<Json::Mesh>& meshes);

    /// Writes to @p file a scene with the meshes of @p meshes that have an ALOC, for navkit-rpkg-lib to extract their
    /// ALOCs from: it can't read a "null" ALOC hash. Returns false, having logged why, when it can't be written.
    static bool writeAlocExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file);

    /// Whether @p mesh has a PRIM. The meshes of ZPrimitiveProxyEntity entities are collision only. NavKitSDKMod before
    /// v1.11.1 gave them the TBLU of their entity, as "<TBLU>", in place of a PRIM hash.
    static bool hasPrim(const Json::Mesh& mesh);

    /// Writes the meshes of @p meshes that have a PRIM to @p file, a scene to extract PRIMs from.
    static bool writePrimExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file);

private:
    /// What decides what a view of the scene has: the scene, and the settings.
    struct ViewKey {
        unsigned int sceneRevision = 0;
        bool filterToIncludeBox = false;
        uint8_t lodMask = 0;

        bool operator==(const ViewKey&) const = default;
    };

    /// The scene's ALOCs or PRIMs, for drawing.
    struct View {
        enum class State { None, Reading, Read, Ready, Failed };
        std::atomic<State> state = State::None;
        ViewKey key;
        Model model;
    };

    void buildSceneMeshInMemory();

    [[nodiscard]] uint8_t lodMask() const;
    [[nodiscard]] ViewKey currentViewKey() const;
    [[nodiscard]] SceneMeshSource sceneMeshSource() const;

    View alocView;
    View primView;
    std::optional<std::jthread> viewWorker; // after the views, which it writes to

    /// What builtGeometry was built of, for reading its textures again when it is saved.
    std::shared_ptr<const SceneMeshSource> builtSource;
    ViewKey builtKey;
    MeshType builtType = ALOC;
    bool builtWithTextures = false;

    std::mutex glbFileMutex;
    bool glbFileWritten = false;

    static bool writeExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file,
        const char* type, bool (*hasResource)(const Json::Mesh&));
};
