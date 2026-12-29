#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/// One resource package (.rpkg) of HITMAN World of Assassination or 007 First Light, which have the same layout, read
/// without writing its resources to disk as navkit-rpkg-lib does. Which package has the version of a resource that the
/// game uses is for navkit-rpkg-lib to say: see Rpkg::read.
class RpkgFile {
public:
    struct Resource {
        /// Such as "ALOC".
        std::string type;
        std::vector<uint8_t> data;
        /// The hashes of the resources this one references, in order.
        std::vector<uint64_t> references;
    };

    /// Reads the package's tables. Throws std::runtime_error when it is no such package.
    explicit RpkgFile(std::filesystem::path path);

    [[nodiscard]] bool contains(uint64_t hash) const;

    /// Reads a resource, from any thread. Throws std::runtime_error when the package doesn't have it or it is malformed.
    /// Without @p withData, only its type and references, which are read already.
    [[nodiscard]] Resource read(uint64_t hash, bool withData = true) const;

private:
    struct Entry {
        uint64_t offset = 0;
        uint32_t storedSize = 0; // 0 for one that isn't compressed
        bool isScrambled = false;
        size_t header = 0; // in headers
    };

    std::filesystem::path path;
    std::vector<uint8_t> headers;
    size_t resourceHeaderSize = 0;
    std::unordered_map<uint64_t, Entry> entries;
};
