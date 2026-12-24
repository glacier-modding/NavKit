#pragma once

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "../util/GlacierBrick.h"

class Scene;

/// Exports the loaded HITMAN 3 scene as a Glacier brick for Simple Mod Framework: the brick's .entity.json, its NPCs'
/// .repository.json, and the
/// loaded navmesh, reasoning grid, crowd maps and voxel spaces, and the SCDAs of the scatter boxes, that its entities
/// use, each with its .meta.json and .metadata.json.
class BrickExport {
public:
    static BrickExport& getInstance() {
        static BrickExport instance;
        return instance;
    }

    struct Exported {
        std::filesystem::path brickFile;
        /// The scene that loads the brick, scene_<brick>.entity.json, for a HITMAN 3 brick; empty for First Light.
        std::filesystem::path sceneFile;
        std::vector<std::filesystem::path> resourceFiles;
        size_t entityCount = 0;
        size_t meshCount = 0;
        size_t npcCount = 0;
        std::vector<std::string> warnings;
    };

    /// Whether the scene can be exported: a HITMAN 3 scene is loaded and nothing is being exported.
    [[nodiscard]] bool canExport() const;

    /// Asks for a folder, and exports the brick there in the background, named after the folder.
    void handleExportBrickClicked();

    /// Exports the brick named @p name and its resources to @p directory. Throws when a file can't be written.
    Exported exportBrick(const std::filesystem::path& directory, const std::string& name);

    /// What of @p scene goes in a brick.
    [[nodiscard]] static GlacierBrick::Scene brickScene(const Scene& scene);

    struct Outfits {
        /// The IOI paths of the bricks that have them, for GlacierBrick::Resources::outfitBricks.
        std::vector<std::string> bricks;
        std::vector<std::string> warnings;
    };

    /// Finds the game's bricks that have the outfits of @p npcs, in HITMAN 3's files, which it extracts to
    /// @p workDirectory. Those whose outfit is in none get a suit.
    [[nodiscard]] static Outfits dressNpcs(
        std::vector<GlacierBrick::Npc>& npcs, const std::filesystem::path& workDirectory);

    std::atomic_bool exporting = false;

private:
    BrickExport() = default;

    std::optional<std::jthread> worker;
};
