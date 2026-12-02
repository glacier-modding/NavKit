#pragma once

#include <wx/app.h>
#include <wx/frame.h>
#include <wx/glcanvas.h>

#include "HelpViewer.h"

class NavKitApp final : public wxApp {
public:
    bool OnInit() override;
};

class MainFrame final : public wxFrame {
public:
    MainFrame();

    wxGLCanvas* renderPanel() const;

    /// Help > Help Contents: opens NavKit.htb in the help viewer.
    void showHelpContents();

private:
    void onMenu(wxCommandEvent& event);
    void onClose(wxCloseEvent& event);
    void onMove(wxMoveEvent& event);
    void onQuit(wxCommandEvent& event);
    void onCanvasMouseMove(wxMouseEvent& event);
    void onCanvasMouseDown(wxMouseEvent& event);
    void onCanvasMouseUp(wxMouseEvent& event);
    void onCanvasMouseCaptureLost(wxMouseCaptureLostEvent& event);
    void onCanvasMouseWheel(wxMouseEvent& event);
    void onCanvasKeyDown(wxKeyEvent& event);
    void onCanvasKeyUp(wxKeyEvent& event);
    void onCanvasKillFocus(wxFocusEvent& event);
    void onCanvasSize(wxSizeEvent& event);

    wxGLCanvas* panel;
    HelpViewer helpViewer;
};

bool initializeWx(int& argc, char** argv);
bool initializeRenderContext();
bool makeRenderContextCurrent();
void swapRenderBuffers();
void showMainWindow();
void processWxEvents();
void shutdownWx();
wxFrame* getMainFrame();
void showHelpContents();
wxGLCanvas* getRenderPanel();

void* getRenderPanelNativeWindow();
