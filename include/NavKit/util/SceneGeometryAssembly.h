#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../model/Json.h"
#include "../model/SceneGeometry.h"

/// Builds a scene's mesh of its ALOCs or its PRIMs in memory, as Glacier2Glb.py does with Blender for a GLB.
namespace SceneGeometryAssembly {
    struct Resource {
        std::vector<uint8_t> data;
        /// The hashes of the resources that it references, in order: a PRIM's materials.
        std::vector<std::string> references;
    };

    /// The resource with this hash. Called from several threads. Throws std::exception when it can't be read.
    using ReadResource = std::function<Resource(const std::string& hash)>;

    enum class Kind {
        Alocs, // what has collision, and water
        Prims, // the PRIMs that a navmesh is built of
        View, // the PRIMs that the game draws, each at its best level of detail only
    };

    struct Input {
        Kind kind = Kind::Alocs;
        const std::vector<Json::Mesh>& meshes;
        /// Meshes that are drawn, but are no part of the collision. Only a View has them.
        const std::vector<Json::Mesh>& backdrops;
        const std::vector<Json::Actor>& actors;
        /// The box to leave the meshes outside of out, by their bounding spheres.
        std::optional<Json::PfBox> includeBox;
        /// The levels of detail of the PRIMs to have: bit 0 is the most detailed.
        uint8_t lodMask = 0xFF;
        /// Whether the ALOCs and PRIMs are Hitman: Absolution's, whose layers say what is stairs.
        bool isAbsolution = false;
        ReadResource readAloc;
        ReadResource readPrim;
    };

    struct Result {
        SceneGeometry geometry;
        size_t outsideIncludeBox = 0;
        /// The ALOCs and PRIMs that could not be read, and why. Their meshes are missing.
        std::vector<std::string> problems;
    };

    /// The scene's meshes of the kind @p input asks for. Water is made of PRIMs either way, as it seldom has collision.
    Result build(const Input& input);
} // namespace SceneGeometryAssembly
