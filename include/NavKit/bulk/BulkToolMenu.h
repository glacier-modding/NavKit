#pragma once

#include <wx/defs.h>

class wxMenuBar;

namespace NavKit::BulkToolMenu {
    /// The NavKit Bulk Generation Tool's own menu commands.
    enum Id {
        ID_HELP_CONTENTS = wxID_HIGHEST + 1,
        ID_ABOUT,
        ID_NAVKIT_SETTINGS,
        ID_BULK_TOOL_SETTINGS,
        ID_FILL_MODS,
        ID_OPEN_NAVKIT
    };

    /// The tool's menu bar: File, Settings, Tools and Help. The tool's frame binds the commands.
    wxMenuBar* create();
} // namespace NavKit::BulkToolMenu
