#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "AbsolutionTexture.h"

/// Hitman: Absolution's render primitives (PRIM), and the GLBs of them that NavKit builds a scene's mesh from.
///
/// The PRIM reading is adapted from HitmanAbsolutionEditor (https://github.com/pavledev/HitmanAbsolutionEditor,
/// src/Resources/RenderPrimitive.cpp), by pavledev, licensed under the GNU General Public License v3.0.
namespace AbsolutionPrim {
    /// The geometry of one mesh of a PRIM, in the game's coordinates (Z up).
    struct SubMesh {
        /// Which levels of detail the mesh is drawn at: bit 0 is the most detailed.
        uint8_t lodMask = 0;
        /// x, y and z of each vertex.
        std::vector<float> positions;
        /// Three vertex indices per triangle.
        std::vector<uint32_t> indices;
        /// u and v of each vertex's first texture coordinates, v down from the top of the texture.
        std::vector<float> uvs;
        /// x, y and z of each vertex's normal.
        std::vector<float> normals;
        /// Which of the PRIM's resource references is the mesh's material.
        uint16_t materialId = 0;
    };

    /// The meshes of a PRIM resource's data. Skips the objects that are not meshes. Throws std::runtime_error when the
    /// data is not a PRIM or ends early.
    std::vector<SubMesh> parse(const std::vector<uint8_t>& data);

    /// The name Glacier2Glb.py reads a mesh's level of detail from: "<name>_<index>_lod<mask in hex>".
    std::string subMeshNodeName(const std::string& primName, size_t index, uint8_t lodMask);

    /// The image a mesh's material draws.
    struct MeshTexture {
        /// The image's path, relative to the GLB.
        std::string path;
        /// Whether the image's alpha cuts out parts of the mesh, as in foliage, which is then drawn from both sides.
        bool alphaMask = false;
    };

    /// Writes the meshes as a GLB, one node per mesh named by subMeshNodeName, converted to glTF's Y up, with their
    /// texture coordinates. A mesh whose material ID @p textures has gets a material drawing that image, and one whose
    /// material ID @p materialNames has gets a plain material of that name. Throws std::runtime_error when the GLB
    /// cannot be written.
    void writeGlb(const std::vector<SubMesh>& subMeshes, const std::string& primName, const std::filesystem::path& path,
        const std::map<uint16_t, MeshTexture>& textures = {},
        const std::map<uint16_t, std::string>& materialNames = {});

    /// A runtime resource ID as the scene and file names write it, such as "80000292BA2C5E17".
    std::string resourceIdName(uint64_t resourceId);

    /// The runtime resource ID a scene names a PRIM by, such as "80000292BA2C5E17". Empty when it is not one.
    std::optional<uint64_t> parsePrimHash(const std::string& primHash);

    /// The texture that a material draws as its diffuse color.
    struct DiffuseTexture {
        uint64_t textId = 0;
        /// Whether the texture's alpha cuts out parts of what has the material.
        bool cutsOut = false;
    };

    /// The diffuse textures of the materials @p matiIds, by material, read from the Absolution install. Gives each
    /// texture's image to @p use, once, from several threads: all of a level's would not fit in memory at their full
    /// size. A texture that @p use throws std::runtime_error for is left out. Adds to @p missing the materials and
    /// textures that could not be found or read, and why.
    std::map<uint64_t, DiffuseTexture> readDiffuseTextures(const std::filesystem::path& absolutionFolder,
        const std::set<uint64_t>& matiIds,
        const std::function<void(uint64_t textId, AbsolutionTexture::Image image)>& use,
        std::vector<std::string>& missing);

    /// The result of extracting a scene's PRIMs.
    struct ExtractResult {
        size_t written = 0;
        /// The PRIMs no header library of the install lists, or that could not be read.
        std::vector<std::string> missing;
        size_t texturesWritten = 0;
        /// The materials and textures that could not be found or read, and why.
        std::vector<std::string> missingTextures;
    };

    /// The folder in a PRIM output folder that extract writes the textures to.
    inline const std::string TEXTURE_FOLDER_NAME = "textures";

    /// Writes "<primHash>.glb" to @p outputFolder for each PRIM, read from the Absolution install. With
    /// @p withTextures, also writes the diffuse texture of each mesh's material to the textures folder as
    /// "<textureHash>.png", and gives the mesh a material drawing it. Throws std::runtime_error when the folder is not
    /// an Absolution install.
    ExtractResult extract(const std::filesystem::path& absolutionFolder, const std::set<std::string>& primHashes,
        const std::filesystem::path& outputFolder, bool withTextures = false);
} // namespace AbsolutionPrim
