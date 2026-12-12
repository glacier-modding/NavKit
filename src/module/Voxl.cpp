#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/FilteredListPicker.h"
#include "../../include/NavKit/model/InputGeometry.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <ranges>
#include <nfd.h>
#include <wx/button.h>
#include <wx/choicdlg.h>
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

namespace {
    // The most face vertices drawn for one VOXL, to keep a huge one within the GPU's memory.
    constexpr size_t maximumFaceVertices = 6'000'000;

    // From game coordinates (z up) to NavKit's render coordinates (y up).
    const glm::mat4 gameToRender(
        glm::vec4(1, 0, 0, 0), glm::vec4(0, 0, -1, 0), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 0, 1));

    std::string upperCase(std::string text) {
        std::ranges::transform(
            text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return text;
    }

    // A file named by its resource's hash, such as 00C30495ACD7992A.VOXL.
    std::string hashFromFileName(const std::string& fileName) {
        const std::string stem = std::filesystem::u8path(fileName).stem().string();
        if (stem.size() == 16 &&
            std::ranges::all_of(stem, [](const unsigned char c) { return std::isxdigit(c) != 0; })) {
            return upperCase(stem);
        }
        return {};
    }

    std::string resourceFileName(const std::string& ioiString) {
        const size_t separator = ioiString.find_last_of('/');
        std::string fileName = separator == std::string::npos ? ioiString : ioiString.substr(separator + 1);
        if (const size_t pathEnd = fileName.find(']'); pathEnd != std::string::npos) {
            fileName.erase(pathEnd);
        }
        return fileName;
    }

    // Red where the air is tight, through yellow, to green where it is open.
    glm::vec3 clearanceColor(const uint8_t clearance) {
        const float t = std::clamp((static_cast<float>(clearance) - 1.0f) / 7.0f, 0.0f, 1.0f);
        const glm::vec3 tight(0.95f, 0.25f, 0.2f);
        const glm::vec3 middle(0.95f, 0.85f, 0.25f);
        const glm::vec3 open(0.25f, 0.85f, 0.4f);
        return t < 0.5f ? glm::mix(tight, middle, t * 2.0f) : glm::mix(middle, open, t * 2.0f - 1.0f);
    }

    void addLine(
        std::vector<CoreProfileVertex>& vertices, const glm::vec3& from, const glm::vec3& to, const glm::vec4& color) {
        constexpr glm::vec3 normal(0.0f, 0.0f, 1.0f);
        vertices.push_back({from, normal, color, {}});
        vertices.push_back({to, normal, color, {}});
    }
} // namespace

std::map<std::string, std::string> Voxl::voxlHashIoiStringMap;
std::mutex Voxl::voxlHashIoiStringMapMutex;
wxDialog* Voxl::hVoxlDialog = nullptr;

VoxelSpace::Placement Voxl::placementOf(const Json::VoxelSpace& voxelSpace) {
    VoxelSpace::Placement placement;
    const Json::Transform& transform = voxelSpace.transform;
    placement.objectToWorld = glm::mat4(glm::vec4(transform.x.x, transform.x.y, transform.x.z, 0.0f),
        glm::vec4(transform.y.x, transform.y.y, transform.y.z, 0.0f),
        glm::vec4(transform.z.x, transform.z.y, transform.z.z, 0.0f),
        glm::vec4(transform.t.x, transform.t.y, transform.t.z, 1.0f));
    placement.globalSize = glm::vec3(voxelSpace.globalSize.x, voxelSpace.globalSize.y, voxelSpace.globalSize.z);
    if (voxelSpace.voxelSize && *voxelSpace.voxelSize > 0.0f) {
        placement.voxelSize = *voxelSpace.voxelSize;
    }
    return placement;
}

const Json::VoxelSpace* Voxl::findVoxelSpace(
    const std::vector<Json::VoxelSpace>& voxelSpaces, const std::string& resourceHash, const std::string& entityId) {
    if (!resourceHash.empty()) {
        for (const Json::VoxelSpace& voxelSpace : voxelSpaces) {
            if (upperCase(voxelSpace.voxelData) == upperCase(resourceHash)) {
                return &voxelSpace;
            }
        }
    }
    if (!entityId.empty()) {
        for (const Json::VoxelSpace& voxelSpace : voxelSpaces) {
            if (voxelSpace.id == entityId) {
                return &voxelSpace;
            }
        }
    }
    return voxelSpaces.size() == 1 ? &voxelSpaces.front() : nullptr;
}

std::vector<std::array<glm::vec3, 3>> Voxl::glbTriangles(const GlbMesh& mesh) {
    const float* vertices = mesh.getVerts();
    const int* indices = mesh.getTris();
    std::vector<std::array<glm::vec3, 3>> triangles;
    triangles.reserve(mesh.getTriCount());
    for (int index = 0; index < mesh.getTriCount(); ++index) {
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

void Voxl::updatePlacements() {
    const Scene& scene = Scene::getInstance();
    if (scene.state.loading) {
        return;
    }
    static const std::vector<Json::VoxelSpace> none;
    const std::vector<Json::VoxelSpace>& sceneVoxelSpaces = scene.state.loaded ? scene.voxelSpaces : none;
    for (const auto& voxelSpace : voxelSpaces) {
        if (!voxelSpace->data) {
            continue;
        }
        const Json::VoxelSpace* entity =
            findVoxelSpace(sceneVoxelSpaces, voxelSpace->resourceHash, voxelSpace->entityId);
        const VoxelSpace::Placement placement =
            entity ? placementOf(*entity) : VoxelSpace::defaultPlacement(*voxelSpace->data);
        voxelSpace->placedInScene = entity != nullptr;
        voxelSpace->placement = placement;
        const glm::uvec3 gridSize = glm::max(placement.gridSize(), voxelSpace->data->leafExtent());
        if (gridSize != voxelSpace->renderedGridSize) {
            voxelSpace->renderGeometryDirty = true;
        }
    }
}

void Voxl::rebuildRenderGeometry(LoadedVoxelSpace& voxelSpace) {
    voxelSpace.renderGeometryDirty = false;
    voxelSpace.faceBuffer.upload({});
    voxelSpace.linkBuffer.upload({});
    voxelSpace.boundsBuffer.upload({});
    const VoxelSpace::Data& data = *voxelSpace.data;
    const glm::uvec3 gridSize = glm::max(voxelSpace.placement.gridSize(), data.leafExtent());
    voxelSpace.renderedGridSize = gridSize;
    if (gridSize.x == 0 || gridSize.y == 0 || gridSize.z == 0) {
        return;
    }

    std::vector<CoreProfileVertex> bounds;
    const glm::vec4 boundsColor(0.85f, 0.9f, 1.0f, 0.8f);
    const glm::vec3 size(gridSize);
    for (int axis = 0; axis < 3; ++axis) {
        const int a = (axis + 1) % 3;
        const int b = (axis + 2) % 3;
        for (int corner = 0; corner < 4; ++corner) {
            glm::vec3 from(0.0f);
            from[a] = (corner & 1) != 0 ? size[a] : 0.0f;
            from[b] = (corner & 2) != 0 ? size[b] : 0.0f;
            glm::vec3 to = from;
            to[axis] = size[axis];
            addLine(bounds, from, to, boundsColor);
        }
    }
    voxelSpace.boundsBuffer.upload(bounds);

    // The faces of the free space that meet blocked voxels: the shape of what the agents fly around.
    VoxelSpace::Grid grid;
    try {
        grid = VoxelSpace::gridFromData(data, gridSize);
    } catch (const std::exception& error) {
        Logger::log(NK_WARN, "Not drawing the faces of Voxl %s: %s", voxelSpace.name.c_str(), error.what());
        return;
    }
    std::vector<CoreProfileVertex> faces;
    bool truncated = false;
    for (const VoxelSpace::Leaf& leaf : data.leaves) {
        const glm::ivec3 corner(leaf.x, leaf.y, leaf.z);
        const int side = static_cast<int>(leaf.size());
        const glm::vec3 color = clearanceColor(leaf.clearanceVoxels);
        for (int axis = 0; axis < 3 && !truncated; ++axis) {
            const int u = axis == 0 ? 1 : 0;
            const int v = axis == 2 ? 1 : 2;
            for (const int sign : {1, -1}) {
                const int layer = sign > 0 ? corner[axis] + side : corner[axis] - 1;
                if (layer < 0 || layer >= static_cast<int>(gridSize[axis])) {
                    continue;
                }
                const float shade = axis == 2 ? (sign > 0 ? 1.0f : 0.55f) : axis == 0 ? 0.8f : 0.68f;
                const glm::vec4 faceColor(color * shade, 0.6f);
                glm::vec3 normal(0.0f);
                normal[axis] = static_cast<float>(sign);
                const float plane = static_cast<float>(sign > 0 ? corner[axis] + side : corner[axis]);
                glm::ivec3 cell;
                cell[axis] = layer;
                for (int a = 0; a < side; ++a) {
                    cell[u] = corner[u] + a;
                    for (int b = 0; b < side; ++b) {
                        cell[v] = corner[v] + b;
                        if (!grid.blocked(cell.x, cell.y, cell.z)) {
                            continue;
                        }
                        if (faces.size() + 6 > maximumFaceVertices) {
                            truncated = true;
                            break;
                        }
                        std::array<glm::vec3, 4> quad;
                        for (int k = 0; k < 4; ++k) {
                            quad[k][axis] = plane;
                            quad[k][u] = static_cast<float>(cell[u] + ((k == 1 || k == 2) ? 1 : 0));
                            quad[k][v] = static_cast<float>(cell[v] + (k >= 2 ? 1 : 0));
                        }
                        for (const int k : {0, 1, 2, 0, 2, 3}) {
                            faces.push_back({quad[k], normal, faceColor, {}});
                        }
                    }
                    if (truncated) {
                        break;
                    }
                }
            }
        }
    }
    if (truncated) {
        Logger::log(NK_WARN, "Voxl %s has too many faces to draw; drawing the first %zu.", voxelSpace.name.c_str(),
            maximumFaceVertices / 6);
    }
    voxelSpace.faceBuffer.upload(faces);

    // Links between the centres of neighbouring leaves: the graph the agents plan their flights on.
    std::vector<CoreProfileVertex> links;
    const glm::vec4 linkColor(0.35f, 0.75f, 1.0f, 0.45f);
    for (size_t i = 0; i < data.leaves.size(); ++i) {
        const VoxelSpace::Leaf& leaf = data.leaves[i];
        const glm::vec3 center = glm::vec3(leaf.x, leaf.y, leaf.z) + glm::vec3(static_cast<float>(leaf.size()) * 0.5f);
        for (uint32_t n = 0; n < leaf.neighbourCount; ++n) {
            const std::optional<uint32_t> other = data.neighbourLeaf(static_cast<size_t>(leaf.firstNeighbour) + n);
            if (!other || *other <= i) {
                continue;
            }
            const VoxelSpace::Leaf& neighbour = data.leaves[*other];
            addLine(links, center,
                glm::vec3(neighbour.x, neighbour.y, neighbour.z) +
                    glm::vec3(static_cast<float>(neighbour.size()) * 0.5f),
                linkColor);
        }
    }
    voxelSpace.linkBuffer.upload(links);
}

void Voxl::render() {
    std::lock_guard lock(voxelSpacesMutex);
    for (const auto& voxelSpace : voxelSpacesAwaitingRelease) {
        voxelSpace->faceBuffer.release();
        voxelSpace->linkBuffer.release();
        voxelSpace->boundsBuffer.release();
    }
    voxelSpacesAwaitingRelease.clear();
    if (!showVoxl || voxelSpaces.empty()) {
        return;
    }
    updatePlacements();
    const Renderer& renderer = Renderer::getInstance();
    for (const auto& voxelSpace : voxelSpaces) {
        if (!voxelSpace->visible || !voxelSpace->data) {
            continue;
        }
        if (voxelSpace->renderGeometryDirty) {
            rebuildRenderGeometry(*voxelSpace);
        }
        const glm::mat4 model = gameToRender * voxelSpace->placement.voxelToWorld();
        voxelSpace->faceBuffer.draw(GL_TRIANGLES, model, renderer.view, renderer.projection);
        voxelSpace->boundsBuffer.draw(GL_LINES, model, renderer.view, renderer.projection);
        if (showVoxlLinks) {
            voxelSpace->linkBuffer.draw(GL_LINES, model, renderer.view, renderer.projection);
        }
    }
}

void Voxl::addVoxelSpace(std::unique_ptr<LoadedVoxelSpace> voxelSpace) {
    {
        std::lock_guard lock(voxelSpacesMutex);
        const auto sameAs = [&voxelSpace](const std::unique_ptr<LoadedVoxelSpace>& loaded) {
            if (!voxelSpace->entityId.empty()) {
                return loaded->entityId == voxelSpace->entityId;
            }
            if (!voxelSpace->resourceHash.empty()) {
                return loaded->resourceHash == voxelSpace->resourceHash;
            }
            return voxelSpace->source.kind == FileSource::Kind::Disk && loaded->source == voxelSpace->source;
        };
        if (const auto existing = std::ranges::find_if(voxelSpaces, sameAs); existing != voxelSpaces.end()) {
            voxelSpacesAwaitingRelease.push_back(std::move(*existing));
            *existing = std::move(voxelSpace);
        } else {
            voxelSpaces.push_back(std::move(voxelSpace));
        }
    }
    ++loadCount;
    Menu::updateMenuState();
}

void Voxl::loadVoxl(const VoxlFileToLoad& file) {
    auto voxelSpace = std::make_unique<LoadedVoxelSpace>();
    voxelSpace->data = std::make_unique<VoxelSpace::Data>(VoxelSpace::readFile(std::filesystem::u8path(file.fileName)));
    voxelSpace->name = file.name;
    voxelSpace->source = file.source.kind == FileSource::Kind::None ? FileSource::disk(file.fileName) : file.source;
    voxelSpace->resourceHash =
        file.resourceHash.empty() ? hashFromFileName(file.fileName) : upperCase(file.resourceHash);
    voxelSpace->entityId = file.entityId;
    voxelSpace->placement = VoxelSpace::defaultPlacement(*voxelSpace->data);
    const VoxelSpace::Summary summary = VoxelSpace::summarize(*voxelSpace->data);
    Logger::log(NK_INFO, "Loaded Voxl %s: %zu nodes, %zu leaves, %zu neighbours, %ux%ux%u voxels of free space.",
        file.name.c_str(), summary.nodes, summary.leaves, summary.neighbours, summary.extent.x, summary.extent.y,
        summary.extent.z);
    {
        const Scene& scene = Scene::getInstance();
        if (!scene.state.loaded ||
            findVoxelSpace(scene.voxelSpaces, voxelSpace->resourceHash, voxelSpace->entityId) == nullptr) {
            Logger::log(NK_WARN,
                "No ZVoxelSpaceEntity of the loaded scene uses Voxl %s, so it is drawn at the origin. Load the scene "
                "it belongs to to see it in place.",
                file.name.c_str());
        }
    }
    addVoxelSpace(std::move(voxelSpace));
}

bool Voxl::loadVoxlFromFiles(const std::vector<VoxlFileToLoad>& files) {
    if (files.empty()) {
        return false;
    }
    if (state.busy()) {
        Logger::log(NK_WARN, "Voxl load skipped: another Voxl load, save, or build is in progress.");
        return false;
    }
    state.loading = true;
    Menu::updateMenuState();
    backgroundWorker.emplace([this, files] {
        for (const VoxlFileToLoad& file : files) {
            Logger::log(NK_INFO, "Loading Voxl file: '%s'...", file.fileName.c_str());
            try {
                loadVoxl(file);
            } catch (const std::exception& error) {
                ErrorHandler::openErrorDialog("Error loading Voxl file '" + file.fileName + "': " + error.what());
                Logger::log(NK_ERROR, "Error loading Voxl file '%s': %s", file.fileName.c_str(), error.what());
            }
        }
        state.loading = false;
        Menu::updateMenuState();
    });
    return true;
}

void Voxl::handleOpenVoxlClicked() {
    nfdu8filteritem_t filters[1] = {{"Voxl files", "VOXL"}};
    std::vector<VoxlFileToLoad> files;
    for (const std::string& fileName : FileUtil::openNfdLoadMultipleDialog(filters, 1)) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Voxl, fileName);
        files.push_back({fileName, std::filesystem::u8path(fileName).filename().string(), FileSource::disk(fileName)});
    }
    loadVoxlFromFiles(files);
}

void Voxl::saveVoxl(const std::string& fileName, const size_t index) const {
    std::vector<uint8_t> bytes;
    {
        std::lock_guard lock(voxelSpacesMutex);
        if (index >= voxelSpaces.size() || !voxelSpaces[index]->data) {
            throw std::runtime_error("No Voxl is loaded at index " + std::to_string(index) + ".");
        }
        bytes = VoxelSpace::write(*voxelSpaces[index]->data);
    }
    std::ofstream stream(std::filesystem::u8path(fileName), std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw std::runtime_error("Could not open VOXL file for writing: " + fileName);
    }
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw std::runtime_error("Failed to write VOXL file: " + fileName);
    }
}

void Voxl::handleSaveVoxlClicked() {
    const std::vector<std::string> names = voxelSpaceNames();
    if (names.empty()) {
        return;
    }
    int index = 0;
    if (names.size() > 1) {
        wxArrayString choices;
        for (const std::string& name : names) {
            choices.Add(wxString::FromUTF8(name));
        }
        wxSingleChoiceDialog chooser(getMainFrame(), "Voxl to save:", "Save Voxl", choices);
        if (chooser.ShowModal() != wxID_OK) {
            return;
        }
        index = chooser.GetSelection();
    }
    std::string defaultName = std::filesystem::u8path(names[index]).stem().string();
    nfdu8filteritem_t filter = {"Voxl files", "VOXL"};
    char* fileName = FileUtil::openNfdSaveDialog(
        &filter, 1, (defaultName.empty() ? std::string("output") : defaultName).append(".VOXL").c_str());
    if (!fileName) {
        return;
    }
    const std::string fileNameString = fileName;
    NFD_FreePathU8(fileName);
    Logger::log(NK_INFO, "Saving Voxl file: '%s'...", fileNameString.c_str());
    state.saving = true;
    Menu::updateMenuState();
    backgroundWorker.emplace([this, fileNameString, index] {
        try {
            saveVoxl(fileNameString, static_cast<size_t>(index));
            Logger::log(NK_INFO, "Finished saving Voxl to %s.", fileNameString.c_str());
            Project::fileSaved([this, fileNameString, index] {
                std::lock_guard lock(voxelSpacesMutex);
                if (static_cast<size_t>(index) < voxelSpaces.size()) {
                    voxelSpaces[index]->source = FileSource::disk(fileNameString);
                }
            });
        } catch (const std::exception& error) {
            ErrorHandler::openErrorDialog("Error saving Voxl file '" + fileNameString + "': " + error.what());
            Logger::log(NK_ERROR, "Failed to save Voxl file: %s", error.what());
        }
        state.saving = false;
        Menu::updateMenuState();
    });
}

void Voxl::showExtractVoxlDialog() {
    if (hVoxlDialog) {
        hVoxlDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Voxl from resource package", wxDefaultPosition,
        wxSize(750, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hVoxlDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_VOXL, true);
    {
        std::lock_guard lock(voxlHashIoiStringMapMutex);
        std::vector<std::pair<std::string, std::string>> entries(
            voxlHashIoiStringMap.begin(), voxlHashIoiStringMap.end());
        std::ranges::sort(entries, [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second < b.second : a.first < b.first;
        });
        std::vector<std::string> items;
        for (const auto& [hash, ioiString] : entries) {
            items.push_back(Rpkg::displayName(hash, ioiString));
        }
        picker->setItems(std::move(items));
    }
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Voxls");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(new wxStaticText(dialog, wxID_ANY,
                   "Voxl files in resource packages (Rpkg) to extract and load (Ctrl/Shift-click for several)"),
        0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [dialog, picker](wxCommandEvent&) {
        std::vector<std::pair<std::string, std::string>> resources;
        {
            std::lock_guard lock(voxlHashIoiStringMapMutex);
            for (const std::string& selection : picker->getSelections()) {
                for (const auto& [hash, ioiString] : voxlHashIoiStringMap) {
                    if (Rpkg::displayName(hash, ioiString) == selection || hash == selection) {
                        resources.emplace_back(hash, ioiString);
                    }
                }
            }
        }
        extractVoxlsFromRpkgs(resources);
        dialog->Close();
    });
    cancel->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) { dialog->Close(); });
    picker->onActivate([open] {
        wxCommandEvent clickEvent(wxEVT_BUTTON, open->GetId());
        clickEvent.SetEventObject(open);
        open->ProcessWindowEvent(clickEvent);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hVoxlDialog == dialog) {
            hVoxlDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

bool Voxl::extractVoxlsFromRpkgs(const std::vector<std::pair<std::string, std::string>>& hashesAndNames) {
    if (hashesAndNames.empty()) {
        return false;
    }
    std::vector<std::string> hashes;
    for (const auto& hash : hashesAndNames | std::views::keys) {
        hashes.push_back(hash);
    }
    if (Rpkg::extractResourcesFromRpkgs(hashes, VOXL)) {
        return false;
    }
    const std::filesystem::path folder = std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "voxl";
    std::vector<VoxlFileToLoad> files;
    for (const auto& [hash, ioiString] : hashesAndNames) {
        const std::filesystem::path file = folder / (hash + ".VOXL");
        if (!std::filesystem::exists(file)) {
            Logger::log(NK_ERROR, "Voxl %s was not extracted.", hash.c_str());
            continue;
        }
        files.push_back(
            {file.string(), ioiString == hash ? hash : resourceFileName(ioiString), FileSource::rpkg(hash), hash});
    }
    return getInstance().loadVoxlFromFiles(files);
}

bool Voxl::canSave() const {
    return voxelSpaceCount() > 0 && !state.busy();
}

bool Voxl::canBuild() const {
    const InputGeometry* inputGeom = RecastAdapter::getInstance().inputGeom;
    const bool glbReady =
        SceneMesh::getInstance().state.loaded && inputGeom != nullptr && inputGeom->getMesh() != nullptr;
    const Scene& scene = Scene::getInstance();
    return glbReady && scene.state.loaded && !scene.voxelSpaces.empty() && !state.busy();
}

void Voxl::buildForVoxelSpace(
    const Json::VoxelSpace& voxelSpace, const std::vector<std::array<glm::vec3, 3>>& triangles) {
    const auto start = std::chrono::steady_clock::now();
    const VoxelSpace::Placement placement = placementOf(voxelSpace);
    const glm::uvec3 gridSize = placement.gridSize();
    Logger::log(NK_INFO, "Building Voxl for voxel space %s: %ux%ux%u voxels of %.2f m...", voxelSpace.name.c_str(),
        gridSize.x, gridSize.y, gridSize.z, placement.voxelSize);
    VoxelSpace::Grid grid(gridSize);
    const std::vector<std::array<glm::vec3, 3>> inside = VoxelSpace::trianglesInVoxels(triangles, placement);
    VoxelSpace::voxelize(grid, inside);
    auto voxelSpaceData = std::make_unique<VoxelSpace::Data>(VoxelSpace::build(grid));
    const VoxelSpace::Summary summary = VoxelSpace::summarize(*voxelSpaceData);
    const auto duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    Logger::log(NK_INFO,
        "Built Voxl for %s in %lld ms from %zu triangles: %zu blocked voxels, %zu nodes, %zu leaves, %zu neighbours.",
        voxelSpace.name.c_str(), static_cast<long long>(duration.count()), inside.size(), grid.blockedCount(),
        summary.nodes, summary.leaves, summary.neighbours);

    auto loaded = std::make_unique<LoadedVoxelSpace>();
    loaded->data = std::move(voxelSpaceData);
    loaded->name = voxelSpace.name.empty() ? voxelSpace.id : voxelSpace.name;
    loaded->source = FileSource::generated();
    loaded->entityId = voxelSpace.id;
    loaded->placement = placement;
    loaded->placedInScene = true;
    addVoxelSpace(std::move(loaded));
}

void Voxl::handleBuildClicked() {
    if (!canBuild()) {
        return;
    }
    state.building = true;
    Gui::getInstance().showLog = true;
    Menu::updateMenuState();
    backgroundWorker.emplace([this, voxelSpaces = Scene::getInstance().voxelSpaces,
                                 triangles = glbTriangles(*RecastAdapter::getInstance().inputGeom->getMesh())] {
        for (const Json::VoxelSpace& voxelSpace : voxelSpaces) {
            try {
                buildForVoxelSpace(voxelSpace, triangles);
            } catch (const std::exception& error) {
                ErrorHandler::openErrorDialog(
                    "Error building Voxl for voxel space " + voxelSpace.name + ": " + error.what());
                Logger::log(
                    NK_ERROR, "Failed to build Voxl for voxel space %s: %s", voxelSpace.name.c_str(), error.what());
            }
        }
        state.building = false;
        Menu::updateMenuState();
    });
}

void Voxl::clear() {
    {
        std::lock_guard lock(voxelSpacesMutex);
        std::ranges::move(voxelSpaces, std::back_inserter(voxelSpacesAwaitingRelease));
        voxelSpaces.clear();
    }
    Menu::updateMenuState();
}

size_t Voxl::voxelSpaceCount() const {
    std::lock_guard lock(voxelSpacesMutex);
    return voxelSpaces.size();
}

std::vector<std::string> Voxl::voxelSpaceNames() const {
    std::lock_guard lock(voxelSpacesMutex);
    std::vector<std::string> names;
    for (const auto& voxelSpace : voxelSpaces) {
        names.push_back(voxelSpace->name);
    }
    return names;
}

std::optional<VoxelSpace::Summary> Voxl::summary(const size_t index) const {
    std::lock_guard lock(voxelSpacesMutex);
    if (index >= voxelSpaces.size() || !voxelSpaces[index]->data) {
        return std::nullopt;
    }
    return VoxelSpace::summarize(*voxelSpaces[index]->data);
}

std::vector<VoxlSource> Voxl::voxelSpaceSources() const {
    std::lock_guard lock(voxelSpacesMutex);
    std::vector<VoxlSource> sources;
    for (const auto& voxelSpace : voxelSpaces) {
        sources.push_back({voxelSpace->source, voxelSpace->resourceHash, voxelSpace->entityId});
    }
    return sources;
}

void Voxl::setVoxelSpaceSource(const size_t index, const FileSource& source) {
    std::lock_guard lock(voxelSpacesMutex);
    if (index < voxelSpaces.size()) {
        voxelSpaces[index]->source = source;
    }
}
