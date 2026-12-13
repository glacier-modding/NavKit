#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/// Fills in mods that NavKit made of 007 First Light and Hitman: Absolution scenes and that are shared without the
/// games' files: makes those files for HITMAN 3 from the player's own copy of the game, going by the scene
/// (.nav.json) the mod was made of.
namespace NavKit::ModResources {
    /// A scene, and the folder of the mod that was made of it.
    struct Job {
        std::filesystem::path sceneFile;
        std::filesystem::path modDirectory;
    };

    struct Installs {
        std::filesystem::path absolution;
        std::filesystem::path firstLight;
        std::filesystem::path blender;
    };

    struct Check {
        /// How often the files of the mod name a file that NavKit converts from the other game.
        size_t references = 0;
        /// The ones that the mod doesn't have.
        std::vector<std::string> missing;
    };

    /// Looks for the files that the .json files in @p content, a mod's content chunk folder, name.
    [[nodiscard]] Check checkContent(const std::filesystem::path& content);

    /// The mod folder that @p sceneFile is in, directly or deeper, or nothing when it is in none.
    [[nodiscard]] std::optional<std::filesystem::path> modOfScene(const std::filesystem::path& sceneFile);

    /// Why the files for @p job can't be made, or empty when nothing is known to be in the way. Doesn't read the scene.
    [[nodiscard]] std::string problem(const Job& job, const Installs& installs);

    struct Filled {
        size_t prims = 0;
        size_t textures = 0;
        size_t alocs = 0;
        size_t groundTiles = 0;
        std::vector<std::string> warnings;
    };

    /// Loads the scene of @p job and makes the files that its mod lacks, working in @p workDirectory. Files that the
    /// mod has beside them are kept. @p onStep is told what is being done. Throws when they can't be made, and
    /// LivePipeline::Cancelled after LivePipeline::cancel().
    Filled fill(const Job& job, const Installs& installs, const std::filesystem::path& workDirectory,
        const std::function<void(const std::string&)>& onStep);
} // namespace NavKit::ModResources
