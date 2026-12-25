#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

/// Reads resources from a Hitman: Absolution install, which keeps them in pairs of files under runtime: a
/// .pc_headerlib that lists resource libraries and the header of every resource in each, and a .pc_resourcelib per
/// library holding the resources' data. Both are named by a hash, so a library's file is found by its size: a
/// 24-byte header followed by the library's resources, back to back, in the order the header library lists them.
///
/// The header library's body is a 32-bit serialized SHeaderLibrary following a BIN2 tag, in which every pointer is
/// an offset from the pointer's own position.
namespace AbsolutionResources {
    struct ResourceHeader {
        /// The resource type as it is written, such as "NMSH".
        std::string type;
        uint32_t referencesSize = 0;
        uint32_t statesSize = 0;
        uint32_t dataSize = 0;
        /// The runtime resource IDs of the resources this one references, in order: a PRIM's materials, a material's
        /// textures. Empty when it references none, or names them by resource ID strings, which are not read.
        std::vector<uint64_t> references;
    };

    struct Library {
        /// Such as "[[assembly:/Common/PC.layoutconfig].pc_layoutdef](6763).pc_resourcelib".
        std::string id;
        std::vector<ResourceHeader> resources;
        /// The runtime resource ID of each resource, by the resource's index, or 0 for one the library gives none. Read
        /// from SHeaderLibraryChunk's ridMappingIDs, placed by its ridMappingIndices.
        std::vector<uint64_t> resourceIds;

        [[nodiscard]] uint64_t dataSize() const;
    };

    struct HeaderLibrary {
        std::vector<Library> libraries;
        std::vector<std::string> externalResourceIds;
    };

    /// Throws std::runtime_error when the data is not a header library.
    HeaderLibrary parseHeaderLibrary(const std::vector<uint8_t>& data);

    /// The level a scene's header library belongs to, such as "l02c", taken from the level image it references.
    /// Empty when it references none.
    std::string levelName(const HeaderLibrary& headerLibrary);

    /// A resource of a level found in the install: its navmesh (NMSH) or one of its AI grids (AIRG).
    struct LevelResource {
        /// Such as "NMSH".
        std::string type;
        std::string level;
        uint64_t resourceId = 0;
        std::filesystem::path headerLibraryPath;
        std::filesystem::path resourceLibraryPath;
        uint64_t offset = 0;
        uint32_t size = 0;

        [[nodiscard]] std::string displayName() const;
        /// A file name for the extracted resource, such as "l02c_80000292BA2C5E17.NMSH".
        [[nodiscard]] std::string fileName() const;
    };

    /// The runtime folder of an install, given either the install folder or its runtime folder. Empty if neither.
    std::filesystem::path runtimeFolder(const std::filesystem::path& absolutionFolder);

    /// Every resource of a type in the install's level layouts, one per resource ID, sorted by level. Throws
    /// std::runtime_error when the folder is not an Absolution install.
    /// With @p library, the low half of the runtime resource IDs in a level's own library (AbsolutionLevel::
    /// levelLibrary), only that level's.
    std::vector<LevelResource> findLevelResources(
        const std::filesystem::path& absolutionFolder, const std::string& type, uint32_t library = 0);

    /// The navmeshes (NMSH), one per level.
    std::vector<LevelResource> findNavMeshes(const std::filesystem::path& absolutionFolder);

    /// The AI grids (AIRG), of which a level has up to seven: one for each of its parts that has its own.
    std::vector<LevelResource> findReasoningGrids(const std::filesystem::path& absolutionFolder);

    std::vector<uint8_t> readResource(const LevelResource& resource);

    /// Writes the resource to a file in @p directory, named by fileName, and returns its path. Throws
    /// std::runtime_error when it can't be read or written.
    std::filesystem::path extractResource(const LevelResource& resource, const std::filesystem::path& directory);

    /// Where a resource's data is in an install.
    struct ResourceLocation {
        uint64_t resourceId = 0;
        /// Such as "PRIM".
        std::string type;
        std::filesystem::path resourceLibraryPath;
        uint64_t offset = 0;
        uint32_t size = 0;
        /// As ResourceHeader::references.
        std::vector<uint64_t> references;
    };

    /// The file a library's resources are in: its folder comes from the path in the library's ID, and its name is the
    /// upper-case hex MD5 of the lower-case ID up to its extension, such as
    /// "<runtime>/common/pc.layoutconfig/0123...EF.pc_resourcelib".
    std::filesystem::path resourceLibraryPath(const std::filesystem::path& runtime, const std::string& libraryId);

    /// The resources with these runtime resource IDs, found in every header library of the install, by ID. An ID is
    /// left out when no header library lists it, or its library's file is missing. As the game keeps them, the ID of
    /// a resource in a library has the library flag and the resource's index in its high half and the library in its
    /// low half, such as 80000292BA2C5E17. Throws std::runtime_error when the folder is not an Absolution install.
    std::map<uint64_t, ResourceLocation> findResources(
        const std::filesystem::path& absolutionFolder, const std::set<uint64_t>& resourceIds);

    /// The resources of these types, such as "TEMP", found in every header library of the install, by ID, as
    /// findResources finds them.
    std::map<uint64_t, ResourceLocation> findResourcesOfTypes(
        const std::filesystem::path& absolutionFolder, const std::set<std::string>& types);

    std::vector<uint8_t> readResource(const ResourceLocation& resource);
} // namespace AbsolutionResources
