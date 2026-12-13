#include "../../include/NavKit/bulk/BulkToolMenu.h"

#include <wx/menu.h>

namespace NavKit::BulkToolMenu {
    wxMenuBar* create() {
        auto* bar = new wxMenuBar();
        auto* file = new wxMenu();
        file->Append(wxID_EXIT, "E&xit");
        bar->Append(file, "&File");
        auto* settings = new wxMenu();
        settings->Append(ID_NAVKIT_SETTINGS, "&NavKit Settings");
        settings->Append(ID_BULK_TOOL_SETTINGS, "&Bulk Tool Settings");
        bar->Append(settings, "&Settings");
        auto* tools = new wxMenu();
        tools->Append(ID_FILL_MODS, "&Fill Downloaded Mods...");
        tools->AppendSeparator();
        tools->Append(ID_OPEN_NAVKIT, "Open &NavKit");
        bar->Append(tools, "&Tools");
        auto* help = new wxMenu();
        help->Append(ID_HELP_CONTENTS, "&Help Contents");
        help->AppendSeparator();
        help->Append(ID_ABOUT, "&About NavKit Bulk Generation Tool");
        bar->Append(help, "&Help");
        return bar;
    }
} // namespace NavKit::BulkToolMenu
