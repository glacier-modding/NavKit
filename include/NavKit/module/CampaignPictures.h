#pragma once

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "../util/GlacierCampaign.h"

/// Renders the pictures of a mod's campaign from the loaded scene, as View > Rendered draws its PRIMs with their
/// textures and the scene's own lights.
namespace CampaignPictures {
    /// Runs its argument where NavKit's OpenGL context is, and returns once it is done.
    using OnRenderThread = std::function<void(const std::function<void()>&)>;
    /// Runs Blender with the arguments after the executable, logging to the file. Returns whether it finished.
    using RunBlender = std::function<bool(const std::vector<std::string>&, const std::filesystem::path&)>;

    /// Renders the pictures of @p campaign to @p folder, as <picture's name>.jpg, and returns their names. The views
    /// are those of the scene, around where 47 starts, his targets and the navmesh, that show the most. The scene mesh
    /// is the loaded one, but for a Hitman: Absolution scene, whose scene mesh is only of what has collision: a whole
    /// one is built in @p workDirectory. Throws when there is no scene mesh to render.
    std::set<std::string> render(const GlacierCampaign::Campaign& campaign, const std::filesystem::path& folder,
        const std::filesystem::path& workDirectory, const OnRenderThread& onRenderThread, const RunBlender& runBlender);
} // namespace CampaignPictures
