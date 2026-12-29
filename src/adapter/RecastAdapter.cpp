#include "../../include/NavKit/adapter/RecastAdapter.h"

#include <DetourCommon.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/model/ReasoningGrid.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/InputHandler.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/util/Math.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/model/InputGeometry.h"
#include "../../include/NavWeakness/NavPower.h"
#include <wx/button.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/checkbox.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <cfloat>
#include <iomanip>
#include <queue>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <sstream>

#include "../../include/NavKit/module/ProjectSettings.h"
#include <glm/gtc/matrix_transform.hpp>

namespace {
    constexpr int MAX_BUDGET_PATH_POLYS = 128;

    /// True when endRef can be reached from startRef and the walked distance between the two positions is at most
    /// maxDistance. The walked distance is the length of the string-pulled (funnel) path along the cheapest
    /// corridor, not the search cost: the search accumulates costs between portal edge midpoints, which walks
    /// farther than the actual route through large polygons. A single polygon can hold two positions arbitrarily far
    /// apart, so positions in the same polygon are measured by their straight distance. Pass FLT_MAX for no limit.
    bool isReachableWithinDistance(const dtNavMeshQuery* navQuery, const dtPolyRef startRef, const dtPolyRef endRef,
        const float* startPos, const float* endPos, const dtQueryFilter* queryFilter, const float maxDistance) {
        // Allows for floating-point precision differences when comparing diagonal grid distances.
        constexpr float distanceEpsilon = 0.01f;
        const bool limited = maxDistance < FLT_MAX;
        if (startRef == endRef) {
            return !limited || dtVdist(startPos, endPos) <= maxDistance + distanceEpsilon;
        }

        dtPolyRef path[MAX_BUDGET_PATH_POLYS];
        int pathCount = 0;
        if (const dtStatus status = navQuery->findPath(
                startRef, endRef, startPos, endPos, queryFilter, path, &pathCount, MAX_BUDGET_PATH_POLYS);
            dtStatusFailed(status) || pathCount == 0 || path[pathCount - 1] != endRef) {
            return false;
        }
        if (!limited) {
            return true;
        }

        const int maxStraightPoints = (pathCount + 2) * 2 + 1;
        std::vector<float> straightPath(static_cast<size_t>(maxStraightPoints) * 3);
        int straightCount = 0;
        if (const dtStatus status = navQuery->findStraightPath(startPos, endPos, path, pathCount, straightPath.data(),
                nullptr, nullptr, &straightCount, maxStraightPoints);
            dtStatusFailed(status) || straightCount < 2) {
            return false;
        }
        float walkedDistance = 0.0f;
        for (int i = 0; i < straightCount - 1; ++i) {
            walkedDistance += dtVdist(&straightPath[i * 3], &straightPath[(i + 1) * 3]);
        }
        return walkedDistance <= maxDistance + distanceEpsilon;
    }
} // namespace

RecastAdapter::RecastAdapter() {
    buildContext = new rcContext();
    tileMesh = new RecastNavKitTileMesh();
    tileMesh->setContext(buildContext);
    inputGeom = new InputGeometry();
    filter = new dtQueryFilter();
    filter->setIncludeFlags(RECAST_POLYFLAGS_ALL ^ RECAST_POLYFLAGS_DISABLED);
    filter->setExcludeFlags(0);
    filter->setAreaCost(RECAST_POLYAREA_GROUND, 1.0f);
    filter->setAreaCost(RECAST_POLYAREA_WATER, 10000.0f);
    filter->setAreaCost(RECAST_POLYAREA_ROAD, 1.0f);
    filter->setAreaCost(RECAST_POLYAREA_DOOR, 1.0f);
    filter->setAreaCost(RECAST_POLYAREA_GRASS, 2.0f);
    filter->setAreaCost(RECAST_POLYAREA_JUMP, 1.5f);
    filter->setAreaCost(RECAST_POLYAREA_BRIDGE_PAD, 1.0f);
    filter->setAreaCost(RECAST_POLYAREA_STAIRS, 1.0f);
    filterWithExcluded = new dtQueryFilter();
    filterWithExcluded->setIncludeFlags(RECAST_POLYFLAGS_ALL);
    filterWithExcluded->setExcludeFlags(0);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_GROUND, 1.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_WATER, 10000.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_ROAD, 1.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_DOOR, 1.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_GRASS, 2.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_JUMP, 1.5f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_BRIDGE_PAD, 1.0f);
    filterWithExcluded->setAreaCost(RECAST_POLYAREA_STAIRS, 1.0f);
    markerPositionSet = false;
    markerPosition[0] = 0;
    markerPosition[1] = 0;
    markerPosition[2] = 0;
}

wxDialog* RecastAdapter::hRecastDialog = nullptr;

static std::string formatRecastFloat(const float val, const int precision) {
    std::stringstream ss;
    ss << std::fixed << std::setprecision(precision) << val;
    return ss.str();
}

static void updateRecastDialogControls(wxDialog* dialog) {
    const RecastAdapter& adapter = RecastAdapter::getInstance();
    RecastNavKitTileMesh* tileMesh = adapter.tileMesh;
    if (!tileMesh) {
        return;
    }

    auto set_slider = [&](const int sliderId, const int textId, const float value, const float min_val,
                          const float step, const int num_steps, const int precision) {
        const int pos = static_cast<int>((value - min_val) / step);
        auto* slider = static_cast<wxSlider*>(dialog->FindWindow(sliderId));
        slider->SetRange(0, num_steps);
        slider->SetValue(std::clamp(pos, 0, num_steps));
        dialog->FindWindow(textId)->SetLabel(formatRecastFloat(value, precision));
    };

    set_slider(IDC_SLIDER_CELL_SIZE, IDC_STATIC_CELL_SIZE_VAL, tileMesh->cellSize, 0.01f, 0.01f, 39, 2);
    // Range: 0.01 to 0.40
    set_slider(IDC_SLIDER_CELL_HEIGHT, IDC_STATIC_CELL_HEIGHT_VAL, tileMesh->cellHeight, 0.01f, 0.01f, 39, 2);
    // Range: 0.01 to 0.40

    set_slider(IDC_SLIDER_AGENT_HEIGHT, IDC_STATIC_AGENT_HEIGHT_VAL, tileMesh->agentHeight, 0.1f, 0.01f, 490, 2);
    // Range: 0.1 to 5.0
    set_slider(IDC_SLIDER_AGENT_RADIUS, IDC_STATIC_AGENT_RADIUS_VAL, tileMesh->agentRadius, 0.0f, 0.01f, 200, 2);
    // Range: 0.0 to 2.0
    set_slider(IDC_SLIDER_AGENT_MAX_CLIMB, IDC_STATIC_AGENT_MAX_CLIMB_VAL, tileMesh->agentMaxClimb, 0.0f, 0.01f, 500,
        2); // Range: 0.0 to 5.0
    set_slider(IDC_SLIDER_AGENT_MAX_SLOPE, IDC_STATIC_AGENT_MAX_SLOPE_VAL, tileMesh->agentMaxSlope, 0.0f, 1.0f, 90,
        0); // Range: 0 to 90

    set_slider(IDC_SLIDER_REGION_MIN_SIZE, IDC_STATIC_REGION_MIN_SIZE_VAL, tileMesh->regionMinSize, 0.0f, 1.0f, 150,
        0); // Range: 0 to 150
    set_slider(IDC_SLIDER_REGION_MERGE_SIZE, IDC_STATIC_REGION_MERGE_SIZE_VAL, tileMesh->regionMergeSize, 0.0f, 1.0f,
        150, 0); // Range: 0 to 150

    set_slider(IDC_SLIDER_POLY_MAX_EDGE_LEN, IDC_STATIC_POLY_MAX_EDGE_LEN_VAL, tileMesh->edgeMaxLen, 0.0f, 1.0f, 50,
        1); // Range: 0.0 to 50.0
    set_slider(IDC_SLIDER_POLY_MAX_EDGE_ERR, IDC_STATIC_POLY_MAX_EDGE_ERR_VAL, tileMesh->edgeMaxError, 0.1f, 0.1f, 29,
        2); // Range: 0.1 to 3.0
    set_slider(IDC_SLIDER_POLY_VERTS_PER_POLY, IDC_STATIC_POLY_VERTS_PER_POLY_VAL, tileMesh->vertsPerPoly, 3.0f, 1.0f,
        3, 0); // Range: 3 to 6, the most Detour allows

    set_slider(IDC_SLIDER_DETAIL_SAMPLE_DIST, IDC_STATIC_DETAIL_SAMPLE_DIST_VAL, tileMesh->detailSampleDist, 0.0f, 1.0f,
        16, 1); // Range: 0.0 to 16.0
    set_slider(IDC_SLIDER_DETAIL_SAMPLE_MAX_ERR, IDC_STATIC_DETAIL_SAMPLE_MAX_ERR_VAL, tileMesh->detailSampleMaxError,
        0.0f, 1.0f, 16, 1); // Range: 0.0 to 16.0

    set_slider(IDC_SLIDER_TILING_TILE_SIZE, IDC_STATIC_TILING_TILE_SIZE_VAL, tileMesh->tileSize, 16.0f, 16.0f, 15,
        0); // Range: 16 to 256

    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_PARTITION_WATERSHED))
        ->SetValue(tileMesh->partitionType == RecastPartitionType::Watershed);
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_PARTITION_MONOTONE))
        ->SetValue(tileMesh->partitionType == RecastPartitionType::Monotone);
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_PARTITION_LAYERS))
        ->SetValue(tileMesh->partitionType == RecastPartitionType::Layers);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_FILTER_LOW_HANGING))
        ->SetValue(tileMesh->filterLowHangingObstacles);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_FILTER_LEDGE_SPANS))->SetValue(tileMesh->filterLedgeSpans);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_FILTER_WALKABLE_LOW))
        ->SetValue(tileMesh->filterWalkableLowHeightSpans);

    if (tileMesh->getInputGeom()) {
        const float* bmin = tileMesh->getInputGeom()->getNavMeshBoundsMin();
        const float* bmax = tileMesh->getInputGeom()->getNavMeshBoundsMax();
        const auto [tw, th] = tileMesh->tileGrid(bmin, bmax);
        tileMesh->updateTileLimits(bmin, bmax);
        dialog->FindWindow(IDC_STATIC_TILING_INFO_TILES)->SetLabel(wxString::Format("Tiles: %d x %d", tw, th));
        dialog->FindWindow(IDC_STATIC_TILING_INFO_MAX_TILES)
            ->SetLabel(wxString::Format("Max Tiles: %d", tileMesh->maxTiles));
        dialog->FindWindow(IDC_STATIC_TILING_INFO_MAX_POLYS)
            ->SetLabel(wxString::Format("Max Polys: %d", tileMesh->maxPolysPerTile));
    } else {
        dialog->FindWindow(IDC_STATIC_TILING_INFO_TILES)->SetLabel("Tiles: N/A");
        dialog->FindWindow(IDC_STATIC_TILING_INFO_MAX_TILES)->SetLabel("Max Tiles: N/A");
        dialog->FindWindow(IDC_STATIC_TILING_INFO_MAX_POLYS)->SetLabel("Max Polys: N/A");
    }
}

void RecastAdapter::showRecastDialog() {
    if (hRecastDialog) {
        hRecastDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Recast Properties", wxDefaultPosition, wxSize(420, 760));
    hRecastDialog = dialog;
    auto* scroll = new wxScrolledWindow(dialog);
    scroll->SetScrollRate(0, 12);
    auto* content = new wxBoxSizer(wxVERTICAL);
    struct SliderRow {
        int id;
        int labelId;
        const char* name;
        float min;
        float step;
        int max;
        int precision;
    };
    const std::array<SliderRow, 14> sliderRows = {{
        {IDC_SLIDER_CELL_SIZE, IDC_STATIC_CELL_SIZE_VAL, "Cell Size:", 0.01f, 0.01f, 39, 2},
        {IDC_SLIDER_CELL_HEIGHT, IDC_STATIC_CELL_HEIGHT_VAL, "Cell Height:", 0.01f, 0.01f, 39, 2},
        {IDC_SLIDER_AGENT_HEIGHT, IDC_STATIC_AGENT_HEIGHT_VAL, "Agent Height:", 0.1f, 0.01f, 490, 2},
        {IDC_SLIDER_AGENT_RADIUS, IDC_STATIC_AGENT_RADIUS_VAL, "Agent Radius:", 0.0f, 0.01f, 200, 2},
        {IDC_SLIDER_AGENT_MAX_CLIMB, IDC_STATIC_AGENT_MAX_CLIMB_VAL, "Max Climb:", 0.0f, 0.01f, 500, 2},
        {IDC_SLIDER_AGENT_MAX_SLOPE, IDC_STATIC_AGENT_MAX_SLOPE_VAL, "Max Slope:", 0.0f, 1.0f, 90, 0},
        {IDC_SLIDER_REGION_MIN_SIZE, IDC_STATIC_REGION_MIN_SIZE_VAL, "Min Region Size:", 0.0f, 1.0f, 150, 0},
        {IDC_SLIDER_REGION_MERGE_SIZE, IDC_STATIC_REGION_MERGE_SIZE_VAL, "Merged Size:", 0.0f, 1.0f, 150, 0},
        {IDC_SLIDER_POLY_MAX_EDGE_LEN, IDC_STATIC_POLY_MAX_EDGE_LEN_VAL, "Max Edge Len:", 0.0f, 1.0f, 50, 1},
        {IDC_SLIDER_POLY_MAX_EDGE_ERR, IDC_STATIC_POLY_MAX_EDGE_ERR_VAL, "Max Edge Err:", 0.1f, 0.1f, 29, 2},
        {IDC_SLIDER_POLY_VERTS_PER_POLY, IDC_STATIC_POLY_VERTS_PER_POLY_VAL, "Verts Per Poly:", 3.0f, 1.0f, 3, 0},
        {IDC_SLIDER_DETAIL_SAMPLE_DIST, IDC_STATIC_DETAIL_SAMPLE_DIST_VAL, "Sample Dist:", 0.0f, 1.0f, 16, 1},
        {IDC_SLIDER_DETAIL_SAMPLE_MAX_ERR, IDC_STATIC_DETAIL_SAMPLE_MAX_ERR_VAL, "Max Sample Err:", 0.0f, 1.0f, 16, 1},
        {IDC_SLIDER_TILING_TILE_SIZE, IDC_STATIC_TILING_TILE_SIZE_VAL, "Tile Size:", 16.0f, 16.0f, 15, 0},
    }};
    for (const SliderRow& row : sliderRows) {
        if (row.id == wxID_NONE) {
            continue;
        }
        auto* line = new wxBoxSizer(wxHORIZONTAL);
        line->Add(new wxStaticText(scroll, wxID_ANY, row.name), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        line->Add(new wxSlider(scroll, row.id, 0, 0, row.max), 1, wxEXPAND | wxRIGHT, 6);
        line->Add(new wxStaticText(scroll, row.labelId, ""), 0, wxALIGN_CENTER_VERTICAL);
        content->Add(line, 0, wxEXPAND | wxALL, 5);
    }
    content->Add(new wxStaticText(scroll, wxID_ANY, "Partitioning"), 0, wxTOP | wxLEFT, 6);
    auto* partition = new wxBoxSizer(wxHORIZONTAL);
    partition->Add(new wxRadioButton(scroll, IDC_RADIO_PARTITION_WATERSHED, "Watershed", wxDefaultPosition,
                       wxDefaultSize, wxRB_GROUP),
        0, wxRIGHT, 12);
    partition->Add(new wxRadioButton(scroll, IDC_RADIO_PARTITION_MONOTONE, "Monotone"), 0, wxRIGHT, 12);
    partition->Add(new wxRadioButton(scroll, IDC_RADIO_PARTITION_LAYERS, "Layers"));
    content->Add(partition, 0, wxALL, 6);
    content->Add(new wxStaticText(scroll, wxID_ANY, "Filtering"), 0, wxTOP | wxLEFT, 6);
    content->Add(new wxCheckBox(scroll, IDC_CHECK_FILTER_LOW_HANGING, "Low Hanging Obstacles"), 0, wxALL, 4);
    content->Add(new wxCheckBox(scroll, IDC_CHECK_FILTER_LEDGE_SPANS, "Ledge Spans"), 0, wxALL, 4);
    content->Add(new wxCheckBox(scroll, IDC_CHECK_FILTER_WALKABLE_LOW, "Walkable Low Height Spans"), 0, wxALL, 4);
    content->Add(new wxStaticText(scroll, IDC_STATIC_TILING_INFO_TILES, ""), 0, wxALL, 4);
    content->Add(new wxStaticText(scroll, IDC_STATIC_TILING_INFO_MAX_TILES, ""), 0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
    content->Add(new wxStaticText(scroll, IDC_STATIC_TILING_INFO_MAX_POLYS, ""), 0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    auto* outer = new wxBoxSizer(wxVERTICAL);
    scroll->SetSizer(content);
    scroll->FitInside();
    outer->Add(scroll, 1, wxEXPAND | wxALL, 6);
    outer->Add(reset, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    dialog->SetSizer(outer);
    updateRecastDialogControls(dialog);

    for (const SliderRow& row : sliderRows) {
        dialog->Bind(
            wxEVT_SLIDER,
            [dialog, id = row.id](wxCommandEvent& event) {
                RecastNavKitTileMesh* tileMesh = getInstance().tileMesh;
                const int pos = event.GetInt();
                bool updateTiling = false;
                auto updateFloat = [pos, dialog](float& value, const float minimum, const float step, const int labelId,
                                       const int precision) {
                    value = minimum + static_cast<float>(pos) * step;
                    dialog->FindWindow(labelId)->SetLabel(formatRecastFloat(value, precision));
                };
                auto updateInt = [pos, dialog](float& value, const int minimum, const int step, const int labelId) {
                    value = static_cast<float>(minimum + pos * step);
                    dialog->FindWindow(labelId)->SetLabel(std::to_string(static_cast<int>(value)));
                };
                switch (id) {
                case IDC_SLIDER_CELL_SIZE:
                    updateFloat(tileMesh->cellSize, 0.01f, 0.01f, IDC_STATIC_CELL_SIZE_VAL, 2);
                    updateTiling = true;
                    break;
                case IDC_SLIDER_CELL_HEIGHT:
                    updateFloat(tileMesh->cellHeight, 0.01f, 0.01f, IDC_STATIC_CELL_HEIGHT_VAL, 2);
                    break;
                case IDC_SLIDER_AGENT_HEIGHT:
                    updateFloat(tileMesh->agentHeight, 0.1f, 0.01f, IDC_STATIC_AGENT_HEIGHT_VAL, 2);
                    break;
                case IDC_SLIDER_AGENT_RADIUS:
                    updateFloat(tileMesh->agentRadius, 0.0f, 0.01f, IDC_STATIC_AGENT_RADIUS_VAL, 2);
                    break;
                case IDC_SLIDER_AGENT_MAX_CLIMB:
                    updateFloat(tileMesh->agentMaxClimb, 0.0f, 0.01f, IDC_STATIC_AGENT_MAX_CLIMB_VAL, 2);
                    break;
                case IDC_SLIDER_AGENT_MAX_SLOPE:
                    updateInt(tileMesh->agentMaxSlope, 0, 1, IDC_STATIC_AGENT_MAX_SLOPE_VAL);
                    break;
                case IDC_SLIDER_REGION_MIN_SIZE:
                    updateInt(tileMesh->regionMinSize, 0, 1, IDC_STATIC_REGION_MIN_SIZE_VAL);
                    break;
                case IDC_SLIDER_REGION_MERGE_SIZE:
                    updateInt(tileMesh->regionMergeSize, 0, 1, IDC_STATIC_REGION_MERGE_SIZE_VAL);
                    break;
                case IDC_SLIDER_POLY_MAX_EDGE_LEN:
                    updateFloat(tileMesh->edgeMaxLen, 0.0f, 1.0f, IDC_STATIC_POLY_MAX_EDGE_LEN_VAL, 1);
                    break;
                case IDC_SLIDER_POLY_MAX_EDGE_ERR:
                    updateFloat(tileMesh->edgeMaxError, 0.1f, 0.1f, IDC_STATIC_POLY_MAX_EDGE_ERR_VAL, 2);
                    break;
                case IDC_SLIDER_POLY_VERTS_PER_POLY:
                    updateInt(tileMesh->vertsPerPoly, 3, 1, IDC_STATIC_POLY_VERTS_PER_POLY_VAL);
                    break;
                case IDC_SLIDER_DETAIL_SAMPLE_DIST:
                    updateFloat(tileMesh->detailSampleDist, 0.0f, 1.0f, IDC_STATIC_DETAIL_SAMPLE_DIST_VAL, 1);
                    break;
                case IDC_SLIDER_DETAIL_SAMPLE_MAX_ERR:
                    updateFloat(tileMesh->detailSampleMaxError, 0.0f, 1.0f, IDC_STATIC_DETAIL_SAMPLE_MAX_ERR_VAL, 1);
                    break;
                case IDC_SLIDER_TILING_TILE_SIZE:
                    updateInt(tileMesh->tileSize, 16, 16, IDC_STATIC_TILING_TILE_SIZE_VAL);
                    updateTiling = true;
                    break;
                default:
                    break;
                }
                if (updateTiling) {
                    updateRecastDialogControls(dialog);
                }
                getInstance().saveSettings();
            },
            row.id);
    }
    dialog->Bind(wxEVT_RADIOBUTTON, [](wxCommandEvent& event) {
        auto* tileMesh = getInstance().tileMesh;
        if (event.GetId() == IDC_RADIO_PARTITION_WATERSHED) {
            tileMesh->partitionType = RecastPartitionType::Watershed;
        } else if (event.GetId() == IDC_RADIO_PARTITION_MONOTONE) {
            tileMesh->partitionType = RecastPartitionType::Monotone;
        } else {
            tileMesh->partitionType = RecastPartitionType::Layers;
        }
        getInstance().saveSettings();
    });
    dialog->Bind(wxEVT_CHECKBOX, [](wxCommandEvent& event) {
        const bool checked = event.IsChecked();
        auto* tileMesh = getInstance().tileMesh;
        if (event.GetId() == IDC_CHECK_FILTER_LOW_HANGING) {
            tileMesh->filterLowHangingObstacles = checked;
        } else if (event.GetId() == IDC_CHECK_FILTER_LEDGE_SPANS) {
            tileMesh->filterLedgeSpans = checked;
        } else {
            tileMesh->filterWalkableLowHeightSpans = checked;
        }
        getInstance().saveSettings();
    });
    reset->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) {
        getInstance().resetSettings();
        updateRecastDialogControls(dialog);
        getInstance().saveSettings();
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent& event) {
        if (hRecastDialog == dialog) {
            hRecastDialog = nullptr;
        }
        event.Skip();
    });
    dialog->CentreOnParent();
    dialog->Show();
}

bool RecastAdapter::loadInputGeom(const std::string& fileName) const {
    return inputGeom->load(fileName);
}

bool RecastAdapter::loadInputGeom(const SceneGeometry& geometry) const {
    return inputGeom->load(geometry);
}

void RecastAdapter::setMeshBBox(const float* bBoxMin, const float* bBoxMax) const {
    if (inputGeom == nullptr) {
        return;
    }
    inputGeom->setNavMeshBounds(bBoxMin, bBoxMax);
    tileMesh->updateTileLimits(bBoxMin, bBoxMax);
}

const float* RecastAdapter::getBBoxMin() const {
    return inputGeom->getNavMeshBoundsMin();
}

const float* RecastAdapter::getBBoxMax() const {
    return inputGeom->getNavMeshBoundsMax();
}

std::pair<int, int> RecastAdapter::getGridSize() const {
    const float* bmin = inputGeom->getNavMeshBoundsMin();
    const float* bmax = inputGeom->getNavMeshBoundsMax();
    int gw = 0, gh = 0;
    rcCalcGridSize(bmin, bmax, tileMesh->cellSize, &gw, &gh);
    return {gw, gh};
}

void RecastAdapter::setSceneBBoxToMesh() const {
    if (!inputGeom || !inputGeom->getMesh()) {
        return;
    }
    float meshBMin[3], meshBMax[3];
    rcCalcBounds(inputGeom->getMesh()->getVerts(), inputGeom->getMesh()->getVertCount(), meshBMin, meshBMax);
    const float pos[3] = {
        (meshBMin[0] + meshBMax[0]) / 2, (meshBMin[1] + meshBMax[1]) / 2, (meshBMin[2] + meshBMax[2]) / 2};
    const float scale[3] = {
        (meshBMax[0] - meshBMin[0]) * 1.1f, (meshBMax[1] - meshBMin[1]) * 1.1f, (meshBMax[2] - meshBMin[2]) * 1.1f};
    Scene& scene = Scene::getInstance();
    scene.setBBox(pos, scale);
    tileMesh->updateTileLimits(meshBMin, meshBMax);
}

void RecastAdapter::handleMeshChanged() const {
    tileMesh->setInputGeom(inputGeom);
    if (Scene::getInstance().includeBox.id == Json::PfBoxes::NO_INCLUDE_BOX_FOUND) {
        setSceneBBoxToMesh();
    }
}

void RecastAdapter::resetMesh() {
    auto* emptyGeom = new InputGeometry();
    // The bounds are the scene's, which stays loaded.
    emptyGeom->setNavMeshBounds(inputGeom->getNavMeshBoundsMin(), inputGeom->getNavMeshBoundsMax());
    delete inputGeom;
    inputGeom = emptyGeom;
    tileMesh->setInputGeom(inputGeom);
    selectedObject = "";
    markerPositionSet = false;
    pfSeedPointAreas.clear();
}

bool RecastAdapter::handleBuild() const {
    return tileMesh->build();
}

void RecastAdapter::setNavMesh(dtNavMesh* navMesh) const {
    tileMesh->setNavMesh(navMesh);
}

void RecastAdapter::resetSettings() const {
    tileMesh->resetSettings();
}

void RecastAdapter::renderRecastNavmesh(const bool useAirgColors) const {
    const dtNavMesh* mesh = tileMesh->getNavMesh();
    if (!mesh) {
        return;
    }
    dtNavMeshQuery* navQuery = tileMesh->getNavMeshQuery();
    for (int tileIndex = 0; tileIndex < mesh->getMaxTiles(); tileIndex++) {
        const dtMeshTile* tile = mesh->getTile(tileIndex);
        if (!tile || !tile->header) {
            continue;
        }
        const Vec3 redColor = {0.8, 0.0, 0.0};
        const Vec3 purpleColor = {0.8, 0.0, 0.8};
        const Vec3 color = useAirgColors ? redColor : purpleColor;
        const Vec3 min{tile->header->bmin[0], tile->header->bmin[1], tile->header->bmin[2]};
        const Vec3 max{tile->header->bmax[0], tile->header->bmax[1], tile->header->bmax[2]};
        Renderer& renderer = Renderer::getInstance();
        Vec3 camPos{renderer.cameraPos[0], renderer.cameraPos[1], renderer.cameraPos[2]};

        const float distance = camPos.DistanceTo((min + max) / 2);
        if (distance > 100) {
            continue;
        }
        const Vec3 tileCorners[] = {{min.X, 0, min.Z}, {max.X, 0, min.Z}, {max.X, 0, max.Z}, {min.X, 0, max.Z}};
        for (int i = 0; i < 4; ++i) {
            drawLine(tileCorners[i], tileCorners[(i + 1) % 4], renderer.shader, renderer.view, renderer.projection,
                color, 0.6f);
        }
        renderer.drawText(std::to_string(tileIndex + 1), {min.X, 0, min.Z}, color);
        const Vec3 tealColor = {0.8, 0.0, 0.0};
        const Vec3 greyColor = {0.8, 0.8, 0.8};
        const Vec3 polyColor = useAirgColors ? tealColor : greyColor;
        for (int polyIndex = 0; polyIndex < tile->header->polyCount; polyIndex++) {
            const dtPolyRef polyRef = getPoly(tileIndex, polyIndex);
            auto edges = getEdges(navQuery, polyRef);
            for (int edgeIndex = 0; edgeIndex < 3; ++edgeIndex) {
                drawLine(edges[edgeIndex], edges[(edgeIndex + 1) % 3], renderer.shader, renderer.view,
                    renderer.projection, polyColor, 0.6f);
            }
            auto centroid = calculateCentroid(navQuery, polyRef);
            renderer.drawText("ref: " + std::to_string(polyRef) + " idx: " + std::to_string(polyIndex),
                {centroid.X, centroid.Y, centroid.Z}, color);
        }
    }
}

dtPolyRef RecastAdapter::getPoly(const int tileIndex, const int polyIndex) const {
    const dtNavMesh* mesh = tileMesh->getNavMesh();
    if (!mesh) {
        Logger::log(NK_ERROR, "getPoly: NavMesh is null.");
        return 0;
    }

    if (tileIndex < 0 || tileIndex >= mesh->getMaxTiles()) {
        Logger::log(NK_ERROR,
            ("getPoly: Invalid tileIndex " + std::to_string(tileIndex) +
                ". Max tiles: " + std::to_string(mesh->getMaxTiles()))
                .c_str());
        return 0;
    }

    const dtMeshTile* tile = mesh->getTile(tileIndex);
    if (!tile || !tile->header) {
        Logger::log(NK_WARN,
            ("getPoly: Tile at index " + std::to_string(tileIndex) + " is not valid or has no header.").c_str());
        return 0;
    }

    if (polyIndex < 0 || static_cast<unsigned int>(polyIndex) >= tile->header->polyCount) {
        Logger::log(NK_ERROR,
            ("getPoly: Invalid polyIndex " + std::to_string(polyIndex) + " for tile " + std::to_string(tileIndex) +
                ". Poly count: " + std::to_string(tile->header->polyCount))
                .c_str());
        return 0;
    }

    return mesh->encodePolyId(tile->salt, tileIndex, polyIndex);
}

dtStatus RecastAdapter::findNearestPoly(
    const float* recastPos, dtPolyRef* polyRef, float* nearestPt, const bool includeExcludedAreas = false) const {
    const dtNavMesh* navMesh = tileMesh->getNavMesh();
    const dtNavMeshQuery* navQuery = tileMesh->getNavMeshQuery();
    if (!navMesh) {
        return DT_FAILURE;
    }
    constexpr float halfExtents[3] = {2, 4, 2};
    if (navQuery) {
        const dtStatus result = navQuery->findNearestPoly(
            recastPos, halfExtents, includeExcludedAreas ? filterWithExcluded : filter, polyRef, nearestPt);
        return result;
    }
    return DT_FAILURE;
}

void RecastAdapter::findPfSeedPointAreas() {
    pfSeedPointAreas.clear();
    for (const auto& pfSeedPoint : Scene::getInstance().pfSeedPoints) {
        dtPolyRef pfSeedPointRef;
        const Vec3 recastPosVec3 =
            convertFromNavPowerToRecast({pfSeedPoint.pos.x, pfSeedPoint.pos.y, pfSeedPoint.pos.z});
        const float recastPos[3] = {recastPosVec3.X, recastPosVec3.Y, recastPosVec3.Z};
        const dtStatus result = findNearestPoly(recastPos, &pfSeedPointRef, nullptr, true);
        if (result == DT_SUCCESS) {
            if (!pfSeedPointRef) {
                Logger::log(NK_INFO, ("Polygon not found for PF Seed Point: " + pfSeedPoint.id).c_str());
                continue;
            }
            Logger::log(NK_INFO, ("Adding PF Seed Point poly ref: " + std::to_string(pfSeedPointRef)).c_str());
            pfSeedPointAreas.push_back(pfSeedPointRef);
        } else {
            Logger::log(NK_ERROR, ("Failed to find polygon for Seed point: " + std::to_string(pfSeedPointRef)).c_str());
        }
    }
}

void RecastAdapter::excludeNonReachableAreas() const {
    if (pfSeedPointAreas.empty()) {
        Logger::log(NK_INFO, "No PF Seed Points found. Skipping navmesh pruning.");
        return;
    }
    std::map<dtPolyRef, bool> pathFoundForPoly;
    const dtNavMesh* cmesh = tileMesh->getNavMesh();
    dtNavMesh* mesh = tileMesh->getNavMesh();
    constexpr RecastPolyFlags pruneFlagType = RECAST_POLYFLAGS_DISABLED;
    if (!mesh) {
        return;
    }
    std::vector<int> tilePolyCounts;
    for (int tileIndex = 0; tileIndex < mesh->getMaxTiles(); ++tileIndex) {
        const dtMeshTile* tile = cmesh->getTile(tileIndex);
        if (!tile || !tile->header || !tile->dataSize) {
            tilePolyCounts.push_back(0);
            continue;
        }
        tilePolyCounts.push_back(tile->header->polyCount);
    }
    int totalAreaCount = 0;
    for (const int count : tilePolyCounts) {
        totalAreaCount += count;
    }
    int validPathsFound = 0;
    // The exclusion boxes around the middle of a polygon.
    const std::vector<Json::PfBox>& exclusionBoxes = Scene::getInstance().exclusionBoxes;
    const auto boxesAround = [&](const dtMeshTile* tile, const dtPoly& poly) {
        Vec3 middle{0, 0, 0};
        for (int i = 0; i < poly.vertCount; ++i) {
            const float* vertex = &tile->verts[poly.verts[i] * 3];
            middle = middle + Vec3{vertex[0], vertex[1], vertex[2]};
        }
        middle = convertFromRecastToNavPower(middle / static_cast<float>(poly.vertCount));
        std::vector<size_t> boxes;
        for (size_t i = 0; i < exclusionBoxes.size(); ++i) {
            const Json::PfBox& box = exclusionBoxes[i];
            const Vec3 local = Math::rotatePoint(middle - Vec3{box.pos.x, box.pos.y, box.pos.z},
                {-box.rotation.x, -box.rotation.y, -box.rotation.z, box.rotation.w});
            if (std::abs(local.X) <= box.scale.x / 2 && std::abs(local.Y) <= box.scale.y / 2 &&
                std::abs(local.Z) <= box.scale.z / 2) {
                boxes.push_back(i);
            }
        }
        return boxes;
    };
    // Each polygon to visit, and the exclusion boxes of the seed point it was reached from, if it is excluded. A seed
    // point in an excluded area makes the excluded areas around it reachable, as far as they are in no other
    // exclusion box than the seed point's: the game keeps the floor around such a seed point, but not the excluded
    // floor of a neighbouring exclusion box beyond it.
    std::vector<std::vector<size_t>> seedBoxes;
    std::queue<std::pair<dtPolyRef, int>> polyQueue;
    for (const dtPolyRef pfSeedPointRef : pfSeedPointAreas) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* constPoly = nullptr;
        mesh->getTileAndPolyByRef(pfSeedPointRef, &tile, &constPoly);
        dtPoly& poly = const_cast<dtPoly&>(*constPoly);
        int seed = -1;
        if (poly.flags == RECAST_POLYFLAGS_DISABLED) {
            seed = static_cast<int>(seedBoxes.size());
            seedBoxes.push_back(boxesAround(tile, poly));
        }
        polyQueue.push({pfSeedPointRef, seed});
        pathFoundForPoly[pfSeedPointRef] = true;
        poly.flags = RECAST_POLYFLAGS_ALL;
    }

    while (!polyQueue.empty()) {
        const auto [currentPolyRef, seed] = polyQueue.front();
        polyQueue.pop();
        const dtMeshTile* tile = nullptr;
        const dtPoly* currentPoly = nullptr;
        mesh->getTileAndPolyByRef(currentPolyRef, &tile, &currentPoly);
        validPathsFound++;
        if (validPathsFound % 100 == 0) {
            Logger::log(NK_INFO,
                ("Found " + std::to_string(validPathsFound) +
                    " areas with valid paths to PF Seed Point areas so far out of " + std::to_string(totalAreaCount) +
                    " total areas.")
                    .c_str());
        }
        for (unsigned int linkIndex = currentPoly->firstLink; linkIndex != DT_NULL_LINK;
            linkIndex = tile->links[linkIndex].next) {
            const dtPolyRef adjacentPolyRef = tile->links[linkIndex].ref;
            const dtMeshTile* targetTile = nullptr;
            const dtPoly* targetPoly = nullptr;
            if (dtStatusFailed(mesh->getTileAndPolyByRef(adjacentPolyRef, &targetTile, &targetPoly)) ||
                pathFoundForPoly.contains(adjacentPolyRef)) {
                continue;
            }
            const bool targetExcluded = targetPoly->flags == RECAST_POLYFLAGS_DISABLED;
            if (targetExcluded) {
                if (seed < 0 ||
                    !std::ranges::all_of(
                        boxesAround(targetTile, *targetPoly),
                        [&](const size_t box) {
                            return std::ranges::find(seedBoxes[seed], box) != seedBoxes[seed].end();
                        })) {
                    continue;
                }
                const_cast<dtPoly*>(targetPoly)->flags = RECAST_POLYFLAGS_ALL;
            }
            pathFoundForPoly[adjacentPolyRef] = true;
            polyQueue.push({adjacentPolyRef, targetExcluded ? seed : -1});
        }
    }
    Logger::log(NK_INFO,
        ("Found " + std::to_string(validPathsFound) + " areas with valid paths to PF Seed Point areas in total.")
            .c_str());

    int areasPruned = 0;
    for (int tileIndex = 0; tileIndex < cmesh->getMaxTiles(); tileIndex++) {
        const dtMeshTile* tile = cmesh->getTile(tileIndex);
        if (!tile || !tile->header || !tile->dataSize) {
            continue;
        }
        const int polyCount = tile->header->polyCount;
        for (int polyIndex = 0; polyIndex < polyCount; ++polyIndex) {
            const dtPolyRef polyRef = mesh->encodePolyId(tile->salt, tileIndex, polyIndex);
            if (!pathFoundForPoly[polyRef]) {
                mesh->setPolyFlags(polyRef, pruneFlagType);
                areasPruned++;
            }
        }
    }
    Logger::log(
        NK_INFO, ("Pruned " + std::to_string(areasPruned) + " areas with no path to any PF Seed Point.").c_str());
}

namespace {
    /// Welds the polygons of a tiled Detour navmesh along the tile borders, for a navp, whose areas must share their
    /// edges with their neighbours.
    class TileBorderWelder {
    public:
        /// A polygon's vertex, and the area across its edge to the next vertex, or none.
        struct Corner {
            std::array<float, 3> position;
            NavPower::Binary::Area* next;
        };

        TileBorderWelder(const dtNavMesh& mesh, const std::vector<std::vector<NavPower::Binary::Area*>>& tileAreas) :
            mesh(mesh), tileAreas(tileAreas) {
            weldBorderVertices();
        }

        /// The corners of a polygon, with its tile border edges split where the next tile's polygons have vertices.
        [[nodiscard]] std::vector<Corner> corners(const int tileIndex, const int polyIndex) const {
            const dtMeshTile* tile = mesh.getTile(tileIndex);
            const dtPoly& poly = tile->polys[polyIndex];
            std::vector<Corner> result;
            for (int edgeIndex = 0; edgeIndex < poly.vertCount; ++edgeIndex) {
                const std::array<float, 3> start = position(tileIndex, poly.verts[edgeIndex]);
                const std::array<float, 3> end = position(tileIndex, poly.verts[(edgeIndex + 1) % poly.vertCount]);
                const std::vector<PolygonRef> across = linkedAreas(tile, poly, edgeIndex);
                if (!(poly.neis[edgeIndex] & DT_EXT_LINK)) {
                    result.push_back({start, across.empty() ? nullptr : area(across.front())});
                    continue;
                }
                // The next tile's vertices partway along this edge, in order from its start.
                std::vector<std::pair<float, std::array<float, 3>>> splits;
                for (const PolygonRef& other : across) {
                    const dtMeshTile* otherTile = mesh.getTile(other.tile);
                    const dtPoly& otherPoly = otherTile->polys[other.poly];
                    for (int i = 0; i < otherPoly.vertCount; ++i) {
                        const std::array<float, 3> point = position(other.tile, otherPoly.verts[i]);
                        float along = 0.0f;
                        if (liesWithin(point, start, end, along)) {
                            splits.emplace_back(along, point);
                        }
                    }
                }
                std::ranges::sort(splits, [](const auto& a, const auto& b) { return a.first < b.first; });
                std::vector<std::array<float, 3>> points{start};
                for (const auto& [along, point] : splits) {
                    if (horizontalDistanceSquared(point, points.back()) > WELD_DISTANCE * WELD_DISTANCE &&
                        horizontalDistanceSquared(point, end) > WELD_DISTANCE * WELD_DISTANCE) {
                        points.push_back(point);
                    }
                }
                points.push_back(end);
                for (size_t i = 0; i + 1 < points.size(); ++i) {
                    const std::array<float, 3> middle{(points[i][0] + points[i + 1][0]) / 2,
                        (points[i][1] + points[i + 1][1]) / 2, (points[i][2] + points[i + 1][2]) / 2};
                    result.push_back({points[i], areaWithEdgeThrough(across, middle)});
                }
            }
            return result;
        }

    private:
        /// Vertices closer than this horizontally are one point. [Units: wu]
        static constexpr float WELD_DISTANCE = 0.01f;
        /// Vertices at one point within this height of each other are one vertex. [Units: wu]
        static constexpr float WELD_HEIGHT = 0.3f;

        struct PolygonRef {
            int tile;
            int poly;
        };

        const dtNavMesh& mesh;
        const std::vector<std::vector<NavPower::Binary::Area*>>& tileAreas;
        /// The welded position of each tile border vertex, by tile and vertex index.
        std::map<std::pair<int, int>, std::array<float, 3>> welded;

        static float horizontalDistanceSquared(const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return (a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]);
        }

        [[nodiscard]] std::array<float, 3> position(const int tileIndex, const int vertexIndex) const {
            if (const auto found = welded.find({tileIndex, vertexIndex}); found != welded.end()) {
                return found->second;
            }
            const float* vertex = &mesh.getTile(tileIndex)->verts[vertexIndex * 3];
            return {vertex[0], vertex[1], vertex[2]};
        }

        [[nodiscard]] NavPower::Binary::Area* area(const PolygonRef& polygon) const {
            return tileAreas[polygon.tile][polygon.poly];
        }

        /// The enabled polygons linked across a polygon's edge.
        [[nodiscard]] std::vector<PolygonRef> linkedAreas(
            const dtMeshTile* tile, const dtPoly& poly, const int edgeIndex) const {
            std::vector<PolygonRef> result;
            for (unsigned int linkIndex = poly.firstLink; linkIndex != DT_NULL_LINK;
                linkIndex = tile->links[linkIndex].next) {
                const dtLink& link = tile->links[linkIndex];
                if (link.edge != edgeIndex) {
                    continue;
                }
                unsigned int salt = 0;
                unsigned int targetTile = 0;
                unsigned int targetPoly = 0;
                mesh.decodePolyId(link.ref, salt, targetTile, targetPoly);
                if (targetTile < tileAreas.size() && targetPoly < tileAreas[targetTile].size() &&
                    tileAreas[targetTile][targetPoly]) {
                    result.push_back({static_cast<int>(targetTile), static_cast<int>(targetPoly)});
                }
            }
            return result;
        }

        /// Whether a point lies on the segment from start to end, short of its ends, and how far along it.
        static bool liesWithin(const std::array<float, 3>& point, const std::array<float, 3>& start,
            const std::array<float, 3>& end, float& along) {
            const float dx = end[0] - start[0];
            const float dz = end[2] - start[2];
            const float lengthSquared = dx * dx + dz * dz;
            if (lengthSquared < WELD_DISTANCE * WELD_DISTANCE) {
                return false;
            }
            along = ((point[0] - start[0]) * dx + (point[2] - start[2]) * dz) / lengthSquared;
            if (along <= 0.0f || along >= 1.0f) {
                return false;
            }
            const float offsetX = start[0] + along * dx - point[0];
            const float offsetZ = start[2] + along * dz - point[2];
            const float height = start[1] + along * (end[1] - start[1]);
            return offsetX * offsetX + offsetZ * offsetZ <= WELD_DISTANCE * WELD_DISTANCE &&
                std::abs(height - point[1]) <= WELD_HEIGHT;
        }

        /// The first of the polygons with an edge through the point, or none.
        [[nodiscard]] NavPower::Binary::Area* areaWithEdgeThrough(
            const std::vector<PolygonRef>& candidates, const std::array<float, 3>& point) const {
            for (const PolygonRef& candidate : candidates) {
                const dtPoly& poly = mesh.getTile(candidate.tile)->polys[candidate.poly];
                for (int i = 0; i < poly.vertCount; ++i) {
                    float along = 0.0f;
                    if (liesWithin(point, position(candidate.tile, poly.verts[i]),
                            position(candidate.tile, poly.verts[(i + 1) % poly.vertCount]), along)) {
                        return area(candidate);
                    }
                }
            }
            return nullptr;
        }

        /// Gives the vertices of tile border edges that are one point, by their horizontal distance and height, the
        /// average of their positions.
        void weldBorderVertices() {
            std::vector<std::pair<int, int>> vertices;
            for (int tileIndex = 0; tileIndex < mesh.getMaxTiles(); ++tileIndex) {
                const dtMeshTile* tile = mesh.getTile(tileIndex);
                if (tileAreas[tileIndex].empty()) {
                    continue;
                }
                for (int polyIndex = 0; polyIndex < tile->header->polyCount; ++polyIndex) {
                    const dtPoly& poly = tile->polys[polyIndex];
                    if (!tileAreas[tileIndex][polyIndex]) {
                        continue;
                    }
                    for (int edgeIndex = 0; edgeIndex < poly.vertCount; ++edgeIndex) {
                        if (poly.neis[edgeIndex] & DT_EXT_LINK) {
                            vertices.emplace_back(tileIndex, poly.verts[edgeIndex]);
                            vertices.emplace_back(tileIndex, poly.verts[(edgeIndex + 1) % poly.vertCount]);
                        }
                    }
                }
            }
            std::ranges::sort(vertices);
            vertices.erase(std::ranges::unique(vertices).begin(), vertices.end());

            // Each vertex is joined to the others near it, found through a grid of cells larger than the weld
            // distance.
            constexpr float cellSize = WELD_DISTANCE * 4;
            const auto cellOf = [](const float value) { return static_cast<int64_t>(std::floor(value / cellSize)); };
            const auto key = [](const int64_t x, const int64_t z) { return (x << 32) ^ (z & 0xffffffff); };
            std::unordered_map<int64_t, std::vector<size_t>> grid;
            std::vector<std::array<float, 3>> positions;
            for (size_t i = 0; i < vertices.size(); ++i) {
                positions.push_back(position(vertices[i].first, vertices[i].second));
                grid[key(cellOf(positions[i][0]), cellOf(positions[i][2]))].push_back(i);
            }
            std::vector<size_t> parent(vertices.size());
            for (size_t i = 0; i < parent.size(); ++i) {
                parent[i] = i;
            }
            const auto root = [&parent](size_t i) {
                while (parent[i] != i) {
                    parent[i] = parent[parent[i]];
                    i = parent[i];
                }
                return i;
            };
            for (size_t i = 0; i < vertices.size(); ++i) {
                const int64_t cellX = cellOf(positions[i][0]);
                const int64_t cellZ = cellOf(positions[i][2]);
                for (int64_t x = cellX - 1; x <= cellX + 1; ++x) {
                    for (int64_t z = cellZ - 1; z <= cellZ + 1; ++z) {
                        const auto cell = grid.find(key(x, z));
                        if (cell == grid.end()) {
                            continue;
                        }
                        for (const size_t j : cell->second) {
                            // Vertices of one tile are already distinct.
                            if (j <= i || vertices[j].first == vertices[i].first) {
                                continue;
                            }
                            if (horizontalDistanceSquared(positions[i], positions[j]) <=
                                    WELD_DISTANCE * WELD_DISTANCE &&
                                std::abs(positions[i][1] - positions[j][1]) <= WELD_HEIGHT) {
                                parent[root(i)] = root(j);
                            }
                        }
                    }
                }
            }
            std::map<size_t, std::pair<std::array<float, 3>, int>> sums;
            for (size_t i = 0; i < vertices.size(); ++i) {
                auto& [sum, count] = sums[root(i)];
                for (int axis = 0; axis < 3; ++axis) {
                    sum[axis] += positions[i][axis];
                }
                ++count;
            }
            for (size_t i = 0; i < vertices.size(); ++i) {
                const auto& [sum, count] = sums[root(i)];
                if (count > 1) {
                    welded[vertices[i]] = {sum[0] / count, sum[1] / count, sum[2] / count};
                }
            }
        }
    };

    /// Areas seen from above smaller than this have no area: their vertices are on one line. [Units: wu^2]
    constexpr float MIN_AREA_SIZE = 0.000001f;

    /// Removes the areas with no area, which welding leaves where a tile held a polygon only a sliver wide along its
    /// border, and links the areas on either side of each to each other where their edges match. Returns how many.
    int removeDegenerateAreas(std::vector<NavPower::Area>& areas) {
        std::unordered_set<NavPower::Binary::Area*> degenerate;
        for (const NavPower::Area& area : areas) {
            double twiceSize = 0.0;
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                const Vec3& u = area.m_edges[i]->m_pos;
                const Vec3& v = area.m_edges[(i + 1) % area.m_edges.size()]->m_pos;
                twiceSize += static_cast<double>(u.X) * v.Y - static_cast<double>(v.X) * u.Y;
            }
            if (std::abs(twiceSize) / 2 < MIN_AREA_SIZE) {
                degenerate.insert(area.m_area);
            }
        }
        if (degenerate.empty()) {
            return 0;
        }
        const auto key = [](const Vec3& point) {
            return std::array<long long, 3>{
                std::llround(point.X * 1000.0f), std::llround(point.Y * 1000.0f), std::llround(point.Z * 1000.0f)};
        };
        // The unlinked edges, by their ends, once the edges next to the removed areas are unlinked.
        std::map<std::pair<std::array<long long, 3>, std::array<long long, 3>>,
            std::vector<std::pair<NavPower::Binary::Edge*, NavPower::Binary::Area*>>>
            unlinked;
        std::vector<std::pair<NavPower::Binary::Edge*, NavPower::Binary::Area*>> freed;
        for (const NavPower::Area& area : areas) {
            if (degenerate.contains(area.m_area)) {
                continue;
            }
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                NavPower::Binary::Edge* edge = area.m_edges[i];
                if (degenerate.contains(edge->m_pAdjArea)) {
                    edge->m_pAdjArea = nullptr;
                    freed.emplace_back(edge, area.m_area);
                }
                if (edge->m_pAdjArea == nullptr) {
                    unlinked[{key(edge->m_pos), key(area.m_edges[(i + 1) % area.m_edges.size()]->m_pos)}].emplace_back(
                        edge, area.m_area);
                }
            }
        }
        // Where an edge of a removed area's neighbour is the same as an unlinked edge of another area the other way
        // round, the two areas are next to each other.
        std::unordered_map<NavPower::Binary::Edge*, Vec3> edgeEnds;
        for (const NavPower::Area& area : areas) {
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                edgeEnds[area.m_edges[i]] = area.m_edges[(i + 1) % area.m_edges.size()]->m_pos;
            }
        }
        for (const auto& [edge, owner] : freed) {
            if (edge->m_pAdjArea != nullptr) {
                continue;
            }
            const auto found = unlinked.find({key(edgeEnds.at(edge)), key(edge->m_pos)});
            if (found == unlinked.end()) {
                continue;
            }
            for (const auto& [across, acrossOwner] : found->second) {
                if (acrossOwner != owner && across->m_pAdjArea == nullptr) {
                    edge->m_pAdjArea = acrossOwner;
                    across->m_pAdjArea = owner;
                    break;
                }
            }
        }
        std::erase_if(areas, [&degenerate](NavPower::Area& area) {
            if (!degenerate.contains(area.m_area)) {
                return false;
            }
            for (const NavPower::Binary::Edge* edge : area.m_edges) {
                delete edge;
            }
            delete area.m_area;
            return true;
        });
        return static_cast<int>(degenerate.size());
    }

    /// Fills the tiny holes left where a tile held only a sliver of an area, too small for Recast to make a polygon
    /// of, such as one cell at a tile's corner: closed loops of unlinked edges shorter than this all round. Real holes,
    /// such as around a post, are at least twice the agent radius across. [Units: wu]
    constexpr float MAX_FILLED_HOLE_PERIMETER = 0.6f;

    /// Fills each tiny hole in the areas with an area of its own, linked to the areas around it. Returns how many.
    int fillTinyHoles(std::vector<NavPower::Area>& areas) {
        struct BoundaryEdge {
            NavPower::Binary::Edge* edge;
            NavPower::Binary::Area* owner;
            uint16_t regionMask;
            Vec3 start;
            Vec3 end;
        };
        const auto key = [](const Vec3& point) {
            return std::array<long long, 3>{
                std::llround(point.X * 100.0f), std::llround(point.Y * 100.0f), std::llround(point.Z * 100.0f)};
        };
        std::vector<BoundaryEdge> boundary;
        std::map<std::array<long long, 3>, std::vector<size_t>> endingAt;
        for (NavPower::Area& area : areas) {
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                NavPower::Binary::Edge* edge = area.m_edges[i];
                if (edge->m_pAdjArea != nullptr) {
                    continue;
                }
                const Vec3 end = area.m_edges[(i + 1) % area.m_edges.size()]->m_pos;
                endingAt[key(end)].push_back(boundary.size());
                boundary.push_back({edge, area.m_area, area.m_regionMask, edge->m_pos, end});
            }
        }
        std::vector<char> visited(boundary.size(), 0);
        std::vector<NavPower::Area> filled;
        for (size_t first = 0; first < boundary.size(); ++first) {
            if (visited[first]) {
                continue;
            }
            // Walks back around the hole, from each edge to the one boundary edge ending where it starts.
            std::vector<size_t> loop{first};
            float perimeter = 0.0f;
            bool closed = false;
            while (perimeter <= MAX_FILLED_HOLE_PERIMETER && loop.size() <= 8) {
                const BoundaryEdge& current = boundary[loop.back()];
                perimeter += std::hypot(current.end.X - current.start.X, current.end.Y - current.start.Y);
                const auto previous = endingAt.find(key(current.start));
                if (previous == endingAt.end() || previous->second.size() != 1) {
                    break;
                }
                if (previous->second.front() == first) {
                    closed = true;
                    break;
                }
                loop.push_back(previous->second.front());
            }
            if (!closed || loop.size() < 3 || perimeter > MAX_FILLED_HOLE_PERIMETER) {
                continue;
            }
            // The hole's edges run the other way round from the edges of the areas around it.
            auto* hole = new NavPower::Binary::Area();
            bool allSteps = true;
            // The hole is stairs, or has a region mask, when all around it is.
            NavPower::Area area{hole, {}, boundary[first].regionMask};
            for (const size_t index : loop) {
                visited[index] = 1;
                BoundaryEdge& around = boundary[index];
                auto* edge = new NavPower::Binary::Edge();
                edge->m_pos = around.end;
                edge->m_pAdjArea = around.owner;
                around.edge->m_pAdjArea = hole;
                area.m_regionMask = around.regionMask == area.m_regionMask ? area.m_regionMask : uint16_t{0};
                allSteps = allSteps && around.owner->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS;
                area.m_edges.push_back(edge);
            }
            hole->m_usageFlags = allSteps ? NavPower::AreaUsageFlags::AREA_STEPS : NavPower::AreaUsageFlags::AREA_FLAT;
            filled.push_back(area);
        }
        areas.insert(areas.end(), filled.begin(), filled.end());
        return static_cast<int>(filled.size());
    }

    /// A merged area's vertices may be at most this far above or below its plane, which is float rounding: the game's
    /// own areas are within 0.0001 of theirs. [Units: wu]
    constexpr float MAX_MERGED_PLANE_ERROR = 0.0001f;
    /// The most vertices a merged area may have. The game's own areas have up to 13, and the format allows 127.
    constexpr size_t MAX_MERGED_AREA_VERTICES = 16;
    /// Points closer than this are one point, and a vertex closer than this to the line through its neighbours is on
    /// it. [Units: wu]
    constexpr float SAME_POINT_DISTANCE = 0.0001f;

    bool samePoint(const Vec3& a, const Vec3& b) {
        return (a - b).GetMagnitude() <= SAME_POINT_DISTANCE;
    }

    /// The largest vertical distance of a polygon's vertices from the plane through them, or infinity if it is upright.
    double verticalPlaneError(const std::vector<Vec3>& points) {
        double normal[3] = {0, 0, 0};
        double centre[3] = {0, 0, 0};
        for (size_t i = 0; i < points.size(); ++i) {
            const Vec3& u = points[i];
            const Vec3& v = points[(i + 1) % points.size()];
            normal[0] += (static_cast<double>(u.Y) - v.Y) * (static_cast<double>(u.Z) + v.Z);
            normal[1] += (static_cast<double>(u.Z) - v.Z) * (static_cast<double>(u.X) + v.X);
            normal[2] += (static_cast<double>(u.X) - v.X) * (static_cast<double>(u.Y) + v.Y);
            centre[0] += u.X;
            centre[1] += u.Y;
            centre[2] += u.Z;
        }
        const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (std::abs(normal[2]) <= 1e-6 * length) {
            return std::numeric_limits<double>::infinity();
        }
        for (double& axis : centre) {
            axis /= static_cast<double>(points.size());
        }
        double error = 0.0;
        for (const Vec3& point : points) {
            const double offset = (point.X - centre[0]) * normal[0] + (point.Y - centre[1]) * normal[1] +
                (point.Z - centre[2]) * normal[2];
            error = std::max(error, std::abs(offset / normal[2]));
        }
        return error;
    }

    /// How far a point lies off the line through two others, seen from above, positive to the left.
    double distanceLeftOf(const Vec3& start, const Vec3& end, const Vec3& point) {
        const double dx = static_cast<double>(end.X) - start.X;
        const double dy = static_cast<double>(end.Y) - start.Y;
        const double length = std::sqrt(dx * dx + dy * dy);
        if (length <= 0.0) {
            return 0.0;
        }
        return (dx * (static_cast<double>(point.Y) - start.Y) - dy * (static_cast<double>(point.X) - start.X)) / length;
    }

    /// Whether a polygon, seen from above, has no vertex turning against its winding by more than rounding, and no
    /// vertex twice.
    bool isConvexFromAbove(const std::vector<Vec3>& points) {
        const size_t count = points.size();
        double twiceArea = 0.0;
        for (size_t i = 0; i < count; ++i) {
            const Vec3& u = points[i];
            const Vec3& v = points[(i + 1) % count];
            twiceArea += static_cast<double>(u.X) * v.Y - static_cast<double>(v.X) * u.Y;
            for (size_t j = i + 1; j < count; ++j) {
                if (samePoint(points[i], points[j])) {
                    return false;
                }
            }
        }
        if (twiceArea == 0.0) {
            return false;
        }
        const double winding = twiceArea > 0.0 ? 1.0 : -1.0;
        for (size_t i = 0; i < count; ++i) {
            const Vec3& previous = points[(i + count - 1) % count];
            const Vec3& next = points[(i + 1) % count];
            if (winding * distanceLeftOf(previous, next, points[i]) > SAME_POINT_DISTANCE) {
                return false;
            }
        }
        return true;
    }

    /// Whether a point lies on the straight line between two others.
    bool liesOnLineBetween(const Vec3& start, const Vec3& end, const Vec3& point) {
        const Vec3 line = end - start;
        const float lengthSquared = line.Dot(line);
        if (lengthSquared <= 0.0f) {
            return false;
        }
        const float along = (point - start).Dot(line) / lengthSquared;
        if (along <= 0.0f || along >= 1.0f) {
            return false;
        }
        return samePoint(start + line * along, point);
    }
} // namespace

int RecastAdapter::mergeCoplanarAreas(std::vector<NavPower::Area>& areas) {
    using NavPower::Binary::Edge;
    std::unordered_map<NavPower::Binary::Area*, size_t> indexOf;
    for (size_t i = 0; i < areas.size(); ++i) {
        indexOf[areas[i].m_area] = i;
    }
    std::vector<char> removed(areas.size(), 0);

    // The areas with a vertex at each point, by index, and the area each merged area is now part of. A vertex is only
    // left out where no other area has one, or the areas would not meet edge to edge.
    const auto pointKey = [](const Vec3& point) {
        return std::array<long long, 3>{
            std::llround(point.X * 1000.0f), std::llround(point.Y * 1000.0f), std::llround(point.Z * 1000.0f)};
    };
    std::map<std::array<long long, 3>, std::vector<size_t>> areasAt;
    for (size_t i = 0; i < areas.size(); ++i) {
        for (const NavPower::Binary::Edge* edge : areas[i].m_edges) {
            areasAt[pointKey(edge->m_pos)].push_back(i);
        }
    }
    // The areas with an edge next to each area, as links across tile borders need not be linked back.
    std::vector<std::vector<size_t>> linkedFrom(areas.size());
    for (size_t i = 0; i < areas.size(); ++i) {
        for (const NavPower::Binary::Edge* edge : areas[i].m_edges) {
            if (const auto found = indexOf.find(edge->m_pAdjArea); found != indexOf.end()) {
                linkedFrom[found->second].push_back(i);
            }
        }
    }
    std::vector<size_t> mergedInto(areas.size());
    for (size_t i = 0; i < mergedInto.size(); ++i) {
        mergedInto[i] = i;
    }
    const auto currentArea = [&mergedInto](size_t i) {
        while (mergedInto[i] != i) {
            mergedInto[i] = mergedInto[mergedInto[i]];
            i = mergedInto[i];
        }
        return i;
    };
    const auto onlyAreasAt = [&](const Vec3& point, const std::vector<size_t>& allowed) {
        const auto found = areasAt.find(pointKey(point));
        return found == areasAt.end() || std::ranges::all_of(found->second, [&](const size_t user) {
            return std::ranges::find(allowed, currentArea(user)) != allowed.end();
        });
    };

    // The edges of the area a group of areas would make, if they can be one area: their edges that are not between
    // two of them, in order round the outside.
    const auto groupEdges = [&](const std::vector<size_t>& group) -> std::optional<std::vector<Edge*>> {
        const auto inGroup = [&](const NavPower::Binary::Area* other) {
            return std::ranges::any_of(group, [&](const size_t member) { return areas[member].m_area == other; });
        };
        std::vector<Edge*> outside;
        std::vector<Vec3> ends;
        for (const size_t member : group) {
            const NavPower::Area& area = areas[member];
            if (area.m_area->m_usageFlags != areas[group.front()].m_area->m_usageFlags ||
                area.m_regionMask != areas[group.front()].m_regionMask) {
                return std::nullopt;
            }
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                if (!inGroup(area.m_edges[i]->m_pAdjArea)) {
                    outside.push_back(area.m_edges[i]);
                    ends.push_back(area.m_edges[(i + 1) % area.m_edges.size()]->m_pos);
                }
            }
        }
        if (outside.size() < 3 || outside.size() > MAX_MERGED_AREA_VERTICES) {
            return std::nullopt;
        }
        // Each edge is followed by the one starting where it ends, and they must all make one loop.
        std::vector<Edge*> edges{outside.front()};
        std::vector<char> used(outside.size(), 0);
        used[0] = 1;
        size_t current = 0;
        for (size_t step = 1; step < outside.size(); ++step) {
            std::optional<size_t> next;
            for (size_t j = 0; j < outside.size(); ++j) {
                if (!used[j] && samePoint(outside[j]->m_pos, ends[current])) {
                    if (next) {
                        return std::nullopt;
                    }
                    next = j;
                }
            }
            if (!next) {
                return std::nullopt;
            }
            used[*next] = 1;
            edges.push_back(outside[*next]);
            current = *next;
        }
        if (!samePoint(ends[current], outside.front()->m_pos)) {
            return std::nullopt;
        }
        // The vertices inside the merged area must be the group's alone.
        for (const size_t member : group) {
            for (const Edge* edge : areas[member].m_edges) {
                if (std::ranges::none_of(
                        edges, [&](const Edge* kept) { return samePoint(kept->m_pos, edge->m_pos); }) &&
                    !onlyAreasAt(edge->m_pos, group)) {
                    return std::nullopt;
                }
            }
        }
        std::vector<Vec3> points;
        for (const Edge* edge : edges) {
            points.push_back(edge->m_pos);
        }
        if (!isConvexFromAbove(points) || verticalPlaneError(points) > MAX_MERGED_PLANE_ERROR) {
            return std::nullopt;
        }
        return edges;
    };

    // Makes a group of areas the first of them, with the given edges.
    int merged = 0;
    const auto mergeGroup = [&](const std::vector<size_t>& group, std::vector<Edge*> edges) {
        NavPower::Area& kept = areas[group.front()];
        std::vector<NavPower::Binary::Area*> members;
        for (const size_t member : group) {
            members.push_back(areas[member].m_area);
        }
        // The areas next to the others are now next to the first.
        for (size_t m = 1; m < group.size(); ++m) {
            for (const size_t from : linkedFrom[group[m]]) {
                for (Edge* across : areas[currentArea(from)].m_edges) {
                    if (across->m_pAdjArea == members[m]) {
                        across->m_pAdjArea = kept.m_area;
                    }
                }
            }
            linkedFrom[group.front()].insert(
                linkedFrom[group.front()].end(), linkedFrom[group[m]].begin(), linkedFrom[group[m]].end());
            linkedFrom[group[m]].clear();
        }
        const std::unordered_set<Edge*> keptEdges(edges.begin(), edges.end());
        for (const size_t member : group) {
            for (Edge* edge : areas[member].m_edges) {
                if (!keptEdges.contains(edge)) {
                    delete edge;
                }
            }
            areas[member].m_edges.clear();
        }
        kept.m_edges = std::move(edges);
        for (size_t m = 1; m < group.size(); ++m) {
            NavPower::Area& other = areas[group[m]];
            indexOf.erase(other.m_area);
            delete other.m_area;
            other.m_area = nullptr;
            removed[group[m]] = 1;
            mergedInto[group[m]] = group.front();
            ++merged;
        }
    };

    // The areas next to an area, in edge order, so that the build is the same each time.
    const auto neighboursOf = [&](const NavPower::Area& area) {
        std::vector<size_t> neighbours;
        for (const Edge* edge : area.m_edges) {
            if (edge->m_pAdjArea == nullptr || edge->m_pAdjArea == area.m_area) {
                continue;
            }
            const auto found = indexOf.find(edge->m_pAdjArea);
            if (found != indexOf.end() && std::ranges::find(neighbours, found->second) == neighbours.end()) {
                neighbours.push_back(found->second);
            }
        }
        return neighbours;
    };

    const auto sharedLength = [](const NavPower::Area& area, const NavPower::Binary::Area* other) {
        float length = 0.0f;
        for (size_t i = 0; i < area.m_edges.size(); ++i) {
            if (area.m_edges[i]->m_pAdjArea == other) {
                length += (area.m_edges[(i + 1) % area.m_edges.size()]->m_pos - area.m_edges[i]->m_pos).GetMagnitude();
            }
        }
        return length;
    };

    for (bool changed = true; changed;) {
        changed = false;
        // Each area merges with the neighbour it shares the longest edge with.
        for (size_t a = 0; a < areas.size(); ++a) {
            if (removed[a]) {
                continue;
            }
            std::optional<size_t> best;
            std::vector<Edge*> bestEdges;
            float bestLength = 0.0f;
            for (const size_t neighbour : neighboursOf(areas[a])) {
                const float length = sharedLength(areas[a], areas[neighbour].m_area);
                if (best && length <= bestLength) {
                    continue;
                }
                if (auto edges = groupEdges({a, neighbour})) {
                    best = neighbour;
                    bestEdges = std::move(*edges);
                    bestLength = length;
                }
            }
            if (best) {
                mergeGroup({a, *best}, std::move(bestEdges));
                changed = true;
            }
        }
        if (changed) {
            continue;
        }
        // An area in a corner, such as a triangle, can merge with two neighbours at once where it cannot with either
        // alone.
        for (size_t a = 0; a < areas.size(); ++a) {
            if (removed[a]) {
                continue;
            }
            const std::vector<size_t> neighbours = neighboursOf(areas[a]);
            bool done = false;
            for (size_t i = 0; i < neighbours.size() && !done; ++i) {
                for (size_t j = i + 1; j < neighbours.size() && !done; ++j) {
                    if (auto edges = groupEdges({a, neighbours[i], neighbours[j]})) {
                        mergeGroup({a, neighbours[i], neighbours[j]}, std::move(*edges));
                        changed = done = true;
                    }
                }
            }
        }
    }

    // A vertex partway along a straight edge with the same area, or none, on both sides is left out, from the area
    // across too, which has the same vertex on the same line.
    for (size_t a = 0; a < areas.size(); ++a) {
        if (removed[a]) {
            continue;
        }
        std::vector<Edge*>& edges = areas[a].m_edges;
        for (size_t k = 0; k < edges.size() && edges.size() > 3;) {
            const size_t count = edges.size();
            const Edge* previous = edges[(k + count - 1) % count];
            Edge* edge = edges[k];
            if (previous->m_pAdjArea != edge->m_pAdjArea ||
                !liesOnLineBetween(previous->m_pos, edges[(k + 1) % count]->m_pos, edge->m_pos)) {
                ++k;
                continue;
            }
            NavPower::Binary::Area* across = edge->m_pAdjArea;
            std::vector<size_t> allowed{a};
            if (across != nullptr) {
                allowed.push_back(indexOf.at(across));
            }
            if (!onlyAreasAt(edge->m_pos, allowed)) {
                ++k;
                continue;
            }
            if (across != nullptr) {
                std::vector<Edge*>& acrossEdges = areas[indexOf.at(across)].m_edges;
                const size_t acrossCount = acrossEdges.size();
                std::optional<size_t> match;
                for (size_t q = 0; q < acrossCount && acrossCount > 3; ++q) {
                    if (samePoint(acrossEdges[q]->m_pos, edge->m_pos) &&
                        acrossEdges[q]->m_pAdjArea == areas[a].m_area &&
                        acrossEdges[(q + acrossCount - 1) % acrossCount]->m_pAdjArea == areas[a].m_area) {
                        match = q;
                        break;
                    }
                }
                if (!match) {
                    ++k;
                    continue;
                }
                delete acrossEdges[*match];
                acrossEdges.erase(acrossEdges.begin() + static_cast<std::ptrdiff_t>(*match));
            }
            delete edge;
            edges.erase(edges.begin() + static_cast<std::ptrdiff_t>(k));
            k = 0;
        }
    }

    size_t next = 0;
    for (size_t a = 0; a < areas.size(); ++a) {
        if (!removed[a]) {
            areas[next++] = areas[a];
        }
    }
    areas.resize(next);
    return merged;
}

NavPower::NavMesh RecastAdapter::buildNavMesh(const bool isKnt) const {
    NavPower::NavGraph graph;
    graph.m_isKnt = isKnt;
    if (isKnt) {
        graph.m_hdr = new NavPower::Binary::NavGraphHeaderKnt();
    } else {
        graph.m_hdr = new NavPower::Binary::NavGraphHeaderHm();
    }

    if (const dtNavMesh* mesh = tileMesh->getNavMesh()) {
        // The NAVP area of each enabled polygon, by tile and polygon index, in the order the areas are written.
        std::vector<std::vector<NavPower::Binary::Area*>> tileAreas(mesh->getMaxTiles());
        for (int tileIndex = 0; tileIndex < mesh->getMaxTiles(); ++tileIndex) {
            const dtMeshTile* tile = mesh->getTile(tileIndex);
            if (!tile || !tile->header || !tile->dataSize) {
                continue;
            }
            tileAreas[tileIndex].assign(tile->header->polyCount, nullptr);
            for (int polyIndex = 0; polyIndex < tile->header->polyCount; ++polyIndex) {
                if (tile->polys[polyIndex].flags == RECAST_POLYFLAGS_DISABLED) {
                    continue;
                }
                auto* area = new NavPower::Binary::Area();
                area->m_usageFlags = tile->polys[polyIndex].getArea() == RECAST_POLYAREA_STAIRS
                    ? NavPower::AreaUsageFlags::AREA_STEPS
                    : NavPower::AreaUsageFlags::AREA_FLAT;
                tileAreas[tileIndex][polyIndex] = area;
                graph.m_areas.push_back({area, {}, regionMaskOfArea(tile->polys[polyIndex].getArea())});
            }
        }

        // Tiles are built apart, so where a polygon meets the next tile's polygons their vertices differ: the same
        // point can have a slightly different height on each side, and either side can have vertices partway along
        // the other's edge. The vertices along tile borders are welded, and each border edge is split at the other
        // side's vertices, so that the areas meet edge to edge with no gap and each edge has one neighbour.
        const TileBorderWelder welder(*mesh, tileAreas);
        size_t areaIndex = 0;
        for (int tileIndex = 0; tileIndex < mesh->getMaxTiles(); ++tileIndex) {
            const dtMeshTile* tile = mesh->getTile(tileIndex);
            if (tileAreas[tileIndex].empty()) {
                continue;
            }
            for (int polyIndex = 0; polyIndex < tile->header->polyCount; ++polyIndex) {
                if (!tileAreas[tileIndex][polyIndex]) {
                    continue;
                }
                NavPower::Area& area = graph.m_areas[areaIndex++];
                for (const TileBorderWelder::Corner& corner : welder.corners(tileIndex, polyIndex)) {
                    auto* edge = new NavPower::Binary::Edge();
                    edge->m_pos =
                        convertFromRecastToNavPower({corner.position[0], corner.position[1], corner.position[2]});
                    edge->m_pAdjArea = corner.next;
                    area.m_edges.push_back(edge);
                }
            }
        }
        if (const int degenerate = removeDegenerateAreas(graph.m_areas); degenerate > 0) {
            Logger::log(NK_DEBUG, "Removed %d areas with no area between tiles.", degenerate);
        }
        if (const int holes = fillTinyHoles(graph.m_areas); holes > 0) {
            Logger::log(NK_DEBUG, "Filled %d tiny holes between tiles.", holes);
        }
        if (const int merged = mergeCoplanarAreas(graph.m_areas); merged > 0) {
            Logger::log(NK_DEBUG, "Merged %d coplanar areas into their neighbours.", merged);
        }
    }

    NavPower::Section section;
    section.m_hdr = new NavPower::Binary::SectionHeader();
    section.m_setHdr = new NavPower::Binary::NavSetHeader();
    section.m_aNavGraphs.push_back(graph);
    NavPower::NavMesh navMesh;
    navMesh.m_isKnt = isKnt;
    navMesh.m_hdr = new NavPower::Binary::Header();
    navMesh.m_aSections.push_back(section);
    return navMesh;
}

int RecastAdapter::getVertCount() const {
    if (!inputGeom || !inputGeom->getMesh()) {
        return 0;
    }
    return inputGeom->getMesh()->getVertCount();
}

int RecastAdapter::getTriCount() const {
    if (!inputGeom || !inputGeom->getMesh()) {
        return 0;
    }
    return inputGeom->getMesh()->getTriCount();
}

bool RecastAdapter::hasFloor(const Vec3& foot) const {
    // People stand within 5 cm of it, and an exit can be on a step.
    constexpr float above = 0.5f;
    constexpr float below = 1.5f;
    if (!inputGeom || !inputGeom->getMesh()) {
        return false;
    }
    const Vec3 from = convertFromNavPowerToRecast({foot.X, foot.Y, foot.Z + above});
    const Vec3 to = convertFromNavPowerToRecast({foot.X, foot.Y, foot.Z - below});
    const float start[3] = {from.X, from.Y, from.Z};
    const float end[3] = {to.X, to.Y, to.Z};
    float at;
    return inputGeom->raycastMesh(start, end, at) != -1;
}

void RecastAdapter::pfBoxFootprintToRecast(const Json::PfBox& pfBox, float* verts) {
    verts[0] = -pfBox.scale.x / 2;
    verts[1] = -pfBox.scale.y / 2;
    verts[2] = -pfBox.scale.z / 2;
    verts[3] = pfBox.scale.x / 2;
    verts[4] = -pfBox.scale.y / 2;
    verts[5] = -pfBox.scale.z / 2;
    verts[6] = pfBox.scale.x / 2;
    verts[7] = pfBox.scale.y / 2;
    verts[8] = -pfBox.scale.z / 2;
    verts[9] = -pfBox.scale.x / 2;
    verts[10] = pfBox.scale.y / 2;
    verts[11] = -pfBox.scale.z / 2;
    Vec3 rotated = Math::rotatePoint(
        {verts[0], verts[1], verts[2]}, {pfBox.rotation.x, pfBox.rotation.y, pfBox.rotation.z, pfBox.rotation.w});
    verts[0] = rotated.X;
    verts[1] = rotated.Y;
    verts[2] = rotated.Z;
    rotated = Math::rotatePoint(
        {verts[3], verts[4], verts[5]}, {pfBox.rotation.x, pfBox.rotation.y, pfBox.rotation.z, pfBox.rotation.w});
    verts[3] = rotated.X;
    verts[4] = rotated.Y;
    verts[5] = rotated.Z;
    rotated = Math::rotatePoint(
        {verts[6], verts[7], verts[8]}, {pfBox.rotation.x, pfBox.rotation.y, pfBox.rotation.z, pfBox.rotation.w});
    verts[6] = rotated.X;
    verts[7] = rotated.Y;
    verts[8] = rotated.Z;
    rotated = Math::rotatePoint(
        {verts[9], verts[10], verts[11]}, {pfBox.rotation.x, pfBox.rotation.y, pfBox.rotation.z, pfBox.rotation.w});
    verts[9] = rotated.X;
    verts[10] = rotated.Y;
    verts[11] = rotated.Z;

    verts[0] += pfBox.pos.x;
    verts[1] += pfBox.pos.y;
    verts[2] += pfBox.pos.z;
    verts[3] += pfBox.pos.x;
    verts[4] += pfBox.pos.y;
    verts[5] += pfBox.pos.z;
    verts[6] += pfBox.pos.x;
    verts[7] += pfBox.pos.y;
    verts[8] += pfBox.pos.z;
    verts[9] += pfBox.pos.x;
    verts[10] += pfBox.pos.y;
    verts[11] += pfBox.pos.z;

    for (int i = 0; i < 4; i++) {
        const float recastY = verts[i * 3 + 2];
        const float recastZ = -verts[i * 3 + 1];
        verts[i * 3 + 1] = recastY;
        verts[i * 3 + 2] = recastZ;
    }
}

void RecastAdapter::addConvexVolume(const Json::PfBox& pfBox, const unsigned char area) const {
    float verts[4 * 3];
    pfBoxFootprintToRecast(pfBox, verts);
    inputGeom->addConvexVolume(verts, 4, pfBox.pos.z - pfBox.scale.z / 2 - 0.5, pfBox.pos.z + pfBox.scale.z / 2, area);
}

void RecastAdapter::clearConvexVolumes() const {
    inputGeom->clearConvexVolumes();
}

dtPolyRef RecastAdapter::getPolyRefForLink(const dtLink& link) const {
    const dtNavMesh* mesh = tileMesh->getNavMesh();
    const dtNavMesh* cmesh = tileMesh->getNavMesh();
    const dtMeshTile* targetTile = nullptr;
    const dtPoly* targetPoly = nullptr;

    mesh->getTileAndPolyByRef(link.ref, &targetTile, &targetPoly);
    if (targetTile && targetPoly) {
        int targetTileIndex = -1;
        for (int i = 0; i < mesh->getMaxTiles(); ++i) {
            if (cmesh->getTile(i) == targetTile) {
                targetTileIndex = i;
                break;
            }
        }
        if (targetTileIndex != -1) {
            int targetPolyIndex = -1;
            for (int i = 0; i < targetTile->header->polyCount; ++i) {
                if (&targetTile->polys[i] == targetPoly) {
                    targetPolyIndex = i;
                    break;
                }
            }
            if (targetPolyIndex != -1) {
                return mesh->encodePolyId(targetTile->salt, targetTileIndex, targetPolyIndex);
            }
        }
    }
    return 0;
}

bool RecastAdapter::pfWaypointsConnected(const dtNavMeshQuery* navQuery, const dtQueryFilter* queryFilter,
    const Vec3& recastStart, const Vec3& recastEnd, const float maxPathCost) const {
    const dtNavMeshQuery* navMeshQuery = navQuery != nullptr ? navQuery
        : tileMesh != nullptr                                ? tileMesh->getNavMeshQuery()
                                                             : nullptr;
    if (!navMeshQuery) {
        return false;
    }
    const dtQueryFilter* queryFilterUsed = queryFilter != nullptr ? queryFilter : filter;

    dtPolyRef startRef = 0;
    float startNearest[3];
    // Use a search radius that scales with maxPathCost to handle large polygons.
    // The search radius needs to be large enough to find the polygon when the waypoint
    // is near its edge or corner. Using maxPathCost directly gives us the diagonal
    // grid spacing, which is a reasonable scale for the search box.
    const float searchRadius = (maxPathCost > 0.0f && maxPathCost < 100.0f) ? std::max(maxPathCost, 2.0f) : 2.0f;
    const float halfExtents[3] = {searchRadius, searchRadius * 2.0f, searchRadius};
    const float recastStartPos[3] = {recastStart.X, recastStart.Y, recastStart.Z};
    if (const dtStatus status =
            navMeshQuery->findNearestPoly(recastStartPos, halfExtents, queryFilterUsed, &startRef, startNearest);
        dtStatusFailed(status) || startRef == 0) {
        return false;
    }

    dtPolyRef endRef = 0;
    float endNearest[3];
    const float recastEndPos[3] = {recastEnd.X, recastEnd.Y, recastEnd.Z};
    if (const dtStatus status =
            navMeshQuery->findNearestPoly(recastEndPos, halfExtents, queryFilterUsed, &endRef, endNearest);
        dtStatusFailed(status) || endRef == 0) {
        return false;
    }

    // Use the actual waypoint positions for pathfinding, not the nearest points on the polygons.
    // The nearest points can be far from the actual waypoints when they're near polygon edges,
    // causing incorrect path cost calculations in large triangles.
    return isReachableWithinDistance(
        navMeshQuery, startRef, endRef, recastStartPos, recastEndPos, queryFilterUsed, maxPathCost);
}

dtPolyRef RecastAdapter::getAdjacentPoly(const dtPolyRef polyRef, const int edgeIndex) const {
    const dtNavMesh* mesh = tileMesh->getNavMesh();
    const dtNavMesh* cmesh = tileMesh->getNavMesh();

    const unsigned int tileIndex = mesh->decodePolyIdTile(polyRef);
    const unsigned int polyIndex = mesh->decodePolyIdPoly(polyRef);
    const dtMeshTile* tile = cmesh->getTile(tileIndex);
    const dtPoly& poly = tile->polys[polyIndex];
    for (unsigned int linkIndex = poly.firstLink; linkIndex != DT_NULL_LINK; linkIndex = tile->links[linkIndex].next) {
        const dtLink& link = tile->links[linkIndex];
        if (link.edge == edgeIndex) {
            return getPolyRefForLink(link);
        }
    }
    return 0;
}

void RecastAdapter::setMarker(const SceneMeshHitTestResult& result) {
    if (result.hitIndex < 0) {
        return;
    }
    markerPositionSet = true;
    markerPosition[0] = result.rayStart[0] + (result.rayEnd[0] - result.rayStart[0]) * result.hitTime;
    markerPosition[1] = result.rayStart[1] + (result.rayEnd[1] - result.rayStart[1]) * result.hitTime;
    markerPosition[2] = result.rayStart[2] + (result.rayEnd[2] - result.rayStart[2]) * result.hitTime;
    selectedObject.clear();
    for (const auto& [object, vertexRange] : SceneMesh::getInstance().objectTriangleRanges) {
        if (result.hitIndex >= vertexRange.first && result.hitIndex < vertexRange.second) {
            selectedObject = object;
            break;
        }
    }
    std::string meshNameString;
    std::string roomString;
    // Generic GLBs and generated navmeshes can have arbitrary mesh names.
    // Only Glacier2Glb's hash_entityId names carry scene lookup metadata.
    const auto isHex = [](const char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    };
    const bool hasSceneIdentity = selectedObject.size() >= 33 && selectedObject[16] == '_' &&
        std::all_of(selectedObject.begin(), selectedObject.begin() + 16, isHex) &&
        std::all_of(selectedObject.begin() + 17, selectedObject.begin() + 33, isHex);
    if (Scene::getInstance().state.loaded && hasSceneIdentity) {
        if (const auto mesh = Scene::getInstance().findMeshByHashAndIdAndPos(
                selectedObject.substr(0, 16), selectedObject.substr(17, 16), markerPosition);
            mesh != nullptr) {
            meshNameString = mesh->entity.name;
            roomString = " Room Folder: " + mesh->roomFolderName + " Room: " + mesh->roomName;
        }
    }
    Logger::log(NK_INFO,
        ("Selected Object: '" + meshNameString + "' Mesh: '" + selectedObject +
            "' Obj vertex: " + std::to_string(result.hitIndex) + roomString +
            ". Setting marker position to: " + std::to_string(markerPosition[0]) + ", " +
            std::to_string(markerPosition[1]) + ", " + std::to_string(markerPosition[2]))
            .c_str());
}

SceneMeshHitTestResult RecastAdapter::doHitTest(const int mx, const int my) {
    float rayStart[3];
    float rayEnd[3];
    float hitTime;
    const Renderer& renderer = Renderer::getInstance();
    const glm::vec4 viewport(renderer.viewport[0], renderer.viewport[1], renderer.viewport[2], renderer.viewport[3]);
    const glm::vec3 start = glm::unProject(
        {static_cast<float>(mx), static_cast<float>(my), 0.0f}, renderer.view, renderer.projection, viewport);
    const glm::vec3 end = glm::unProject(
        {static_cast<float>(mx), static_cast<float>(my), 1.0f}, renderer.view, renderer.projection, viewport);
    rayStart[0] = start.x;
    rayStart[1] = start.y;
    rayStart[2] = start.z;
    rayEnd[0] = end.x;
    rayEnd[1] = end.y;
    rayEnd[2] = end.z;
    SceneMeshHitTestResult result;
    if (inputGeom && inputGeom->getMesh()) {
        if (const int hitIndex = inputGeom->raycastMesh(rayStart, rayEnd, hitTime); hitIndex != -1) {
            result.hitIndex = hitIndex;
            result.rayStart[0] = rayStart[0];
            result.rayStart[1] = rayStart[1];
            result.rayStart[2] = rayStart[2];
            result.rayEnd[0] = rayEnd[0];
            result.rayEnd[1] = rayEnd[1];
            result.rayEnd[2] = rayEnd[2];
            result.hitTime = hitTime;
            return result;
        }
    }
    result.hitIndex = -1;
    if (InputHandler::getInstance().isModifierKeyDown()) {
        markerPositionSet = false;
    }
    return result;
}

void RecastAdapter::loadSettings() const {
    const ProjectSettings& projectSettings = ProjectSettings::getInstance();
    tileMesh->cellSize = static_cast<float>(atof(projectSettings.getValue("Recast", "cellSize")));
    tileMesh->cellHeight = static_cast<float>(atof(projectSettings.getValue("Recast", "cellHeight")));
    tileMesh->agentHeight = static_cast<float>(atof(projectSettings.getValue("Recast", "agentHeight")));
    tileMesh->agentRadius = static_cast<float>(atof(projectSettings.getValue("Recast", "agentRadius")));
    tileMesh->agentMaxClimb = static_cast<float>(atof(projectSettings.getValue("Recast", "agentMaxClimb")));
    tileMesh->agentMaxSlope = static_cast<float>(atof(projectSettings.getValue("Recast", "agentMaxSlope")));
    tileMesh->regionMinSize = static_cast<float>(atof(projectSettings.getValue("Recast", "regionMinSize")));
    tileMesh->regionMergeSize = static_cast<float>(atof(projectSettings.getValue("Recast", "regionMergeSize")));
    if (const char* partitionTypeStr(projectSettings.getValue("Recast", "partitionType"));
        strcmp(partitionTypeStr, "SAMPLE_PARTITION_MONOTONE") == 0) {
        tileMesh->partitionType = RecastPartitionType::Monotone;
    } else if (strcmp(partitionTypeStr, "SAMPLE_PARTITION_LAYERS") == 0) {
        tileMesh->partitionType = RecastPartitionType::Layers;
    } else {
        tileMesh->partitionType = RecastPartitionType::Watershed;
    }
    tileMesh->filterLowHangingObstacles =
        static_cast<bool>(atoi(projectSettings.getValue("Recast", "filterLowHangingObstacles")));
    tileMesh->filterLedgeSpans = static_cast<bool>(atoi(projectSettings.getValue("Recast", "filterLedgeSpans")));
    tileMesh->filterWalkableLowHeightSpans =
        static_cast<bool>(atoi(projectSettings.getValue("Recast", "filterWalkableLowHeightSpans")));
    tileMesh->edgeMaxLen = static_cast<float>(atof(projectSettings.getValue("Recast", "polygonizationEdgeMaxLen")));
    tileMesh->edgeMaxError = static_cast<float>(atof(projectSettings.getValue("Recast", "polygonizationEdgeMaxError")));
    tileMesh->vertsPerPoly = static_cast<float>(atof(projectSettings.getValue("Recast", "polygonizationVertsPerPoly")));
    tileMesh->detailSampleDist = static_cast<float>(atof(projectSettings.getValue("Recast", "detailSampleDist")));
    tileMesh->detailSampleMaxError =
        static_cast<float>(atof(projectSettings.getValue("Recast", "detailSampleMaxError")));
    tileMesh->tileSize = static_cast<float>(atof(projectSettings.getValue("Recast", "tilingTileSize")));
}

void RecastAdapter::saveSettings() const {
    ProjectSettings& projectSettings = ProjectSettings::getInstance();
    projectSettings.setValue("Recast", "cellSize", std::to_string(tileMesh->cellSize));
    projectSettings.setValue("Recast", "cellHeight", std::to_string(tileMesh->cellHeight));
    projectSettings.setValue("Recast", "agentHeight", std::to_string(tileMesh->agentHeight));
    projectSettings.setValue("Recast", "agentRadius", std::to_string(tileMesh->agentRadius));
    projectSettings.setValue("Recast", "agentMaxClimb", std::to_string(tileMesh->agentMaxClimb));
    projectSettings.setValue("Recast", "agentMaxSlope", std::to_string(tileMesh->agentMaxSlope));
    projectSettings.setValue("Recast", "regionMinSize", std::to_string(tileMesh->regionMinSize));
    projectSettings.setValue("Recast", "regionMergeSize", std::to_string(tileMesh->regionMergeSize));
    projectSettings.setValue(
        "Recast", "filterLowHangingObstacles", std::to_string(tileMesh->filterLowHangingObstacles));
    projectSettings.setValue("Recast", "filterLedgeSpans", std::to_string(tileMesh->filterLedgeSpans));
    projectSettings.setValue(
        "Recast", "filterWalkableLowHeightSpans", std::to_string(tileMesh->filterWalkableLowHeightSpans));
    projectSettings.setValue("Recast", "polygonizationEdgeMaxLen", std::to_string(tileMesh->edgeMaxLen));
    projectSettings.setValue("Recast", "polygonizationEdgeMaxError", std::to_string(tileMesh->edgeMaxError));
    projectSettings.setValue("Recast", "polygonizationVertsPerPoly", std::to_string(tileMesh->vertsPerPoly));
    projectSettings.setValue("Recast", "detailSampleDist", std::to_string(tileMesh->detailSampleDist));
    projectSettings.setValue("Recast", "detailSampleMaxError", std::to_string(tileMesh->detailSampleMaxError));
    projectSettings.setValue("Recast", "tilingTileSize", std::to_string(tileMesh->tileSize));
    switch (tileMesh->partitionType) {
    case RecastPartitionType::Monotone:
        projectSettings.setValue("Recast", "partitionType", "SAMPLE_PARTITION_MONOTONE");
        break;
    case RecastPartitionType::Layers:
        projectSettings.setValue("Recast", "partitionType", "SAMPLE_PARTITION_LAYERS");
        break;
    case RecastPartitionType::Watershed:
    default:
        projectSettings.setValue("Recast", "partitionType", "SAMPLE_PARTITION_WATERSHED");
        break;
    }
}

Vec3 RecastAdapter::convertFromNavPowerToRecast(Vec3 pos) {
    return {pos.X, pos.Z, -pos.Y};
}

Vec3 RecastAdapter::convertFromRecastToNavPower(Vec3 pos) {
    return {pos.X, -pos.Z, pos.Y};
}

std::vector<Vec3> RecastAdapter::getEdges(const dtNavMeshQuery* navQuery, const dtPolyRef polyRef) {
    if (!navQuery) {
        return {};
    }

    const dtNavMesh* mesh = navQuery->getAttachedNavMesh();
    if (!mesh) {
        return {};
    }

    unsigned int salt = 0;
    unsigned int tileIndex = 0;
    unsigned int polyIndex = 0;
    mesh->decodePolyId(polyRef, salt, tileIndex, polyIndex);
    const dtMeshTile* tile = mesh->getTile(tileIndex);
    const dtPoly& poly = tile->polys[polyIndex];
    std::vector<Vec3> edges;
    edges.reserve(poly.vertCount);
    for (int vi = 0; vi < poly.vertCount; vi++) {
        Vec3 recastPos = {
            tile->verts[poly.verts[vi] * 3], tile->verts[poly.verts[vi] * 3 + 1], tile->verts[poly.verts[vi] * 3 + 2]};
        edges.push_back(recastPos);
    }
    return edges;
}

Vec3 RecastAdapter::calculateNormal(dtNavMeshQuery* navQuery, const dtPolyRef polyRef) const {
    const std::vector<Vec3> edges = getEdges(navQuery, polyRef);
    if (edges.size() < 3) {
        return {0.0f, 1.0f, 0.0f};
    }
    const Vec3 v0 = edges.at(0);
    const Vec3 v1 = edges.at(1);
    const Vec3 v2 = edges.at(2);

    const Vec3 vec1 = v1 - v0;
    const Vec3 vec2 = v2 - v0;
    const Vec3 cross = vec1.Cross(vec2);
    return cross.GetUnitVec();
}

Vec3 RecastAdapter::calculateCentroid(dtNavMeshQuery* navQuery, const dtPolyRef polyRef) const {
    const std::vector<Vec3> edges = getEdges(navQuery, polyRef);
    if (edges.empty()) {
        return {0.0f, 0.0f, 0.0f};
    }

    const Vec3 normal = calculateNormal(navQuery, polyRef);
    const Vec3 v0 = edges.at(0);
    const Vec3 v1 = edges.at(1);

    const Vec3 u = (v1 - v0).GetUnitVec();
    const Vec3 v = u.Cross(normal).GetUnitVec();

    std::vector<Vec3> mappedPoints;
    for (auto edge : edges) {
        Vec3 relativePos = edge - v0;
        const float uCoord = relativePos.Dot(u);
        const float vCoord = relativePos.Dot(v);
        auto uvv = Vec3(uCoord, vCoord, 0.0);
        mappedPoints.push_back(uvv);
    }
    float sum = 0;
    for (int i = 0; i < mappedPoints.size(); i++) {
        const int nextI = (i + 1) % mappedPoints.size();
        sum += mappedPoints[i].X * mappedPoints[nextI].Y - mappedPoints[nextI].X * mappedPoints[i].Y;
    }

    float sumX = 0;
    float sumY = 0;
    for (int i = 0; i < mappedPoints.size(); i++) {
        const int nextI = (i + 1) % mappedPoints.size();
        const float x0 = mappedPoints[i].X;
        const float x1 = mappedPoints[nextI].X;
        const float y0 = mappedPoints[i].Y;
        const float y1 = mappedPoints[nextI].Y;

        const float doubleArea = (x0 * y1) - (x1 * y0);
        sumX += (x0 + x1) * doubleArea;
        sumY += (y0 + y1) * doubleArea;
    }

    if (constexpr float areaEpsilon = 1e-9f; std::abs(sum) < areaEpsilon * 2.0f) {
        Logger::log(NK_WARN,
            ("calculateCentroid: Polygon " + std::to_string(polyRef) + " has near-zero area (" +
                std::to_string(sum / 2.0f) + "). Returning average of vertices.")
                .c_str());
        Vec3 averagePos(0.0f, 0.0f, 0.0f);
        if (edges.empty()) {
            return averagePos;
        }
        for (const auto& edge : edges) {
            averagePos = averagePos + edge;
        }
        return averagePos / static_cast<float>(edges.size());
    }

    const float cu = sumX / (3.0 * sum);
    const float cv = sumY / (3.0 * sum);

    const auto cucv = Vec3(1, cu, cv);
    const auto xuv = Vec3(v0.X, u.X, v.X);
    const auto yuv = Vec3(v0.Y, u.Y, v.Y);
    const auto zuv = Vec3(v0.Z, u.Z, v.Z);
    float x = xuv.Dot(cucv);
    float y = yuv.Dot(cucv);
    float z = zuv.Dot(cucv);
    return {x, y, z};
}

const dtNavMesh* RecastAdapter::getNavMesh() const {
    return tileMesh->getNavMesh();
}

/**
 * Find up to the maxPolys closest polys within the specified radius of the position which are reachable from the
 * starting area.
 * @param navpowerPos
 * @param start
 * @param maxPolys
 * @return
 */
std::vector<dtPolyRef> RecastAdapter::getClosestReachablePolys(
    dtNavMeshQuery* navQuery, const Vec3 navpowerPos, const dtPolyRef start, const int maxPolys) const {
    std::vector<dtPolyRef> polys;
    const dtNavMesh* navMesh = tileMesh->getNavMesh();
    if (!navMesh || !navQuery || start == 0) {
        return polys;
    }

    constexpr float radius = 3.0f;
    const Vec3 recastPos = convertFromNavPowerToRecast(navpowerPos);
    const float centerRecastPos[3] = {recastPos.X, recastPos.Y, recastPos.Z};

    dtPolyRef tempPolys[10];
    int actualPolyCount = 0;
    constexpr float halfExtents[3] = {radius, radius, radius};

    if (const dtStatus status =
            navQuery->queryPolygons(centerRecastPos, halfExtents, filter, tempPolys, &actualPolyCount, maxPolys);
        dtStatusFailed(status)) {
        Logger::log(NK_ERROR, "GetClosestReachableAreas failed to query polygons.");
        return polys;
    }
    if (actualPolyCount == 0) {
        return polys;
    }

    for (int i = 0; i < actualPolyCount; ++i) {
        dtPolyRef endRef = tempPolys[i];
        if (start == endRef) {
            polys.push_back(endRef);
            continue;
        }

        float endRecastPos[3];
        if (dtStatusFailed(navQuery->closestPointOnPoly(endRef, centerRecastPos, endRecastPos, nullptr))) {
            continue;
        }
        float startRecastPos[3];
        if (dtStatusFailed(navQuery->closestPointOnPoly(start, centerRecastPos, startRecastPos, nullptr))) {
            continue;
        }

        if (isReachableWithinDistance(navQuery, start, endRef, startRecastPos, endRecastPos, filter, 3.19f)) {
            polys.push_back(endRef);
        }
    }

    return polys;
}

/**
 * Find up to the maxNumPolys closest areas within the specified radius of the position.
 * @param navPowerPos
 * @param maxPolys
 * @return
 */
std::vector<dtPolyRef> RecastAdapter::getClosestPolys(
    dtNavMeshQuery* navQuery, const Vec3 navPowerPos, const int maxPolys) const {
    std::vector<dtPolyRef> polys;
    const dtNavMesh* navMesh = tileMesh->getNavMesh();
    if (!navMesh || !navQuery) {
        return polys;
    }

    constexpr float radius = 1.0f;
    const Vec3 recastPos = convertFromNavPowerToRecast(navPowerPos);
    const float centerRecastPos[3] = {recastPos.X, recastPos.Y, recastPos.Z};

    dtPolyRef tempPolys[20];
    int actualPolyCount = 0;
    constexpr float halfExtents[3] = {radius, radius, radius};

    if (const dtStatus status =
            navQuery->queryPolygons(centerRecastPos, halfExtents, filter, tempPolys, &actualPolyCount, maxPolys);
        dtStatusFailed(status)) {
        Logger::log(NK_ERROR, "getClosestPolys failed to query polygons.");
        return polys;
    }

    for (int i = 0; i < actualPolyCount; ++i) {
        polys.push_back(tempPolys[i]);
    }
    return polys;
}
