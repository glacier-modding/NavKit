#pragma once
#include <compare>

class Gui {
    explicit Gui();

public:
    static Gui& getInstance() {
        static Gui instance;
        return instance;
    }

    void drawGui();

    /// Copies the text selected in the log panel to the clipboard. Returns false when nothing is selected.
    bool copyLogSelection();

    bool mouseOverMenu = false;
    bool showMenu;
    bool showLog;

private:
    /// A place between two characters of the log. line counts every line logged since NavKit started, so a
    /// position keeps its line when older lines leave the log's buffer.
    struct LogPosition {
        int line = 0;
        int column = 0;

        bool operator==(const LogPosition&) const = default;
        auto operator<=>(const LogPosition&) const = default;
    };

    /// How far the log is scrolled from its first line, in pixels.
    int logScroll = 0;
    int lastLogCount = -1;
    bool draggingScrollbar = false;
    bool leftMouseWasDown = false;
    int dragStartMouseY = 0;
    int dragStartScroll = 0;
    /// The selection runs from where the mouse was pressed (the anchor) to where it is or was released.
    LogPosition selectionAnchor;
    LogPosition selectionEnd;
    bool selectingLog = false;

    void drawLog();
};
