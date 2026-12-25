#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class GameConnection;

/// Extracts a whole mission of Hitman: Absolution, which loads only the part of it around a checkpoint: starts the
/// mission at one checkpoint after another through NavKitSDKMod, extracts what is loaded at each, and merges those into
/// one scene without the meshes that more than one part has.
namespace AbsolutionMission {
    /// A part of the running mission, which starts at one of its checkpoints.
    struct Part {
        int index = 0;
        std::string name;
        /// What the game loads for it. A part shares most of them with the ones before and after it.
        std::vector<std::string> sections;
        /// The JSON of points spread over the part that 47 can stand at.
        std::vector<std::string> seedPoints;
    };

    /// NavKitSDKMod's answer to getMissionParts.
    struct Status {
        std::string scene;
        int currentPart = 0;
        /// Whether the current part has loaded and 47 stands in it. The parts are only known then.
        bool started = false;
        std::vector<Part> parts;
    };

    /// The status in @p message, or nothing when it is another message.
    [[nodiscard]] std::optional<Status> readStatus(const std::string& message);

    /// The parts of @p parts to extract for the whole mission, in order: all but those whose sections another part all
    /// has too, and those where 47 has nowhere to stand, such as a checkpoint at the very end, which the game shows the
    /// mission's score at and never starts.
    [[nodiscard]] std::vector<Part> partsToExtract(const std::vector<Part>& parts);

    struct Merged {
        /// The scene, as NavKitSDKMod sends one.
        std::string json;
        size_t meshes = 0;
        /// The meshes left out because they were there already.
        size_t duplicates = 0;
    };

    /// Merges @p scenes, extracted from parts of one mission, and adds @p seedPoints, the JSON of each. A mesh is there
    /// once, from the first scene that has it: the same entity, wherever it is by then, or the same PRIM in the same
    /// place. It has collision, and is visible, when it is so in any of them. Throws when a scene can't be read.
    [[nodiscard]] Merged mergeScenes(
        const std::vector<std::string>& scenes, const std::vector<std::string>& seedPoints);

    /// Extracts every part of the mission that runs in the game on the open connection @p game, and writes the merged
    /// scene as output.nav.json to NavKit's output folder. Leaves the game in the last part. @p throwIfCancelled is
    /// called every second or so, and can throw to stop. Throws when it can't be extracted.
    Merged extract(const GameConnection& game, const std::function<void()>& throwIfCancelled = {});
} // namespace AbsolutionMission
