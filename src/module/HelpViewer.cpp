#include "../../include/NavKit/module/HelpViewer.h"

#include <algorithm>
#include <utility>

#include <wx/artprov.h>
#include <wx/display.h>
#include <wx/filename.h>
#include <wx/filesys.h>
#include <wx/fs_zip.h>
#include <wx/html/helpctrl.h>
#include <wx/html/helpfrm.h>
#include <wx/html/helpwnd.h>
#include <wx/image.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/splitter.h>

#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/util/FileUtil.h"

namespace {
    /// A .htb book is a zip archive, which wxFileSystem reads only once a zip handler is registered.
    void registerZipHandler() {
        static bool registered = false;
        if (!registered) {
            wxFileSystem::AddHandler(new wxZipFSHandler);
            registered = true;
        }
    }

    /// wxWidgets draws the help window's font options button, the "A" on its toolbar, in black, which is hard to see
    /// on a dark toolbar. In dark mode this draws it light.
    class DarkModeHelpArtProvider final : public wxArtProvider {
    protected:
        wxBitmap CreateBitmap(const wxArtID& id, const wxArtClient& client, const wxSize& size) override {
            if (id != wxART_HELP_SETTINGS || creating) {
                return wxNullBitmap;
            }
            creating = true;
            const wxBitmap original = wxArtProvider::GetBitmap(id, client, size);
            creating = false;
            if (!original.IsOk()) {
                return wxNullBitmap;
            }
            wxImage image = original.ConvertToImage();
            const wxColour light = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
            for (int y = 0; y < image.GetHeight(); ++y) {
                for (int x = 0; x < image.GetWidth(); ++x) {
                    if (image.IsTransparent(x, y)) {
                        continue;
                    }
                    const int luminance =
                        (image.GetRed(x, y) * 2126 + image.GetGreen(x, y) * 7152 + image.GetBlue(x, y) * 722) / 10000;
                    if (luminance < 110) {
                        image.SetRGB(x, y, light.Red(), light.Green(), light.Blue());
                    }
                }
            }
            return {image};
        }

    private:
        bool creating = false;
    };

    void registerDarkModeArt() {
        static bool registered = false;
        if (!registered && wxSystemSettings::GetAppearance().IsDark()) {
            wxArtProvider::Push(new DarkModeHelpArtProvider);
            registered = true;
        }
    }
} // namespace

HelpViewer::HelpViewer(wxWindow* parent, std::filesystem::path bookPath, wxString title, ErrorReporter reportError) :
    parent(parent), book(std::move(bookPath)), title(std::move(title)), reportError(std::move(reportError)) {
    if (book.is_relative()) {
        book = FileUtil::getApplicationResourcePath(book);
    }
}

HelpViewer::HelpViewer(wxWindow* parent, const HelpBook& book, ErrorReporter reportError) :
    HelpViewer(parent, std::filesystem::u8path(book.fileName), wxString::FromUTF8(book.title), std::move(reportError)) {
}

HelpViewer::~HelpViewer() = default;

std::filesystem::path HelpViewer::bookPath() const {
    return book;
}

wxHtmlHelpController* HelpViewer::helpController() const {
    return controller.get();
}

bool HelpViewer::loadBook() {
    if (controller) {
        return true;
    }
    registerZipHandler();
    registerDarkModeArt();
    auto helpController = std::make_unique<wxHtmlHelpController>(parent, wxHF_DEFAULT_STYLE);
    helpController->SetTitleFormat(title + " - %s");
    const wxString path(book.wstring());
    if (!std::filesystem::is_regular_file(book) || !helpController->AddBook(wxFileName(path), false)) {
        Logger::log(NK_ERROR, "Could not load the help book %s.", path.utf8_str().data());
        const wxString message = "Could not load the help book:\n" + path;
        if (reportError) {
            reportError(message);
        } else {
            wxMessageBox(message, title, wxOK | wxICON_ERROR, parent);
        }
        return false;
    }
    controller = std::move(helpController);
    return true;
}

wxSize HelpViewer::windowSizeFor(const wxRect& displayArea, const wxWindow* window) {
    const wxSize size = window->FromDIP(wxSize(defaultWindowWidth, defaultWindowHeight));
    return {std::min(size.x, displayArea.width * 9 / 10), std::min(size.y, displayArea.height * 9 / 10)};
}

/// wxWidgets opens a help window at 700 by 480 pixels, too small for the pages; this makes a new one larger, centred
/// on its parent and inside the display's work area, with a wider contents panel.
void HelpViewer::sizeNewHelpWindow() const {
    wxHtmlHelpFrame* frame = controller->GetFrame();
    if (frame == nullptr) {
        return;
    }
    const int displayIndex = wxDisplay::GetFromWindow(parent != nullptr ? parent : frame);
    const wxRect area =
        wxDisplay(displayIndex == wxNOT_FOUND ? 0u : static_cast<unsigned>(displayIndex)).GetClientArea();
    const wxSize size = windowSizeFor(area, frame);
    frame->SetSize(size);
    frame->Centre();
    wxPoint position = frame->GetPosition();
    position.x = std::clamp(position.x, area.x, area.GetRight() - size.x + 1);
    position.y = std::clamp(position.y, area.y, area.GetBottom() - size.y + 1);
    frame->Move(position);

    wxHtmlHelpWindow* helpWindow = frame->GetHelpWindow();
    const int panelWidth = frame->FromDIP(navigationPanelWidth);
    helpWindow->GetCfgData().sashpos = panelWidth;
    if (wxSplitterWindow* splitter = helpWindow->GetSplitterWindow(); splitter != nullptr && splitter->IsSplit()) {
        splitter->SetSashPosition(panelWidth);
    }
}

bool HelpViewer::displayContents() {
    if (!loadBook()) {
        return false;
    }
    const bool opening = controller->GetFrame() == nullptr;
    controller->DisplayContents();
    if (opening) {
        sizeNewHelpWindow();
    }
    return true;
}
