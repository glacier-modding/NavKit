#pragma once
#include <mutex>
#include <map>
#include <string>
#include <vector>
#include <optional>
#include <thread>
#include <atomic>
#include <wx/dialog.h>
#include <GL/glew.h>

#include "../../NavWeakness/NavPower.h"
#include "../model/FileSource.h"
#include "../model/Json.h"
#include "../util/AbsolutionResources.h"

struct Vec3;

namespace NavPower {
    class Area;

    namespace Binary {
        class Area;
    }

    class NavMesh;
} // namespace NavPower

class Navp {
public:
    explicit Navp();

    ~Navp();

    static int navMeshTriCount;

    static GLuint hitTestVBO;

    static GLuint hitTestVAO;

    static GLuint navMeshLineVBO;

    static GLuint navMeshLineVAO;

    static GLuint navMeshTriVBO;

    static GLuint navMeshTriVAO;

    static wxDialog* hNavpDialog;

    static int navMeshLineCount;

    static int hitTestTriCount;

    static bool navMeshDirty;

    static bool hitTestDirty;

    static int lastSelectedArea;

    static void updateNavMeshBuffers(const NavPower::NavMesh* navMesh, int selectedIndex);

    static int getTotalAreaCount(const NavPower::NavMesh* navMesh);
    static NavPower::Area& getAreaByIndex(const NavPower::NavMesh* navMesh, int index);

    static void updateHitTestBuffers(const NavPower::NavMesh* navMesh);

    void renderPfSeedPoints() const;

    void renderPfSeedPointsForHitTest() const;

    static Navp& getInstance() {
        static Navp instance;
        return instance;
    }

    static Navp& getAirgInstance() {
        static Navp instance;
        return instance;
    }

    void renderExclusionBoxes() const;

    void renderPlannerExcludedBridgeBoxes() const;

    void renderExclusionBoxesForHitTest() const;

    void renderNavMesh();

    void renderNavMeshForHitTest() const;

    void renderKdTree();

    void finalizeBuild();

    static void updateNavpDialogControls(wxDialog* dialog);

    void showExtractNavpDialog();

    static bool extractNavpFromRpkgs(const std::string& hash);

    /// Lists the navmeshes (NMSH) of the Hitman: Absolution install set in NavKit Settings, to extract and load one.
    void showOpenNavpFromAbsolutionDialog();

    static bool extractNavpFromAbsolution(const AbsolutionResources::NavMeshResource& resource);

    /// Converts an Absolution NMSH to a Navp JSON in the output folder's nmsh folder, and returns the JSON's path.
    static std::filesystem::path convertNmshToNavpJson(const std::filesystem::path& nmshPath);

    static wxDialog* hAbsolutionNavpDialog;

    static std::vector<AbsolutionResources::NavMeshResource> absolutionNavMeshes;

    void buildAreaMaps();

    struct CachedKdNode {
        uint32_t depth;
        NavPower::BBox bbox;
        NavPower::Binary::Area* pArea;
        bool isLeaf;
        NavPower::Axis axis;
        NavPower::Binary::KDNode* node;
        int parentIndex = -1;
    };
    std::vector<CachedKdNode> kdTreeNodes;
    std::map<NavPower::Binary::Area*, CachedKdNode*> cachedKdNodes;
    bool doZRenderOffset;

    void setSelectedNavpAreaIndex(int index);

    void setSelectedPfSeedPointIndex(int index);

    void setSelectedExclusionBoxIndex(int index);

    NavPower::NavMesh* navMesh{};
    std::map<NavPower::Binary::Area*, NavPower::Area*> binaryAreaToAreaMap;
    std::map<Vec3, NavPower::Area*> posToAreaMap;
    int selectedNavpAreaIndex;
    std::optional<NavPower::BBox> selectedLeafBBox;
    int selectedPfSeedPointIndex;
    int selectedExclusionBoxIndex;
    bool navpLoaded;
    bool showNavp;
    bool showKdTree;
    bool showNavpIndices;
    bool showPfExclusionBoxes;
    bool showPfBridgeBoxes;
    bool showPfSeedPoints;
    bool showRecastDebugInfo;
    bool doNavpHitTest;
    bool doNavpExclusionBoxHitTest;
    bool doNavpPfSeedPointHitTest;
    bool loading;
    FileSource source;

    bool stairsCheckboxValue;

    std::map<NavPower::Binary::Area*, int> binaryAreaToAreaIndexMap;

    std::string loadedNavpText;

    static std::string selectedRpkgNavp;

    void setLastLoadFileName(const char* fileName);

    void setLastSaveFileName(const char* fileName);

    bool loadNavpFromFile(const std::string& fileName);

    void handleOpenNavpClicked();

    bool saveNavMesh(const std::string& fileName, const std::string& extension);

    void handleSaveNavpClicked();

    bool stairsAreaSelected() const;

    bool plannerExcludedAreaSelected() const;

    bool canBuildNavp() const;

    bool canSave() const;

    void handleEditStairsClicked();

    void handleEditPlannerExcludedClicked();

    void handleBuildNavpClicked();

    static void updateExclusionBoxConvexVolumes();

    void setStairsFlags() const;

    void joinBridges() const;

    void loadNavMesh(const std::string& fileName, bool isFromJson, bool isFromBuildingNavp, bool isFromBuildingAirg);

    /// Loads an Absolution NMSH by converting it to a Navp JSON first.
    void loadNmsh(const std::string& fileName);

    std::atomic<bool> navpBuildDone{false};

    bool building;

    std::optional<std::jthread> backgroundWorker;

    void buildNavp();

    void clear();

    static std::map<std::string, std::string> navpHashIoiStringMap;
    static std::mutex navpHashIoiStringMapMutex;

private:
    static bool areaIsStairs(const NavPower::Area& area);

    bool selectedAreaHasUsage(NavPower::AreaUsageFlags usage) const;

    void toggleSelectedAreaUsage(NavPower::AreaUsageFlags usage);

    static char* openLoadNavpFileDialog();

    static char* openSaveNavpFileDialog();

    std::string loadNavpName;
    std::string lastLoadNavpFile;
    std::string saveNavpName;
    std::string lastSaveNavpFile;
    std::string outputNavpFilename = "output.navp";
};
