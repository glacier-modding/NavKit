#pragma once
#include <atomic>
#include <functional>
#include <wx/dialog.h>
#include <map>
#include <thread>
#include "../model/FileSource.h"
#include "../model/ResourceState.h"
#include "../model/Json.h"
#include "../util/ScatterData.h"

namespace GlacierMap {
    struct Spaces;
} // namespace GlacierMap

class Scene {
public:
    explicit Scene();

    ~Scene();

    static char* openLoadSceneFileDialog();

    static char* openSaveSceneFileDialog();

    void loadRoomsAndVolumes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    /// Writes the scene, with @p map's map spaces and volume boxes in place of its own when there is one.
    bool saveScene(const std::string& fileName, const GlacierMap::Spaces* map = nullptr) const;

    /// Converts the game's scatter containers that link to an SCDA to NavKit scatter data (see
    /// ScatterData::convertGameScatters), and saves the scene to @p sceneFile when any were. Throws when saving fails.
    ScatterData::Conversion convertGameScatters(const std::string& sceneFile);

    void handleOpenSceneClicked();

    void loadSceneFromFile(const std::string& fileName, const FileSource& fileSource);

    void handleSaveSceneClicked();

    void loadScene(
        const std::string& fileName, const std::function<void()>& callback, const std::function<void()>& errorCallback);

    void loadVersion(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadGame(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadMeshes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    /// Adds what NavKitSDKMod does not send of a Hitman: Absolution level, read from the install: the ALOC of each mesh
    /// with collision, which goes in the meshes, and the pathfinder boxes, which are returned.
    std::vector<Json::Entity> loadAbsolutionLevel();

    void loadPfBoxes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadPfSeedPoints(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadVolumeShapes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadCrowds(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadMatis(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadPrimMatis(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void showSceneDialog();

    void setBBox(const float* pos, const float* scale);

    void resetBBoxDefaults();

    void clear();

    void updateSceneDialogControls(wxDialog* dialog) const;

    static Scene& getInstance() {
        static Scene instance;
        return instance;
    }

    std::string loadedSceneFile;
    ResourceState state;
    /// Changes whenever a scene is loaded or cleared.
    std::atomic<unsigned int> revision = 0;
    FileSource source;

    std::vector<Json::Gate> gates;
    std::vector<Json::Room> rooms;
    std::vector<Json::RoomVolume> roomVolumes;
    std::vector<Json::AiAreaWorld> aiAreaWorlds;
    std::vector<Json::AiArea> aiAreas;
    std::vector<Json::Entity> volumeBoxes;
    std::vector<Json::VolumeSphere> volumeSpheres;
    std::vector<Json::VolumeShape> volumeShapes;
    std::vector<Json::Crowd> crowds;
    std::vector<Json::MapSpaceConfig> mapSpaceConfigs;
    std::vector<Json::UIControl> uiControls;
    std::vector<Json::Scatter> scatters;
    std::vector<Json::VoxelSpace> voxelSpaces;
    std::vector<Json::Light> lights;
    std::vector<Json::Actor> actors;
    std::vector<Json::Exit> exits; // of Hitman: Absolution
    std::vector<Json::Usable> usables; // of Hitman: Absolution
    // What the people of Hitman: Absolution's scene do, and how it is lit and drawn.
    std::vector<Json::Behavior> behaviors;
    std::vector<Json::Sequence> sequences;
    std::vector<Json::RenderSettings> postfilters;
    std::vector<Json::RenderSettings> globalLights;
    std::vector<Json::FogBox> fogBoxes;
    std::vector<Json::Terrain> terrains;
    // Large visible meshes that are no part of the collision, such as distant buildings and terrain.
    std::vector<Json::Mesh> backdrops;
    // Smaller visible meshes that the game leaves out of the navmesh, such as lamps. Only bricks and mods have them.
    std::vector<Json::Mesh> decorations;
    std::vector<Json::Mesh> meshes;
    std::vector<Json::Mesh> prims;
    Json::PfBox includeBox;
    std::vector<Json::PfBox> exclusionBoxes;
    std::vector<Json::PfBox> plannerExcludedBridgeBoxes;
    /// The boxes that give the navmesh in them an ERegionMask, in a Hitman: Absolution scene.
    std::vector<Json::PfBox> regionBoxes;
    std::vector<Json::PfSeedPoint> pfSeedPoints;
    std::map<std::string, Json::Mati> matis;
    std::map<std::string, Json::PrimMati> primMatis;
    std::optional<std::jthread> backgroundWorker;
    float bBoxPos[3]{};
    float bBoxScale[3]{};
    bool showBBox;
    bool showAxes;
    int version;
    // The game the scene was extracted from: HM3 (HITMAN 3), KNT (007 First Light) or HMA (Hitman: Absolution).
    // Scenes from before NavKitSDKMod reported it are from HITMAN 3.
    std::string game = GAME_HM3;
    static wxDialog* hSceneDialog;

    static inline const std::string GAME_HM3 = "HM3";
    static inline const std::string GAME_KNT = "KNT";
    static inline const std::string GAME_HMA = "HMA";

    // The name of a game ID, such as "HITMAN 3" for "HM3".
    static std::string gameName(const std::string& gameId);
    // Whether NavKit can extract the meshes of the game's scenes from its game files, which it only can for HITMAN 3.
    static bool canExtractMeshesFromGameFiles(const std::string& gameId);

    const Json::Mesh* findMeshByHashAndIdAndPos(const std::string& hash, const std::string& id, const float* pos) const;

    static inline const std::string OUTPUT_SCENE_FILE_NAME = "output.nav.json";

    const std::vector<std::string>& getLoadErrors() const {
        return loadErrors;
    }

private:
    void recordLoadError(const std::string& section, const std::string& error);

    void showLoadErrorsIfAny();

    std::vector<std::string> loadErrors;
};
