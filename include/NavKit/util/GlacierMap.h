#pragma once

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "../model/Json.h"
#include "NavMeshTriangles.h"

/// The minimap and menu map of a scene without map spaces of its own, such as Hitman: Absolution's, for HITMAN 3: a
/// layer for each floor that the navmesh has, and the resources with which a brick shows the GFXF they are drawn in.
namespace GlacierMap {
    struct Box {
        glm::vec3 low{0.0f};
        glm::vec3 high{0.0f};
    };

    /// A layer of the map: what is in its box is on it, and the game shows it while 47 is.
    struct Floor {
        Box box;
        std::string layer; // SLICE_00 for the lowest
        std::string className; // in the GFXF
        std::string controlPath; // the UICT's IOI path without its extension
    };

    struct Map {
        std::string package; // of the GFXF's classes
        std::string gfxf; // IOI path
        /// Below the level, and as wide as each floor, so each layer's sprite starts at its corner.
        Box background;
        std::vector<Floor> floors; // from the lowest up
    };

    /// The map of brick @p brickName whose navmesh has @p triangles, or nothing when it has no floors.
    [[nodiscard]] std::optional<Map> mapOf(
        const std::string& brickName, const std::vector<NavMeshTriangles::Triangle>& triangles);

    /// The map spaces of @p map as a NavKit scene has them, and their volumes, to draw it.
    struct Spaces {
        std::vector<Json::MapSpaceConfig> configs;
        std::vector<Json::Entity> volumeBoxes;
        std::vector<Json::UIControl> controls;
    };

    [[nodiscard]] Spaces spacesOf(const Map& map);

    /// The factory of the entity that shows @p floor's layer, without its extension.
    [[nodiscard]] std::string controlFactory(const Floor& floor);

    /// A resource that a layer's entity is made of.
    struct Resource {
        std::string path; // IOI path
        std::string type;
        std::vector<unsigned char> data;
        std::vector<std::pair<std::string, std::string>> references; // hashes or IOI paths, each with its flag
    };

    /// The resources of @p map besides its GFXF.
    [[nodiscard]] std::vector<Resource> resourcesOf(const Map& map);
} // namespace GlacierMap
