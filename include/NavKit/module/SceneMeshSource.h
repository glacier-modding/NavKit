#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../model/Json.h"
#include "../model/SceneGeometry.h"
#include "../util/SceneGeometryAssembly.h"

class Scene;

/// What a scene mesh is built of in memory: a copy of the scene's meshes, so that it can be built in the background, and
/// where to read their ALOCs, PRIMs and textures, which are never written to disk.
class SceneMeshSource {
public:
    struct Options {
        /// Whether to leave out the meshes that are outside the include box.
        bool filterToIncludeBox = false;
        /// The levels of detail of the PRIMs to have: bit 0 is the most detailed.
        uint8_t lodMask = 0xFF;
    };

    SceneMeshSource(const Scene& scene, const Options& options);

    /// Why the game's files can't be read now, or an empty string when they can.
    [[nodiscard]] static std::string unavailableReason(const std::string& game);

    /// Logs what is missing. Throws std::runtime_error when there are no triangles.
    [[nodiscard]] std::shared_ptr<const SceneGeometry> build(SceneGeometryAssembly::Kind kind) const;

    /// The materials and textures of @p geometry. Logs those it can't read, which are missing.
    [[nodiscard]] SceneGeometry::Look look(const SceneGeometry& geometry) const;

private:
    [[nodiscard]] SceneGeometry::Look absolutionLook(const std::vector<std::string>& materials) const;

    std::string game;
    std::vector<Json::Mesh> meshes;
    std::vector<Json::Mesh> backdrops;
    std::vector<Json::Actor> actors;
    std::optional<Json::PfBox> includeBox;
    /// What outfits tint the textures of materials with, by MATI.
    std::map<std::string, std::vector<float>> tints;
    std::filesystem::path absolutionFolder;
    uint8_t lodMask;
};
