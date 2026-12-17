#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/InputHandler.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include <algorithm>
#include <deque>
#include <string>

#include <GL/glew.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/render/TextRenderer.h"

namespace {
    const glm::vec4 HUD_TEXT_COLOR(1.0f, 1.0f, 1.0f, 0.5f);
    const glm::vec4 LOG_TEXT_COLOR(1.0f);
    const glm::vec4 LOG_BACKGROUND_COLOR(0.0f, 0.0f, 0.0f, 0.75f);
    const glm::vec4 SCROLLBAR_TRACK_COLOR(0.0f, 0.0f, 0.0f, 0.77f);
    const glm::vec4 SCROLLBAR_THUMB_COLOR(1.0f, 1.0f, 1.0f, 0.25f);
    const glm::vec4 SCROLLBAR_THUMB_HOVER_COLOR(1.0f, 0.77f, 0.0f, 0.38f);
    const glm::vec4 SCROLLBAR_THUMB_DRAG_COLOR(1.0f, 0.77f, 0.0f, 0.77f);
    const glm::vec4 SELECTION_COLOR(0.26f, 0.52f, 0.96f, 0.55f);
    constexpr int LOG_MARGIN = 20;
    constexpr int LOG_HEADER_HEIGHT = 28;
    constexpr int LOG_PADDING = 6;
    constexpr int LOG_SCROLL_STEP = 20;
    constexpr int SCROLLBAR_WIDTH = LOG_PADDING * 2;
    /// From the top of a line's box to its text's baseline.
    constexpr int TEXT_BASELINE_OFFSET = 14;
    /// Width of the highlight that marks a selected line break.
    constexpr float LINE_BREAK_SELECTION_WIDTH = 5.0f;

    std::string fileNameFromPath(const std::string& path) {
        const size_t separator = path.find_last_of("/\\");
        return separator == std::string::npos ? path : path.substr(separator + 1);
    }

    bool inRect(const int px, const int py, const int x, const int y, const int width, const int height) {
        return px >= x && px <= x + width && py >= y && py <= y + height;
    }

    /// The caret nearest @p x, from TextRenderer::screenTextCaretPositions.
    int columnAt(const std::vector<float>& carets, const float x) {
        for (size_t i = 0; i + 1 < carets.size(); ++i) {
            if (x < (carets[i] + carets[i + 1]) * 0.5f) {
                return static_cast<int>(i);
            }
        }
        return static_cast<int>(carets.size()) - 1;
    }
} // namespace

Gui::Gui() : showMenu(true), showLog(true) {}

void Gui::drawGui() {
    glFrontFace(GL_CCW);
    glDisable(GL_DEPTH_TEST);
    const Renderer& renderer = Renderer::getInstance();
    mouseOverMenu = false;
    if (!showMenu) {
        return;
    }
    TextRenderer& text = TextRenderer::getInstance();
    auto y = static_cast<float>(renderer.height);
    const auto addLine = [&](const std::string_view line) {
        y -= TextRenderer::SCREEN_LINE_HEIGHT;
        text.addScreenText(10, y, line, HUD_TEXT_COLOR);
    };
    addLine("W/S/A/D/Q/E: Move  LMB: Select / Deselect RMB: Rotate  Tab: Show / Hide UI  Ctrl: Slow camera movement  "
            "Shift: Fast camera movement");
    char line[256];
    snprintf(line, sizeof line, "Camera position: %f, %f, %f", renderer.cameraPos[0], renderer.cameraPos[1],
        renderer.cameraPos[2]);
    addLine(line);
    snprintf(line, sizeof line, "Camera angles: %f, %f", renderer.cameraEulers[0], renderer.cameraEulers[1]);
    addLine(line);
    const Navp& navp = Navp::getInstance();
    addLine("Loaded " + navp.sourceFormatName() + ": " + navp.loadedNavpText +
        (navp.state.loaded ? " (" + Scene::gameName(navp.sourceGame) + ")" : ""));
    const Airg& airg = Airg::getInstance();
    addLine("Loaded Airg: " + airg.loadedAirgText);
    const Crmd& crmd = Crmd::getInstance();
    if (const size_t crowdMapCount = crmd.crowdMapCount(); crowdMapCount > 0) {
        const std::vector<bool> visibility = crmd.crowdMapVisibility();
        const auto shownCount = crmd.showCrmd ? std::ranges::count(visibility, true) : 0;
        addLine("Loaded Crmds: " + std::to_string(crowdMapCount) + ", shown: " + std::to_string(shownCount));
    }
    const Voxl& voxl = Voxl::getInstance();
    if (const size_t voxlCount = voxl.voxelSpaceCount(); voxlCount > 0) {
        addLine("Loaded Voxls: " + std::to_string(voxlCount) + (voxl.showVoxl ? "" : " (hidden)"));
    }
    const Gfxf& gfxf = Gfxf::getInstance();
    if (gfxf.state.loaded && !gfxf.loadedFile.empty()) {
        addLine("Loaded Gfxf: " + fileNameFromPath(gfxf.loadedFile));
    }
    addLine(navp.selectedNavpAreaIndex != -1 ? "Selected Area Index: " + std::to_string(navp.selectedNavpAreaIndex + 1)
                                             : "Selected Area Index: None");
    addLine(airg.selectedWaypointIndex != -1 ? "Selected Waypoint Index: " + std::to_string(airg.selectedWaypointIndex)
                                             : "Selected Waypoint Index: None");
    if (showLog) {
        drawLog();
    } else {
        text.flushScreen();
    }
}

void Gui::drawLog() {
    const Renderer& renderer = Renderer::getInstance();
    const InputHandler& inputHandler = InputHandler::getInstance();
    TextRenderer& text = TextRenderer::getInstance();
    const int areaHeight = renderer.height > 440 ? 250 : static_cast<int>(static_cast<double>(renderer.height) * 0.2);
    const int areaX = LOG_MARGIN;
    const int areaY = LOG_MARGIN;
    const int areaWidth = renderer.width - LOG_MARGIN * 2;
    const int mouseX = inputHandler.mousePos[0];
    const int mouseY = inputHandler.mousePos[1];
    mouseOverMenu = inRect(mouseX, mouseY, areaX, areaY, areaWidth, areaHeight);

    Logger& logger = Logger::getInstance();
    std::lock_guard lock(logger.getLogMutex());
    const std::deque<std::string>& logBuffer = logger.getLogBuffer();
    const int totalLogCount = logger.getLogCount();
    const int lineHeight = static_cast<int>(TextRenderer::SCREEN_LINE_HEIGHT);
    // The lines scroll within the area below the header.
    const int viewTop = areaY + areaHeight - LOG_HEADER_HEIGHT;
    const int viewBottom = areaY + LOG_PADDING;
    const int viewHeight = viewTop - viewBottom;
    const int contentHeight = static_cast<int>(logBuffer.size()) * lineHeight;
    const int maxScroll = std::max(0, contentHeight - viewHeight);
    // Follow new lines while scrolled to the end.
    if (lastLogCount != totalLogCount) {
        const int addedLogs = lastLogCount == -1 ? totalLogCount : totalLogCount - lastLogCount;
        const int previousLineCount = std::max(0, static_cast<int>(logBuffer.size()) - addedLogs);
        const int previousMaxScroll = std::max(0, previousLineCount * lineHeight - viewHeight);
        if (lastLogCount == -1 || logScroll >= previousMaxScroll - 1 || logScroll >= maxScroll - 1) {
            logScroll = maxScroll;
        }
        lastLogCount = totalLogCount;
    }

    text.addScreenRect(static_cast<float>(areaX), static_cast<float>(areaY), static_cast<float>(areaWidth),
        static_cast<float>(areaHeight), 6, LOG_BACKGROUND_COLOR);
    text.addScreenText(static_cast<float>(areaX + LOG_HEADER_HEIGHT / 2),
        static_cast<float>(areaY + areaHeight - LOG_HEADER_HEIGHT / 2 - 4), "Log", HUD_TEXT_COLOR);

    // The scrollbar, shown when the lines overflow. Its thumb can be dragged and the wheel scrolls over the area.
    const bool leftDown = inputHandler.leftMouseDown;
    const bool leftPressed = leftDown && !leftMouseWasDown;
    const int trackX = areaX + areaWidth - LOG_PADDING * 3 + LOG_PADDING / 2;
    if (maxScroll > 0) {
        const int trackHeight = viewHeight;
        const int thumbHeight = std::max(1, trackHeight * viewHeight / contentHeight);
        const int thumbRange = trackHeight - thumbHeight;
        if (mouseOverMenu && inputHandler.mouseScroll) {
            logScroll = std::clamp(logScroll + LOG_SCROLL_STEP * inputHandler.mouseScroll, 0, maxScroll);
        }
        const auto thumbY = [&] { return viewBottom + thumbRange - thumbRange * logScroll / maxScroll; };
        const bool overThumb = inRect(mouseX, mouseY, trackX, thumbY(), SCROLLBAR_WIDTH, thumbHeight);
        if (leftPressed && overThumb) {
            draggingScrollbar = true;
            dragStartMouseY = mouseY;
            dragStartScroll = logScroll;
        }
        if (!leftDown) {
            draggingScrollbar = false;
        }
        if (draggingScrollbar && thumbRange > 0) {
            logScroll = std::clamp(dragStartScroll - (mouseY - dragStartMouseY) * maxScroll / thumbRange, 0, maxScroll);
        }
        const float radius = SCROLLBAR_WIDTH / 2.0f - 1;
        text.addScreenRect(static_cast<float>(trackX), static_cast<float>(viewBottom),
            static_cast<float>(SCROLLBAR_WIDTH), static_cast<float>(trackHeight), radius, SCROLLBAR_TRACK_COLOR);
        text.addScreenRect(static_cast<float>(trackX), static_cast<float>(thumbY()),
            static_cast<float>(SCROLLBAR_WIDTH), static_cast<float>(thumbHeight), radius,
            draggingScrollbar ? SCROLLBAR_THUMB_DRAG_COLOR
                : overThumb   ? SCROLLBAR_THUMB_HOVER_COLOR
                              : SCROLLBAR_THUMB_COLOR);
    } else {
        logScroll = 0;
        draggingScrollbar = false;
    }

    // Text is selected by dragging over it with the left mouse button, and copied with Ctrl+C (Cmd+C on macOS).
    const int textX = areaX + LOG_PADDING;
    const int lineCount = static_cast<int>(logBuffer.size());
    const int firstLogLine = totalLogCount - lineCount;
    const auto positionAt = [&](const int x, const int y) {
        const int fromTop = viewTop + logScroll - std::clamp(y, viewBottom, viewTop - 1);
        const int index = std::clamp(fromTop / lineHeight, 0, lineCount - 1);
        const std::vector<float> carets = text.screenTextCaretPositions(logBuffer[index]);
        return LogPosition{firstLogLine + index, columnAt(carets, static_cast<float>(x - textX))};
    };
    if (leftPressed && !draggingScrollbar) {
        const bool overText = lineCount > 0 && inRect(mouseX, mouseY, areaX, viewBottom, trackX - areaX, viewHeight);
        selectingLog = overText;
        selectionAnchor = selectionEnd = overText ? positionAt(mouseX, mouseY) : LogPosition{};
    }
    if (selectingLog && leftDown && lineCount > 0) {
        // Dragging past the top or bottom of the view scrolls it.
        if (mouseY >= viewTop) {
            logScroll = std::max(0, logScroll - LOG_SCROLL_STEP / 2);
        } else if (mouseY < viewBottom) {
            logScroll = std::min(maxScroll, logScroll + LOG_SCROLL_STEP / 2);
        }
        selectionEnd = positionAt(mouseX, mouseY);
    } else {
        selectingLog = false;
    }
    // A drag that started in the log keeps the mouse from selecting in the scene when it is released outside it.
    mouseOverMenu = mouseOverMenu || selectingLog || draggingScrollbar;
    leftMouseWasDown = leftDown;
    text.flushScreen();

    // Only the visible lines are drawn, clipped to the view, over the selection's highlight.
    const LogPosition selectionStart = std::min(selectionAnchor, selectionEnd);
    const LogPosition selectionStop = std::max(selectionAnchor, selectionEnd);
    const int firstLine = std::max(0, logScroll / lineHeight);
    const int lastLine = std::min(lineCount, (logScroll + viewHeight) / lineHeight + 1);
    for (int i = firstLine; i < lastLine; ++i) {
        const int lineTop = viewTop + logScroll - i * lineHeight;
        const std::string& line = logBuffer[i];
        if (const int logLine = firstLogLine + i;
            selectionStart != selectionStop && logLine >= selectionStart.line && logLine <= selectionStop.line) {
            const std::vector<float> carets = text.screenTextCaretPositions(line);
            const int lastColumn = static_cast<int>(line.size());
            const int from = logLine == selectionStart.line ? std::min(selectionStart.column, lastColumn) : 0;
            const int to = logLine == selectionStop.line ? std::min(selectionStop.column, lastColumn) : lastColumn;
            const float left = carets[from];
            const float right = carets[to] + (logLine == selectionStop.line ? 0.0f : LINE_BREAK_SELECTION_WIDTH);
            if (right > left) {
                text.addScreenRect(static_cast<float>(textX) + left, static_cast<float>(lineTop - lineHeight),
                    right - left, static_cast<float>(lineHeight), 0.0f, SELECTION_COLOR);
            }
        }
        text.addScreenText(
            static_cast<float>(textX), static_cast<float>(lineTop - TEXT_BASELINE_OFFSET), line, LOG_TEXT_COLOR);
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(textX, viewBottom, areaWidth - LOG_PADDING * 4, viewHeight);
    text.flushScreen();
    glDisable(GL_SCISSOR_TEST);
}

bool Gui::copyLogSelection() {
    const LogPosition start = std::min(selectionAnchor, selectionEnd);
    const LogPosition stop = std::max(selectionAnchor, selectionEnd);
    if (start == stop) {
        return false;
    }
    std::string selected;
    {
        Logger& logger = Logger::getInstance();
        std::lock_guard lock(logger.getLogMutex());
        const std::deque<std::string>& logBuffer = logger.getLogBuffer();
        const int firstLogLine = logger.getLogCount() - static_cast<int>(logBuffer.size());
        // Lines that have left the buffer since they were selected are gone.
        for (int logLine = std::max(start.line, firstLogLine); logLine <= stop.line; ++logLine) {
            const int index = logLine - firstLogLine;
            if (index >= static_cast<int>(logBuffer.size())) {
                break;
            }
            const std::string& line = logBuffer[index];
            const size_t from = logLine == start.line ? std::min(static_cast<size_t>(start.column), line.size()) : 0;
            const size_t to =
                logLine == stop.line ? std::min(static_cast<size_t>(stop.column), line.size()) : line.size();
            selected.append(line, from, to - from);
            if (logLine != stop.line) {
                selected += '\n';
            }
        }
    }
    if (selected.empty() || !wxTheClipboard->Open()) {
        return false;
    }
    wxString clipboardText = wxString::FromUTF8(selected);
    if (clipboardText.empty()) {
        // Not valid UTF-8, as when the selection splits a character.
        clipboardText = wxString::From8BitData(selected.data(), selected.size());
    }
    wxTheClipboard->SetData(new wxTextDataObject(clipboardText));
    wxTheClipboard->Close();
    return true;
}
