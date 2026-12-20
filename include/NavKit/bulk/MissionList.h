#pragma once

#include "BulkGenerator.h"

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

/// The NavKit Bulk Generation Tool's mission list and queue, kept apart from its window so they can be tested.
namespace NavKit::Bulk {
    /// Sorts @p missions by scene path, ignoring case, as the Mission Selector lists them.
    void sortMissionsByScene(std::vector<Mission>& missions);

    /// Appends @p toAdd to @p queue in order, skipping missions already queued. Returns how many were added.
    size_t appendToQueue(std::vector<Mission>& queue, const std::vector<Mission>& toAdd);

    /// Moves the queued missions whose scenes are in @p selectedScenes one place earlier (@p up) or later. A selected
    /// mission already at the end it moves towards stays there, and the selected missions next to it stay behind it.
    void moveQueued(std::vector<Mission>& queue, const std::set<std::string>& selectedScenes, bool up);

    /// The missions the command line's --queue @p arguments name, in the order of the arguments. An argument that is a
    /// whole scene path, ignoring case, names that scene; otherwise it names every scene whose path contains it, in
    /// the order of @p missions. Arguments that name no mission are added to @p unmatched.
    std::vector<Mission> missionsForQueueArguments(const std::vector<Mission>& missions,
        const std::vector<std::string>& arguments, std::vector<std::string>& unmatched);

    /// The scene IOI path in @p input, in lower case as the Mission Selector lists scenes:
    /// assembly:/.../<scene>.entity. It may be given with or without .entity, or as
    /// [assembly:/.../<scene>.entity].pc_entitytemplate, and with spaces around it. Nothing when it is not an assembly
    /// path.
    std::optional<std::string> scenePathFromInput(const std::string& input);

    /// The scenes of the missions added with Add New Mission, as the tool's settings keep them: joined with '|'.
    std::string joinScenePaths(const std::vector<std::string>& scenes);
    std::vector<std::string> splitScenePaths(const std::string& joined);

    /// @p scanned with a mission for each scene in @p newScenes that it does not list, sorted by scene.
    std::vector<Mission> withNewMissions(std::vector<Mission> scanned, const std::vector<std::string>& newScenes);

    /// Whether @p path is @p directory or somewhere inside it.
    bool isInsideDirectory(const std::filesystem::path& path, const std::filesystem::path& directory);

    /// The format version of NavKitBulkGenerationMissions.json; a file with another version is scanned again.
    inline constexpr int missionScanVersion = 1;

    /// A scan of a Hitman folder for missions, as NavKitBulkGenerationMissions.json keeps it.
    struct MissionScan {
        std::string hitmanDirectory;
        /// When the scan ran, as "YYYY-MM-DD HH:MM".
        std::string scanned;
        /// Each mission's scene IOI path.
        std::vector<std::string> scenes;
    };

    std::string writeMissionScanJson(const MissionScan& scan);

    /// The scan in @p json; nothing when it is not a scan, was saved in another format version, or lists no missions.
    std::optional<MissionScan> readMissionScanJson(const std::string& json);
} // namespace NavKit::Bulk
