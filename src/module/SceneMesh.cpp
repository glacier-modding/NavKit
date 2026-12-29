#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/util/AbsolutionCollision.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"

#include <SDL.h>
#include <GL/glew.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <thread>
#include "../../include/NavKit/util/Threading.h"
#include <vector>
#include <future>
#include <assimp/Exporter.hpp>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <map>
#include <memory>
#include <ranges>
#include <set>

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/ProjectSettings.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/WxApplication.h"
#include <array>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>
#include <navkit-rpkg-lib.h>
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/util/CommandRunner.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/FirstLightMaterials.h"
#include "../../include/NavKit/util/GlacierMaterial.h"
#include "../../include/NavKit/util/TerrainData.h"
#include "../../include/NavWeakness/NavPower.h"

SceneMesh::SceneMesh() :
    showGlb(true), loadGlb(false), startedSceneMeshGeneration(false), blenderSceneMeshBuildStarted(false),
    blenderSceneMeshGenerationDone(false), blendFileOnlyBuild(false), blendFileAndGlbBuild(false),
    filterToIncludeBox(true), errorBuilding(false), skipExtractingAlocsOrPrims(false), errorExtracting(false),
    extractingResources(false), doneExtractingAlocsOrPrims(false), doGlbHitTest(false), meshTypeForBuild(ALOC),
    sceneMeshBuildType(COPY), primLods{true, true, true, true, true, true, true, true}, blendFileBuilt(false),
    extractTextures(false), applyTextures(false) {}

wxDialog* SceneMesh::hSceneMeshDialog = nullptr;

GLuint SceneMesh::tileTextureId = 0;

void SceneMesh::loadTileTexture() {
    if (tileTextureId != 0) {
        return;
    }

    const std::string tilePath = FileUtil::getApplicationResourcePath("tile.bmp").string();
    if (SDL_Surface* loadedSurface = SDL_LoadBMP(tilePath.c_str())) {
        SDL_Surface* formattedSurface = SDL_ConvertSurfaceFormat(loadedSurface, SDL_PIXELFORMAT_RGBA32, 0);
        SDL_FreeSurface(loadedSurface);

        if (!formattedSurface) {
            Logger::log(NK_ERROR, "Failed to convert BMP surface: %s", SDL_GetError());
        } else {
            glGenTextures(1, &tileTextureId);
            glBindTexture(GL_TEXTURE_2D, tileTextureId);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, formattedSurface->w, formattedSurface->h, 0, GL_RGBA,
                GL_UNSIGNED_BYTE, formattedSurface->pixels);
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            SDL_FreeSurface(formattedSurface);
        }
    } else {
        Logger::log(NK_ERROR, "Failed to load tile.bmp: %s", SDL_GetError());
    }
}

void SceneMesh::updateSceneMeshDialogControls(wxDialog* dialog) {
    const SceneMesh& obj = getInstance();
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_MESH_TYPE_ALOC))->SetValue(obj.meshTypeForBuild == ALOC);
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_MESH_TYPE_PRIM))->SetValue(obj.meshTypeForBuild == PRIM);
    for (int i = 0; i < 8; ++i) {
        auto* control = static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_PRIM_LOD_1 + i));
        control->SetValue(obj.primLods[i]);
        control->Enable(obj.meshTypeForBuild == PRIM);
    }
    dialog->FindWindow(IDC_BUTTON_SELECT_ALL_LODS)->Enable(obj.meshTypeForBuild == PRIM);
    dialog->FindWindow(IDC_BUTTON_DESELECT_ALL_LODS)->Enable(obj.meshTypeForBuild == PRIM);
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_BUILD_TYPE_COPY))
        ->SetValue(obj.sceneMeshBuildType == COPY);
    static_cast<wxRadioButton*>(dialog->FindWindow(IDC_RADIO_BUILD_TYPE_INSTANCE))
        ->SetValue(obj.sceneMeshBuildType == INSTANCE);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_SKIP_RPKG_EXTRACT))->SetValue(obj.skipExtractingAlocsOrPrims);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_FILTER_TO_INCLUDE_BOX))->SetValue(obj.filterToIncludeBox);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_EXTRACT_TEXTURE_FILES))->SetValue(obj.extractTextures);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_APPLY_TEXTURES))->SetValue(obj.applyTextures);
    static_cast<wxCheckBox*>(dialog->FindWindow(IDC_CHECK_BUILD_IN_MEMORY))->SetValue(obj.buildInMemory);
}

void SceneMesh::showSceneMeshDialog() {
    if (hSceneMeshDialog) {
        hSceneMeshDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Scene Mesh Settings", wxDefaultPosition, wxSize(430, 485));
    hSceneMeshDialog = dialog;
    auto* content = new wxBoxSizer(wxVERTICAL);
    auto* meshType = new wxStaticBoxSizer(wxVERTICAL, dialog, "Mesh Type for Build");
    auto* aloc =
        new wxRadioButton(dialog, IDC_RADIO_MESH_TYPE_ALOC, "Aloc", wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    auto* prim = new wxRadioButton(dialog, IDC_RADIO_MESH_TYPE_PRIM, "Prim");
    auto* meshTypeRow = new wxBoxSizer(wxHORIZONTAL);
    meshTypeRow->Add(aloc, 0, wxRIGHT, 12);
    meshTypeRow->Add(prim);
    meshType->Add(meshTypeRow, 0, wxALL, 6);
    content->Add(meshType, 0, wxEXPAND | wxALL, 6);

    auto* lodGroup = new wxStaticBoxSizer(wxVERTICAL, dialog, "Prim Level of Detail");
    auto* lodGrid = new wxFlexGridSizer(2, 4, 4, 10);
    for (int i = 0; i < 8; ++i) {
        const wxString label = i == 0 ? wxString("LOD 1 (Highest)") : wxString::Format("LOD %d", i + 1);
        lodGrid->Add(new wxCheckBox(dialog, IDC_CHECK_PRIM_LOD_1 + i, label));
    }
    lodGroup->Add(lodGrid, 0, wxALL, 6);
    auto* lodButtons = new wxBoxSizer(wxHORIZONTAL);
    lodButtons->Add(new wxButton(dialog, IDC_BUTTON_SELECT_ALL_LODS, "Select All"), 0, wxRIGHT, 6);
    lodButtons->Add(new wxButton(dialog, IDC_BUTTON_DESELECT_ALL_LODS, "Deselect All"));
    lodGroup->Add(lodButtons, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
    content->Add(lodGroup, 0, wxEXPAND | wxALL, 6);

    auto* buildType = new wxStaticBoxSizer(wxHORIZONTAL, dialog, "Build Type for Blender File");
    buildType->Add(
        new wxRadioButton(dialog, IDC_RADIO_BUILD_TYPE_COPY, "Copy", wxDefaultPosition, wxDefaultSize, wxRB_GROUP), 0,
        wxALL, 6);
    buildType->Add(new wxRadioButton(dialog, IDC_RADIO_BUILD_TYPE_INSTANCE, "Instance"), 0, wxALL, 6);
    content->Add(buildType, 0, wxEXPAND | wxALL, 6);

    const std::array<std::pair<int, const char*>, 5> options = {{
        {IDC_CHECK_BUILD_IN_MEMORY, "Build GLBs in memory, without Blender or extracted files"},
        {IDC_CHECK_SKIP_RPKG_EXTRACT, "Skip Aloc / Prim Extraction from RPKG files"},
        {IDC_CHECK_FILTER_TO_INCLUDE_BOX, "Filter meshes to include box"},
        {IDC_CHECK_EXTRACT_TEXTURE_FILES, "Extract texture TEXT files from RPKG files"},
        {IDC_CHECK_APPLY_TEXTURES, "Apply textures to scene mesh"},
    }};
    for (const auto& [id, label] : options) {
        content->Add(new wxCheckBox(dialog, id, label), 0, wxALL, 6);
    }
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    content->Add(reset, 0, wxALIGN_RIGHT | wxALL, 8);
    dialog->SetSizer(content);
    updateSceneMeshDialogControls(dialog);

    auto& sceneMesh = getInstance();
    const auto saveCheckbox = [dialog, &sceneMesh](const int id, bool& setting, const char* name) {
        bool* settingPtr = &setting;
        dialog->Bind(
            wxEVT_CHECKBOX,
            [&sceneMesh, settingPtr, name](wxCommandEvent& event) {
                *settingPtr = event.IsChecked();
                sceneMesh.saveSceneMeshSettings();
                Logger::log(NK_INFO, "%s set to %s.", name, *settingPtr ? "true" : "false");
            },
            id);
    };
    dialog->Bind(wxEVT_RADIOBUTTON, [dialog, &sceneMesh](wxCommandEvent& event) {
        if (!event.IsChecked()) {
            return;
        }
        if (event.GetId() == IDC_RADIO_MESH_TYPE_ALOC || event.GetId() == IDC_RADIO_MESH_TYPE_PRIM) {
            sceneMesh.meshTypeForBuild = event.GetId() == IDC_RADIO_MESH_TYPE_ALOC ? ALOC : PRIM;
            Logger::log(
                NK_INFO, "Mesh type for build set to %s.", sceneMesh.meshTypeForBuild == ALOC ? "Aloc" : "Prim");
        } else {
            sceneMesh.sceneMeshBuildType = event.GetId() == IDC_RADIO_BUILD_TYPE_COPY ? COPY : INSTANCE;
            Logger::log(NK_INFO, "Scene Mesh Build type set to %s.",
                sceneMesh.sceneMeshBuildType == COPY ? "Copy" : "Instance");
        }
        sceneMesh.saveSceneMeshSettings();
        updateSceneMeshDialogControls(dialog);
    });
    saveCheckbox(IDC_CHECK_SKIP_RPKG_EXTRACT, sceneMesh.skipExtractingAlocsOrPrims, "Skip Extracting ALOCs or PRIMs");
    saveCheckbox(IDC_CHECK_FILTER_TO_INCLUDE_BOX, sceneMesh.filterToIncludeBox, "Filter to include box");
    saveCheckbox(IDC_CHECK_EXTRACT_TEXTURE_FILES, sceneMesh.extractTextures, "Extract textures");
    saveCheckbox(IDC_CHECK_BUILD_IN_MEMORY, sceneMesh.buildInMemory, "Build GLBs in memory");
    saveCheckbox(IDC_CHECK_APPLY_TEXTURES, sceneMesh.applyTextures, "Apply textures");
    for (int i = 0; i < 8; ++i) {
        dialog->Bind(
            wxEVT_CHECKBOX,
            [&sceneMesh, i](wxCommandEvent& event) {
                sceneMesh.primLods[i] = event.IsChecked();
                sceneMesh.saveSceneMeshSettings();
                Logger::log(NK_INFO, "Prim LODs set to %s.", sceneMesh.buildPrimLodsString().c_str());
            },
            IDC_CHECK_PRIM_LOD_1 + i);
    }
    dialog->Bind(
        wxEVT_BUTTON,
        [&sceneMesh, dialog](wxCommandEvent& event) {
            const bool check = event.GetId() == IDC_BUTTON_SELECT_ALL_LODS;
            for (bool& lod : sceneMesh.primLods) {
                lod = check;
            }
            sceneMesh.saveSceneMeshSettings();
            updateSceneMeshDialogControls(dialog);
            Logger::log(NK_INFO, "Prim LODs %s.", check ? "all selected" : "all deselected");
        },
        IDC_BUTTON_SELECT_ALL_LODS);
    dialog->Bind(
        wxEVT_BUTTON,
        [&sceneMesh, dialog](wxCommandEvent&) {
            for (bool& lod : sceneMesh.primLods) {
                lod = false;
            }
            sceneMesh.saveSceneMeshSettings();
            updateSceneMeshDialogControls(dialog);
            Logger::log(NK_INFO, "Prim LODs all deselected.");
        },
        IDC_BUTTON_DESELECT_ALL_LODS);
    reset->Bind(wxEVT_BUTTON, [&sceneMesh, dialog](wxCommandEvent&) {
        sceneMesh.resetDefaults();
        updateSceneMeshDialogControls(dialog);
        sceneMesh.saveSceneMeshSettings();
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hSceneMeshDialog == dialog) {
            hSceneMeshDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

void SceneMesh::buildGlbFromNavp(const bool alsoLoadIntoUi, const bool includePlannerExcludedAreas) {
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::string fileName = (std::filesystem::u8path(navKitSettings.outputFolder) / "outputNavp.glb").string();
    Gui& gui = Gui::getInstance();
    gui.showLog = true;

    Logger::log(NK_INFO, ("Building GLB from loaded navp. Saving to: " + fileName).c_str());
    const Navp& navp = Navp::getInstance();
    std::vector<Vec3> vertices;
    std::vector<std::vector<int>> faces;
    std::map<Vec3, int> pointsToIndexMap;
    int pointCount = 1;
    for (auto section : navp.navMesh->m_aSections) {
        for (auto navGraph : section.m_aNavGraphs) {
            for (const auto& [m_area, m_edges, m_regionMask] : navGraph.m_areas) {
                if (!includePlannerExcludedAreas &&
                    m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED) {
                    continue;
                }
                std::vector<int> face;
                for (const auto edge : m_edges) {
                    auto point = edge->m_pos;
                    if (!pointsToIndexMap.contains(point)) {
                        vertices.push_back(point);
                        pointsToIndexMap[point] = pointCount++;
                    }
                    face.push_back(pointsToIndexMap[point]);
                }
                faces.push_back(face);
            }
        }
    }
    auto scene = std::make_unique<aiScene>();
    scene->mRootNode = new aiNode();
    scene->mRootNode->mName = "NavMesh";
    scene->mNumMaterials = 1;
    scene->mMaterials = new aiMaterial*[1]{new aiMaterial()};
    scene->mNumMeshes = 1;
    scene->mMeshes = new aiMesh*[1]{new aiMesh()};
    aiMesh* mesh = scene->mMeshes[0];
    mesh->mName = "NavMesh";
    mesh->mMaterialIndex = 0;
    mesh->mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
    mesh->mNumVertices = static_cast<unsigned int>(vertices.size());
    mesh->mVertices = new aiVector3D[mesh->mNumVertices];
    for (unsigned int i = 0; i < mesh->mNumVertices; ++i) {
        const Vec3& vertex = vertices[i];
        mesh->mVertices[i] = aiVector3D(vertex.X, vertex.Z, -vertex.Y);
    }
    std::vector<std::array<unsigned int, 3>> triangles;
    for (const auto& face : faces) {
        for (size_t i = 2; i < face.size(); ++i) {
            triangles.push_back({static_cast<unsigned int>(face[0] - 1), static_cast<unsigned int>(face[i - 1] - 1),
                static_cast<unsigned int>(face[i] - 1)});
        }
    }
    mesh->mNumFaces = static_cast<unsigned int>(triangles.size());
    mesh->mFaces = new aiFace[mesh->mNumFaces];
    for (unsigned int i = 0; i < mesh->mNumFaces; ++i) {
        aiFace& face = mesh->mFaces[i];
        face.mNumIndices = 3;
        face.mIndices = new unsigned int[3]{triangles[i][0], triangles[i][1], triangles[i][2]};
    }
    scene->mRootNode->mNumMeshes = 1;
    scene->mRootNode->mMeshes = new unsigned int[1]{0};
    Assimp::Exporter exporter;
    if (exporter.Export(scene.get(), "glb2", fileName) != AI_SUCCESS) {
        Logger::log(NK_ERROR, "Failed to export Navp GLB: %s", exporter.GetErrorString());
        errorBuilding = true;
        return;
    }
    Logger::log(NK_INFO, "Done building GLB from loaded Navp.");
    if (alsoLoadIntoUi) {
        builtGeometry.reset();
        generatedGlbName = "outputNavp.glb";
        state.loaded = false;
        blenderSceneMeshGenerationDone = true;
        loadGlb = true;
        Menu::updateMenuState();
    }
}

void SceneMesh::buildSceneMeshFromScene() {
    const auto start = std::chrono::high_resolution_clock::now();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const Scene& scene = Scene::getInstance();
    state.loaded = false;
    Menu::updateMenuState();
    startedSceneMeshGeneration = true;
    builtGeometry.reset();
    if (canBuildInMemory()) {
        buildSceneMeshInMemory();
        return;
    }
    if (!navKitSettings.hasBlenderPath()) {
        Logger::log(NK_ERROR, "This scene mesh is built with Blender. Set its path in NavKit Settings.");
        errorBuilding = true;
        return;
    }
    std::string buildOutputFileType = blendFileAndGlbBuild ? "both" : blendFileOnlyBuild ? "blend" : "glb";
    Logger::log(NK_INFO, "Generating %s from nav.json file.", buildOutputFileType.c_str());
    std::string command = "\"";
    command += navKitSettings.blenderPath;
    command += "\" -b --factory-startup -P \"";
    command += FileUtil::getApplicationResourcePath("Glacier2Glb.py").string();
    command += "\" -- \""; //--debug-all
    // NavKit adds the ALOCs and pathfinding boxes to an Absolution scene when it loads it, so its file may lack them.
    const bool isAbsolution = scene.game == Scene::GAME_HMA;
    const std::string absolutionScene =
        (std::filesystem::u8path(navKitSettings.outputFolder) / "absolution-build.nav.json").string();
    if (isAbsolution && !scene.saveScene(absolutionScene)) {
        errorBuilding = true;
        return;
    }
    command += isAbsolution ? absolutionScene : scene.loadedSceneFile;
    command += "\" \"";
    command += (std::filesystem::u8path(navKitSettings.outputFolder) / ("output." + buildOutputFileType)).string();
    command += "\"";
    if (meshTypeForBuild == ALOC) {
        command += " ALOC ";
    } else {
        command += " PRIM ";
    }
    command += buildPrimLodsString();
    if (sceneMeshBuildType == COPY) {
        command += " copy ";
    } else {
        command += " instance ";
    }

    if (filterToIncludeBox) {
        command += " true";
    } else {
        command += " false";
    }

    // Absolution's PRIM GLBs carry their own textures, so Glacier2Glb does not apply any.
    if (applyTextures && meshTypeForBuild == PRIM && !isAbsolution) {
        command += " true";
    } else {
        command += " false";
    }

    if (NavKitSettings::getInstance().showDebugLogs) {
        command += " true";
    }
    blenderSceneMeshBuildStarted = true;
    Gui& gui = Gui::getInstance();
    gui.showLog = true;
    generatedGlbName = "output.glb";

    backgroundWorker.emplace(
        &CommandRunner::runCommand, std::ref(CommandRunner::getInstance()), command, "Glacier2Glb.log",
        [this, buildOutputFileType, start] {
            const auto end = std::chrono::high_resolution_clock::now();
            const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
            Logger::log(NK_INFO, "Finished generating %s from nav.json file in %lld ms.", buildOutputFileType.c_str(),
                duration.count());
            blenderSceneMeshGenerationDone = true;
            if (blendFileAndGlbBuild || blendFileOnlyBuild) {
                blendFileBuilt = true;
            }
        },
        [this] { errorBuilding = true; });
}

bool SceneMesh::canBuildInMemory() const {
    return buildInMemory && !blendFileOnlyBuild && !blendFileAndGlbBuild && Scene::getInstance().terrains.empty();
}

uint8_t SceneMesh::lodMask() const {
    uint8_t mask = 0;
    for (int lod = 0; lod < 8; ++lod) {
        mask |= static_cast<uint8_t>(primLods[lod] ? 1 << lod : 0);
    }
    return mask;
}

SceneMesh::ViewKey SceneMesh::currentViewKey() const {
    return {Scene::getInstance().revision, filterToIncludeBox, lodMask()};
}

SceneMeshSource SceneMesh::sceneMeshSource() const {
    return {Scene::getInstance(), {.filterToIncludeBox = filterToIncludeBox, .lodMask = lodMask()}};
}

void SceneMesh::buildSceneMeshInMemory() {
    blenderSceneMeshBuildStarted = true;
    Gui::getInstance().showLog = true;
    generatedGlbName = "output.glb";
    Logger::log(NK_INFO, "Building the scene mesh in memory.");
    builtKey = currentViewKey();
    builtType = meshTypeForBuild;
    builtWithTextures = meshTypeForBuild == PRIM && applyTextures;
    builtSource = std::make_shared<const SceneMeshSource>(sceneMeshSource());
    backgroundWorker.emplace([this] {
        const auto start = std::chrono::high_resolution_clock::now();
        try {
            std::shared_ptr<const SceneGeometry> geometry = builtSource->build(
                builtType == ALOC ? SceneGeometryAssembly::Kind::Alocs : SceneGeometryAssembly::Kind::Prims);
            {
                std::lock_guard lock(glbFileMutex);
                builtGeometry = std::move(geometry);
                glbFileWritten = false;
            }
            const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::high_resolution_clock::now() - start);
            Logger::log(NK_INFO, "Finished building the scene mesh in %lld ms. It is only in memory until it is saved.",
                static_cast<long long>(duration.count()));
            blenderSceneMeshGenerationDone = true;
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Error building the scene mesh: %s", error.what());
            errorBuilding = true;
        }
    });
}

bool SceneMesh::ensureGlbFile() {
    std::lock_guard lock(glbFileMutex);
    if (!builtGeometry || glbFileWritten) {
        return true;
    }
    try {
        const std::filesystem::path path = std::filesystem::u8path(loadedGlbFile);
        std::filesystem::create_directories(path.parent_path());
        builtGeometry->writeGlb(
            path, builtWithTextures ? builtSource->look(*builtGeometry) : SceneGeometry::Look{});
        glbFileWritten = true;
        return true;
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, "Error writing the scene mesh's GLB: %s", error.what());
        return false;
    }
}

void SceneMesh::setView(const SceneView newView) {
    view = newView;
    if (view == SceneView::Mesh) {
        return;
    }
    if (const Scene& scene = Scene::getInstance(); !scene.state.loaded) {
        Logger::log(NK_INFO, "Open a scene to see its %s.", view == SceneView::Alocs ? "ALOCs" : "PRIMs");
    }
}

const Model* SceneMesh::drawnModel() const {
    if (!showGlb) {
        return nullptr;
    }
    if (view != SceneView::Mesh) {
        // Read already, as the scene mesh.
        const bool isMesh = view == SceneView::Alocs && state.loaded && builtGeometry && builtType == ALOC &&
            builtKey == currentViewKey();
        const View& wanted = view == SceneView::Alocs ? alocView : primView;
        if (!isMesh && wanted.state == View::State::Ready) {
            return &wanted.model;
        }
        if (const View& other = view == SceneView::Alocs ? primView : alocView;
            !isMesh && !state.loaded && other.state == View::State::Ready) {
            return &other.model;
        }
    }
    return state.loaded ? &model : nullptr;
}

void SceneMesh::updateViews() {
    const Scene& scene = Scene::getInstance();
    const ViewKey key = currentViewKey();
    for (View* own : {&alocView, &primView}) {
        const View::State ownState = own->state;
        if (ownState == View::State::None || ownState == View::State::Reading) {
            continue;
        }
        if (own->key != key) {
            own->model.cleanup();
            own->state = View::State::None;
        } else if (ownState == View::State::Read) {
            loadTileTexture();
            own->model.initGl();
            for (Mesh& mesh : own->model.meshes) {
                mesh.releaseVertices();
            }
            own->state = View::State::Ready;
        }
    }
    if (view == SceneView::Mesh || !scene.state.loaded || Rpkg::extractionDataInitInProgress) {
        return;
    }
    if (view == SceneView::Alocs && state.loaded && builtGeometry && builtType == ALOC && builtKey == key) {
        return;
    }
    // The other view may still be read, for which the worker is needed.
    View& wanted = view == SceneView::Alocs ? alocView : primView;
    if (wanted.state != View::State::None || alocView.state == View::State::Reading ||
        primView.state == View::State::Reading) {
        return;
    }
    wanted.key = key;
    if (const std::string reason = SceneMeshSource::unavailableReason(scene.game); !reason.empty()) {
        Logger::log(NK_ERROR, "%s", reason.c_str());
        wanted.state = View::State::Failed;
        return;
    }
    wanted.state = View::State::Reading;
    const bool isPrims = view == SceneView::Prims;
    Logger::log(NK_INFO, "Reading the scene's %s from the game's files...", isPrims ? "PRIMs and textures" : "ALOCs");
    viewWorker.emplace([&wanted, isPrims, source = sceneMeshSource()] {
        const auto start = std::chrono::high_resolution_clock::now();
        try {
            const std::shared_ptr<const SceneGeometry> geometry =
                source.build(isPrims ? SceneGeometryAssembly::Kind::View : SceneGeometryAssembly::Kind::Alocs);
            wanted.model.loadModelData(*geometry, isPrims ? source.look(*geometry) : SceneGeometry::Look{});
            const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::high_resolution_clock::now() - start);
            Logger::log(NK_INFO, "Finished reading the scene's %s in %lld ms.", isPrims ? "PRIMs" : "ALOCs",
                static_cast<long long>(duration.count()));
            wanted.state = View::State::Read;
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Error reading the scene's %s: %s", isPrims ? "PRIMs" : "ALOCs", error.what());
            wanted.state = View::State::Failed;
        }
    });
}

std::string SceneMesh::meshesNotExtractableMessage(const std::string& gameId) {
    return "The scene is from " + Scene::gameName(gameId) +
        ". NavKit can only build the scene's GLB from the game files of HITMAN 3, 007 First Light and Hitman: "
        "Absolution, so it cannot build one for this scene. Load a GLB of the scene built another way instead.";
}

void SceneMesh::extractResourcesAndStartSceneMeshBuild() {
    if (const Scene& scene = Scene::getInstance(); !Scene::canExtractMeshesFromGameFiles(scene.game)) {
        Logger::log(NK_ERROR, "%s", meshesNotExtractableMessage(scene.game).c_str());
        errorExtracting = true;
        return;
    }
    if (canBuildInMemory()) {
        if (const std::string reason = SceneMeshSource::unavailableReason(Scene::getInstance().game); !reason.empty()) {
            Logger::log(NK_ERROR, "%s", reason.c_str());
            errorExtracting = true;
            return;
        }
        // Nothing to extract: it is read from the game's files as it is built.
        extractingResources = true;
        doneExtractingAlocsOrPrims = true;
        Menu::updateMenuState();
        return;
    }
    if (Scene::getInstance().game == Scene::GAME_HMA) {
        if (meshTypeForBuild == ALOC) {
            extractAbsolutionAlocs();
        } else {
            extractAbsolutionPrims();
        }
        return;
    }
    // First Light's ALOCs, PRIMs and textures are in its own install's packages, which Rpkg scans while a First Light
    // scene is loaded.
    if (Scene::getInstance().game != Rpkg::gameVersion) {
        Logger::log(NK_ERROR,
            "NavKit is not reading %s's resource packages. Set its directory in NavKit Settings to build the scene's "
            "GLB.",
            Scene::gameName(Scene::getInstance().game).c_str());
        errorExtracting = true;
        return;
    }
    extractingResources = true;
    Menu::updateMenuState();
    const std::string meshFileType = meshTypeForBuild == ALOC ? "ALOC" : "PRIM";
    const std::string meshFileTypeLower = meshTypeForBuild == ALOC ? "aloc" : "prim";
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::filesystem::path alocOrPrimPath =
        std::filesystem::u8path(navKitSettings.outputFolder) / meshFileTypeLower;
    const std::string alocOrPrimFolder = alocOrPrimPath.string();
    std::error_code directoryError;
    if (!std::filesystem::create_directories(alocOrPrimPath, directoryError) && directoryError) {
        Logger::log(NK_ERROR, "Error creating %s folder: %s", meshFileType.c_str(), directoryError.message().c_str());
        errorExtracting = true;
        return;
    }
    Scene& scene = Scene::getInstance();
    const std::string& fileNameString = scene.loadedSceneFile;
    const std::filesystem::path gamePath = Rpkg::gameFolder();
    const std::string runtimeFolder = (gamePath / "Runtime").string();
    std::string navJsonFilePath = fileNameString;
    if (!skipExtractingAlocsOrPrims) {
        const std::filesystem::path extractionScene =
            std::filesystem::u8path(navKitSettings.outputFolder) / (meshFileTypeLower + "-extraction.nav.json");
        if (meshTypeForBuild == ALOC ? !writeAlocExtractionScene(scene.meshes, extractionScene)
                                     : !writePrimExtractionScene(scene.meshes, extractionScene)) {
            errorExtracting = true;
            return;
        }
        navJsonFilePath = extractionScene.string();
    }
    if (skipExtractingAlocsOrPrims) {
        Logger::log(NK_INFO, "Skipping extraction of %ss from Rpkg files.", meshFileType.c_str());
    } else {
        Menu::updateMenuState();
        int result = extract_scene_mesh_resources(navJsonFilePath.c_str(), runtimeFolder.c_str(),
            Rpkg::partitionManager, alocOrPrimFolder.c_str(), meshFileType.c_str(), Logger::rustLogCallback);
        if (result) {
            Logger::log(NK_ERROR, "Error extracting %ss from Rpkg files.", meshFileType.c_str());
            errorExtracting = true;
            return;
        }
        if (meshTypeForBuild == ALOC) {
            // Water surfaces seldom have collision, so an ALOC build takes their shape from their PRIMs.
            std::set<std::string> waterPrimHashes;
            for (const auto& mesh : scene.meshes) {
                if (mesh.isWater && hasPrim(mesh)) {
                    waterPrimHashes.insert(mesh.primHash);
                }
            }
            if (!waterPrimHashes.empty()) {
                Logger::log(NK_INFO, "Extracting %zu water PRIMs from Rpkg files.", waterPrimHashes.size());
                const std::vector<std::string> hashes(waterPrimHashes.begin(), waterPrimHashes.end());
                if (Rpkg::extractResourcesFromRpkgs(hashes, PRIM_RESOURCE) != 0) {
                    Logger::log(NK_WARN, "Error extracting water PRIMs. Water will be missing from the scene mesh.");
                }
            }
        }
    }
    // The actors' meshes go in a .blend, to frame camera sequences on, whatever the scene mesh is made of.
    std::set<std::string> actorPrimHashes;
    for (const auto& actor : scene.actors) {
        for (const auto& mesh : actor.meshes) {
            if (!mesh.primHash.empty()) {
                actorPrimHashes.insert(mesh.primHash);
            }
        }
    }
    if (!skipExtractingAlocsOrPrims && !actorPrimHashes.empty()) {
        Logger::log(NK_INFO, "Extracting the %zu PRIMs of the scene's %zu actors from Rpkg files.",
            actorPrimHashes.size(), scene.actors.size());
        const std::vector<std::string> hashes(actorPrimHashes.begin(), actorPrimHashes.end());
        if (Rpkg::extractResourcesFromRpkgs(hashes, PRIM_RESOURCE) != 0) {
            Logger::log(NK_WARN, "Error extracting the actors' PRIMs. Actors will be missing from the .blend.");
        }
    }
    if (!skipExtractingAlocsOrPrims && !scene.terrains.empty()) {
        TerrainData::extract(scene.terrains, meshTypeForBuild == ALOC,
            std::filesystem::u8path(navKitSettings.outputFolder) / TerrainData::FOLDER_NAME);
    }
    std::set<std::string> neededTextHashes{};
    if (shouldExtractTextures() && scene.game == Scene::GAME_KNT) {
        try {
            const std::filesystem::path output = std::filesystem::u8path(navKitSettings.outputFolder);
            FirstLightMaterials::extractScene(
                output / FirstLightMaterials::SCENE_FOLDER, output / TerrainData::FOLDER_NAME);
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Error extracting 007 First Light's textures: %s", error.what());
        }
    } else if (shouldExtractTextures()) {
        try {
            FirstLightMaterials::extractHitmanScene(
                std::filesystem::u8path(navKitSettings.outputFolder) / FirstLightMaterials::HITMAN_SCENE_FOLDER);
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "Error making the textures of the scene's vehicles and glass: %s", error.what());
        }
        simdjson::ondemand::parser parser;
        Logger::log(NK_INFO, "Extracting texture files from Rpkg files.");
        // The textures that the actors' outfits have in place of their PRIMs' own.
        for (const auto& actor : scene.actors) {
            for (const auto& mesh : actor.meshes) {
                for (const auto& matiHash : mesh.matiHashes) {
                    if (const auto mati = scene.matis.find(matiHash); mati != scene.matis.end()) {
                        neededTextHashes.insert(mati->second.diffuse);
                        neededTextHashes.insert(mati->second.normal);
                        neededTextHashes.insert(mati->second.specular);
                    }
                }
            }
        }
        std::vector<std::string> texturedPrimHashes;
        for (const auto& mesh : scene.meshes) {
            if (hasPrim(mesh)) {
                texturedPrimHashes.push_back(mesh.primHash);
            }
        }
        texturedPrimHashes.insert(texturedPrimHashes.end(), actorPrimHashes.begin(), actorPrimHashes.end());
        for (const auto& primHash : texturedPrimHashes) {
            if (!scene.primMatis.contains(primHash)) {
                Logger::log(NK_WARN, "Prim matis missing prim hash: %s.", primHash.c_str());
                continue;
            }
            for (auto primMatiHashes = scene.primMatis[primHash].matiHashes; const auto& matiHash : primMatiHashes) {
                if (!scene.matis.contains(matiHash)) {
                    Logger::log(NK_WARN, "Matis missing for prim: {} mati: {}.", primHash.c_str(), matiHash.c_str());
                    continue;
                }
                auto diffuseHash = scene.matis[matiHash].diffuse;
                Logger::log(NK_DEBUG, "Found diffuse texture %s for mesh %s.", diffuseHash.c_str(), primHash.c_str());
                neededTextHashes.insert(diffuseHash);
                auto normalHash = scene.matis[matiHash].normal;
                Logger::log(NK_DEBUG, "Found normal texture %s for mesh %s.", normalHash.c_str(), primHash.c_str());
                neededTextHashes.insert(normalHash);
                auto specularHash = scene.matis[matiHash].specular;
                Logger::log(NK_DEBUG, "Found specular texture %s for mesh %s.", specularHash.c_str(), primHash.c_str());
                neededTextHashes.insert(specularHash);
            }
        }
        neededTextHashes.erase("");
        Logger::log(NK_INFO, "Found %d text files to extract from Rpkg files.", neededTextHashes.size());
        if (!neededTextHashes.empty()) {
            std::vector neededTextHashesVec(neededTextHashes.begin(), neededTextHashes.end());
            int result = Rpkg::extractResourcesFromRpkgs(neededTextHashesVec, TEXT);
            if (result != 0) {
                Logger::log(NK_ERROR, "Error extracting Text files from Rpkg files.");
            } else {
                try {
                    FirstLightMaterials::replaceSmallTgas(
                        neededTextHashes, std::filesystem::u8path(navKitSettings.outputFolder) / "tga");
                } catch (const std::exception& error) {
                    Logger::log(NK_WARN, "Error extracting the flat textures: %s", error.what());
                }
                Logger::log(NK_INFO, "Finished extracting %d Text files from Rpkg files.", neededTextHashes.size());
            }
        } else {
            Logger::log(NK_INFO, "No text files to extract from Rpkg files.");
        }
    }
    Logger::log(NK_INFO, "Finished extracting %ss from Rpkg files.", meshFileType.c_str());
    doneExtractingAlocsOrPrims = true;
    Menu::updateMenuState();
}

void SceneMesh::extractAbsolutionPrims() {
    extractingResources = true;
    Menu::updateMenuState();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::filesystem::path primFolder = std::filesystem::u8path(navKitSettings.outputFolder) / "prim";
    if (skipExtractingAlocsOrPrims) {
        Logger::log(NK_INFO, "Skipping extraction of PRIMs from the Hitman: Absolution install.");
        doneExtractingAlocsOrPrims = true;
        Menu::updateMenuState();
        return;
    }
    const std::set<std::string> primHashes = collidablePrims(Scene::getInstance().meshes);
    Logger::log(NK_INFO, "Extracting %zu PRIMs from the Hitman: Absolution install.", primHashes.size());
    try {
        // Earlier GLBs may be of another scene's PRIMs with the same file names, so they are replaced.
        std::error_code removeError;
        for (const auto& file : std::filesystem::directory_iterator(primFolder, removeError)) {
            if (file.path().extension() == ".glb") {
                std::filesystem::remove(file.path(), removeError);
            }
        }
        // The textures go into the PRIM GLBs, which Glacier2Glb's export carries into the scene mesh.
        const bool withTextures = applyTextures;
        const AbsolutionPrim::ExtractResult result = AbsolutionPrim::extract(
            std::filesystem::u8path(navKitSettings.absolutionFolder), primHashes, primFolder, withTextures);
        for (const std::string& missing : result.missing) {
            Logger::log(NK_WARN, "Could not extract PRIM %s. It will be missing from the scene mesh.", missing.c_str());
        }
        for (const std::string& missing : result.missingTextures) {
            Logger::log(NK_DEBUG, "Could not extract the %s.", missing.c_str());
        }
        Logger::log(NK_INFO, "Finished extracting %zu of %zu PRIMs from the Hitman: Absolution install.",
            result.written, primHashes.size());
        if (withTextures) {
            Logger::log(NK_INFO, "Extracted %zu textures; %zu materials or textures could not be extracted.",
                result.texturesWritten, result.missingTextures.size());
        }
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, "Error extracting PRIMs from the Hitman: Absolution install: %s", error.what());
        errorExtracting = true;
        return;
    }
    doneExtractingAlocsOrPrims = true;
    Menu::updateMenuState();
}

void SceneMesh::extractAbsolutionAlocs() {
    extractingResources = true;
    Menu::updateMenuState();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::filesystem::path alocFolder = std::filesystem::u8path(navKitSettings.outputFolder) / "aloc";
    if (skipExtractingAlocsOrPrims) {
        Logger::log(NK_INFO, "Skipping extraction of ALOCs from the Hitman: Absolution install.");
        doneExtractingAlocsOrPrims = true;
        Menu::updateMenuState();
        return;
    }
    const std::set<std::string> alocHashes = collidableAlocs(Scene::getInstance().meshes);
    if (alocHashes.empty()) {
        Logger::log(NK_ERROR,
            "The scene's ALOCs are not known. Set the Hitman: Absolution directory in NavKit Settings and open the "
            "scene again, or build the scene mesh from PRIMs.");
        errorExtracting = true;
        return;
    }
    Logger::log(NK_INFO, "Extracting %zu ALOCs from the Hitman: Absolution install.", alocHashes.size());
    try {
        // Earlier GLBs may be of another scene's ALOCs with the same file names, so they are replaced.
        std::error_code removeError;
        for (const auto& file : std::filesystem::directory_iterator(alocFolder, removeError)) {
            if (file.path().extension() == ".glb") {
                std::filesystem::remove(file.path(), removeError);
            }
        }
        const AbsolutionCollision::ExtractResult result = AbsolutionCollision::extract(
            std::filesystem::u8path(navKitSettings.absolutionFolder), alocHashes, alocFolder);
        for (const std::string& missing : result.missing) {
            Logger::log(NK_WARN, "Could not extract ALOC %s. It will be missing from the scene mesh.", missing.c_str());
        }
        Logger::log(NK_INFO, "Finished extracting %zu of %zu ALOCs from the Hitman: Absolution install.",
            result.written, alocHashes.size());
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, "Error extracting ALOCs from the Hitman: Absolution install: %s", error.what());
        errorExtracting = true;
        return;
    }
    doneExtractingAlocsOrPrims = true;
    Menu::updateMenuState();
}

char* SceneMesh::openSetBlenderFileDialog() {
    return FileUtil::openNfdLoadDialog(nullptr, 0);
}

void SceneMesh::finalizeExtractResources() {
    if (errorExtracting) {
        errorBuilding = false;
        startedSceneMeshGeneration = false;
        blenderSceneMeshBuildStarted = false;
        blenderSceneMeshGenerationDone = false;
        errorExtracting = false;
        extractingResources = false;
        SceneExtract& sceneExtract = SceneExtract::getInstance();
        sceneExtract.alsoBuildAll = false;
        sceneExtract.alsoBuildGlb = false;
    }
    if (doneExtractingAlocsOrPrims) {
        doneExtractingAlocsOrPrims = false;
        const Scene& scene = Scene::getInstance();
        const std::string& fileNameString = scene.loadedSceneFile;
        extractingResources = false;
        buildSceneMeshFromScene();
        Logger::log(NK_INFO, ("Done loading nav.json file: '" + fileNameString + "'.").c_str());
        errorExtracting = false;
    }
    Menu::updateMenuState();
}

bool SceneMesh::shouldExtractTextures() const {
    return meshTypeForBuild == PRIM && applyTextures && extractTextures;
}

void SceneMesh::finalizeSceneMeshBuild() {
    SceneExtract& sceneExtract = SceneExtract::getInstance();
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    if (blenderSceneMeshGenerationDone) {
        startedSceneMeshGeneration = false;
        glbToLoad = (std::filesystem::u8path(navKitSettings.outputFolder) / generatedGlbName).string();
        loadGlb = !blendFileOnlyBuild;
        loadedGlbFile = (std::filesystem::u8path(navKitSettings.outputFolder) / generatedGlbName).string();
        if (loadGlb) {
            source = FileSource::generated();
        }
        blenderSceneMeshBuildStarted = false;
        blenderSceneMeshGenerationDone = false;
        sceneExtract.alsoBuildGlb = false;
        blendFileOnlyBuild = false;
    }
    if (errorBuilding) {
        errorBuilding = false;
        startedSceneMeshGeneration = false;
        blenderSceneMeshBuildStarted = false;
        blenderSceneMeshGenerationDone = false;
        state.loaded = false;
        sceneExtract.alsoBuildAll = false;
        sceneExtract.alsoBuildGlb = false;
        blendFileOnlyBuild = false;
    }
    Menu::updateMenuState();
}

bool SceneMesh::copyFile(const std::string& from, const std::string& to, const std::string& filetype) {
    if (from == to) {
        Logger::log(NK_ERROR, "Cannot overwrite current %s file: %s", filetype.c_str(), from.c_str());
        return false;
    }

    auto start = std::chrono::high_resolution_clock::now();
    Logger::log(NK_INFO, "Copying %s from '%s' to '%s'...", filetype.c_str(), from.c_str(), to.c_str());

    try {
        std::filesystem::copy(from, to, std::filesystem::copy_options::overwrite_existing);
        auto end = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
        Logger::log(NK_INFO, "Finished saving %s in %lld ms.", filetype.c_str(), duration.count());
        return true;
    } catch (const std::filesystem::filesystem_error& e) {
        Logger::log(NK_ERROR, "Error copying %s file: %s", filetype.c_str(), e.what());
        return false;
    }
}

void SceneMesh::saveGlbMesh(const std::string& sourcePath, const std::string& destinationPath) {
    const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::string msg = "Saving GLB to file at ";
    msg += std::ctime(&start_time);
    Logger::log(NK_INFO, msg.data());
    backgroundWorker.emplace([this, sourcePath, destinationPath] {
        if (ensureGlbFile() && copyFile(sourcePath, destinationPath, "GLB")) {
            Project::fileSaved([this, destinationPath] { source = FileSource::disk(destinationPath); });
        }
    });
}

void SceneMesh::saveBlendMesh(std::string blendToCopy, std::string newFileName) {
    const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::string msg = "Saving Blend to file at ";
    msg += std::ctime(&start_time);
    Logger::log(NK_INFO, msg.data());
    backgroundWorker.emplace(&SceneMesh::copyFile, blendToCopy, newFileName, "Blend");
}

void SceneMesh::applyRenderStates() {
    const std::filesystem::path folder = std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "mati";
    const auto pathOf = [&folder](const std::string& hash) { return folder / (hash + ".MATI"); };
    std::map<std::string, std::vector<Mesh*>> meshesOf;
    for (Mesh& mesh : model.meshes) {
        if (const size_t end = mesh.material.find("_Material"); end == 16) {
            meshesOf[mesh.material.substr(0, end)].push_back(&mesh);
        }
    }
    const auto hasAlpha = [](const Mesh& mesh) {
        return std::ranges::any_of(mesh.textures,
            [](const Texture& texture) { return texture.type == "texture_diffuse" && texture.hasBlendedAlpha; });
    };
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::vector<std::string> missing;
    for (const auto& hash : meshesOf | std::views::keys) {
        if (!std::filesystem::exists(pathOf(hash), error)) {
            missing.push_back(hash);
        }
    }
    if (!missing.empty()) {
        while (Rpkg::extractionDataInitInProgress) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (Rpkg::canExtract() && Rpkg::gameVersion == Rpkg::GAME_HM3) {
            Rpkg::extractResourcesFromRpkgs(missing, "MATI", folder);
        }
    }
    for (const auto& [hash, meshes] : meshesOf) {
        std::ifstream file(pathOf(hash), std::ios::binary);
        const std::vector<uint8_t> mati{std::istreambuf_iterator<char>(file), {}};
        if (!mati.empty()) {
            const GlacierMaterial::HitmanRenderState state = GlacierMaterial::hitmanRenderState(mati);
            for (Mesh* mesh : meshes) {
                mesh->castsShadow = !state.isBlended;
                // The others, such as stickers, have in their textures how much they hide.
                mesh->isGlass = state.isBlended && !hasAlpha(*mesh);
                mesh->isBlended |= mesh->isGlass;
                mesh->isTwoSided = state.isTwoSided;
            }
        }
    }
}

void SceneMesh::loadGlbMesh() {
    const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::string msg = builtGeometry ? "Loading the scene mesh from memory at " : "Loading GLB from file at ";
    msg += std::ctime(&start_time);
    Logger::log(NK_INFO, msg.data());
    const auto start = std::chrono::high_resolution_clock::now();

    const auto loadPolicy = Threading::getMaxThreads() > 1 ? std::launch::async : std::launch::deferred;
    auto recastFuture = std::async(loadPolicy, [this]() {
        Logger::log(NK_INFO, "Loading GLB model data to Recast...");
        const RecastAdapter& recastAdapter = RecastAdapter::getInstance();
        const int result =
            (builtGeometry ? recastAdapter.loadInputGeom(*builtGeometry) : recastAdapter.loadInputGeom(glbToLoad)) &&
            recastAdapter.getVertCount() != 0;
        Logger::log(NK_INFO, "Done loading GLB model data to Recast.");
        return result;
    });

    auto modelFuture = std::async(std::launch::deferred, [this]() {
        Logger::log(NK_INFO, "Loading GLB model data to rendering system...");
        if (builtGeometry) {
            model.loadModelData(
                *builtGeometry, builtWithTextures ? builtSource->look(*builtGeometry) : SceneGeometry::Look{});
        } else {
            model.loadModelData(glbToLoad);
            applyRenderStates();
        }
        Logger::log(NK_INFO, "Done loading GLB model data to rendering system.");
    });

    modelFuture.get();
    if (recastFuture.get()) {
        if (glbLoadDone.empty()) {
            glbLoadDone.push_back(true);
            const auto end = std::chrono::high_resolution_clock::now();
            const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
            msg = "Finished loading GLB in ";
            msg += std::to_string(duration.count());
            msg += " seconds";
            Logger::log(NK_INFO, msg.data());
        }
    } else {
        Logger::log(NK_ERROR, "Error loading GLB. It may be invalid, too large, or contain no triangles.");
        model.meshes.clear();
        glbLoadFailed = true;
        SceneExtract::getInstance().alsoBuildAll = false;
        Menu::updateMenuState();
    }
}

std::set<std::string> SceneMesh::backdropPrims() {
    std::set<std::string> prims;
    for (const Json::Mesh& backdrop : Scene::getInstance().backdrops) {
        prims.insert(backdrop.primHash);
    }
    return prims;
}

void SceneMesh::renderGlb() const {
    const Renderer& renderer = Renderer::getInstance();

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    renderer.shader.use();

    if (tileTextureId != 0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tileTextureId);
        renderer.shader.setInt("tileTexture", 0);
    }

    auto modelTransform = glm::mat4(1.0f);
    modelTransform = glm::translate(modelTransform, glm::vec3(0.0f, 0.0f, 0.0f));
    modelTransform = glm::scale(modelTransform, glm::vec3(1.0f, 1.0f, 1.0f));
    renderer.shader.setMat4("projection", renderer.projection);
    renderer.shader.setMat4("view", renderer.view);
    renderer.shader.setMat4("model", modelTransform);
    renderer.shader.setMat3("normalMatrix", glm::transpose(glm::inverse(glm::mat3(modelTransform))));
    renderer.shader.setVec4("flatColor", glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));

    if (const Model* drawn = drawnModel()) {
        drawn->draw(renderer.shader, renderer.projection * renderer.view, backdropPrims());
    }
}

char* SceneMesh::openLoadGlbFileDialog() {
    nfdu8filteritem_t filters[1] = {{"GLB files", "glb"}};
    return FileUtil::openNfdLoadDialog(filters, 1);
}

char* SceneMesh::openSaveGlbFileDialog() {
    nfdu8filteritem_t filters[1] = {{"GLB files", "glb"}};
    return FileUtil::openNfdSaveDialog(filters, 1, "output.glb");
}

char* SceneMesh::openSaveBlendFileDialog() {
    nfdu8filteritem_t filters[1] = {{"Blend files", "blend"}};
    return FileUtil::openNfdSaveDialog(filters, 1, "output.blend");
}

void SceneMesh::handleOpenGlbClicked() {
    if (const char* fileName = openLoadGlbFileDialog()) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Glb, fileName);
        loadGlbFromFile(fileName, FileSource::disk(fileName));
    }
}

void SceneMesh::loadGlbFromFile(const std::string& fileName, const FileSource& fileSource) {
    loadedGlbFile = fileName;
    builtGeometry.reset();
    source = fileSource;
    state.loaded = false;
    glbToLoad = fileName;
    loadGlb = true;
    Menu::updateMenuState();
}

bool SceneMesh::isLoadingGlb() const {
    return loadGlb || !glbToLoad.empty() || !glbLoadDone.empty();
}

void SceneMesh::handleSaveGlbClicked() {
    if (const char* fileName = openSaveGlbFileDialog()) {
        std::filesystem::path outputPath = std::filesystem::u8path(fileName);
        if (outputPath.extension() != ".glb") {
            outputPath.replace_extension(".glb");
        }
        saveGlbMesh(loadedGlbFile, outputPath.string());
    }
}

void SceneMesh::handleSaveBlendClicked() {
    if (const char* fileName = openSaveBlendFileDialog()) {
        const std::string fileNameStr = fileName;
        const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
        const std::string blendOutputFileName =
            (std::filesystem::u8path(navKitSettings.outputFolder) / "output.blend").string();
        saveBlendMesh(blendOutputFileName, fileNameStr);
    }
}

bool SceneMesh::canLoad() const {
    return glbToLoad.empty();
}

bool SceneMesh::canBuildGlbFromNavp() {
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const Navp& navp = Navp::getInstance();
    return navKitSettings.hasOutputFolder() && navp.state.loaded;
}

bool SceneMesh::canBuildGlbFromScene() const {
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const Scene& scene = Scene::getInstance();
    // Absolution's PRIMs come from its install, HITMAN 3's and First Light's from their RPKG files.
    const bool hasGameFiles = scene.game == Scene::GAME_HMA ? navKitSettings.hasAbsolutionFolder()
        : scene.game == Scene::GAME_KNT ? navKitSettings.hasFirstLightFolder() && Rpkg::gameVersion == Rpkg::GAME_KNT &&
            Rpkg::extractionDataInitComplete
                                        : navKitSettings.hasHitmanFolder() && Rpkg::extractionDataInitComplete;
    return hasGameFiles && navKitSettings.hasOutputFolder() && !extractingResources &&
        (navKitSettings.hasBlenderPath() || canBuildInMemory()) && scene.state.loaded && !blenderSceneMeshBuildStarted &&
        !blenderSceneMeshGenerationDone && Scene::canExtractMeshesFromGameFiles(scene.game);
}

bool SceneMesh::canSaveBlend() const {
    return blendFileBuilt;
}

bool SceneMesh::canBuildBlendFromScene() const {
    return NavKitSettings::getInstance().hasBlenderPath() && canBuildGlbFromScene();
}

bool SceneMesh::canBuildBlendAndGlbFromScene() const {
    return canBuildBlendFromScene();
}

void SceneMesh::handleBuildGlbFromSceneClicked() {
    backgroundWorker.emplace(&SceneMesh::extractResourcesAndStartSceneMeshBuild, this);
}

void SceneMesh::handleBuildBlendFromSceneClicked() {
    blendFileOnlyBuild = true;
    blendFileAndGlbBuild = false;
    backgroundWorker.emplace(&SceneMesh::extractResourcesAndStartSceneMeshBuild, this);
}

void SceneMesh::handleBuildBlendAndGlbFromSceneClicked() {
    blendFileOnlyBuild = false;
    blendFileAndGlbBuild = true;
    backgroundWorker.emplace(&SceneMesh::extractResourcesAndStartSceneMeshBuild, this);
}

void SceneMesh::handleBuildGlbFromNavpClicked() {
    return buildGlbFromNavp(true, true);
}

void SceneMesh::finalizeLoad() {
    if (loadGlb) {
        loadedGlbFile = glbToLoad;
        RecastAdapter& recastAdapter = RecastAdapter::getInstance();
        recastAdapter.selectedObject = "";
        recastAdapter.markerPositionSet = false;
        const std::string msg =
            builtGeometry ? "Loading the scene mesh from memory..." : "Loading GLB file: '" + glbToLoad + "'...";
        Logger::log(NK_INFO, msg.data());
        backgroundWorker.emplace(&SceneMesh::loadGlbMesh, this);
        loadGlb = false;
    }

    if (glbLoadFailed) {
        glbLoadFailed = false;
        glbToLoad.clear();
        source = {};
        Menu::updateMenuState();
    }

    if (!glbLoadDone.empty()) {
        if (const RecastAdapter& recastAdapter = RecastAdapter::getInstance(); recastAdapter.inputGeom) {
            Logger::log(NK_INFO, "Creating OpenGL buffers for model...");
            loadTileTexture();
            model.initGl();
            Logger::log(NK_INFO, "Finished creating OpenGL buffers.");

            recastAdapter.handleMeshChanged();
            Navp::updateExclusionBoxConvexVolumes();
        }
        state.loaded = true;
        glbLoadDone.clear();
        glbToLoad.clear();
        Menu::updateMenuState();
        Logger::log(NK_INFO, "GLB load complete.");
        if (Navp& navp = Navp::getInstance(); SceneExtract::getInstance().alsoBuildAll && navp.canBuildNavp()) {
            if (Scene::getInstance().game == Scene::GAME_HMA) {
                navp.handleOpenNavpOfAbsolutionLevel(true);
            } else {
                Logger::log(NK_INFO, "Building Navp...");
                navp.handleBuildNavpClicked();
            }
        }
    }
}

std::string SceneMesh::buildPrimLodsString() const {
    std::string primLodsStr;
    for (const bool primLod : primLods) {
        primLodsStr += primLod ? '1' : '0';
    }
    return primLodsStr;
}

void SceneMesh::loadSettings() {
    const ProjectSettings& projectSettings = ProjectSettings::getInstance();
    meshTypeForBuild = strcmp(projectSettings.getValue("Obj", "meshTypeForBuild"), "ALOC") == 0 ? ALOC : PRIM;
    const std::string primLodsStr = projectSettings.getValue("Obj", "primLods");
    for (int i = 0; i < 8; ++i) {
        if (i < primLodsStr.size()) {
            primLods[i] = primLodsStr[i] == '1';
        } else {
            primLods[i] = true;
        }
    }
    sceneMeshBuildType = strcmp(projectSettings.getValue("Obj", "sceneMeshBuildType"), "COPY") == 0 ? COPY : INSTANCE;
    skipExtractingAlocsOrPrims = strcmp(projectSettings.getValue("Obj", "skipExtractingAlocsOrPrims"), "true") == 0;
    filterToIncludeBox = strcmp(projectSettings.getValue("Obj", "filterToIncludeBox"), "true") == 0;
    extractTextures = strcmp(projectSettings.getValue("Obj", "extractTextures"), "true") == 0;
    applyTextures = strcmp(projectSettings.getValue("Obj", "applyTextures"), "true") == 0;
    buildInMemory = strcmp(projectSettings.getValue("Obj", "buildInMemory"), "true") == 0;
}

void SceneMesh::saveSceneMeshSettings() const {
    ProjectSettings& projectSettings = ProjectSettings::getInstance();

    const char* meshTypeStr = (meshTypeForBuild == PRIM) ? "PRIM" : "ALOC";
    projectSettings.setValue("Obj", "meshTypeForBuild", meshTypeStr);

    const std::string primLodsStr = buildPrimLodsString();
    projectSettings.setValue("Obj", "primLods", primLodsStr);

    const char* buildTypeStr = (sceneMeshBuildType == COPY) ? "COPY" : "INSTANCE";
    projectSettings.setValue("Obj", "sceneMeshBuildType", buildTypeStr);

    const char* skipRpkgExtract = skipExtractingAlocsOrPrims ? "true" : "false";
    projectSettings.setValue("Obj", "skipExtractingAlocsOrPrims", skipRpkgExtract);

    const char* filterEnabled = filterToIncludeBox ? "true" : "false";
    projectSettings.setValue("Obj", "filterToIncludeBox", filterEnabled);

    const char* extractTexturesEnabled = extractTextures ? "true" : "false";
    projectSettings.setValue("Obj", "extractTextures", extractTexturesEnabled);

    const char* applyTexturesEnabled = applyTextures ? "true" : "false";
    projectSettings.setValue("Obj", "applyTextures", applyTexturesEnabled);
    projectSettings.setValue("Obj", "buildInMemory", buildInMemory ? "true" : "false");
}

bool SceneMesh::hasAloc(const Json::Mesh& mesh) {
    if (mesh.alocHash.empty()) {
        return false;
    }
    std::string lower = mesh.alocHash;
    std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return std::tolower(c); });
    return lower != "null";
}

bool SceneMesh::hasPrim(const Json::Mesh& mesh) {
    return !mesh.primHash.empty() && mesh.primHash.front() != '<';
}

std::set<std::string> SceneMesh::collidablePrims(const std::vector<Json::Mesh>& meshes) {
    std::set<std::string> primHashes;
    for (const Json::Mesh& mesh : meshes) {
        if (mesh.hasCollision && hasPrim(mesh)) {
            primHashes.insert(mesh.primHash);
        }
    }
    return primHashes;
}

std::set<std::string> SceneMesh::collidableAlocs(const std::vector<Json::Mesh>& meshes) {
    std::set<std::string> alocHashes;
    for (const Json::Mesh& mesh : meshes) {
        if (mesh.hasCollision && hasAloc(mesh)) {
            alocHashes.insert(mesh.alocHash);
        }
    }
    return alocHashes;
}

bool SceneMesh::writeAlocExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file) {
    return writeExtractionScene(meshes, file, "ALOC", hasAloc);
}

bool SceneMesh::writePrimExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file) {
    return writeExtractionScene(meshes, file, "PRIM", hasPrim);
}

bool SceneMesh::writeExtractionScene(const std::vector<Json::Mesh>& meshes, const std::filesystem::path& file,
    const char* type, bool (*hasResource)(const Json::Mesh&)) {
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << R"({"meshes":[)";
    bool first = true;
    for (const Json::Mesh& mesh : meshes) {
        if (!hasResource(mesh)) {
            continue;
        }
        if (!first) {
            f << ",";
        }
        first = false;
        mesh.writeJson(f);
    }
    f << R"(],"pfBoxes":[],"pfSeedPoints":[]})";
    f.close();
    if (!f) {
        Logger::log(NK_ERROR, "Could not write the scene to extract %ss from to %s.", type, file.string().c_str());
        return false;
    }
    return true;
}

void SceneMesh::resetDefaults() {
    meshTypeForBuild = ALOC;
    for (bool& primLod : primLods) {
        primLod = true;
    }
    sceneMeshBuildType = COPY;
    skipExtractingAlocsOrPrims = false;
    filterToIncludeBox = true;
    buildInMemory = true;
}

void SceneMesh::clear() {
    loadedGlbFile.clear();
    builtGeometry.reset();
    generatedGlbName.clear();
    source = {};
    state.loaded = false;
    glbLoadFailed = false;
    loadGlb = false;
    files.clear();
    glbToLoad.clear();
    glbLoadDone.clear();
    startedSceneMeshGeneration = false;
    blenderSceneMeshBuildStarted = false;
    blenderSceneMeshGenerationDone = false;
    blendFileOnlyBuild = false;
    blendFileAndGlbBuild = false;
    blendFileBuilt = false;
    errorBuilding = false;
    skipExtractingAlocsOrPrims = false;
    errorExtracting = false;
    extractingResources = false;
    doneExtractingAlocsOrPrims = false;
    objectTriangleRanges.clear();
    doGlbHitTest = false;
    model.cleanup();
    RecastAdapter::getInstance().resetMesh();
    if (hSceneMeshDialog) {
        updateSceneMeshDialogControls(hSceneMeshDialog);
    }
}
