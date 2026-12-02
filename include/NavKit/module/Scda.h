#pragma once

#include <array>
#include <atomic>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <glm/glm.hpp>

#include "../model/Json.h"

class rcMeshLoaderGlb;
class wxDialog;

/// Builds the SCDAs of the scene's NavKit scatter boxes, which spread small meshes such as tall grass over the ground.
class Scda {
public:
    static Scda& getInstance() {
        static Scda instance;
        return instance;
    }

    struct Built {
        std::string path; // the SCDA's IOI path, which the box's m_ScatterData must be set to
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

    /// Builds the scatter boxes' SCDAs, with their .meta.json files for Simple Mod Framework, in @p directory.
    /// @p triangles are in game coordinates. Throws when a file can't be written.
    [[nodiscard]] Result build(const std::vector<Json::Scatter>& scatters,
        const std::vector<std::array<glm::vec3, 3>>& triangles, const std::filesystem::path& directory) const;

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

    static wxDialog* hScdaSettingsDialog;

    /// The folder in the output folder that SCDAs are built in.
    static constexpr const char* FOLDER_NAME = "scda";

    static constexpr float DEFAULT_MAXIMUM_SLOPE = 60.0f;

    /// The steepest ground, in degrees, that anything is scattered on.
    float maximumSlope = DEFAULT_MAXIMUM_SLOPE;
    bool skipWater = true;
    std::atomic_bool building = false;
    /// The scatter boxes that are not built, by their SCDA's path.
    std::set<std::string> disabled;

private:
    Scda() = default;

    std::optional<std::jthread> backgroundWorker;
};
