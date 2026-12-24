#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/util/UpdaterUtils.h"

#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>
#include <wx/stdpaths.h>
#include <wx/utils.h>

namespace FileUtil {
    namespace {
        std::string toUtf8(const wxString& value) {
            const wxScopedCharBuffer utf8 = value.ToUTF8();
            return utf8 ? utf8.data() : "";
        }

        struct DialogFilters {
            std::vector<std::string> specs;
            std::vector<nfdu8filteritem_t> items;

            DialogFilters(const nfdu8filteritem_t* filters, const nfdfiltersize_t filterCount) {
#ifdef __APPLE__
                // nfd's Cocoa backend maps every extension to a UTType and asserts if a filter list
                // yields none. Compound extensions such as "nav.json" have no UTType, so keep only
                // the final component of each extension ("nav.json" -> "json").
                specs.reserve(filterCount);
                items.reserve(filterCount);
                for (nfdfiltersize_t i = 0; i < filterCount; ++i) {
                    std::string spec;
                    std::stringstream specStream(filters[i].spec);
                    std::string extension;
                    while (std::getline(specStream, extension, ',')) {
                        if (const size_t lastDot = extension.find_last_of('.'); lastDot != std::string::npos) {
                            extension.erase(0, lastDot + 1);
                        }
                        if (extension.empty()) {
                            continue;
                        }
                        if (!spec.empty()) {
                            spec += ',';
                        }
                        spec += extension;
                    }
                    if (spec.empty()) {
                        continue;
                    }
                    specs.push_back(std::move(spec));
                    items.push_back({.name = filters[i].name, .spec = specs.back().c_str()});
                }
#else
                items.assign(filters, filters + filterCount);
#endif
            }

            nfdu8filteritem_t* data() {
                return items.empty() ? nullptr : items.data();
            }
            nfdfiltersize_t count() const {
                return static_cast<nfdfiltersize_t>(items.size());
            }
        };

        constexpr auto LAST_DIALOG_FOLDER_KEY = "lastFileDialogFolder";

        std::string lastDialogFolder() {
            std::string folder = PersistedSettings::getInstance().getValue("NavKit", LAST_DIALOG_FOLDER_KEY, "");
            std::error_code error;
            return std::filesystem::is_directory(std::filesystem::u8path(folder), error) ? folder : "";
        }

        void rememberDialogFolder(const nfdu8char_t* chosenPath) {
            const std::string folder = NavKit::Updater::pathToUtf8(std::filesystem::u8path(chosenPath).parent_path());
            auto& persisted = PersistedSettings::getInstance();
            persisted.setValue("NavKit", LAST_DIALOG_FOLDER_KEY, folder);
            persisted.save();
        }
    } // namespace

    char* openNfdLoadDialog(const nfdu8filteritem_t* filters, const nfdfiltersize_t filterCount) {
        nfdu8char_t* outPath;

        DialogFilters dialogFilters(filters, filterCount);
        const std::string defaultPath = lastDialogFolder();
        const nfdopendialogu8args_t args = {
            .filterList = dialogFilters.data(),
            .filterCount = dialogFilters.count(),
            .defaultPath = defaultPath.empty() ? nullptr : defaultPath.c_str(),
        };

        const nfdresult_t result = NFD_OpenDialogU8_With(&outPath, &args);
        if (result == NFD_OKAY) {
            rememberDialogFolder(outPath);
            return outPath;
        }
        if (result == NFD_CANCEL) {
            return nullptr;
        }
        return nullptr;
    }

    std::vector<std::string> openNfdLoadMultipleDialog(
        const nfdu8filteritem_t* filters, const nfdfiltersize_t filterCount) {
        DialogFilters dialogFilters(filters, filterCount);
        const std::string defaultPath = lastDialogFolder();
        const nfdopendialogu8args_t args = {
            .filterList = dialogFilters.data(),
            .filterCount = dialogFilters.count(),
            .defaultPath = defaultPath.empty() ? nullptr : defaultPath.c_str(),
        };
        const nfdpathset_t* pathSet = nullptr;
        if (NFD_OpenDialogMultipleU8_With(&pathSet, &args) != NFD_OKAY) {
            return {};
        }
        std::vector<std::string> paths;
        nfdpathsetsize_t count = 0;
        NFD_PathSet_GetCount(pathSet, &count);
        for (nfdpathsetsize_t i = 0; i < count; ++i) {
            nfdu8char_t* path = nullptr;
            if (NFD_PathSet_GetPathU8(pathSet, i, &path) == NFD_OKAY) {
                paths.emplace_back(path);
                NFD_PathSet_FreePathU8(path);
            }
        }
        NFD_PathSet_Free(pathSet);
        if (!paths.empty()) {
            rememberDialogFolder(paths.front().c_str());
        }
        return paths;
    }

    char* openNfdSaveDialog(
        const nfdu8filteritem_t* filters, nfdfiltersize_t filterCount, const nfdu8char_t* defaultName) {
        nfdu8char_t* outPath;

        DialogFilters dialogFilters(filters, filterCount);
        const std::string defaultPath = lastDialogFolder();
        const nfdsavedialogu8args_t args = {
            .filterList = dialogFilters.data(),
            .filterCount = dialogFilters.count(),
            .defaultPath = defaultPath.empty() ? nullptr : defaultPath.c_str(),
            .defaultName = defaultName,
        };
        const nfdresult_t result = NFD_SaveDialogU8_With(&outPath, &args);
        if (result == NFD_OKAY) {
            rememberDialogFolder(outPath);
            return outPath;
        }
        if (result == NFD_CANCEL) {
            return nullptr;
        }
        return nullptr;
    }

    std::optional<std::string> openNfdFolderDialog(const std::string& defaultPath) {
        nfdu8char_t* outPath = nullptr;
        const nfdpickfolderu8args_t args = {
            .defaultPath = defaultPath.empty() ? nullptr : defaultPath.c_str(),
        };
        if (NFD_PickFolderU8_With(&outPath, &args) != NFD_OKAY) {
            return std::nullopt;
        }
        std::string folder = outPath;
        NFD_FreePathU8(outPath);
        return folder;
    }

    std::string resolveBlenderExecutable(const std::string& path) {
#ifdef __APPLE__
        const std::filesystem::path executable = std::filesystem::u8path(path) / "Contents" / "MacOS" / "Blender";
        std::error_code error;
        if (std::filesystem::is_regular_file(executable, error)) {
            return NavKit::Updater::pathToUtf8(executable);
        }
#endif
        return path;
    }

    std::string upperExtension(const std::string& fileName) {
        std::string extension = std::filesystem::u8path(fileName).extension().string();
        if (!extension.empty()) {
            extension.erase(0, 1);
        }
        std::ranges::transform(
            extension, extension.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return extension;
    }

    std::string getExecutablePath() {
        return toUtf8(wxStandardPaths::Get().GetExecutablePath());
    }

    std::filesystem::path getApplicationResourcePath(const std::filesystem::path& filename) {
#ifdef __APPLE__
        const std::filesystem::path resourceDirectory =
            std::filesystem::u8path(toUtf8(wxStandardPaths::Get().GetResourcesDir()));
#else
        const std::filesystem::path resourceDirectory = std::filesystem::u8path(getExecutablePath()).parent_path();
#endif
        return resourceDirectory / filename;
    }

    std::filesystem::path getUserDataDirectory() {
#if defined(__linux__)
        // wxStandardPaths::GetUserDataDir ignores XDG on Unix and always returns ~/.NavKit
        const char* dataHome = std::getenv("XDG_DATA_HOME");
        const std::filesystem::path dataHomePath = dataHome != nullptr && *dataHome != '\0'
            ? std::filesystem::u8path(dataHome)
            : std::filesystem::u8path(toUtf8(wxGetHomeDir())) / ".local" / "share";
        return dataHomePath / "NavKit";
#else
        return std::filesystem::u8path(toUtf8(wxStandardPaths::Get().GetUserDataDir()));
#endif
    }
} // namespace FileUtil
