#pragma once

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <glm/glm.hpp>
#include "../model/FileSource.h"
#include "../model/VoxelSpace.h"
#include "../model/VoxlSource.h"
#include "../render/CoreProfileDraw.h"

class wxDialog;
class rcMeshLoaderGlb;

namespace Json {
    class VoxelSpace;
}

struct LoadedVoxelSpace {
    std::unique_ptr<VoxelSpace::Data> data;
    std::string name;
    FileSource source;
    /// The VOXL's hash, when it came from the game or its file is named by it.
    std::string resourceHash;
    /// The ZVoxelSpaceEntity it was built for, when it was built.
    std::string entityId;
    VoxelSpace::Placement placement;
    /// Whether the placement is that of a ZVoxelSpaceEntity of the scene.
    bool placedInScene = false;
    bool visible = true;
    bool renderGeometryDirty = true;
    glm::uvec3 renderedGridSize{0};
    CoreProfileVertexBuffer faceBuffer;
    CoreProfileVertexBuffer linkBuffer;
    CoreProfileVertexBuffer boundsBuffer;
};

struct VoxlFileToLoad {
    std::string fileName;
    std::string name;
    FileSource source;
    std::string resourceHash;
    /// The ZVoxelSpaceEntity it was built for, when it was built and saved.
    std::string entityId;
};

/// VOXL resources: the octrees of air that flying agents such as drones find their way through, one for each
/// ZVoxelSpaceEntity. Loads them from files and resource packages, draws them in their entity's box, and builds them
/// from the GLB.
class Voxl {
public:
    static Voxl& getInstance() {
        static Voxl instance;
        return instance;
    }

    void render();

    void handleOpenVoxlClicked();

    void handleSaveVoxlClicked();

    void showExtractVoxlDialog();

    static bool extractVoxlsFromRpkgs(const std::vector<std::pair<std::string, std::string>>& hashesAndNames);

    bool loadVoxlFromFiles(const std::vector<VoxlFileToLoad>& files);

    /// Reads a VOXL on the calling thread and adds it to the loaded ones. Throws on failure.
    void loadVoxl(const VoxlFileToLoad& file);

    void saveVoxl(const std::string& fileName, size_t index) const;

    [[nodiscard]] bool canSave() const;

    [[nodiscard]] bool canBuild() const;

    void handleBuildClicked();

    /// Builds the VOXL of @p voxelSpace from @p triangles, in game coordinates, on the calling thread and adds it to
    /// the loaded ones. Throws on failure.
    void buildForVoxelSpace(const Json::VoxelSpace& voxelSpace, const std::vector<std::array<glm::vec3, 3>>& triangles);

    void clear();

    [[nodiscard]] size_t voxelSpaceCount() const;

    [[nodiscard]] std::vector<std::string> voxelSpaceNames() const;

    [[nodiscard]] std::optional<VoxelSpace::Summary> summary(size_t index = 0) const;

    /// Where each loaded VOXL came from, in load order, for the project file.
    [[nodiscard]] std::vector<VoxlSource> voxelSpaceSources() const;

    void setVoxelSpaceSource(size_t index, const FileSource& source);

    /// How many VOXLs have been loaded or built, counting those that replaced one already loaded.
    [[nodiscard]] size_t loadedTotal() const {
        return loadCount.load();
    }

    /// The placement of a ZVoxelSpaceEntity, from the scene.
    [[nodiscard]] static VoxelSpace::Placement placementOf(const Json::VoxelSpace& voxelSpace);

    /// The scene's ZVoxelSpaceEntity that a VOXL belongs to: the one using its hash, the one it was built for, or the
    /// scene's only one. Null when there is none.
    [[nodiscard]] static const Json::VoxelSpace* findVoxelSpace(
        const std::vector<Json::VoxelSpace>& voxelSpaces, const std::string& resourceHash, const std::string& entityId);

    /// The GLB's triangles, in game coordinates.
    [[nodiscard]] static std::vector<std::array<glm::vec3, 3>> glbTriangles(const rcMeshLoaderGlb& mesh);

    bool showVoxl = true;
    bool showVoxlLinks = false;
    std::atomic_bool loading = false;
    std::atomic_bool saving = false;
    std::atomic_bool building = false;
    std::optional<std::jthread> backgroundWorker;
    static std::map<std::string, std::string> voxlHashIoiStringMap;
    static std::mutex voxlHashIoiStringMapMutex;
    static wxDialog* hVoxlDialog;

private:
    Voxl() = default;

    void addVoxelSpace(std::unique_ptr<LoadedVoxelSpace> voxelSpace);

    void updatePlacements();

    static void rebuildRenderGeometry(LoadedVoxelSpace& voxelSpace);

    std::atomic_size_t loadCount = 0;
    mutable std::mutex voxelSpacesMutex;
    std::vector<std::unique_ptr<LoadedVoxelSpace>> voxelSpaces;
    std::vector<std::unique_ptr<LoadedVoxelSpace>> voxelSpacesAwaitingRelease;
};
