#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "../include/NavKit/module/BrickModExport.h"

/// What the live-game integration tests check of the HITMAN 3 mods that NavKit makes of 007 First Light's and Hitman:
/// Absolution's scenes.
namespace BrickModChecks {
    float distanceBetween(const std::array<float, 3>& a, const std::array<float, 3>& b);

    /// Runs Blender as BrickModExport::runBlender. Without a wxWidgets application, NavKit's CommandRunner can't.
    bool runBlenderFromTest(const std::vector<std::string>& arguments, const std::filesystem::path& logFile);

    /// Has exportMod use HITMAN 3's packages, which the mod's people, animations and colors need.
    void readHitmanFiles(const std::filesystem::path& hitmanDirectory);

    /// Exports the loaded scene as a HITMAN 3 mod to @p modDirectory, and checks that the mod has what its entities and
    /// resources name.
    BrickModExport::Exported exportMod(const std::filesystem::path& modDirectory, const std::string& name);

    /// Exports the loaded scene as a HITMAN 3 mod into HITMAN's Simple Mod Framework, deploys it, starts its scene in
    /// HITMAN 3 and checks that 47 walks in it. SMF's config.json is restored, the mod removed and the mods deployed
    /// again after. With @p keepPlaying, that is once the player has closed HITMAN.
    void playModInHitman(const std::filesystem::path& hitmanDirectory, const std::string& name, bool keepPlaying);
} // namespace BrickModChecks
