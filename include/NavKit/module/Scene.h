#pragma once
#include <atomic>
#include <functional>
#include <wx/dialog.h>
#include <map>
#include <thread>
#include "../model/FileSource.h"
#include "../model/Json.h"
#include "../util/ScatterData.h"

class Scene {
public:
    explicit Scene();

    ~Scene();

    static char* openLoadSceneFileDialog();

    static char* openSaveSceneFileDialog();

    void setLastLoadFileName(const char* fileName);

    void setLastSaveFileName(char* file_name);

    void loadRoomsAndVolumes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    bool saveScene(const std::string& fileName) const;

    /// Converts the game's scatter containers that link to an SCDA to NavKit scatter data (see
    /// ScatterData::convertGameScatters), and saves the scene to @p sceneFile when any were. Throws when saving fails.
    ScatterData::Conversion convertGameScatters(const std::string& sceneFile);

    void handleOpenSceneClicked();

    void loadSceneFromFile(const std::string& fileName, const FileSource& fileSource);

    void handleSaveSceneClicked();

    void loadScene(
        const std::string& fileName, const std::function<void()>& callback, const std::function<void()>& errorCallback);

    void loadVersion(simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

    void loadMeshes(const std::function<void()>& errorCallback,
        simdjson::simdjson_result<simdjson::ondemand::document>& jsonDocument);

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

    std::string lastLoadSceneFile;
    bool sceneLoaded;
    std::atomic_bool loading = false;
    FileSource source;

    std::vector<Json::Gate> gates;
    std::vector<Json::Room> rooms;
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
    // Large visible meshes that are no part of the collision, such as distant buildings and terrain.
    std::vector<Json::Mesh> backdrops;
    std::vector<Json::Mesh> meshes;
    std::vector<Json::Mesh> prims;
    Json::PfBox includeBox;
    std::vector<Json::PfBox> exclusionBoxes;
    std::vector<Json::PfBox> plannerExcludedBridgeBoxes;
    std::vector<Json::PfSeedPoint> pfSeedPoints;
    std::map<std::string, Json::Mati> matis;
    std::map<std::string, Json::PrimMati> primMatis;
    std::optional<std::jthread> backgroundWorker;
    float bBoxPos[3]{};
    float bBoxScale[3]{};
    bool showBBox;
    bool showAxes;
    int version;
    static wxDialog* hSceneDialog;

    const Json::Mesh* findMeshByHashAndIdAndPos(const std::string& hash, const std::string& id, const float* pos) const;

    static inline const std::string OUTPUT_SCENE_FILE_NAME = "output.nav.json";

    const std::vector<std::string>& getLoadErrors() const {
        return loadErrors;
    }

private:
    void recordLoadError(const std::string& section, const std::string& error);

    void showLoadErrorsIfAny();

    std::string loadSceneName;
    std::string saveSceneName;
    std::vector<std::string> loadErrors;
};
