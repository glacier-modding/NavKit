#pragma once
#include <SimpleIni.h>
#include <filesystem>
#include <string>
#include <wx/dialog.h>

struct DialogSettings {
    float backgroundColor{};
    std::string hitmanFolder;
    std::string outputFolder;
    std::string blenderPath;
    std::string absolutionFolder;
    std::string firstLightFolder;
    std::string smfFolder;
    bool showDebugLogs;
    unsigned int maxThreads;
    bool darkMode;
};

class NavKitSettings {
    static void resetDefaults(DialogSettings& settings);

    static void setDialogInputs(wxDialog* dialog, const DialogSettings& tempSettings);

    explicit NavKitSettings();

public:
    static NavKitSettings& getInstance() {
        static NavKitSettings instance;
        return instance;
    }

    float backgroundColor;
    /// The HITMAN World of Assassination install, optional, for reading its resource packages (RPKG).
    std::string hitmanFolder;
    std::string outputFolder;
    std::string blenderPath;
    /// The Hitman: Absolution install, optional, for opening its navmeshes (NMSH) and building the GLBs of its scenes.
    std::string absolutionFolder;
    /// The 007 First Light install, optional, such as "...\steamapps\common\007 First Light": the folder holding
    /// Retail\007FirstLight.exe. NavKit reads its resource packages while a First Light scene is loaded.
    std::string firstLightFolder;
    /// Simple Mod Framework v3's folder, optional: without it, smfV3Directory looks in the HITMAN install.
    std::string smfFolder;
    bool showDebugLogs;
    bool darkMode;
    bool shouldOpenSettingsDialog;

    /// Whether the folder or file was set: the setters only accept ones that exist.
    [[nodiscard]] bool hasHitmanFolder() const {
        return !hitmanFolder.empty();
    }
    [[nodiscard]] bool hasOutputFolder() const {
        return !outputFolder.empty();
    }
    [[nodiscard]] bool hasBlenderPath() const {
        return !blenderPath.empty();
    }
    [[nodiscard]] bool hasAbsolutionFolder() const {
        return !absolutionFolder.empty();
    }
    [[nodiscard]] bool hasFirstLightFolder() const {
        return !firstLightFolder.empty();
    }
    static wxDialog* hSettingsDialog;

    /// @p scanRpkgFiles: whether a new folder starts the background RPKG scan NavKit's own features use.
    void setHitmanFolder(const std::string& folderName, bool scanRpkgFiles = true);

    void setOutputFolder(const std::string& folderName);

    void setBlenderFile(const std::string& fileName);

    void setAbsolutionFolder(const std::string& folderName);

    /// @p scanRpkgFiles: whether a new folder rescans the resource packages when First Light's are the ones in use.
    void setFirstLightFolder(const std::string& folderName, bool scanRpkgFiles = true);

    void setSmfFolder(const std::string& folderName);

    /// The folder with Simple Mod Framework v3's "Simple Mod Framework.exe": the one that is set, or else the one in
    /// the HITMAN folder, or an empty path when there is none.
    [[nodiscard]] std::filesystem::path smfV3Directory() const;

    /// The folder of Simple Mod Framework v3 in the HITMAN folder @p hitman, or an empty path when there is none.
    [[nodiscard]] static std::filesystem::path findSmfV3Directory(const std::filesystem::path& hitman);

    /// Opens the dialog over @p parent, or over NavKit's main window when none is given.
    void showNavKitSettingsDialog(wxWindow* parent = nullptr);

    void loadSettings(bool scanRpkgFiles = true);
};
