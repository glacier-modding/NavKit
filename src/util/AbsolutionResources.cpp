#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/QuickDigest/quickdigest5.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>

namespace AbsolutionResources {
    namespace {
        constexpr uint32_t resourceLibraryHeaderSize = 24;
        constexpr size_t libraryEntrySize = 80;
        constexpr size_t arraySize = 12;
        constexpr std::string_view binaryTag = "BIN2";
        constexpr std::string_view resourceLibraryMagic = "BILR";

        /// Reads the serialized SHeaderLibrary: 32-bit, with pointers stored as offsets from their own position.
        class View {
        public:
            explicit View(const std::vector<uint8_t>& data) : data(data) {}

            [[nodiscard]] uint32_t u32(const size_t offset) const {
                check(offset, 4);
                uint32_t value;
                std::memcpy(&value, data.data() + offset, sizeof(value));
                return value;
            }

            [[nodiscard]] uint64_t u64(const size_t offset) const {
                check(offset, 8);
                uint64_t value;
                std::memcpy(&value, data.data() + offset, sizeof(value));
                return value;
            }

            /// Zero for a null pointer.
            [[nodiscard]] size_t pointer(const size_t offset) const {
                const uint32_t relative = u32(offset);
                return relative == 0 ? 0 : offset + relative;
            }

            /// A TArray: begin, end and allocation end pointers. Returns {begin, end}.
            [[nodiscard]] std::pair<size_t, size_t> array(const size_t offset) const {
                const size_t begin = pointer(offset);
                const size_t end = pointer(offset + 4);
                if (begin == 0 || end < begin) {
                    return {0, 0};
                }
                check(begin, end - begin);
                return {begin, end};
            }

            /// A ZString: a length with flags in its top bits, then a pointer to the characters.
            [[nodiscard]] std::string string(const size_t offset) const {
                const uint32_t length = u32(offset) & 0x3FFFFFFF;
                const size_t characters = pointer(offset + 4);
                if (characters == 0) {
                    return {};
                }
                check(characters, length);
                return {reinterpret_cast<const char*>(data.data() + characters), length};
            }

        private:
            void check(const size_t offset, const size_t length) const {
                if (offset > data.size() || length > data.size() - offset) {
                    throw std::runtime_error("Header library data ends early");
                }
            }

            const std::vector<uint8_t>& data;
        };

        std::vector<uint8_t> readFile(const std::filesystem::path& path) {
            std::ifstream file(path, std::ios::binary);
            if (!file) {
                throw std::runtime_error("Could not open " + path.string());
            }
            return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        }

        bool contains(const std::vector<uint8_t>& data, const std::string_view text) {
            const auto isSame = [](const uint8_t byte, const char c) { return byte == static_cast<uint8_t>(c); };
            return std::search(data.begin(), data.end(), text.begin(), text.end(), isSame) != data.end();
        }

        /// The size of a resource's data in its library file. A sound bank's file carries a 24-byte header that its
        /// resource header does not count.
        uint64_t storedSize(const ResourceHeader& resource) {
            return resource.type == "FSBM" || resource.type == "FSBS" ? resource.dataSize + 24ull : resource.dataSize;
        }

        bool isResourceLibrary(const std::filesystem::path& path, const uint64_t dataSize) {
            std::ifstream file(path, std::ios::binary);
            char header[16];
            if (!file.read(header, sizeof(header)) ||
                std::string_view(header, resourceLibraryMagic.size()) != resourceLibraryMagic) {
                return false;
            }
            uint32_t libraryDataSize;
            std::memcpy(&libraryDataSize, header + 12, sizeof(libraryDataSize));
            return libraryDataSize == dataSize;
        }
    } // namespace

    uint64_t Library::dataSize() const {
        uint64_t size = 0;
        for (const ResourceHeader& resource : resources) {
            size += storedSize(resource);
        }
        return size;
    }

    HeaderLibrary parseHeaderLibrary(const std::vector<uint8_t>& data) {
        constexpr std::string_view headerLibraryMagic = "BILH";
        if (data.size() < headerLibraryMagic.size() ||
            std::string_view(reinterpret_cast<const char*>(data.data()), headerLibraryMagic.size()) !=
                headerLibraryMagic) {
            throw std::runtime_error("Not a header library");
        }
        // The BIN2 block follows a short header and the layout's ID string.
        const auto searchEnd = data.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(data.size(), 4096));
        const auto tag = std::search(data.begin(), searchEnd, binaryTag.begin(), binaryTag.end());
        if (tag == searchEnd) {
            throw std::runtime_error("Header library has no BIN2 block");
        }
        const View view(data);
        const size_t root = static_cast<size_t>(tag - data.begin()) + 12;

        HeaderLibrary headerLibrary;
        const auto [librariesBegin, librariesEnd] = view.array(root + 4);
        for (size_t entry = librariesBegin; entry + libraryEntrySize <= librariesEnd; entry += libraryEntrySize) {
            Library library;
            library.id = view.string(entry);
            const auto [headersBegin, headersEnd] = view.array(entry + 44);
            for (size_t header = headersBegin; header + arraySize <= headersEnd; header += arraySize) {
                const auto [blobBegin, blobEnd] = view.array(header);
                if (blobEnd - blobBegin < 16) {
                    throw std::runtime_error("Header library has a short resource header");
                }
                ResourceHeader resource;
                // The type is a little-endian fourcc, so its characters are stored backwards.
                resource.type.assign(reinterpret_cast<const char*>(data.data() + blobBegin), 4);
                std::reverse(resource.type.begin(), resource.type.end());
                resource.referencesSize = view.u32(blobBegin + 4);
                resource.statesSize = view.u32(blobBegin + 8);
                resource.dataSize = view.u32(blobBegin + 12);
                // SResourceHeaderHeader is 24 bytes; the references chunk follows it. A negative count means the
                // references are listed as runtime resource IDs, as the game's own header libraries do.
                constexpr size_t referencesChunk = 24;
                if (resource.referencesSize >= 4 && blobEnd - blobBegin >= referencesChunk + resource.referencesSize) {
                    const uint32_t count = view.u32(blobBegin + referencesChunk);
                    const size_t idCount = count & 0x7FFFFFFF;
                    if ((count & 0x80000000) != 0 && 4 + idCount * 8 <= resource.referencesSize) {
                        resource.references.reserve(idCount);
                        for (size_t reference = 0; reference < idCount; ++reference) {
                            resource.references.push_back(view.u64(blobBegin + referencesChunk + 4 + reference * 8));
                        }
                    }
                }
                library.resources.push_back(std::move(resource));
            }
            // SHeaderLibraryChunk::ridMappingIDs, and in ridMappingIndices the index of the resource each belongs to: a
            // library need not give every resource an ID, nor list them in order.
            const auto [indicesBegin, indicesEnd] = view.array(entry + 56);
            const auto [idsBegin, idsEnd] = view.array(entry + 68);
            const size_t indexCount = (indicesEnd - indicesBegin) / 4;
            const size_t idCount = (idsEnd - idsBegin) / 8;
            library.resourceIds.assign(library.resources.size(), 0);
            for (size_t mapping = 0; mapping < idCount; ++mapping) {
                // Without indices, the IDs are taken to be in the order of the resources.
                const size_t index = indexCount == 0 ? mapping
                    : mapping < indexCount           ? view.u32(indicesBegin + mapping * 4)
                                                     : library.resources.size();
                if (index < library.resources.size()) {
                    library.resourceIds[index] = view.u64(idsBegin + mapping * 8);
                }
            }
            headerLibrary.libraries.push_back(std::move(library));
        }
        const auto [externalsBegin, externalsEnd] = view.array(root + 16);
        for (size_t external = externalsBegin; external + 8 <= externalsEnd; external += 8) {
            headerLibrary.externalResourceIds.push_back(view.string(external));
        }
        return headerLibrary;
    }

    std::string levelName(const HeaderLibrary& headerLibrary) {
        // A level references its notebook images: ".../level_and_checkpoint_images.template?/l02c.entitytemplate",
        // then one per checkpoint, "l02c_cp01" and on.
        constexpr std::string_view prefix = "level_and_checkpoint_images.template?/";
        constexpr std::string_view suffix = ".entitytemplate";
        for (const std::string& id : headerLibrary.externalResourceIds) {
            const size_t start = id.find(prefix);
            if (start == std::string::npos) {
                continue;
            }
            const size_t nameStart = start + prefix.size();
            const size_t nameEnd = id.find(suffix, nameStart);
            if (nameEnd == std::string::npos) {
                continue;
            }
            std::string name = id.substr(nameStart, nameEnd - nameStart);
            if (name.find("_cp") == std::string::npos) {
                return name;
            }
        }
        return {};
    }

    std::string LevelResource::displayName() const {
        char id[17];
        std::snprintf(id, sizeof(id), "%016llX", static_cast<unsigned long long>(resourceId));
        return (level.empty() ? headerLibraryPath.stem().string() : level) + " (" + id + ")";
    }

    std::string LevelResource::fileName() const {
        char id[17];
        std::snprintf(id, sizeof(id), "%016llX", static_cast<unsigned long long>(resourceId));
        return (level.empty() ? headerLibraryPath.stem().string() : level) + "_" + id + "." + type;
    }

    std::filesystem::path runtimeFolder(const std::filesystem::path& absolutionFolder) {
        std::error_code error;
        for (const std::filesystem::path& candidate : {absolutionFolder / "runtime", absolutionFolder}) {
            if (std::filesystem::is_directory(candidate / "common" / "pc.layoutconfig", error)) {
                return candidate;
            }
        }
        return {};
    }

    std::vector<LevelResource> findLevelResources(
        const std::filesystem::path& absolutionFolder, const std::string& type, const uint32_t library) {
        const std::filesystem::path runtime = runtimeFolder(absolutionFolder);
        if (runtime.empty()) {
            throw std::runtime_error("Not a Hitman: Absolution folder, found no runtime/common/pc.layoutconfig in " +
                absolutionFolder.string());
        }
        // The level layouts: their header libraries, and their resource libraries by size.
        const std::filesystem::path layouts = runtime / "common" / "pc.layoutconfig";
        std::vector<std::filesystem::path> headerLibraries;
        std::multimap<uint64_t, std::filesystem::path> resourceLibrariesBySize;
        for (const auto& file : std::filesystem::directory_iterator(layouts)) {
            std::error_code error;
            if (!file.is_regular_file(error)) {
                continue;
            }
            const std::string extension = file.path().extension().string();
            if (extension == ".pc_headerlib") {
                headerLibraries.push_back(file.path());
            } else if (extension == ".pc_resourcelib") {
                const uint64_t size = file.file_size(error);
                if (!error) {
                    resourceLibrariesBySize.emplace(size, file.path());
                }
            }
        }

        // A header library holds its resource types backwards.
        const std::string storedType(type.rbegin(), type.rend());
        const std::string_view storedLibrary(reinterpret_cast<const char*>(&library), sizeof(library));
        const auto isOfLevel = [library](const HeaderLibrary& headerLibrary) {
            return std::ranges::any_of(headerLibrary.libraries, [library](const Library& candidate) {
                return std::ranges::any_of(candidate.resourceIds,
                    [library](const uint64_t id) { return static_cast<uint32_t>(id) == library; });
            });
        };
        std::vector<LevelResource> found;
        std::set<uint64_t> seenIds;
        for (const std::filesystem::path& headerLibraryPath : headerLibraries) {
            const std::vector<uint8_t> data = readFile(headerLibraryPath);
            if (!contains(data, storedType) || (library != 0 && !contains(data, storedLibrary))) {
                continue;
            }
            const HeaderLibrary headerLibrary = parseHeaderLibrary(data);
            if (library != 0 && !isOfLevel(headerLibrary)) {
                continue;
            }
            const std::string level = levelName(headerLibrary);
            for (const Library& resourceLibrary : headerLibrary.libraries) {
                const bool hasType = std::ranges::any_of(resourceLibrary.resources,
                    [&type](const ResourceHeader& resource) { return resource.type == type; });
                if (!hasType) {
                    continue;
                }
                const uint64_t dataSize = resourceLibrary.dataSize();
                std::filesystem::path resourceLibraryPath;
                const auto [first, last] = resourceLibrariesBySize.equal_range(dataSize + resourceLibraryHeaderSize);
                for (auto candidate = first; candidate != last; ++candidate) {
                    if (isResourceLibrary(candidate->second, dataSize)) {
                        resourceLibraryPath = candidate->second;
                        break;
                    }
                }
                if (resourceLibraryPath.empty()) {
                    continue;
                }
                uint64_t offset = resourceLibraryHeaderSize;
                for (size_t index = 0; index < resourceLibrary.resources.size(); ++index) {
                    const ResourceHeader& resource = resourceLibrary.resources[index];
                    if (resource.type == type) {
                        const uint64_t resourceId =
                            index < resourceLibrary.resourceIds.size() ? resourceLibrary.resourceIds[index] : 0;
                        if (resourceId == 0 || seenIds.insert(resourceId).second) {
                            found.push_back({type, level, resourceId, headerLibraryPath, resourceLibraryPath, offset,
                                resource.dataSize});
                        }
                    }
                    offset += storedSize(resource);
                }
            }
        }
        std::ranges::sort(
            found, [](const LevelResource& a, const LevelResource& b) { return a.displayName() < b.displayName(); });
        return found;
    }

    std::vector<LevelResource> findNavMeshes(const std::filesystem::path& absolutionFolder) {
        return findLevelResources(absolutionFolder, "NMSH");
    }

    std::vector<LevelResource> findReasoningGrids(const std::filesystem::path& absolutionFolder) {
        return findLevelResources(absolutionFolder, "AIRG");
    }

    std::vector<uint8_t> readResource(const LevelResource& resource) {
        std::ifstream file(resource.resourceLibraryPath, std::ios::binary);
        if (!file) {
            throw std::runtime_error("Could not open " + resource.resourceLibraryPath.string());
        }
        std::vector<uint8_t> data(resource.size);
        file.seekg(static_cast<std::streamoff>(resource.offset));
        if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
            throw std::runtime_error(
                "Could not read the " + resource.type + " from " + resource.resourceLibraryPath.string());
        }
        return data;
    }

    std::filesystem::path extractResource(const LevelResource& resource, const std::filesystem::path& directory) {
        const std::vector<uint8_t> data = readResource(resource);
        std::filesystem::create_directories(directory);
        const std::filesystem::path path = directory / resource.fileName();
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!file) {
            throw std::runtime_error("Could not write " + path.string());
        }
        return path;
    }

    std::filesystem::path resourceLibraryPath(const std::filesystem::path& runtime, const std::string& libraryId) {
        std::string id = libraryId;
        std::ranges::transform(
            id, id.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const size_t extensionDot = id.find_last_of('.');
        const size_t colon = id.find(':');
        if (extensionDot == std::string::npos || colon == std::string::npos) {
            return {};
        }
        // "[[assembly:/common/pc.layoutconfig].pc_layoutdef](6763).pc_resourcelib": the folder is the path after the
        // first colon, up to a query or the closing bracket.
        const size_t query = id.find('?');
        const size_t folderEnd = query != std::string::npos && colon < query ? query : id.find(']');
        if (folderEnd == std::string::npos || folderEnd <= colon) {
            return {};
        }
        std::string folder = id.substr(colon + 1, folderEnd - colon - 1);
        while (!folder.empty() && folder.front() == '/') {
            folder.erase(folder.begin());
        }
        const std::vector<uint8_t> digest = QuickDigest5::digestString(id.substr(0, extensionDot + 1));
        std::string name;
        for (const uint8_t byte : digest) {
            char hex[3];
            std::snprintf(hex, sizeof(hex), "%02X", byte);
            name += hex;
        }
        return runtime / std::filesystem::u8path(folder) / (name + "." + id.substr(extensionDot + 1));
    }

    namespace {
        /// The first resource with each runtime resource ID that @p isWanted takes, found in every header library of
        /// the install. Stops once there are @p limit of them.
        std::map<uint64_t, ResourceLocation> findWantedResources(const std::filesystem::path& absolutionFolder,
            const std::function<bool(uint64_t, const ResourceHeader&)>& isWanted, const size_t limit) {
            const std::filesystem::path runtime = runtimeFolder(absolutionFolder);
            if (runtime.empty()) {
                throw std::runtime_error(
                    "Not a Hitman: Absolution folder, found no runtime/common/pc.layoutconfig in " +
                    absolutionFolder.string());
            }
            std::map<uint64_t, ResourceLocation> found;
            if (limit == 0) {
                return found;
            }
            // Every header library, the DLC's included, and every resource library by size, for the libraries whose
            // file is not where their ID says.
            std::vector<std::filesystem::path> headerLibraries;
            std::multimap<uint64_t, std::filesystem::path> resourceLibrariesBySize;
            std::error_code error;
            for (auto file = std::filesystem::recursive_directory_iterator(
                     runtime, std::filesystem::directory_options::skip_permission_denied, error);
                !error && file != std::filesystem::recursive_directory_iterator(); file.increment(error)) {
                std::error_code fileError;
                if (!file->is_regular_file(fileError)) {
                    continue;
                }
                const std::string extension = file->path().extension().string();
                if (extension == ".pc_headerlib") {
                    headerLibraries.push_back(file->path());
                } else if (extension == ".pc_resourcelib") {
                    const uint64_t size = file->file_size(fileError);
                    if (!fileError) {
                        resourceLibrariesBySize.emplace(size, file->path());
                    }
                }
            }
            std::ranges::sort(headerLibraries);

            for (const std::filesystem::path& headerLibraryPath : headerLibraries) {
                HeaderLibrary headerLibrary;
                try {
                    headerLibrary = parseHeaderLibrary(readFile(headerLibraryPath));
                } catch (const std::runtime_error&) {
                    continue;
                }
                for (const Library& library : headerLibrary.libraries) {
                    std::vector<size_t> wanted;
                    for (size_t index = 0; index < library.resources.size() && index < library.resourceIds.size();
                        ++index) {
                        const uint64_t id = library.resourceIds[index];
                        if (id != 0 && isWanted(id, library.resources[index]) && !found.contains(id)) {
                            wanted.push_back(index);
                        }
                    }
                    if (wanted.empty()) {
                        continue;
                    }
                    const uint64_t dataSize = library.dataSize();
                    std::filesystem::path libraryPath = resourceLibraryPath(runtime, library.id);
                    if (libraryPath.empty() || !std::filesystem::is_regular_file(libraryPath, error) ||
                        !isResourceLibrary(libraryPath, dataSize)) {
                        libraryPath.clear();
                        const auto [first, last] =
                            resourceLibrariesBySize.equal_range(dataSize + resourceLibraryHeaderSize);
                        for (auto candidate = first; candidate != last; ++candidate) {
                            if (isResourceLibrary(candidate->second, dataSize)) {
                                libraryPath = candidate->second;
                                break;
                            }
                        }
                    }
                    if (libraryPath.empty()) {
                        continue;
                    }
                    std::vector<uint64_t> offsets(library.resources.size());
                    uint64_t offset = resourceLibraryHeaderSize;
                    for (size_t index = 0; index < library.resources.size(); ++index) {
                        offsets[index] = offset;
                        offset += storedSize(library.resources[index]);
                    }
                    for (const size_t index : wanted) {
                        const ResourceHeader& resource = library.resources[index];
                        const uint64_t id = library.resourceIds[index];
                        found[id] = {
                            id, resource.type, libraryPath, offsets[index], resource.dataSize, resource.references};
                    }
                    if (found.size() == limit) {
                        return found;
                    }
                }
            }
            return found;
        }
    } // namespace

    std::map<uint64_t, ResourceLocation> findResources(
        const std::filesystem::path& absolutionFolder, const std::set<uint64_t>& resourceIds) {
        return findWantedResources(
            absolutionFolder,
            [&resourceIds](const uint64_t id, const ResourceHeader&) { return resourceIds.contains(id); },
            resourceIds.size());
    }

    std::map<uint64_t, ResourceLocation> findResourcesOfTypes(
        const std::filesystem::path& absolutionFolder, const std::set<std::string>& types) {
        return findWantedResources(
            absolutionFolder,
            [&types](const uint64_t, const ResourceHeader& resource) { return types.contains(resource.type); },
            std::numeric_limits<size_t>::max());
    }

    std::vector<uint8_t> readResource(const ResourceLocation& resource) {
        std::ifstream file(resource.resourceLibraryPath, std::ios::binary);
        if (!file) {
            throw std::runtime_error("Could not open " + resource.resourceLibraryPath.string());
        }
        std::vector<uint8_t> data(resource.size);
        file.seekg(static_cast<std::streamoff>(resource.offset));
        if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
            throw std::runtime_error(
                "Could not read the " + resource.type + " from " + resource.resourceLibraryPath.string());
        }
        return data;
    }
} // namespace AbsolutionResources
