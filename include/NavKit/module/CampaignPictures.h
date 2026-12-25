#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "../util/GlacierCampaign.h"

/// The pictures of a mod's campaign, which are screenshots of its scene in the game. NavKit chooses what they show from
/// the loaded scene, and takes them once the game runs the mod.
namespace CampaignPictures {
    /// Runs its argument where NavKit's OpenGL context is, and returns once it is done.
    using OnRenderThread = std::function<void(const std::function<void()>&)>;
    /// Runs Blender with the arguments after the executable, logging to the file. Returns whether it finished.
    using RunBlender = std::function<bool(const std::vector<std::string>&, const std::filesystem::path&)>;

    /// The camera's vertical field of view, in degrees.
    inline constexpr float FIELD_OF_VIEW = 50.0f;

    /// Where the camera is and what it looks at, in the game's coordinates.
    struct View {
        Json::Vec3 eye{};
        Json::Vec3 target{};
        /// Who the picture is of, as the game names them, or empty. They may be elsewhere by the time it is taken.
        std::string actor;
    };

    struct Views {
        /// The most promising views of the place, best first: more than the campaign has pictures of it, as the game
        /// can show one darker or emptier than NavKit does.
        std::vector<View> scenery;
        /// Where 47 starts.
        View entrance;
        /// Of each of the campaign's targets.
        std::vector<View> targets;
        /// The scene mesh that was built for them, or empty when they are of the loaded one.
        std::filesystem::path glb;
    };

    /// Chooses the views for the pictures of @p campaign, around where 47 starts, his targets and the navmesh, by how
    /// much NavKit's own rendering of the scene shows in each. The scene mesh is the loaded one, but for a Hitman:
    /// Absolution scene, whose scene mesh is only of what has collision: a whole one is built in @p workDirectory.
    /// Throws when there is no scene mesh.
    Views chooseViews(const GlacierCampaign::Campaign& campaign, const std::filesystem::path& workDirectory,
        const OnRenderThread& onRenderThread, const RunBlender& runBlender);

    struct Screenshot {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels; // RGB, from the top row
    };
    /// Shows a view in the game and returns what the game draws.
    using TakeScreenshot = std::function<Screenshot(const View&)>;

    /// Takes the pictures of @p campaign with @p takeScreenshot, and writes them to @p folder as
    /// <picture's name>.jpg. Returns their names. A view that can't be taken is passed over. Throws when none can.
    std::set<std::string> take(const GlacierCampaign::Campaign& campaign, const Views& views,
        const std::filesystem::path& folder, const TakeScreenshot& takeScreenshot);
} // namespace CampaignPictures
