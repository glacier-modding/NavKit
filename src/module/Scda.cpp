#include "../../include/NavKit/module/Scda.h"

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/ProjectSettings.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/ScatterData.h"
#include "../../include/RecastDemo/InputGeom.h"
#include "../../include/RecastDemo/MeshLoaderGlb.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#include <wx/app.h>
#include <wx/arrstr.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

wxDialog* Scda::hScdaSettingsDialog = nullptr;

namespace {
    const std::string& boxName(const Json::Scatter& scatter) {
        return scatter.instanceName.empty() ? scatter.name : scatter.instanceName;
    }

    std::vector<const Json::Scatter*> scatterBoxes() {
        std::vector<const Json::Scatter*> boxes;
        for (const Json::Scatter& scatter : Scene::getInstance().scatters) {
            if (ScatterData::isBuiltByNavKit(scatter)) {
                boxes.push_back(&scatter);
            }
        }
        return boxes;
    }

    void writeFile(const std::filesystem::path& path, const char* data, const size_t size) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(data, static_cast<std::streamsize>(size));
        file.close();
        if (!file) {
            throw std::runtime_error("Could not write " + path.string() + ".");
        }
    }
} // namespace

Scda::Result Scda::build(const std::vector<Json::Scatter>& scatters,
    const std::vector<std::array<glm::vec3, 3>>& triangles, const std::filesystem::path& directory) const {
    Result result;
    for (const Json::Scatter& scatter : scatters) {
        const std::string path = ScatterData::scatterDataPath(scatter);
        if (!ScatterData::isBuiltByNavKit(scatter) || disabled.contains(path)) {
            continue;
        }
        const std::vector<ScatterData::Kind> kinds = ScatterData::scatter(scatter, triangles, maximumSlope);
        size_t count = 0;
        bool tooLarge = false;
        for (const ScatterData::Kind& kind : kinds) {
            count += kind.instances.size();
            tooLarge |= std::ranges::any_of(kind.instances,
                [](const ScatterData::Instance& instance) { return instance.scale > ScatterData::maximumScale; });
        }
        if (count == 0) {
            result.warnings.push_back(
                "Scatter box '" + boxName(scatter) + "' has no ground to scatter on in its box, so it gets no SCDA.");
            continue;
        }
        if (tooLarge) {
            result.warnings.push_back("Scatter box '" + boxName(scatter) +
                "' has sizes above 5, the most that an SCDA can hold; they become 5.");
        }
        const std::string hash = ScatterData::pathHash(path);
        Built built{path, hash, boxName(scatter), directory / (hash + ".SCDA"), directory / (hash + ".SCDA.meta.json"),
            directory / (hash + ".SCDA.metadata.json"), count, scatter.scatterData != hash};
        std::filesystem::create_directories(directory);
        const std::vector<uint8_t> bytes = ScatterData::encode(kinds);
        writeFile(built.file, reinterpret_cast<const char*>(bytes.data()), bytes.size());
        const std::string meta = ScatterData::metaJson(path, bytes.size(), kinds);
        writeFile(built.metaFile, meta.data(), meta.size());
        const std::string metadata = ScatterData::metadataJson(path, kinds);
        writeFile(built.metadataFile, metadata.data(), metadata.size());
        if (built.needsScatterData) {
            result.warnings.push_back(
                "Set m_ScatterData of scatter box '" + built.name + "' to " + path + " (" + hash + ").");
        }
        result.built.push_back(std::move(built));
    }
    return result;
}

std::vector<std::array<glm::vec3, 3>> Scda::groundTriangles(const rcMeshLoaderGlb& mesh) const {
    const float* vertices = mesh.getVerts();
    const int* indices = mesh.getTris();
    const unsigned char* water = skipWater ? mesh.getWaterTris() : nullptr;
    std::vector<std::array<glm::vec3, 3>> triangles;
    triangles.reserve(mesh.getTriCount());
    for (int index = 0; index < mesh.getTriCount(); ++index) {
        if (water != nullptr && water[index] != 0) {
            continue;
        }
        std::array<glm::vec3, 3> triangle;
        for (int corner = 0; corner < 3; ++corner) {
            // The GLB is y-up: the game's (x, y, z) is the GLB's (x, -z, y).
            const float* vertex = &vertices[indices[index * 3 + corner] * 3];
            triangle[corner] = {vertex[0], -vertex[2], vertex[1]};
        }
        triangles.push_back(triangle);
    }
    return triangles;
}

void Scda::useBuilt(const std::vector<Built>& built) {
    for (Json::Scatter& scatter : Scene::getInstance().scatters) {
        if (!ScatterData::isBuiltByNavKit(scatter)) {
            continue;
        }
        const std::string path = ScatterData::scatterDataPath(scatter);
        if (std::ranges::any_of(built, [&path](const Built& one) { return one.path == path; })) {
            scatter.scatterData = ScatterData::pathHash(path);
        }
    }
}

bool Scda::canBuild() const {
    const InputGeom* inputGeom = RecastAdapter::getInstance().inputGeom;
    const bool glbReady = SceneMesh::getInstance().glbLoaded && inputGeom != nullptr && inputGeom->getMesh() != nullptr;
    return !building && glbReady && NavKitSettings::getInstance().outputSet && !scatterBoxes().empty();
}

void Scda::handleBuildClicked() {
    if (!canBuild()) {
        return;
    }
    building = true;
    Gui::getInstance().showLog = true;
    Menu::updateMenuState();
    const std::filesystem::path directory =
        std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / FOLDER_NAME;
    backgroundWorker.emplace([this, directory, scatters = Scene::getInstance().scatters,
                                 triangles = groundTriangles(*RecastAdapter::getInstance().inputGeom->getMesh())] {
        Logger::log(NK_INFO, "Building SCDAs from %zu triangles...", triangles.size());
        Result result;
        try {
            result = build(scatters, triangles, directory);
            for (const Built& built : result.built) {
                Logger::log(NK_INFO, "Built SCDA %s of scatter box '%s': %zu instances.", built.hash.c_str(),
                    built.name.c_str(), built.instanceCount);
            }
            for (const std::string& warning : result.warnings) {
                Logger::log(NK_WARN, "%s", warning.c_str());
            }
            Logger::log(NK_INFO, "Built %zu SCDAs in %s.", result.built.size(), directory.string().c_str());
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Failed to build SCDAs: %s", error.what());
            ErrorHandler::openErrorDialog(std::string("Error building SCDAs: ") + error.what());
        }
        building = false;
        if (wxTheApp != nullptr) {
            wxTheApp->CallAfter([built = std::move(result.built)] { useBuilt(built); });
        }
        Menu::updateMenuState();
    });
}

void Scda::clear() {
    backgroundWorker.reset();
    disabled.clear();
}

void Scda::loadSettings() {
    const ProjectSettings& settings = ProjectSettings::getInstance();
    maximumSlope = std::clamp(static_cast<float>(std::atof(settings.getValue("Scda", "maximumSlope"))), 0.0f, 89.0f);
    skipWater = settings.getValue("Scda", "skipWater") == std::string("true");
}

void Scda::saveSettings() const {
    ProjectSettings& settings = ProjectSettings::getInstance();
    settings.setValue("Scda", "maximumSlope", std::to_string(static_cast<int>(maximumSlope)));
    settings.setValue("Scda", "skipWater", skipWater ? "true" : "false");
}

void Scda::showSettingsDialog() {
    if (hScdaSettingsDialog != nullptr) {
        hScdaSettingsDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Scda Settings");
    hScdaSettingsDialog = dialog;
    auto* content = new wxBoxSizer(wxVERTICAL);
    content->Add(new wxStaticText(dialog, wxID_ANY, "Scatter boxes to build:"), 0, wxLEFT | wxRIGHT | wxTOP, 10);
    auto* boxList = new wxCheckListBox(dialog, IDC_CHECKLIST_SCDA_BOXES, wxDefaultPosition, wxSize(360, 160));
    content->Add(boxList, 1, wxEXPAND | wxALL, 10);
    content->Add(new wxStaticText(dialog, wxID_ANY, "Project Settings:"), 0, wxLEFT | wxRIGHT, 10);
    auto* slopeRow = new wxBoxSizer(wxHORIZONTAL);
    slopeRow->Add(new wxStaticText(dialog, wxID_ANY, "Steepest ground (degrees):"), 0, wxALIGN_CENTER_VERTICAL);
    auto* slope = new wxSpinCtrl(dialog, IDC_SPIN_SCDA_MAXIMUM_SLOPE, wxEmptyString, wxDefaultPosition, wxDefaultSize,
        wxSP_ARROW_KEYS, 0, 89, static_cast<int>(maximumSlope));
    slopeRow->Add(slope, 0, wxLEFT, 8);
    content->Add(slopeRow, 0, wxALL, 10);
    auto* water = new wxCheckBox(dialog, IDC_CHECK_SCDA_SKIP_WATER, "Nothing on water");
    water->SetValue(skipWater);
    content->Add(water, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* build = new wxButton(dialog, IDC_BUTTON_SCDA_BUILD, "Build SCDAs");
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    buttons->Add(build, 0, wxRIGHT, 8);
    buttons->Add(reset);
    content->Add(buttons, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    dialog->SetSizerAndFit(content);
    updateSettingsDialogList();

    boxList->Bind(wxEVT_CHECKLISTBOX, [this, boxList](const wxCommandEvent& event) {
        const std::vector<const Json::Scatter*> boxes = scatterBoxes();
        const int index = event.GetInt();
        if (index < 0 || static_cast<size_t>(index) >= boxes.size()) {
            return;
        }
        const std::string path = ScatterData::scatterDataPath(*boxes[index]);
        if (boxList->IsChecked(index)) {
            disabled.erase(path);
        } else {
            disabled.insert(path);
        }
    });
    slope->Bind(wxEVT_SPINCTRL, [this](const wxSpinEvent& event) {
        maximumSlope = static_cast<float>(event.GetPosition());
        saveSettings();
        Menu::updateMenuState();
    });
    water->Bind(wxEVT_CHECKBOX, [this](const wxCommandEvent& event) {
        skipWater = event.IsChecked();
        saveSettings();
        Menu::updateMenuState();
    });
    build->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { handleBuildClicked(); });
    reset->Bind(wxEVT_BUTTON, [this, slope, water](wxCommandEvent&) {
        maximumSlope = DEFAULT_MAXIMUM_SLOPE;
        skipWater = true;
        slope->SetValue(static_cast<int>(maximumSlope));
        water->SetValue(skipWater);
        saveSettings();
        Menu::updateMenuState();
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hScdaSettingsDialog == dialog) {
            hScdaSettingsDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->CentreOnParent();
    dialog->Show();
}

void Scda::updateSettingsDialogList() {
    if (hScdaSettingsDialog == nullptr) {
        return;
    }
    auto* boxList = static_cast<wxCheckListBox*>(hScdaSettingsDialog->FindWindow(IDC_CHECKLIST_SCDA_BOXES));
    if (boxList == nullptr) {
        return;
    }
    const Scda& scda = getInstance();
    const std::vector<const Json::Scatter*> boxes = scatterBoxes();
    wxArrayString labels;
    for (const Json::Scatter* box : boxes) {
        labels.Add(wxString::FromUTF8(boxName(*box)));
    }
    if (boxList->GetStrings() != labels) {
        boxList->Set(labels);
    }
    for (size_t index = 0; index < boxes.size(); ++index) {
        boxList->Check(
            static_cast<unsigned int>(index), !scda.disabled.contains(ScatterData::scatterDataPath(*boxes[index])));
    }
    if (wxWindow* build = hScdaSettingsDialog->FindWindow(IDC_BUTTON_SCDA_BUILD)) {
        build->Enable(scda.canBuild());
    }
}
