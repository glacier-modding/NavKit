#pragma once

#include <nfd.h>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace FileUtil {
    char* openNfdLoadDialog(const nfdu8filteritem_t* filters, nfdfiltersize_t filterCount);

    std::vector<std::string> openNfdLoadMultipleDialog(const nfdu8filteritem_t* filters, nfdfiltersize_t filterCount);

    char* openNfdSaveDialog(
        const nfdu8filteritem_t* filters, nfdfiltersize_t filterCount, const nfdu8char_t* defaultName);

    /// The folder picked, starting in @p defaultPath when it is set, or nothing if the dialog was cancelled.
    std::optional<std::string> openNfdFolderDialog(const std::string& defaultPath = {});

    /// The executable to run for a chosen Blender path. On macOS, an app bundle ("Blender.app") becomes the executable
    /// inside it. Any other path is returned unchanged.
    std::string resolveBlenderExecutable(const std::string& path);

    /// The file name's extension in upper case, without the dot ("NAVP" for "a.navp", "JSON" for "a.navp.json").
    std::string upperExtension(const std::string& fileName);

    void initNdf();

    /// Absolute path of the running executable.
    std::string getExecutablePath();

    std::filesystem::path getApplicationResourcePath(const std::filesystem::path& filename);

    std::filesystem::path getUserDataDirectory();
} // namespace FileUtil
