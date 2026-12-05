#pragma once

class Gui {
    explicit Gui();

public:
    static Gui& getInstance() {
        static Gui instance;
        return instance;
    }

    void drawGui();

    bool mouseOverMenu = false;
    bool showMenu;
    bool showLog;

private:
    /// How far the log is scrolled from its first line, in pixels.
    int logScroll = 0;
    int lastLogCount = -1;
    bool draggingScrollbar = false;
    bool leftMouseWasDown = false;
    int dragStartMouseY = 0;
    int dragStartScroll = 0;

    void drawLog();
};
