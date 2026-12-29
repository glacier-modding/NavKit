#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "GlacierMaterial.h"
#include "GlacierTexture.h"
#include "TerrainData.h"

namespace Json {
    class Terrain;
}

/// 007 First Light's materials and textures, from its packages, for what NavKit makes of a scene: a HITMAN 3 mod, and
/// the scene mesh. Also those of HITMAN 3's vehicles and glass for the scene mesh, whose shaders are much the same.
/// What reads the packages reads those of the game that Rpkg has.
namespace FirstLightMaterials {
    /// The folder, in the output folder, of the scene mesh's textures.
    constexpr const char* SCENE_FOLDER = "knt-textures";

    /// The folder, in the output folder, of the textures that NavKit makes for a HITMAN 3 scene mesh.
    constexpr const char* HITMAN_SCENE_FOLDER = "hm3-textures";

    /// The file, beside the scene mesh's textures, that names the textures of each material: a JSON object, by MATI
    /// hash, of objects with diffuse, normal and specular file names without extension.
    constexpr const char* SCENE_MATERIALS_FILE = "navkit_materials.json";

    /// Reads the MATIs @p hashes. Leaves out, and logs, those it can't read.
    std::map<std::string, GlacierMaterial::Material> read(const std::set<std::string>& hashes);

    /// The textures of the packages, read into memory.
    class Textures {
    public:
        Textures();

        /// A texture without the images wider or higher than @p maxSide. Throws std::runtime_error when it can't be
        /// read.
        [[nodiscard]] GlacierTexture::Texture load(const std::string& hash, uint16_t maxSide) const;

    private:
        bool isFirstLight;
    };

    /// What a material of the scene mesh looks like in the viewer.
    struct SceneMaterial {
        /// The name of its texture in SceneMaterials::images, or empty for one without.
        std::string texture;
        GlacierMaterial::Blend blend = GlacierMaterial::Blend::None;
        bool cutsOut = false;
        bool isTwoSided = true;
    };

    struct SceneMaterials {
        /// By the hash of the MATI.
        std::map<std::string, SceneMaterial> materials;
        std::map<std::string, GlacierTexture::Image> images;
        std::vector<std::string> failures;
    };

    /// Reads the MATIs @p hashes and the textures of their colors into memory, for a scene mesh that is not written to a
    /// file. Leaves out, and logs, the materials it can't read.
    SceneMaterials readScene(const std::set<std::string>& hashes);

    /// The IOI paths of the HITMAN 3 textures and materials that NavKit makes of First Light's: a TEXT's for
    /// @p platformExtension pc_texture, its TEXD's for pc_mipblock1.
    std::string texturePath(const std::string& name, const std::string& platformExtension);
    std::string materialPath(const std::string& name);

    struct Written {
        /// The IOI paths of the HITMAN 3 materials, by the hash of the First Light material.
        std::map<std::string, std::string> paths;
        size_t textures = 0;
        std::vector<std::string> failures;
    };

    /// Writes @p materials as HITMAN 3 materials with their textures, and the .meta.json files that Simple Mod
    /// Framework needs, to @p content.
    Written writeMod(const std::map<std::string, GlacierMaterial::Material>& materials, const Textures& textures,
        const std::filesystem::path& content);

    /// Writes the textures of @p materials as PNGs, and SCENE_MATERIALS_FILE, to @p folder for the scene mesh. Returns
    /// what could not be written.
    std::vector<std::string> writeScene(const std::map<std::string, GlacierMaterial::Material>& materials,
        const Textures& textures, const std::filesystem::path& folder);

    /// Extracts the materials and textures of the loaded 007 First Light scene to @p folder, and paints the ground of
    /// its terrains from the TDATs and TDPKs in @p terrainFolder, for a scene mesh with textures.
    void extractScene(const std::filesystem::path& folder, const std::filesystem::path& terrainFolder);

    /// Makes the textures of the materials of the loaded HITMAN 3 scene whose first texture is not their color, to
    /// @p folder for a scene mesh with textures: a vehicle's is a mask, and glass's a normal map. The textures of the
    /// other materials are used as they are.
    void extractHitmanScene(const std::filesystem::path& folder);

    /// Writes those of the TEXTs @p hashes that have no TEXD, which are flat colors, to their TGAs in @p folder again:
    /// navkit-rpkg-lib reads their colors from the wrong place, and makes them all blue.
    void replaceSmallTgas(const std::set<std::string>& hashes, const std::filesystem::path& folder);

    /// The MATI of the ground of the terrain with TDAT @p terrainData, or an empty string for one NavKit doesn't know:
    /// neither the scene nor the TDAT names it.
    std::string terrainMaterial(const std::string& terrainData);

    /// Draws the ground of a terrain from the layers of its material.
    class TerrainPainter {
    public:
        /// The metres to a side of the tiles that Glacier2Glb.py splits a terrain into.
        static constexpr float tileSize = 256;

        TerrainPainter(const GlacierMaterial::Material& material, const Textures& textures,
            const Json::Terrain& terrain, const std::filesystem::path& terrainFolder);

        [[nodiscard]] size_t rows() const;
        [[nodiscard]] size_t columns() const;

        /// The ground of tile (@p row, @p column), by y and x, @p side pixels to a side, its first row the one with the
        /// lowest y. Empty for a tile without ground.
        [[nodiscard]] GlacierTexture::Image paint(size_t row, size_t column, uint32_t side) const;

    private:
        struct LayerImage {
            std::vector<GlacierTexture::Image> mips;
            std::array<float, 3> color{};
            std::array<float, 8> transform{};
        };

        TerrainData::LayerGrid grid;
        std::vector<LayerImage> layers;
    };

    /// The name of the texture of a terrain's tile.
    std::string terrainTileName(const std::string& terrainData, size_t row, size_t column);

    /// Paints the tiles of @p terrains that have ground, @p side pixels to a side, and gives each to @p write with its
    /// name, from several threads. Logs the terrains it can't paint. The TDATs and TDPKs are in @p terrainFolder.
    void paintTerrains(const std::vector<Json::Terrain>& terrains, const std::filesystem::path& terrainFolder,
        uint32_t side,
        const std::function<void(const std::string& name, const GlacierTexture::Image& image)>& write);

    /// Writes the painted tile @p image as the HITMAN 3 material materialPath(@p name) and its texture to @p content.
    void writeModTile(
        const std::string& name, const GlacierTexture::Image& image, const std::filesystem::path& content);
} // namespace FirstLightMaterials
