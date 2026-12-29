#include "../../include/NavKit/util/RpkgFile.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "../../include/NavKit/util/GlacierTexture.h"

namespace {
    // The magic, version, chunk, its type, the patch and the language, then the count and sizes of the tables.
    constexpr size_t PATCH_OFFSET = 10;
    constexpr size_t COUNT_OFFSET = 13;
    constexpr size_t HEADER_SIZE = 25;
    constexpr size_t ENTRY_SIZE = 20;
    // The type, the sizes of the references, of the states (which First Light leaves out) and of the data, and the
    // system and video memory.
    constexpr size_t HITMAN_RESOURCE_HEADER_SIZE = 24;
    constexpr size_t FIRST_LIGHT_RESOURCE_HEADER_SIZE = 20;

    constexpr uint32_t STORED_SIZE_MASK = 0x3FFFFFFF;
    constexpr uint32_t SCRAMBLED_FLAG = 0x80000000;
    constexpr uint32_t REFERENCE_COUNT_MASK = 0x3FFFFFFF;
    constexpr uint32_t FLAGS_FIRST_FLAG = 0x40000000;
    constexpr std::array<uint8_t, 8> SCRAMBLE_KEY{0xDC, 0x45, 0xA6, 0x9C, 0xD3, 0x72, 0x4C, 0xAB};

    template <typename T>
    T readAt(const std::vector<uint8_t>& data, const size_t offset) {
        if (offset > data.size() || sizeof(T) > data.size() - offset) {
            throw std::runtime_error("the resource package ends too early");
        }
        T value;
        std::memcpy(&value, data.data() + offset, sizeof(T));
        return value;
    }

    std::vector<uint8_t> readBytes(std::ifstream& file, const uint64_t offset, const size_t size) {
        std::vector<uint8_t> bytes(size);
        file.seekg(static_cast<std::streamoff>(offset));
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
            throw std::runtime_error("the resource package ends too early");
        }
        return bytes;
    }
} // namespace

RpkgFile::RpkgFile(std::filesystem::path packagePath) : path(std::move(packagePath)) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("can't open " + path.filename().string());
    }
    std::error_code error;
    const uint64_t fileSize = std::filesystem::file_size(path, error);
    const std::vector<uint8_t> header = readBytes(file, 0, HEADER_SIZE);
    if (std::memcmp(header.data(), "2KPR", 4) != 0) {
        throw std::runtime_error(path.filename().string() + " is not a resource package NavKit can read");
    }
    const auto count = readAt<uint32_t>(header, COUNT_OFFSET);
    const auto entriesSize = readAt<uint32_t>(header, COUNT_OFFSET + 4);
    const auto headersSize = readAt<uint32_t>(header, COUNT_OFFSET + 8);
    uint64_t offset = HEADER_SIZE;
    if (header[PATCH_OFFSET] != 0) {
        // A patch lists the resources it takes away.
        const auto deletions = readAt<uint32_t>(readBytes(file, offset, sizeof(uint32_t)), 0);
        offset += sizeof(uint32_t) + static_cast<uint64_t>(deletions) * sizeof(uint64_t);
    }
    if (static_cast<uint64_t>(count) * ENTRY_SIZE != entriesSize || error
        || offset + entriesSize + headersSize > fileSize) {
        throw std::runtime_error(path.filename().string() + " has malformed tables");
    }
    const std::vector<uint8_t> table = readBytes(file, offset, entriesSize);
    headers = readBytes(file, offset + entriesSize, headersSize);
    // Nothing else says which game the package is of, but only with its game's size do the headers fill their table.
    const auto fillsTable = [&](const size_t size) {
        size_t at = 0;
        for (uint32_t index = 0; index < count; ++index) {
            if (at + size > headers.size()) {
                return false;
            }
            at += size + readAt<uint32_t>(headers, at + 4);
        }
        return at == headers.size();
    };
    resourceHeaderSize =
        fillsTable(HITMAN_RESOURCE_HEADER_SIZE) ? HITMAN_RESOURCE_HEADER_SIZE : FIRST_LIGHT_RESOURCE_HEADER_SIZE;
    if (!fillsTable(resourceHeaderSize)) {
        throw std::runtime_error(path.filename().string() + " has malformed resource headers");
    }
    entries.reserve(count);
    size_t at = 0;
    for (uint32_t index = 0; index < count; ++index) {
        const size_t entry = index * ENTRY_SIZE;
        const auto stored = readAt<uint32_t>(table, entry + 16);
        entries[readAt<uint64_t>(table, entry)] = {
            readAt<uint64_t>(table, entry + 8), stored & STORED_SIZE_MASK, (stored & SCRAMBLED_FLAG) != 0, at};
        at += resourceHeaderSize + readAt<uint32_t>(headers, at + 4);
    }
}

bool RpkgFile::contains(const uint64_t hash) const {
    return entries.contains(hash);
}

RpkgFile::Resource RpkgFile::read(const uint64_t hash, const bool withData) const {
    const auto found = entries.find(hash);
    if (found == entries.end()) {
        throw std::runtime_error("it is not in " + path.filename().string());
    }
    const Entry& entry = found->second;
    Resource resource;
    for (size_t character = 0; character < 4; ++character) {
        resource.type.push_back(static_cast<char>(readAt<uint8_t>(headers, entry.header + 3 - character)));
    }
    if (readAt<uint32_t>(headers, entry.header + 4) > 0) {
        const size_t start = entry.header + resourceHeaderSize;
        const auto countAndFlags = readAt<uint32_t>(headers, start);
        const size_t count = countAndFlags & REFERENCE_COUNT_MASK;
        // The references each have a byte of flags, before or after all of the hashes.
        const size_t hashes = start + sizeof(uint32_t) + ((countAndFlags & FLAGS_FIRST_FLAG) != 0 ? count : 0);
        for (size_t index = 0; index < count; ++index) {
            resource.references.push_back(readAt<uint64_t>(headers, hashes + index * sizeof(uint64_t)));
        }
    }
    if (!withData) {
        return resource;
    }
    const auto size = readAt<uint32_t>(headers, entry.header + resourceHeaderSize - 12);
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("can't open " + path.filename().string());
    }
    resource.data = readBytes(file, entry.offset, entry.storedSize == 0 ? size : entry.storedSize);
    if (entry.isScrambled) {
        for (size_t index = 0; index < resource.data.size(); ++index) {
            resource.data[index] ^= SCRAMBLE_KEY[index % SCRAMBLE_KEY.size()];
        }
    }
    if (entry.storedSize != 0) {
        resource.data = GlacierTexture::decompressLz4(resource.data.data(), resource.data.size(), size);
    }
    return resource;
}
