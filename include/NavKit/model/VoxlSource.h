#pragma once
#include <string>

#include "FileSource.h"

/// Where a loaded VOXL came from, and which ZVoxelSpaceEntity it belongs to, for placing it again when a project opens.
struct VoxlSource {
    FileSource file;
    /// The VOXL resource's hash, when it came from the game or its file is named by it.
    std::string resourceHash;
    /// The ZVoxelSpaceEntity it was built for, when it was built.
    std::string entityId;

    bool operator==(const VoxlSource&) const = default;
};
