#pragma once

#include <cstdint>
#include <filesystem>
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
    };

    struct Library {
        /// Such as "[[assembly:/Common/PC.layoutconfig].pc_layoutdef](6763).pc_resourcelib".
        std::string id;
        std::vector<ResourceHeader> resources;
        /// The runtime resource ID of each resource, where the header library lists them.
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

    /// One NMSH found in the install.
    struct NavMeshResource {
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

    /// Every NMSH in the install's level layouts, one per resource ID, sorted by level. Throws std::runtime_error when
    /// the folder is not an Absolution install.
    std::vector<NavMeshResource> findNavMeshes(const std::filesystem::path& absolutionFolder);

    std::vector<uint8_t> readResource(const NavMeshResource& resource);
} // namespace AbsolutionResources
