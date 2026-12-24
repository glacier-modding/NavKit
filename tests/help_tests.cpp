// Tests for the help: the help books the build packs, how NavKit's and the NavKit Bulk Generation Tool's menus are
// documented in them, and HelpViewer, which opens them in a wxHtmlHelpController help window.
//
// HelpTests [--dark-mode] [--screenshots <folder>]
//   --dark-mode         runs with wxWidgets' dark mode on, as NavKit and the tool do when dark mode is set
//   --screenshots <dir> also saves screenshots of the help windows to the folder (Windows only)

#include "../include/NavKit/bulk/BulkToolMenu.h"
#include "../include/NavKit/UiIds.h"
#include "../include/NavKit/module/HelpViewer.h"
#include "../include/NavKit/module/Menu.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <wx/app.h>
#include <wx/display.h>
#include <wx/artprov.h>
#include <wx/evtloop.h>
#include <wx/filesys.h>
#include <wx/fs_zip.h>
#include <wx/frame.h>
#include <wx/html/helpctrl.h>
#include <wx/html/helpfrm.h>
#include <wx/html/helpwnd.h>
#include <wx/html/htmlwin.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/settings.h>
#include <wx/splitter.h>
#include <wx/sstream.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#ifdef __WXMSW__
#include <wx/dcmemory.h>
#include <windows.h>
#endif
#ifdef __WXOSX__
#include <objc/runtime.h>
#endif

namespace {
    bool darkMode = false;
    int failures = 0;

    void require(const bool condition, const std::string& message) {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

#ifdef __WXOSX__
    /// Keeps this program out of the Dock and stops it from taking the focus from the user's own program.
    class BackgroundApp final : public wxApp {
    public:
        bool OSXIsGUIApplication() override {
            return false;
        }
    };

    /// Stops AppKit from putting this program's windows on the screen. wxWidgets still creates, sizes and lays them
    /// out, and still counts them as shown, which is what the tests check.
    void keepWindowsOffScreen() {
        Class window = objc_getClass("NSWindow");
        const auto ignore = [&](const char* name, IMP implementation) {
            const SEL selector = sel_registerName(name);
            Method method = class_getInstanceMethod(window, selector);
            if (method == nullptr) {
                throw std::runtime_error(std::string("NSWindow has no method ") + name);
            }
            method_setImplementation(method, implementation);
        };
        const auto ignoreSender = reinterpret_cast<IMP>(+[](id, SEL, id) {});
        ignore("makeKeyAndOrderFront:", ignoreSender);
        ignore("orderFront:", ignoreSender);
        ignore("orderBack:", ignoreSender);
        ignore("orderFrontRegardless", reinterpret_cast<IMP>(+[](id, SEL) {}));
        // Adding a child window to its parent shows it too.
        ignore("addChildWindow:ordered:", reinterpret_cast<IMP>(+[](id, SEL, id, long) {}));
    }
#endif

    void runTest(const std::string_view name, const std::function<void()>& test) {
        try {
            test();
            std::cout << "[pass] " << name << std::endl;
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << std::endl;
        }
    }

    std::string utf8(const wxString& text) {
        return text.utf8_string();
    }

    /// Lets the help window lay out, paint and delete the windows it destroyed.
    void processEvents() {
        for (int i = 0; i < 10; ++i) {
            wxTheApp->ProcessPendingEvents();
            wxTheApp->Yield(true);
            wxTheApp->ProcessIdle();
            wxMilliSleep(10);
        }
    }

    std::vector<wxTopLevelWindow*> topLevelWindowsTitled(const wxString& prefix) {
        std::vector<wxTopLevelWindow*> windows;
        for (wxWindow* window : wxTopLevelWindows) {
            auto* topLevel = wxDynamicCast(window, wxTopLevelWindow);
            if (topLevel && !wxPendingDelete.Member(topLevel) && topLevel->GetTitle().StartsWith(prefix)) {
                windows.push_back(topLevel);
            }
        }
        return windows;
    }

    /// The help books are copied next to this program, as they are next to NavKit and the tool.
    std::filesystem::path bookPath(const HelpBook& book) {
        return HelpViewer(nullptr, book).bookPath();
    }

    /// One file in a help book, which is a zip archive.
    std::optional<std::string> readBookFile(const std::filesystem::path& book, const wxString& file) {
        wxFileSystem fileSystem;
        const wxString url = wxFileSystem::FileNameToURL(wxFileName(wxString(book.wstring()))) + "#zip:" + file;
        const std::unique_ptr<wxFSFile> opened(fileSystem.OpenFile(url));
        if (!opened) {
            return std::nullopt;
        }
        wxStringOutputStream output(nullptr, wxConvUTF8);
        opened->GetStream()->Read(output);
        return utf8(output.GetString());
    }

    std::string unescapeHtml(std::string text) {
        for (const auto& [entity, character] : std::vector<std::pair<std::string, std::string>>{
                 {"&gt;", ">"}, {"&lt;", "<"}, {"&quot;", "\""}, {"&#x27;", "'"}, {"&amp;", "&"}}) {
            for (size_t at = text.find(entity); at != std::string::npos; at = text.find(entity, at)) {
                text.replace(at, entity.size(), character);
                at += character.size();
            }
        }
        return text;
    }

    std::string lowercase(std::string text) {
        for (char& character : text) {
            character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        }
        return text;
    }

    /// A help controller with the book loaded, with errors reported to the test.
    std::unique_ptr<HelpViewer> loadedViewer(wxWindow* parent, const HelpBook& book) {
        auto viewer = std::make_unique<HelpViewer>(
            parent, book, [](const wxString& message) { throw std::runtime_error(utf8(message)); });
        require(viewer->displayContents(), std::string("could not open ") + book.fileName);
        return viewer;
    }

    /// Visits each command of @p bar's menus with its menu's title, and the submenu it is in ("" at the top). The
    /// submenus' commands are visited rather than the submenus, except where @p visitWhole says to visit the submenu
    /// itself, such as for one that lists files.
    void forEachMenuItem(wxMenuBar* bar,
        const std::function<void(const wxString&, const wxString&, wxMenuItem*)>& visit,
        const std::function<bool(const wxMenuItem*)>& visitWhole = {}) {
        const std::function<void(const wxString&, const wxString&, wxMenu*)> visitMenu =
            [&](const wxString& menuTitle, const wxString& submenu, wxMenu* menu) {
                for (wxMenuItem* item : menu->GetMenuItems()) {
#ifdef __WXOSX__
                    // wxWidgets on macOS renames any Exit item to Quit, the Mac name; the help is written for Exit.
                    if (item->GetId() == wxID_EXIT || item->GetItemLabelText() == "Quit") {
                        continue;
                    }
#endif
                    if (item->IsSeparator()) {
                        continue;
                    }
                    if (item->GetSubMenu() != nullptr && !(visitWhole && visitWhole(item))) {
                        visitMenu(menuTitle, item->GetItemLabelText(), item->GetSubMenu());
                    } else {
                        visit(menuTitle, submenu, item);
                    }
                }
            };
        for (size_t menuIndex = 0; menuIndex < bar->GetMenuCount(); ++menuIndex) {
            visitMenu(wxMenuItem::GetLabelText(bar->GetMenuLabel(menuIndex)), "", bar->GetMenu(menuIndex));
        }
    }

    // ----------------------------------------------------------------------------------------------- help books

    void testBooksLoad() {
        for (const HelpBook& book : {HelpBooks::navKit, HelpBooks::bulkGeneration}) {
            const std::filesystem::path path = bookPath(book);
            require(std::filesystem::is_regular_file(path), "missing " + path.string());
            wxHtmlHelpController controller(nullptr, wxHF_DEFAULT_STYLE);
            require(controller.AddBook(wxFileName(wxString(path.wstring())), false), "could not load " + path.string());
            const wxHtmlHelpData& data = *controller.GetHelpData();
            require(data.GetBookRecArray().size() == 1, std::string(book.fileName) + " should hold one book");
            require(data.GetBookRecArray()[0].GetTitle() == book.title,
                std::string(book.fileName) + " has the title " + utf8(data.GetBookRecArray()[0].GetTitle()));
            require(data.GetContentsArray().size() > 1, std::string(book.fileName) + " has no contents");
            require(!data.GetIndexArray().empty(), std::string(book.fileName) + " has no index");
        }
    }

    /// Every contents and index entry opens a page in the book, at an anchor the page has.
    void testBookLinksResolve() {
        for (const HelpBook& book : {HelpBooks::navKit, HelpBooks::bulkGeneration}) {
            const std::filesystem::path path = bookPath(book);
            wxHtmlHelpController controller(nullptr, wxHF_DEFAULT_STYLE);
            require(controller.AddBook(wxFileName(wxString(path.wstring())), false), "could not load " + path.string());
            const wxHtmlHelpData& data = *controller.GetHelpData();
            std::vector<const wxHtmlHelpDataItem*> items;
            for (const wxHtmlHelpDataItem& item : data.GetContentsArray()) {
                items.push_back(&item);
            }
            for (const wxHtmlHelpDataItem& item : data.GetIndexArray()) {
                items.push_back(&item);
            }
            for (const wxHtmlHelpDataItem* item : items) {
                if (item->page.empty()) {
                    continue; // the book's own entry at the top of the contents
                }
                const wxString file = item->page.BeforeFirst('#');
                const std::optional<std::string> page = readBookFile(path, file);
                require(page.has_value(),
                    std::string(book.fileName) + ": " + utf8(item->name) + " links to missing " + utf8(file));
                const wxString anchor = item->page.AfterFirst('#');
                require(anchor.empty() || page->find("name=\"" + utf8(anchor) + "\"") != std::string::npos,
                    std::string(book.fileName) + ": " + utf8(item->name) + " links to missing anchor " +
                        utf8(item->page));
            }
        }
    }

    /// Every NavKit menu command has an index entry in NavKit's help. A command whose label appears in more than one
    /// menu section, such as Show Recast Debug Info, is listed with its section after it: "Show Recast Debug Info
    /// (Navp)".
    void testNavKitMenuDocumented() {
        wxHtmlHelpController controller(nullptr, wxHF_DEFAULT_STYLE);
        require(controller.AddBook(wxFileName(wxString(bookPath(HelpBooks::navKit).wstring())), false),
            "could not load NavKit.htb");
        std::vector<std::string> indexNames;
        for (const wxHtmlHelpDataItem& item : controller.GetHelpData()->GetIndexArray()) {
            indexNames.push_back(lowercase(utf8(item.name)));
        }
        const std::unique_ptr<wxMenuBar> bar(Menu::createMenuBar());
        std::string missing;
        // A command in a submenu such as File > Open > Scene... is documented as itself or with its submenu's name:
        // Open Scene. The dots of a command that opens a dialog are not part of its name. File > Open Recent lists
        // files, so it is documented as a whole.
        const auto commandName = [](const wxString& label) {
            std::string name = lowercase(utf8(label));
            if (name.ends_with("...")) {
                name.resize(name.size() - 3);
            }
            return name;
        };
        forEachMenuItem(
            bar.get(),
            [&](const wxString& menuTitle, const wxString& submenu, wxMenuItem* item) {
                const std::string label = commandName(item->GetItemLabelText());
                const std::string withSubmenu = submenu.empty() ? label : commandName(submenu) + " " + label;
                for (const std::string& name : indexNames) {
                    for (const std::string& candidate : {label, withSubmenu}) {
                        if (name == candidate || name.rfind(candidate + " (", 0) == 0) {
                            return;
                        }
                    }
                }
                missing += "\n  " + utf8(menuTitle) + " > " + (submenu.empty() ? "" : utf8(submenu) + " > ") +
                    utf8(item->GetItemLabelText());
            },
            [](const wxMenuItem* item) { return item->GetId() == IDM_FILE_OPEN_RECENT; });
        require(missing.empty(), "NavKit menu commands missing from NavKit.htb's index:" + missing);
    }

    /// Every menu command of the NavKit Bulk Generation Tool is named on its help's Menus page, as "Menu > Command".
    void testBulkToolMenuDocumented() {
        const std::optional<std::string> page = readBookFile(bookPath(HelpBooks::bulkGeneration), "menus.htm");
        require(page.has_value(), "NavKitBulkGeneration.htb has no menus.htm");
        const std::string text = unescapeHtml(*page);
        const std::unique_ptr<wxMenuBar> bar(NavKit::BulkToolMenu::create());
        std::string missing;
        forEachMenuItem(bar.get(), [&](const wxString& menuTitle, const wxString& submenu, wxMenuItem* item) {
            const std::string name = utf8(menuTitle) + " > " + (submenu.empty() ? "" : utf8(submenu) + " > ") +
                utf8(item->GetItemLabelText());
            if (text.find(name) == std::string::npos) {
                missing += "\n  " + name;
            }
        });
        require(missing.empty(), "Bulk Generation Tool menu commands missing from menus.htm:" + missing);
    }

    /// Help > Help Contents is where both programs open their help.
    void testHelpContentsMenuItems() {
        const std::unique_ptr<wxMenuBar> navKitBar(Menu::createMenuBar());
        const wxMenuItem* navKitItem = navKitBar->FindItem(IDM_HELP_CONTENTS);
        require(navKitItem != nullptr, "NavKit has no Help Contents command");
        require(navKitItem->GetItemLabelText() == "Help Contents", "NavKit's Help Contents command is mislabelled");
        require(navKitBar->GetMenuLabelText(navKitBar->FindMenu("Help")) == "Help", "NavKit has no Help menu");
        require(navKitBar->GetMenu(navKitBar->FindMenu("Help"))->FindItem(IDM_HELP_CONTENTS) != nullptr,
            "NavKit's Help Contents command is not in the Help menu");

        const std::unique_ptr<wxMenuBar> toolBar(NavKit::BulkToolMenu::create());
        const int helpMenu = toolBar->FindMenu("Help");
        require(helpMenu != wxNOT_FOUND, "the Bulk Generation Tool has no Help menu");
        const wxMenuItem* toolItem = toolBar->GetMenu(helpMenu)->FindItem(NavKit::BulkToolMenu::ID_HELP_CONTENTS);
        require(toolItem != nullptr, "the Bulk Generation Tool's Help menu has no Help Contents command");
        require(toolItem->GetItemLabelText() == "Help Contents",
            "the Bulk Generation Tool's Help Contents command is mislabelled");
    }

    /// A new help window is much larger than wxWidgets' 700 by 480 pixels, fits on its display, and has a wide
    /// contents panel.
    void requireLargeHelpWindow(wxHtmlHelpFrame* frame, const std::string& what) {
        const int displayIndex = wxDisplay::GetFromWindow(frame);
        const wxRect area =
            wxDisplay(displayIndex == wxNOT_FOUND ? 0u : static_cast<unsigned>(displayIndex)).GetClientArea();
        const wxSize expected = HelpViewer::windowSizeFor(area, frame);
#ifdef __WXOSX__
        // macOS can report a work area a couple of pixels different by the time the test looks, so the size the
        // viewer picked may differ slightly from one worked out now.
        const int tolerance = frame->FromDIP(4);
#else
        const int tolerance = 0;
#endif
        require(std::abs(frame->GetSize().x - expected.x) <= tolerance &&
                std::abs(frame->GetSize().y - expected.y) <= tolerance,
            what + ": the help window is " + std::to_string(frame->GetSize().x) + " by " +
                std::to_string(frame->GetSize().y) + " pixels, not " + std::to_string(expected.x) + " by " +
                std::to_string(expected.y));
        require(expected.x >= std::min(1000, area.width * 9 / 10) && expected.y >= std::min(700, area.height * 9 / 10),
            what + ": the help window is not much larger than wxWidgets' 700 by 480");
        require(
            area.Contains(frame->GetScreenRect()), what + ": the help window is not inside the display's work area");
        wxSplitterWindow* splitter = frame->GetHelpWindow()->GetSplitterWindow();
        require(splitter->IsSplit() && splitter->GetSashPosition() == frame->FromDIP(HelpViewer::navigationPanelWidth),
            what + ": the contents panel is " + std::to_string(splitter->GetSashPosition()) + " pixels wide");
    }

    // ----------------------------------------------------------------------------------------------- HelpViewer

    void testBookPaths() {
        const std::filesystem::path programFolder =
            std::filesystem::path(wxStandardPaths::Get().GetExecutablePath().ToStdWstring()).parent_path();
        require(bookPath(HelpBooks::navKit) == programFolder / "NavKit.htb",
            "NavKit.htb is not looked for beside "
            "the program");
        require(bookPath(HelpBooks::bulkGeneration) == programFolder / "NavKitBulkGeneration.htb",
            "NavKitBulkGeneration.htb is not looked for beside the program");
        const std::filesystem::path absolute = std::filesystem::temp_directory_path() / "book.htb";
        require(HelpViewer(nullptr, absolute, "Book").bookPath() == absolute, "an absolute book path was changed");
    }

    void testDisplayContentsOpensHelpWindow() {
        for (const HelpBook& book : {HelpBooks::navKit, HelpBooks::bulkGeneration}) {
            auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
            parent->Show();
            {
                const std::unique_ptr<HelpViewer> viewer = loadedViewer(parent, book);
                processEvents();
                wxHtmlHelpFrame* frame = viewer->helpController()->GetFrame();
                require(frame != nullptr, std::string(book.title) + ": no help window");
                require(frame->IsShown(), std::string(book.title) + ": the help window is hidden");
                require(frame->GetParent() == parent, std::string(book.title) + ": the help window has another parent");
                wxHtmlWindow* html = frame->GetHelpWindow()->GetHtmlWindow();
                const wxString firstPage = html->GetOpenedPageTitle();
                require(!firstPage.empty(), std::string(book.title) + ": no page is shown");
                require(frame->GetTitle() == wxString(book.title) + " - " + firstPage,
                    std::string(book.title) + ": the help window is titled " + utf8(frame->GetTitle()));
                require(!html->ToText().empty(), std::string(book.title) + ": the page is empty");
                requireLargeHelpWindow(frame, book.title);

                // Help Contents again brings the same window to the front.
                require(viewer->displayContents(), std::string(book.title) + ": could not open again");
                processEvents();
                require(viewer->helpController()->GetFrame() == frame,
                    std::string(book.title) + ": a second help window was opened");
                require(topLevelWindowsTitled(book.title).size() == 1,
                    std::string(book.title) + ": more than one help window is open");
            }
            processEvents();
            require(topLevelWindowsTitled(book.title).empty(),
                std::string(book.title) + ": the help window stayed open after its viewer was destroyed");
            parent->Destroy();
            processEvents();
        }
    }

    void testHelpWindowClosesWithParent() {
        auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
        parent->Show();
        const std::unique_ptr<HelpViewer> viewer = loadedViewer(parent, HelpBooks::navKit);
        processEvents();
        require(topLevelWindowsTitled(HelpBooks::navKit.title).size() == 1, "the help window did not open");
        parent->Destroy();
        processEvents();
        require(topLevelWindowsTitled(HelpBooks::navKit.title).empty(), "the help window outlived its parent");
    }

    void testHelpWindowCanBeReopenedAfterClosing() {
        auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
        parent->Show();
        {
            const std::unique_ptr<HelpViewer> viewer = loadedViewer(parent, HelpBooks::navKit);
            processEvents();
            viewer->helpController()->GetFrame()->Close();
            processEvents();
            require(topLevelWindowsTitled(HelpBooks::navKit.title).empty(), "the help window did not close");
            require(viewer->displayContents(), "could not open the help again");
            processEvents();
            require(viewer->helpController()->GetFrame() != nullptr, "the help window did not open again");
            requireLargeHelpWindow(viewer->helpController()->GetFrame(), "the reopened help window");
            require(topLevelWindowsTitled(HelpBooks::navKit.title).size() == 1, "the help window did not reopen");
        }
        parent->Destroy();
        processEvents();
    }

    /// On a small screen the help window is made to fit, at nine tenths of the work area.
    void testWindowSizeFitsSmallDisplays() {
        auto* window = new wxFrame(nullptr, wxID_ANY, "Help test window");
        const wxSize full = window->FromDIP(wxSize(HelpViewer::defaultWindowWidth, HelpViewer::defaultWindowHeight));
        require(HelpViewer::windowSizeFor(wxRect(0, 0, full.x * 2, full.y * 2), window) == full,
            "the help window is not its default size on a large display");
        require(HelpViewer::windowSizeFor(wxRect(0, 0, 1000, 600), window) == wxSize(std::min(full.x, 900), 540),
            "the help window does not fit a 1000 by 600 display");
        window->Destroy();
        processEvents();
    }

    void testMissingAndBrokenBooksAreReported() {
        const std::filesystem::path folder = std::filesystem::temp_directory_path() /
            ("navkit-help-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(folder);
        const std::filesystem::path broken = folder / "broken.htb";
        std::ofstream(broken) << "not a zip archive";
        for (const std::filesystem::path& path : {folder / "missing.htb", broken}) {
            std::vector<std::string> errors;
            HelpViewer viewer(
                nullptr, path, "Test Help", [&errors](const wxString& message) { errors.push_back(utf8(message)); });
            require(!viewer.displayContents(), path.filename().string() + " was opened");
            require(errors.size() == 1, path.filename().string() + " was not reported once");
            require(errors[0].find(path.filename().string()) != std::string::npos,
                "the error does not name " + path.filename().string());
            require(viewer.helpController() == nullptr, path.filename().string() + " left a help controller");
            require(topLevelWindowsTitled("Test Help").empty(), path.filename().string() + " opened a help window");
        }
        std::filesystem::remove_all(folder);
    }

    double luminance(const wxColour& colour) {
        return 0.2126 * colour.Red() + 0.7152 * colour.Green() + 0.0722 * colour.Blue();
    }

    /// The pages are drawn with the system window colours, which wxWidgets' dark mode turns dark. Links use the
    /// system link colour. Run once with --dark-mode and once without.
    void testPagesFollowDarkMode() {
        auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
        parent->Show();
        {
            const std::unique_ptr<HelpViewer> viewer = loadedViewer(parent, HelpBooks::navKit);
            processEvents();
            wxHtmlWindow* html = viewer->helpController()->GetFrame()->GetHelpWindow()->GetHtmlWindow();
            const wxColour background = html->GetBackgroundColour();
            require(background == wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW),
                "the page background is not the system window colour");
            const double pageLuminance = luminance(background);
            const double textLuminance = luminance(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
            require(wxSystemSettings::GetAppearance().IsDark() == darkMode, "the expected dark mode is not active");
            if (darkMode) {
                require(pageLuminance < 80, "the page background is not dark in dark mode");
                require(textLuminance > 170, "the page text is not light in dark mode");
            } else {
                require(pageLuminance > 170, "the page background is not light without dark mode");
                require(textLuminance < 80, "the page text is not dark without dark mode");
            }
            const double linkLuminance = luminance(html->GetParser()->GetLinkColor());
            require(std::abs(linkLuminance - pageLuminance) > 60, "links are hard to read against the page");
        }
        parent->Destroy();
        processEvents();
    }

    /// The toolbar's font options button, which wxWidgets draws in black, is drawn light in dark mode.
    void testToolbarArtFollowsDarkMode() {
        auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
        {
            const std::unique_ptr<HelpViewer> viewer = loadedViewer(parent, HelpBooks::navKit);
            const wxImage image = wxArtProvider::GetBitmap(wxART_HELP_SETTINGS, wxART_TOOLBAR).ConvertToImage();
            require(image.IsOk(), "no font options button art");
            double total = 0;
            int pixels = 0;
            int transparentPixels = 0;
            for (int y = 0; y < image.GetHeight(); ++y) {
                for (int x = 0; x < image.GetWidth(); ++x) {
                    if (image.IsTransparent(x, y)) {
                        ++transparentPixels;
                    } else {
                        total += luminance(wxColour(image.GetRed(x, y), image.GetGreen(x, y), image.GetBlue(x, y)));
                        ++pixels;
                    }
                }
            }
            require(pixels > 0, "the font options button art is empty");
            // The "A" is a letter on a transparent background, not a filled square.
            require(transparentPixels > image.GetWidth() * image.GetHeight() / 2,
                "the font options button lost its transparent background");
            const double average = total / pixels;
            if (darkMode) {
                require(average > 150, "the font options button is dark in dark mode");
            } else {
                require(average < 100, "the font options button is not dark without dark mode");
            }
        }
        parent->Destroy();
        processEvents();
    }

    // ---------------------------------------------------------------------------------------------- screenshots

#ifdef __WXMSW__
    void saveScreenshot(wxTopLevelWindow* window, const std::filesystem::path& file) {
        window->Raise();
        window->Refresh();
        window->Update();
        processEvents();
        const auto handle = static_cast<HWND>(window->GetHWND());
        RECT bounds{};
        GetWindowRect(handle, &bounds);
        const int width = bounds.right - bounds.left;
        const int height = bounds.bottom - bounds.top;
        // PrintWindow draws the window, even where other windows cover it, into a bitmap compatible with the screen.
        const HDC windowDc = GetWindowDC(handle);
        const HDC memoryDc = CreateCompatibleDC(windowDc);
        const HBITMAP capture = CreateCompatibleBitmap(windowDc, width, height);
        const HGDIOBJ previous = SelectObject(memoryDc, capture);
        const bool printed = PrintWindow(handle, memoryDc, PW_RENDERFULLCONTENT) != 0;
        SelectObject(memoryDc, previous);
        DeleteDC(memoryDc);
        ReleaseDC(handle, windowDc);
        require(printed, "could not capture " + file.string());
        wxBitmap bitmap;
        bitmap.InitFromHBITMAP(capture, width, height, 24); // the bitmap now owns the capture
        require(bitmap.ConvertToImage().SaveFile(wxString(file.wstring()), wxBITMAP_TYPE_PNG),
            "could not save " + file.string());
        std::cout << "saved " << file.string() << std::endl;
    }

    void saveScreenshots(const std::filesystem::path& folder) {
        std::filesystem::create_directories(folder);
        const std::string mode = darkMode ? "dark" : "light";
        auto* parent = new wxFrame(nullptr, wxID_ANY, "Help test parent");
        {
            const std::unique_ptr<HelpViewer> navKit = loadedViewer(parent, HelpBooks::navKit);
            wxHtmlHelpController* controller = navKit->helpController();
            wxHtmlHelpFrame* frame = controller->GetFrame();
            saveScreenshot(frame, folder / ("navkit-contents-" + mode + ".png"));
            controller->Display("file.htm#open-gfxf-from-rpkg");
            saveScreenshot(frame, folder / ("navkit-topic-" + mode + ".png"));
            controller->DisplayIndex();
            saveScreenshot(frame, folder / ("navkit-index-" + mode + ".png"));
            controller->KeywordSearch("CRMD");
            saveScreenshot(frame, folder / ("navkit-search-" + mode + ".png"));
        }
        {
            const std::unique_ptr<HelpViewer> bulk = loadedViewer(parent, HelpBooks::bulkGeneration);
            wxHtmlHelpController* controller = bulk->helpController();
            wxHtmlHelpFrame* frame = controller->GetFrame();
            controller->Display("start-and-pause.htm");
            saveScreenshot(frame, folder / ("bulk-topic-" + mode + ".png"));
        }
        parent->Destroy();
        processEvents();
    }
#endif
} // namespace

int main(int argc, char** argv) {
    std::optional<std::filesystem::path> screenshotFolder;
    bool showWindows = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--dark-mode") {
            darkMode = true;
        } else if (argument == "--screenshots" && i + 1 < argc) {
            screenshotFolder = std::filesystem::u8path(argv[++i]);
        } else if (argument == "--show-windows") {
            showWindows = true;
        } else {
            std::cerr << "usage: HelpTests [--dark-mode] [--screenshots <folder>] [--show-windows]" << std::endl;
            return 2;
        }
    }

#ifdef __WXMSW__
    // The tests open real help windows, so that they can check they are shown and fit the display. They are opened on
    // a desktop of their own, which is never switched to, so that they do not pop up over the user's work. This must
    // come before wxWidgets makes any window on this thread. Screenshots need the windows drawn on the user's desktop.
    HDESK testDesktop = nullptr;
    if (!showWindows && !screenshotFolder) {
        testDesktop = CreateDesktopW(L"NavKitHelpTests", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (testDesktop == nullptr || !SetThreadDesktop(testDesktop)) {
            std::cerr << "could not open the help tests' own desktop; their windows will be shown" << std::endl;
        }
    }
#elif defined(__WXOSX__)
    // macOS has no such desktops, so the windows are never put on the screen.
    if (!showWindows) {
        keepWindowsOffScreen();
    }
#else
    (void)showWindows;
#endif

    // A plain wxApp: NavKitLib's NavKitApp would open NavKit's window.
#ifdef __WXOSX__
    wxApp::SetInstance(showWindows ? new wxApp() : new BackgroundApp());
#else
    wxApp::SetInstance(new wxApp());
#endif
    int wxArgc = 1;
    if (!wxEntryStart(wxArgc, argv)) {
        std::cerr << "could not start wxWidgets" << std::endl;
        return 1;
    }
    // Errors and failed assertions are printed rather than shown in message boxes, which would stop the tests.
    delete wxLog::SetActiveTarget(new wxLogStderr());
    wxSetAssertHandler([](const wxString& file, const int line, const wxString& function, const wxString& condition,
                           const wxString& message) {
        std::cerr << "wxWidgets assertion failed: " << utf8(condition) << " " << utf8(message) << " in "
                  << utf8(function) << " (" << utf8(file) << ":" << line << ")" << std::endl;
        ++failures;
    });
#ifdef __WXMSW__
    if (darkMode && !wxTheApp->MSWEnableDarkMode(wxApp::DarkMode_Always)) {
        std::cerr << "dark mode is not available" << std::endl;
        return 1;
    }
#else
    // NavKit follows the system appearance on Linux and macOS; ask for the one under test so that the tests do not
    // depend on the theme of the machine they run on.
    if (wxTheApp->SetAppearance(darkMode ? wxApp::Appearance::Dark : wxApp::Appearance::Light) !=
        wxApp::AppearanceResult::Ok) {
        std::cerr << (darkMode ? "dark" : "light") << " mode is not available" << std::endl;
        return 1;
    }
#endif
    wxInitAllImageHandlers();
    // The tests read the books, which are zip archives, directly too.
    wxFileSystem::AddHandler(new wxZipFSHandler);
    {
        wxEventLoop loop;
        wxEventLoopActivator activator(&loop);

        runTest("help books load", testBooksLoad);
        runTest("help book links resolve", testBookLinksResolve);
        runTest("NavKit menu commands are documented", testNavKitMenuDocumented);
        runTest("Bulk Generation Tool menu commands are documented", testBulkToolMenuDocumented);
        runTest("Help Contents menu items", testHelpContentsMenuItems);
        runTest("help book paths", testBookPaths);
        runTest("Help Contents opens the help window", testDisplayContentsOpensHelpWindow);
        runTest("help window closes with its parent", testHelpWindowClosesWithParent);
        runTest("help window reopens after closing", testHelpWindowCanBeReopenedAfterClosing);
        runTest("help window fits small displays", testWindowSizeFitsSmallDisplays);
        runTest("missing and broken books are reported", testMissingAndBrokenBooksAreReported);
        runTest(darkMode ? "pages follow dark mode (dark)" : "pages follow dark mode (light)", testPagesFollowDarkMode);
        runTest(darkMode ? "toolbar follows dark mode (dark)" : "toolbar follows dark mode (light)",
            testToolbarArtFollowsDarkMode);
#ifdef __WXMSW__
        if (screenshotFolder) {
            runTest("screenshots", [&] { saveScreenshots(*screenshotFolder); });
        }
#endif
    }
    wxEntryCleanup();
#ifdef __WXMSW__
    if (testDesktop != nullptr) {
        CloseDesktop(testDesktop);
    }
#endif
    std::cout << (failures == 0 ? "All help tests passed." : std::to_string(failures) + " help test(s) failed.")
              << std::endl;
    return failures == 0 ? 0 : 1;
}
