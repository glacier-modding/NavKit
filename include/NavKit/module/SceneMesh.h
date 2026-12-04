#pragma once
#include <atomic>
#include <map>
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
#include "../model/Json.h"

enum MeshType { ALOC, PRIM };

enum SceneMeshBuildType { INSTANCE, COPY };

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

    std::string loadGlbName;
    std::string saveGlbName;
    std::string lastGlbFileName;
    std::string lastSaveGlbFileName;
    std::string generatedGlbName;
    bool glbLoaded;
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
    bool onlyCollidable = true;
    bool primLods[8];
    bool blendFileBuilt;
    bool extractTextures;
    bool applyTextures;
    static wxDialog* hSceneMeshDialog;
    Model model;

    static char* openSetBlenderFileDialog();

    void loadSettings();

    void loadGlbMesh();

    void handleBuildBlendAndGlbFromSceneClicked();

    static bool copyFile(const std::string& from, const std::string& to, const std::string& filetype);

    void saveGlbMesh(char* glbToCopy, char* newFileName);

    void saveBlendMesh(std::string blendToCopy, std::string newFileName);

    void buildGlbFromNavp(bool alsoLoadIntoUi, bool includePlannerExcludedAreas);

    void buildSceneMeshFromScene();

    void finalizeSceneMeshBuild();

    void renderGlb() const;

    static void renderGlbUsingRecast();

    static char* openLoadGlbFileDialog();

    static char* openSaveGlbFileDialog();

    static char* openSaveBlendFileDialog();

    void setLastLoadFileName(const char* fileName);

    void setLastSaveFileName(const char* fileName);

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
};
