#pragma once

#include <filesystem>
#include <functional>
#include <memory>

#include <wx/string.h>

class wxHtmlHelpController;
class wxRect;
class wxSize;
class wxWindow;

/// A help book: a .htb file, which the build packs from a folder in src/resource/help, and its window title.
struct HelpBook {
    const char* fileName;
    const char* title;
};

namespace HelpBooks {
    /// Help > Help Contents in NavKit.
    inline constexpr HelpBook navKit{"NavKit.htb", "NavKit Help"};
    /// Help > Help Contents in the NavKit Bulk Generation Tool.
    inline constexpr HelpBook bulkGeneration{"NavKitBulkGeneration.htb", "NavKit Bulk Generation Tool Help"};
} // namespace HelpBooks

/// Shows a help book in a wxHtmlHelpController help window, with its contents, index and search. The help window
/// belongs to the parent window and closes with it. Its pages use the system window colours, so they follow dark mode.
class HelpViewer {
public:
    /// The size a new help window opens at, in DIPs, which is made smaller on a screen that it does not fit.
    static constexpr int defaultWindowWidth = 1280;
    static constexpr int defaultWindowHeight = 900;
    /// The width of the help window's contents, index and search panel, in DIPs.
    static constexpr int navigationPanelWidth = 320;

    /// The size, in pixels, of a new help window for that display area: the default width and height, scaled for the
    /// window's DPI, and at most nine tenths of the area.
    static wxSize windowSizeFor(const wxRect& displayArea, const wxWindow* window);

    using ErrorReporter = std::function<void(const wxString& message)>;

    /// A relative bookPath is looked for in the application's resource folder. Errors go to reportError, or to a
    /// message box when it is empty.
    HelpViewer(wxWindow* parent, std::filesystem::path bookPath, wxString title, ErrorReporter reportError = {});
    HelpViewer(wxWindow* parent, const HelpBook& book, ErrorReporter reportError = {});
    ~HelpViewer();

    HelpViewer(const HelpViewer&) = delete;
    HelpViewer& operator=(const HelpViewer&) = delete;

    /// Opens the help window at the book's contents, or brings it to the front if it is already open. Returns false,
    /// after reporting the error, when the book cannot be loaded.
    bool displayContents();

    /// The book's absolute path.
    std::filesystem::path bookPath() const;

    /// The help controller, once the book has been loaded.
    wxHtmlHelpController* helpController() const;

private:
    bool loadBook();
    void sizeNewHelpWindow() const;

    wxWindow* parent;
    std::filesystem::path book;
    wxString title;
    ErrorReporter reportError;
    std::unique_ptr<wxHtmlHelpController> controller;
};
