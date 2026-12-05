#pragma once
#include <SimpleIni.h>
#include <wx/dialog.h>

struct DialogSettings {
    float backgroundColor{};
    std::string hitmanFolder;
    std::string outputFolder;
    std::string blenderPath;
    std::string absolutionFolder;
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
    std::string hitmanFolder;
    std::string outputFolder;
    std::string blenderPath;
    /// The Hitman: Absolution install, optional, for opening its navmeshes (NMSH).
    std::string absolutionFolder;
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
    static wxDialog* hSettingsDialog;

    /// @p scanRpkgFiles: whether a new folder starts the background RPKG scan NavKit's own features use.
    void setHitmanFolder(const std::string& folderName, bool scanRpkgFiles = true);

    void setOutputFolder(const std::string& folderName);

    void setBlenderFile(const std::string& fileName);

    void setAbsolutionFolder(const std::string& folderName);

    /// Opens the dialog over @p parent, or over NavKit's main window when none is given.
    void showNavKitSettingsDialog(wxWindow* parent = nullptr);

    void loadSettings(bool scanRpkgFiles = true);
};
