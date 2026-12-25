#pragma once
#include <mutex>
#include <map>
#include <string>
#include <vector>
#include <optional>
#include <thread>
#include <atomic>
#include <functional>
#include <wx/dialog.h>
#include <GL/glew.h>

#include "../../NavWeakness/NavPower.h"
#include "../model/FileSource.h"
#include "../model/Json.h"
#include "../model/Nmsh.h"
#include "../model/ResourceState.h"
#include "../util/AbsolutionResources.h"

struct Vec3;
class RecastAdapter;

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

    void renderExclusionBoxes() const;

    void renderPlannerExcludedBridgeBoxes() const;

    void renderExclusionBoxesForHitTest() const;

    void renderNavMesh();

    void renderNavMeshForHitTest() const;

    void renderKdTree();

    static void updateNavpDialogControls(wxDialog* dialog);

    void showExtractNavpDialog();

    static bool extractNavpFromRpkgs(const std::string& hash);

    /// Lists the navmeshes (NMSH) of the Hitman: Absolution install set in NavKit Settings, to extract and load one.
    void showOpenNavpFromAbsolutionDialog();

    static bool extractNavpFromAbsolution(const AbsolutionResources::LevelResource& resource);

    /// Extracts the navmesh (NMSH) of the loaded Hitman: Absolution scene's level from the install to the output
    /// folder, and loads it on this thread. Returns whether it did; otherwise the log says why not.
    bool loadFromAbsolutionLevel();

    /// Does so in the background, and with @p orBuild builds the navmesh when the level has none.
    void handleOpenNavpOfAbsolutionLevel(bool orBuild);

    static wxDialog* hAbsolutionNavpDialog;

    static std::vector<AbsolutionResources::LevelResource> absolutionNavMeshes;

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
    ResourceState state;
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
    FileSource source;

    std::map<NavPower::Binary::Area*, int> binaryAreaToAreaIndexMap;

    std::string loadedNavpText;

    /// The file formats a nav mesh is read from and saved as. NavKit keeps every nav mesh as a NavPower Navp, whatever
    /// its game, and converts it when it is saved as an NMSH.
    enum class NavMeshFormat { Navp, Nmsh };

    /// The format the nav mesh shown was loaded from: Navp for one loaded from a Navp or Navp.json, or built.
    NavMeshFormat sourceFormat = NavMeshFormat::Navp;

    /// The game the nav mesh shown is for, a Scene game ID: HMA for an NMSH, KNT for a First Light Navp, the scene's
    /// game for a built one, otherwise HM3.
    std::string sourceGame = "HM3";

    /// The NMSH the nav mesh shown was loaded from, so saving it as an NMSH keeps the groups and annotations NavKit
    /// cannot rebuild from the Navp (see Nmsh::fromNavMesh).
    std::optional<Nmsh> sourceNmsh;

    /// "Navp" or "Nmsh", for the source format.
    [[nodiscard]] std::string sourceFormatName() const {
        return sourceFormat == NavMeshFormat::Nmsh ? "Nmsh" : "Navp";
    }

    /// The game of a Navp from its nav graph header: KNT for First Light's, otherwise HM3.
    static std::string gameOfNavp(const NavPower::NavMesh& navMesh);

    /// Writes @p navMesh to @p file as a NAVP of @p game, Scene::GAME_HM3 or Scene::GAME_KNT. A navmesh of the other
    /// game gets @p game's nav graph headers: its JSON, which records the game, is read again as @p game's. Throws when
    /// it can't be written, or for a game without NAVPs.
    static void writeNavp(NavPower::NavMesh& navMesh, const std::filesystem::path& file, const std::string& game);

    static std::string selectedRpkgNavp;

    bool loadNavpFromFile(const std::string& fileName);

    void handleOpenNavpClicked();

    bool saveNavMesh(const std::string& fileName, const std::string& extension);

    void handleSaveNavpClicked();

    /// Saves the nav mesh as a NAVP of @p game, Scene::GAME_HM3 or Scene::GAME_KNT (see writeNavp), whatever game it
    /// was loaded or built for. Returns whether it was saved.
    bool saveNavpForGame(const std::string& fileName, const std::string& game);

    /// Asks for a file and saves the nav mesh to it as a First Light NAVP.
    void handleSaveFirstLightNavpClicked();

    /// Saves the nav mesh as a Hitman: Absolution NMSH (see Nmsh::fromNavMesh). Returns whether it was saved.
    bool saveNmsh(const std::string& fileName);

    void handleSaveNmshClicked();

    bool stairsAreaSelected() const;

    bool plannerExcludedAreaSelected() const;

    bool canBuildNavp() const;

    bool canSave() const;

    void handleEditStairsClicked();

    void handleEditPlannerExcludedClicked();

    void handleBuildNavpClicked();

    static void updateExclusionBoxConvexVolumes();

    /// Joins the planner-excluded bridge boxes of the scene to the nav mesh.
    static void joinBridges(NavPower::NavMesh& targetNavMesh);

    void loadNavMesh(const std::string& fileName, bool isFromJson);

    /// Loads the nav mesh Recast built with the adapter, with the stairs flagged and, for the Navp (not the AIRG's
    /// Navp), the planner-excluded bridges joined.
    void loadBuiltNavMesh(const RecastAdapter& adapter);

    /// Replaces the Recast adapter's Detour nav mesh with one built from the Navp's areas, which the AIRG is generated
    /// from, unless it is already up to date. Returns false if it could not be built.
    bool buildDetourNavMesh();

    /// Loads an Absolution NMSH as the nav mesh.
    void loadNmsh(const std::string& fileName);

    std::optional<std::jthread> backgroundWorker;

    void buildNavp();

    void clear();

    static std::map<std::string, std::string> navpHashIoiStringMap;
    static std::mutex navpHashIoiStringMapMutex;

private:
    /// Replaces the nav mesh with the one made by makeNavMesh, logging and reporting errors with the description.
    /// game is the game it is for, and nmsh, when given, the NMSH makeNavMesh read it from: it becomes sourceNmsh.
    void replaceNavMesh(const std::string& description, const std::function<NavPower::NavMesh()>& makeNavMesh,
        const std::function<std::string(const NavPower::NavMesh&)>& game, std::optional<Nmsh>* nmsh = nullptr);

    static bool areaIsStairs(const NavPower::Area& area);

    bool selectedAreaHasUsage(NavPower::AreaUsageFlags usage) const;

    void toggleSelectedAreaUsage(NavPower::AreaUsageFlags usage);

    static char* openLoadNavpFileDialog();

    static char* openSaveNavpFileDialog();

    static char* openSaveFirstLightNavpFileDialog();

    static char* openSaveNmshFileDialog();

    /// Whether the Recast adapter's Detour nav mesh was built from the current areas.
    std::atomic<bool> detourNavMeshCurrent{false};
};
