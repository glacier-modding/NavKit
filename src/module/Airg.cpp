#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/util/FilteredListPicker.h"
#include "../../include/NavKit/module/ProcessFlow.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <stdexcept>

#include <iomanip>
#include <sstream>
#include <string>
#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/model/ReasoningGrid.h"
#include "../../include/NavKit/model/VisionData.h"
#include "../../include/NavKit/module/Grid.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/WxApplication.h"
#include <wx/button.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/util/AbsolutionLevel.h"
#include "../../include/NavKit/render/TextRenderer.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/GridGenerator.h"

#include <array>

Airg::Airg() :
    connectWaypointModeEnabled(false), showAirg(true), showAirgIndices(false), showRecastDebugInfo(false),
    cellColorSource(OFF), reasoningGrid(new ReasoningGrid()), selectedWaypointIndex(-1), doAirgHitTest(false),
    buildingVisionAndDeadEndData(false) {}

Airg::~Airg() = default;

wxDialog* Airg::hAirgDialog = nullptr;
wxDialog* Airg::hExtractAirgDialog = nullptr;
wxDialog* Airg::hAbsolutionAirgDialog = nullptr;
std::vector<AbsolutionResources::LevelResource> Airg::absolutionAirgs;
std::string Airg::selectedRpkgAirg{};
std::map<std::string, std::string> Airg::airgHashIoiStringMap;
std::mutex Airg::airgHashIoiStringMapMutex;

GLuint Airg::airgTriVao = 0;
GLuint Airg::airgTriVbo = 0;
GLuint Airg::airgLineVao = 0;
GLuint Airg::airgLineVbo = 0;
int Airg::airgTriCount = 0;
int Airg::airgLineCount = 0;
bool Airg::airgDirty = true;

GLuint Airg::airgHitTestVao = 0;
GLuint Airg::airgHitTestVbo = 0;
int Airg::airgHitTestCount = 0;

static std::string formatFloat(const float val) {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(2) << val;
    return ss.str();
}

void Airg::showAirgDialog() {
    if (hAirgDialog) {
        hAirgDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Airg Properties", wxDefaultPosition, wxSize(360, 200));
    hAirgDialog = dialog;
    auto* gridSizer = new wxFlexGridSizer(3, 3, 8, 8);
    gridSizer->Add(new wxStaticText(dialog, wxID_ANY, "Spacing:"), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(new wxSlider(dialog, IDC_SLIDER_SPACING, 0, 0, 78), 1, wxEXPAND);
    gridSizer->Add(new wxStaticText(dialog, IDC_STATIC_SPACING_VAL, ""), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(new wxStaticText(dialog, wxID_ANY, "X Offset:"), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(new wxSlider(dialog, IDC_SLIDER_XOFFSET, 0, 0, 1), 1, wxEXPAND);
    gridSizer->Add(new wxStaticText(dialog, IDC_STATIC_XOFFSET_VAL, ""), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(new wxStaticText(dialog, wxID_ANY, "Z Offset:"), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(new wxSlider(dialog, IDC_SLIDER_ZOFFSET, 0, 0, 1), 1, wxEXPAND);
    gridSizer->Add(new wxStaticText(dialog, IDC_STATIC_ZOFFSET_VAL, ""), 0, wxALIGN_CENTER_VERTICAL);
    gridSizer->AddGrowableCol(1, 1);
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    buttons->Add(reset);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(gridSizer, 1, wxEXPAND | wxALL, 12);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 12);
    dialog->SetSizer(sizer);
    UpdateDialogControls(dialog);
    const auto sliderChanged = [dialog](wxCommandEvent& event) {
        Grid& grid = Grid::getInstance();
        if (event.GetId() == IDC_SLIDER_SPACING) {
            const float oldSpacing = grid.spacing;
            grid.spacing = 0.1f + static_cast<float>(event.GetInt()) * 0.05f;
            if (oldSpacing != grid.spacing) {
                grid.saveSpacing(grid.spacing);
                Airg::UpdateDialogControls(dialog);
                airgDirty = true;
            }
        } else if (event.GetId() == IDC_SLIDER_XOFFSET) {
            grid.xOffset = -grid.spacing + static_cast<float>(event.GetInt()) * 0.05f;
            dialog->FindWindow(IDC_STATIC_XOFFSET_VAL)->SetLabel(formatFloat(grid.xOffset));
            airgDirty = true;
        } else if (event.GetId() == IDC_SLIDER_ZOFFSET) {
            grid.yOffset = -grid.spacing + static_cast<float>(event.GetInt()) * 0.05f;
            dialog->FindWindow(IDC_STATIC_ZOFFSET_VAL)->SetLabel(formatFloat(grid.yOffset));
            airgDirty = true;
        }
    };
    for (const int id : {IDC_SLIDER_SPACING, IDC_SLIDER_XOFFSET, IDC_SLIDER_ZOFFSET}) {
        dialog->Bind(wxEVT_SLIDER, sliderChanged, id);
    }
    reset->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) {
        Logger::log(NK_INFO, "Resetting Airg Default settings");
        Airg::resetDefaults();
        Airg::UpdateDialogControls(dialog);
        airgDirty = true;
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hAirgDialog == dialog) {
            hAirgDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->SetSizeHints(320, 150);
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

void Airg::UpdateDialogControls(wxDialog* dialog) {
    const Grid& grid = Grid::getInstance();
    auto* hSliderSpacing = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_SPACING));
    auto* hSliderX = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_XOFFSET));
    auto* hSliderZ = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_ZOFFSET));
    hSliderSpacing->SetRange(0, 78);
    const int spacingPos = static_cast<int>((grid.spacing - 0.1f) / 0.05f);
    hSliderSpacing->SetValue(spacingPos);
    dialog->FindWindow(IDC_STATIC_SPACING_VAL)->SetLabel(formatFloat(grid.spacing));
    const int range = static_cast<int>((grid.spacing * 2) / 0.05f);
    hSliderX->SetRange(0, range);
    const int xPos = static_cast<int>((grid.xOffset + grid.spacing) / 0.05f);
    hSliderX->SetValue(xPos);
    dialog->FindWindow(IDC_STATIC_XOFFSET_VAL)->SetLabel(formatFloat(grid.xOffset));
    hSliderZ->SetRange(0, range);
    const int zPos = static_cast<int>((grid.yOffset + grid.spacing) / 0.05f);
    hSliderZ->SetValue(zPos);
    dialog->FindWindow(IDC_STATIC_ZOFFSET_VAL)->SetLabel(formatFloat(grid.yOffset));
}

void Airg::resetDefaults() {
    Grid& grid = Grid::getInstance();
    grid.saveSpacing(Grid::defaultSpacing());
    grid.xOffset = 0;
    grid.yOffset = 0;
}

void Airg::clear() {
    delete reasoningGrid;
    reasoningGrid = new ReasoningGrid();
    state.reset();
    source = {};
    connectWaypointModeEnabled = false;
    disconnectWaypointModeEnabled = false;
    selectedWaypointIndex = -1;
    doAirgHitTest = false;
    buildingVisionAndDeadEndData = false;
    loadedAirgText.clear();
    selectedRpkgAirg.clear();
    airgTriCount = 0;
    airgLineCount = 0;
    airgHitTestCount = 0;
    airgDirty = true;
    if (hAirgDialog) {
        UpdateDialogControls(hAirgDialog);
    }
}

bool Airg::loadAirgFromFile(const std::string& fileName) {
    if (FileUtil::upperExtension(fileName) != "AIRG") {
        return false;
    }
    airgDirty = true;
    state.loaded = false;
    delete reasoningGrid;
    reasoningGrid = new ReasoningGrid();
    Logger::log(NK_INFO, "Loading Airg file: '%s'...", fileName.c_str());
    state.loading = true;
    source = FileSource::disk(fileName);
    Menu::updateMenuState();
    backgroundWorker.emplace(&Airg::loadAirg, this, fileName);
    return true;
}

void Airg::handleOpenAirgClicked() {
    if (const char* fileName = openAirgFileDialog()) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Airg, fileName);
        loadedAirgText = fileName;
        loadAirgFromFile(fileName);
    }
}

void Airg::handleSaveAirgClicked() {
    if (char* fileName = openSaveAirgFileDialog()) {
        const auto fileNameString = std::string{fileName};
        Logger::log(NK_INFO, "Saving Airg file: '%s'...", fileName);
        backgroundWorker.emplace([this, fileNameString] {
            if (saveAirg(this, fileNameString)) {
                Project::fileSaved([this, fileNameString] { source = FileSource::disk(fileNameString); });
            }
        });
    }
}

bool Airg::canLoad() const {
    return !state.loading && !state.saving;
}

bool Airg::canSave() const {
    return state.loaded && !state.saving;
}

bool Airg::canBuildAirg() const {
    const Navp& navp = Navp::getInstance();
    return navp.state.loaded && SceneMesh::getInstance().state.loaded && !state.busy();
}

void Airg::handleBuildAirgClicked() {
    if (const Navp& navp = Navp::getInstance(); Navp::getTotalAreaCount(navp.navMesh) > 65535) {
        Logger::log(NK_ERROR,
            "Loaded NAVP has too many areas. Ensure the scene has PF Seed Points and has a fully contained boundary.");
    }
    state.loaded = false;
    Menu::updateMenuState();
    state.building = true;
    source = FileSource::generated();
    delete reasoningGrid;
    reasoningGrid = new ReasoningGrid();
    airgDirty = true;
    airgDirty = true;
    Logger::log(NK_INFO, "Building Airg from Airg");
    backgroundWorker.emplace(&Airg::buildAirg, this);
}

bool Airg::canEnterConnectWaypointMode() const {
    return state.loaded && selectedWaypointIndex != -1;
}

bool Airg::canEnterDisconnectWaypointMode() const {
    return state.loaded && selectedWaypointIndex != -1;
}

void Airg::handleConnectWaypointClicked() {
    connectWaypointModeEnabled = !connectWaypointModeEnabled;
    if (connectWaypointModeEnabled) {
        Logger::log(NK_INFO, "Entering Connect Waypoint mode. Start waypoint: %d", selectedWaypointIndex);
    } else {
        Logger::log(NK_INFO, "Exiting Connect Waypoint mode.");
    }
    Menu::updateMenuState();
}

void Airg::handleDisconnectWaypointClicked() {
    disconnectWaypointModeEnabled = !disconnectWaypointModeEnabled;
    if (disconnectWaypointModeEnabled) {
        Logger::log(NK_INFO, "Entering Disconnect Waypoint mode. Start waypoint: %d", selectedWaypointIndex);
    } else {
        Logger::log(NK_INFO, "Exiting Disconnect Waypoint mode.");
    }
    Menu::updateMenuState();
}

void Airg::connectWaypoints(const int startWaypointIndex, const int endWaypointIndex) {
    Waypoint& startWaypoint = reasoningGrid->m_WaypointList[startWaypointIndex];
    for (int direction = 0; direction < 8; ++direction) {
        if (startWaypoint.nNeighbors[direction] == endWaypointIndex) {
            Logger::log(NK_INFO, "Waypoints already connected.");
            return;
        }
    }
    connectWaypointModeEnabled = false;
    Menu::updateMenuState();
    if (startWaypointIndex == -1 || endWaypointIndex == -1) {
        Logger::log(NK_INFO, "Exiting Connect Waypoint mode.");
        return;
    }
    Waypoint& endWaypoint = reasoningGrid->m_WaypointList[endWaypointIndex];
    const Vec3 startPos = {startWaypoint.vPos.x, startWaypoint.vPos.y, startWaypoint.vPos.z};
    const Vec3 endPos = {endWaypoint.vPos.x, endWaypoint.vPos.y, endWaypoint.vPos.z};
    const Vec3 waypointDirectionVec = endPos - startPos;
    const Vec3 directionNormalized = waypointDirectionVec / waypointDirectionVec.GetMagnitude();
    float maxParallelization = -2;
    int bestDirection = -1;
    for (int direction = 0; direction < 8; direction++) {
        float dx = 0, dy = 0;
        if (direction == 1 || direction == 2 || direction == 3) {
            dx = 1;
        } else if (direction == 5 || direction == 6 || direction == 7) {
            dx = -1;
        }
        if (direction == 7 || direction == 0 || direction == 1) {
            dy = -1;
        } else if (direction == 3 || direction == 4 || direction == 5) {
            dy = 1;
        }
        const Vec3 directionVec = Vec3{dx, dy, 0.0f}.GetUnitVec();
        if (const float dot = directionNormalized.Dot(directionVec); dot > maxParallelization) {
            maxParallelization = dot;
            bestDirection = direction;
        }
    }
    startWaypoint.nNeighbors[bestDirection] = endWaypointIndex;
    endWaypoint.nNeighbors[(bestDirection + 4) % 8] = startWaypointIndex;
    source.markEdited();
    Logger::log(NK_INFO,
        ("Connected waypoints: " + std::to_string(startWaypointIndex) + " and " + std::to_string(endWaypointIndex))
            .c_str());
    airgDirty = true;
    Logger::log(NK_INFO, "Exiting Connect Waypoint mode.");
}

void Airg::disconnectWaypoints(const int startWaypointIndex, const int endWaypointIndex) {
    Waypoint& startWaypoint = reasoningGrid->m_WaypointList[startWaypointIndex];
    bool connected = false;
    for (int direction = 0; direction < 8; ++direction) {
        if (startWaypoint.nNeighbors[direction] == endWaypointIndex) {
            startWaypoint.nNeighbors[direction] = -1;
            connected = true;
        }
    }
    disconnectWaypointModeEnabled = false;
    if (!connected) {
        Logger::log(NK_INFO, "Waypoints already disconnected.");
        return;
    }
    source.markEdited();
    Waypoint& endWaypoint = reasoningGrid->m_WaypointList[endWaypointIndex];

    for (int direction = 0; direction < 8; ++direction) {
        if (endWaypoint.nNeighbors[direction] == startWaypointIndex) {
            endWaypoint.nNeighbors[direction] = -1;
        }
    }
    Menu::updateMenuState();
    if (startWaypointIndex == -1 || endWaypointIndex == -1) {
        Logger::log(NK_INFO, "Exiting Disconnect Waypoint mode.");
        return;
    }
    Logger::log(NK_INFO,
        ("Disconnected waypoints: " + std::to_string(startWaypointIndex) + " and " + std::to_string(endWaypointIndex))
            .c_str());
    airgDirty = true;
    Logger::log(NK_INFO, "Exiting Disconnect Waypoint mode.");
}

char* Airg::openAirgFileDialog() {
    nfdu8filteritem_t filter = {"Airg files", "AIRG"};
    return FileUtil::openNfdLoadDialog(&filter, 1);
}

char* Airg::openSaveAirgFileDialog() {
    nfdu8filteritem_t filter = {"Airg files", "AIRG"};
    return FileUtil::openNfdSaveDialog(&filter, 1, "output.AIRG");
}

void Airg::addWaypointGeometry(std::vector<AirgVertex>& triVerts, std::vector<AirgVertex>& lineVerts,
    const Waypoint& waypoint, const bool selected, const glm::vec4& color, const bool forceFan) {
    constexpr float r = 0.1f;
    constexpr float zRenderOffset = 0.54f;
    const float z = waypoint.vPos.z + zRenderOffset;
    const glm::vec3 center(waypoint.vPos.x, z, -waypoint.vPos.y);
    constexpr glm::vec3 normal(0.0f, 1.0f, 0.0f);
    constexpr float step = std::numbers::pi_v<float> / 4.0f;

    if (selected || forceFan) {
        for (int i = 0; i < 8; i++) {
            const float a1 = static_cast<float>(i) * step;
            const float a2 = static_cast<float>(i + 1) * step;

            const glm::vec3 p1(waypoint.vPos.x + cosf(a1) * r, z, -(waypoint.vPos.y + sinf(a1) * r));
            const glm::vec3 p2(waypoint.vPos.x + cosf(a2) * r, z, -(waypoint.vPos.y + sinf(a2) * r));

            triVerts.push_back({center, normal, color});
            triVerts.push_back({p2, normal, color});
            triVerts.push_back({p1, normal, color});
        }
    } else {
        // Line Loop
        for (int i = 0; i < 8; i++) {
            const float a1 = static_cast<float>(i) / 8.0f * std::numbers::pi * 2;
            const float a2 = static_cast<float>(i + 1) / 8.0f * std::numbers::pi * 2;

            const glm::vec3 p1(waypoint.vPos.x + cosf(a1) * r, z, -(waypoint.vPos.y + sinf(a1) * r));
            const glm::vec3 p2(waypoint.vPos.x + cosf(a2) * r, z, -(waypoint.vPos.y + sinf(a2) * r));

            lineVerts.push_back({p1, glm::vec3(0, 1, 0), color});
            lineVerts.push_back({p2, glm::vec3(0, 1, 0), color});
        }
    }
}

int Airg::visibilityDataSize(const ReasoningGrid* reasoningGrid, const int waypointIndex) {
    const int offset1 = reasoningGrid->m_WaypointList[waypointIndex].nVisionDataOffset;
    int offset2;
    if (waypointIndex < (reasoningGrid->m_WaypointList.size() - 1)) {
        offset2 = reasoningGrid->m_WaypointList[waypointIndex + 1].nVisionDataOffset;
    } else {
        offset2 = reasoningGrid->m_pVisibilityData.size();
    }
    return offset2 - offset1;
}

void Airg::buildAirg(Airg* airg) {
    NavKit::ProcessFlow::buildAirg([] { return GridGenerator::getInstance().build(); },
        [airg](const bool succeeded) {
            airg->state.building = false;
            airg->state.loaded = succeeded;
            airgDirty = true;
            Menu::updateMenuState();
        });
}

bool Airg::buildNow() {
    if (!canBuildAirg()) {
        return false;
    }
    state.building = true;
    source = FileSource::generated();
    delete reasoningGrid;
    reasoningGrid = new ReasoningGrid();
    buildAirg(this);
    return state.loaded;
}

void Airg::renderAirg() {
    if (selectedWaypointIndex >= reasoningGrid->m_WaypointList.size()) {
        selectedWaypointIndex = -1;
    }

    static int lastSelectedWaypoint = -1;
    static int lastCellColorSource = -1;
    static float lastSpacing = -1.0f;
    static float lastXOffset = -1.0f;
    static float lastYOffset = -1.0f;

    if (Grid& grid = Grid::getInstance(); selectedWaypointIndex != lastSelectedWaypoint ||
        cellColorSource != lastCellColorSource || grid.spacing != lastSpacing || grid.xOffset != lastXOffset ||
        grid.yOffset != lastYOffset) {
        airgDirty = true;
        lastSelectedWaypoint = selectedWaypointIndex;
        lastCellColorSource = cellColorSource;
        lastSpacing = grid.spacing;
        lastXOffset = grid.xOffset;
        lastYOffset = grid.yOffset;
    }

    if (airgDirty) {
        std::vector<AirgVertex> triVerts;
        std::vector<AirgVertex> lineVerts;
        for (int i = 0; i < reasoningGrid->m_WaypointList.size(); i++) {
            constexpr float zRenderOffset = 0.52f;
            const Waypoint& waypoint = reasoningGrid->m_WaypointList[i];
            bool selected = (i == selectedWaypointIndex);

            // Grid Cells Logic
            if (cellColorSource != OFF) {
                float minX = reasoningGrid->m_Properties.vMin.x;
                float minY = reasoningGrid->m_Properties.vMin.y;
                const float cellSpacing = reasoningGrid->m_Properties.fGridSpacing;
                const int cellX = static_cast<int>(std::floor((waypoint.vPos.x - minX) / cellSpacing));
                const int cellY = static_cast<int>(std::floor((waypoint.vPos.y - minY) / cellSpacing));
                float x = cellX * cellSpacing + reasoningGrid->m_Properties.fGridSpacing / 2 + minX;
                float y = cellY * cellSpacing + reasoningGrid->m_Properties.fGridSpacing / 2 + minY;
                float z = waypoint.vPos.z + 0.01f;

                // Boundary
                glm::vec4 boundaryColor(0.8, 0.8, 0.8, 0.6);
                glm::vec3 p1(x - reasoningGrid->m_Properties.fGridSpacing / 2, z + zRenderOffset,
                    -(y - reasoningGrid->m_Properties.fGridSpacing / 2));
                glm::vec3 p2(x - reasoningGrid->m_Properties.fGridSpacing / 2, z + zRenderOffset,
                    -(y + reasoningGrid->m_Properties.fGridSpacing / 2));
                glm::vec3 p3(x + reasoningGrid->m_Properties.fGridSpacing / 2, z + zRenderOffset,
                    -(y + reasoningGrid->m_Properties.fGridSpacing / 2));
                glm::vec3 p4(x + reasoningGrid->m_Properties.fGridSpacing / 2, z + zRenderOffset,
                    -(y - reasoningGrid->m_Properties.fGridSpacing / 2));

                lineVerts.push_back({p1, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p2, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p2, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p3, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p3, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p4, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p4, glm::vec3(0, 1, 0), boundaryColor});
                lineVerts.push_back({p1, glm::vec3(0, 1, 0), boundaryColor});

                if (cellColorSource == LAYER) {
                    const unsigned int colorRgb = (waypoint.nLayerIndex << 6) | 0x80000000;
                    unsigned char a = (colorRgb >> 24) & 0xFF;
                    unsigned char b = (colorRgb >> 16) & 0xFF;
                    unsigned char g = (colorRgb >> 8) & 0xFF;
                    unsigned char r = colorRgb & 0xFF;
                    glm::vec4 color(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);

                    triVerts.push_back({p1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p2, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p4, glm::vec3(0, 1, 0), color});
                } else if (cellColorSource == DEAD_END) {
                    bool isDeadEnd = false;
                    const size_t byteIndex = i / 8;
                    const size_t bitIndex = i % 8;
                    if (byteIndex < reasoningGrid->m_deadEndData.m_aBytes.size()) {
                        isDeadEnd = (reasoningGrid->m_deadEndData.m_aBytes[byteIndex] & (1 << bitIndex)) != 0;
                    }
                    const glm::vec4 color =
                        isDeadEnd ? glm::vec4(0.85f, 0.15f, 0.15f, 0.65f) : glm::vec4(0.15f, 0.85f, 0.15f, 0.65f);

                    triVerts.push_back({p1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p2, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({p4, glm::vec3(0, 1, 0), color});
                } else if (cellColorSource == VISION_DATA) {
                    constexpr std::array<glm::vec4, 4> visibilityColors = {glm::vec4(0.08f, 0.08f, 0.08f, 0.55f),
                        glm::vec4(0.13f, 0.75f, 0.32f, 0.55f), glm::vec4(0.95f, 0.72f, 0.12f, 0.55f),
                        glm::vec4(0.95f, 0.95f, 0.95f, 0.65f)};
                    unsigned int visibilityColor = 0;
                    if (selectedWaypointIndex >= 0) {
                        if (const auto visibility = reasoningGrid->getVisibility(selectedWaypointIndex, i)) {
                            visibilityColor = static_cast<unsigned int>(visibility->low) |
                                (static_cast<unsigned int>(visibility->high) << 1);
                        }
                    }
                    const glm::vec4 color = visibilityColors[visibilityColor];
                    const float cellZ = waypoint.vPos.z + (selected ? 0.001f : 0.01f) + zRenderOffset;
                    const glm::vec3 cellP1(x - cellSpacing / 2, cellZ, -(y - cellSpacing / 2));
                    const glm::vec3 cellP2(x - cellSpacing / 2, cellZ, -(y + cellSpacing / 2));
                    const glm::vec3 cellP3(x + cellSpacing / 2, cellZ, -(y + cellSpacing / 2));
                    const glm::vec3 cellP4(x + cellSpacing / 2, cellZ, -(y - cellSpacing / 2));
                    triVerts.push_back({cellP1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({cellP2, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({cellP3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({cellP1, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({cellP3, glm::vec3(0, 1, 0), color});
                    triVerts.push_back({cellP4, glm::vec3(0, 1, 0), color});
                } else {
                    constexpr float size = 25.0f;
                    std::array<uint8_t, 25> data{};
                    for (size_t k = 0; k < data.size(); ++k) {
                        data[k] = waypoint.cellBitmap[k] ? 255 : 0;
                    }

                    float bw = reasoningGrid->m_Properties.fGridSpacing / sqrt(size);
                    int numBoxesPerSide = reasoningGrid->m_Properties.fGridSpacing / bw;
                    for (int byi = 0; byi < numBoxesPerSide; byi++) {
                        for (int bxi = 0; bxi < numBoxesPerSide; bxi++) {
                            float bx = x - reasoningGrid->m_Properties.fGridSpacing / 2 + bxi * bw;
                            float byRaw = -(y - reasoningGrid->m_Properties.fGridSpacing / 2 + (byi + 1) * bw);

                            uint8_t val = data[numBoxesPerSide * byi + bxi];
                            float c = val / 255.0f;
                            glm::vec4 cellColor(c, c, c, 0.3f);

                            float zChange = selected ? 0.001 : 0.01;
                            float zc = waypoint.vPos.z + zChange;

                            glm::vec3 cp1(bx, zc + zRenderOffset, byRaw);
                            glm::vec3 cp2(bx, zc + zRenderOffset, byRaw + bw);
                            glm::vec3 cp3(bx + bw, zc + zRenderOffset, byRaw + bw);
                            glm::vec3 cp4(bx + bw, zc + zRenderOffset, byRaw);

                            triVerts.push_back({cp1, glm::vec3(0, 1, 0), cellColor});
                            triVerts.push_back({cp2, glm::vec3(0, 1, 0), cellColor});
                            triVerts.push_back({cp3, glm::vec3(0, 1, 0), cellColor});
                            triVerts.push_back({cp1, glm::vec3(0, 1, 0), cellColor});
                            triVerts.push_back({cp3, glm::vec3(0, 1, 0), cellColor});
                            triVerts.push_back({cp4, glm::vec3(0, 1, 0), cellColor});
                        }
                    }
                }
            }

            // Waypoint
            glm::vec4 wpColor(0, 0, 1, 0.5);
            addWaypointGeometry(triVerts, lineVerts, waypoint, selected, wpColor);

            // Neighbors
            for (int neighborIndex = 0; neighborIndex < waypoint.nNeighbors.size(); neighborIndex++) {
                if (waypoint.nNeighbors[neighborIndex] != 65535 &&
                    waypoint.nNeighbors[neighborIndex] < reasoningGrid->m_WaypointList.size()) {
                    const Waypoint& neighbor = reasoningGrid->m_WaypointList[waypoint.nNeighbors[neighborIndex]];
                    glm::vec3 pStart(waypoint.vPos.x, waypoint.vPos.z + zRenderOffset + 0.01f, -waypoint.vPos.y);
                    glm::vec3 pEnd(neighbor.vPos.x, neighbor.vPos.z + zRenderOffset + 0.01f, -neighbor.vPos.y);
                    lineVerts.push_back({pStart, glm::vec3(0, 1, 0), wpColor});
                    lineVerts.push_back({pEnd, glm::vec3(0, 1, 0), wpColor});
                }
            }
        }

        if (airgTriVao == 0) {
            glGenVertexArrays(1, &airgTriVao);
        }
        if (airgTriVbo == 0) {
            glGenBuffers(1, &airgTriVbo);
        }
        glBindVertexArray(airgTriVao);
        glBindBuffer(GL_ARRAY_BUFFER, airgTriVbo);
        glBufferData(GL_ARRAY_BUFFER, triVerts.size() * sizeof(AirgVertex), triVerts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, pos));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, normal));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, color));
        airgTriCount = triVerts.size();

        if (airgLineVao == 0) {
            glGenVertexArrays(1, &airgLineVao);
        }
        if (airgLineVbo == 0) {
            glGenBuffers(1, &airgLineVbo);
        }
        glBindVertexArray(airgLineVao);
        glBindBuffer(GL_ARRAY_BUFFER, airgLineVbo);
        glBufferData(GL_ARRAY_BUFFER, lineVerts.size() * sizeof(AirgVertex), lineVerts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, pos));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, normal));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, color));
        airgLineCount = lineVerts.size();

        glBindVertexArray(0);
        airgDirty = false;
    }

    Renderer& renderer = Renderer::getInstance();
    renderer.shader.use();
    renderer.shader.setMat4("view", renderer.view);
    renderer.shader.setMat4("projection", renderer.projection);
    renderer.shader.setMat4("model", glm::mat4(1.0f));
    renderer.shader.setBool("useFlatColor", true);
    renderer.shader.setBool("useVertexColor", true);

    if (airgTriCount > 0) {
        glBindVertexArray(airgTriVao);
        glDrawArrays(GL_TRIANGLES, 0, airgTriCount);
    }
    if (airgLineCount > 0) {
        glBindVertexArray(airgLineVao);
        glDrawArrays(GL_LINES, 0, airgLineCount);
    }
    glBindVertexArray(0);
    renderer.shader.setBool("useVertexColor", false);

    if (showAirgIndices) {
        std::vector<WorldTextLabel> labels;
        const size_t numWaypoints = reasoningGrid->m_WaypointList.size();
        labels.reserve(numWaypoints);
        for (size_t i = 0; i < numWaypoints; i++) {
            const Waypoint& waypoint = reasoningGrid->m_WaypointList[i];
            const glm::vec3 position(waypoint.vPos.x, waypoint.vPos.z + 0.1f, -waypoint.vPos.y);
            if (TextRenderer::getInstance().isWorldTextInRange(position)) {
                labels.push_back({std::to_string(i), position, {1.0f, 0.7f, 0.7f}, 20.0f});
            }
        }
        TextRenderer::getInstance().drawWorldText(labels);
    }
}

void Airg::renderAirgForHitTest() const {
    if (showAirg && state.loaded) {
        std::vector<AirgVertex> triVerts;
        std::vector<AirgVertex> lineVerts; // Unused for hit test, but needed for helper

        const int numWaypoints = reasoningGrid->m_WaypointList.size();
        for (size_t i = 0; i < numWaypoints; i++) {
            const Waypoint& waypoint = reasoningGrid->m_WaypointList[i];
            const float r = static_cast<float>(AIRG_WAYPOINT) / 255.0f;
            const float g = static_cast<float>(i >> 8 & 0xFF) / 255.0f;
            const float b = static_cast<float>(i & 0xFF) / 255.0f;
            glm::vec4 color(r, g, b, 1.0f);
            addWaypointGeometry(triVerts, lineVerts, waypoint, true, color, true);
        }

        if (airgHitTestVao == 0) {
            glGenVertexArrays(1, &airgHitTestVao);
        }
        if (airgHitTestVbo == 0) {
            glGenBuffers(1, &airgHitTestVbo);
        }
        glBindVertexArray(airgHitTestVao);
        glBindBuffer(GL_ARRAY_BUFFER, airgHitTestVbo);
        glBufferData(GL_ARRAY_BUFFER, triVerts.size() * sizeof(AirgVertex), triVerts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, pos));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, normal));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(AirgVertex), (void*)offsetof(AirgVertex, color));
        airgHitTestCount = triVerts.size();
        glBindVertexArray(0);

        const Renderer& renderer = Renderer::getInstance();
        renderer.shader.use();
        renderer.shader.setMat4("view", renderer.view);
        renderer.shader.setMat4("projection", renderer.projection);
        renderer.shader.setMat4("model", glm::mat4(1.0f));
        renderer.shader.setBool("useFlatColor", true);
        renderer.shader.setBool("useVertexColor", true);

        glBindVertexArray(airgHitTestVao);
        glDrawArrays(GL_TRIANGLES, 0, airgHitTestCount);
        glBindVertexArray(0);
        renderer.shader.setBool("useVertexColor", false);
    }
}

void Airg::setSelectedAirgWaypointIndex(const int index) {
    if (connectWaypointModeEnabled) {
        connectWaypointModeEnabled = false;
        Logger::log(NK_INFO, "Exiting Connect Waypoint mode.");
    }
    if (index == -1 && selectedWaypointIndex != -1) {
        Logger::log(NK_INFO, ("Deselected waypoint: " + std::to_string(selectedWaypointIndex)).c_str());
    }
    airgDirty = true;
    selectedWaypointIndex = index;
    if (index != -1 && index < reasoningGrid->m_WaypointList.size()) {
        const Waypoint waypoint = reasoningGrid->m_WaypointList[index];
        std::string msg = "Selected Airg Waypoint " + std::to_string(index);
        for (int i = 0; i < waypoint.nNeighbors.size(); i++) {
            const int neighborIndex = waypoint.nNeighbors[i];
            if (neighborIndex != 65535) {
                msg += ":  Neighbor " + std::to_string(i) + ": " + std::to_string(neighborIndex);
            }
        }
        Logger::log(NK_INFO, msg.c_str());
        Logger::log(NK_INFO,
            ("Waypoint position: X: " + std::to_string(waypoint.vPos.x) + " Y: " + std::to_string(waypoint.vPos.y) +
                " Z: " + std::to_string(waypoint.vPos.z) + "   XI: " + std::to_string(waypoint.xi) +
                " YI: " + std::to_string(waypoint.yi) + " ZI: " + std::to_string(waypoint.zi))
                .c_str());
        msg = "  Vision Data Offset: " + std::to_string(waypoint.nVisionDataOffset);
        msg += "  Layer Index: " + std::to_string(waypoint.nLayerIndex);
        const int nextWaypointOffset = (index + 1) < reasoningGrid->m_WaypointList.size()
            ? reasoningGrid->m_WaypointList[index + 1].nVisionDataOffset
            : reasoningGrid->m_pVisibilityData.size();
        const int visibilityDataSize = nextWaypointOffset - waypoint.nVisionDataOffset;
        msg += "  Visibility Data size: " + std::to_string(visibilityDataSize);

        const std::vector<uint8_t> waypointVisibilityData = reasoningGrid->getWaypointVisionData(index);

        if (!waypointVisibilityData.empty()) {
            std::string waypointVisibilityDataString;
            char numHex[3];
            msg += "  Visibility Data Type: " + std::to_string(waypointVisibilityData[0]); // +" Visibility data:";
            Logger::log(NK_INFO, msg.c_str());
            for (int count = 2; count < waypointVisibilityData.size(); count++) {
                const uint8_t num = waypointVisibilityData[count];
                std::snprintf(numHex, sizeof(numHex), "%02X", num);
                if (numHex[0] == '0' && numHex[1] == '0') {
                    numHex[0] = '~';
                    numHex[1] = '~';
                }
                waypointVisibilityDataString += std::string{numHex};
                waypointVisibilityDataString += " ";
                if ((count - 1) % 8 == 0) {
                    waypointVisibilityDataString += " ";
                }
                if ((count - 1) % 96 == 0) {
                    waypointVisibilityDataString = "";
                }
            }
        }
        const unsigned int colorRgb = (waypoint.nLayerIndex << 6) | 0xC0000000;
        std::stringstream ss;
        ss << std::hex << colorRgb;
        const std::string hexColor = ss.str();
        Logger::log(NK_INFO, ("Layer Index RGB " + hexColor).c_str());
    }
    Menu::updateMenuState();
}

bool Airg::saveAirg(Airg* airg, const std::string& fileName) {
    airg->state.saving = true;
    bool saved = false;
    try {
        const std::time_t startTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::string msg = "Saving Airg to file at ";
        msg += std::ctime(&startTime);
        Logger::log(NK_INFO, msg.data());
        const auto start = std::chrono::high_resolution_clock::now();

        airg->reasoningGrid->writeAirg(fileName);
        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
        msg = "Finished saving Airg to " + fileName + " in ";
        msg += std::to_string(duration.count());
        msg += " seconds";
        Logger::log(NK_INFO, msg.data());
        saved = true;
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, ("Failed to save AIRG file: " + std::string(error.what())).c_str());
    } catch (...) {
        Logger::log(NK_ERROR, "Failed to save AIRG file due to an unknown error.");
    }
    airg->state.saving = false;
    return saved;
}

void Airg::loadAirg(Airg* airg, const std::string& fileName) {
    airg->state.loading = true;
    airg->state.loaded = false;

    Menu::updateMenuState();
    const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::string msg = "Loading Airg from file at ";
    msg += std::ctime(&start_time);
    Logger::log(NK_INFO, msg.data());
    const auto start = std::chrono::high_resolution_clock::now();

    try {
        airg->reasoningGrid->readAirg(fileName);
        if (airg->reasoningGrid->m_WaypointList.empty()) {
            throw std::runtime_error("AIRG file contains no waypoints.");
        }
        uint32_t previousOffset = 0;
        for (const Waypoint& waypoint : airg->reasoningGrid->m_WaypointList) {
            if (waypoint.nVisionDataOffset < previousOffset ||
                waypoint.nVisionDataOffset > airg->reasoningGrid->m_pVisibilityData.size()) {
                throw std::runtime_error("AIRG waypoint visibility offsets are invalid.");
            }
            previousOffset = waypoint.nVisionDataOffset;
        }
    } catch (const std::exception& error) {
        airg->state.loading = false;
        airg->state.loaded = false;
        Logger::log(NK_ERROR, ("Failed to load AIRG file: " + std::string(error.what())).c_str());
        Menu::updateMenuState();
        return;
    } catch (...) {
        airg->state.loading = false;
        airg->state.loaded = false;
        Logger::log(NK_ERROR, "Failed to load AIRG file due to an unknown error.");
        Menu::updateMenuState();
        return;
    }
    Grid::getInstance().saveSpacing(airg->reasoningGrid->m_Properties.fGridSpacing);

    int lastVisionDataSize = 0;
    int count = 1;
    int total = 0;
    std::map<int, int> visionDataOffsetCounts;
    for (int i = 1; i < airg->reasoningGrid->m_WaypointList.size(); i++) {
        const Waypoint w1 = airg->reasoningGrid->m_WaypointList[i - 1];
        const Waypoint w2 = airg->reasoningGrid->m_WaypointList[i];
        int visionDataSize = w2.nVisionDataOffset - w1.nVisionDataOffset;
        total += visionDataSize;
        if (lastVisionDataSize != visionDataSize) {
            lastVisionDataSize = visionDataSize;
            Logger::log(NK_INFO,
                ("Vision Data Offset[" + std::to_string(i - 1) + "]: " + std::to_string(w1.nVisionDataOffset) +
                    " Vision Data Offset[" + std::to_string(i) + "]: " + std::to_string(w2.nVisionDataOffset) +
                    " Difference : " + std::to_string(lastVisionDataSize) + " Count: " + std::to_string(count))
                    .c_str());
            if (visionDataOffsetCounts.contains(visionDataSize)) {
                const int cur = visionDataOffsetCounts[visionDataSize];
                visionDataOffsetCounts[visionDataSize] = cur + 1;
            } else {
                visionDataOffsetCounts[visionDataSize] = 1;
            }
            count = 1;
        } else {
            count++;
        }
    }
    const int finalVisionDataSize = airg->reasoningGrid->m_pVisibilityData.size() -
        airg->reasoningGrid->m_WaypointList[airg->reasoningGrid->m_WaypointList.size() - 1].nVisionDataOffset;
    Logger::log(NK_DEBUG,
        ("Vision Data Offset[" + std::to_string(airg->reasoningGrid->m_WaypointList.size() - 1) + "]: " +
            std::to_string(
                airg->reasoningGrid->m_WaypointList[airg->reasoningGrid->m_WaypointList.size() - 1].nVisionDataOffset) +
            " Max Visibility: " + std::to_string(airg->reasoningGrid->m_pVisibilityData.size()) +
            " Difference : " + std::to_string(finalVisionDataSize))
            .c_str());
    total += finalVisionDataSize;
    Logger::log(NK_DEBUG,
        ("Total: " + std::to_string(total) +
            " Max Visibility: " + std::to_string(airg->reasoningGrid->m_pVisibilityData.size()))
            .c_str());
    Logger::log(NK_DEBUG, "Visibility data offset map:");
    for (const auto& pair : visionDataOffsetCounts) {
        VisionData visionData = VisionData::GetVisionDataType(pair.first);
        Logger::log(NK_DEBUG,
            ("Offset difference: " + std::to_string(pair.first) + " Color: " + visionData.getName() +
                " Count: " + std::to_string(pair.second))
                .c_str());
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
    msg = "Finished loading Airg in ";
    msg += std::to_string(duration.count());
    msg += " seconds";
    Logger::log(NK_INFO, msg.data());
    Logger::log(NK_INFO,
        ("Waypoint count: " + std::to_string(airg->reasoningGrid->m_WaypointList.size()) + ", Visibility Data size: " +
            std::to_string(airg->reasoningGrid->m_pVisibilityData.size()) + ", Visibility Data points per waypoint: " +
            std::to_string(static_cast<double>(airg->reasoningGrid->m_pVisibilityData.size()) /
                static_cast<double>(airg->reasoningGrid->m_WaypointList.size())))
            .c_str());
    Logger::log(NK_INFO,
        ("Airg properties: fGridSpacing: " + std::to_string(airg->reasoningGrid->m_Properties.fGridSpacing) +
            " nGridWidth: " + std::to_string(airg->reasoningGrid->m_Properties.nGridWidth) +
            " nVisibilityRange: " + std::to_string(airg->reasoningGrid->m_Properties.nVisibilityRange) +
            " vMin.x: " + std::to_string(airg->reasoningGrid->m_Properties.vMin.x) +
            " vMin.y: " + std::to_string(airg->reasoningGrid->m_Properties.vMin.y) +
            " vMin.z: " + std::to_string(airg->reasoningGrid->m_Properties.vMin.z) +
            " vMax.x: " + std::to_string(airg->reasoningGrid->m_Properties.vMax.x) +
            " vMax.y: " + std::to_string(airg->reasoningGrid->m_Properties.vMax.y) +
            " vMax.z: " + std::to_string(airg->reasoningGrid->m_Properties.vMax.z))
            .c_str());
    airg->state.loading = false;
    airg->state.loaded = true;
    airgDirty = true;
    airgDirty = true;
    Grid::getInstance().loadBoundsFromAirg();
    Menu::updateMenuState();
}

void Airg::updateAirgDialogControls(wxDialog* dialog) {
    auto* picker = static_cast<FilteredListPicker*>(dialog->FindWindow(IDC_COMBOBOX_AIRG));
    std::vector<std::pair<std::string, std::string>> entries(airgHashIoiStringMap.begin(), airgHashIoiStringMap.end());
    std::ranges::sort(entries,
        [](const auto& a, const auto& b) { return a.second != b.second ? a.second < b.second : a.first < b.first; });
    std::vector<std::string> items;
    items.reserve(entries.size());
    for (const auto& [hash, ioiString] : entries) {
        items.push_back(Rpkg::displayName(hash, ioiString));
    }
    picker->setItems(std::move(items));
}

bool Airg::extractAirgFromRpkgs(const std::string& hash) {
    if (Rpkg::extractResourcesFromRpkgs({hash}, AIRG)) {
        return false;
    }
    const std::string fileName =
        (std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "airg" / (hash + ".AIRG")).string();
    Logger::log(NK_INFO, ("Loading airg from file: " + fileName).c_str());
    Airg& airg = getInstance();
    if (!airg.loadAirgFromFile(fileName)) {
        return false;
    }
    airg.source = FileSource::rpkg(hash);
    return true;
}

void Airg::showExtractAirgDialog() {
    if (hExtractAirgDialog) {
        hExtractAirgDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Airg from resource package", wxDefaultPosition,
        wxSize(750, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hExtractAirgDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_AIRG);
    updateAirgDialogControls(dialog);
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Airg");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(
        new wxStaticText(dialog, wxID_ANY, "Airg file in resource packages (Rpkg) to extract and load"), 0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [dialog, picker](wxCommandEvent&) {
        selectedRpkgAirg = picker->getSelection();
        for (auto& [hash, ioiString] : airgHashIoiStringMap) {
            if (hash == selectedRpkgAirg) {
                getInstance().loadedAirgText = hash;
            } else if (ioiString == selectedRpkgAirg) {
                getInstance().loadedAirgText = ioiString;
            } else {
                continue;
            }
            extractAirgFromRpkgs(hash);
        }
        dialog->Close();
    });
    cancel->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) { dialog->Close(); });
    picker->onActivate([open] {
        wxCommandEvent clickEvent(wxEVT_BUTTON, open->GetId());
        clickEvent.SetEventObject(open);
        open->ProcessWindowEvent(clickEvent);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hExtractAirgDialog == dialog) {
            hExtractAirgDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

bool Airg::loadFromAbsolutionLevel() {
    const Scene& scene = Scene::getInstance();
    const NavKitSettings& settings = NavKitSettings::getInstance();
    if (scene.game != Scene::GAME_HMA || !settings.hasAbsolutionFolder()) {
        return false;
    }
    try {
        const std::vector<AbsolutionResources::LevelResource> found = AbsolutionResources::findLevelResources(
            std::filesystem::u8path(settings.absolutionFolder), "AIRG", AbsolutionLevel::levelLibrary(scene.meshes));
        if (found.empty()) {
            Logger::log(NK_WARN, "Found no Airg of the scene's level in the Hitman: Absolution install.");
            return false;
        }
        std::vector<ReasoningGrid> grids;
        for (const AbsolutionResources::LevelResource& resource : found) {
            grids.emplace_back().readAirg(AbsolutionResources::extractResource(
                resource, std::filesystem::u8path(settings.outputFolder) / "airg"));
        }
        auto grid = std::make_unique<ReasoningGrid>(ReasoningGrid::fromAbsolution(grids));
        Logger::log(NK_INFO, "Made a HITMAN 3 Airg with %zu waypoints from the %zu Airgs of Hitman: Absolution's %s.",
            grid->m_WaypointList.size(), grids.size(), found.front().level.c_str());
        state.loaded = false;
        delete reasoningGrid;
        reasoningGrid = grid.release();
        selectedWaypointIndex = -1;
        source = FileSource::generated();
        loadedAirgText = found.front().level + " (Hitman: Absolution)";
        Grid::getInstance().saveSpacing(reasoningGrid->m_Properties.fGridSpacing);
        state.loaded = true;
        airgDirty = true;
        Menu::updateMenuState();
        return true;
    } catch (const std::exception& error) {
        Logger::log(NK_WARN, "Could not read the level's Airgs from the Hitman: Absolution install: %s", error.what());
        return false;
    }
}

void Airg::handleOpenAirgOfAbsolutionLevel(const bool orBuild) {
    backgroundWorker.emplace([this, orBuild] {
        if (!loadFromAbsolutionLevel() && orBuild) {
            buildNow();
        }
    });
}

bool Airg::extractAirgFromAbsolution(const AbsolutionResources::LevelResource& resource) {
    std::filesystem::path airgPath;
    try {
        airgPath = AbsolutionResources::extractResource(
            resource, std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "airg");
    } catch (const std::exception& e) {
        ErrorHandler::openErrorDialog("Error extracting Airg " + resource.displayName() + ": " + e.what());
        Logger::log(NK_ERROR, ("Error extracting Airg " + resource.displayName() + ": " + e.what()).c_str());
        return false;
    }
    Airg& airg = getInstance();
    airg.loadedAirgText = resource.displayName();
    return airg.loadAirgFromFile(airgPath.string());
}

void Airg::showOpenAirgFromAbsolutionDialog() {
    if (hAbsolutionAirgDialog) {
        hAbsolutionAirgDialog->Raise();
        return;
    }
    const std::string& absolutionFolder = NavKitSettings::getInstance().absolutionFolder;
    if (absolutionFolder.empty()) {
        ErrorHandler::openErrorDialog("Set the Absolution Directory in NavKit Settings to open its Airgs.");
        return;
    }
    try {
        absolutionAirgs = AbsolutionResources::findReasoningGrids(std::filesystem::u8path(absolutionFolder));
    } catch (const std::exception& e) {
        ErrorHandler::openErrorDialog("Error finding Absolution Airgs: " + std::string(e.what()));
        Logger::log(NK_ERROR, "Error finding Absolution Airgs: %s", e.what());
        return;
    }
    Logger::log(NK_INFO, "Found %zu Absolution Airgs.", absolutionAirgs.size());
    if (absolutionAirgs.empty()) {
        ErrorHandler::openErrorDialog("Found no Airgs in the Absolution folder: " + absolutionFolder);
        return;
    }

    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Airg from Hitman: Absolution", wxDefaultPosition,
        wxSize(600, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hAbsolutionAirgDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_ABSOLUTION_AIRG);
    std::vector<std::string> items;
    items.reserve(absolutionAirgs.size());
    for (const AbsolutionResources::LevelResource& resource : absolutionAirgs) {
        items.push_back(resource.displayName());
    }
    picker->setItems(std::move(items));
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Airg");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(new wxStaticText(dialog, wxID_ANY, "Absolution level AI grid (Airg) to extract and load"), 0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [dialog, picker](wxCommandEvent&) {
        const std::string selection = picker->getSelection();
        for (const AbsolutionResources::LevelResource& resource : absolutionAirgs) {
            if (resource.displayName() == selection) {
                extractAirgFromAbsolution(resource);
                break;
            }
        }
        dialog->Close();
    });
    cancel->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) { dialog->Close(); });
    picker->onActivate([open] {
        wxCommandEvent clickEvent(wxEVT_BUTTON, open->GetId());
        clickEvent.SetEventObject(open);
        open->ProcessWindowEvent(clickEvent);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hAbsolutionAirgDialog == dialog) {
            hAbsolutionAirgDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}
