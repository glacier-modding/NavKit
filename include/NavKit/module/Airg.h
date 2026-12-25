#pragma once
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <wx/dialog.h>
#include <map>
#include <GL/glew.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include "../model/FileSource.h"
#include "../model/ResourceState.h"
#include "../model/ReasoningGrid.h"
#include "../util/AbsolutionResources.h"

struct Vec3;
class ReasoningGrid;

enum CellColorDataSource { OFF, AIRG_BITMAP, VISION_DATA, LAYER, DEAD_END };

struct AirgVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec4 color;
};

class Airg {
public:
    explicit Airg();

    ~Airg();

    static GLuint airgLineVao;

    static GLuint airgTriVbo;

    static GLuint airgTriVao;

    static Airg& getInstance() {
        static Airg instance;
        return instance;
    }

    ResourceState state;
    FileSource source;
    bool connectWaypointModeEnabled;
    bool disconnectWaypointModeEnabled;
    bool showAirg;
    bool showAirgIndices;
    bool showRecastDebugInfo;
    CellColorDataSource cellColorSource;
    ReasoningGrid* reasoningGrid;
    int selectedWaypointIndex;
    bool doAirgHitTest;
    bool buildingVisionAndDeadEndData;

    static void resetDefaults();

    void clear();

    static int visibilityDataSize(const ReasoningGrid* reasoningGrid, int waypointIndex);

    static void addWaypointGeometry(std::vector<AirgVertex>& triVerts, std::vector<AirgVertex>& lineVerts,
        const Waypoint& waypoint, bool selected, const glm::vec4& color, bool forceFan = false);

    void renderLayerIndices(int waypointIndex) const;

    void renderCellBitmaps(int waypointIndex, bool selected);

    void renderVisionData(int waypointIndex, bool selected) const;

    void renderAirg();

    void renderAirgForHitTest() const;

    void setSelectedAirgWaypointIndex(int index);

    void connectWaypoints(int startWaypointIndex, int endWaypointIndex);

    void disconnectWaypoints(int startWaypointIndex, int endWaypointIndex);

    void handleOpenAirgClicked();

    void handleSaveAirgClicked();

    bool loadAirgFromFile(const std::string& fileName);

    static void updateAirgDialogControls(wxDialog* dialog);

    void showExtractAirgDialog();

    static bool extractAirgFromRpkgs(const std::string& hash);

    /// Lists the AI grids (AIRG) of the Hitman: Absolution install set in NavKit Settings, to extract and load one.
    void showOpenAirgFromAbsolutionDialog();

    static bool extractAirgFromAbsolution(const AbsolutionResources::LevelResource& resource);

    /// Extracts the AI grids of the loaded Hitman: Absolution scene's level from the install to the output folder, and
    /// loads them, on this thread, as the one HITMAN 3 grid they make. Returns whether it did; otherwise the log says
    /// why not.
    bool loadFromAbsolutionLevel();

    /// Does so in the background, and with @p orBuild builds the grid when the level has none.
    void handleOpenAirgOfAbsolutionLevel(bool orBuild);

    [[nodiscard]] bool canLoad() const;

    [[nodiscard]] bool canSave() const;

    [[nodiscard]] bool canBuildAirg() const;

    void handleBuildAirgClicked();

    static void buildAirg(Airg* airg);

    /// Builds a new grid from the loaded navmesh and scene mesh on this thread, for what needs one right away.
    bool buildNow();

    [[nodiscard]] bool canEnterConnectWaypointMode() const;

    [[nodiscard]] bool canEnterDisconnectWaypointMode() const;

    void handleConnectWaypointClicked();

    void handleDisconnectWaypointClicked();

    std::optional<std::jthread> backgroundWorker;

    void showAirgDialog();

    static void UpdateDialogControls(wxDialog* dialog);

    static wxDialog* hAirgDialog;
    static wxDialog* hExtractAirgDialog;
    static wxDialog* hAbsolutionAirgDialog;
    static std::vector<AbsolutionResources::LevelResource> absolutionAirgs;

    std::string loadedAirgText;

    static std::string selectedRpkgAirg;

    static std::map<std::string, std::string> airgHashIoiStringMap;
    static std::mutex airgHashIoiStringMapMutex;

    static bool saveAirg(Airg* airg, const std::string& fileName);

private:
    static GLuint airgLineVbo;

    static int airgTriCount;

    static int airgLineCount;

    static bool airgDirty;

    static GLuint airgHitTestVao;

    static GLuint airgHitTestVbo;

    static int airgHitTestCount;

    static char* openSaveAirgFileDialog();

    static char* openAirgFileDialog();

    static void loadAirg(Airg* airg, const std::string& fileName);
};
