#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/NavKitConfig.h"
#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/module/Grid.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/InputHandler.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/BrickExport.h"
#include "../../include/NavKit/module/BrickModExport.h"
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/FileUtil.h"
#include <filesystem>
#include <algorithm>
#include <wx/msgdlg.h>
#include <wx/thread.h>
#include <wx/utils.h>

wxMenuBar* Menu::createMenuBar() {
    auto* bar = new wxMenuBar();
    auto* file = new wxMenu();

    auto* newMenu = new wxMenu();
    newMenu->Append(IDM_FILE_NEW_PROJECT, "&Project");
    newMenu->AppendSeparator();
    newMenu->Append(IDM_FILE_NEW_SCENE, "&Scene");
    newMenu->Append(IDM_FILE_NEW_SCENE_MESH, "Scene &Mesh");
    newMenu->Append(IDM_FILE_NEW_NAVP, "&Navmesh");
    newMenu->Append(IDM_FILE_NEW_AIRG, "&Airg");
    newMenu->Append(IDM_FILE_NEW_CRMD, "&Crmd");
    newMenu->Append(IDM_FILE_NEW_GFXF, "&Gfxf");
    newMenu->Append(IDM_FILE_NEW_VOXL, "&Voxl");
    file->AppendSubMenu(newMenu, "&New");

    auto* open = new wxMenu();
    open->Append(IDM_FILE_OPEN_PROJECT, "&Project...");
    open->AppendSeparator();
    open->Append(IDM_FILE_OPEN_SCENE, "&Scene...");
    open->Append(IDM_FILE_OPEN_GLB, "&GLB...");
    open->Append(IDM_FILE_OPEN_NAVP, "&Navmesh...");
    open->Append(IDM_FILE_OPEN_AIRG, "&Airg...");
    open->Append(IDM_FILE_OPEN_CRMD, "&Crmd...");
    open->Append(IDM_FILE_OPEN_GFXF, "Gf&xf...");
    open->Append(IDM_FILE_OPEN_GFX, "G&fx...");
    open->Append(IDM_FILE_OPEN_VOXL, "&Voxl...");
    open->Append(IDM_FILE_OPEN_SCDA, "Scd&a...");
    open->AppendSeparator();
    open->Append(IDM_FILE_OPEN_NAVP_FROM_RPKG, "Navmesh from &Rpkg...");
    open->Append(IDM_FILE_OPEN_NAVP_FROM_ABSOLUTION, "Navmesh from A&bsolution...");
    open->Append(IDM_FILE_OPEN_NAVP_OF_ABSOLUTION_LEVEL, "Navmesh of the Loaded Absolution Level");
    open->Append(IDM_FILE_OPEN_AIRG_FROM_RPKG, "Airg from Rpkg...");
    open->Append(IDM_FILE_OPEN_AIRG_FROM_ABSOLUTION, "Airg from Absolution...");
    open->Append(IDM_FILE_OPEN_AIRG_OF_ABSOLUTION_LEVEL, "Airg of the Loaded Absolution Level");
    open->Append(IDM_FILE_OPEN_CRMD_FROM_RPKG, "Crmd from Rpkg...");
    open->Append(IDM_FILE_OPEN_GFXF_FROM_RPKG, "Gfxf from Rpkg...");
    open->Append(IDM_FILE_OPEN_VOXL_FROM_RPKG, "Voxl from Rpkg...");
    open->Append(IDM_FILE_OPEN_SCDA_FROM_RPKG, "Scda from Rpkg...");
    file->AppendSubMenu(open, "&Open");
    file->Append(IDM_FILE_OPEN_RECENT, "Open &Recent", RecentFiles::getInstance().createMenu());
    file->AppendSeparator();

    file->Append(IDM_FILE_SAVE_PROJECT, "&Save Project");
    file->Append(IDM_FILE_SAVE_PROJECT_AS, "Save Project &As...");
    auto* save = new wxMenu();
    save->Append(IDM_FILE_SAVE_SCENE, "&Scene...");
    save->Append(IDM_FILE_SAVE_GLB, "&GLB...");
    save->Append(IDM_FILE_SAVE_BLEND, "&Blend...");
    save->Append(IDM_FILE_SAVE_NAVP, "&Navp...");
    save->Append(IDM_FILE_SAVE_NAVP_FIRST_LIGHT, "Navp for First &Light...");
    save->Append(IDM_FILE_SAVE_NMSH, "N&msh...");
    save->Append(IDM_FILE_SAVE_AIRG, "&Airg...");
    save->Append(IDM_FILE_SAVE_CRMD, "&Crmd...");
    save->Append(IDM_FILE_SAVE_GFXF, "Gf&xf...");
    save->Append(IDM_FILE_SAVE_GFX, "G&fx...");
    save->Append(IDM_FILE_SAVE_VOXL, "&Voxl...");
    file->AppendSubMenu(save, "Sa&ve");
    auto* exportMenu = new wxMenu();
    exportMenu->Append(IDM_FILE_EXPORT_PROJECT, "&Project...");
    exportMenu->Append(IDM_FILE_EXPORT_BRICK, "Scene as Glacier &Brick...");
    exportMenu->Append(IDM_FILE_EXPORT_HITMAN_MOD, "Scene as &HITMAN 3 Mod...");
    exportMenu->Append(IDM_FILE_EXPORT_HITMAN_MOD_RESOURCES, "HITMAN 3 Mod &Resources for Scene...");
    file->AppendSubMenu(exportMenu, "&Export");
    file->AppendSeparator();
    file->Append(IDM_FILE_EXIT, "E&xit");
    bar->Append(file, "&File");

    auto* edit = new wxMenu();
    edit->AppendCheckItem(IDM_EDIT_NAVP_STAIRS, "&Stairs Area");
    edit->AppendCheckItem(IDM_EDIT_NAVP_PLANNER_EXCLUDED, "&Planner Excluded Area");
    edit->AppendCheckItem(IDM_EDIT_AIRG_CONNECT_WAYPOINT, "&Connect Airg Waypoint Mode");
    edit->AppendCheckItem(IDM_EDIT_AIRG_DISCONNECT_WAYPOINT, "&Disconnect Airg Waypoint Mode");
    bar->Append(edit, "&Edit");

    auto* settings = new wxMenu();
    settings->Append(IDM_SETTINGS_NAVKIT, "&NavKit Settings");
    settings->Append(IDM_SETTINGS_SCENE, "&Scene Settings");
    settings->Append(IDM_SETTINGS_RECAST, "&Recast Settings");
    settings->Append(IDM_SETTINGS_SCENE_MESH, "&Scene Mesh Settings");
    settings->Append(IDM_SETTINGS_AIRG, "&Airg Settings");
    settings->Append(IDM_SETTINGS_GFXF, "&Gfxf Settings");
    settings->Append(IDM_SETTINGS_CRMD, "&Crmd Settings");
    settings->Append(IDM_SETTINGS_SCDA, "Sc&da Settings");
    bar->Append(settings, "&Settings");

    auto* view = new wxMenu();
    view->AppendCheckItem(IDM_VIEW_ORTHOGRAPHIC_TOP_VIEW, "&Orthographic Top View");
    view->AppendSeparator();
    view->AppendRadioItem(IDM_VIEW_MATERIAL_PREVIEW, "&Material Preview");
    view->AppendRadioItem(IDM_VIEW_RENDERED, "&Rendered");
    view->Check(Renderer::getInstance().viewMode == Renderer::ViewMode::RENDERED ? IDM_VIEW_RENDERED
                                                                                 : IDM_VIEW_MATERIAL_PREVIEW,
        true);
    view->AppendSeparator();
    view->AppendCheckItem(IDM_VIEW_CAST_SHADOWS, "&Cast Shadows");
    view->Check(IDM_VIEW_CAST_SHADOWS, Renderer::getInstance().castShadows);
    view->AppendSeparator();
    auto* sceneView = new wxMenu();
    sceneView->AppendCheckItem(IDM_VIEW_SCENE_SHOW_BBOX, "Show &Bounding Box")->Check();
    sceneView->AppendCheckItem(IDM_VIEW_SCENE_SHOW_AXES, "Show &Axes")->Check();
    sceneView->AppendCheckItem(IDM_VIEW_GLB_SHOW_GLB, "Show &GLB")->Check();
    sceneView->AppendSeparator();
    sceneView->AppendRadioItem(IDM_VIEW_SCENE_DRAW_MESH, "Draw Scene &Mesh")->Check();
    sceneView->AppendRadioItem(IDM_VIEW_SCENE_DRAW_ALOCS, "Draw Game A&LOCs");
    sceneView->AppendRadioItem(IDM_VIEW_SCENE_DRAW_PRIMS, "Draw Game &PRIMs");
    view->AppendSubMenu(sceneView, "&Scene");
    auto* navpView = new wxMenu();
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_NAVP, "Show &Navmesh")->Check();
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_INDICES, "Show Navmesh &Indices");
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_KD_TREE, "Show &KD Tree");
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_PF_EXCLUDE_BOXES, "Show &Exclusion Boxes")->Check();
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_PF_BRIDGE_BOXES, "Show &Planner Excluded Bridge Boxes")->Check();
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_PF_SEED_POINTS, "Show &Seed Points")->Check();
    navpView->AppendCheckItem(IDM_VIEW_NAVP_Z_RENDER_OFFSET, "&Z Render Offset");
    navpView->AppendCheckItem(IDM_VIEW_NAVP_SHOW_RECAST_DEBUG_INFO, "Show &Recast Debug Info");
    view->AppendSubMenu(navpView, "&Navmesh");
    auto* airgView = new wxMenu();
    airgView->AppendCheckItem(IDM_VIEW_AIRG_SHOW_AIRG, "Show &Airg")->Check();
    airgView->AppendCheckItem(IDM_VIEW_AIRG_SHOW_INDICES, "Show Airg &Indices");
    airgView->AppendCheckItem(IDM_VIEW_AIRG_SHOW_GRID, "Show &Grid");
    airgView->AppendCheckItem(IDM_VIEW_AIRG_SHOW_RECAST_DEBUG_INFO, "Show &Recast Debug Info");
    airgView->AppendSeparator();
    airgView->AppendRadioItem(IDM_VIEW_AIRG_CELL_COLOR_OFF, "Airg Cell: &None")->Check();
    airgView->AppendRadioItem(IDM_VIEW_AIRG_CELL_COLOR_BITMAP, "Airg Cell: Area &Bitmap");
    airgView->AppendRadioItem(IDM_VIEW_AIRG_CELL_COLOR_VISION_DATA, "Airg Cell: &Vision Data");
    airgView->AppendRadioItem(IDM_VIEW_AIRG_CELL_COLOR_LAYER, "Airg Cell: &Layer");
    airgView->AppendRadioItem(IDM_VIEW_AIRG_CELL_COLOR_DEAD_END, "Airg Cell: &Dead End");
    view->AppendSubMenu(airgView, "&Airg");
    auto* voxlView = new wxMenu();
    voxlView->AppendCheckItem(IDM_VIEW_VOXL_SHOW_VOXL, "Show &Voxl")->Check();
    voxlView->AppendCheckItem(IDM_VIEW_VOXL_SHOW_LINKS, "Show Voxl &Neighbour Links");
    view->AppendSubMenu(voxlView, "&Voxl");
    view->AppendSeparator();
    view->AppendCheckItem(IDM_VIEW_CRMD_SHOW_CRMD, "Show &Crmd")->Check();
    view->AppendCheckItem(IDM_VIEW_SCDA_SHOW_SCDA, "Show Scd&a")->Check();
    view->AppendCheckItem(IDM_VIEW_GFXF_SHOW_GFXF, "Show GFX&F")->Check();
    view->AppendSeparator();
    view->AppendCheckItem(IDM_VIEW_LOG_SHOW_LOG, "Show &Log")->Check();
    bar->Append(view, "&View");

    auto* extract = new wxMenu();
    extract->Append(IDM_EXTRACT_SCENE, "Extract &Scene from game");
    extract->Append(IDM_EXTRACT_SCENE_AND_BUILD_GLB, "Extract Scene from game and build &GLB");
    extract->Append(IDM_EXTRACT_SCENE_AND_BUILD_ALL, "Extract Scene, build &navp and airg");
    extract->AppendSeparator();
    extract->Append(IDM_EXTRACT_WHOLE_MISSION, "Extract whole &Mission from Hitman: Absolution");
    bar->Append(extract, "&Extract");

    auto* build = new wxMenu();
    build->Append(IDM_BUILD_GLB_FROM_SCENE, "Build GLB from &Scene");
    build->Append(IDM_BUILD_GLB_FROM_NAVP, "Build GLB from &Navmesh");
    build->Append(IDM_BUILD_BLEND_AND_GLB_FROM_SCENE, "Build GLB and Blend from &Scene");
    build->Append(IDM_BUILD_BLEND_FROM_SCENE, "Build Blend from &Scene");
    build->AppendSeparator();
    build->Append(IDM_BUILD_NAVP, "Build &Navmesh from GLB and Scene");
    build->AppendSeparator();
    build->Append(IDM_BUILD_AIRG, "Build &Airg from Navmesh and GLB");
    build->AppendSeparator();
    build->Append(IDM_BUILD_ALL_CRMDS, "Build &All Crmds from Scene, Navmesh and GLB");
    build->AppendSeparator();
    build->Append(IDM_BUILD_GFX, "Build G&FX from Scene, Navmesh and GLB");
    build->AppendSeparator();
    build->Append(IDM_BUILD_SCDAS, "Build S&CDAs from Scene and GLB");
    build->AppendSeparator();
    build->Append(IDM_BUILD_VOXLS, "Build &Voxls from Scene and GLB");
    bar->Append(build, "&Build");

#ifdef _WIN32
    auto* tools = new wxMenu();
    tools->Append(IDM_TOOLS_OPEN_BULK_GENERATION_TOOL, "Open &Bulk Generation Tool");
    bar->Append(tools, "&Tools");
#endif

    auto* help = new wxMenu();
    help->Append(IDM_HELP_CONTENTS, "&Help Contents");
    help->AppendSeparator();
    help->Append(IDM_HELP_ABOUT, "&About");
    bar->Append(help, "&Help");
    return bar;
}

void Menu::openSiblingApplication(const char* executableName, wxWindow* parent) {
    const std::filesystem::path directory = std::filesystem::u8path(FileUtil::getExecutablePath()).parent_path();
    const std::filesystem::path executable = directory / executableName;
    if (!std::filesystem::is_regular_file(executable)) {
        wxMessageBox("Could not find " + wxString(executable.wstring()) + ".", "NavKit", wxOK | wxICON_ERROR, parent);
        return;
    }
    wxExecuteEnv environment;
    environment.cwd = directory.wstring();
    const wxString command = "\"" + wxString(executable.wstring()) + "\"";
    if (wxExecute(command, wxEXEC_ASYNC, nullptr, &environment) == 0) {
        wxMessageBox("Could not start " + wxString(executable.wstring()) + ".", "NavKit", wxOK | wxICON_ERROR, parent);
    }
}

void Menu::setMenuItemEnabled(const int menuId, const bool isEnabled) {
    if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
        frame->GetMenuBar()->Enable(menuId, isEnabled);
    }
}

void Menu::handleCheckboxMenuItem(const int menuId, bool& stateVariable, const char* itemName) {
    stateVariable = !stateVariable;
    if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
        frame->GetMenuBar()->Check(menuId, stateVariable);
    }
    Logger::log(NK_DEBUG, ("Toggled " + std::string(itemName) + " " + (stateVariable ? "ON" : "OFF")).data());
}

void Menu::handleCellColorDataRadioMenuItem(const int selectedMenuId) {
    const std::vector<int> menuGroupIds = {IDM_VIEW_AIRG_CELL_COLOR_OFF, IDM_VIEW_AIRG_CELL_COLOR_BITMAP,
        IDM_VIEW_AIRG_CELL_COLOR_VISION_DATA, IDM_VIEW_AIRG_CELL_COLOR_LAYER, IDM_VIEW_AIRG_CELL_COLOR_DEAD_END};
    if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
        for (const int menuId : menuGroupIds) {
            frame->GetMenuBar()->Check(menuId, selectedMenuId == menuId);
        }
    }
    std::string itemName;
    CellColorDataSource selectedCellColorDataSource;
    switch (selectedMenuId) {
    case IDM_VIEW_AIRG_CELL_COLOR_OFF:
        itemName = "off";
        selectedCellColorDataSource = OFF;
        break;
    case IDM_VIEW_AIRG_CELL_COLOR_BITMAP:
        itemName = "Bitmap";
        selectedCellColorDataSource = AIRG_BITMAP;
        break;
    case IDM_VIEW_AIRG_CELL_COLOR_VISION_DATA:
        itemName = "Vision Data";
        selectedCellColorDataSource = VISION_DATA;
        break;
    case IDM_VIEW_AIRG_CELL_COLOR_LAYER:
        itemName = "Layer";
        selectedCellColorDataSource = LAYER;
        break;
    case IDM_VIEW_AIRG_CELL_COLOR_DEAD_END:
        itemName = "Dead End";
        selectedCellColorDataSource = DEAD_END;
        break;
    default:
        return;
    }
    Airg::getInstance().cellColorSource = selectedCellColorDataSource;
    Logger::log(NK_DEBUG, ("Set Cell Color Data Source to " + std::string(itemName)).data());
}

void Menu::updateMenuState() {
    if (!wxIsMainThread()) {
        if (wxTheApp) {
            wxTheApp->CallAfter([] { updateMenuState(); });
        }
        return;
    }
    const Scene& scene = Scene::getInstance();
    const SceneExtract& sceneExtract = SceneExtract::getInstance();
    const Airg& airg = Airg::getInstance();
    const Navp& navp = Navp::getInstance();
    const Crmd& crmd = Crmd::getInstance();
    const SceneMesh& obj = SceneMesh::getInstance();
    const Gfxf& gfxf = Gfxf::getInstance();
    const bool isSceneLoaded = scene.state.loaded;
    const bool isNavpLoaded = navp.state.loaded;
    const bool isGlbLoaded = obj.state.loaded;
    const bool isAreaSelected = isNavpLoaded && navp.selectedNavpAreaIndex != -1;
    bool hasGfxfResources = false;
    {
        std::lock_guard lock(Gfxf::gfxfHashIoiStringMapMutex);
        hasGfxfResources = !Gfxf::gfxfHashIoiStringMap.empty();
    }

    setMenuItemEnabled(IDM_FILE_OPEN_AIRG, airg.canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_GLB, obj.canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_NAVP_FROM_RPKG, Rpkg::canExtract());
    setMenuItemEnabled(IDM_FILE_OPEN_NAVP_FROM_ABSOLUTION,
        !NavKitSettings::getInstance().absolutionFolder.empty() && !navp.state.loading && !navp.state.building);
    setMenuItemEnabled(IDM_FILE_OPEN_AIRG_FROM_RPKG, Rpkg::canExtract());
    setMenuItemEnabled(IDM_FILE_OPEN_AIRG_FROM_ABSOLUTION,
        !NavKitSettings::getInstance().absolutionFolder.empty() && !airg.state.busy());
    const Scene& levelScene = Scene::getInstance();
    const bool hasAbsolutionLevel = levelScene.state.loaded && levelScene.game == Scene::GAME_HMA &&
        NavKitSettings::getInstance().hasAbsolutionFolder();
    setMenuItemEnabled(IDM_FILE_OPEN_NAVP_OF_ABSOLUTION_LEVEL, hasAbsolutionLevel && !navp.state.busy());
    setMenuItemEnabled(IDM_FILE_OPEN_AIRG_OF_ABSOLUTION_LEVEL, hasAbsolutionLevel && !airg.state.busy());
    const bool crmdBusy = crmd.state.busy();
    const bool projectBusy = Project::getInstance().isBusy();
    setMenuItemEnabled(IDM_FILE_NEW_PROJECT, !crmd.state.loading && !crmd.state.building && !projectBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_PROJECT, !crmdBusy && !projectBusy);
    setMenuItemEnabled(IDM_FILE_SAVE_PROJECT, !projectBusy);
    setMenuItemEnabled(IDM_FILE_SAVE_PROJECT_AS, !projectBusy);
    setMenuItemEnabled(IDM_FILE_EXPORT_PROJECT, !crmdBusy && !projectBusy);
    setMenuItemEnabled(IDM_FILE_EXPORT_BRICK, BrickExport::getInstance().canExport() && !crmdBusy && !projectBusy);
    setMenuItemEnabled(IDM_FILE_EXPORT_HITMAN_MOD,
        BrickModExport::getInstance().canExport(Scene::GAME_HM3) && !crmdBusy && !projectBusy);
    setMenuItemEnabled(IDM_FILE_EXPORT_HITMAN_MOD_RESOURCES,
        BrickModExport::getInstance().canExportResources(Scene::GAME_HM3) && !crmdBusy && !projectBusy);
    setMenuItemEnabled(IDM_FILE_NEW_CRMD, !crmdBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_CRMD, !crmdBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_CRMD_FROM_RPKG, Rpkg::canExtract() && !crmdBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_GFXF, gfxf.canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_GFX, gfxf.canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_SCDA, Scda::getInstance().canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_SCDA_FROM_RPKG, Rpkg::canExtract() && Scda::getInstance().canLoad());
    setMenuItemEnabled(IDM_FILE_OPEN_GFXF_FROM_RPKG, Rpkg::canExtract() && gfxf.canLoad() && hasGfxfResources);
    setMenuItemEnabled(IDM_FILE_SAVE_SCENE, isSceneLoaded);
    setMenuItemEnabled(IDM_FILE_SAVE_NAVP, isNavpLoaded);
    setMenuItemEnabled(IDM_FILE_SAVE_NAVP_FIRST_LIGHT, isNavpLoaded);
    setMenuItemEnabled(IDM_FILE_SAVE_NMSH, isNavpLoaded);
    setMenuItemEnabled(IDM_FILE_SAVE_AIRG, airg.canSave());
    setMenuItemEnabled(IDM_FILE_SAVE_CRMD, crmd.canSave());
    setMenuItemEnabled(IDM_FILE_SAVE_GFXF, gfxf.canSave());
    setMenuItemEnabled(IDM_FILE_SAVE_GFX, gfxf.canSave());
    setMenuItemEnabled(IDM_FILE_SAVE_GLB, isGlbLoaded);
    const Voxl& voxl = Voxl::getInstance();
    const bool voxlBusy = voxl.state.busy();
    bool hasVoxlResources = false;
    {
        std::lock_guard lock(Voxl::voxlHashIoiStringMapMutex);
        hasVoxlResources = !Voxl::voxlHashIoiStringMap.empty();
    }
    setMenuItemEnabled(IDM_FILE_NEW_VOXL, !voxlBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_VOXL, !voxlBusy);
    setMenuItemEnabled(IDM_FILE_OPEN_VOXL_FROM_RPKG, Rpkg::canExtract() && !voxlBusy && hasVoxlResources);
    setMenuItemEnabled(IDM_FILE_SAVE_VOXL, voxl.canSave());
    setMenuItemEnabled(IDM_BUILD_VOXLS, voxl.canBuild());
    setMenuItemEnabled(IDM_FILE_SAVE_BLEND, obj.canSaveBlend());

    setMenuItemEnabled(IDM_EDIT_NAVP_STAIRS, isAreaSelected);
    setMenuItemEnabled(IDM_EDIT_NAVP_PLANNER_EXCLUDED, isAreaSelected);
    setMenuItemEnabled(IDM_EDIT_AIRG_CONNECT_WAYPOINT, airg.canEnterConnectWaypointMode());
    setMenuItemEnabled(IDM_EDIT_AIRG_DISCONNECT_WAYPOINT, airg.canEnterConnectWaypointMode());

    setMenuItemEnabled(IDM_BUILD_NAVP, navp.canBuildNavp());
    setMenuItemEnabled(IDM_BUILD_AIRG, airg.canBuildAirg());
    setMenuItemEnabled(IDM_BUILD_ALL_CRMDS, crmd.canBuildAllCrmds());
    setMenuItemEnabled(IDM_BUILD_GLB_FROM_SCENE, obj.canBuildGlbFromScene());
    setMenuItemEnabled(IDM_BUILD_GLB_FROM_NAVP, obj.canBuildGlbFromNavp());
    setMenuItemEnabled(IDM_BUILD_BLEND_FROM_SCENE, obj.canBuildBlendFromScene());
    setMenuItemEnabled(IDM_BUILD_BLEND_AND_GLB_FROM_SCENE, obj.canBuildBlendAndGlbFromScene());
    setMenuItemEnabled(IDM_BUILD_GFX, gfxf.canBuildGfx());
    setMenuItemEnabled(IDM_BUILD_SCDAS, Scda::getInstance().canBuild());

    setMenuItemEnabled(IDM_EXTRACT_SCENE, sceneExtract.canExtractFromGame());
    setMenuItemEnabled(IDM_EXTRACT_SCENE_AND_BUILD_GLB, sceneExtract.canExtractFromGameAndBuildGlb());
    setMenuItemEnabled(IDM_EXTRACT_SCENE_AND_BUILD_ALL, sceneExtract.canExtractFromGameAndBuildAll());
    setMenuItemEnabled(IDM_EXTRACT_WHOLE_MISSION, sceneExtract.canExtractFromGame());

    bool isStairs = false;
    if (isAreaSelected) {
        isStairs = navp.stairsAreaSelected();
    }
    setMenuItemChecked(IDM_EDIT_NAVP_STAIRS, isStairs, "Stairs Area");
    setMenuItemChecked(
        IDM_EDIT_NAVP_PLANNER_EXCLUDED, isAreaSelected && navp.plannerExcludedAreaSelected(), "Planner Excluded Area");
    setMenuItemChecked(
        IDM_EDIT_AIRG_CONNECT_WAYPOINT, airg.connectWaypointModeEnabled, "Connect Waypoint Mode Enabled");
    setMenuItemChecked(
        IDM_EDIT_AIRG_DISCONNECT_WAYPOINT, airg.disconnectWaypointModeEnabled, "Disconnect Waypoint Mode Enabled");
    for (const int menuId : {IDM_FILE_NEW_SCENE, IDM_FILE_NEW_SCENE_MESH, IDM_FILE_NEW_NAVP, IDM_FILE_NEW_AIRG,
             IDM_FILE_NEW_GFXF, IDM_FILE_OPEN_SCENE, IDM_FILE_OPEN_NAVP}) {
        setMenuItemEnabled(menuId, true);
    }
    if (projectBusy) {
        for (const int menuId : {IDM_FILE_NEW_SCENE, IDM_FILE_NEW_SCENE_MESH, IDM_FILE_NEW_NAVP, IDM_FILE_NEW_AIRG,
                 IDM_FILE_NEW_CRMD, IDM_FILE_NEW_GFXF, IDM_FILE_OPEN_SCENE, IDM_FILE_OPEN_GLB, IDM_FILE_OPEN_NAVP,
                 IDM_FILE_OPEN_NAVP_FROM_RPKG, IDM_FILE_OPEN_NAVP_FROM_ABSOLUTION,
                 IDM_FILE_OPEN_NAVP_OF_ABSOLUTION_LEVEL, IDM_FILE_OPEN_AIRG_OF_ABSOLUTION_LEVEL, IDM_FILE_OPEN_AIRG,
                 IDM_FILE_OPEN_AIRG_FROM_RPKG, IDM_FILE_OPEN_AIRG_FROM_ABSOLUTION, IDM_FILE_OPEN_CRMD,
                 IDM_FILE_OPEN_CRMD_FROM_RPKG, IDM_FILE_OPEN_GFXF, IDM_FILE_OPEN_GFXF_FROM_RPKG, IDM_FILE_OPEN_GFX,
                 IDM_FILE_SAVE_SCENE, IDM_FILE_SAVE_GLB, IDM_FILE_SAVE_BLEND, IDM_FILE_SAVE_NAVP,
                 IDM_FILE_SAVE_NAVP_FIRST_LIGHT, IDM_FILE_SAVE_NMSH, IDM_FILE_SAVE_AIRG, IDM_FILE_SAVE_CRMD,
                 IDM_FILE_SAVE_GFXF, IDM_FILE_SAVE_GFX, IDM_EDIT_NAVP_STAIRS, IDM_EDIT_NAVP_PLANNER_EXCLUDED,
                 IDM_EDIT_AIRG_CONNECT_WAYPOINT, IDM_EDIT_AIRG_DISCONNECT_WAYPOINT, IDM_EXTRACT_SCENE,
                 IDM_EXTRACT_SCENE_AND_BUILD_GLB, IDM_EXTRACT_SCENE_AND_BUILD_ALL, IDM_EXTRACT_WHOLE_MISSION,
                 IDM_BUILD_GLB_FROM_SCENE, IDM_BUILD_GLB_FROM_NAVP, IDM_BUILD_BLEND_FROM_SCENE,
                 IDM_BUILD_BLEND_AND_GLB_FROM_SCENE, IDM_BUILD_NAVP, IDM_BUILD_GFX, IDM_BUILD_SCDAS, IDM_BUILD_AIRG,
                 IDM_BUILD_ALL_CRMDS, IDM_FILE_NEW_VOXL, IDM_FILE_OPEN_VOXL, IDM_FILE_OPEN_VOXL_FROM_RPKG,
                 IDM_FILE_SAVE_VOXL, IDM_BUILD_VOXLS, IDM_FILE_OPEN_SCDA, IDM_FILE_OPEN_SCDA_FROM_RPKG}) {
            setMenuItemEnabled(menuId, false);
        }
    }

    // A type's recent files can be opened when it can be opened at all; empty lists are greyed out.
    if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
        wxMenuBar* bar = frame->GetMenuBar();
        const RecentFiles& recentFiles = RecentFiles::getInstance();
        for (std::size_t kind = 0; kind < RecentFiles::kindCount; ++kind) {
            const auto recentKind = static_cast<RecentFiles::Kind>(kind);
            const wxMenuItem* openItem = bar->FindItem(RecentFiles::openCommandId(recentKind));
            setMenuItemEnabled(RecentFiles::submenuId(recentKind),
                !recentFiles.files(recentKind).empty() && openItem != nullptr && openItem->IsEnabled());
        }
        setMenuItemEnabled(IDM_FILE_OPEN_RECENT, !recentFiles.empty() && !projectBusy);
        setMenuItemEnabled(IDM_FILE_OPEN_RECENT_CLEAR, !recentFiles.empty());
    }
    Crmd::updateCrmdSettingsDialogList();
    Scda::updateSettingsDialogList();
}

void Menu::setMenuItemChecked(const int menuId, const bool isChecked, const char* itemName) {
    if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
        frame->GetMenuBar()->Check(menuId, isChecked);
    }
}

int Menu::handleMenuClicked(const int menuId) {
    Navp& navp = Navp::getInstance();
    SceneMesh& obj = SceneMesh::getInstance();
    Airg& airg = Airg::getInstance();
    SceneExtract& sceneExtract = SceneExtract::getInstance();
    if (RecentFiles::getInstance().handleMenuClicked(menuId)) {
        return 0;
    }
    switch (menuId) {
    case IDM_FILE_NEW_PROJECT:
        Project::getInstance().handleNewProjectClicked();
        Logger::log(NK_DEBUG, "File -> New Project clicked");
        break;
    case IDM_FILE_OPEN_PROJECT:
        Project::getInstance().handleOpenProjectClicked();
        Logger::log(NK_DEBUG, "File -> Open Project clicked");
        break;
    case IDM_FILE_SAVE_PROJECT:
        Project::getInstance().handleSaveProjectClicked();
        Logger::log(NK_DEBUG, "File -> Save Project clicked");
        break;
    case IDM_FILE_SAVE_PROJECT_AS:
        Project::getInstance().handleSaveProjectAsClicked();
        Logger::log(NK_DEBUG, "File -> Save Project As clicked");
        break;
    case IDM_FILE_EXPORT_PROJECT:
        Project::getInstance().handleExportProjectClicked();
        Logger::log(NK_DEBUG, "File -> Export Project clicked");
        break;
    case IDM_FILE_EXPORT_BRICK:
        BrickExport::getInstance().handleExportBrickClicked();
        Logger::log(NK_DEBUG, "File -> Export Scene as Glacier Brick clicked");
        break;
    case IDM_FILE_EXPORT_HITMAN_MOD:
        BrickModExport::getInstance().handleExportClicked(Scene::GAME_HM3);
        Logger::log(NK_DEBUG, "File -> Export Scene as HITMAN 3 Mod clicked");
        break;
    case IDM_FILE_EXPORT_HITMAN_MOD_RESOURCES:
        BrickModExport::getInstance().handleExportResourcesClicked(Scene::GAME_HM3);
        Logger::log(NK_DEBUG, "File -> Export HITMAN 3 Mod Resources for Scene clicked");
        break;
    case IDM_FILE_NEW_SCENE:
        Scene::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Scene clicked");
        break;
    case IDM_FILE_NEW_SCENE_MESH:
        SceneMesh::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Scene Mesh clicked");
        break;
    case IDM_FILE_NEW_NAVP:
        Navp::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Navmesh clicked");
        break;
    case IDM_FILE_NEW_AIRG:
        Airg::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Airg clicked");
        break;
    case IDM_FILE_NEW_CRMD:
        Crmd::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Crmd clicked");
        break;
    case IDM_FILE_NEW_VOXL:
        Voxl::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Voxl clicked");
        break;
    case IDM_FILE_OPEN_VOXL:
        Voxl::getInstance().handleOpenVoxlClicked();
        Logger::log(NK_DEBUG, "File -> Open Voxl clicked");
        break;
    case IDM_FILE_OPEN_VOXL_FROM_RPKG:
        Voxl::getInstance().showExtractVoxlDialog();
        Logger::log(NK_DEBUG, "File -> Open Voxl from Rpkg clicked");
        break;
    case IDM_FILE_SAVE_VOXL:
        Voxl::getInstance().handleSaveVoxlClicked();
        Logger::log(NK_DEBUG, "File -> Save Voxl clicked");
        break;
    case IDM_FILE_NEW_GFXF:
        Gfxf::getInstance().clear();
        updateMenuState();
        Logger::log(NK_DEBUG, "File -> New Gfxf clicked");
        break;
    case IDM_FILE_OPEN_SCENE:
        Scene::getInstance().handleOpenSceneClicked();
        Logger::log(NK_DEBUG, "File -> Open Scene clicked");
        break;
    case IDM_FILE_OPEN_GLB:
        SceneMesh::getInstance().handleOpenGlbClicked();
        Logger::log(NK_DEBUG, "File -> Open GLB clicked");
        break;
    case IDM_FILE_OPEN_NAVP:
        Navp::getInstance().handleOpenNavpClicked();
        Logger::log(NK_DEBUG, "File -> Open Navp clicked");
        break;
    case IDM_FILE_OPEN_NAVP_FROM_RPKG:
        Navp::getInstance().showExtractNavpDialog();
        Logger::log(NK_DEBUG, "File -> Open Navp from Rpkg clicked");
        break;
    case IDM_FILE_OPEN_NAVP_FROM_ABSOLUTION:
        Navp::getInstance().showOpenNavpFromAbsolutionDialog();
        Logger::log(NK_DEBUG, "File -> Open Navp from Absolution clicked");
        break;
    case IDM_FILE_OPEN_NAVP_OF_ABSOLUTION_LEVEL:
        Navp::getInstance().handleOpenNavpOfAbsolutionLevel(false);
        Logger::log(NK_DEBUG, "File -> Open Navp of the loaded Absolution level clicked");
        break;
    case IDM_FILE_OPEN_AIRG_OF_ABSOLUTION_LEVEL:
        Airg::getInstance().handleOpenAirgOfAbsolutionLevel(false);
        Logger::log(NK_DEBUG, "File -> Open Airg of the loaded Absolution level clicked");
        break;
    case IDM_FILE_OPEN_AIRG:
        Airg::getInstance().handleOpenAirgClicked();
        Logger::log(NK_DEBUG, "File -> Open Airg clicked");
        break;
    case IDM_FILE_OPEN_AIRG_FROM_RPKG:
        Airg::getInstance().showExtractAirgDialog();
        Logger::log(NK_DEBUG, "File -> Open Airg from Rpkg clicked");
        break;
    case IDM_FILE_OPEN_AIRG_FROM_ABSOLUTION:
        Airg::getInstance().showOpenAirgFromAbsolutionDialog();
        Logger::log(NK_DEBUG, "File -> Open Airg from Absolution clicked");
        break;
    case IDM_FILE_OPEN_CRMD:
        Crmd::getInstance().handleOpenCrmdClicked();
        Logger::log(NK_DEBUG, "File -> Open Crmd clicked");
        break;
    case IDM_FILE_OPEN_CRMD_FROM_RPKG:
        Crmd::getInstance().showExtractCrmdDialog();
        Logger::log(NK_DEBUG, "File -> Open Crmd from Rpkg clicked");
        break;
    case IDM_FILE_OPEN_GFXF:
        Gfxf::getInstance().handleOpenGfxfClicked();
        Logger::log(NK_DEBUG, "File -> Open Gfxf from File clicked");
        break;
    case IDM_FILE_OPEN_GFXF_FROM_RPKG:
        Gfxf::getInstance().showExtractGfxfDialog();
        Logger::log(NK_DEBUG, "File -> Open Gfxf from Rpkg clicked");
        break;
    case IDM_FILE_OPEN_GFX:
        Gfxf::getInstance().handleOpenGfxClicked();
        Logger::log(NK_DEBUG, "File -> Open Gfx clicked");
        break;
    case IDM_FILE_OPEN_SCDA:
        Scda::getInstance().handleOpenScdaClicked();
        Logger::log(NK_DEBUG, "File -> Open Scda clicked");
        break;
    case IDM_FILE_OPEN_SCDA_FROM_RPKG:
        Scda::getInstance().showExtractScdaDialog();
        Logger::log(NK_DEBUG, "File -> Open Scda from Rpkg clicked");
        break;
    case IDM_FILE_SAVE_SCENE:
        Scene::getInstance().handleSaveSceneClicked();
        Logger::log(NK_DEBUG, "File -> Save Scene clicked");
        break;
    case IDM_FILE_SAVE_GLB:
        SceneMesh::getInstance().handleSaveGlbClicked();
        Logger::log(NK_DEBUG, "File -> Save GLB clicked");
        break;
    case IDM_FILE_SAVE_BLEND:
        SceneMesh::getInstance().handleSaveBlendClicked();
        Logger::log(NK_DEBUG, "File -> Save Blend clicked");
        break;
    case IDM_FILE_SAVE_NAVP:
        Navp::getInstance().handleSaveNavpClicked();
        Logger::log(NK_DEBUG, "File -> Save Navp clicked");
        break;
    case IDM_FILE_SAVE_NAVP_FIRST_LIGHT:
        Navp::getInstance().handleSaveFirstLightNavpClicked();
        Logger::log(NK_DEBUG, "File -> Save Navp for First Light clicked");
        break;
    case IDM_FILE_SAVE_NMSH:
        Navp::getInstance().handleSaveNmshClicked();
        Logger::log(NK_DEBUG, "File -> Save Nmsh clicked");
        break;
    case IDM_FILE_SAVE_AIRG:
        Airg::getInstance().handleSaveAirgClicked();
        Logger::log(NK_DEBUG, "File -> Save Airg clicked");
        break;
    case IDM_FILE_SAVE_CRMD:
        Crmd::getInstance().handleSaveCrmdClicked();
        Logger::log(NK_DEBUG, "File -> Save Crmd clicked");
        break;
    case IDM_FILE_SAVE_GFXF:
        Gfxf::getInstance().handleSaveGfxfClicked();
        Logger::log(NK_DEBUG, "File -> Save Gfxf clicked");
        break;
    case IDM_FILE_SAVE_GFX:
        Gfxf::getInstance().handleSaveGfxClicked();
        Logger::log(NK_DEBUG, "File -> Save Gfx clicked");
        break;

    case IDM_FILE_EXIT:
        Logger::log(NK_DEBUG, "File -> Exit clicked");
        return InputHandler::QUIT;

    case IDM_EDIT_NAVP_STAIRS:
        Logger::log(NK_DEBUG, "Edit -> Navp Stairs clicked");
        navp.handleEditStairsClicked();
        break;

    case IDM_EDIT_NAVP_PLANNER_EXCLUDED:
        Logger::log(NK_DEBUG, "Edit -> Navp Planner Excluded clicked");
        navp.handleEditPlannerExcludedClicked();
        break;

    case IDM_EDIT_AIRG_CONNECT_WAYPOINT:
        Logger::log(NK_DEBUG, "Edit -> Airg Connect Waypoint clicked");
        airg.handleConnectWaypointClicked();
        break;

    case IDM_EDIT_AIRG_DISCONNECT_WAYPOINT:
        Logger::log(NK_DEBUG, "Edit -> Airg Disconnect Waypoint clicked");
        airg.handleDisconnectWaypointClicked();
        break;

    case IDM_VIEW_SCENE_SHOW_BBOX:
        handleCheckboxMenuItem(IDM_VIEW_SCENE_SHOW_BBOX, Scene::getInstance().showBBox, "Show Bounding Box");
        break;

    case IDM_VIEW_SCENE_SHOW_AXES:
        handleCheckboxMenuItem(IDM_VIEW_SCENE_SHOW_AXES, Scene::getInstance().showAxes, "Show Axes");
        break;

    case IDM_VIEW_ORTHOGRAPHIC_TOP_VIEW: {
        Renderer& renderer = Renderer::getInstance();
        renderer.toggleOrthographicTopView();
        if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
            frame->GetMenuBar()->Check(IDM_VIEW_ORTHOGRAPHIC_TOP_VIEW, renderer.orthographicTopView);
        }
        Logger::log(NK_INFO, "Orthographic Top View %s", renderer.orthographicTopView ? "ON" : "OFF");
        break;
    }

    case IDM_VIEW_CAST_SHADOWS: {
        Renderer& renderer = Renderer::getInstance();
        handleCheckboxMenuItem(IDM_VIEW_CAST_SHADOWS, renderer.castShadows, "Cast Shadows");
        renderer.setCastShadows(renderer.castShadows);
        break;
    }

    case IDM_VIEW_MATERIAL_PREVIEW:
    case IDM_VIEW_RENDERED: {
        const bool rendered = menuId == IDM_VIEW_RENDERED;
        Renderer::getInstance().setViewMode(
            rendered ? Renderer::ViewMode::RENDERED : Renderer::ViewMode::MATERIAL_PREVIEW);
        if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
            frame->GetMenuBar()->Check(menuId, true);
        }
        Logger::log(NK_INFO, "View: %s", rendered ? "Rendered" : "Material Preview");
        break;
    }

    case IDM_VIEW_NAVP_SHOW_NAVP:
        handleCheckboxMenuItem(IDM_VIEW_NAVP_SHOW_NAVP, Navp::getInstance().showNavp, "Show Navmesh");
        break;
    case IDM_VIEW_NAVP_SHOW_INDICES:
        handleCheckboxMenuItem(IDM_VIEW_NAVP_SHOW_INDICES, Navp::getInstance().showNavpIndices, "Show Navp Indices");
        break;
    case IDM_VIEW_NAVP_SHOW_KD_TREE:
        handleCheckboxMenuItem(IDM_VIEW_NAVP_SHOW_KD_TREE, Navp::getInstance().showKdTree, "Show KD Tree");
        break;
    case IDM_VIEW_NAVP_SHOW_PF_EXCLUDE_BOXES:
        handleCheckboxMenuItem(
            IDM_VIEW_NAVP_SHOW_PF_EXCLUDE_BOXES, Navp::getInstance().showPfExclusionBoxes, "Show Exclusion Boxes");
        break;
    case IDM_VIEW_NAVP_SHOW_PF_BRIDGE_BOXES:
        handleCheckboxMenuItem(IDM_VIEW_NAVP_SHOW_PF_BRIDGE_BOXES, Navp::getInstance().showPfBridgeBoxes,
            "Show Planner Excluded Bridge Boxes");
        break;
    case IDM_VIEW_NAVP_SHOW_PF_SEED_POINTS:
        handleCheckboxMenuItem(
            IDM_VIEW_NAVP_SHOW_PF_SEED_POINTS, Navp::getInstance().showPfSeedPoints, "Show Seed Points");
        break;
    case IDM_VIEW_NAVP_Z_RENDER_OFFSET:
        handleCheckboxMenuItem(IDM_VIEW_NAVP_Z_RENDER_OFFSET, Navp::getInstance().doZRenderOffset, "Z Render Offset");
        Navp::navMeshDirty = true;
        Navp::hitTestDirty = true;
        break;
    case IDM_VIEW_NAVP_SHOW_RECAST_DEBUG_INFO:
        handleCheckboxMenuItem(
            IDM_VIEW_NAVP_SHOW_RECAST_DEBUG_INFO, Navp::getInstance().showRecastDebugInfo, "Show Recast Debug Info");
        break;
    case IDM_VIEW_GLB_SHOW_GLB:
        handleCheckboxMenuItem(IDM_VIEW_GLB_SHOW_GLB, SceneMesh::getInstance().showGlb, "Show GLB");
        break;
    case IDM_VIEW_SCENE_DRAW_MESH:
    case IDM_VIEW_SCENE_DRAW_ALOCS:
    case IDM_VIEW_SCENE_DRAW_PRIMS: {
        SceneMesh::getInstance().setView(menuId == IDM_VIEW_SCENE_DRAW_MESH ? SceneView::Mesh
                : menuId == IDM_VIEW_SCENE_DRAW_ALOCS                       ? SceneView::Alocs
                                                                            : SceneView::Prims);
        if (wxFrame* frame = getMainFrame(); frame && frame->GetMenuBar()) {
            frame->GetMenuBar()->Check(menuId, true);
        }
        Logger::log(NK_INFO, "Drawing %s.",
            menuId == IDM_VIEW_SCENE_DRAW_MESH        ? "the scene mesh"
                : menuId == IDM_VIEW_SCENE_DRAW_ALOCS ? "the scene's ALOCs"
                                                      : "the scene's PRIMs");
        break;
    }
    case IDM_VIEW_CRMD_SHOW_CRMD:
        handleCheckboxMenuItem(IDM_VIEW_CRMD_SHOW_CRMD, Crmd::getInstance().showCrmd, "Show Crmd");
        break;
    case IDM_VIEW_VOXL_SHOW_VOXL:
        handleCheckboxMenuItem(IDM_VIEW_VOXL_SHOW_VOXL, Voxl::getInstance().showVoxl, "Show Voxl");
        break;
    case IDM_VIEW_VOXL_SHOW_LINKS:
        handleCheckboxMenuItem(
            IDM_VIEW_VOXL_SHOW_LINKS, Voxl::getInstance().showVoxlLinks, "Show Voxl Neighbour Links");
        break;
    case IDM_VIEW_SCDA_SHOW_SCDA:
        handleCheckboxMenuItem(IDM_VIEW_SCDA_SHOW_SCDA, Scda::getInstance().showScda, "Show Scda");
        break;
    case IDM_VIEW_GFXF_SHOW_GFXF:
        handleCheckboxMenuItem(IDM_VIEW_GFXF_SHOW_GFXF, Gfxf::getInstance().showGfxf, "Show Gfxf");
        break;
    case IDM_VIEW_AIRG_SHOW_AIRG:
        handleCheckboxMenuItem(IDM_VIEW_AIRG_SHOW_AIRG, Airg::getInstance().showAirg, "Show Airg");
        break;
    case IDM_VIEW_AIRG_SHOW_INDICES:
        handleCheckboxMenuItem(IDM_VIEW_AIRG_SHOW_INDICES, Airg::getInstance().showAirgIndices, "Show Airg Indices");
        break;
    case IDM_VIEW_AIRG_SHOW_GRID:
        handleCheckboxMenuItem(IDM_VIEW_AIRG_SHOW_GRID, Grid::getInstance().showGrid, "Show Grid");
        break;
    case IDM_VIEW_AIRG_SHOW_RECAST_DEBUG_INFO:
        handleCheckboxMenuItem(
            IDM_VIEW_AIRG_SHOW_RECAST_DEBUG_INFO, Airg::getInstance().showRecastDebugInfo, "Show Recast Debug Info");
        break;
    case IDM_VIEW_LOG_SHOW_LOG:
        handleCheckboxMenuItem(IDM_VIEW_LOG_SHOW_LOG, Gui::getInstance().showLog, "Show Log");
        break;
    case IDM_VIEW_AIRG_CELL_COLOR_OFF:
    case IDM_VIEW_AIRG_CELL_COLOR_BITMAP:
    case IDM_VIEW_AIRG_CELL_COLOR_VISION_DATA:
    case IDM_VIEW_AIRG_CELL_COLOR_LAYER:
    case IDM_VIEW_AIRG_CELL_COLOR_DEAD_END:
        handleCellColorDataRadioMenuItem(menuId);
        break;

    case IDM_BUILD_GLB_FROM_NAVP:
        obj.handleBuildGlbFromNavpClicked();
        break;
    case IDM_BUILD_BLEND_FROM_SCENE:
        obj.handleBuildBlendFromSceneClicked();
        break;
    case IDM_BUILD_BLEND_AND_GLB_FROM_SCENE:
        obj.handleBuildBlendAndGlbFromSceneClicked();
        break;
    case IDM_BUILD_GFX:
        Gfxf::getInstance().startGfxBuild();
        break;
    case IDM_BUILD_SCDAS:
        Scda::getInstance().handleBuildClicked();
        break;
    case IDM_BUILD_VOXLS:
        Voxl::getInstance().handleBuildClicked();
        break;
    case IDM_BUILD_GLB_FROM_SCENE:
        obj.handleBuildGlbFromSceneClicked();
        break;
    case IDM_BUILD_NAVP:
        navp.handleBuildNavpClicked();
        break;
    case IDM_BUILD_AIRG:
        airg.handleBuildAirgClicked();
        break;
    case IDM_BUILD_ALL_CRMDS:
        Crmd::getInstance().handleBuildAllCrmdsClicked();
        break;

    case IDM_TOOLS_OPEN_BULK_GENERATION_TOOL:
        Logger::log(NK_DEBUG, "Tools -> Open Bulk Generation Tool clicked");
        openSiblingApplication("NavKitBulkGenerationTool.exe", getMainFrame());
        break;

    case IDM_EXTRACT_SCENE:
        sceneExtract.handleExtractFromGameClicked();
        break;
    case IDM_EXTRACT_SCENE_AND_BUILD_GLB:
        sceneExtract.handleExtractFromGameAndBuildGlbClicked();
        break;
    case IDM_EXTRACT_SCENE_AND_BUILD_ALL:
        sceneExtract.handleExtractFromGameAndBuildAllClicked();
        break;
    case IDM_EXTRACT_WHOLE_MISSION:
        sceneExtract.handleExtractWholeMissionClicked();
        break;

    case IDM_HELP_ABOUT: {
        const std::string currentVersionStr = std::string(NavKit_VERSION_MAJOR) + "." +
            std::string(NavKit_VERSION_MINOR) + "." + std::string(NavKit_VERSION_PATCH);
        wxMessageBox("NavKit version " + currentVersionStr, "About", wxOK | wxICON_INFORMATION, getMainFrame());
        break;
    }
    case IDM_HELP_CONTENTS:
        showHelpContents();
        break;

    case IDM_SETTINGS_NAVKIT:
        NavKitSettings::getInstance().showNavKitSettingsDialog();
        Logger::log(NK_DEBUG, "Settings -> NavKit Settings clicked");
        break;
    case IDM_SETTINGS_SCENE:
        Scene::getInstance().showSceneDialog();
        Logger::log(NK_DEBUG, "Settings -> Scene Settings clicked");
        break;
    case IDM_SETTINGS_AIRG:
        Airg::getInstance().showAirgDialog();
        Logger::log(NK_DEBUG, "Settings -> Airg Settings clicked");
        break;
    case IDM_SETTINGS_RECAST:
        RecastAdapter::getInstance().showRecastDialog();
        Logger::log(NK_DEBUG, "Settings -> Recast Settings clicked");
        break;
    case IDM_SETTINGS_SCENE_MESH:
        SceneMesh::getInstance().showSceneMeshDialog();
        Logger::log(NK_DEBUG, "Settings -> Scene Mesh Settings clicked");
        break;
    case IDM_SETTINGS_GFXF:
        Gfxf::getInstance().showGfxfSettingsDialog();
        Logger::log(NK_DEBUG, "Settings -> GFXF Settings clicked");
        break;
    case IDM_SETTINGS_CRMD:
        Crmd::getInstance().showCrmdSettingsDialog();
        Logger::log(NK_DEBUG, "Settings -> Crmd Settings clicked");
        break;
    case IDM_SETTINGS_SCDA:
        Scda::getInstance().showSettingsDialog();
        Logger::log(NK_DEBUG, "Settings -> Scda Settings clicked");
        break;

    default:
        break;
    }
    return 0;
}
