#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

class wxMenu;

/// The files the user opened recently, by type, for File > Open Recent. They are kept in NavKit.ini, newest first.
class RecentFiles {
public:
    enum class Kind : std::size_t { Project, Scene, Glb, Navp, Airg, Crmd, Gfxf, Voxl, Scda, Count };

    static constexpr std::size_t kindCount = static_cast<std::size_t>(Kind::Count);

    /// How many files of each type are kept, numbered 1 to 9 in the menu.
    static constexpr std::size_t maximumFiles = 9;

    static RecentFiles& getInstance() {
        static RecentFiles instance;
        return instance;
    }

    /// Puts @p path first in the list of @p kind, keeping the list to maximumFiles, saves the lists, and updates the
    /// menu. The same file is listed once, whatever case its path is in.
    void add(Kind kind, const std::string& path);

    void remove(Kind kind, const std::string& path);

    /// Forgets every recently opened file.
    void clear();

    [[nodiscard]] const std::vector<std::string>& files(Kind kind) const;

    [[nodiscard]] bool empty() const;

    /// Reads the lists from NavKit.ini.
    void load();

    /// The Open Recent submenu: a submenu for each file type, and Clear Recently Opened.
    wxMenu* createMenu();

    /// Updates the Open Recent submenu of NavKit's menu bar to the lists, and which entries can be used.
    void updateMenu() const;

    /// Opens a recently opened file whose menu item was chosen. Returns whether @p menuId was one.
    bool handleMenuClicked(int menuId);

    /// The menu item of a type's submenu, and of its file at @p index.
    static int submenuId(Kind kind);
    static int fileId(Kind kind, std::size_t index);

    /// The menu item that opens a file of @p kind with a file dialog.
    static int openCommandId(Kind kind);

    static const char* kindLabel(Kind kind);

    /// A file's menu label, as Windows programs show them: its number as the access key, then its path, shortened in
    /// the middle when long, with '&' doubled so that it is shown.
    static std::string menuLabel(std::size_t index, std::string_view path);

    /// @p list with @p path first, once, and at most maximumFiles long.
    static std::vector<std::string> withFirst(std::vector<std::string> list, const std::string& path);

private:
    RecentFiles() = default;

    void save() const;

    void open(Kind kind, const std::string& path);

    std::array<std::vector<std::string>, kindCount> lists;
};
