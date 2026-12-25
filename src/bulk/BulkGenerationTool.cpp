// NavKit Bulk Generation Tool: generates NAVP, AIRG, CRMD, GFXF and SCDA files for a queue of missions, old or new, and
// writes them in the Simple Mod Framework layout <game files output>/<chunk>/<mission>/<hash>.<type>, and can keep each
// mission's source files in a separate folder. When the game files output folder is an SMF mod's content folder, it
// deploys the mod and verifies the deployed files once the queue is finished. It also makes the files that a mod shared
// without the game's files needs, from the scene the mod was made of.

#include "../../include/NavKit/bulk/BulkGenerator.h"
#include "../../include/NavKit/bulk/BulkToolMenu.h"
#include "../../include/NavKit/bulk/LivePipeline.h"
#include "../../include/NavKit/bulk/MissionList.h"
#include "../../include/NavKit/bulk/ModResources.h"
#include "../../include/NavKit/NavKitConfig.h"
#include "../../include/NavKit/module/HelpViewer.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/util/FileUtil.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <wx/app.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/display.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/listbox.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/radiobox.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/timer.h>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
    using NavKit::Bulk::Mission;
    using NavKit::Bulk::MissionResult;
    using NavKit::Bulk::Phase;
    using NavKit::LivePipeline::LogLevel;
    namespace BulkToolMenu = NavKit::BulkToolMenu;

    constexpr const char* settingsSection = "BulkGeneration";
    constexpr const char* toolTitle = "NavKit Bulk Generation Tool";

    /// A native text box keeps the scroll offset it had when it was narrower, hiding the start of the path. This runs
    /// after the pending layout, and leaves the caret alone while the user is editing.
    void showPathStart(wxTextCtrl* box) {
        box->CallAfter([box] {
            if (!box->HasFocus()) {
                box->SetInsertionPoint(0);
            }
        });
    }

    std::string utf8(const std::filesystem::path& path) {
        return wxString(path.wstring()).utf8_string();
    }

    std::string timestamp() {
        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        std::ostringstream stream;
        stream << std::put_time(&local, "%H:%M:%S");
        return stream.str();
    }

    /// Command-line options for running the tool unattended, for example from a script.
    struct Automation {
        std::optional<std::string> outputDirectory;
        std::optional<std::string> sourceDirectory;
        std::optional<std::string> smfV3Directory;
        /// Missions to queue once the scan finishes, by name or part of the scene path.
        std::vector<std::string> queue;
        bool start = false;
        bool closeWhenDone = false;
        bool keepSceneFiles = false;
        bool saveProjects = false;
        /// Downloaded mods to fill in, instead of a queue.
        std::vector<NavKit::ModResources::Job> fillMods;
    };

    /// Where a mission is, as a fraction of its work, when each phase starts; from the measured average phase times.
    double phaseStart(const Phase phase) {
        switch (phase) {
        case Phase::FindingResources:
            return 0.0;
        case Phase::LoadingScene:
            return 0.01;
        case Phase::BuildingGlb:
            return 0.2;
        case Phase::BuildingNavp:
            return 0.47;
        case Phase::BuildingAirg:
            return 0.5;
        case Phase::BuildingScda:
            return 0.46;
        case Phase::BuildingVoxl:
            return 0.465;
        case Phase::BuildingGfxf:
            return 0.93;
        case Phase::Saving:
            return 0.97;
        case Phase::BuildingCrmd:
            return 0.98;
        }
        return 0.0;
    }

    /// A play triangle or two pause bars, drawn so no image files have to be shipped.
    wxBitmap makeIcon(const bool play, const int size, const wxColour& colour) {
        wxImage image(size, size);
        image.InitAlpha();
        std::fill_n(image.GetAlpha(), size * size, static_cast<unsigned char>(0));
        {
            const std::unique_ptr<wxGraphicsContext> context(wxGraphicsContext::Create(image));
            context->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            context->SetBrush(wxBrush(colour));
            context->SetPen(*wxTRANSPARENT_PEN);
            const double margin = size * 0.15;
            if (play) {
                wxGraphicsPath path = context->CreatePath();
                path.MoveToPoint(margin * 1.4, margin);
                path.AddLineToPoint(size - margin, size / 2.0);
                path.AddLineToPoint(margin * 1.4, size - margin);
                path.CloseSubpath();
                context->FillPath(path);
            } else {
                const double barWidth = size * 0.25;
                context->DrawRectangle(margin, margin, barWidth, size - 2 * margin);
                context->DrawRectangle(size - margin - barWidth, margin, barWidth, size - 2 * margin);
            }
        }
        return wxBitmap(image);
    }

    /// A progress bar with the percentage drawn in its centre.
    class PercentBar final : public wxPanel {
    public:
        explicit PercentBar(wxWindow* parent) : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxSize(-1, 26)) {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            Bind(wxEVT_PAINT, &PercentBar::onPaint, this);
            Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
                Refresh();
                event.Skip();
            });
        }

        void setFraction(const double value) {
            const double clamped = std::clamp(value, 0.0, 1.0);
            if (clamped != fraction) {
                fraction = clamped;
                Refresh();
            }
        }

    private:
        void onPaint(wxPaintEvent&) {
            wxAutoBufferedPaintDC dc(this);
            const wxSize size = GetClientSize();
            dc.SetBrush(wxBrush(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW)));
            dc.SetPen(wxPen(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNSHADOW)));
            dc.DrawRectangle(0, 0, size.x, size.y);
            const int filled = static_cast<int>((size.x - 2) * fraction);
            if (filled > 0) {
                dc.SetBrush(wxBrush(wxColour(6, 176, 37)));
                dc.SetPen(*wxTRANSPARENT_PEN);
                dc.DrawRectangle(1, 1, filled, size.y - 2);
            }
            const wxString text = wxString::Format("%d%%", static_cast<int>(fraction * 100.0 + 0.5));
            dc.SetFont(GetFont().Bold());
            dc.SetTextForeground(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
            const wxSize textSize = dc.GetTextExtent(text);
            dc.DrawText(text, (size.x - textSize.x) / 2, (size.y - textSize.y) / 2);
        }

        double fraction = 0.0;
    };

    class BulkGenerationFrame final : public wxFrame {
    public:
        explicit BulkGenerationFrame(Automation automation) :
            wxFrame(nullptr, wxID_ANY, toolTitle, wxDefaultPosition, wxSize(980, 920)),
            automation(std::move(automation)), helpViewer(this, HelpBooks::bulkGeneration) {
#ifdef _WIN32
            // NavKit's icon, which NavKit.rc builds into the tool as resource 101 (IDI_NAVKIT), in every size it has.
            if (const wxIconBundle icons("#101", GetModuleHandleW(nullptr)); icons.GetIconCount() > 0) {
                SetIcons(icons);
            }
#endif
            buildMenuBar();
            buildLayout();
            openLogFile();
            NavKit::LivePipeline::setLogSink([this](const LogLevel level, const std::string& message) {
                // Detail is step-by-step progress; the operations themselves are shown at every level. The log file
                // gets every step.
                if (level == LogLevel::Detail && logLevel.load() == 0) {
                    writeLogFile(logLine(level, message));
                    return;
                }
                appendLog(level, message);
            });
            Logger::setListener([this](const LogCategory category, const std::string& message) {
                const int level = logLevel.load();
                if (level == 0 || (category == NK_DEBUG && level < 2)) {
                    return;
                }
                appendLog(category == NK_ERROR ? LogLevel::Error
                        : category == NK_WARN  ? LogLevel::Warning
                                               : LogLevel::Detail,
                    (category == NK_DEBUG ? "[NavKit debug] " : "[NavKit] ") + message);
            });
            Bind(wxEVT_CLOSE_WINDOW, &BulkGenerationFrame::onClose, this);
            closeTimer.Bind(wxEVT_TIMER, [](wxTimerEvent&) { stopChildProcesses(); });
            statusText->ChangeValue("Loading...");
            updateButtons();
            // The settings and the mission list load once the window is on screen.
            CallAfter([this] {
                loadSettings();
                loaded = true;
                updateButtons();
                loadMissionsOrScan();
                missionList->SetFocus();
            });
        }

        ~BulkGenerationFrame() override {
            Logger::setListener({});
            NavKit::LivePipeline::setLogSink({});
            if (worker.joinable()) {
                worker.join();
            }
        }

    private:
        // ------------------------------------------------------------------------------------------------- layout

        void buildLayout() {
            // A menu bar needs a frame, and a frame needs a panel for tab navigation and the dialog background.
            auto* panel = new wxPanel(this);
            auto* root = new wxBoxSizer(wxVERTICAL);

            // Top: file types.
            auto* typesBox = new wxStaticBoxSizer(wxHORIZONTAL, panel, "File types");
            navpCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "NAVP");
            airgCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "AIRG");
            crmdCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "CRMD");
            gfxfCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "GFXF");
            gfxfCheck->SetToolTip("Builds the mission's map from the scene. Needs Java, which FFDec runs on.");
            scdaCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "SCDA");
            scdaCheck->SetToolTip("Builds the scatter data (such as tall grass) of the scene's scatter containers, "
                                  "replacing the official SCDAs, and of the NavKit scatter boxes that a deployed mod "
                                  "adds.");
            voxlCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "VOXL");
            voxlCheck->SetToolTip("Builds the voxel spaces that flying agents such as drones find their way through.");
            brickCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "Brick");
            brickCheck->SetToolTip("Writes the scene as a Glacier brick (.entity.json) to the source files directory, "
                                   "with its entities using the mission's files.");
            for (wxCheckBox* check : {navpCheck, airgCheck, crmdCheck, gfxfCheck, scdaCheck, voxlCheck, brickCheck}) {
                typesBox->Add(check, 0, wxALL, 6);
            }
            typesBox->AddStretchSpacer();
            keepSceneFilesCheck = new wxCheckBox(
                typesBox->GetStaticBox(), wxID_ANY, "Keep .nav.json, .glb, .gfx and .blend source files");
            keepSceneFilesCheck->SetToolTip("Also saves each mission's scene, geometry, map (when GFXF is built) and "
                                            "Blender file to the source files directory.");
            typesBox->Add(keepSceneFilesCheck, 0, wxALL, 6);
            saveProjectsCheck = new wxCheckBox(typesBox->GetStaticBox(), wxID_ANY, "Save a project for each mission");
            saveProjectsCheck->SetToolTip("Also saves a NavKit project (.nvproj.json) beside each mission's source "
                                          "files, which opens its scene, geometry and generated files in NavKit. Keeps "
                                          "the source files too.");
            typesBox->Add(saveProjectsCheck, 0, wxALL, 6);
            root->Add(typesBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

            // Middle: mission selector, buttons, queue.
            auto* middle = new wxBoxSizer(wxHORIZONTAL);
            auto* missionsBox = new wxStaticBoxSizer(wxVERTICAL, panel, "Mission Selector");
            missionList = new wxListBox(missionsBox->GetStaticBox(), wxID_ANY, wxDefaultPosition, wxSize(-1, 260), 0,
                nullptr, wxLB_EXTENDED | wxLB_NEEDED_SB | wxLB_HSCROLL);
            missionsBox->Add(missionList, 1, wxEXPAND | wxALL, 4);
            scanButton = new wxButton(missionsBox->GetStaticBox(), wxID_ANY, "Scan RPKG files for missions");
            scanButton->SetToolTip("Scans the game's RPKG files for every mission that uses a NAVP or AIRG and saves "
                                   "the list, which the tool loads when it opens. Scan again after a game update.");
            missionsBox->Add(scanButton, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
            scanButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { startScan(); });
            addNewMissionButton = new wxButton(missionsBox->GetStaticBox(), wxID_ANY, "Add New Mission...");
            addNewMissionButton->SetToolTip("Lists a brand-new mission, such as one a mod adds, by its scene path. "
                                            "Deploy the mod first. A scene with no NAVP or AIRG gets new ones, named "
                                            "after the scene. Select a new mission and press Delete to remove it.");
            missionsBox->Add(addNewMissionButton, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
            addNewMissionButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAddNewMission(); });
            middle->Add(missionsBox, 1, wxEXPAND | wxRIGHT, 8);

            auto* buttons = new wxBoxSizer(wxVERTICAL);
            auto* selectAllButton = new wxButton(panel, wxID_ANY, "Select All");
            auto* deselectAllButton = new wxButton(panel, wxID_ANY, "Deselect All");
            auto* addButton = new wxButton(panel, wxID_ANY, "Add to Queue >");
            auto* removeButton = new wxButton(panel, wxID_ANY, "Remove from Queue <");
            auto* moveUpButton = new wxButton(panel, wxID_ANY, "Move Up");
            auto* moveDownButton = new wxButton(panel, wxID_ANY, "Move Down");
            moveUpButton->SetToolTip("Moves the selected queued missions one place earlier.");
            moveDownButton->SetToolTip("Moves the selected queued missions one place later.");
            selectAllButton->SetToolTip("Selects every mission in the list you last clicked.");
            deselectAllButton->SetToolTip("Clears the selection in the list you last clicked.");
            buttons->AddStretchSpacer();
            for (wxButton* button :
                {selectAllButton, deselectAllButton, addButton, removeButton, moveUpButton, moveDownButton}) {
                buttons->Add(button, 0, wxEXPAND | wxBOTTOM, 6);
            }
            buttons->AddStretchSpacer();
            middle->Add(buttons, 0, wxEXPAND | wxRIGHT, 8);

            auto* queueBox = new wxStaticBoxSizer(wxVERTICAL, panel, "Queue");
            queueList = new wxListBox(queueBox->GetStaticBox(), wxID_ANY, wxDefaultPosition, wxSize(-1, 260), 0,
                nullptr, wxLB_EXTENDED | wxLB_NEEDED_SB | wxLB_HSCROLL);
            queueBox->Add(queueList, 1, wxEXPAND | wxALL, 4);
            middle->Add(queueBox, 1, wxEXPAND);
            root->Add(middle, 1, wxEXPAND | wxALL, 10);

            // Bottom: start and pause, progress, status, log level and log.
            auto* controls = new wxBoxSizer(wxHORIZONTAL);
            const wxColour iconColour = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);
            startButton = new wxButton(panel, wxID_ANY, "Start", wxDefaultPosition, wxSize(-1, 48));
            startButton->SetBitmap(makeIcon(true, 28, wxColour(6, 150, 37)));
            startButton->SetFont(startButton->GetFont().Bold().Scaled(1.4f));
            pauseButton = new wxButton(panel, wxID_ANY, "Pause", wxDefaultPosition, wxSize(-1, 48));
            pauseButton->SetBitmap(makeIcon(false, 22, iconColour));
            pauseButton->SetToolTip("Stops after the mission in progress; Start continues the queue.");
            controls->Add(startButton, 3, wxEXPAND | wxRIGHT, 8);
            controls->Add(pauseButton, 1, wxEXPAND);
            root->Add(controls, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);

            progressBar = new PercentBar(panel);
            root->Add(progressBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);
            statusText =
                new wxTextCtrl(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_READONLY | wxTE_CENTRE);
            root->Add(statusText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

            const wxString levels[] = {"Basic", "Full", "Debug"};
            logLevelChoice = new wxRadioBox(
                panel, wxID_ANY, "Log level", wxDefaultPosition, wxDefaultSize, 3, levels, 1, wxRA_SPECIFY_ROWS);
            logLevelChoice->SetItemToolTip(0, "The operations for each mission and their results.");
            logLevelChoice->SetItemToolTip(1, "Everything NavKit normally logs.");
            logLevelChoice->SetItemToolTip(2, "Everything NavKit logs with debug logging enabled.");
            root->Add(logLevelChoice, 0, wxLEFT | wxRIGHT | wxTOP, 10);
            logText = new wxTextCtrl(panel, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 220),
                wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxHSCROLL);
            logText->SetFont(wxFont(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL));
            root->Add(logText, 1, wxEXPAND | wxALL, 10);
            panel->SetSizer(root);
            SetMinSize(wxSize(760, 800));

            selectAllButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { selectAll(true); });
            deselectAllButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { selectAll(false); });
            addButton->Bind(wxEVT_BUTTON, &BulkGenerationFrame::onAddToQueue, this);
            removeButton->Bind(wxEVT_BUTTON, &BulkGenerationFrame::onRemoveFromQueue, this);
            moveUpButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { moveQueueSelection(true); });
            moveDownButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { moveQueueSelection(false); });
            startButton->Bind(wxEVT_BUTTON, &BulkGenerationFrame::onStart, this);
            pauseButton->Bind(wxEVT_BUTTON, &BulkGenerationFrame::onPause, this);
            missionList->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
                lastFocusedList = missionList;
                event.Skip();
            });
            queueList->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
                lastFocusedList = queueList;
                event.Skip();
            });
            missionList->Bind(wxEVT_LISTBOX_DCLICK, &BulkGenerationFrame::onAddToQueue, this);
            missionList->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& event) {
                if (event.GetKeyCode() == WXK_DELETE) {
                    removeSelectedNewMissions();
                    return;
                }
                event.Skip();
            });
            queueList->Bind(wxEVT_LISTBOX_DCLICK, &BulkGenerationFrame::onRemoveFromQueue, this);
            logLevelChoice->Bind(wxEVT_RADIOBOX, [this](wxCommandEvent&) {
                logLevel = logLevelChoice->GetSelection();
                saveSettings();
            });
            for (wxCheckBox* check : {navpCheck, airgCheck, crmdCheck, gfxfCheck, scdaCheck, voxlCheck, brickCheck,
                     keepSceneFilesCheck, saveProjectsCheck}) {
                check->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { saveSettings(); });
            }
        }

        void buildMenuBar() {
            SetMenuBar(BulkToolMenu::create());

            Bind(wxEVT_MENU, [this](wxCommandEvent&) { helpViewer.displayContents(); }, BulkToolMenu::ID_HELP_CONTENTS);
            Bind(wxEVT_MENU, [this](wxCommandEvent&) { showAbout(); }, BulkToolMenu::ID_ABOUT);
            Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
            Bind(wxEVT_MENU, [this](wxCommandEvent&) { openNavKitSettings(); }, BulkToolMenu::ID_NAVKIT_SETTINGS);
            Bind(wxEVT_MENU, [this](wxCommandEvent&) { openBulkToolSettings(); }, BulkToolMenu::ID_BULK_TOOL_SETTINGS);
            Bind(wxEVT_MENU, [this](wxCommandEvent&) { openFillMods(); }, BulkToolMenu::ID_FILL_MODS);
            Bind(
                wxEVT_MENU, [this](wxCommandEvent&) { Menu::openSiblingApplication("NavKit.exe", this); },
                BulkToolMenu::ID_OPEN_NAVKIT);
        }

        void showAbout() {
            wxMessageBox(wxString::Format("NavKit Bulk Generation Tool\nVersion %s.%s.%s", NavKit_VERSION_MAJOR,
                             NavKit_VERSION_MINOR, NavKit_VERSION_PATCH),
                "About NavKit Bulk Generation Tool", wxOK | wxICON_INFORMATION, this);
        }

        /// Opens NavKit's settings dialog. It shares NavKit's settings object, which a scan or run points at its work
        /// folder, so it is refreshed from NavKit.ini first and the tool waits until the dialog is closed.
        void openNavKitSettings() {
            if (scanning || running) {
                return;
            }
            PersistedSettings& settings = PersistedSettings::getInstance();
            settings.load(false);
            NavKitSettings& navKit = NavKitSettings::getInstance();
            navKit.outputFolder = settings.getValue("NavKit", "output", navKit.outputFolder);
            navKit.showNavKitSettingsDialog(this);
            wxDialog* dialog = NavKitSettings::hSettingsDialog;
            if (dialog == nullptr) {
                return;
            }
            Disable();
            dialog->Bind(wxEVT_DESTROY, [this, dialog](wxWindowDestroyEvent& event) {
                event.Skip();
                if (event.GetEventObject() == dialog) {
                    CallAfter([this] { onNavKitSettingsClosed(); });
                }
            });
        }

        void onNavKitSettingsClosed() {
            Enable();
            Raise();
            const PersistedSettings& settings = PersistedSettings::getInstance();
            const std::filesystem::path newHitman = std::filesystem::u8path(settings.getValue("NavKit", "hitman", ""));
            const bool hitmanChanged = newHitman != hitmanDirectory;
            hitmanDirectory = newHitman;
            blenderExecutable =
                std::filesystem::u8path(FileUtil::resolveBlenderExecutable(settings.getValue("NavKit", "blender", "")));
            if (hitmanChanged) {
                std::lock_guard lock(queueMutex);
                queue.clear();
            }
            if (hitmanChanged || missions.empty()) {
                refreshQueueList();
                loadMissionsOrScan();
            }
        }

        /// The output directories, which are saved when the dialog is closed with OK.
        void openBulkToolSettings() {
            if (scanning || running || !loaded) {
                return;
            }
            wxDialog dialog(this, wxID_ANY, "Bulk Tool Settings", wxDefaultPosition, wxSize(760, -1),
                wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
            auto* grid = new wxFlexGridSizer(3, 8, 8);
            grid->AddGrowableCol(1, 1);
            const auto addDirectoryRow = [&](const char* label, const char* tooltip, const char* browseTitle,
                                             const wxString& path) {
                grid->Add(new wxStaticText(&dialog, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
                auto* box = new wxTextCtrl(&dialog, wxID_ANY, path);
                box->SetToolTip(tooltip);
                grid->Add(box, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
                auto* browse = new wxButton(&dialog, wxID_ANY, "Browse...");
                grid->Add(browse, 0, wxALIGN_CENTER_VERTICAL);
                browse->Bind(wxEVT_BUTTON, [&dialog, box, browseTitle](wxCommandEvent&) {
                    wxDirDialog chooser(
                        &dialog, browseTitle, box->GetValue(), wxDD_DEFAULT_STYLE | wxDD_NEW_DIR_BUTTON);
                    if (chooser.ShowModal() == wxID_OK) {
                        box->ChangeValue(chooser.GetPath());
                        showPathStart(box);
                    }
                });
                box->Bind(wxEVT_KILL_FOCUS, [box](wxFocusEvent& event) {
                    showPathStart(box);
                    event.Skip();
                });
                box->Bind(wxEVT_SIZE, [box](wxSizeEvent& event) {
                    showPathStart(box);
                    event.Skip();
                });
                return box;
            };
            wxTextCtrl* gameBox = addDirectoryRow("Game files output directory",
                "Files are written as <directory>\\<chunk>\\<mission>\\<hash>.<type>. When this is a Simple Mod "
                "Framework mod's content folder, the mod is deployed and checked once the queue is finished.",
                "Choose the game files output directory", outputDirectory);
            wxTextCtrl* sourceBox = addDirectoryRow("Source files directory",
                "With Keep .nav.json, .glb, .gfx and .blend source files ticked, each mission's files are saved "
                "to <directory>\\<mission>. It cannot be inside the game files output directory.",
                "Choose the source files directory", sourceDirectory);
            grid->AddSpacer(0);
            auto* smfV3Check = new wxCheckBox(&dialog, wxID_ANY, "Deploy with SMF v3");
            smfV3Check->SetToolTip("Writes the files for a Simple Mod Framework v3 mod, whose chunk folders have the "
                                   "partitions' names (super, sheep), and deploys and checks it with SMF v3. "
                                   "Untick it for a mod of SMF v2.");
            smfV3Check->SetValue(useSmfV3);
            grid->Add(smfV3Check, 1, wxEXPAND);
            grid->AddSpacer(0);
            wxTextCtrl* smfV3Box = addDirectoryRow("SMF v3 folder",
                "The folder with Simple Mod Framework v3's \"Simple Mod Framework.exe\". The game files output "
                "directory must be a content folder of a mod in its Mods folder.",
                "Choose the SMF v3 folder", smfV3Directory);
            const auto enableSmfV3 = [smfV3Check, smfV3Box] { smfV3Box->Enable(smfV3Check->GetValue()); };
            smfV3Check->Bind(wxEVT_CHECKBOX, [enableSmfV3](wxCommandEvent&) { enableSmfV3(); });
            enableSmfV3();
            auto* layout = new wxBoxSizer(wxVERTICAL);
            layout->Add(grid, 0, wxEXPAND | wxALL, 12);
            layout->Add(dialog.CreateButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
            dialog.SetSizerAndFit(layout);
            // Wide enough for long paths, as far as the screen allows.
            const int displayIndex = wxDisplay::GetFromWindow(this);
            const int screenWidth =
                wxDisplay(displayIndex == wxNOT_FOUND ? 0u : static_cast<unsigned>(displayIndex)).GetClientArea().width;
            dialog.SetSize(wxSize(std::min(FromDIP(1400), screenWidth - FromDIP(40)), dialog.GetSize().y));
            dialog.SetMinSize(wxSize(520, dialog.GetSize().y));
            dialog.CentreOnParent();
            // Otherwise the first box starts with the focus, which selects its path and scrolls to the end.
            if (wxWindow* ok = dialog.FindWindow(wxID_OK)) {
                ok->SetFocus();
            }
            if (dialog.ShowModal() != wxID_OK) {
                return;
            }
            outputDirectory = gameBox->GetValue();
            sourceDirectory = sourceBox->GetValue();
            useSmfV3 = smfV3Check->GetValue();
            smfV3Directory = smfV3Box->GetValue();
            saveSettings();
        }

        // ------------------------------------------------------------------------------------------------- settings

        /// The tool keeps its settings in its own file: NavKit and this tool can be open together, and each rewrites
        /// all of NavKit.ini from its memory when it saves.
        static std::filesystem::path toolSettingsPath() {
            return std::filesystem::path(wxStandardPaths::Get().GetExecutablePath().ToStdWstring()).parent_path() /
                "NavKitBulkGeneration.ini";
        }

        void loadToolSettings(const PersistedSettings& shared) {
            toolSettings.SetUnicode();
            const std::filesystem::path path = toolSettingsPath();
            if (std::filesystem::exists(path)) {
                toolSettings.LoadFile(path.c_str());
                return;
            }
            // Earlier versions kept these in NavKit.ini.
            for (const char* key : {"outputDirectory", "navp", "airg", "crmd", "keepSceneFiles", "logLevel"}) {
                if (const std::string value = shared.getValue(settingsSection, key, ""); !value.empty()) {
                    toolSettings.SetValue(settingsSection, key, value.c_str());
                }
            }
        }

        void loadSettings() {
            PersistedSettings& settings = PersistedSettings::getInstance();
            // NavKit's own RPKG scan is not needed: a run scans the RPKGs it uses.
            settings.load(false);
            loadToolSettings(settings);
            hitmanDirectory = std::filesystem::u8path(settings.getValue("NavKit", "hitman", ""));
            blenderExecutable =
                std::filesystem::u8path(FileUtil::resolveBlenderExecutable(settings.getValue("NavKit", "blender", "")));
            std::string output = toolSettings.GetValue(settingsSection, "outputDirectory", "");
            const std::filesystem::path installedSmfV3 = NavKitSettings::findSmfV3Directory(hitmanDirectory);
            if (output.empty() && !hitmanDirectory.empty() && installedSmfV3.empty()) {
                if (const std::filesystem::path demoMod =
                        hitmanDirectory / "Simple Mod Framework" / "Mods" / "NavKitDemoMod" / "content";
                    std::filesystem::is_directory(demoMod)) {
                    output = utf8(demoMod);
                }
            }
            outputDirectory = wxString::FromUTF8(output);
            std::string source = toolSettings.GetValue(settingsSection, "sourceDirectory", "");
            if (source.empty() && !output.empty()) {
                source = utf8(NavKit::Bulk::defaultSourceDirectory(std::filesystem::u8path(output)));
            }
            sourceDirectory = wxString::FromUTF8(source);
            // SMF v3 unless the output directory is of a mod of SMF v2, or v2 was chosen before.
            const bool smfV2Mod =
                !output.empty() && NavKit::Bulk::smfDirectoryForContent(std::filesystem::u8path(output)).has_value();
            useSmfV3 = std::string(toolSettings.GetValue(settingsSection, "smfV3",
                           !installedSmfV3.empty() && !smfV2Mod ? "true" : "false")) == "true";
            std::string smfV3 = toolSettings.GetValue(settingsSection, "smfV3Directory", "");
            if (smfV3.empty()) {
                smfV3 = utf8(installedSmfV3);
            }
            smfV3Directory = wxString::FromUTF8(smfV3);
            const auto flag = [this](const char* key) {
                return std::string(toolSettings.GetValue(settingsSection, key, "true")) == "true";
            };
            navpCheck->SetValue(flag("navp"));
            airgCheck->SetValue(flag("airg"));
            crmdCheck->SetValue(flag("crmd"));
            gfxfCheck->SetValue(flag("gfxf"));
            scdaCheck->SetValue(std::string(toolSettings.GetValue(settingsSection, "scda", "false")) == "true");
            voxlCheck->SetValue(flag("voxl"));
            brickCheck->SetValue(std::string(toolSettings.GetValue(settingsSection, "brick", "false")) == "true");
            keepSceneFilesCheck->SetValue(
                std::string(toolSettings.GetValue(settingsSection, "keepSceneFiles", "false")) == "true");
            saveProjectsCheck->SetValue(
                std::string(toolSettings.GetValue(settingsSection, "saveProjects", "false")) == "true");
            newMissionScenes = NavKit::Bulk::splitScenePaths(toolSettings.GetValue(settingsSection, "newMissions", ""));
            const int level = std::clamp(std::atoi(toolSettings.GetValue(settingsSection, "logLevel", "0")), 0, 2);
            logLevelChoice->SetSelection(level);
            logLevel = level;
        }

        void saveSettings() {
            // Saving before the settings are loaded would replace them with the empty controls.
            if (!loaded) {
                return;
            }
            const auto setValue = [this](const char* key, const std::string& value) {
                toolSettings.SetValue(settingsSection, key, value.c_str());
            };
            setValue("outputDirectory", outputDirectory.utf8_string());
            setValue("sourceDirectory", sourceDirectory.utf8_string());
            setValue("smfV3", useSmfV3 ? "true" : "false");
            setValue("smfV3Directory", smfV3Directory.utf8_string());
            setValue("navp", navpCheck->GetValue() ? "true" : "false");
            setValue("airg", airgCheck->GetValue() ? "true" : "false");
            setValue("crmd", crmdCheck->GetValue() ? "true" : "false");
            setValue("gfxf", gfxfCheck->GetValue() ? "true" : "false");
            setValue("scda", scdaCheck->GetValue() ? "true" : "false");
            setValue("voxl", voxlCheck->GetValue() ? "true" : "false");
            setValue("brick", brickCheck->GetValue() ? "true" : "false");
            setValue("keepSceneFiles", keepSceneFilesCheck->GetValue() ? "true" : "false");
            setValue("saveProjects", saveProjectsCheck->GetValue() ? "true" : "false");
            setValue("logLevel", std::to_string(logLevelChoice->GetSelection()));
            setValue("newMissions", NavKit::Bulk::joinScenePaths(newMissionScenes));
            if (toolSettings.SaveFile(toolSettingsPath().c_str()) < 0) {
                Logger::log(NK_ERROR, "Could not save %s.", toolSettingsPath().string().c_str());
            }
        }

        // ------------------------------------------------------------------------------------------------- UI updates

        /// Adds a timestamped line to the log; may be called from any thread.
        static std::string logLine(const LogLevel level, const std::string& message) {
            const std::string prefix = level == LogLevel::Error ? "[error] "
                : level == LogLevel::Warning                    ? "[warning] "
                                                                : "";
            return "[" + timestamp() + "] " + prefix + message + "\n";
        }

        /// The log is also written to NavKitBulkGeneration.log beside the tool, from the start each time it opens.
        void openLogFile() {
            const std::filesystem::path path = toolSettingsPath().parent_path() / "NavKitBulkGeneration.log";
            logFile.open(path, std::ios::out | std::ios::trunc);
            if (!logFile) {
                appendLog(LogLevel::Warning, "Could not open the log file " + path.string() + ".");
            }
        }

        void writeLogFile(const std::string& line) {
            std::lock_guard lock(logFileMutex);
            if (logFile.is_open()) {
                logFile << line << std::flush;
            }
        }

        void appendLog(const LogLevel level, const std::string& message) {
            const std::string text = logLine(level, message);
            writeLogFile(text);
            const wxString line = wxString::FromUTF8(text);
            CallAfter([this, line, level] {
                const long end = logText->GetLastPosition();
                logText->AppendText(line);
                if (level == LogLevel::Error || level == LogLevel::Warning) {
                    logText->SetStyle(end, logText->GetLastPosition(),
                        wxTextAttr(level == LogLevel::Error ? *wxRED : wxColour(190, 120, 0)));
                }
            });
        }

        /// Logs @p message as an operation, shown at every log level; may be called from any thread.
        void logOperation(const std::string& message) {
            appendLog(LogLevel::Info, message);
        }

        void setStatus(const std::string& message) {
            const wxString text = wxString::FromUTF8(message);
            CallAfter([this, text] { statusText->ChangeValue(text); });
        }

        void setProgress(const double fraction) {
            CallAfter([this, fraction] { progressBar->setFraction(fraction); });
        }

        void updateButtons() {
            const bool busy = scanning || running || !loaded || closing;
            startButton->Enable(!busy);
            scanButton->Enable(!busy);
            addNewMissionButton->Enable(!scanning && loaded && !closing);
            pauseButton->Enable(running && !filling && !pauseRequested && !closing);
            GetMenuBar()->Enable(BulkToolMenu::ID_NAVKIT_SETTINGS, !busy);
            GetMenuBar()->Enable(BulkToolMenu::ID_BULK_TOOL_SETTINGS, !busy);
            GetMenuBar()->Enable(BulkToolMenu::ID_FILL_MODS, !busy);
        }

        void refreshQueueList() {
            std::vector<wxString> names;
            {
                std::lock_guard lock(queueMutex);
                for (const Mission& mission : queue) {
                    names.push_back(wxString::FromUTF8(mission.scene));
                }
            }
            queueList->Freeze();
            queueList->Clear();
            for (const wxString& name : names) {
                queueList->Append(name);
            }
            queueList->Thaw();
        }

        // ------------------------------------------------------------------------------------------------- events

        void selectAll(const bool select) {
            wxListBox* list = lastFocusedList != nullptr ? lastFocusedList : missionList;
            for (unsigned int index = 0; index < list->GetCount(); ++index) {
                if (select) {
                    list->SetSelection(static_cast<int>(index));
                } else {
                    list->Deselect(static_cast<int>(index));
                }
            }
        }

        void onAddToQueue(wxCommandEvent&) {
            wxArrayInt selections;
            missionList->GetSelections(selections);
            std::vector<Mission> selected;
            for (const int index : selections) {
                selected.push_back(missions[static_cast<size_t>(index)]);
            }
            addToQueue(selected);
        }

        /// Appends @p toAdd to the queue in order, skipping missions already queued.
        void addToQueue(const std::vector<Mission>& toAdd) {
            size_t added = 0;
            {
                std::lock_guard lock(queueMutex);
                added = NavKit::Bulk::appendToQueue(queue, toAdd);
            }
            refreshQueueList();
            if (added > 0) {
                logOperation("Added " + std::to_string(added) + " missions to the queue.");
            }
        }

        bool isNewMission(const std::string& scene) const {
            return std::ranges::find(newMissionScenes, NavKit::Bulk::toLower(scene)) != newMissionScenes.end() &&
                std::ranges::none_of(scannedMissions, [&scene](const Mission& mission) {
                    return NavKit::Bulk::toLower(mission.scene) == NavKit::Bulk::toLower(scene);
                });
        }

        /// Lists a mission the scan does not find, such as one a mod adds, by the scene path the user types.
        void onAddNewMission() {
            wxTextEntryDialog dialog(this,
                "The scene of the new mission, such as assembly:/_pro/scenes/missions/mymod/scene_mymission.entity.\n\n"
                "Deploy the mod that adds it first, so its scene is in the game's RPKG files. If the scene references "
                "no NAVP or AIRG, NavKit makes new ones named after the scene and logs which properties to set to "
                "them.",
                "Add New Mission");
            while (dialog.ShowModal() == wxID_OK) {
                const std::optional<std::string> scene =
                    NavKit::Bulk::scenePathFromInput(dialog.GetValue().utf8_string());
                if (!scene) {
                    wxMessageBox("That is not a scene path. Give the scene's IOI path, starting with assembly:/.",
                        "Add New Mission", wxOK | wxICON_WARNING, this);
                    continue;
                }
                addNewMissions({*scene}, true);
                return;
            }
        }

        /// Lists @p scenes as new missions, keeping them in the settings, and selects them; with @p log, says so.
        void addNewMissions(const std::vector<std::string>& scenes, const bool log) {
            for (const std::string& scene : scenes) {
                if (listedScenes.contains(scene)) {
                    if (log) {
                        logOperation(scene + " is already listed.");
                    }
                } else {
                    newMissionScenes.push_back(scene);
                    if (log) {
                        logOperation("Added the new mission " + scene + ".");
                    }
                }
            }
            saveSettings();
            showMissions(scannedMissions);
            missionList->DeselectAll();
            for (unsigned index = 0; index < missions.size(); ++index) {
                if (std::ranges::find(scenes, NavKit::Bulk::toLower(missions[index].scene)) != scenes.end()) {
                    missionList->SetSelection(static_cast<int>(index));
                    missionList->EnsureVisible(static_cast<int>(index));
                }
            }
        }

        /// Takes the selected missions that were added with Add New Mission off the list.
        void removeSelectedNewMissions() {
            wxArrayInt selections;
            missionList->GetSelections(selections);
            std::set<std::string> removed;
            for (const int index : selections) {
                if (const std::string& scene = missions[static_cast<size_t>(index)].scene; isNewMission(scene)) {
                    removed.insert(NavKit::Bulk::toLower(scene));
                }
            }
            if (removed.empty()) {
                return;
            }
            std::erase_if(newMissionScenes, [&removed](const std::string& scene) { return removed.contains(scene); });
            saveSettings();
            showMissions(scannedMissions);
            logOperation("Removed " + std::to_string(removed.size()) + " new missions from the Mission Selector.");
        }

        void onRemoveFromQueue(wxCommandEvent&) {
            wxArrayInt selections;
            queueList->GetSelections(selections);
            std::set<std::string> removedScenes;
            {
                std::lock_guard lock(queueMutex);
                for (const int index : selections) {
                    if (static_cast<size_t>(index) < queue.size()) {
                        removedScenes.insert(queue[static_cast<size_t>(index)].scene);
                    }
                }
                std::erase_if(
                    queue, [&removedScenes](const Mission& mission) { return removedScenes.contains(mission.scene); });
            }
            refreshQueueList();
        }

        /// Moves the selected queued missions one place earlier (@p up) or later, keeping them selected. A selected
        /// mission already at the end it moves towards stays there, and the others stop behind it.
        void moveQueueSelection(bool up) {
            wxArrayInt selections;
            queueList->GetSelections(selections);
            std::set<std::string> selectedScenes;
            for (const int index : selections) {
                selectedScenes.insert(queueList->GetString(static_cast<unsigned>(index)).utf8_string());
            }
            if (selectedScenes.empty()) {
                return;
            }
            {
                std::lock_guard lock(queueMutex);
                NavKit::Bulk::moveQueued(queue, selectedScenes, up);
            }
            refreshQueueList();
            for (unsigned index = 0; index < queueList->GetCount(); ++index) {
                if (selectedScenes.contains(queueList->GetString(index).utf8_string())) {
                    queueList->SetSelection(static_cast<int>(index));
                }
            }
            queueList->SetFocus();
        }

        void onStart(wxCommandEvent&) {
            const std::filesystem::path output = std::filesystem::u8path(outputDirectory.utf8_string());
            const bool saveProjects = saveProjectsCheck->GetValue();
            // A project opens the kept scene and geometry.
            const bool keepSourceFiles = keepSceneFilesCheck->GetValue() || saveProjects;
            // The brick is written with the source files too.
            const bool usesSourceDirectory = keepSourceFiles || brickCheck->GetValue();
            std::filesystem::path source = std::filesystem::u8path(sourceDirectory.utf8_string());
            if (usesSourceDirectory && source.empty() && !output.empty()) {
                source = NavKit::Bulk::defaultSourceDirectory(output);
                sourceDirectory = wxString::FromUTF8(utf8(source));
            }
            std::string problem;
            if (output.empty()) {
                problem = "Choose a game files output directory in Settings > Bulk Tool Settings.";
            } else if (usesSourceDirectory && NavKit::Bulk::isInsideDirectory(source, output)) {
                problem = "In Settings > Bulk Tool Settings, choose a source files directory outside the game files "
                          "output directory.";
            } else if (!navpCheck->GetValue() && !airgCheck->GetValue() && !crmdCheck->GetValue() &&
                !gfxfCheck->GetValue() && !scdaCheck->GetValue() && !voxlCheck->GetValue() && !brickCheck->GetValue()) {
                problem = "Select at least one file type.";
            } else if (queueList->GetCount() == 0) {
                problem = "Add missions to the queue.";
            } else if (!std::filesystem::is_directory(hitmanDirectory / "Retail")) {
                problem = "Set the Hitman folder in Settings > NavKit Settings first.";
            } else if (!std::filesystem::is_regular_file(blenderExecutable)) {
                problem = "Set the Blender executable in Settings > NavKit Settings first.";
            }
            const std::filesystem::path smfV3 = std::filesystem::u8path(smfV3Directory.utf8_string());
            std::vector<std::string> partitionNames;
            if (problem.empty() && useSmfV3) {
                try {
                    problem = NavKit::Bulk::smfV3Problem(smfV3, output);
                    if (problem.empty()) {
                        partitionNames = NavKit::Bulk::readPartitionNames(hitmanDirectory);
                    } else {
                        problem += " See Settings > Bulk Tool Settings.";
                    }
                } catch (const std::exception& smfV3Error) {
                    problem = std::string("SMF v3: ") + smfV3Error.what();
                }
            }
            if (!problem.empty()) {
                wxMessageBox(problem, toolTitle, wxOK | wxICON_INFORMATION, this);
                return;
            }
            std::error_code error;
            std::filesystem::create_directories(output, error);
            if (!error && usesSourceDirectory) {
                std::filesystem::create_directories(source, error);
            }
            if (error) {
                wxMessageBox("Could not create the output directories: " + error.message(), toolTitle,
                    wxOK | wxICON_ERROR, this);
                return;
            }
            saveSettings();

            options.hitmanDirectory = hitmanDirectory;
            options.blenderExecutable = blenderExecutable;
            options.contentDirectory = output;
            options.types = {navpCheck->GetValue(), airgCheck->GetValue(), crmdCheck->GetValue(), gfxfCheck->GetValue(),
                scdaCheck->GetValue(), voxlCheck->GetValue(), brickCheck->GetValue()};
            options.keepSceneFiles = keepSourceFiles;
            options.saveProjects = saveProjects;
            options.sourceDirectory = source;
            options.smfV3Directory = useSmfV3 ? smfV3 : std::filesystem::path();
            options.partitionNames = std::move(partitionNames);
            if (workRoot.empty()) {
                const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
                workRoot = std::filesystem::path(wxStandardPaths::Get().GetTempDir().ToStdWstring()) /
                    "NavKitBulkGeneration" / ("run-" + std::to_string(stamp));
            }
            if (worker.joinable()) {
                worker.join();
            }
            running = true;
            pauseRequested = false;
            updateButtons();
            worker = std::thread([this] { runQueue(); });
        }

        void onPause(wxCommandEvent&) {
            pauseRequested = true;
            updateButtons();
            logOperation("Pausing after the current mission.");
            setStatus(currentMissionName.empty() ? "Pausing..." : "Pausing after " + currentMissionName + "...");
        }

        void onClose(wxCloseEvent& event) {
            if (running || scanning) {
                if (!event.CanVeto()) {
                    // Windows is ending the session and will not wait: stop what can be stopped at once.
                    NavKit::LivePipeline::cancel();
                    stopChildProcesses();
                    closeTimer.Stop();
                    if (worker.joinable()) {
                        worker.detach();
                    }
                    saveSettings();
                    Destroy();
                    return;
                }
                event.Veto();
                if (closing) {
                    return;
                }
                const wxString message = scanning
                    ? "The mission scan is still running.\n\nClose the tool anyway? The scan stops and its results "
                      "are not saved."
                    : filling
                    ? "A mod is being filled in.\n\nClose the tool anyway? The tool's processes are stopped, and the "
                      "mod keeps the files it has so far. Fill it in again to finish it."
                    : deploying
                    ? "Simple Mod Framework is deploying the mod.\n\nClose the tool anyway? The deployment is "
                      "stopped part way, so the game may be left with a partly deployed mod until you deploy again."
                    : "A mission is being generated.\n\nClose the tool anyway? HITMAN is closed, Blender and the "
                      "tool's other processes are stopped, and the files of the mission in progress are discarded. "
                      "Missions already finished keep their files, but the mod is not deployed.";
                if (wxMessageBox(message, toolTitle, wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES) {
                    return;
                }
                // The work may have finished while the question was open.
                if (!running && !scanning) {
                    saveSettings();
                    Destroy();
                    return;
                }
                beginClosing();
                return;
            }
            saveSettings();
            Destroy();
        }

        /// Stops the work in progress; the window closes once the worker has finished cleaning up.
        void beginClosing() {
            closing = true;
            pauseRequested = true;
            NavKit::LivePipeline::cancel();
            updateButtons();
            statusText->ChangeValue("Closing: stopping the work in progress...");
            logOperation("Closing: stopping the work in progress, closing HITMAN and stopping the tool's processes.");
            stopChildProcesses();
            // A step that was starting a process when the cancel came may still start it.
            closeTimer.Start(500);
        }

        /// Called on the UI thread once the worker has stopped after beginClosing.
        void finishClosing() {
            closeTimer.Stop();
            stopChildProcesses();
            if (worker.joinable()) {
                worker.join();
            }
            saveSettings();
            Destroy();
        }

        static void stopChildProcesses() {
#ifdef _WIN32
            NavKit::LivePipeline::terminateChildProcesses();
#endif
        }

        // ------------------------------------------------------------------------------------------------- scan

        void startScan() {
            if (worker.joinable()) {
                worker.join();
            }
            if (!std::filesystem::is_directory(hitmanDirectory / "Retail")) {
                setStatus("Set the Hitman folder in Settings > NavKit Settings.");
                logOperation("No Hitman folder is set in NavKit's settings.");
                return;
            }
            scanning = true;
            updateButtons();
            setStatus("Scanning the RPKG files for missions...");
            logOperation("Scanning the RPKG files in " + utf8(hitmanDirectory) + " for missions.");
            worker = std::thread([this] {
                std::vector<NavKit::Bulk::DiscoveredMission> found;
                std::string error;
                try {
                    // Loading the settings starts NavKit's own RPKG scan, which must not overlap this one.
                    Rpkg::backgroundWorker.reset();
                    const std::filesystem::path scanDirectory =
                        std::filesystem::path(wxStandardPaths::Get().GetTempDir().ToStdWstring()) /
                        "NavKitBulkGeneration";
                    NavKit::LivePipeline::initRpkg(hitmanDirectory, blenderExecutable, scanDirectory);
                    found = NavKit::Bulk::discoverMissions(nullptr, [this](const size_t done, const size_t total) {
                        setProgress(total == 0 ? 0.0 : static_cast<double>(done) / static_cast<double>(total));
                    });
                } catch (const std::exception& exception) {
                    error = exception.what();
                }
                CallAfter([this, found = std::move(found), error] {
                    scanning = false;
                    if (closing) {
                        finishClosing();
                        return;
                    }
                    if (worker.joinable()) {
                        worker.join();
                    }
                    progressBar->setFraction(0.0);
                    if (error.empty()) {
                        std::vector<Mission> scanned;
                        for (const auto& discovered : found) {
                            scanned.push_back(discovered.mission);
                        }
                        showMissions(std::move(scanned));
                        saveMissionScan();
                        statusText->ChangeValue(wxString::Format("Found %zu missions. Add missions to the queue, then "
                                                                 "press Start.",
                            missions.size()));
                        logOperation("Found " + std::to_string(missions.size()) + " missions with a NAVP or AIRG.");
                    } else {
                        // A failed rescan keeps the missions already listed.
                        statusText->ChangeValue("The mission scan failed.");
                        appendLog(LogLevel::Error, "The mission scan failed: " + error);
                    }
                    updateButtons();
                    if (error.empty()) {
                        applyAutomation();
                    }
                });
            });
        }

        /// Lists @p found in the Mission Selector by scene IOI path, sorted by that path.
        void showMissions(std::vector<Mission> found) {
            NavKit::Bulk::sortMissionsByScene(found);
            scannedMissions = found;
            // With the new missions added by hand, which no scan finds.
            missions = NavKit::Bulk::withNewMissions(std::move(found), newMissionScenes);
            listedScenes.clear();
            for (const Mission& mission : missions) {
                listedScenes.insert(NavKit::Bulk::toLower(mission.scene));
            }
            missionList->Freeze();
            missionList->Clear();
            for (const Mission& mission : missions) {
                missionList->Append(
                    wxString::FromUTF8(mission.scene + (isNewMission(mission.scene) ? "  (new mission)" : "")));
            }
            missionList->Thaw();
            fitListsToPaths();
        }

        /// Widens the Mission Selector and the Queue, and the window with them, so the longest scene path fits
        /// without a horizontal scrollbar, as far as the screen allows.
        void fitListsToPaths() {
            int textWidth = 0;
            for (const Mission& mission : missions) {
                textWidth = std::max(textWidth, missionList->GetTextExtent(wxString::FromUTF8(mission.scene)).x);
            }
            const int listWidth = textWidth + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, missionList) + FromDIP(12);
            missionList->SetMinSize(wxSize(listWidth, missionList->GetMinSize().y));
            queueList->SetMinSize(wxSize(listWidth, queueList->GetMinSize().y));
            wxWindow* panel = missionList->GetParent()->GetParent();
            const wxSize needed = ClientToWindowSize(panel->GetSizer()->GetMinSize());
            const int displayIndex = wxDisplay::GetFromWindow(this);
            const wxRect screen =
                wxDisplay(displayIndex == wxNOT_FOUND ? 0u : static_cast<unsigned>(displayIndex)).GetClientArea();
            const int width = std::min(std::max(needed.x, FromDIP(760)), screen.width);
            SetMinSize(wxSize(width, GetMinSize().y));
            if (GetSize().x < width) {
                wxRect frame = GetRect();
                frame.width = width;
                frame.x = std::max(screen.x, std::min(frame.x, screen.GetRight() - width + 1));
                SetSize(frame);
            }
            panel->Layout();
        }

        /// The last scan's missions, kept beside the tool's settings as JSON: the format version, the Hitman folder
        /// that was scanned, when, and each mission's scene IOI path.
        static std::filesystem::path missionScanPath() {
            return toolSettingsPath().parent_path() / "NavKitBulkGenerationMissions.json";
        }

        void saveMissionScan() {
            const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
            std::ostringstream scanned;
            scanned << std::put_time(&local, "%Y-%m-%d %H:%M");
            NavKit::Bulk::MissionScan scan{utf8(hitmanDirectory), scanned.str(), {}};
            for (const Mission& mission : scannedMissions) {
                scan.scenes.push_back(mission.scene);
            }
            std::ofstream file(missionScanPath(), std::ios::binary | std::ios::trunc);
            file << NavKit::Bulk::writeMissionScanJson(scan);
            if (!file) {
                appendLog(LogLevel::Warning, "Could not save the mission list to " + utf8(missionScanPath()) + ".");
                return;
            }
            // The text file earlier versions of the tool saved.
            std::error_code ignored;
            std::filesystem::remove(missionScanPath().parent_path() / "NavKitBulkGenerationMissions.txt", ignored);
        }

        /// Lists the missions of the last scan of this Hitman folder; false when there is none, or it was saved in
        /// another format version.
        bool loadMissionScan() {
            std::ifstream file(missionScanPath(), std::ios::binary);
            if (!file) {
                return false;
            }
            const std::string json((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            const std::optional<NavKit::Bulk::MissionScan> scan = NavKit::Bulk::readMissionScanJson(json);
            if (!scan || scan->hitmanDirectory != utf8(hitmanDirectory)) {
                return false;
            }
            std::vector<Mission> found;
            for (const std::string& scene : scan->scenes) {
                // Only the work and output folder names still use a mission's name.
                found.push_back({NavKit::Bulk::missionDisplayName(scene), scene});
            }
            showMissions(std::move(found));
            setStatus("Loaded " + std::to_string(missions.size()) + " missions from the scan on " + scan->scanned +
                ". Press Scan RPKG files for missions to scan again.");
            logOperation("Loaded " + std::to_string(missions.size()) + " missions from the scan on " + scan->scanned +
                " (" + utf8(missionScanPath()) + ").");
            return true;
        }

        /// Lists the saved missions of this Hitman folder, or scans for them when there are none.
        void loadMissionsOrScan() {
            if (!std::filesystem::is_directory(hitmanDirectory / "Retail") || !loadMissionScan()) {
                startScan();
                return;
            }
            // After the frame is shown, so a message from --start has a window to sit over.
            CallAfter([this] { applyAutomation(); });
        }

        /// Fills in the options given on the command line once the missions are known.
        void applyAutomation() {
            if (automationApplied) {
                return;
            }
            automationApplied = true;
            if (automation.outputDirectory) {
                outputDirectory = wxString::FromUTF8(*automation.outputDirectory);
            }
            if (automation.sourceDirectory) {
                sourceDirectory = wxString::FromUTF8(*automation.sourceDirectory);
            } else if (automation.outputDirectory) {
                // The source files go beside the game files given on the command line, not those saved before.
                sourceDirectory = wxString::FromUTF8(
                    utf8(NavKit::Bulk::defaultSourceDirectory(std::filesystem::u8path(*automation.outputDirectory))));
            }
            if (automation.smfV3Directory) {
                useSmfV3 = true;
                smfV3Directory = wxString::FromUTF8(*automation.smfV3Directory);
            }
            if (automation.keepSceneFiles) {
                keepSceneFilesCheck->SetValue(true);
            }
            if (automation.saveProjects) {
                saveProjectsCheck->SetValue(true);
            }
            // Missions are queued in the order of the --queue arguments.
            std::vector<std::string> unmatched;
            NavKit::Bulk::missionsForQueueArguments(missions, automation.queue, unmatched);
            // A whole scene path that no listed mission matches is a brand-new mission.
            std::vector<std::string> newScenes;
            for (const std::string& argument : unmatched) {
                if (const std::optional<std::string> scene = NavKit::Bulk::scenePathFromInput(argument)) {
                    newScenes.push_back(*scene);
                } else {
                    appendLog(LogLevel::Warning, "No mission matches --queue " + argument + ".");
                }
            }
            if (!newScenes.empty()) {
                addNewMissions(newScenes, true);
            }
            std::vector<std::string> ignored;
            if (const std::vector<Mission> queued =
                    NavKit::Bulk::missionsForQueueArguments(missions, automation.queue, ignored);
                !queued.empty()) {
                addToQueue(queued);
            }
            if (!automation.fillMods.empty()) {
                startFillingMods(automation.fillMods);
                return;
            }
            if (automation.start) {
                wxCommandEvent event;
                onStart(event);
            }
        }

        // ------------------------------------------------------------------------------------------------- queue

        void runQueue() {
            size_t completedThisRun = 0;
            const auto overallFraction = [this, &completedThisRun](const double missionFraction) {
                size_t remaining = 0;
                {
                    std::lock_guard lock(queueMutex);
                    remaining = queue.size();
                }
                const double total = static_cast<double>(completedThisRun + 1 + remaining);
                return (static_cast<double>(completedThisRun) + missionFraction) / total;
            };

            try {
                NavKit::LivePipeline::initRpkg(options.hitmanDirectory, options.blenderExecutable, workRoot);
            } catch (const std::exception& error) {
                appendLog(LogLevel::Error, std::string("Could not scan the RPKG files: ") + error.what());
                finishRun("Could not scan the RPKG files.");
                return;
            }

            while (!pauseRequested) {
                std::optional<Mission> next;
                {
                    std::lock_guard lock(queueMutex);
                    if (!queue.empty()) {
                        next = queue.front();
                        queue.erase(queue.begin());
                    }
                }
                if (!next) {
                    break;
                }
                CallAfter([this] { refreshQueueList(); });
                const Mission mission = *next;
                currentMissionName = mission.scene;
                logOperation("Starting " + mission.scene + ".");
                setProgress(overallFraction(0.0));

                MissionResult result;
                const std::filesystem::path workDirectory = workRoot / NavKit::Bulk::slugify(mission.name);
                try {
                    NavKit::Bulk::clearMissionFolders(options.contentDirectory, mission);
                    NavKit::Bulk::generateMission(options, mission, listedScenes, workDirectory, result,
                        [&](const Phase phase, const std::string& description) {
                            logOperation(mission.scene + ": " + description + ".");
                            setStatus(mission.scene + ": " + description + "...");
                            setProgress(overallFraction(phaseStart(phase)));
                        });
                    // A step that stopped for the cancel may have ended as a warning.
                    NavKit::LivePipeline::throwIfCancelled();
                    std::map<std::string, size_t> counts;
                    for (const auto& file : result.files) {
                        ++counts[file.type];
                    }
                    logOperation("Finished " + mission.scene + ": " + std::to_string(counts["NAVP"]) + " NAVP, " +
                        std::to_string(counts["AIRG"]) + " AIRG, " + std::to_string(counts["CRMD"]) + " CRMD, " +
                        std::to_string(counts["GFXF"]) + " GFXF, " + std::to_string(counts["SCDA"]) + " SCDA, " +
                        std::to_string(counts["VOXL"]) + " VOXL.");
                    for (const std::string& warning : result.warnings) {
                        appendLog(LogLevel::Warning, mission.scene + ": " + warning);
                    }
                    std::error_code ignored;
                    std::filesystem::remove_all(workDirectory, ignored);
                } catch (const NavKit::LivePipeline::Cancelled&) {
                    logOperation("Stopped " + mission.scene + "; its files are discarded.");
                    try {
                        NavKit::Bulk::ensureHitmanClosed(options.hitmanDirectory);
                    } catch (const std::exception& closeError) {
                        appendLog(LogLevel::Error, std::string("Could not close HITMAN: ") + closeError.what());
                    }
                    NavKit::Bulk::clearMissionFolders(options.contentDirectory, mission);
                    std::error_code ignored;
                    std::filesystem::remove_all(workDirectory, ignored);
                    break;
                } catch (const std::exception& error) {
                    result.error = error.what();
                    appendLog(LogLevel::Error,
                        mission.scene + " failed: " + result.error + " Its work files are in " + utf8(workDirectory) +
                            ".");
                    try {
                        NavKit::Bulk::ensureHitmanClosed(options.hitmanDirectory);
                    } catch (const std::exception& closeError) {
                        appendLog(LogLevel::Error, std::string("Could not close HITMAN: ") + closeError.what());
                    }
                    NavKit::Bulk::clearMissionFolders(options.contentDirectory, mission);
                    result.files.clear();
                }
                pendingResults.push_back(std::move(result));
                ++completedThisRun;
                setProgress(overallFraction(0.0));
            }
            currentMissionName.clear();

            if (closing) {
                finishRun("Closing...");
                return;
            }
            if (pauseRequested) {
                size_t remaining = 0;
                {
                    std::lock_guard lock(queueMutex);
                    remaining = queue.size();
                }
                logOperation("Paused with " + std::to_string(remaining) + " missions in the queue.");
                finishRun("Paused. " + std::to_string(remaining) + " missions are left in the queue.");
                return;
            }
            deployAndVerify();
        }

        void deployAndVerify() {
            const size_t generated = static_cast<size_t>(std::ranges::count_if(
                pendingResults, [](const MissionResult& result) { return result.error.empty(); }));
            const size_t failed = pendingResults.size() - generated;
            const bool smfV3 = !options.smfV3Directory.empty();
            const std::optional<std::filesystem::path> smfDirectory =
                smfV3 ? options.smfV3Directory : NavKit::Bulk::smfDirectoryForContent(options.contentDirectory);
            const std::string smfName = smfV3 ? "Simple Mod Framework v3" : "Simple Mod Framework";
            bool deployedAndChecked = false;
            if (generated > 0 && smfDirectory) {
                try {
                    setStatus("Deploying the mod with " + smfName + "...");
                    const NavKit::Bulk::SmfMod mod = smfV3
                        ? NavKit::Bulk::smfV3ModForContent(*smfDirectory, options.contentDirectory)
                        : NavKit::Bulk::smfModForContent(options.contentDirectory);
                    if (smfV3 ? NavKit::Bulk::enableSmfV3Mod(*smfDirectory, mod)
                              : NavKit::Bulk::enableSmfMod(*smfDirectory, mod)) {
                        logOperation("Enabled " + mod.name + " (" + mod.id + ") in " + smfName + "'s config.json.");
                    }
                    logOperation("Deploying the mod with " + smfName + ".");
                    deploying = true;
                    if (smfV3) {
                        NavKit::Bulk::deployWithSmfV3(options.hitmanDirectory, *smfDirectory, workRoot / "deploy.log");
                    } else {
                        NavKit::Bulk::deployWithSmf(options.hitmanDirectory, *smfDirectory, workRoot / "deploy.log");
                    }
                    deploying = false;
                    setStatus("Verifying the deployed files...");
                    logOperation("Verifying the deployed files.");
                    NavKit::Bulk::verifyDeployedFiles(options, pendingResults, workRoot);
                    deployedAndChecked = true;
                } catch (const std::exception& error) {
                    deploying = false;
                    appendLog(LogLevel::Error, std::string("Deploying or verifying failed: ") + error.what());
                }
            } else if (generated > 0) {
                logOperation(
                    "The game files output directory is not a Simple Mod Framework mod's content folder, so nothing "
                    "was deployed.");
            }
            size_t verifiedFailures = 0;
            for (const MissionResult& result : pendingResults) {
                if (result.error.empty()) {
                    continue;
                }
                ++verifiedFailures;
                appendLog(LogLevel::Error, result.mission.scene + ": " + result.error);
            }
            // Without a finished check, a mission is only known to be generated, not deployed.
            const std::string checked = !smfDirectory || generated == 0 ? "."
                : deployedAndChecked                                    ? " and verified."
                                                                        : ", but deploying or verifying failed.";
            const std::string summary = "Done: " + std::to_string(pendingResults.size() - verifiedFailures) + " of " +
                std::to_string(pendingResults.size()) + " missions generated" + checked;
            logOperation(summary);
            (void)failed;
            pendingResults.clear();
            workRoot.clear();
            setProgress(1.0);
            finishRun(summary);
        }

        void finishRun(const std::string& status) {
            setStatus(status);
            CallAfter([this] {
                if (closing) {
                    running = false;
                    finishClosing();
                    return;
                }
                const bool paused = pauseRequested;
                running = false;
                filling = false;
                pauseRequested = false;
                updateButtons();
                if (automation.closeWhenDone && !paused) {
                    Close(true);
                }
            });
        }

        // ------------------------------------------------------------------------------------------------- filling
        // mods

        /// The game installs that NavKit's settings have, which the tool shares.
        NavKit::ModResources::Installs installs() const {
            const PersistedSettings& settings = PersistedSettings::getInstance();
            return {std::filesystem::u8path(settings.getValue("NavKit", "absolution", "")),
                std::filesystem::u8path(settings.getValue("NavKit", "firstLight", "")), blenderExecutable};
        }

        /// Asks which mods to fill in, and the scene each was made of.
        void openFillMods() {
            if (scanning || running || !loaded) {
                return;
            }
            wxDialog dialog(this, wxID_ANY, "Fill Downloaded Mods", wxDefaultPosition, wxSize(820, 420),
                wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
            auto* layout = new wxBoxSizer(wxVERTICAL);
            auto* explanation = new wxStaticText(&dialog, wxID_ANY,
                "Makes the models, textures and collision that a mod made with NavKit of a 007 First Light or Hitman: "
                "Absolution level was shared without, from your own copy of that game. Add the NavKit scene "
                "(.nav.json) that came with each mod, and the mod's folder.");
            layout->Add(explanation, 0, wxEXPAND | wxALL, 12);
            auto* middle = new wxBoxSizer(wxHORIZONTAL);
            auto* list = new wxListBox(&dialog, wxID_ANY, wxDefaultPosition, wxSize(-1, 200), 0, nullptr,
                wxLB_EXTENDED | wxLB_NEEDED_SB | wxLB_HSCROLL);
            middle->Add(list, 1, wxEXPAND | wxRIGHT, 8);
            auto* buttons = new wxBoxSizer(wxVERTICAL);
            auto* add = new wxButton(&dialog, wxID_ANY, "Add Scenes...");
            add->SetToolTip("Choose .nav.json files. The tool asks for the mod's folder of each that isn't in one.");
            auto* remove = new wxButton(&dialog, wxID_ANY, "Remove");
            buttons->Add(add, 0, wxEXPAND | wxBOTTOM, 6);
            buttons->Add(remove, 0, wxEXPAND);
            middle->Add(buttons, 0);
            layout->Add(middle, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);
            layout->Add(dialog.CreateButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 12);
            wxWindow* start = dialog.FindWindow(wxID_OK);
            start->SetLabel("Start");
            start->Enable(false);

            std::vector<NavKit::ModResources::Job> jobs;
            const auto refresh = [&] {
                list->Clear();
                for (const NavKit::ModResources::Job& job : jobs) {
                    list->Append(wxString::FromUTF8(utf8(job.sceneFile) + "  >  " + utf8(job.modDirectory)));
                }
                start->Enable(!jobs.empty());
            };
            add->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
                wxFileDialog files(&dialog, "Choose the scenes that the mods were made of", "", "",
                    "NavKit scenes (*.nav.json)|*.nav.json|JSON files (*.json)|*.json",
                    wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
                if (files.ShowModal() != wxID_OK) {
                    return;
                }
                wxArrayString paths;
                files.GetPaths(paths);
                for (const wxString& path : paths) {
                    NavKit::ModResources::Job job{std::filesystem::path(path.ToStdWstring()), {}};
                    if (const auto mod = NavKit::ModResources::modOfScene(job.sceneFile)) {
                        job.modDirectory = *mod;
                    } else {
                        wxDirDialog folder(&dialog,
                            "Choose the folder of the mod made of " + wxString(job.sceneFile.filename().wstring()),
                            modsDirectory(), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
                        if (folder.ShowModal() != wxID_OK) {
                            continue;
                        }
                        job.modDirectory = std::filesystem::path(folder.GetPath().ToStdWstring());
                    }
                    if (const std::string problem = NavKit::ModResources::problem(job, installs()); !problem.empty()) {
                        wxMessageBox(wxString::FromUTF8(problem), toolTitle, wxOK | wxICON_INFORMATION, &dialog);
                        continue;
                    }
                    jobs.push_back(std::move(job));
                }
                refresh();
            });
            remove->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
                for (int index = static_cast<int>(jobs.size()) - 1; index >= 0; --index) {
                    if (list->IsSelected(index)) {
                        jobs.erase(jobs.begin() + index);
                    }
                }
                refresh();
            });
            dialog.SetSizer(layout);
            explanation->Wrap(dialog.GetClientSize().x - 24);
            dialog.Layout();
            dialog.SetMinSize(wxSize(560, 340));
            dialog.CentreOnParent();
            if (dialog.ShowModal() == wxID_OK && !jobs.empty()) {
                startFillingMods(std::move(jobs));
            }
        }

        /// Simple Mod Framework's Mods folder, where a downloaded mod most likely is, or empty.
        wxString modsDirectory() const {
            const std::filesystem::path mods = hitmanDirectory / "Simple Mod Framework" / "Mods";
            return std::filesystem::is_directory(mods) ? wxString(mods.wstring()) : wxString();
        }

        void startFillingMods(std::vector<NavKit::ModResources::Job> jobs) {
            if (worker.joinable()) {
                worker.join();
            }
            running = true;
            filling = true;
            pauseRequested = false;
            updateButtons();
            setProgress(0.0);
            const std::filesystem::path work =
                std::filesystem::path(wxStandardPaths::Get().GetTempDir().ToStdWstring()) / "NavKitBulkGeneration" /
                ("mods-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
            worker = std::thread([this, jobs = std::move(jobs), installs = installs(), work] {
                // Loading the settings starts NavKit's own RPKG scan, which must not overlap this one.
                Rpkg::backgroundWorker.reset();
                size_t done = 0;
                for (size_t index = 0; index < jobs.size(); ++index) {
                    const NavKit::ModResources::Job& job = jobs[index];
                    const std::string name = utf8(job.modDirectory.filename());
                    const std::filesystem::path workDirectory = work / std::to_string(index);
                    setProgress(static_cast<double>(index) / static_cast<double>(jobs.size()));
                    logOperation("Filling in " + name + " from " + utf8(job.sceneFile) + ".");
                    try {
                        const NavKit::ModResources::Filled filled = NavKit::ModResources::fill(
                            job, installs, workDirectory, [this, &name](const std::string& step) {
                                logOperation(name + ": " + step + ".");
                                setStatus(name + ": " + step + "...");
                            });
                        for (const std::string& warning : filled.warnings) {
                            appendLog(LogLevel::Warning, name + ": " + warning);
                        }
                        logOperation("Filled in " + name + ": " + std::to_string(filled.prims) + " models, " +
                            std::to_string(filled.textures) + " textures, " + std::to_string(filled.alocs) +
                            " collision meshes and " + std::to_string(filled.groundTiles) + " tiles of ground.");
                        std::error_code ignored;
                        std::filesystem::remove_all(workDirectory, ignored);
                        ++done;
                    } catch (const NavKit::LivePipeline::Cancelled&) {
                        break;
                    } catch (const std::exception& error) {
                        appendLog(LogLevel::Error,
                            name + " failed: " + error.what() + " Its work files are in " + utf8(workDirectory) + ".");
                    }
                }
                setProgress(1.0);
                const std::string summary = "Done: filled in " + std::to_string(done) + " of " +
                    std::to_string(jobs.size()) + " mods. Deploy them with Simple Mod Framework.";
                logOperation(summary);
                finishRun(closing ? "Closing..." : summary);
            });
        }

        // ------------------------------------------------------------------------------------------------- state

        Automation automation;
        HelpViewer helpViewer;
        bool automationApplied = false;
        wxString outputDirectory;
        wxString sourceDirectory;
        bool useSmfV3 = false;
        wxString smfV3Directory;
        /// Set once the settings are loaded, after the window is shown.
        bool loaded = false;
        CSimpleIniA toolSettings;
        wxCheckBox* navpCheck = nullptr;
        wxCheckBox* airgCheck = nullptr;
        wxCheckBox* crmdCheck = nullptr;
        wxCheckBox* scdaCheck = nullptr;
        wxCheckBox* voxlCheck = nullptr;
        wxCheckBox* brickCheck = nullptr;
        std::ofstream logFile;
        std::mutex logFileMutex;
        wxCheckBox* gfxfCheck = nullptr;
        wxCheckBox* keepSceneFilesCheck = nullptr;
        wxCheckBox* saveProjectsCheck = nullptr;
        wxListBox* missionList = nullptr;
        wxButton* scanButton = nullptr;
        wxButton* addNewMissionButton = nullptr;
        wxListBox* queueList = nullptr;
        wxListBox* lastFocusedList = nullptr;
        wxButton* startButton = nullptr;
        wxButton* pauseButton = nullptr;
        PercentBar* progressBar = nullptr;
        wxTextCtrl* statusText = nullptr;
        wxRadioBox* logLevelChoice = nullptr;
        wxTextCtrl* logText = nullptr;

        std::filesystem::path hitmanDirectory;
        std::filesystem::path blenderExecutable;
        /// The missions listed in the Mission Selector: the scan's and the new ones.
        std::vector<Mission> missions;
        /// The missions the last scan found.
        std::vector<Mission> scannedMissions;
        /// The scenes of the missions added with Add New Mission, in lower case.
        std::vector<std::string> newMissionScenes;
        std::set<std::string> listedScenes;
        std::mutex queueMutex;
        std::vector<Mission> queue;

        NavKit::Bulk::GenerationOptions options;
        std::filesystem::path workRoot;
        std::vector<MissionResult> pendingResults;
        std::string currentMissionName;
        std::thread worker;
        std::atomic<bool> scanning = false;
        std::atomic<bool> running = false;
        std::atomic<bool> pauseRequested = false;
        /// Set once closing was confirmed while work was running; the worker stops and the window then closes.
        std::atomic<bool> closing = false;
        std::atomic<bool> deploying = false;
        /// Set, with running, while downloaded mods are being filled in.
        std::atomic<bool> filling = false;
        /// While closing, stops any process a step started after the cancel.
        wxTimer closeTimer;
        std::atomic<int> logLevel = 0;
    };

    class BulkGenerationApp final : public wxApp {
    public:
        // wxApp::OnInit would reject this tool's own command-line options, which are parsed below instead.
        bool OnInit() override {
            Logger::getInstance().start();
#ifdef __WXMSW__
            // Like NavKit: windows, menus and dialogs take the theme chosen before the first window is created.
            PersistedSettings& settings = PersistedSettings::getInstance();
            settings.loadFile();
            if (std::string(settings.getValue("NavKit", "darkMode", "true")) == "true") {
                MSWEnableDarkMode(DarkMode_Always);
            }
#endif
            Automation automation;
            for (int index = 1; index < argc; ++index) {
                const std::string argument = argv[index].utf8_string();
                const auto value = [&]() -> std::string {
                    return index + 1 < argc ? argv[++index].utf8_string() : std::string{};
                };
                if (argument == "--output") {
                    automation.outputDirectory = value();
                } else if (argument == "--source-output") {
                    automation.sourceDirectory = value();
                } else if (argument == "--smf-v3") {
                    automation.smfV3Directory = value();
                } else if (argument == "--queue") {
                    automation.queue.push_back(value());
                } else if (argument == "--fill-mod") {
                    const std::string scene = value();
                    automation.fillMods.push_back({std::filesystem::u8path(scene), std::filesystem::u8path(value())});
                } else if (argument == "--start") {
                    automation.start = true;
                } else if (argument == "--close-when-done") {
                    automation.closeWhenDone = true;
                } else if (argument == "--keep-scene-files") {
                    automation.keepSceneFiles = true;
                } else if (argument == "--save-projects") {
                    automation.saveProjects = true;
                }
            }
            auto* frame = new BulkGenerationFrame(std::move(automation));
            frame->Show();
            SetTopWindow(frame);
            return true;
        }

        int OnExit() override {
            Logger::getInstance().stop();
            return wxApp::OnExit();
        }
    };
} // namespace

// NavKitLib registers NavKit's own wxApp, so this tool installs its app before wxEntry instead of using
// wxIMPLEMENT_APP.
#ifdef _WIN32
int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show) {
    wxApp::SetInstance(new BulkGenerationApp());
    return wxEntry(instance, nullptr, nullptr, show);
}
#else
int main(int argc, char** argv) {
    wxApp::SetInstance(new BulkGenerationApp());
    return wxEntry(argc, argv);
}
#endif
