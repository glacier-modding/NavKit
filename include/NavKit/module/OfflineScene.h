#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "../util/TemplateResolver.h"

/// Reads a level's scene from the game's files instead of from the running game. A prototype: NavKit's menus don't have
/// it, and its scenes have no lights, materials, terrains, volumes or seed points. See docs/offline-scene-extraction.md.
namespace OfflineScene {
    /// The level of the entity template @p root: its runtime resource ID in Hitman: Absolution, which is read from the
    /// install in NavKit Settings, and its hash in the other games, which are read from the packages that Rpkg has
    /// scanned. Throws std::runtime_error when it can't be read.
    TemplateResolver::Level read(const std::string& game, uint64_t root);

    /// Writes @p level as a scene file that NavKit opens. Throws std::runtime_error when it can't.
    void write(const TemplateResolver::Level& level, const std::string& game, const std::filesystem::path& path);
} // namespace OfflineScene
