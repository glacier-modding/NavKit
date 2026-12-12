#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/module/RecentFiles.h"

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/ProjectSettings.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/FilteredListPicker.h"
#include "../../include/NavKit/util/ScatterData.h"
#include "../../include/NavKit/model/InputGeometry.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include <nfd.h>
#include <wx/app.h>
#include <wx/arrstr.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choicdlg.h>
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

wxDialog* Scda::hScdaSettingsDialog = nullptr;
wxDialog* Scda::hScdaDialog = nullptr;
std::set<std::string> Scda::rpkgHashes;
std::mutex Scda::rpkgHashesMutex;

namespace {
    // A NavKit scatter box is named by the template instance it is in; the game's own containers by their own name, as
    // the template they are in is the whole scene.
    const std::string& boxName(const Json::Scatter& scatter) {
        return ScatterData::isBuiltByNavKit(scatter) && !scatter.convertedFromScda && !scatter.instanceName.empty()
            ? scatter.instanceName
            : scatter.name;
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

    std::vector<uint8_t> readFile(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            throw std::runtime_error("Could not open " + path.string() + ".");
        }
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    std::string upper(std::string text) {
        std::ranges::transform(
            text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return text;
    }

    glm::vec3 toRenderCoordinates(const glm::vec3& game) {
        return {game.x, game.z, -game.y};
    }

    // Told apart from each other, and from the green Navp and the Airg.
    constexpr std::array<glm::vec4, 6> kindColors = {glm::vec4(0.55f, 1.0f, 0.3f, 1.0f),
        glm::vec4(1.0f, 0.85f, 0.25f, 1.0f), glm::vec4(0.3f, 0.95f, 0.85f, 1.0f), glm::vec4(1.0f, 0.5f, 0.75f, 1.0f),
        glm::vec4(0.75f, 0.6f, 1.0f, 1.0f), glm::vec4(1.0f, 0.6f, 0.3f, 1.0f)};
} // namespace

Scda::OfficialScdas Scda::readOfficialScdas(const std::vector<Json::Scatter>& scatters,
    const std::function<std::filesystem::path(const std::string& hash)>& extract, std::vector<std::string>& warnings) {
    OfficialScdas officials;
    for (const Json::Scatter& scatter : scatters) {
        if (!ScatterData::isBuiltByNavKit(scatter) || !scatter.convertedFromScda) {
            continue;
        }
        const std::string hash = ScatterData::builtHash(scatter);
        if (officials.contains(hash)) {
            continue;
        }
        try {
            officials[hash] = ScatterData::decode(readFile(extract(hash)));
        } catch (const std::exception& error) {
            warnings.push_back("Could not read the official SCDA " + hash + " of scatter container '" +
                boxName(scatter) + "': " + error.what());
        }
    }
    return officials;
}

Scda::Result Scda::build(const std::vector<Json::Scatter>& scatters,
    const std::vector<std::array<glm::vec3, 3>>& triangles, const std::filesystem::path& directory,
    const OfficialScdas& officials) const {
    Result result;
    for (const Json::Scatter& scatter : scatters) {
        if (!ScatterData::isBuiltByNavKit(scatter)) {
            continue;
        }
        const std::string path = ScatterData::builtPath(scatter);
        const std::string hash = ScatterData::builtHash(scatter);
        if (disabled.contains(hash)) {
            continue;
        }
        if (!ScatterData::hasPrimitives(scatter)) {
            result.warnings.push_back("Scatter box '" + boxName(scatter) +
                "' has no meshes in its scatter materials, so it gets no SCDA. Extract the scene again with the "
                "latest NavKitSDKMod.");
            continue;
        }
        const std::vector<ScatterData::Kind>* official = nullptr;
        if (scatter.convertedFromScda) {
            const auto found = officials.find(hash);
            if (found == officials.end()) {
                result.warnings.push_back("Scatter container '" + boxName(scatter) +
                    "' keeps the official SCDA, as it could not be read to tell where the plants go.");
                continue;
            }
            official = &found->second;
            if (std::ranges::all_of(*official, [](const ScatterData::Kind& kind) { return kind.instances.empty(); })) {
                result.warnings.push_back("Scatter container '" + boxName(scatter) +
                    "' keeps the official SCDA, as it has no plants to place.");
                continue;
            }
        }
        const std::vector<ScatterData::Kind> kinds = ScatterData::scatter(scatter, triangles, maximumSlope, official);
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
        Built built{path, hash, boxName(scatter), directory / (hash + ".SCDA"), directory / (hash + ".SCDA.meta.json"),
            directory / (hash + ".SCDA.metadata.json"), count, upper(scatter.scatterData) != hash};
        std::filesystem::create_directories(directory);
        const std::vector<uint8_t> bytes = ScatterData::encode(kinds);
        writeFile(built.file, reinterpret_cast<const char*>(bytes.data()), bytes.size());
        const std::string meta = ScatterData::metaJson(path, hash, bytes.size(), kinds);
        writeFile(built.metaFile, meta.data(), meta.size());
        const std::string metadata = ScatterData::metadataJson(path.empty() ? hash : path, kinds);
        writeFile(built.metadataFile, metadata.data(), metadata.size());
        if (built.needsScatterData) {
            result.warnings.push_back(
                "Set m_ScatterData of scatter box '" + built.name + "' to " + path + " (" + hash + ").");
        }
        result.built.push_back(std::move(built));
    }
    return result;
}

std::vector<std::array<glm::vec3, 3>> Scda::groundTriangles(const GlbMesh& mesh) const {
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
        const std::string hash = ScatterData::builtHash(scatter);
        if (std::ranges::any_of(built, [&hash](const Built& one) { return one.hash == hash; })) {
            scatter.scatterData = hash;
        }
    }
}

bool Scda::canBuild() const {
    const InputGeometry* inputGeom = RecastAdapter::getInstance().inputGeom;
    const bool glbReady =
        SceneMesh::getInstance().state.loaded && inputGeom != nullptr && inputGeom->getMesh() != nullptr;
    return !building && glbReady && NavKitSettings::getInstance().hasOutputFolder() && !scatterBoxes().empty();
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
            // The converted containers of the game's only get plants where their official SCDAs have them.
            std::vector<std::string> readWarnings;
            const OfficialScdas officials = readOfficialScdas(
                scatters,
                [](const std::string& hash) {
                    if (!Rpkg::canExtract() || Rpkg::extractResourcesFromRpkgs({hash}, SCDA_RESOURCE) != 0) {
                        throw std::runtime_error("set the HITMAN folder in NavKit Settings to extract it.");
                    }
                    return std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / FOLDER_NAME / "rpkg" /
                        (hash + ".SCDA");
                },
                readWarnings);
            result = build(scatters, triangles, directory, officials);
            result.warnings.insert(result.warnings.begin(), readWarnings.begin(), readWarnings.end());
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
            wxTheApp->CallAfter([built = std::move(result.built)] {
                useBuilt(built);
                std::vector<std::filesystem::path> files;
                for (const Built& one : built) {
                    files.push_back(one.file);
                }
                getInstance().loadFiles(files, false);
            });
        }
        Menu::updateMenuState();
    });
}

void Scda::clear() {
    backgroundWorker.reset();
    disabled.clear();
    clearLoaded();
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
        const std::string hash = ScatterData::builtHash(*boxes[index]);
        if (boxList->IsChecked(index)) {
            disabled.erase(hash);
        } else {
            disabled.insert(hash);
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
    // This runs with every menu update, many times a second while SCDAs load: a box is only checked or unchecked when
    // it changed, as each redraws it, which made the list flicker.
    for (size_t index = 0; index < boxes.size(); ++index) {
        const auto item = static_cast<unsigned int>(index);
        if (const bool checked = !scda.disabled.contains(ScatterData::builtHash(*boxes[index]));
            boxList->IsChecked(item) != checked) {
            boxList->Check(item, checked);
        }
    }
    if (wxWindow* build = hScdaSettingsDialog->FindWindow(IDC_BUTTON_SCDA_BUILD);
        build != nullptr && build->IsEnabled() != scda.canBuild()) {
        build->Enable(scda.canBuild());
    }
}

std::optional<size_t> Scda::scatterForFile(
    const std::vector<Json::Scatter>& scatters, const std::filesystem::path& file) {
    std::filesystem::path stem = file.filename();
    while (stem.has_extension()) {
        stem = stem.stem();
    }
    const std::string hash = upper(stem.string());
    for (size_t index = 0; index < scatters.size(); ++index) {
        if (!scatters[index].scatterData.empty() && upper(scatters[index].scatterData) == hash) {
            return index;
        }
    }
    for (size_t index = 0; index < scatters.size(); ++index) {
        if (ScatterData::isBuiltByNavKit(scatters[index]) && ScatterData::builtHash(scatters[index]) == hash) {
            return index;
        }
    }
    return std::nullopt;
}

std::vector<CoreProfileVertex> Scda::instanceLines(
    const Json::Scatter& scatter, const std::vector<ScatterData::Kind>& kinds) {
    std::vector<CoreProfileVertex> lines;
    size_t count = 0;
    for (const ScatterData::Kind& kind : kinds) {
        count += kind.instances.size();
    }
    lines.reserve(24 + count * 2);
    const auto add = [&lines](const glm::vec3& game, const glm::vec4& color) {
        lines.push_back({toRenderCoordinates(game), glm::vec3(0, 1, 0), color, glm::vec2(0)});
    };

    const glm::vec3 half(scatter.halfSize.x, scatter.halfSize.y, scatter.halfSize.z);
    const glm::vec3 x(scatter.transform.x.x, scatter.transform.x.y, scatter.transform.x.z);
    const glm::vec3 y(scatter.transform.y.x, scatter.transform.y.y, scatter.transform.y.z);
    const glm::vec3 z(scatter.transform.z.x, scatter.transform.z.y, scatter.transform.z.z);
    const glm::vec3 origin(scatter.transform.t.x, scatter.transform.t.y, scatter.transform.t.z);
    const auto corner = [&](const int index) {
        const glm::vec3 sign(index & 1 ? 1.0f : -1.0f, index & 2 ? 1.0f : -1.0f, index & 4 ? 1.0f : -1.0f);
        return origin + x * (sign.x * half.x) + y * (sign.y * half.y) + z * (sign.z * half.z);
    };
    constexpr glm::vec4 boxColor(0.9f, 0.9f, 0.9f, 0.6f);
    for (int from = 0; from < 8; ++from) {
        for (const int axis : {1, 2, 4}) {
            if ((from & axis) == 0) {
                add(corner(from), boxColor);
                add(corner(from | axis), boxColor);
            }
        }
    }

    for (size_t kindIndex = 0; kindIndex < kinds.size(); ++kindIndex) {
        const glm::vec4 tip = kindColors[kindIndex % kindColors.size()];
        const glm::vec4 base(tip.r * 0.35f, tip.g * 0.35f, tip.b * 0.35f, 1.0f);
        for (const ScatterData::Instance& instance : kinds[kindIndex].instances) {
            const glm::vec3 position = ScatterData::worldPosition(scatter, instance);
            add(position, base);
            add(position + ScatterData::worldUp(scatter, instance) * (0.5f * instance.scale), tip);
        }
    }
    return lines;
}

std::string Scda::boxKey(const Json::Scatter& scatter) {
    return scatter.instanceId + "/" + scatter.id;
}

void Scda::show(const Json::Scatter& scatter, const std::vector<ScatterData::Kind>& kinds, const std::string& name) {
    auto shown = std::make_unique<Loaded>();
    shown->boxKey = boxKey(scatter);
    shown->name = name;
    for (const ScatterData::Kind& kind : kinds) {
        shown->instanceCount += kind.instances.size();
    }
    shown->lines = instanceLines(scatter, kinds);
    {
        std::lock_guard lock(loadedMutex);
        const auto existing =
            std::ranges::find_if(loaded, [&shown](const auto& one) { return one->boxKey == shown->boxKey; });
        if (existing != loaded.end()) {
            loadedAwaitingRelease.push_back(std::move(*existing));
            *existing = std::move(shown);
        } else {
            loaded.push_back(std::move(shown));
        }
    }
    Menu::updateMenuState();
}

void Scda::loadFiles(const std::vector<std::filesystem::path>& files, const bool askForBox) {
    const std::vector<Json::Scatter>& scatters = Scene::getInstance().scatters;
    for (const std::filesystem::path& file : files) {
        const std::string fileName = file.filename().string();
        std::vector<ScatterData::Kind> kinds;
        try {
            kinds = ScatterData::decode(readFile(file));
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Failed to load SCDA %s: %s", fileName.c_str(), error.what());
            if (askForBox) {
                ErrorHandler::openErrorDialog("Error loading SCDA " + fileName + ": " + error.what());
            }
            continue;
        }
        std::optional<size_t> scatterIndex = scatterForFile(scatters, file);
        if (!scatterIndex && askForBox) {
            if (scatters.empty()) {
                ErrorHandler::openErrorDialog("The scene has no scatter boxes to show SCDA " + fileName +
                    " in. Open the scene that has its scatter box first.");
                continue;
            }
            wxArrayString choices;
            for (const Json::Scatter& scatter : scatters) {
                choices.Add(wxString::FromUTF8(boxName(scatter) + " (" + scatter.id + ")"));
            }
            wxSingleChoiceDialog dialog(getMainFrame(),
                wxString::FromUTF8(
                    "No scatter box in the scene uses " + fileName + ". Which box should it be shown in?"),
                "Open Scda", choices);
            if (dialog.ShowModal() == wxID_OK && dialog.GetSelection() >= 0) {
                scatterIndex = static_cast<size_t>(dialog.GetSelection());
            }
        }
        if (!scatterIndex) {
            Logger::log(NK_WARN, "No scatter box in the scene uses SCDA %s, so it is not shown.", fileName.c_str());
            continue;
        }
        const Json::Scatter& scatter = scatters[*scatterIndex];
        show(scatter, kinds, fileName);
        size_t count = 0;
        for (const ScatterData::Kind& kind : kinds) {
            count += kind.instances.size();
        }
        Logger::log(NK_INFO, "Loaded SCDA %s in scatter box '%s': %zu kinds, %zu instances.", fileName.c_str(),
            boxName(scatter).c_str(), kinds.size(), count);
    }
}

void Scda::handleOpenScdaClicked() {
    if (!canLoad()) {
        return;
    }
    nfdu8filteritem_t filters[1] = {{"Scda files", "SCDA"}};
    std::vector<std::filesystem::path> files;
    for (const std::string& fileName : FileUtil::openNfdLoadMultipleDialog(filters, 1)) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Scda, fileName);
        files.push_back(std::filesystem::u8path(fileName));
    }
    loadFiles(files, true);
}

bool Scda::canLoad() const {
    return Scene::getInstance().state.loaded;
}

size_t Scda::loadedCount() const {
    std::lock_guard lock(loadedMutex);
    return loaded.size();
}

void Scda::renderScatterData() {
    std::lock_guard lock(loadedMutex);
    for (const auto& one : loadedAwaitingRelease) {
        one->buffer.release();
    }
    loadedAwaitingRelease.clear();
    if (!showScda) {
        return;
    }
    const Renderer& renderer = Renderer::getInstance();
    for (const auto& one : loaded) {
        if (!one->uploaded) {
            one->buffer.upload(one->lines);
            one->uploaded = true;
        }
        one->buffer.draw(GL_LINES, glm::mat4(1.0f), renderer.view, renderer.projection);
    }
}

void Scda::clearLoaded() {
    {
        std::lock_guard lock(loadedMutex);
        std::ranges::move(loaded, std::back_inserter(loadedAwaitingRelease));
        loaded.clear();
    }
    Menu::updateMenuState();
}

std::vector<std::string> Scda::rpkgPickerItems(
    const std::vector<Json::Scatter>& scatters, const std::set<std::string>& rpkgHashes) {
    std::vector<std::string> items;
    std::set<std::string> listed;
    for (const Json::Scatter& scatter : scatters) {
        const std::string hash = upper(scatter.scatterData);
        if (rpkgHashes.contains(hash) && listed.insert(hash).second) {
            items.push_back(boxName(scatter) + " (" + hash + ")");
        }
    }
    for (const std::string& hash : rpkgHashes) {
        if (!listed.contains(hash)) {
            items.push_back(hash);
        }
    }
    return items;
}

std::string Scda::hashOfPickerItem(const std::string& item) {
    const size_t open = item.rfind('(');
    if (!item.empty() && item.back() == ')' && open != std::string::npos) {
        return item.substr(open + 1, item.size() - open - 2);
    }
    return item;
}

void Scda::showExtractScdaDialog() {
    if (hScdaDialog != nullptr) {
        hScdaDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Scda from resource package", wxDefaultPosition,
        wxSize(750, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hScdaDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_SCDA, true);
    {
        std::lock_guard lock(rpkgHashesMutex);
        picker->setItems(rpkgPickerItems(Scene::getInstance().scatters, rpkgHashes));
    }
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Scdas");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(new wxStaticText(dialog, wxID_ANY,
                   "Scda files in resource packages (Rpkg) to extract and show (Ctrl/Shift-click for several). The "
                   "scene's scatter boxes come first."),
        0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [this, dialog, picker](wxCommandEvent&) {
        std::vector<std::string> hashes;
        for (const std::string& selection : picker->getSelections()) {
            hashes.push_back(hashOfPickerItem(selection));
        }
        // Closed first: extractFromRpkgs may ask which box an SCDA goes in.
        dialog->Close();
        extractFromRpkgs(hashes);
    });
    cancel->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) { dialog->Close(); });
    picker->onActivate([open] {
        wxCommandEvent clickEvent(wxEVT_BUTTON, open->GetId());
        clickEvent.SetEventObject(open);
        open->ProcessWindowEvent(clickEvent);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hScdaDialog == dialog) {
            hScdaDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

bool Scda::extractFromRpkgs(const std::vector<std::string>& hashes) {
    if (hashes.empty()) {
        return false;
    }
    if (Rpkg::extractResourcesFromRpkgs(hashes, SCDA_RESOURCE) != 0) {
        return false;
    }
    const std::filesystem::path folder =
        std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / FOLDER_NAME / "rpkg";
    std::vector<std::filesystem::path> files;
    for (const std::string& hash : hashes) {
        const std::filesystem::path file = folder / (hash + ".SCDA");
        if (std::error_code error; std::filesystem::is_regular_file(file, error)) {
            files.push_back(file);
        } else {
            Logger::log(NK_ERROR, "Could not extract SCDA %s from the RPKG files.", hash.c_str());
        }
    }
    loadFiles(files, true);
    return files.size() == hashes.size();
}
