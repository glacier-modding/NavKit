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
    constexpr int LOG_MARGIN = 20;
    constexpr int LOG_HEADER_HEIGHT = 28;
    constexpr int LOG_PADDING = 6;
    constexpr int LOG_SCROLL_STEP = 20;
    constexpr int SCROLLBAR_WIDTH = LOG_PADDING * 2;
    /// From the top of a line's box to its text's baseline.
    constexpr int TEXT_BASELINE_OFFSET = 14;

    std::string fileNameFromPath(const std::string& path) {
        const size_t separator = path.find_last_of("/\\");
        return separator == std::string::npos ? path : path.substr(separator + 1);
    }

    bool inRect(const int px, const int py, const int x, const int y, const int width, const int height) {
        return px >= x && px <= x + width && py >= y && py <= y + height;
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
    if (maxScroll > 0) {
        const int trackX = areaX + areaWidth - LOG_PADDING * 3 + LOG_PADDING / 2;
        const int trackHeight = viewHeight;
        const int thumbHeight = std::max(1, trackHeight * viewHeight / contentHeight);
        const int thumbRange = trackHeight - thumbHeight;
        if (mouseOverMenu && inputHandler.mouseScroll) {
            logScroll = std::clamp(logScroll + LOG_SCROLL_STEP * inputHandler.mouseScroll, 0, maxScroll);
        }
        const auto thumbY = [&] { return viewBottom + thumbRange - thumbRange * logScroll / maxScroll; };
        const bool overThumb = inRect(mouseX, mouseY, trackX, thumbY(), SCROLLBAR_WIDTH, thumbHeight);
        if (leftDown && !leftMouseWasDown && overThumb) {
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
    leftMouseWasDown = leftDown;
    text.flushScreen();

    // Only the visible lines are drawn, clipped to the view.
    const int textX = areaX + LOG_PADDING;
    const int firstLine = std::max(0, logScroll / lineHeight);
    const int lastLine = std::min(static_cast<int>(logBuffer.size()), (logScroll + viewHeight) / lineHeight + 1);
    for (int i = firstLine; i < lastLine; ++i) {
        const int lineTop = viewTop + logScroll - i * lineHeight;
        text.addScreenText(static_cast<float>(textX), static_cast<float>(lineTop - TEXT_BASELINE_OFFSET), logBuffer[i],
            LOG_TEXT_COLOR);
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(textX, viewBottom, areaWidth - LOG_PADDING * 4, viewHeight);
    text.flushScreen();
    glDisable(GL_SCISSOR_TEST);
}
