#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "../model/Json.h"

/// What NavKit reads of a Hitman: Absolution level from the install, as NavKitSDKMod does not send it: the level's
/// pathfinder boxes, and the collision mesh (ALOC) that belongs to each render primitive (PRIM).
///
/// A level's entities are in its entity template (TEMP), whose blueprint (TBLU) names them. Both are 32-bit serialized
/// structures following a 16-byte BIN2 header, in which every pointer is an offset from the pointer's own position.
namespace AbsolutionLevel {
    struct Level {
        /// The level's ZPFBoxEntity entities in world space, with the type and the ERegionMask each has.
        std::vector<Json::Entity> pathfinderBoxes;
        /// The runtime resource ID of the ALOC of each PRIM that has one.
        std::map<uint64_t, uint64_t> alocOfPrim;
    };

    /// The library that most of the scene's meshes are in, which is the level's own. An entity's ID in an Absolution
    /// scene starts with the low half of its blueprint's runtime resource ID, such as 93d61c2a, and ends with the
    /// entity's index in it. Zero when no mesh has such an ID.
    uint32_t levelLibrary(const std::vector<Json::Mesh>& meshes);

    /// The pathfinder boxes in an entity template, given its data, its blueprint's and the library of the blueprint.
    /// Boxes that only make collision, or do nothing, are left out. Throws std::runtime_error when the data ends early.
    std::vector<Json::Entity> parsePathfinderBoxes(
        const std::vector<uint8_t>& entityTemplate, const std::vector<uint8_t>& blueprint, uint32_t library);

    /// Reads the level whose entities are in @p library from the install. Throws std::runtime_error when the folder is
    /// not an Absolution install.
    Level read(const std::filesystem::path& absolutionFolder, uint32_t library);
} // namespace AbsolutionLevel
