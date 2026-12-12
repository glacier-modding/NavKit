#include "../../include/NavKit/module/RecentFiles.h"

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/model/FileSource.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/module/WxApplication.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

#include <wx/menu.h>
#include <wx/msgdlg.h>

namespace {
    constexpr const char* SETTINGS_SECTION = "RecentFiles";

    // The longest path a menu shows whole; Windows programs shorten longer ones in the middle.
    constexpr std::size_t MAXIMUM_LABEL_PATH = 60;

    // The key of a type's files in NavKit.ini.
    constexpr std::array<const char*, RecentFiles::kindCount> SETTINGS_KEYS = {
        "project", "scene", "glb", "navp", "airg", "crmd", "gfxf", "voxl", "scda"};

    constexpr std::array<const char*, RecentFiles::kindCount> LABELS = {
        "&Projects", "&Scenes", "&GLBs", "&Navmeshes", "&Airgs", "&Crmds", "G&fxfs and Gfxs", "&Voxls", "Scd&as"};

    constexpr std::array<int, RecentFiles::kindCount> OPEN_COMMANDS = {IDM_FILE_OPEN_PROJECT, IDM_FILE_OPEN_SCENE,
        IDM_FILE_OPEN_GLB, IDM_FILE_OPEN_NAVP, IDM_FILE_OPEN_AIRG, IDM_FILE_OPEN_CRMD, IDM_FILE_OPEN_GFXF,
        IDM_FILE_OPEN_VOXL, IDM_FILE_OPEN_SCDA};

    std::string utf8(const std::filesystem::path& path) {
        const std::u8string text = path.u8string();
        return {text.begin(), text.end()};
    }

    std::size_t index(const RecentFiles::Kind kind) {
        return static_cast<std::size_t>(kind);
    }

    // Windows paths are compared without case.
    std::string comparable(std::string path) {
        std::ranges::replace(path, '/', '\\');
#ifdef _WIN32
        std::ranges::transform(
            path, path.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
        return path;
    }

    wxMenuBar* mainMenuBar() {
        wxFrame* frame = getMainFrame();
        return frame != nullptr ? frame->GetMenuBar() : nullptr;
    }

    void fillKindMenu(wxMenu* menu, const RecentFiles::Kind kind, const std::vector<std::string>& files) {
        while (menu->GetMenuItemCount() > 0) {
            menu->Destroy(menu->FindItemByPosition(0));
        }
        if (files.empty()) {
            menu->Append(RecentFiles::fileId(kind, 0), "(Empty)")->Enable(false);
            return;
        }
        for (std::size_t file = 0; file < files.size(); ++file) {
            menu->Append(RecentFiles::fileId(kind, file), wxString::FromUTF8(RecentFiles::menuLabel(file, files[file])),
                wxString::FromUTF8("Opens " + files[file]));
        }
    }
} // namespace

int RecentFiles::submenuId(const Kind kind) {
    return IDM_FILE_OPEN_RECENT_KIND_FIRST + static_cast<int>(index(kind));
}

int RecentFiles::fileId(const Kind kind, const std::size_t file) {
    return IDM_FILE_OPEN_RECENT_FILE_FIRST + static_cast<int>(index(kind) * 10 + file);
}

int RecentFiles::openCommandId(const Kind kind) {
    return OPEN_COMMANDS[index(kind)];
}

const char* RecentFiles::kindLabel(const Kind kind) {
    return LABELS[index(kind)];
}

std::string RecentFiles::menuLabel(const std::size_t number, const std::string_view path) {
    std::string shown(path);
    if (shown.size() > MAXIMUM_LABEL_PATH) {
        // Keep the drive or root and the file's folder and name: C:\...\folder\file.navp
        const std::filesystem::path filePath = std::filesystem::u8path(shown);
        const std::string root = utf8(filePath.root_path());
        std::string tail = utf8(filePath.filename());
        if (const std::filesystem::path parent = filePath.parent_path().filename(); !parent.empty()) {
            tail = utf8(parent) + "\\" + tail;
        }
        shown = root + "...\\" + tail;
        if (shown.size() >= path.size()) {
            shown = path;
        }
    }
    std::string escaped;
    for (const char c : shown) {
        escaped += c;
        if (c == '&') {
            escaped += '&';
        }
    }
    return "&" + std::to_string(number + 1) + " " + escaped;
}

std::vector<std::string> RecentFiles::withFirst(std::vector<std::string> list, const std::string& path) {
    const std::string key = comparable(path);
    std::erase_if(list, [&key](const std::string& listed) { return comparable(listed) == key; });
    list.insert(list.begin(), path);
    if (list.size() > maximumFiles) {
        list.resize(maximumFiles);
    }
    return list;
}

void RecentFiles::add(const Kind kind, const std::string& path) {
    if (path.empty()) {
        return;
    }
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(std::filesystem::u8path(path), error);
    const std::string stored = error ? path : utf8(absolute.lexically_normal().make_preferred());
    lists[index(kind)] = withFirst(std::move(lists[index(kind)]), stored);
    save();
    updateMenu();
}

void RecentFiles::remove(const Kind kind, const std::string& path) {
    const std::string key = comparable(path);
    std::erase_if(lists[index(kind)], [&key](const std::string& listed) { return comparable(listed) == key; });
    save();
    updateMenu();
}

void RecentFiles::clear() {
    for (std::vector<std::string>& list : lists) {
        list.clear();
    }
    save();
    updateMenu();
}

const std::vector<std::string>& RecentFiles::files(const Kind kind) const {
    return lists[index(kind)];
}

bool RecentFiles::empty() const {
    return std::ranges::all_of(lists, [](const std::vector<std::string>& list) { return list.empty(); });
}

void RecentFiles::load() {
    const PersistedSettings& settings = PersistedSettings::getInstance();
    for (std::size_t kind = 0; kind < kindCount; ++kind) {
        lists[kind].clear();
        for (std::size_t file = 0; file < maximumFiles; ++file) {
            const std::string key = SETTINGS_KEYS[kind] + std::to_string(file + 1);
            if (const std::string path = settings.getValue(SETTINGS_SECTION, key, ""); !path.empty()) {
                lists[kind].push_back(path);
            }
        }
    }
}

void RecentFiles::save() const {
    PersistedSettings& settings = PersistedSettings::getInstance();
    for (std::size_t kind = 0; kind < kindCount; ++kind) {
        for (std::size_t file = 0; file < maximumFiles; ++file) {
            const std::string key = SETTINGS_KEYS[kind] + std::to_string(file + 1);
            settings.setValue(SETTINGS_SECTION, key, file < lists[kind].size() ? lists[kind][file] : "");
        }
    }
    if (!settings.save()) {
        Logger::log(NK_WARN, "Could not save the recently opened files.");
    }
}

wxMenu* RecentFiles::createMenu() {
    auto* menu = new wxMenu();
    for (std::size_t kind = 0; kind < kindCount; ++kind) {
        auto* kindMenu = new wxMenu();
        fillKindMenu(kindMenu, static_cast<Kind>(kind), lists[kind]);
        menu->Append(submenuId(static_cast<Kind>(kind)), LABELS[kind], kindMenu);
    }
    menu->AppendSeparator();
    menu->Append(IDM_FILE_OPEN_RECENT_CLEAR, "&Clear Recently Opened", "Forgets every recently opened file");
    return menu;
}

void RecentFiles::updateMenu() const {
    if (!wxIsMainThread()) {
        if (wxTheApp != nullptr) {
            wxTheApp->CallAfter([] { getInstance().updateMenu(); });
        }
        return;
    }
    wxMenuBar* bar = mainMenuBar();
    if (bar == nullptr) {
        return;
    }
    for (std::size_t kind = 0; kind < kindCount; ++kind) {
        if (wxMenuItem* item = bar->FindItem(submenuId(static_cast<Kind>(kind))); item && item->GetSubMenu()) {
            fillKindMenu(item->GetSubMenu(), static_cast<Kind>(kind), lists[kind]);
        }
    }
    Menu::updateMenuState();
}

bool RecentFiles::handleMenuClicked(const int menuId) {
    if (menuId == IDM_FILE_OPEN_RECENT_CLEAR) {
        clear();
        Logger::log(NK_DEBUG, "File -> Open Recent -> Clear Recently Opened clicked");
        return true;
    }
    if (menuId < IDM_FILE_OPEN_RECENT_FILE_FIRST ||
        menuId >= IDM_FILE_OPEN_RECENT_FILE_FIRST + static_cast<int>(kindCount * 10)) {
        return false;
    }
    const auto kind = static_cast<Kind>((menuId - IDM_FILE_OPEN_RECENT_FILE_FIRST) / 10);
    const auto file = static_cast<std::size_t>((menuId - IDM_FILE_OPEN_RECENT_FILE_FIRST) % 10);
    if (file >= lists[index(kind)].size()) {
        return true;
    }
    const std::string path = lists[index(kind)][file];
    std::error_code error;
    if (!std::filesystem::is_regular_file(std::filesystem::u8path(path), error)) {
        // As Windows programs do: say so, and offer to take it off the list.
        if (wxMessageBox(wxString::FromUTF8("Cannot find " + path +
                             ".\n\nIt may have been moved, renamed or deleted. Remove it from the list of recently "
                             "opened files?"),
                "NavKit", wxYES_NO | wxICON_WARNING, getMainFrame()) == wxYES) {
            remove(kind, path);
        }
        return true;
    }
    Logger::log(NK_DEBUG, "File -> Open Recent -> %s clicked", path.c_str());
    open(kind, path);
    return true;
}

void RecentFiles::open(const Kind kind, const std::string& path) {
    const FileSource source = FileSource::disk(path);
    const std::string name = std::filesystem::u8path(path).filename().string();
    switch (kind) {
    case Kind::Project:
        if (!Project::getInstance().isBusy()) {
            Project::getInstance().openProject(path);
        }
        break;
    case Kind::Scene:
        Scene::getInstance().loadSceneFromFile(path, source);
        break;
    case Kind::Glb:
        if (SceneMesh::getInstance().canLoad()) {
            SceneMesh::getInstance().loadGlbFromFile(path, source);
        }
        break;
    case Kind::Navp: {
        Navp& navp = Navp::getInstance();
        navp.loadedNavpText = path;
        navp.loadNavpFromFile(path);
        break;
    }
    case Kind::Airg: {
        Airg& airg = Airg::getInstance();
        if (!airg.canLoad()) {
            return;
        }
        airg.loadedAirgText = path;
        airg.loadAirgFromFile(path);
        break;
    }
    case Kind::Crmd:
        Crmd::getInstance().loadCrmdFromFiles({{path, name, source}});
        break;
    case Kind::Gfxf:
        if (Gfxf::getInstance().canLoad()) {
            Gfxf::getInstance().loadGfxfFromFile(path);
        }
        break;
    case Kind::Voxl:
        Voxl::getInstance().loadVoxlFromFiles({{path, name, source}});
        break;
    case Kind::Scda:
        if (!Scda::getInstance().canLoad()) {
            wxMessageBox("Load a scene before opening an Scda.", "NavKit", wxOK | wxICON_INFORMATION, getMainFrame());
            return;
        }
        Scda::getInstance().loadFiles({std::filesystem::u8path(path)}, true);
        break;
    case Kind::Count:
        return;
    }
    add(kind, path);
}
