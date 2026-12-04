#pragma once

#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <glm/glm.hpp>

#include "../model/Json.h"
#include "../render/CoreProfileDraw.h"
#include "../util/ScatterData.h"

class rcMeshLoaderGlb;
class wxDialog;

/// Builds the SCDAs of the scene's NavKit scatter boxes, which spread small meshes such as tall grass over the ground,
/// and shows loaded SCDAs in their scatter boxes.
class Scda {
public:
    static Scda& getInstance() {
        static Scda instance;
        return instance;
    }

    struct Built {
        // The SCDA's IOI path, which the box's m_ScatterData must be set to; empty for a converted container of the
        // game's, which keeps its own.
        std::string path;
        std::string hash;
        std::string name; // of the box
        std::filesystem::path file;
        std::filesystem::path metaFile; // for Simple Mod Framework
        std::filesystem::path metadataFile; // for Simple Mod Framework v3
        size_t instanceCount = 0;
        bool needsScatterData = false; // whether the box's m_ScatterData is another one, or not set
    };

    struct Result {
        std::vector<Built> built;
        std::vector<std::string> warnings;
    };

    /// The game's SCDAs, by hash.
    using OfficialScdas = std::map<std::string, std::vector<ScatterData::Kind>>;

    /// Builds the scatter boxes' SCDAs, with their .meta.json files for Simple Mod Framework, in @p directory.
    /// @p triangles are in game coordinates. A converted container of the game's only gets plants where its official
    /// SCDA in @p officials has them, and is left out when that is missing. Throws when a file can't be written.
    [[nodiscard]] Result build(const std::vector<Json::Scatter>& scatters,
        const std::vector<std::array<glm::vec3, 3>>& triangles, const std::filesystem::path& directory,
        const OfficialScdas& officials = {}) const;

    /// Reads the official SCDAs of the converted containers among @p scatters: @p extract gives the file of a hash,
    /// and throws when it can't. Those that can't be read are left out, with a warning each in @p warnings.
    static OfficialScdas readOfficialScdas(const std::vector<Json::Scatter>& scatters,
        const std::function<std::filesystem::path(const std::string& hash)>& extract,
        std::vector<std::string>& warnings);

    /// The triangles of a GLB in game coordinates, without those of water when it is skipped.
    [[nodiscard]] std::vector<std::array<glm::vec3, 3>> groundTriangles(const rcMeshLoaderGlb& mesh) const;

    /// Points the scene's scatters at the built SCDAs, so that a map GFX built next shows them.
    static void useBuilt(const std::vector<Built>& built);

    [[nodiscard]] bool canBuild() const;

    void handleBuildClicked();

    void clear();

    void loadSettings();

    void saveSettings() const;

    void showSettingsDialog();

    static void updateSettingsDialogList();

    /// The scene scatter whose box an SCDA file belongs in: the one whose m_ScatterData is the file's hash, or the
    /// NavKit scatter box that it was built for. Nothing when no scatter matches.
    [[nodiscard]] static std::optional<size_t> scatterForFile(
        const std::vector<Json::Scatter>& scatters, const std::filesystem::path& file);

    /// The lines that show @p kinds in the box of @p scatter, in render coordinates: the box's edges, and a stalk for
    /// each instance that is as tall as its scale and leans as it does.
    [[nodiscard]] static std::vector<CoreProfileVertex> instanceLines(
        const Json::Scatter& scatter, const std::vector<ScatterData::Kind>& kinds);

    /// Shows @p kinds in the box of @p scatter, in place of any SCDA shown in that box before.
    void show(const Json::Scatter& scatter, const std::vector<ScatterData::Kind>& kinds, const std::string& name);

    /// What tells a scatter box apart from the others, so that each box shows one SCDA: its entity and the instance it
    /// is in, as the game's containers of a scene are all in the same instance.
    [[nodiscard]] static std::string boxKey(const Json::Scatter& scatter);

    /// Loads SCDA files and shows them in their scatter boxes. When a file matches no scatter, asks which box to show
    /// it in if @p askForBox, and otherwise skips it.
    void loadFiles(const std::vector<std::filesystem::path>& files, bool askForBox);

    void handleOpenScdaClicked();

    /// The items of the Open Scda from Rpkg picker: the SCDAs in @p rpkgHashes that the scene's scatters use, as
    /// "<box name> (<hash>)" in the scene's order, then every other one as its hash.
    [[nodiscard]] static std::vector<std::string> rpkgPickerItems(
        const std::vector<Json::Scatter>& scatters, const std::set<std::string>& rpkgHashes);

    /// The hash of an item of the Open Scda from Rpkg picker.
    [[nodiscard]] static std::string hashOfPickerItem(const std::string& item);

    void showExtractScdaDialog();

    /// Extracts SCDAs from the RPKG files and shows them in their scatter boxes, asking for the box of any that no
    /// scatter uses. Returns whether they were extracted.
    bool extractFromRpkgs(const std::vector<std::string>& hashes);

    [[nodiscard]] bool canLoad() const;

    [[nodiscard]] size_t loadedCount() const;

    /// Draws the loaded SCDAs. Called on the thread with the GL context.
    void renderScatterData();

    /// Unloads the loaded SCDAs.
    void clearLoaded();

    static wxDialog* hScdaSettingsDialog;
    static wxDialog* hScdaDialog;

    /// The hashes of the SCDAs in the game's RPKG files, found when they are scanned.
    static std::set<std::string> rpkgHashes;
    static std::mutex rpkgHashesMutex;

    bool showScda = true;

    /// The folder in the output folder that SCDAs are built in.
    static constexpr const char* FOLDER_NAME = "scda";

    static constexpr float DEFAULT_MAXIMUM_SLOPE = 60.0f;

    /// The steepest ground, in degrees, that anything is scattered on.
    float maximumSlope = DEFAULT_MAXIMUM_SLOPE;
    bool skipWater = true;
    std::atomic_bool building = false;
    /// The scatter boxes that are not built, by the hash of the SCDA NavKit builds for them.
    std::set<std::string> disabled;

private:
    Scda() = default;

    struct Loaded {
        std::string boxKey; // boxKey() of the box it is shown in
        std::string name;
        size_t instanceCount = 0;
        std::vector<CoreProfileVertex> lines;
        bool uploaded = false;
        CoreProfileVertexBuffer buffer;
    };

    std::optional<std::jthread> backgroundWorker;
    mutable std::mutex loadedMutex;
    std::vector<std::unique_ptr<Loaded>> loaded;
    std::vector<std::unique_ptr<Loaded>> loadedAwaitingRelease;
};
