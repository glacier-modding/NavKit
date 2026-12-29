#include "../include/NavKit/module/CampaignPictures.h"
#include "../include/NavKit/module/BrickExport.h"
#include "../include/NavKit/module/Scda.h"
#include "../include/NavKit/util/ScatterData.h"
#include "../include/NavKit/util/GlacierActs.h"
#include "../include/NavKit/util/GlacierBrick.h"
#include "../include/NavKit/util/GlacierLighting.h"
#include "../include/NavKit/util/GlacierCampaign.h"
#include "../include/NavKit/util/OutfitBricks.h"
#include "../include/NavKit/util/GlacierMaterial.h"
#include "../include/NavKit/util/GlacierTexture.h"
#include "../include/NavKit/util/HitmanResources.h"
#include "../include/NavKit/util/SceneLighting.h"
#include "../include/NavKit/util/ShadowViews.h"
#include "../include/NavKit/util/TerrainData.h"
#include "../include/NavKit/util/Threading.h"
#include "../include/NavKit/UiIds.h"
#include "../include/NavKit/adapter/RecastAdapter.h"
#include "../include/NavKit/model/Json.h"
#include "../include/NavKit/model/Nmsh.h"
#include "../include/NavKit/util/NavMeshTriangles.h"
#include "../include/NavWeakness/NavWeakness.h"
#include "../include/NavKit/model/GlbMesh.h"
#include "../include/NavKit/util/AbsolutionCollision.h"
#include "../include/NavKit/util/AbsolutionLevel.h"
#include "../include/NavKit/util/AbsolutionPrim.h"
#include "../include/NavKit/util/AbsolutionResources.h"
#include "../include/NavKit/util/AbsolutionTexture.h"
#include "../include/NavKit/model/ReasoningGrid.h"
#include "../include/NavKit/model/VisionData.h"
#include "../include/NavKit/model/VoxelSpace.h"
#include "../include/NavKit/module/Voxl.h"
#include "../include/NavKit/module/Airg.h"
#include "../include/NavKit/module/Crmd.h"
#include "../include/NavKit/module/GameConnection.h"
#include "../include/NavKit/module/Grid.h"
#include "../include/NavKit/module/Gfxf.h"
#include "../include/NavKit/module/Menu.h"
#include "../include/NavKit/module/NavKitSettings.h"
#include "../include/NavKit/module/Navp.h"
#include "../include/NavKit/module/Project.h"
#include "../include/NavKit/module/RecentFiles.h"
#include "../include/NavKit/module/ProjectSettings.h"
#include "../include/NavKit/module/Rpkg.h"
#include <navkit-rpkg-lib.h>
#include "../include/NavKit/module/Renderer.h"
#include "../include/NavKit/module/AbsolutionMission.h"
#include "../include/NavKit/module/BrickModExport.h"
#include "../include/NavKit/util/AbsolutionMaterials.h"
#include "../include/NavKit/module/Scene.h"
#include "../include/NavKit/module/SceneMesh.h"
#include "../include/NavKit/render/Mesh.h"
#include "../include/NavKit/render/Model.h"
#include "../include/NavKit/util/UpdateChecker.h"
#include "../include/NavKit/util/BridgeJoiner.h"
#include "../include/NavKit/util/CrowdMapBuilder.h"
#include "../include/NavKit/util/FileUtil.h"
#include "../include/NavKit/util/GridGenerator.h"
#include "../include/NavKit/util/Math.h"
#include "../include/NavKit/util/Pathfinding.h"
#include "../include/NavKit/model/InputGeometry.h"
#include <Recast.h>
#include "../include/ResourceLib_HM3/Generated/HM3/ZHMGen.h"
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <GL/glew.h>
#include <assimp/Exporter.hpp>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/mesh.h>
#include <assimp/postprocess.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdio>
#include <wx/app.h>
#include <wx/init.h>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <regex>
#include <set>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace {
    void check(const bool condition, const std::string_view message) {
        if (!condition) {
            throw std::runtime_error(std::string(message));
        }
    }

    void checkNear(const float actual, const float expected, const float epsilon = 0.0001f) {
        check(std::abs(actual - expected) <= epsilon, "floating-point values differ");
    }

    template <typename T, typename Read> T readJsonObject(const std::string& json, Read&& read) {
        const simdjson::padded_string input(json);
        simdjson::ondemand::parser parser;
        auto document = parser.iterate(input);
        T value;
        read(value, document.get_object().value());
        return value;
    }

    void testRecentFiles() {
        using Files = std::vector<std::string>;
        check(RecentFiles::withFirst({}, "C:\\a.navp") == Files{"C:\\a.navp"}, "a first file is listed");
        check(RecentFiles::withFirst({"C:\\a.navp", "C:\\b.navp"}, "C:\\b.navp") == Files{"C:\\b.navp", "C:\\a.navp"},
            "a file opened again moves to the top");
#ifdef _WIN32
        check(RecentFiles::withFirst({"C:\\Maps\\a.navp"}, "c:/maps/A.navp") == Files{"c:/maps/A.navp"},
            "a file is listed once whatever case its path is in");
#endif
        Files many;
        for (int file = 0; file < 12; ++file) {
            many = RecentFiles::withFirst(many, "C:\\" + std::to_string(file) + ".navp");
        }
        check(many.size() == RecentFiles::maximumFiles && many.front() == "C:\\11.navp" && many.back() == "C:\\3.navp",
            "only the newest nine files are kept");

        check(RecentFiles::menuLabel(0, "C:\\a.navp") == "&1 C:\\a.navp", "the first file is numbered 1");
        check(RecentFiles::menuLabel(8, "C:\\Fish & Chips\\a.navp") == "&9 C:\\Fish && Chips\\a.navp",
            "an ampersand in a path is doubled so that it shows");
        const std::string longPath =
            "C:\\Users\\someone\\AppData\\Local\\Glacier Modding\\NavKit\\output\\missions\\paris\\scene.navp";
#ifdef _WIN32
        check(RecentFiles::menuLabel(1, longPath) == "&2 C:\\...\\paris\\scene.navp",
            "a long path is shortened in the middle: " + RecentFiles::menuLabel(1, longPath));
#endif

        std::set<int> ids;
        for (std::size_t kind = 0; kind < RecentFiles::kindCount; ++kind) {
            const auto recentKind = static_cast<RecentFiles::Kind>(kind);
            check(ids.insert(RecentFiles::submenuId(recentKind)).second, "two types share a submenu id");
            for (std::size_t file = 0; file < RecentFiles::maximumFiles; ++file) {
                check(ids.insert(RecentFiles::fileId(recentKind, file)).second, "two recent files share an id");
            }
        }

        // The File menu's commands are in its submenus, and Open Recent has a submenu for each type of file.
        // GTK aborts when menus are made before an app has initialized it. wxInitializer deletes the app.
        wxApp::SetInstance(new wxApp);
        const wxInitializer wx;
        check(wx.IsOk(), "wxWidgets didn't start");
        const std::unique_ptr<wxMenuBar> bar(Menu::createMenuBar());
        for (const int command : {IDM_FILE_NEW_SCENE, IDM_FILE_OPEN_SCENE, IDM_FILE_SAVE_SCENE, IDM_FILE_EXPORT_BRICK,
                 IDM_VIEW_NAVP_SHOW_KD_TREE, IDM_VIEW_AIRG_CELL_COLOR_LAYER, IDM_VIEW_CAST_SHADOWS}) {
            check(bar->FindItem(command) != nullptr, "a menu command is missing");
        }
        const wxMenuItem* openRecent = bar->FindItem(IDM_FILE_OPEN_RECENT);
        check(openRecent != nullptr && openRecent->GetSubMenu() != nullptr, "File has no Open Recent submenu");
        for (std::size_t kind = 0; kind < RecentFiles::kindCount; ++kind) {
            const wxMenuItem* submenu = bar->FindItem(RecentFiles::submenuId(static_cast<RecentFiles::Kind>(kind)));
            check(submenu != nullptr && submenu->GetSubMenu() != nullptr, "Open Recent lacks a type's submenu");
            check(bar->FindItem(RecentFiles::openCommandId(static_cast<RecentFiles::Kind>(kind))) != nullptr,
                "a type's Open command is missing");
        }
        check(bar->FindItem(IDM_FILE_OPEN_RECENT_CLEAR) != nullptr, "Open Recent has no Clear Recently Opened");
    }

    void testMathFunctions() {
        const float4 a{1.0f, 2.0f, 3.0f, 4.0f};
        const float4 b{4.0f, 6.0f, 3.0f, 0.0f};
        checkNear(Math::distanceSquared(a, b), 25.0f);
        checkNear(Math::distanceSquared(a), 14.0f);
        checkNear(Math::dotProduct(a, b), 25.0f);

        const float4 crossed = Math::crossProduct(a, b);
        checkNear(crossed.x, -12.0f);
        checkNear(crossed.y, 9.0f);
        checkNear(crossed.z, -2.0f);
        checkNear(crossed.w, 0.0f);

        const Vec3 normalized = Math::normalize(Vec3{0.0f, 3.0f, 4.0f});
        checkNear(normalized.X, 0.0f);
        checkNear(normalized.Y, 0.6f);
        checkNear(normalized.Z, 0.8f);
        const Vec3 zeroNormalized = Math::normalize(Vec3{});
        checkNear(zeroNormalized.GetMagnitude(), 0.0f);

        const Math::Plane plane = Math::buildPlane({0.0f, 2.0f, 0.0f}, {1.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 1.0f});
        checkNear(plane.mNormal.X, 0.0f);
        checkNear(plane.mNormal.Y, -1.0f);
        checkNear(plane.mNormal.Z, 0.0f);
        checkNear(plane.mD, 2.0f);

        constexpr float halfRootTwo = 0.70710678118f;
        const Vec3 rotated = Math::rotatePoint({1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, halfRootTwo, halfRootTwo});
        checkNear(rotated.X, 0.0f);
        checkNear(rotated.Y, 1.0f);
        checkNear(rotated.Z, 0.0f);
    }

    void testMathRayAabbIntersection() {
        const float4 minimum{-1.0f, -1.0f, -1.0f, 0.0f};
        const float4 maximum{1.0f, 1.0f, 1.0f, 0.0f};
        const float4 start{-2.0f, 0.0f, 0.0f, 0.0f};
        const float4 direction{1.0f, 0.0f, 0.0f, 0.0f};
        float4 hit{};
        check(Math::rayAabbIntersect(&hit, &minimum, &maximum, &start, &direction), "ray should hit AABB");
        checkNear(hit.x, -1.0f);
        checkNear(hit.y, 0.0f);

        const float4 inside{0.0f, 0.5f, 0.0f, 0.0f};
        check(Math::rayAabbIntersect(&hit, &minimum, &maximum, &inside, &direction),
            "ray beginning in the AABB should hit");
        checkNear(hit.x, inside.x);
        checkNear(hit.y, inside.y);

        const float4 parallelOutside{-2.0f, 2.0f, 0.0f, 0.0f};
        check(!Math::rayAabbIntersect(&hit, &minimum, &maximum, &parallelOutside, &direction),
            "parallel ray outside AABB should miss");
        const float4 invalidMaximum{-2.0f, 1.0f, 1.0f, 0.0f};
        check(!Math::rayAabbIntersect(&hit, &minimum, &invalidMaximum, &start, &direction),
            "invalid AABB should be rejected");
    }

    void testPathfindingHelpers() {
        const float4 start{0.0f, 0.0f, 0.0f, 0.0f};
        const float4 end{2.0f, 0.0f, 0.0f, 0.0f};
        float4 result{};
        const float4 before{-1.0f, 1.0f, 0.0f, 0.0f};
        Pathfinding::ClosestPointOnSegment(&result, &start, &end, &before);
        checkNear(result.x, 0.0f);
        checkNear(result.y, 0.0f);

        const float4 beyond{4.0f, 1.0f, 0.0f, 0.0f};
        Pathfinding::ClosestPointOnSegment(&result, &start, &end, &beyond);
        checkNear(result.x, 2.0f);

        constexpr std::array<std::tuple<int, int, int>, 8> neighbors = {
            {{4, 0, 1}, {4, 1, 2}, {4, 2, 5}, {4, 3, 8}, {4, 4, 7}, {4, 5, 6}, {4, 6, 3}, {4, 7, 0}}};
        for (const auto& [cell, direction, expected] : neighbors) {
            check(Pathfinding::GetNeighborCellIndex(cell, direction, 3) == expected,
                "grid-neighbor mapping returned an unexpected index");
        }
        check(Pathfinding::GetNeighborCellIndex(0, 0, 3) == -1, "north-west neighbor should be out of bounds");
        check(Pathfinding::GetNeighborCellIndex(8, 4, 3) == 11, "neighbor mapping should preserve the next row index");
        check(Pathfinding::GetNeighborCellIndex(2, 2, 3) == -1, "east neighbor should be out of bounds");

        const Vec3 p0{0.0f, 0.0f, 1.0f};
        const Vec3 p1{2.0f, 2.0f, 3.0f};
        const Vec3 p2{0.0f, 2.0f, 10.0f};
        const Vec3 p3{2.0f, 0.0f, 20.0f};
        Vec3 intersection{};
        check(Pathfinding::LineLineIntersect2D_G2(&p0, &p1, &p2, &p3, &intersection) == 1,
            "crossing finite segments should intersect");
        checkNear(intersection.X, 1.0f);
        checkNear(intersection.Y, 1.0f);
        checkNear(intersection.Z, 2.0f);

        const Vec3 p4{3.0f, 0.0f, 0.0f};
        const Vec3 p5{4.0f, 1.0f, 0.0f};
        check(Pathfinding::LineLineIntersect2D_G2(&p0, &p1, &p4, &p5, &intersection) == 0,
            "disjoint segments should not intersect");
    }

    void testJsonSerializationAndParsing() {
        Json::Entity expected;
        expected.id = "entity-17";
        expected.name = "stair";
        expected.position = {1.25f, -2.5f, 3.75f};
        expected.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        expected.scale = {"SVector3", {2.0f, 3.0f, 4.0f}};

        std::ostringstream output;
        expected.writeJson(output);
        const simdjson::padded_string input(output.str());
        simdjson::ondemand::parser parser;
        auto document = parser.iterate(input);
        Json::Entity actual;
        actual.readJson(document.get_object().value());

        check(actual.id == expected.id, "JSON Entity id did not round trip");
        check(actual.name == expected.name, "JSON Entity name did not round trip");
        checkNear(actual.position.x, expected.position.x);
        checkNear(actual.position.y, expected.position.y);
        checkNear(actual.position.z, expected.position.z);
        checkNear(actual.rotation.w, expected.rotation.w);
        check(actual.scale.type == "SVector3", "JSON Entity scale type did not round trip");
        checkNear(actual.scale.data.z, 4.0f);

        check(Json::toString(true) == "true", "JSON boolean formatting is incorrect");
        check(Json::toString(std::string_view("json")) == "json", "JSON string formatting is incorrect");
        check(Json::toString(int64_t{42}) == "42", "JSON integer formatting is incorrect");
    }

    void testJsonMeshWaterFlag() {
        Json::Mesh water;
        water.alocHash = "aloc";
        water.primHash = "prim";
        water.isWater = true;
        water.entity.id = "water-id";
        water.entity.scale = {"SVector3", {1.0f, 1.0f, 1.0f}};
        std::ostringstream waterJson;
        water.writeJson(waterJson);
        const auto readMesh = [](Json::Mesh& value, simdjson::ondemand::object object) { value.readJson(object); };
        const Json::Mesh parsedWater = readJsonObject<Json::Mesh>(waterJson.str(), readMesh);
        check(parsedWater.isWater && parsedWater.primHash == "prim", "mesh water flag did not round trip");

        // Editor SDK mods older than the water flag send no "isWater" field.
        const Json::Mesh legacy = readJsonObject<Json::Mesh>(
            R"({"alocHash":"aloc","primHash":"prim","roomName":"","roomFolderName":"","entity":{"id":"1",)"
            R"("name":"","position":{"x":0,"y":0,"z":0},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":1,"y":1,"z":1}}}})",
            readMesh);
        check(!legacy.isWater && legacy.entity.id == "1", "a mesh without the water flag should not be water");
        check(legacy.factory.empty() && legacy.blueprint.empty(), "a mesh without a template should have none");

        // NavKitSDKMod v1.3.0 sends no name for an entity that its defining template does not name, as in First Light.
        const Json::Mesh unnamed = readJsonObject<Json::Mesh>(
            R"({"alocHash":"aloc","primHash":"prim","roomName":"","roomFolderName":"","isWater":false,"entity":{)"
            R"("id":"2","position":{"x":1,"y":2,"z":3},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":1,"y":1,"z":1}}}})",
            readMesh);
        check(unnamed.entity.id == "2" && unnamed.entity.name.empty() && unnamed.entity.position.z == 3.0f,
            "a mesh whose entity has no name should still be read");

        // NavKitSDKMod v1.4.0 and later send the template that the mesh's entity is made from.
        Json::Mesh templated = water;
        templated.factory = "00226B0FA7D80037";
        templated.blueprint = "002E141E1B1C6EFE";
        std::ostringstream templatedJson;
        templated.writeJson(templatedJson);
        const Json::Mesh parsedTemplated = readJsonObject<Json::Mesh>(templatedJson.str(), readMesh);
        check(parsedTemplated.factory == templated.factory && parsedTemplated.blueprint == templated.blueprint,
            "the mesh's template did not round trip");
    }

    // The game's matrix of a QuickEntity rotation, as the ZHMModSDK Editor (adapted from QuickEntity) builds it.
    glm::mat3 qnRotationMatrix(const float xDegrees, const float yDegrees, const float zDegrees) {
        const float toRadians = std::numbers::pi_v<float> / 180.0f;
        const float x = xDegrees * toRadians;
        const float y = yDegrees * toRadians;
        const float z = zDegrees * toRadians;
        const float c1 = std::cos(x / 2), c2 = std::cos(y / 2), c3 = std::cos(z / 2);
        const float s1 = std::sin(x / 2), s2 = std::sin(y / 2), s3 = std::sin(z / 2);
        const float qx = s1 * c2 * c3 + c1 * s2 * s3;
        const float qy = c1 * s2 * c3 - s1 * c2 * s3;
        const float qz = c1 * c2 * s3 + s1 * s2 * c3;
        const float qw = c1 * c2 * c3 - s1 * s2 * s3;
        const float xx = qx * 2 * qx, xy = qx * 2 * qy, xz = qx * 2 * qz, yy = qy * 2 * qy, yz = qy * 2 * qz;
        const float zz = qz * 2 * qz, wx = qw * 2 * qx, wy = qw * 2 * qy, wz = qw * 2 * qz;
        // The columns are the game's X, Y and Z axes.
        return glm::mat3(glm::vec3(1 - (yy + zz), xy - wz, xz + wy), glm::vec3(xy + wz, 1 - (xx + zz), yz - wx),
            glm::vec3(xz - wy, yz + wx, 1 - (xx + yy)));
    }

    std::string quote(const std::string& text) {
        return '"' + text + '"';
    }

    void testGlacierBrickRotations() {
        for (const glm::vec3 rotation : {glm::vec3(0, 0, 0), glm::vec3(0, 0, 90), glm::vec3(10, 20, 30),
                 glm::vec3(-45, 15, 170), glm::vec3(90, -30, 0)}) {
            const std::array<float, 3> converted =
                GlacierBrick::qnRotation(qnRotationMatrix(rotation.x, rotation.y, rotation.z));
            checkNear(converted[0], rotation.x, 0.01f);
            checkNear(converted[1], rotation.y, 0.01f);
            checkNear(converted[2], rotation.z, 0.01f);
        }
        // A scene quaternion of 90 degrees about Z turns the X axis into the Y axis.
        const glm::mat3 turned = GlacierBrick::rotationMatrix({0.0f, 0.0f, std::sqrt(0.5f), std::sqrt(0.5f)});
        checkNear(turned[0].y, 1.0f);
        const glm::mat3 identity = GlacierBrick::rotationMatrix({0.0f, 0.0f, 0.0f, 0.0f});
        check(identity == glm::mat3(1.0f), "a zero quaternion should be no rotation");
        check(GlacierBrick::fileName("The Farewell!") == "the_farewell", "brick file names should be slugs");
        check(GlacierBrick::fileName("***") == "navkit", "an empty brick file name should fall back");
        check(GlacierBrick::resourcePath("Farewell", "Farewell", "navp") ==
                "[assembly:/_pro/scenes/navkit/farewell/farewell.navp].pc_navp",
            "brick resource paths are wrong");
    }

    void testGlacierBrickBuild() {
        GlacierBrick::Scene scene;
        Json::Room room{"00000000000000a1", "Lobby", {10.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, std::sqrt(0.5f), std::sqrt(0.5f)}, {"SVector3", {-5.0f, -5.0f, -1.0f}},
            {"SVector3", {5.0f, 5.0f, 4.0f}}};
        scene.rooms = {room};
        Json::Mesh inRoom;
        inRoom.factory = "00226B0FA7D80037";
        inRoom.blueprint = "002E141E1B1C6EFE";
        inRoom.roomName = "Lobby (00000000000000a1)";
        inRoom.entity.id = "00000000000000b1";
        inRoom.entity.name = "Floor";
        inRoom.entity.position = {10.0f, 2.0f, 0.0f};
        inRoom.entity.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        inRoom.entity.scale = {"SVector3", {2.0f, 2.0f, 1.0f}};
        Json::Mesh outside = inRoom;
        outside.roomName = "Somewhere (00000000000000ff)";
        outside.entity.id = "00000000000000b2";
        outside.entity.position = {30.0f, 2.0f, 0.0f};
        outside.entity.scale = {"SVector3", {1.0f, 1.0f, 1.0f}};
        Json::Mesh untemplated = outside;
        untemplated.factory.clear();
        untemplated.entity.id = "00000000000000b3";
        // A door in the Lobby, whose parent is no room.
        Json::Mesh door = outside;
        door.entity.id = "00000000000000b4";
        door.entity.position = {12.0f, 0.0f, 1.0f};
        // The same entity again, as a backdrop: it goes in once.
        scene.meshes = {inRoom, outside, untemplated, inRoom, door};
        Json::Entity volume;
        volume.id = "00000000000000c1";
        volume.name = "Lobby Volume";
        volume.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        volume.scale = {"SVector3", {4.0f, 4.0f, 3.0f}};
        scene.volumeBoxes = {volume};
        scene.aiAreaWorlds = {{"00000000000000d0", "World", {0.0f, 0.0f, 0.0f, 1.0f}}};
        Json::AiArea area{"00000000000000d1", "Lobby Area", {0.0f, 0.0f, 0.0f, 1.0f},
            {"SEntityTemplateReference", {"00000000000000d0", "World", "", ""}}};
        area.areaVolumeNames = {"Lobby Volume (00000000000000c1)"};
        scene.aiAreas = {area};
        Json::PfBoxType includeType;
        includeType.type = "EPathFinderBoxType";
        includeType.data = Json::PfBoxes::INCLUDE_TYPE;
        scene.includeBox =
            Json::PfBox("00000000000000e1", "Include", {0, 0, 0}, {50, 50, 10}, {0, 0, 0, 1}, includeType);
        scene.pfSeedPoints = {{"00000000000000e2", "Seed", {1, 2, 3}, {0, 0, 0, 1}}};
        Json::Scatter scatter;
        scatter.id = "00000000000000f1";
        scatter.name = "NavKit_Grass";
        scatter.halfSize = {3, 3, 1};
        scatter.seed = 7;
        Json::ScatterMaterial material;
        material.density = 2.0f;
        material.primitives = {{"00DA252A48BB94AE"}};
        scatter.materials = {material};
        scene.scatters = {scatter};
        GlacierBrick::Resources resources;
        resources.navp = "[assembly:/_pro/scenes/navkit/test/test.navp].pc_navp";
        resources.airg = "[assembly:/_pro/scenes/navkit/test/test.airg].pc_airg";
        resources.scatterData = {"[assembly:/navkit/scatter/00000000000000f1.scatterdata].pc_scatterdata"};

        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        check(result.meshCount == 3, "the brick should have the three meshes with templates, once each");
        // The Lobby has no light of its own: the sun is in the outside room. It gets a fill light.
        const auto count = [&result](const std::string& text) {
            size_t found = 0;
            for (size_t at = result.json.find(text); at != std::string::npos; at = result.json.find(text, at + 1)) {
                ++found;
            }
            return found;
        };
        check(count(R"("name":"GlobalLight_Fill")") == 1 && count(R"("name":"Light_Fill")") == 1,
            "the room should get an ambient and a directional fill light");
        const size_t fill = result.json.find(R"("name":"Light_Fill")");
        const std::string fillEntity = result.json.substr(fill, result.json.find("\"name\"", fill + 1) - fill);
        check(fillEntity.find(R"("m_bCastShadows":{"type":"bool","value":false})") != std::string::npos &&
                fillEntity.find("LT_DIRECTIONAL") != std::string::npos,
            "the directional fill light should cast no shadows: " + fillEntity.substr(0, 900));
        GlacierBrick::Scene unlit = scene;
        unlit.fillLight = false;
        check(GlacierBrick::build(unlit, resources, "Test").json.find("_Fill") == std::string::npos,
            "a brick without fill light should have none");
        check(result.warnings.size() == 1 && result.warnings[0].find("1 of the scene's") == 0,
            "the brick should warn of the mesh without a template");

        // The entities, by ID, as JSON text, and every ID once.
        const simdjson::padded_string input(result.json);
        simdjson::ondemand::parser parser;
        simdjson::ondemand::document document = parser.iterate(input);
        check(std::string_view(document["subType"]) == "brick", "the brick should be a brick");
        check(std::string_view(document["factory"]) == ScatterData::pathHash(GlacierBrick::templatePath("Test")),
            "the brick's TEMP hash should be its path's");
        std::map<std::string, std::string> entities;
        size_t entityCount = 0;
        for (auto field : document["subEntities"].get_object()) {
            ++entityCount;
            const std::string id(field.unescaped_key().value());
            entities[id] = std::string(field.value().raw_json().value());
        }
        check(entityCount == result.entityCount && entities.size() == entityCount, "the brick's IDs should be unique");
        check(entities.contains("fffffffffffffffe") && entities.contains("abcd6b299c3d3e26") &&
                entities.contains("abcdeaf23812acfd"),
            "the brick should have the template's folders");
        const auto has = [&](const std::string& id, const std::string& text) {
            return entities.contains(id) && entities[id].find(text) != std::string::npos;
        };
        check(has("00000000000000a1", "zroomentity") && has("00000000000000a1", R"("Rooms":["fffffffffffffffe"])"),
            "the room should be a ZRoomEntity in the scene's rooms");
        // The mesh in the room is its spatial child: 2 m along the world's Y, which is the room's X. QuickEntity
        // writes its turn of -90 degrees about Z, back from the room's, as 90.
        check(has("00000000000000b1", R"("factory":"00226B0FA7D80037")") &&
                has("00000000000000b1", R"("blueprint":"002E141E1B1C6EFE")") &&
                has("00000000000000b1",
                    R"("m_eidParent":{"type":"SEntityTemplateReference","value":"00000000000000a1")") &&
                has("00000000000000b1", R"("position":{"x":2,"y":)") &&
                has("00000000000000b1", R"("rotation":{"x":0,"y":0,"z":90})") &&
                has("00000000000000b1", R"("m_PrimitiveScale")"),
            "the mesh in the room should be placed in the room: " + entities["00000000000000b1"]);
        check(has("00000000000000b2", R"("parent":"abcd0b045d13d43f")") &&
                has("00000000000000b2", R"("position":{"x":30,"y":2,"z":0})") &&
                !has("00000000000000b2", "m_PrimitiveScale"),
            "the mesh in no room should be outside, where it is in the world");
        check(has("00000000000000b4", R"("m_eidParent":{"type":"SEntityTemplateReference","value":"00000000000000a1")"),
            "a mesh in no room should be in the one around it: " + entities["00000000000000b4"]);
        check(!entities.contains("00000000000000b3"), "the mesh without a template should be left out");
        check(has("00000000000000d1", R"("parent":"00000000000000d0")") &&
                has("00000000000000d1",
                    R"("m_aAreaVolumes":{"type":"TArray<SEntityTemplateReference>","value":["00000000000000c1"]})") &&
                has("00000000000000c1", R"("parent":"00000000000000d1")"),
            "the AI area should be under its world, with its volume under it");
        check(has("00000000000000e1", "PFBT_INCLUDE_MESH_COLLISION") && has("00000000000000e2", "zpfseedpoint"),
            "the pathfinding boxes and seed points should be in the brick");
        check(result.json.find(R"("m_NavpowerResourceID":{"type":"ZRuntimeResourceID","value":{"id":")" +
                  resources.navp) != std::string::npos &&
                result.json.find(R"("m_pGrid":{"type":"ZRuntimeResourceID","value":{"id":")" + resources.airg) !=
                    std::string::npos,
            "the brick should use the navmesh and reasoning grid");
        check(has("00000000000000f1", resources.scatterData[0]) && has("00000000000000f1", R"("m_nRandomSeed")") &&
                result.json.find(R"("Primitive":{"type":"ZRuntimeResourceID","value":{"id":"00DA252A48BB94AE")") !=
                    std::string::npos,
            "the scatter should have its SCDA, materials and meshes");

        // What makes the brick playable: the game's essential bricks, 47 at the seed point with the default hero
        // spawn, the physics world, the light, and a room for the meshes in none of the scene's.
        for (const char* brick :
            {"gameessentialsbase.brick", "globaldata.brick", "ui_hitman_s2.brick", "ui_hitman_s3.brick"}) {
            check(result.json.find(std::string(R"("externalScenes":[)")) != std::string::npos &&
                    result.json.find(std::string("[assembly:/_pro/scenes/bricks/") + brick + "].pc_entitytype") !=
                        std::string::npos,
                std::string("the brick should load ") + brick);
        }
        const auto named = [&](const std::string& name) -> std::string {
            for (const auto& [id, json] : entities) {
                if (json.find(R"("name":")" + name + "\"") != std::string::npos) {
                    return json;
                }
            }
            return {};
        };
        check(named("Agent47_Default").find("agent47_default.entitytemplate") != std::string::npos &&
                named("Agent47_Default").find(R"("position":{"x":1,"y":2,"z":3})") != std::string::npos,
            "47 should start at the seed point: " + named("Agent47_Default"));
        check(named("Default").find("herospawn.entitytemplate") != std::string::npos &&
                named("Default").find(R"("m_bDefaultHeroSpawn":{"type":"bool","value":true})") != std::string::npos,
            "the brick should have the default hero spawn");
        check(named("FX_Logic_PhysicsWorld").find("m_WorldBounds") != std::string::npos &&
                !named("VolumeBox_WorldBounds").empty() && !named("GlobalLight").empty() && !named("Light_Sun").empty(),
            "the brick should have the physics world and light");
        const std::string outsideRoom = named("Outside");
        check(outsideRoom.find("zroomentity") != std::string::npos &&
                outsideRoom.find(R"("m_bOutside":{"type":"bool","value":true})") != std::string::npos,
            "the brick should have an outside room: " + outsideRoom);
        check(has("00000000000000b2", R"("m_eidParent":{"type":"SEntityTemplateReference","value":"fe)"),
            "the mesh in no room should be in the outside room: " + entities["00000000000000b2"]);
        check(result.sceneJson.find(R"("subType":"scene")") != std::string::npos &&
                result.sceneJson.find(R"("externalScenes":[")" + GlacierBrick::templatePath("Test") + "\"]") !=
                    std::string::npos &&
                result.sceneJson.find(ScatterData::pathHash(GlacierBrick::scenePath("Test"))) != std::string::npos,
            "the scene should load the brick: " + result.sceneJson);
        check(GlacierBrick::sceneLoadPath("Test") == "assembly:/_pro/scenes/navkit/test/scene_test.entity",
            "the scene should load as assembly:/_pro/scenes/navkit/<brick>/scene_<brick>.entity");
    }

    void testGlacierBrickFirstLight() {
        // HITMAN 3 hashes IOI paths as they are; First Light without the pc_ of their extensions, tagged 01. The
        // expected hashes are of the resources in the games' packages.
        check(GlacierBrick::pathHash("[modules:/zgateentity.class].pc_entitytype", GlacierBrick::GAME_HM3) ==
                "00D78DDF8301DF97",
            "a HITMAN 3 path should hash as it is");
        check(GlacierBrick::pathHash("[modules:/zentity.class].pc_entitytype", GlacierBrick::GAME_KNT) ==
                    "018016EB4FD06BE3" &&
                GlacierBrick::pathHash("[modules:/ZRoomEntity.class].pc_entityblueprint", GlacierBrick::GAME_KNT) ==
                    "01F240E74582DC2A",
            "a First Light path should hash without its pc_, tagged 01");

        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_KNT;
        scene.rooms = {{"00000000000000a1", "Lobby", {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {"SVector3", {-5.0f, -5.0f, -1.0f}}, {"SVector3", {5.0f, 5.0f, 4.0f}}}};
        Json::Crowd crowd;
        crowd.id = "00000000000000c1";
        crowd.name = "Crowd";
        scene.crowds = {crowd};
        Json::VoxelSpace voxelSpace;
        voxelSpace.id = "00000000000000c2";
        voxelSpace.name = "Voxels";
        scene.voxelSpaces = {voxelSpace};
        GlacierBrick::Resources resources;
        resources.navp = "0112345678ABCDEF";
        resources.airg = "01FEDCBA87654321";
        resources.crowdMaps = {"0100000000000001"};
        resources.voxelData = {"0100000000000002"};

        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        const auto warns = [&](const std::string& text) {
            return std::ranges::any_of(
                result.warnings, [&](const std::string& warning) { return warning.find(text) != std::string::npos; });
        };
        check(result.json.find(R"("factory":")" +
                  GlacierBrick::pathHash(GlacierBrick::templatePath("Test"), GlacierBrick::GAME_KNT)) !=
                    std::string::npos &&
                GlacierBrick::pathHash(GlacierBrick::templatePath("Test"), GlacierBrick::GAME_KNT).starts_with("01"),
            "a First Light brick's TEMP hash should be First Light's");
        check(result.json.find(R"("factory":"01671F9B609D59F2","blueprint":"01F240E74582DC2A")") != std::string::npos &&
                result.json.find("[modules:/") == std::string::npos,
            "a First Light brick should name its classes by their First Light hashes: " + result.json.substr(0, 600));
        check(result.json.find(R"("id":"0112345678ABCDEF")") != std::string::npos,
            "a First Light brick should use the navmesh");
        check(result.json.find("01FEDCBA87654321") == std::string::npos &&
                result.json.find("00000000000000c1") == std::string::npos &&
                result.json.find("00000000000000c2") == std::string::npos,
            "a First Light brick should leave out the reasoning grid, crowds and voxel spaces");
        check(warns("AI reasoning grids") && warns("crowd template") && warns("no voxel spaces"),
            "a First Light brick should warn of what it leaves out");
        check(result.sceneJson.empty() && result.json.find(R"("externalScenes":[])") != std::string::npos,
            "a First Light brick should have no HITMAN 3 essentials or scene");
    }

    void testMeshesWithoutCollision() {
        check(!GameConnection::requestsOnlyCollidableMeshes(Scene::GAME_HM3) &&
                !GameConnection::requestsOnlyCollidableMeshes(Scene::GAME_KNT),
            "HITMAN 3 and First Light should be asked for every mesh");
        check(GameConnection::requestsOnlyCollidableMeshes(Scene::GAME_HMA),
            "Hitman: Absolution should be asked for its meshes with collision only");

        Json::Mesh wall;
        wall.alocHash = "00A1B2C3D4E5F607";
        wall.primHash = "00A1B2C3D4E5F608";
        wall.entity.id = "00000000000000c1";
        Json::Mesh noCollision = wall;
        noCollision.alocHash = "null";
        noCollision.entity.id = "00000000000000c2";
        Json::Mesh noAlocProperty = wall;
        noAlocProperty.alocHash = "";
        noAlocProperty.entity.id = "00000000000000c3";
        check(SceneMesh::hasAloc(wall) && !SceneMesh::hasAloc(noCollision) && !SceneMesh::hasAloc(noAlocProperty),
            "a mesh should have an ALOC only when its ALOC hash is neither empty nor null");

        const std::filesystem::path file = std::filesystem::temp_directory_path() / "navkit-aloc-extraction-test.json";
        check(SceneMesh::writeAlocExtractionScene({wall, noCollision, noAlocProperty}, file),
            "the ALOC extraction scene should be written");
        std::ifstream in(file, std::ios::binary);
        const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::filesystem::remove(file);
        check(written.find("00A1B2C3D4E5F607") != std::string::npos && written.find("null") == std::string::npos &&
                written.find("00000000000000c3") == std::string::npos &&
                written.ends_with(R"(],"pfBoxes":[],"pfSeedPoints":[]})"),
            "the ALOC extraction scene should have only the mesh with an ALOC: " + written.substr(0, 400));
    }

    void testMeshesWithoutPrim() {
        Json::Mesh wall;
        wall.alocHash = "00A1B2C3D4E5F607";
        wall.primHash = "00A1B2C3D4E5F608";
        wall.entity.id = "00000000000000c1";
        Json::Mesh proxy = wall;
        proxy.primHash = "<00D65CA1CB5BA43A>";
        proxy.entity.id = "00000000000000c2";
        Json::Mesh noPrim = wall;
        noPrim.primHash = "";
        noPrim.entity.id = "00000000000000c3";
        check(SceneMesh::hasPrim(wall) && !SceneMesh::hasPrim(proxy) && !SceneMesh::hasPrim(noPrim),
            "a mesh should have a PRIM only when its PRIM hash is neither empty nor a TBLU");

        const std::filesystem::path file = std::filesystem::temp_directory_path() / "navkit-prim-extraction-test.json";
        check(SceneMesh::writePrimExtractionScene({proxy, wall, noPrim}, file),
            "the PRIM extraction scene should be written");
        std::ifstream in(file, std::ios::binary);
        const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::filesystem::remove(file);
        check(written.find("00A1B2C3D4E5F608") != std::string::npos && written.find('<') == std::string::npos &&
                written.find("00000000000000c3") == std::string::npos,
            "the PRIM extraction scene should have only the mesh with a PRIM: " + written.substr(0, 400));
    }

    void testAbsolutionSceneMeshes() {
        const std::string sent =
            R"({"alocHash":"","primHash":"80000292BA2C5E17","roomName":"","roomFolderName":"","isWater":false,)"
            R"("hasCollision":false,"visible":false,"entity":{"id":"00000000000000c1","name":"Fog",)"
            R"("position":{"x":0,"y":0,"z":0},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":1,"y":1,"z":1}}}})";
        const auto read = [](const std::string& json) {
            return readJsonObject<Json::Mesh>(json, [](Json::Mesh& value, auto object) { value.readJson(object); });
        };
        std::ostringstream saved;
        read(sent).writeJson(saved);
        const Json::Mesh mesh = read(saved.str());
        check(!mesh.hasCollision && !mesh.isVisible,
            "a mesh without collision that isn't drawn should be read from what the SDK mod sends and a saved scene");
        Json::Mesh wall;
        wall.primHash = "80000292BA2C5E18";
        std::ostringstream plain;
        wall.writeJson(plain);
        check(plain.str().find("hasCollision") == std::string::npos && plain.str().find("visible") == std::string::npos,
            "other games' meshes should be saved as before: " + plain.str());
        check(SceneMesh::collidablePrims({mesh, wall}) == std::set<std::string>{wall.primHash},
            "an Absolution scene mesh should have the PRIMs with collision only");
    }

    void testSceneTerrains() {
        const std::string sent =
            R"({"id":"00000000000000b1","name":"_Terrain","tblu":"00ABCDEF01234567",)"
            R"("transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":750,"y":100,"z":0}},"terrainData":"01EB057F903D4483","chunksX":4,"chunksY":3,)"
            R"("pointDistance":0.5,"collisionPointDistance":1,"hasCollision":true})";
        const auto read = [](const std::string& json) {
            return readJsonObject<Json::Terrain>(
                json, [](Json::Terrain& value, auto object) { value.readJson(object); });
        };
        std::ostringstream saved;
        read(sent).writeJson(saved);
        const Json::Terrain terrain = read(saved.str());
        check(terrain.name == "_Terrain" && terrain.terrainData == "01EB057F903D4483" && terrain.chunksX == 4 &&
                terrain.chunksY == 3 && terrain.hasCollision,
            "a terrain should be read from what the SDK mod sends and from a saved scene");
        checkNear(terrain.transform.t.x, 750.0f);
        checkNear(terrain.pointDistance, 0.5f);
        checkNear(terrain.collisionPointDistance, 1.0f);

        // A TDAT with one chunk of three levels: 1 + 4 + 16 nodes, the first four nodes of the last in one package.
        std::vector<uint8_t> tdat = {'B', 'I', 'N', '1', 0, 8, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const auto append = [&tdat](const auto value) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            tdat.insert(tdat.end(), bytes, bytes + sizeof(value));
        };
        for (const uint64_t pointer : {24, 48, 48, 48, 48 + 21 * 8, 48 + 21 * 8}) {
            append(pointer);
        }
        for (uint32_t node = 0; node < 21; ++node) {
            append(uint32_t{0x01234567});
            append(node >= 5 && node < 9 ? uint32_t{0xAB} : node);
        }
        const auto chunks = TerrainData::packages(tdat);
        check(chunks.size() == 1 && chunks[0].size() == 21 && chunks[0][5] == "01234567000000AB",
            "a TDAT's packages should be read chunk by chunk");
        check(TerrainData::packagesOfLevel(chunks, 0.5f, 0.0f).size() == 13 &&
                TerrainData::packagesOfLevel(chunks, 0.5f, 0.5f).size() == 13,
            "a terrain's finest level should have the last nodes");
        check(TerrainData::packagesOfLevel(chunks, 0.5f, 1.0f) ==
                std::set<std::string>{"0123456700000001", "0123456700000002", "0123456700000003", "0123456700000004"},
            "a coarser level should have the nodes before");
        check(TerrainData::packagesOfLevel(chunks, 0.5f, 8.0f) == std::set<std::string>{"0123456700000000"},
            "the coarsest level should be used when no level is coarse enough");
        tdat.resize(tdat.size() - 8);
        bool threw = false;
        try {
            (void)TerrainData::packages(tdat);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a TDAT that ends too early should be rejected");
    }

    void testSceneLights() {
        // A light as NavKitSDKMod sends it: its world matrix and every property, as ResourceLib writes them.
        const std::string sent =
            R"({"id":"00000000000000a1","name":"Lamp","tblu":"00ABCDEF01234567",)"
            R"("transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":4,"y":-2,"z":3}},"properties":{)"
            R"("m_mTransform":{"type":"SMatrix43","data":{"XAxis":{"x":1,"y":0,"z":0}}},)"
            R"("m_eLightType":{"type":"ILightEntity.ELightType","data":"LT_SPOT"},)"
            R"("m_diffuseColor":{"type":"SColorRGB","data":{"r":1,"g":0.5,"b":0.25}},)"
            R"("m_fDiffusePower":{"type":"float32","data":40},)"
            R"("m_vFarAttenuation":{"type":"SVector2","data":{"x":2,"y":12}},)"
            R"("m_vAngularAttenuation":{"type":"SVector2","data":{"x":0.2617994,"y":0.5235988}},)"
            R"("m_vBoxSize":{"type":"SVector3","data":{"x":10,"y":10,"z":4}},)"
            R"("m_bVisible":{"type":"bool","data":true}}})";
        const auto light =
            readJsonObject<Json::Light>(sent, [](Json::Light& value, auto json) { value.readJson(json); });
        check(light.id == "00000000000000a1" && light.name == "Lamp" && light.lightType == "LT_SPOT",
            "a light's identity and type should be read from what the SDK mod sends");
        checkNear(light.color.y, 0.5f);
        checkNear(light.power, 40.0f);
        checkNear(light.range, 12.0f);
        checkNear(light.coneAngle, 60.0f, 0.001f);
        checkNear(light.coneInnerAngle, 30.0f, 0.001f);
        checkNear(light.boxSize.z, 4.0f);
        checkNear(light.transform.t.z, 3.0f);

        std::ostringstream saved;
        light.writeJson(saved);
        const auto reread =
            readJsonObject<Json::Light>(saved.str(), [](Json::Light& value, auto json) { value.readJson(json); });
        check(reread.lightType == "LT_SPOT" && reread.tblu == light.tblu && reread.visible,
            "a saved light should read back the same: " + saved.str());
        checkNear(reread.color.z, 0.25f);
        checkNear(reread.range, 12.0f);
        checkNear(reread.coneAngle, 60.0f, 0.001f);
        checkNear(reread.coneInnerAngle, 30.0f, 0.001f);
        checkNear(reread.boxSize.x, 10.0f);

        const auto hexColor = readJsonObject<Json::Light>(
            R"({"id":"b","name":"Sun","properties":{"m_diffuseColor":{"type":"SColorRGB","data":"#ff8000"}}})",
            [](Json::Light& value, auto json) { value.readJson(json); });
        checkNear(hexColor.color.y, 128.0f / 255.0f);

        Json::Light sun;
        sun.lightType = "LT_DIRECTIONAL";
        sun.power = 200.0f;
        sun.transform.z = {0, 0, 1}; // shines down
        Json::Light nearLight = light;
        nearLight.transform.t = {1, 0, 0};
        Json::Light farLight = light;
        farLight.transform.t = {500, 0, 0};
        Json::Light environment = light;
        environment.lightType = "LT_ENVIRONMENT";
        Json::Light off = light;
        off.visible = false;
        // A directional light that lights only a 2 m box, 100 m away: further from the camera than the spot.
        Json::Light fill = sun;
        fill.power = 40.0f;
        fill.boxSize = {2, 2, 2};
        fill.transform.t = {100, 0, 0};
        const std::vector<Json::Light> lights{farLight, environment, fill, nearLight, off, sun};
        const SceneLighting::ShaderLights selected = SceneLighting::select(lights, glm::vec3(0.0f), 3);
        check(selected.size() == 3 && selected.kinds[0] == SceneLighting::SUN &&
                selected.kinds[1] == SceneLighting::SPOT && selected.kinds[2] == SceneLighting::DIRECTIONAL,
            "the sun, the light nearest the camera and then the boxed directional light should be selected, not "
            "environment or hidden lights");
        Json::Light boxedSun = sun;
        boxedSun.boxSize = {2000, 2000, 500};
        check(SceneLighting::select({boxedSun}, glm::vec3(0.0f)).kinds[0] == SceneLighting::SUN,
            "a directional light whose box covers a level should be a sun, which lights the sky");
        checkNear(selected.positions[1].x, 1.0f);
        checkNear(selected.directions[0].y, -1.0f); // the game's -z is down, render -y
        check(selected.halfSizes[0] == glm::vec3(0.0f) && selected.halfSizes[2] == glm::vec3(1.0f),
            "a directional light's box should be passed as half its size, and none for a light without one");
        // The 90th percentile of 40, 40, 40 and 200 is 40.
        checkNear(SceneLighting::referencePower(lights), 40.0f);
        checkNear(selected.colors[1].x, 1.0f);
        checkNear(selected.colors[0].x, 5.0f);
        const glm::vec3 render = SceneLighting::toRender(Json::Vec3(1, 2, 3));
        check(render == glm::vec3(1, 3, -2), "game coordinates should map to render coordinates as the GLB's do");
        checkNear(selected.cosOuter[1], std::cos(30.0f * std::numbers::pi_v<float> / 180.0f), 0.0001f);
        checkNear(selected.cosInner[1], std::cos(15.0f * std::numbers::pi_v<float> / 180.0f), 0.0001f);
        // At the camera: the sun (5), the spot 1 m away with a 12 m range ((11/12)^2 of 1 x 0.583 grey), not the
        // boxed light 100 m away.
        const float spotGrey = (1.0f + 0.5f + 0.25f) / 3.0f;
        checkNear(SceneLighting::lightAt(selected, glm::vec3(0.0f)),
            5.0f + spotGrey * (11.0f / 12.0f) * (11.0f / 12.0f), 0.001f);
        checkNear(SceneLighting::exposureFor(4.0f), 0.25f);
        checkNear(SceneLighting::exposureFor(0.0f), 100.0f);
    }

    void testShadowViews() {
        const auto toMap = [](const glm::mat4& view, const glm::vec3& point) {
            const glm::vec4 clip = view * glm::vec4(point, 1.0f);
            return glm::vec3(clip) / clip.w;
        };
        const auto isInside = [](const glm::vec3& position) {
            return glm::all(glm::lessThanEqual(glm::abs(position), glm::vec3(1.0f)));
        };
        // In game coordinates, where z is up. A light shines along its -z axis, so these shine down.
        Json::Light sun;
        sun.lightType = "LT_DIRECTIONAL";
        Json::Light spot;
        spot.lightType = "LT_SPOT";
        spot.range = 20.0f; // reaches furthest past the camera, so it comes before the point lights
        spot.coneAngle = 60.0f;
        spot.transform.t = {0, 0, 5};
        Json::Light omni;
        omni.range = 8.0f;
        Json::Light unshadowed = omni;
        unshadowed.castsShadows = false;
        const ShadowViews::Bounds scene{glm::vec3(-50.0f, -5.0f, -50.0f), glm::vec3(50.0f, 30.0f, 50.0f)};
        const SceneLighting::ShaderLights lights =
            SceneLighting::select({sun, spot, omni, unshadowed, omni, omni}, glm::vec3(0.0f));
        const ShadowViews::Views views = ShadowViews::build(lights, glm::vec3(3.0f, 1.0f, 2.0f), scene);
        check(views.firstMaps.size() == lights.size() && views.sun.size() == ShadowViews::sunCascades &&
                views.local.size() <= ShadowViews::localMaps,
            "a sun should have a map for each cascade, and the other lights no more than there are");
        int withoutShadows = 0;
        for (size_t i = 0; i < lights.size(); ++i) {
            withoutShadows += views.firstMaps[i] < 0;
            check(lights.castShadows[i] || views.firstMaps[i] < 0, "a light that casts no shadows should have no map");
            if (lights.kinds[i] == SceneLighting::SPOT) {
                const glm::mat4& view = views.local[views.firstMaps[i]];
                check(isInside(toMap(view, glm::vec3(0.0f))) && !isInside(toMap(view, glm::vec3(0.0f, 9.0f, 0.0f))),
                    "a spot's map should show what is below it, and not what is above it");
                check(toMap(view, glm::vec3(0.0f, 3.0f, 0.0f)).z < toMap(view, glm::vec3(0.0f)).z,
                    "what is nearer the light should be nearer in its map");
            } else if (lights.kinds[i] == SceneLighting::POINT && views.firstMaps[i] >= 0) {
                for (int face = 0; face < 6; ++face) {
                    const glm::vec3 point = lights.positions[i] + ShadowViews::faceDirection(face) * 4.0f;
                    check(isInside(toMap(views.local[views.firstMaps[i] + face], point)),
                        "each face of a point light should look the way the shader looks it up");
                }
            }
        }
        // The light that casts none, and the two point lights that the spot and the first one leave no room for.
        check(withoutShadows == 3, "the lights nearest the camera should get the maps");
        // A point high above the camera shadows what is right below it, in every cascade.
        for (const glm::mat4& view : views.sun) {
            const glm::vec3 below = toMap(view, glm::vec3(3.0f, 0.0f, 2.0f));
            const glm::vec3 above = toMap(view, glm::vec3(3.0f, 29.0f, 2.0f));
            check(isInside(below) && isInside(above) && above.z < below.z, "a cascade should cover the scene's height");
            checkNear(above.x, below.x, 0.0001f);
            checkNear(above.y, below.y, 0.0001f);
        }
        check(ShadowViews::build(lights, glm::vec3(3.1f, 1.0f, 2.0f), scene).sun == views.sun,
            "a small move of the camera should not need the sun's maps to be drawn again");
        check(ShadowViews::build(SceneLighting::ShaderLights{}, glm::vec3(0.0f), scene).sun.empty(),
            "a scene without lights should have no maps");
    }

    void testCampaign() {
        const std::regex uuid("[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-a[0-9a-f]{3}-[0-9a-f]{12}");
        check(std::regex_match(GlacierBrick::uuid("a"), uuid) && GlacierBrick::uuid("a") == GlacierBrick::uuid("a") &&
                GlacierBrick::uuid("a") != GlacierBrick::uuid("b"),
            "a UUID should be its seed's own");

        // The target of a Hitman: Absolution mission: a body and a head in one place, and 47 and another person.
        std::vector<Json::Mesh> meshes(5);
        const std::array<const char*, 5> names{"CHAR_Arms_Dealer_02_TARGET", "CHAR_Arms_Dealer_02_TARGET_Head",
            "HITMAN_Suit", "CHAR_Cop_01", "PROP_Target_Board"};
        for (size_t index = 0; index < meshes.size(); ++index) {
            meshes[index].entity.id = "00000000000000e" + std::to_string(index);
            meshes[index].entity.name = names[index];
            meshes[index].entity.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
            meshes[index].entity.position = {index < 2 ? 10.0f : 20.0f * static_cast<float>(index), 5.0f, 1.0f};
            meshes[index].primHash = "00000000000000A" + std::to_string(index);
        }
        const std::vector<Json::Mesh> everyone = meshes;
        const std::set<std::string> rigged{
            meshes[0].primHash, meshes[1].primHash, meshes[2].primHash, meshes[3].primHash};
        const std::vector<GlacierBrick::Npc> targets = BrickModExport::takeTargets(meshes, rigged);
        check(targets.size() == 1 && targets[0].transform.t.x == 10.0f && targets[0].outfit == OutfitBricks::SUIT &&
                std::regex_match(targets[0].repositoryId, uuid) &&
                targets[0].actorName.find("TARGET") == std::string::npos && !targets[0].actorName.empty(),
            "the person named a target should be one, once");
        check(meshes.size() == 2 && meshes[0].entity.name == names[3] && meshes[1].entity.name == names[4],
            "the target's meshes and 47's should make room for them, and no others");

        // A scene that a later NavKitSDKMod extracted has the people themselves.
        Json::Actor boss;
        boss.id = everyone[3].entity.id;
        boss.name = everyone[3].entity.name;
        boss.actorName = "The Boss";
        boss.isTarget = true;
        boss.isGuard = true;
        std::stringstream actorJson;
        boss.writeJson(actorJson);
        simdjson::ondemand::parser actorParser;
        const simdjson::padded_string paddedActor(actorJson.str());
        simdjson::ondemand::document actorDocument = actorParser.iterate(paddedActor);
        Json::Actor again;
        again.readJson(actorDocument.get_object().value());
        check(again.isTarget && again.isGuard && again.actorName == boss.actorName,
            "an actor of Absolution should be read as it was written: " + actorJson.str());
        Json::Actor vendor;
        vendor.id = everyone[0].entity.id;
        vendor.name = "CHAR_Asian_Market_Vendor_Female_01";
        Json::Actor dead = vendor;
        dead.id = everyone[1].entity.id;
        dead.alive = false;
        // The part of the mission that was loaded has things around the actors, who are at the origin.
        const std::vector<Json::Mesh> room(5);
        const auto inRoom = [&room](std::vector<Json::Mesh> meshes) {
            meshes.insert(meshes.end(), room.begin(), room.end());
            return meshes;
        };
        Json::Actor elsewhereActor = vendor;
        elsewhereActor.transform.t.z = -20.0f;
        std::vector<Json::Mesh> left = inRoom(everyone);
        BrickModExport::People people = BrickModExport::takePeople(left, rigged, {boss, vendor, dead, elsewhereActor});
        check(people.elsewhere == 1, "someone in a part of the mission that wasn't loaded should be left out");
        std::vector<Json::Mesh> floorless = inRoom(everyone);
        const BrickModExport::People standing = BrickModExport::takePeople(floorless, rigged,
            {boss, vendor, dead, elsewhereActor}, {}, [](const Json::Vec3& foot) { return foot.z < -10.0f; });
        check(standing.elsewhere == 2 && standing.targets.size() + standing.others.size() == 1,
            "only those who stand on a floor should be NPCs, whatever is around them");
        check(people.targets.size() == 1 && people.targets[0].actorName == "The Boss" && people.others.size() == 1 &&
                people.others[0].outfit == OutfitBricks::WOMAN_CIVILIAN && left.size() == 1 + room.size(),
            "everyone alive should be an NPC in place of their meshes, and a target only when the mission says so");

        std::vector<Json::Mesh> unseen = everyone;
        for (Json::Mesh& mesh : unseen) {
            mesh.isVisible = false;
            mesh.hasCollision = false;
        }
        unseen = BrickModExport::meshesToExport(unseen, {boss}, Scene::GAME_HMA);
        check(unseen.size() == 1 && unseen[0].entity.id == boss.id,
            "the mesh of someone whom the game hides should be kept, for what they wear");

        // Those whose own mesh is an outfit wear it. A guard and a civilian with one mesh wear two that show it.
        const std::string clothes = GlacierBrick::outfitPath("HMA", everyone[3].primHash);
        Json::Actor guard = vendor;
        guard.isGuard = true;
        std::vector<Json::Mesh> twins = inRoom(everyone);
        twins[0].primHash = twins[3].primHash;
        const BrickModExport::People dressed =
            BrickModExport::takePeople(twins, rigged, {boss, guard}, {{everyone[3].primHash, {clothes, true}}});
        check(dressed.outfits.size() == 2 && dressed.targets.size() == 1 && dressed.others.size() == 1 &&
                dressed.targets[0].outfit == dressed.outfits[0].repositoryId && !dressed.outfits[0].isGuard &&
                dressed.others[0].outfit == dressed.outfits[1].repositoryId && dressed.outfits[1].isGuard &&
                dressed.others[0].variation == 0 && dressed.outfits[1].isWoman &&
                dressed.outfits[1].templatePath == clothes && std::regex_match(dressed.outfits[0].repositoryId, uuid),
            "a person should wear the outfit made of their own mesh, and a target who was a guard a civilian's");
        simdjson::dom::parser outfitParser;
        simdjson::dom::element outfitRead;
        const std::string outfit = GlacierBrick::outfitJson(clothes, "[assembly:/a.prim].pc_prim", true);
        check(outfitParser.parse(outfit).get(outfitRead) == simdjson::SUCCESS &&
                std::string_view(outfitRead["factory"]) == GlacierBrick::pathHash(clothes, "HM3") &&
                outfitRead["subEntities"].get_object().size() == 2 &&
                outfit.find("outfit_base_f") != std::string::npos &&
                outfit.find(OutfitBricks::WOMANS_BONES) != std::string::npos,
            "an outfit should be a body on a woman's bones: " + outfit);
        const std::string wardrobe = GlacierBrick::outfitBrickJson("Test", dressed.outfits);
        check(outfitParser.parse(wardrobe).get(outfitRead) == simdjson::SUCCESS &&
                std::string_view(outfitRead["factory"]) ==
                    GlacierBrick::pathHash(GlacierBrick::outfitBrickPath("Test"), "HM3") &&
                // The root, and for each a kit, its two keywords and its characters, each with a variation; a guard
                // also has a weapon and two more keywords.
                outfitRead["subEntities"].get_object().size() == 1 + 2 * (4 + 5 * 2) + 3,
            "the outfits' brick should have a kit for each: " + wardrobe);
        size_t kits = 0;
        for (const auto& [id, entity] : outfitRead["subEntities"].get_object()) {
            simdjson::dom::element kit;
            if (entity["properties"]["m_sId"]["value"].get(kit) == simdjson::SUCCESS) {
                kits += std::ranges::count(
                    dressed.outfits, std::string(std::string_view(kit)), &GlacierBrick::Outfit::repositoryId);
                // Without a weapon to arrest 47 with, a guard crashes the game.
                const bool isGuard = std::string_view(kit) == dressed.outfits[1].repositoryId;
                simdjson::dom::array weapons;
                const bool isArmed =
                    entity["properties"]["m_AvailableWeaponKeys"]["value"].get(weapons) == simdjson::SUCCESS &&
                    weapons.size() == 1;
                check(isArmed == isGuard &&
                        entity["properties"]["m_eOutfitType"].error() != simdjson::SUCCESS == !isGuard,
                    "guards, and only they, should be armed: " + simdjson::minify(entity));
                // All of them are 0 by default, so nothing would hurt who wears it.
                check(simdjson::minify(entity).find(R"("m_DamageMultipliers")") != std::string::npos,
                    "people should be hurt by what hits them: " + simdjson::minify(entity));
            }
        }
        check(kits == 2, "the kits should have the IDs that the NPCs wear: " + wardrobe);
        check(outfitParser.parse("{" + GlacierBrick::outfitEntries(dressed.outfits) + "}").get(outfitRead) ==
                    simdjson::SUCCESS &&
                !outfitRead[dressed.outfits[1].repositoryId]["CommonName"].error(),
            "the repository should have the outfits");
        boss.isTarget = false;
        boss.name = "CHAR_Boss_TARGET";
        left = inRoom(everyone);
        people = BrickModExport::takePeople(left, rigged, {boss, vendor});
        check(people.targets.size() == 1 && people.others.size() == 1,
            "someone named a target should be one when the mission doesn't say who is");

        GlacierCampaign::Campaign campaign;
        campaign.others = people.others;
        campaign.modId = "NavKit.HMATest";
        campaign.modName = "Test \"1\"";
        campaign.sourceGame = Scene::GAME_HMA;
        campaign.sourceGameName = "Hitman: Absolution";
        campaign.name = "Test";
        campaign.sceneLoadPath = GlacierBrick::sceneLoadPath("Test");
        campaign.targets = targets;
        campaign.pictures = {GlacierCampaign::TILE_PICTURE, GlacierCampaign::targetPicture(0)};
        const GlacierBrick::Mission mission = GlacierCampaign::mission(campaign);
        const std::map<std::string, std::string> files = GlacierCampaign::files(campaign);
        const std::string content = "content/super/";
        const std::string planning = content + mission.planningContract + ".JSON";
        simdjson::dom::parser parser;
        simdjson::dom::element read;
        for (const auto& [file, text] : files) {
            check(file.ends_with(".js") || parser.parse(text).get(read) == simdjson::SUCCESS,
                "the campaign's " + file + " should be JSON: " + text);
        }
        check(files.size() == 7 && files.contains(planning) &&
                files.contains(content + "storyconfig.JSON.patch.json") &&
                files.contains(content + "menumapsetup_s2.entity.patch.json"),
            "the campaign should be in the menu, with a map to plan the mission on");

        // Without exits of the scene's own, 47 leaves where he starts.
        check(mission.exits.size() == 1 && parser.parse(files.at(planning)).get(read) == simdjson::SUCCESS &&
                read["Exits"].get_array().size() == 1 &&
                std::string_view(read["Exits"].at(0)["WorldTransform"]) ==
                    std::string_view(read["entrances"].at(0)["WorldTransform"]),
            "the exit should be at the start: " + files.at(planning));
        // The door of King of Chinatown, which 47 stands to the south of, on its +x side.
        Json::Exit door;
        door.name = "Checkpoint_Exit";
        door.transform = {{0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {133.0f, 264.0f, 69.0f}};
        std::ostringstream doorJson;
        door.writeJson(doorJson);
        simdjson::ondemand::parser doorParser;
        const simdjson::padded_string doorsText("[" + doorJson.str() + "," + doorJson.str() + "]");
        auto doorsRead = doorParser.iterate(doorsText);
        campaign.exits = Json::Exits(doorsRead.get_array()).exits;
        const GlacierBrick::Mission ways = GlacierCampaign::mission(campaign);
        check(ways.exits.size() == 2 && ways.exits[0].id == mission.exits[0].id &&
                ways.exits[0].id != ways.exits[1].id && ways.exits[1].name == "Checkpoint_Exit",
            "each of the scene's exits should be one of the mission's");
        const Json::Transform& way = ways.exits[0].transform;
        checkNear(way.t.x, 133.0f);
        checkNear(-way.y.y, -1.0f); // 47 stands on its -y side, still to the south
        checkNear(way.x.x, 1.0f);
        checkNear(way.z.z, 1.0f);
        const std::string plan = GlacierCampaign::files(campaign).at(planning);
        check(parser.parse(plan).get(read) == simdjson::SUCCESS && read["Exits"].get_array().size() == 2 &&
                std::string_view(read["Exits"].at(1)["id"]) == ways.exits[1].id &&
                std::string_view(read["Exits"].at(1)["WorldTransform"]).ends_with("133, 264, 69"),
            "the planning should have both exits: " + plan);
        GlacierBrick::Scene exitScene;
        exitScene.mission = ways;
        const std::string exitBrick = GlacierBrick::build(exitScene, {}, "Test").json;
        size_t exitCount = 0;
        for (size_t at = exitBrick.find("exit_pushbutton.entitytemplate].pc_entitytype"); at != std::string::npos;
            at = exitBrick.find("exit_pushbutton.entitytemplate].pc_entitytype", at + 1)) {
            ++exitCount;
        }
        check(exitCount == 2 && exitBrick.find(ways.exits[0].id) != std::string::npos &&
                exitBrick.find(ways.exits[1].id) != std::string::npos,
            "the brick should have both exits");
        campaign.exits.clear();

        Json::Exit elsewhere = door;
        elsewhere.transform.t.x += 200.0f;
        std::vector<Json::Mesh> around(5);
        for (Json::Mesh& mesh : around) {
            mesh.entity.position = {134.0f, 262.0f, 70.0f};
        }
        const std::vector<Json::Exit> loaded = BrickModExport::exitsAmong({elsewhere, door},
            [&around](const Json::Vec3& foot) { return BrickModExport::isInLoadedPart(foot, around); });
        check(loaded.size() == 1 && loaded[0].transform.t.x == 133.0f,
            "the exits of parts that weren't loaded should be left out");
        // It is where 47 stands that needs a floor, not the door itself.
        Json::Vec3 asked;
        BrickModExport::exitsAmong({door}, [&asked](const Json::Vec3& foot) {
            asked = foot;
            return true;
        });
        checkNear(asked.x, door.transform.t.x + door.transform.x.x * 0.8f, 0.001f);
        checkNear(asked.y, door.transform.t.y + door.transform.x.y * 0.8f, 0.001f);

        const std::string contract = files.at(content + "test.contract.json");
        check(parser.parse(contract).get(read) == simdjson::SUCCESS &&
                std::string_view(read["Metadata"]["ScenePath"]) == campaign.sceneLoadPath,
            "the contract should load the scene: " + contract);
        const std::string contractId{std::string_view(read["Metadata"]["Id"])};
        const simdjson::dom::element objective = read["Data"]["Objectives"].at(0);
        check(std::regex_match(contractId, uuid) && read["Data"]["Objectives"].get_array().size() == 1 &&
                std::string_view(objective["SuccessEvent"]["EventValues"]["RepositoryId"]) == targets[0].repositoryId &&
                std::string_view(objective["Image"]).ends_with("/target_1.jpg") &&
                std::string_view(read["Data"]["Entrances"].at(0)) == mission.entranceId,
            "the contract should be to kill the target: " + contract);
        check(files.at(content + "storyconfig.JSON.patch.json").find(contractId) != std::string::npos,
            "the menu's campaign should have the contract");
        const std::string repository = files.at(content + "test.repository.json");
        check(parser.parse(repository).get(read) == simdjson::SUCCESS && !read[mission.entranceId].error() &&
                std::string_view(read[targets[0].repositoryId]["Outfit"]) == OutfitBricks::SUIT &&
                !read[people.others[0].repositoryId].error() &&
                std::string_view(read[mission.entranceId]["Image"]).find("navkit") == std::string_view::npos,
            "the repository should have the target and the start, whose picture wasn't rendered: " + repository);
        const std::string plugin = files.at("NavKit.HMATest.plugin.js");
        check(plugin.find("contributeCampaigns") != std::string::npos &&
                plugin.find("genSingleMissionFunc(\"" + contractId + "\"") != std::string::npos,
            "Peacock's plugin should have the campaign: " + plugin);
        check(plugin.find("Locations[\"LOCATION_PARENT_NAVKIT_HMA_TEST\"] ??=") != std::string::npos,
            "Peacock's plugin should add the scene's location to profiles from before the mod: " + plugin);
        // Peacock can't show the page of the agency pickups of a scene that it has no list of.
        check(plugin.find("configs[\"AgencyPickups\"]") != std::string::npos,
            "Peacock's plugin should have the scene's agency pickups, though there are none: " + plugin);
        const std::string manifest = GlacierBrick::smfManifestJson(
            campaign.modId, campaign.modName, "A test", GlacierCampaign::manifestData(campaign));
        check(parser.parse(manifest).get(read) == simdjson::SUCCESS &&
                std::string_view(read["data"]["peacockPlugins"].at(0)) == "NavKit.HMATest.plugin.js" &&
                std::string_view(read["data"]["blobFolders"].at(0)) == "blobs" &&
                std::string_view(read["data"]["localisation"]["UI_NAVKIT_HMA_TEST_TITLE"]["english"]) == "Test" &&
                std::string_view(read["data"]["localisation"]["UI_NAVKIT_HMA_TEST_CAMPAIGN"]["english"]) == "Test",
            "the manifest should have the campaign's plugin, pictures and texts: " + manifest);
        campaign.modId = "NavKit.HMAOther";
        campaign.targets.clear();
        const std::map<std::string, std::string> others = GlacierCampaign::files(campaign);
        check(others.at(content + "test.contract.json").find(contractId) == std::string::npos &&
                parser.parse(others.at(content + "test.contract.json")).get(read) == simdjson::SUCCESS &&
                read["Data"]["Objectives"].get_array().size() == 0,
            "another mod's contract should have an ID of its own, and no objectives without targets");
    }

    /// What the people of Hitman: Absolution's do, as routines and as the dramas of a brick.
    void testAbsolutionRoutines() {
        const std::string json =
            R"([{"id":"b1","name":"Smoke","actor":"P1","isInitial":true,"conditions":[],)"
            R"("waypoints":[{"name":"Act_MR_Stand_Smoke01","transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},)"
            R"("z":{"x":0,"y":0,"z":1},"t":{"x":1,"y":2,"z":3}},"delay":0.0,"alignRotation":true,"networks":["80000001"]},)"
            R"({"name":"Look","transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":4,"y":2,"z":3}},"delay":5.0,"alignRotation":false,"networks":["80000002"]}]}])";
        simdjson::ondemand::parser behaviorParser;
        const simdjson::padded_string padded(json);
        simdjson::ondemand::document document = behaviorParser.iterate(padded);
        std::vector<Json::Behavior> behaviors(1);
        for (auto item : document.get_array()) {
            behaviors[0].readJson(item.get_object().value());
        }
        std::stringstream written;
        behaviors[0].writeJson(written);
        const simdjson::padded_string saved(written.str());
        simdjson::ondemand::document savedDocument = behaviorParser.iterate(saved);
        Json::Behavior again;
        again.readJson(savedDocument.get_object().value());
        check(again.waypoints.size() == 2 && again.waypoints[1].delay == 5.0f && !again.waypoints[1].alignRotation &&
                again.waypoints[1].networks == std::vector<std::string>{"80000002"} && again.isInitial,
            "a behavior should be read as it was written: " + written.str());

        const std::vector<GlacierActs::Person> people{
            {"p1", {0, 0, 0}, true, false}, {"p2", {0, 0, 0}, false, false}, {"p3", {}, true, false}};
        const auto stand = [](const std::string& name, const std::string& actor, const std::string& condition) {
            Json::Behavior behavior;
            behavior.name = name;
            behavior.actor = actor;
            behavior.conditions = {condition};
            behavior.waypoints.resize(1);
            behavior.waypoints[0].delay = -1.0f;
            behavior.waypoints[0].networks = {name};
            behavior.waypoints[0].transform.t = {static_cast<float>(name.size()), 0.0f, 0.0f};
            return behavior;
        };
        behaviors.push_back(stand("Walks", "P2", "Turn_A"));
        behaviors.push_back(stand("Eats", "P2", "Turn_B"));
        behaviors.push_back(stand("Flee", "P2", "Always"));
        behaviors.push_back(stand("Rests", "P2", "Alarm_Raised"));
        behaviors.back().waypoints[0].transform.t.x = 20.0f;
        behaviors[1].isInitial = true;
        const std::vector<GlacierActs::Routine> routines = GlacierActs::routinesOf(people, behaviors, {});
        check(routines.size() == 2, "whoever does nothing should have no routine");
        check(routines[0].stops.size() == 2 &&
                routines[0].stops[0].templatePath.ends_with("act_mr_stand_smoke.entitytemplate]") &&
                routines[0].stops[0].source.empty() && routines[0].stops[0].seconds == 1.0f &&
                routines[0].stops[1].source == "80000002",
            "a cigarette should be HITMAN 3's, and what needs nothing in the hand Absolution's");
        check(routines[1].stops.size() == 2 && routines[1].stops[0].source == "Walks" &&
                routines[1].stops[1].source == "Eats" && routines[1].stops[0].seconds == 30.0f,
            "a target should do in turns what isn't a reaction, the first one first");

        Json::Behavior vendor;
        vendor.actor = "p3";
        vendor.name = "Sells";
        vendor.waypoints.resize(1);
        vendor.waypoints[0].delay = -1.0f;
        Json::Sequence stir;
        stir.loopCount = -1;
        stir.actors = {{"P3", {{"8000000A", 0.0f, 2.0f}, {"8000000B", 0.0f, 9.0f}}}};
        const std::vector<GlacierActs::Routine> cooks = GlacierActs::routinesOf(people, {vendor}, {stir});
        check(cooks.size() == 1 && cooks[0].stops[0].isClip && cooks[0].stops[0].source == "8000000B",
            "a repeated sequence should be an act");
        check(GlacierActs::routinesOf(people, {vendor}, {})[0].stops[0].templatePath.find("mr_guard_stand") !=
                std::string::npos,
            "a guard who has nothing to do should stand like one");

        GlacierBrick::Scene scene;
        for (const char* id : {"P1", "P2"}) {
            GlacierBrick::Npc& npc = scene.npcs.emplace_back();
            npc.id = id;
            npc.name = id;
            npc.repositoryId = GlacierBrick::uuid(id);
            npc.outfit = OutfitBricks::CIVILIAN;
            npc.transform.x = {1, 0, 0};
            npc.transform.y = {0, 1, 0};
            npc.transform.z = {0, 0, 1};
        }
        scene.routines = routines;
        GlacierBrick::Resources resources;
        resources.acts["80000002"] = GlacierActs::pathsOf("80000002").templatePath;
        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        check(result.routineCount == 1, "a routine without any act that was converted should be left out");
        simdjson::dom::parser parser;
        simdjson::dom::element read;
        check(parser.parse(result.json).get(read) == simdjson::SUCCESS, "the brick should be JSON");
        std::map<std::string, std::pair<std::string, simdjson::dom::element>> byName;
        for (const auto& [id, entity] : read["subEntities"].get_object()) {
            byName.insert_or_assign(std::string(std::string_view(entity["name"])), std::pair{std::string(id), entity});
        }
        const auto& [smokeId, smoke] = byName.at("Act_MR_Stand_Smoke01");
        const auto& [lookId, look] = byName.at("Look");
        const auto next = [](const simdjson::dom::element& act) {
            return std::string(std::string_view(act["events"]["OnActTimeout"]["Start"].at(0)));
        };
        check(next(smoke) == lookId && next(look) == smokeId, "each act should start the next, over and over");
        check(std::string_view(byName.at("Screenplay").second["events"]["OnStart"]["Start"].at(0)) == smokeId &&
                std::string_view(byName.at("Role").second["properties"]["m_aActors"]["value"].at(0)) ==
                    byName.at("P1").first,
            "the play should start the first act, with the person in its role");
        check(std::string_view(look["properties"]["m_pActor"]["value"]) == byName.at("Role").first &&
                std::string_view(look["properties"]["m_AlignRotation"]["value"]) == "RA_NONE",
            "an act should be its role's");

        const GlacierActs::Paths paths = GlacierActs::pathsOf("80000002");
        check(parser.parse(GlacierBrick::actJson(paths)).get(read) == simdjson::SUCCESS &&
                std::string_view(read["subType"]) == "template" &&
                GlacierBrick::actJson(paths).find(paths.network) != std::string::npos &&
                // SMF has no word for it when it doesn't know a field, and the act never starts then.
                GlacierBrick::actJson(paths).find("\"inputForwardings\":{\"Start\"") != std::string::npos &&
                GlacierBrick::actJson(paths).find("\"outputForwardings\":{\"OnStart\"") != std::string::npos,
            "an act should be a template that plays its network");
        check(GlacierActs::networkReferences(paths)[1].first == paths.enter,
            "the network's second clip is how it starts");
    }

    /// Hitman: Absolution's lighting in a HITMAN 3 brick, and its color correction in one of HITMAN 3's tables.
    void testAbsolutionLighting() {
        const std::string json =
            R"({"id":"a","name":"Postfilter","properties":{"m_bColorCorrectionEnabled":)"
            R"({"type":"bool","data":true},"m_bFogEnabled":{"type":"bool","data":true},"m_fFogDensity":)"
            R"({"type":"float32","data":0.25},"m_FogColor":{"type":"SColorRGB","data":{"r":1.0,"g":0.5,"b":0.0}},)"
            R"("m_eHDRGlareType":{"type":"X","data":4}},"nearCurves":{"m_RedOfRed":[[0,0,0,0,0,0,1,0],[1,1,0,0,0,0,0,1]],)"
            R"("m_GreenOfGreen":[[0,0,0,0,0,0,0.5,0],[1,0.5,0,0,0,0,0,0.5]],"m_BlueOfBlue":[[0,0,0,0,0,1,0,0],)"
            R"([1,1,0,0,0,0,0,1]]},"farCurves":{}})";
        simdjson::ondemand::parser parser;
        const auto readSettings = [&parser](const std::string& text) {
            const simdjson::padded_string padded(text);
            simdjson::ondemand::document document = parser.iterate(padded);
            Json::RenderSettings settings;
            settings.readJson(document.get_object().value());
            return settings;
        };
        const Json::RenderSettings sent = readSettings(json);
        std::stringstream written;
        sent.writeJson(written);
        const Json::RenderSettings postfilter = readSettings(written.str());
        check(postfilter.properties == sent.properties && postfilter.nearCurves == sent.nearCurves &&
                postfilter.nearCurves.size() == 3 && postfilter.property("m_FogColor")->at(1) == 0.5f,
            "a post filter should be read as it was written: " + written.str());
        const Json::Vec3 color = GlacierLighting::corrected(postfilter, {0.5f, 0.5f, 0.5f});
        check(
            std::abs(color.x - 0.5f) < 1e-5f && std::abs(color.y - 0.25f) < 1e-5f && std::abs(color.z - 0.25f) < 1e-5f,
            "each channel should follow its curve");

        // A table of one color, half the light of each.
        std::vector<uint8_t> image(64 * 64 * 8);
        for (size_t at = 0; at < image.size(); at += 2) {
            image[at + 1] = at % 8 == 6 ? 0x00 : 0x38;
        }
        const std::vector<uint8_t> compressed = GlacierTexture::compressLz4(image);
        std::vector<uint8_t> table(152);
        table[12] = table[14] = 64;
        table[16] = 10;
        table.insert(table.end(), compressed.begin(), compressed.end());
        const std::vector<uint8_t> graded = GlacierLighting::correctedTable(table, postfilter);
        const std::vector<uint8_t> result =
            GlacierTexture::decompressLz4(graded.data() + 152, graded.size() - 152, image.size());
        uint32_t size = 0;
        std::memcpy(&size, graded.data() + 4, sizeof(size));
        uint16_t red = 0;
        std::memcpy(&red, result.data(), sizeof(red));
        check(size == graded.size() && std::abs(red - 0x3800) <= 1 && result[3] < 0x38 && result[7] == 0,
            "the table should keep its red and lose green");
        bool failed = false;
        try {
            (void)GlacierLighting::correctedTable(std::vector<uint8_t>(200), postfilter);
        } catch (const std::runtime_error&) {
            failed = true;
        }
        check(failed, "a table of another layout should be refused");

        const auto light = [](const char* id, const Json::Vec3& lightColor, const Json::Vec3& box, const float z) {
            Json::Light one;
            one.id = id;
            one.name = id;
            one.lightType = "LT_DIRECTIONAL";
            one.color = lightColor;
            one.power = 6.0f;
            one.boxSize = box;
            one.transform.x = {1, 0, 0};
            one.transform.y = {0, z, -std::sqrt(1 - z * z)};
            one.transform.z = {0, std::sqrt(1 - z * z), z};
            return one;
        };
        std::vector<Json::Light> lights{light("Dark", {0, 0, 0}, {500, 500, 50}, 0.1f),
            light("Sun_A", {1, 0.5f, 0.25f}, {110, 76, 96}, 0.1f), light("Sun_B", {1, 0.5f, 0.25f}, {90, 70, 96}, 0.1f),
            light("Window", {0.2f, 0.4f, 1}, {2, 3, 4}, 0.9f)};
        const Json::Light* sun = GlacierLighting::sunOf(lights);
        check(sun == &lights[1] && !GlacierLighting::isLocalLight(lights[0], sun) &&
                !GlacierLighting::isLocalLight(lights[2], sun) && GlacierLighting::isLocalLight(lights[3], sun),
            "the light of the most of the scene should be its sun, and that of a window its own");
        check(GlacierLighting::sunReaches(lights, *sun, {{500, 0, 0}, {54, 0, 0}}) &&
                !GlacierLighting::sunReaches(lights, *sun, {{0, 0, -60}, {0, 200, 0}}),
            "a sun should only reach what is in its box");

        GlacierBrick::Scene scene;
        scene.lights = lights;
        scene.postfilter = postfilter;
        Json::FogBox& fog = scene.fogBoxes.emplace_back();
        fog.id = "f";
        fog.name = "Mist";
        fog.size = {10, 20, 30};
        GlacierBrick::Resources resources;
        resources.colorTable = "[assembly:/colors.texture].pc_texture";
        const std::string brick = GlacierBrick::build(scene, resources, "Test").json;
        for (const char* part : {"sky_sunset_b", "#ff8040", "eFilterCrossScreenSpectral", "colors.texture", "\"Mist\"",
                 "\"Window\"", "\"m_fFogDensity\":{\"type\":\"float32\",\"value\":0.25"}) {
            check(brick.find(part) != std::string::npos, std::string("the brick should have the scene's ") + part);
        }
        check(brick.find("\"Dark\"") == std::string::npos, "a black light should be left out");
        check(brick.find("\"Sun_A\"") == std::string::npos, "a sun that reaches the ground should be the scene's");
        for (Json::Light& light : scene.lights) {
            light.transform.t.z += 200.0f;
        }
        const std::string street = GlacierBrick::build(scene, resources, "Test").json;
        check(street.find("\"Sun_A\"") != std::string::npos && street.find("sky_sunset_b") != std::string::npos,
            "a sun that is only up at the roofs should stay there");
        check(brick.find("m_bEnableLightFade") == std::string::npos, "a few lights should be seen from anywhere");
        // A club: no sun, and more lights than HITMAN 3 draws at once.
        const auto countOf = [](const std::string& json, const std::string& part) {
            size_t count = 0;
            for (size_t at = json.find(part); at != std::string::npos; at = json.find(part, at + 1)) {
                ++count;
            }
            return count;
        };
        scene.lights.assign(1, lights[3]);
        const std::string dim = R"("m_vHDRAdaptationLuminanceMinMax":{"type":"SVector2","value":{"x":2,)";
        scene.exposureLuminance = 6.0f;
        check(brick.find(dim) == std::string::npos &&
                GlacierBrick::build(scene, resources, "Test").json.find(dim) != std::string::npos,
            "a scene without a sun should be exposed for its lamps");
        Json::Light lamp;
        lamp.lightType = "LT_OMNI";
        lamp.power = 1.0f;
        lamp.range = 3.0f;
        scene.lights.resize(501, lamp);
        const std::string club = GlacierBrick::build(scene, resources, "Test").json;
        check(countOf(club, "m_bEnableLightFade") == 501 &&
                countOf(club, R"("m_fLightFadeDistance":{"type":"float32","value":30})") == 500,
            "each of more lights than HITMAN 3 draws should fade out far away");
        const std::string noon = GlacierBrick::build({}, {}, "Test").json;
        check(noon.find("sky_clear_b") != std::string::npos &&
                noon.find(GlacierLighting::DEFAULT_TABLE) != std::string::npos,
            "a scene without lighting of its own should have a clear noon");
    }

    /// A closet, a crate, a dumpster and two doors of Hitman: Absolution's, and what a guard carries.
    void testGlacierBrickUsables() {
        const auto turned = [](const Json::Vec3& at) {
            Json::Transform transform;
            transform.x = {1.0f, 0.0f, 0.0f};
            transform.y = {0.0f, 1.0f, 0.0f};
            transform.z = {0.0f, 0.0f, 1.0f};
            transform.t = at;
            return transform;
        };
        std::vector<Json::Usable> usables(5);
        const char* names[] = {
            "Metal_Closet_A", "BodyDumpster_Crate", "Dumpster_A01", "HM5SingleDoor", "HM5DoubleDoor"};
        using Type = Json::Usable::Type;
        const Type types[] = {Type::Closet, Type::BodyContainer, Type::BodyContainer, Type::Door, Type::Door};
        for (size_t index = 0; index < usables.size(); ++index) {
            Json::Usable& usable = usables[index];
            usable.id = "900000000000000" + std::to_string(index);
            usable.name = names[index];
            usable.type = types[index];
            usable.treeIndex = static_cast<int64_t>(10 + index);
            usable.transform = turned({10.0f * static_cast<float>(index), 0.0f, 1.2f});
        }
        usables[0].lid = Json::Vec3{0.0f, -0.37f, 1.2f};
        usables[1].lid = Json::Vec3{10.0f, -0.45f, 2.0f};
        usables[2].lid = Json::Vec3{20.0f, 0.43f, 2.0f};
        usables[3].leaves = {{30.51f, 0.0f, 0.04f}};
        usables[3].angle = 100.0f;
        usables[4].leaves = {{38.968f, 0.0f, 0.04f}, {41.032f, 0.0f, 0.04f}};

        std::string json;
        for (const Json::Usable& usable : usables) {
            std::stringstream written;
            usable.writeJson(written);
            json += (json.empty() ? "[" : ",") + written.str();
        }
        simdjson::ondemand::parser usableParser;
        const simdjson::padded_string padded(json + "]");
        simdjson::ondemand::document document = usableParser.iterate(padded);
        const std::vector<Json::Usable> again = Json::Usables(document.get_array().value()).usables;
        check(again.size() == 5 && again[0].type == Type::Closet && again[2].lid && again[2].lid->y == 0.43f &&
                again[3].angle == 100.0f && again[4].leaves.size() == 2 && again[4].treeIndex == 14 &&
                again[4].transform.t.x == 40.0f,
            "what 47 can use should be read as it was written: " + json);

        std::vector<Json::Mesh> meshes;
        const auto add = [&meshes](
                             const std::string& prim, const int64_t usable, const int leaf, const Json::Vec3& at) {
            Json::Mesh& mesh = meshes.emplace_back();
            mesh.primHash = prim;
            mesh.entity.id = "800000000000000" + std::to_string(meshes.size());
            mesh.entity.name = "Mesh_" + prim;
            mesh.entity.position = at;
            mesh.entity.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
            mesh.usable = usable;
            mesh.leaf = leaf;
        };
        add("WALL", -1, 0, {0.0f, 5.0f, 0.0f});
        add("CLOSET", 10, 0, {0.0f, 0.0f, 0.0f});
        add("DUMPSTER", 12, 0, {20.0f, 0.0f, 0.0f});
        add("SIGN", 13, 1, {30.0f, 0.05f, 1.5f});
        add("LEAF", 13, 1, {30.51f, 0.0f, 0.04f});
        add("LEAF", 14, 1, {38.968f, 0.0f, 0.04f});
        add("LEAF", 14, 2, {41.032f, 0.0f, 0.04f});
        add("PISTOL", -1, 0, {3.0f, 3.0f, 1.0f});
        meshes.back().isCarried = true;
        const std::vector<Json::Mesh> left = BrickModExport::meshesToExport(meshes, {}, Scene::GAME_HMA, again);
        check(left.size() == 5 && left[0].primHash == "WALL" && left[1].primHash == "SIGN",
            "what people carry and the containers' meshes should be left out");
        check(BrickModExport::meshesToExport(meshes, {}, Scene::GAME_HMA).size() == 7,
            "a container that isn't known should keep its meshes");
        check(GlacierBrick::leafMesh(left, again[3], 1) == 2 && GlacierBrick::leafMesh(left, again[4], 2) == 4,
            "a leaf should turn with the mesh at its hinge");

        GlacierBrick::Scene scene;
        scene.meshes = left;
        scene.usables = again;
        GlacierBrick::Resources resources;
        for (const char* prim : {"WALL", "SIGN", "LEAF"}) {
            resources.prims[prim] = std::string("[assembly:/") + prim + ".prim].pc_prim";
        }
        resources.movingAlocs["LEAF"] = "[assembly:/leaf_moving.aloc].pc_aloc";
        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        check(result.containerCount == 3 && result.doorCount == 2, "each should be in the brick");
        simdjson::dom::parser parser;
        simdjson::dom::element read;
        check(parser.parse(result.json).get(read) == simdjson::SUCCESS, "the brick should be JSON");
        std::map<std::string, simdjson::dom::element> byName;
        std::vector<std::string> leaves;
        for (const auto& [id, entity] : read["subEntities"].get_object()) {
            byName.insert_or_assign(std::string(std::string_view(entity["name"])), entity);
            if (std::string_view(entity["factory"]).find("zdynamicphysicsaspect") != std::string_view::npos) {
                leaves.emplace_back(id);
                check(bool(entity["properties"]["m_bKinematic"]["value"]), "a leaf should be moved by its door");
            }
        }
        check(leaves.size() == 3, "each leaf should move");
        const auto factory = [&byName](const char* entity) {
            return std::string(std::string_view(byName.at(entity)["factory"]));
        };
        check(factory(names[0]).find("closet_locker") != std::string::npos &&
                factory(names[1]).find("storagecrate") != std::string::npos &&
                factory(names[2]).find("metaldumpster") != std::string::npos &&
                factory(names[3]).find("singledoor") != std::string::npos &&
                factory(names[4]).find("doubledoor") != std::string::npos,
            "each should be the game's own");
        const auto turn = [&byName](const char* entity) {
            return std::abs(double(byName.at(entity)["properties"]["m_mTransform"]["value"]["rotation"]["z"]));
        };
        check(turn(names[1]) < 0.01 && std::abs(turn(names[2]) - 180.0) < 0.01,
            "a container should open on the side that the scene's does");
        const simdjson::dom::element single = byName.at(names[3])["properties"];
        check(std::abs(double(single["m_mTransform"]["value"]["position"]["z"])) < 0.01 &&
                double(single["m_fRotAngle"]["value"]) == 100.0 &&
                std::ranges::find(leaves, std::string(std::string_view(single["m_rDoorFrame1"]["value"]))) !=
                    leaves.end(),
            "a door should stand on the floor and turn its leaf: " + simdjson::minify(single));
        check(std::string_view(byName.at("Mesh_SIGN")["properties"]["m_eidParent"]["value"]) ==
                std::string_view(single["m_rDoorFrame1"]["value"]),
            "what is on a leaf should turn with it");
        const simdjson::dom::element both = byName.at(names[4])["properties"];
        const auto leafX = [&](const char* frame) {
            return double(read["subEntities"][std::string_view(both[frame]["value"])]["properties"]["m_mTransform"]
                              ["value"]["position"]["x"]);
        };
        check(leafX("m_rDoorFrame1") > 41.0 && leafX("m_rDoorFrame2") < 39.0,
            "the first leaf of a double door should be the one on its +x side");
    }

    void testGlacierMap() {
        std::vector<NavMeshTriangles::Triangle> triangles;
        const auto addFloor = [&triangles](const float z, const float side) {
            triangles.push_back({{glm::vec3(0, 0, z), glm::vec3(side, 0, z), glm::vec3(side, side, z)}, false});
            triangles.push_back({{glm::vec3(0, 0, z), glm::vec3(side, side, z), glm::vec3(0, side, z)}, false});
        };
        check(!GlacierMap::mapOf("Test", triangles), "without a navmesh there should be no map");
        addFloor(0.0f, 50.0f);
        addFloor(0.9f, 5.0f); // a stage
        addFloor(4.0f, 30.0f);
        addFloor(8.0f, 2.0f); // a ledge
        triangles.push_back({{glm::vec3(0, 0, 0), glm::vec3(9, 0, 2), glm::vec3(9, 90, 2)}, true});
        const std::optional<GlacierMap::Map> map = GlacierMap::mapOf("My Test", triangles);
        check(map && map->floors.size() == 2 && map->floors[0].layer == "SLICE_00" &&
                map->floors[1].className == "navkit_my_test.SLICE_01",
            "the map should have a layer for each floor");
        const auto& [ground, upstairs] = std::pair(map->floors[0].box, map->floors[1].box);
        check(ground.low.z < 0.0f && ground.high.z > 1.5f && ground.high.z == upstairs.low.z && upstairs.low.z < 4.0f &&
                upstairs.high.z > 8.0f && map->background.high.z < ground.low.z && ground.low.x == upstairs.low.x &&
                map->background.low.x == ground.low.x && ground.low.x < 0.0f && ground.high.y > 90.0f,
            "the floors should be on top of each other");
        const GlacierMap::Spaces spaces = GlacierMap::spacesOf(*map);
        check(spaces.configs.size() == 3 && spaces.volumeBoxes.size() == 3 && spaces.controls.size() == 2 &&
                GfxMapLayerSwf::isBackgroundMapSpaceName(spaces.configs[0].name) &&
                !GfxMapLayerSwf::isBackgroundMapSpaceName(spaces.configs[1].name),
            "the map should be drawn of a background and its floors");
        const std::vector<GlacierMap::Resource> resources = GlacierMap::resourcesOf(*map);
        std::string blueprint;
        for (const unsigned char byte : resources.at(1).data) {
            constexpr const char* digits = "0123456789abcdef";
            blueprint += {digits[byte >> 4], digits[byte & 15]};
        }
        // As the game's own are.
        check(blueprint ==
                "42494e31000801000000003e00000000ffffffffffffffffffffffffffffffffffffffffffffffff3400000000000000"
                "3e000000000000003e000000000000000a00000000000000000100000000eda5eb121c0000000600000000000000"
                "0800000010000000180000002000000028000000",
            "a layer should have the blueprint of a control: " + blueprint);
        check(resources.size() == 8 && resources[0].type == "UICT" && resources[0].data.empty() &&
                resources[1].type == "UICB" && resources[2].type == "ASET" &&
                resources[2].references[0].first == resources[0].path,
            "each layer should have the resources of its entity");

        GlacierBrick::Scene scene;
        scene.map = map;
        const std::string brick = GlacierBrick::build(scene, {}, "My Test").json;
        const auto count = [&brick](const std::string& text) {
            size_t found = 0;
            for (size_t at = brick.find(text); at != std::string::npos; at = brick.find(text, at + 1)) {
                ++found;
            }
            return found;
        };
        check(count("/zuimap.class].pc_entitytype") == 3 && count("m_pSatelliteMap") == 1 &&
                count("/zuimapconfig.class].pc_entitytype") == 1 &&
                count("/zuimaplayerconfig.class].pc_entitytype") == 3 && count(map->gfxf) == 2,
            "the brick should show the map");
        simdjson::dom::parser parser;
        simdjson::dom::element read;
        check(parser.parse(brick).get(read) == simdjson::SUCCESS, "the brick should be JSON");
        size_t listCount = 0;
        for (const auto& [id, entity] : read["subEntities"].get_object()) {
            for (const char* name : {"m_aSpaces", "m_aSpaceProviders", "m_aProviders"}) {
                simdjson::dom::element list;
                if (entity["properties"][name].get(list) == simdjson::SUCCESS) {
                    ++listCount;
                    bool isLate = false;
                    check(list["postInit"].get(isLate) != simdjson::SUCCESS || !isLate,
                        "the map's lists should be there when it is made active, or the minimap stays empty");
                }
            }
        }
        check(listCount == 7, "the background, both floors, their maps and the map of all should have lists");
    }

    void testBrickNpcs() {
        Json::Actor hero;
        hero.actorName = "Agent 47";
        hero.outfit = OutfitBricks::SUIT;
        Json::Actor guard;
        guard.id = "00000000000000f1";
        guard.name = "Guard_01";
        guard.actorName = "Ann Example";
        guard.outfit = "2BDD2A3D-83F9-4F9E-891B-C5F64ECF6771";
        guard.charset = 2;
        guard.variation = 1;
        guard.transform.x = {1.0f, 0.0f, 0.0f};
        guard.transform.y = {0.0f, 1.0f, 0.0f};
        guard.transform.z = {0.0f, 0.0f, 1.0f};
        guard.transform.t = {3.0f, 4.0f, 5.0f};
        Json::Actor undressed = guard;
        undressed.outfit.clear();
        Json::Actor twin = guard;
        twin.transform.t.x = 9.0f;
        GlacierBrick::Scene scene;
        scene.npcs = GlacierBrick::npcsOf({hero, guard, undressed, twin});
        check(scene.npcs.size() == 2 && scene.npcs[0].outfit == OutfitBricks::SUIT && scene.npcs[0].charset == 2 &&
                scene.npcs[0].repositoryId != scene.npcs[1].repositoryId,
            "everyone but 47 who wears something should be an NPC, with an ID of their own");
        Json::Mesh body;
        body.primHash = "01AB34CD56EF7890";
        body.entity.id = "00000000000000d1";
        body.entity.name = "Body";
        scene.meshes = {body};
        GlacierBrick::Resources resources;
        resources.prims[body.primHash] = "[assembly:/body.prim].pc_prim";
        resources.outfitBricks = {OutfitBricks::SUIT_BRICK};
        const std::string unrigged = GlacierBrick::build(scene, resources, "Test").json;
        resources.riggedPrims = {body.primHash};
        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        simdjson::dom::parser parser;
        simdjson::dom::element read;
        check(parser.parse(result.json).get(read) == simdjson::SUCCESS && result.npcCount == 2,
            "a brick with NPCs should be JSON");
        const auto warnsOfGrid = [](const GlacierBrick::Result& built) {
            return std::ranges::any_of(built.warnings,
                [](const std::string& warning) { return warning.find("no AI reasoning grid") != std::string::npos; });
        };
        GlacierBrick::Resources withGrid = resources;
        withGrid.airg = "[assembly:/_pro/scenes/navkit/test/test.airg].pc_airg";
        check(warnsOfGrid(result) && !warnsOfGrid(GlacierBrick::build(scene, withGrid, "Test")),
            "a brick with NPCs should warn when it has no AI reasoning grid");
        size_t npcs = 0;
        size_t linked = 0;
        for (const auto [id, entity] : read["subEntities"].get_object()) {
            const std::string_view factory = entity["factory"];
            npcs += factory.find("npcactor.entitytemplate") != std::string_view::npos ? 1 : 0;
            linked += factory.find("zlinkedentity") != std::string_view::npos ? 1 : 0;
        }
        check(npcs == 2 && linked == 1 && unrigged.find("zlinkedentity") == std::string::npos,
            "the brick should have the NPCs, and only a mesh with a rig should be linked");
        check(result.json.find(scene.npcs[0].repositoryId) != std::string::npos &&
                result.json.find(OutfitBricks::SUIT_BRICK) != std::string::npos,
            "an NPC should have their repository ID, and the brick of their outfit");
    }

    void testOutfitBricks() {
        const std::vector<std::string> all = OutfitBricks::all();
        check(std::set(all.begin(), all.end()).size() == all.size() &&
                std::ranges::find(all, OutfitBricks::SUIT_BRICK) != all.end(),
            "the outfit bricks should each be listed once, the suits' among them");
        // A repository ID's first three groups are little-endian numbers in the game's files.
        std::vector<uint8_t> brick{0, 0, 0, 0, 0x3d, 0x2a, 0xdd, 0x2b, 0xf9, 0x83, 0x9e, 0x4f, 0x89, 0x1b, 0xc5, 0xf6,
            0x4e, 0xcf, 0x67, 0x71, 0, 0, 0, 0};
        check(OutfitBricks::hasOutfit(brick, OutfitBricks::SUIT) &&
                !OutfitBricks::hasOutfit(brick, OutfitBricks::WOMANS_SUIT) &&
                !OutfitBricks::hasOutfit({}, OutfitBricks::SUIT),
            "a brick should have the outfits whose IDs are in it");
    }

    void testGlacierBrickConvertedPrims() {
        check(GlacierBrick::convertedPrimPath(GlacierBrick::GAME_KNT, "01AB34CD56EF7890") ==
                "[assembly:/_pro/scenes/navkit/knt/prims/01ab34cd56ef7890.prim].pc_prim",
            "a converted PRIM's path should name its source game and PRIM, not the brick");
        const std::string meta =
            GlacierBrick::primMetaJson("[assembly:/x.prim].pc_prim", 100, {"00719D4976B733B9", "00719D4976B733B9"});
        check(meta.find(R"("hash_resource_type":"PRIM")") != std::string::npos &&
                meta.find(R"("hash_reference_table_size":22)") != std::string::npos &&
                meta.find(R"("hash_size":2147483748)") != std::string::npos &&
                meta.find(R"("hash_size_final":100)") != std::string::npos &&
                meta.find(R"({"hash":"00719D4976B733B9","flag":"5F"},{"hash":"00719D4976B733B9","flag":"5F"})") !=
                    std::string::npos,
            "a PRIM's meta should reference a material for each slot: " + meta);
        check(GlacierBrick::metadataJson("[assembly:/x.text].pc_texture", "TEXT",
                  {{"0011223344556677", "9F"}, {"0011223344556688", "5F"}, {"0011223344556699", "1F"}}) ==
                R"({"id":"[assembly:/x.text].pc_texture","type":"TEXT","references":[)"
                R"({"id":"0011223344556677","type":"weak"},{"id":"0011223344556688","type":"normal"},)"
                R"("0011223344556699"]})",
            "SMF v3's metadata should name the kinds of references");
        const std::string manifest = GlacierBrick::smfManifestJson("NavKit.KNTTest", "Test \"1\"", "A test");
        simdjson::dom::parser manifestParser;
        simdjson::dom::element read;
        check(manifestParser.parse(manifest).get(read) == simdjson::SUCCESS &&
                std::string_view(read["id"]) == "NavKit.KNTTest" && std::string_view(read["name"]) == "Test \"1\"" &&
                std::string_view(read["frameworkVersion"]).starts_with("3.") && read["url"].is_null() &&
                std::string_view(read["data"]["contentFolders"].at(0)) == "content",
            "the manifest should be SMF v3's: " + manifest);
        testCampaign();
        testBrickNpcs();
        testGlacierBrickUsables();
        testAbsolutionRoutines();
        testAbsolutionLighting();
        testGlacierMap();
        testOutfitBricks();
        const std::regex idPattern("^[a-zA-Z0-9]+\\.[A-Z0-9][a-zA-Z0-9]*$"); // SMF v3's
        for (const char* name : {"museum", "My Museum-2", "47's flat"}) {
            check(std::regex_match(BrickModExport::modId(name, Scene::GAME_KNT), idPattern),
                "SMF v3 should accept the ID " + BrickModExport::modId(name, Scene::GAME_KNT));
        }
        check(BrickModExport::modId("My Museum-2", Scene::GAME_KNT) == "NavKit.KNTMyMuseum2",
            "a mod's ID should have its name's words: " + BrickModExport::modId("My Museum-2", Scene::GAME_KNT));
        check(BrickModExport::canConvert(Scene::GAME_KNT, Scene::GAME_HM3) &&
                !BrickModExport::canConvert(Scene::GAME_HM3, Scene::GAME_KNT) &&
                BrickModExport::canConvert(Scene::GAME_HMA, Scene::GAME_HM3) &&
                !BrickModExport::canConvert(Scene::GAME_HMA, Scene::GAME_KNT),
            "NavKit should convert 007 First Light and Hitman: Absolution scenes to HITMAN 3 only");
        const std::filesystem::path mod = std::filesystem::temp_directory_path() / "navkit-smf-mod-test";
        std::filesystem::remove_all(mod);
        for (const auto& [version, folder, extension] :
            {std::tuple{"3.0.0", "base", ".metadata.json"}, std::tuple{"2.33.6", "chunk1", ".meta.json"}}) {
            std::filesystem::create_directories(mod / "content" / folder);
            std::ofstream(mod / "manifest.json") << R"({"frameworkVersion": ")" << version << "\"}";
            const std::filesystem::path content = BrickModExport::contentFolder(mod, Scene::GAME_HM3);
            check(content == mod / "content" / folder, "the files of an SMF mod should go where its version has them");
            HitmanResources::writeFile(content / "x.ALOC", "abc", 3);
            HitmanResources::writeMetadata(content / "x.ALOC", "[assembly:/x.aloc].pc_aloc", "ALOC");
            check(std::filesystem::is_regular_file(content / (std::string("x.ALOC") + extension)) &&
                    std::ranges::distance(std::filesystem::directory_iterator(content)) == 2,
                "a file should have the metadata of the mod's SMF");
        }
        std::filesystem::remove_all(mod);

        // A First Light scene built as a HITMAN 3 brick: meshes show their converted PRIMs in geometry entities, and
        // a mesh whose PRIM wasn't converted is left out.
        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_HM3;
        Json::Mesh converted;
        converted.primHash = "01AB34CD56EF7890";
        converted.factory = "0112345678901234";
        converted.blueprint = "0112345678901235";
        converted.entity.id = "00000000000000d1";
        converted.entity.name = "Converted";
        Json::Mesh missing = converted;
        missing.primHash = "01FFFFFFFFFFFFFF";
        missing.entity.id = "00000000000000d2";
        missing.entity.name = "Missing";
        scene.meshes = {converted, missing};
        GlacierBrick::Resources resources;
        const std::string primPath = GlacierBrick::convertedPrimPath(GlacierBrick::GAME_KNT, converted.primHash);
        resources.prims[converted.primHash] = primPath;
        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");
        check(result.json.find(R"("m_CollisionResourceID")") == std::string::npos,
            "a mesh whose ALOC wasn't converted should have no collision");
        scene.meshes[0].alocHash = "01AC34CD56EF7890";
        resources.alocs[scene.meshes[0].alocHash] = "[assembly:/wall.aloc].pc_aloc";
        const std::string solid = GlacierBrick::build(scene, resources, "Test").json;
        check(solid.find(R"("m_CollisionResourceID")") != std::string::npos &&
                solid.find("[assembly:/wall.aloc].pc_aloc") != std::string::npos &&
                solid.find("zstaticphysicsaspect") != std::string::npos,
            "a mesh whose ALOC was converted should have its collision");
        // Other entities of the brick are hidden too.
        const auto hiddenCount = [](const std::string& json) {
            size_t count = 0;
            for (size_t at = json.find(R"("m_bVisible")"); at != std::string::npos;
                at = json.find(R"("m_bVisible")", at + 1)) {
                ++count;
            }
            return count;
        };
        GlacierBrick::Resources hiding = resources;
        hiding.hiddenPrims.insert(converted.primHash);
        check(hiddenCount(GlacierBrick::build(scene, hiding, "Test").json) == hiddenCount(solid) + 1,
            "a mesh that only adds light should not be seen");
        GlacierBrick::Scene helpers = scene;
        helpers.meshes[0].entity.name = "Occluder_Plane_Twosided_A_02";
        const std::string helper = GlacierBrick::build(helpers, resources, "Test").json;
        check(hiddenCount(helper) == hiddenCount(solid) + 1 &&
                helper.find(R"("m_CollisionResourceID")") != std::string::npos,
            "a helper mesh should not be seen, but keep its collision");
        helpers.meshes[0].entity.name = "Pigeon_Impact_Detector";
        check(GlacierBrick::build(helpers, resources, "Test").meshCount + 1 ==
                GlacierBrick::build(scene, resources, "Test").meshCount,
            "47 should walk through what only notices shots");
        helpers.meshes[0].entity.name = "fx_box_1m";
        check(hiddenCount(GlacierBrick::build(helpers, resources, "Test").json) == hiddenCount(solid) + 1,
            "the plain shape of an effect should not be seen");
        GlacierBrick::Scene unseen = scene;
        unseen.meshes[0].isVisible = false;
        check(hiddenCount(GlacierBrick::build(unseen, resources, "Test").json) == hiddenCount(solid) + 1,
            "a mesh that its game doesn't draw should not be seen");
        // Nor in a brick for its own game, where it is the game's template.
        for (Json::Mesh& mesh : unseen.meshes) {
            mesh.factory = "0112345678901234";
            mesh.blueprint = "0112345678901235";
        }
        GlacierBrick::Scene seen = unseen;
        seen.meshes[0].isVisible = true;
        check(hiddenCount(GlacierBrick::build(unseen, {}, "Test").json) ==
                hiddenCount(GlacierBrick::build(seen, {}, "Test").json) + 1,
            "a mesh that its game doesn't draw should not be seen in a brick for that game");
        check(result.meshCount == 1 && result.json.find("Missing") == std::string::npos,
            "a mesh whose PRIM wasn't converted should be left out");
        check(result.json.find("geometrytemplatenocoll.template?/geomentity01.entitytemplate].pc_entitytype") !=
                    std::string::npos &&
                result.json.find("0112345678901234") == std::string::npos,
            "a converted mesh should be a geometry entity, not the source game's template");
        check(result.json.find(R"("m_ResourceID")") != std::string::npos &&
                result.json.find(primPath) != std::string::npos,
            "a converted mesh should show its converted PRIM");
        check(std::ranges::any_of(result.warnings,
                  [](const std::string& warning) { return warning.find("didn't convert") != std::string::npos; }),
            "the brick should warn of the meshes it left out");
    }

    void testGlacierBrickGround() {
        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_HM3;
        GlacierBrick::GroundTile solid;
        solid.name = "Solid";
        solid.prim = "[assembly:/solid.prim].pc_prim";
        solid.aloc = "[assembly:/solid.aloc].pc_aloc";
        solid.low = {-256.0f, 0.0f, -1.0f};
        solid.high = {0.0f, 256.0f, 5.0f};
        GlacierBrick::GroundTile visible = solid;
        visible.name = "Visible";
        visible.prim = "[assembly:/visible.prim].pc_prim";
        visible.aloc = "";
        GlacierBrick::Resources resources;
        resources.ground = {solid, visible};
        const std::string json = GlacierBrick::build(scene, resources, "Test").json;
        check(json.find(solid.prim) != std::string::npos && json.find(visible.prim) != std::string::npos,
            "each tile of the ground should show its PRIM");
        check(json.find(solid.aloc) != std::string::npos &&
                json.find(R"("m_CollisionResourceID")") == json.rfind(R"("m_CollisionResourceID")"),
            "only a tile with an ALOC should have collision");
    }

    void testGlacierBrickRoomVolumes() {
        // A tent that is more than its box, the outside, and a smaller outside room for a cutscene.
        const simdjson::padded_string input(std::string(R"({"gates":[{"id":"00000000000000b1","name":"Door",)") +
            R"("position":{"x":0,"y":0,"z":1},"rotation":{"x":0,"y":0,"z":0,"w":1},)" +
            R"("bboxCenter":{"x":0,"y":0,"z":0},"bboxHalfSize":{"x":1,"y":0.1,"z":1},)" +
            R"("roomLeft":"00000000000000a3","fadeAnglesLeft":{"x":0,"y":45},"fadeLengthLeft":0.2,"fadeStartLeft":0,)" +
            R"("roomRight":"00000000000000a1","fadeAnglesRight":{"x":0,"y":30},"fadeLengthRight":2,)" +
            R"("fadeStartRight":0,"disableCulling":true}],)" +
            R"("roomVolumes":[{"id":"00000000000000d1","name":"RoomInclude","room":"00000000000000a1",)" +
            R"("isInclude":true,"position":{"x":10,"y":21,"z":2},"rotation":{"x":0,"y":0,"z":0,"w":1},)" +
            R"("size":{"x":4,"y":6,"z":4}},{"id":"00000000000000d2","name":"RoomExclude","room":"00000000000000a1",)" +
            R"("isInclude":false,"position":{"x":10,"y":23,"z":2},"rotation":{"x":0,"y":0,"z":0,"w":1},)" +
            R"("size":{"x":4,"y":2,"z":4}}]})");
        simdjson::ondemand::parser sceneParser;
        simdjson::ondemand::document document = sceneParser.iterate(input);
        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_HM3;
        scene.gates = Json::Gates(document["gates"].get_array()).gates;
        scene.roomVolumes = Json::RoomVolumes(document["roomVolumes"].get_array()).roomVolumes;
        // What is saved loads the same.
        std::ostringstream saved;
        saved << R"({"gates":[)";
        scene.gates.front().writeJson(saved);
        saved << R"(],"roomVolumes":[)";
        scene.roomVolumes.back().writeJson(saved);
        saved << "]}";
        const simdjson::padded_string savedInput(saved.str());
        simdjson::ondemand::document savedDocument = sceneParser.iterate(savedInput);
        const Json::Gate savedGate = Json::Gates(savedDocument["gates"].get_array()).gates.front();
        const Json::RoomVolume savedVolume =
            Json::RoomVolumes(savedDocument["roomVolumes"].get_array()).roomVolumes.front();
        check(savedGate.left.room == "00000000000000a3" && savedGate.left.fadeAngleMax == 45.0f &&
                savedGate.right.fadeLength == 2.0f && savedGate.disableCulling &&
                savedVolume.room == "00000000000000a1" && !savedVolume.isInclude && savedVolume.size.y == 2.0f,
            "a saved gate and room volume should load as they were");

        const auto extent = [](const float size) { return Json::Vec3Wrapped{"SVector3", {size, size, size}}; };
        // The second is another tent of the same template, far away.
        scene.rooms = {
            {"00000000000000a1", "Tent", {10.0f, 10.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, extent(-5), extent(5)},
            {"00000000000000a1", "Tent", {90.0f, 90.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, extent(-5), extent(5)},
            {"00000000000000a2", "FakeOutside", {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, extent(-50), extent(50)},
            {"00000000000000a3", "Outside", {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, extent(-500), extent(500)}};
        Json::Light lamp;
        lamp.id = "00000000000000c1";
        lamp.name = "Included";
        lamp.lightType = "LT_OMNI";
        lamp.transform.t = {10.0f, 19.0f, 2.0f};
        lamp.range = 10.0f;
        lamp.power = 20.0f;
        Json::Light excluded = lamp;
        excluded.range = 40.0f;
        excluded.id = "00000000000000c2";
        excluded.name = "Excluded";
        excluded.transform.t = {10.0f, 23.0f, 2.0f};
        scene.lights = {lamp, excluded};
        const GlacierBrick::Result result = GlacierBrick::build(scene, {}, "Test");

        const simdjson::padded_string brick(result.json);
        simdjson::ondemand::parser parser;
        simdjson::ondemand::document brickDocument = parser.iterate(brick);
        std::map<std::string, std::string> entities; // by name
        for (auto field : brickDocument["subEntities"].get_object()) {
            simdjson::ondemand::object entity = field.value().get_object();
            const std::string text(entity.raw_json().value());
            entity.reset();
            entities[std::string(std::string_view(entity["name"]))] = text;
        }
        const auto refersTo = [&](const std::string& name, const std::string& property, const std::string& id) {
            const std::string& entity = entities.at(name);
            const size_t at = entity.find(quote(property));
            return at != std::string::npos && entity.substr(at, 120).find(quote(id)) != std::string::npos;
        };
        check(std::ranges::none_of(result.warnings,
                  [](const std::string& warning) { return warning.find("gates") != std::string::npos; }) &&
                refersTo("Door", "m_RoomLeft", "00000000000000a3") &&
                refersTo("Door", "m_RoomRight", "00000000000000a1") &&
                entities.at("Door").find("m_bDisableCulling") != std::string::npos,
            "a gate should have the rooms that the scene says: " + entities.at("Door"));
        check(entities.at("RoomInclude").find("zroomincludeentity") != std::string::npos &&
                entities.at("RoomInclude").find("m_vGlobalSize") != std::string::npos &&
                refersTo("RoomInclude", "m_eidParent", "00000000000000a1") &&
                entities.at("RoomExclude").find("zroomexcludeentity") != std::string::npos,
            "a room should have the volumes that add to it and cut from it: " + entities.at("RoomInclude"));
        check(refersTo("Included", "m_eidParent", "00000000000000a1"),
            "what is in a volume that adds to a room should be in the room");
        check(refersTo("Excluded", "m_eidParent", "00000000000000a3"),
            "what is in a volume cut from a room should be in the largest outside room");
        check(
            entities.at("Included").find(R"("m_fDiffusePower":{"type":"float32","value":600})") != std::string::npos &&
                entities.at("Excluded").find(R"("m_fDiffusePower":{"type":"float32","value":37.5})") !=
                    std::string::npos,
            "a lamp that lights from farther away should get less power: " + entities.at("Excluded"));
    }

    void testGlacierBrickRoomsAndLights() {
        // Two rooms side by side along y, with a gate between them, and a gate from the second to the outside.
        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_HM3;
        const Json::Vec3Wrapped low{"SVector3", {-5.0f, -5.0f, 0.0f}};
        const Json::Vec3Wrapped high{"SVector3", {5.0f, 5.0f, 4.0f}};
        scene.rooms = {{"00000000000000a1", "South", {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, low, high},
            {"00000000000000a2", "North", {0.0f, 10.2f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, low, high}};
        const Json::Vec3 size{1.0f, 0.1f, 1.0f};
        scene.gates = {{"00000000000000b1", "Inner", {0.0f, 5.1f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {}, size},
            {"00000000000000b2", "Outer", {0.0f, 15.3f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {}, size},
            {"00000000000000b3", "Nowhere", {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {}, size}};
        Json::Light lamp;
        lamp.id = "00000000000000c1";
        lamp.name = "Lamp";
        lamp.lightType = "LT_SPOT";
        lamp.transform.t = {1.0f, 11.2f, 3.0f};
        lamp.range = 10.0f;
        lamp.coneAngle = 90.0f;
        Json::Light hidden = lamp;
        hidden.name = "Hidden";
        hidden.visible = false;
        Json::Light sun = lamp;
        sun.name = "Own Sun";
        sun.lightType = "LT_DIRECTIONAL";
        Json::Light special = lamp;
        special.name = "Special";
        special.special = true;
        // It stands south of both rooms and shines north, its -z axis, into the first.
        Json::Light outdoor = lamp;
        outdoor.id = "00000000000000c2";
        outdoor.name = "Outdoor";
        outdoor.transform.t = {0.0f, -8.0f, 2.0f};
        outdoor.transform.y = {0.0f, 0.0f, 1.0f};
        outdoor.transform.z = {0.0f, -1.0f, 0.0f};
        scene.lights = {lamp, hidden, sun, special, outdoor};
        GlacierBrick::GroundTile tile;
        tile.name = "Tile";
        tile.prim = "[assembly:/tile.prim].pc_prim";
        tile.aloc = "[assembly:/tile.aloc].pc_aloc";
        tile.low = {-20.0f, -20.0f, -1.0f};
        tile.high = {20.0f, 4.0f, 1.0f};
        GlacierBrick::GroundTile distant = tile;
        distant.name = "Far";
        distant.low.x = 100.0f;
        distant.high.x = 140.0f;
        GlacierBrick::Resources resources;
        resources.ground = {tile, distant};
        const GlacierBrick::Result result = GlacierBrick::build(scene, resources, "Test");

        const simdjson::padded_string input(result.json);
        simdjson::ondemand::parser parser;
        simdjson::ondemand::document document = parser.iterate(input);
        std::map<std::string, std::vector<std::string>> entities; // by name
        for (auto field : document["subEntities"].get_object()) {
            simdjson::ondemand::object entity = field.value().get_object();
            const std::string text(entity.raw_json().value());
            entity.reset();
            entities[std::string(std::string_view(entity["name"]))].push_back(text);
        }
        const auto refersTo = [](const std::string& entity, const std::string& property, const std::string& id) {
            const size_t at = entity.find(quote(property));
            return at != std::string::npos && entity.substr(at, 120).find(quote(id)) != std::string::npos;
        };
        const std::string inner = entities.at("Inner").front();
        check(refersTo(inner, "m_RoomLeft", "00000000000000a2") && refersTo(inner, "m_RoomRight", "00000000000000a1"),
            "a gate should have the room on its +y side on its left: " + inner);
        const std::string outer = entities.at("Outer").front();
        check(outer.find("m_RoomLeft") != std::string::npos && refersTo(outer, "m_RoomRight", "00000000000000a2"),
            "a gate to no room should have the outside room on that side: " + outer);
        check(entities.at("Nowhere").front().find("m_RoomLeft") == std::string::npos &&
                std::ranges::any_of(result.warnings,
                    [](const std::string& warning) {
                        return warning.find("1 of the scene's 3 gates") != std::string::npos;
                    }),
            "a gate inside one room should have no rooms, with a warning");
        check(inner.find("m_vLeftFadeAngles") != std::string::npos &&
                inner.find("m_fRightFadeLength") != std::string::npos,
            "a gate should fade as the gates of the game's levels do: " + inner);
        // The rooms of 007 First Light's gates are on either side.
        std::swap(scene.gates.front().left, scene.gates.front().right);
        scene.gates.front().left = {"00000000000000a1", 0.0f, 30.0f, 7.5f};
        scene.gates.front().right = {"00000000000000a2", 0.0f, 30.0f, 2.5f};
        const auto innerGate = [&scene, &resources] {
            const std::string brick = GlacierBrick::build(scene, resources, "Test").json;
            const size_t start = brick.find(quote("00000000000000b1") + ":");
            return brick.substr(start, brick.find("\"subsets\"", start) - start);
        };
        const std::string kept = innerGate();
        check(refersTo(kept, "m_RoomLeft", "00000000000000a1") && refersTo(kept, "m_RoomRight", "00000000000000a2"),
            "a gate should keep the rooms that a HITMAN 3 scene says: " + kept);
        scene.turnGates = true;
        const std::string turned = innerGate();
        check(refersTo(turned, "m_RoomLeft", "00000000000000a2") &&
                refersTo(turned, "m_RoomRight", "00000000000000a1") &&
                turned.find(R"("m_fLeftFadeLength":{"type":"float32","value":2.5})") != std::string::npos,
            "a gate with its left room on its -y side should be turned, with its fades: " + turned);
        std::swap(scene.gates.front().left, scene.gates.front().right);
        check(innerGate() == turned, "a gate with its left room on its +y side should stay");

        check(entities.at("South").front().find("m_bCSMRoom") != std::string::npos, "the sun should reach into rooms");

        const std::vector<std::string>& tiles = entities.at("Tile");
        check(tiles.size() == 3 && entities.at("Far").size() == 1,
            "the ground should be outside and in the rooms near it");
        check(std::ranges::count_if(tiles,
                  [](const std::string& text) { return text.find("m_CollisionResourceID") != std::string::npos; }) == 1,
            "the ground should have its collision once");
        check(std::ranges::any_of(
                  tiles, [&](const std::string& text) { return refersTo(text, "m_eidParent", "00000000000000a1"); }),
            "the ground should be in a room near it");

        const std::string light = entities.at("Lamp").front();
        check(refersTo(light, "m_eidParent", "00000000000000a2") && light.find("LT_SPOT") != std::string::npos &&
                light.find(R"("position":{"x":1,"y":1,"z":3})") != std::string::npos,
            "a lamp should be in the room it is in: " + light);
        const std::vector<std::string>& outdoors = entities.at("Outdoor");
        check(outdoors.size() == 2 &&
                refersTo(outdoors[0], "m_eidParent", "00000000000000a1") !=
                    refersTo(outdoors[1], "m_eidParent", "00000000000000a1"),
            "a spotlight outside that shines into a room should light both");
        check(!entities.contains("Hidden") && !entities.contains("Own Sun") && !entities.contains("Special"),
            "hidden, directional and special lights should be left out");
    }

    void testGlacierTextures() {
        // LZ4 blocks: runs, long matches, what doesn't compress, and nothing at all.
        std::vector<std::vector<uint8_t>> blocks{{}, {7}, std::vector<uint8_t>(70000, 3)};
        std::vector<uint8_t> noise;
        uint32_t state = 1;
        for (int index = 0; index < 5000; ++index) {
            state = state * 1664525 + 1013904223;
            noise.push_back(static_cast<uint8_t>(state >> 24));
        }
        blocks.push_back(noise);
        noise.insert(noise.end(), noise.begin(), noise.end() - 1000);
        blocks.push_back(noise);
        for (const std::vector<uint8_t>& block : blocks) {
            const std::vector<uint8_t> compressed = GlacierTexture::compressLz4(block);
            check(GlacierTexture::decompressLz4(compressed.data(), compressed.size(), block.size()) == block,
                "an LZ4 block of " + std::to_string(block.size()) + " bytes did not round trip");
        }
        check(GlacierTexture::compressLz4(blocks[2]).size() < 1000, "a run should compress");
        const std::vector<uint8_t> beforeStart{0x10, 0xAA, 0x05, 0x00};
        bool refused = false;
        try {
            GlacierTexture::decompressLz4(beforeStart.data(), beforeStart.size(), 100);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        check(refused, "an LZ4 match from before the start should be refused");

        // Left half opaque red, right half clear green.
        GlacierTexture::Image image{64, 32, {}};
        for (uint32_t y = 0; y < image.height; ++y) {
            for (uint32_t x = 0; x < image.width; ++x) {
                const std::array<uint8_t, 4> pixel =
                    x < 32 ? std::array<uint8_t, 4>{255, 0, 0, 255} : std::array<uint8_t, 4>{0, 255, 0, 0};
                image.rgba.insert(image.rgba.end(), pixel.begin(), pixel.end());
            }
        }
        const GlacierTexture::Texture texture = GlacierTexture::encode(image, GlacierTexture::Format::BC3, true);
        check(texture.mips.size() == 7, "a 64 by 32 texture should have 7 images");
        const GlacierTexture::Resource resource = GlacierTexture::write(texture);
        GlacierTexture::Texture read = GlacierTexture::read(resource.text, resource.texd, false);
        check(read.width == 64 && read.height == 32 && read.format == texture.format && read.mips == texture.mips,
            "a texture did not round trip");
        GlacierTexture::limitSize(read, 16);
        check(read.width == 16 && read.height == 8 && read.mips.size() == 5, "the large images should be left out");
        const GlacierTexture::Image decoded = GlacierTexture::decode(read);
        check(decoded.width == 16 && decoded.rgba.size() == 16 * 8 * 4, "the decoded image has the wrong size");
        check(decoded.rgba[0] > 250 && decoded.rgba[1] < 5 && decoded.rgba[3] > 250, "the left should be opaque red");
        const size_t last = decoded.rgba.size() - 4;
        check(decoded.rgba[last] < 5 && decoded.rgba[last + 1] > 250 && decoded.rgba[last + 3] < 5,
            "the right should be clear green");

        const GlacierTexture::Image normals =
            GlacierTexture::decode(GlacierTexture::encode(image, GlacierTexture::Format::BC5, false));
        const size_t right = (static_cast<size_t>(normals.width) - 1) * 4;
        check(normals.rgba[0] == 255 && normals.rgba[1] == 0 && normals.rgba[right] == 0 &&
                normals.rgba[right + 1] == 255,
            "a BC5 texture should keep red and green");

        // A BC7 block of mode 6 whose two ends are the same colour: 7 bits a channel and a shared lowest bit.
        std::array<uint8_t, 16> block{};
        size_t at = 0;
        const auto put = [&](const uint32_t value, const int bits) {
            for (int bit = 0; bit < bits; ++bit, ++at) {
                block[at / 8] = static_cast<uint8_t>(block[at / 8] | ((value >> bit & 1) << (at % 8)));
            }
        };
        put(1 << 6, 7);
        for (const uint32_t channel : {100u, 50u, 25u, 127u}) {
            put(channel, 7);
            put(channel, 7);
        }
        put(3, 2);
        GlacierTexture::Texture bc7;
        bc7.width = bc7.height = 4;
        bc7.format = static_cast<uint16_t>(GlacierTexture::Format::BC7);
        bc7.mips = {{block.begin(), block.end()}};
        const GlacierTexture::Image plain = GlacierTexture::decode(bc7);
        for (size_t pixel = 0; pixel < 16; ++pixel) {
            check(plain.rgba[pixel * 4] == 201 && plain.rgba[pixel * 4 + 1] == 101 && plain.rgba[pixel * 4 + 2] == 51 &&
                    plain.rgba[pixel * 4 + 3] == 255,
                "a plain BC7 block was decoded wrongly");
        }
    }

    // The paint of vehicles, whose textures are masks and whose colors are numbers.
    void testVehicleMaterials() {
        using GlacierMaterial::VehiclePaint;
        GlacierMaterial::Material car;
        car.flags = GlacierMaterial::Material::flagLighting;
        for (const std::string name : {"maptexture2d_01", "maptexture2d_02", "maptexture2d_03", "maptexture2d_04"}) {
            car.properties[name].textures = {name};
        }
        car.properties["maptexture2dnormal_01"].textures = {"NORMAL"};
        car.properties["maptexture2dnormal_01"].isNormalMap = true;
        const auto color = [&car](const std::string& index, const float red, const float green, const float blue) {
            car.properties["constantcolorrgb_" + index + "_value"].values = {red, green, blue};
        };
        const auto number = [&car](const std::string& index, const float value) {
            car.properties["constantvector1d_" + index + "_value"].values = {value};
        };
        check(!GlacierMaterial::surfaceOf(car).vehiclePaint, "a material without paint is no vehicle");
        GlacierMaterial::Material truck = car;
        car.properties["lod_speccolor"].values = {0.1f};
        color("01", 1, 0, 0); // red paint
        color("20", 0, 0, 1); // with a blue stripe
        color("19", 0, 0, 0);
        color("18", 0, 0, 0);
        color("25", 0, 0, 0);
        color("02", 1, 1, 1); // chrome
        color("06", 1, 1, 1); // reflects all light
        color("09", 0, 1, 0); // green dirt
        number("05", 0.5f);
        number("01", 0.9f);
        number("02", 0.6f);
        const GlacierMaterial::Surface sedan = GlacierMaterial::surfaceOf(car);
        check(sedan.vehiclePaint && sedan.vehiclePaint->kind == VehiclePaint::Kind::Car && sedan.normal == "NORMAL" &&
                sedan.diffuse.empty() && sedan.vehiclePaint->wear == "maptexture2d_01" &&
                sedan.vehiclePaint->parts == "maptexture2d_03" && sedan.vehiclePaint->livery == "maptexture2d_04",
            "a car's textures were read wrongly");
        constexpr VehiclePaint::Texel lit{0, 0, 0, 1};
        constexpr VehiclePaint::Texel none{0, 0, 0, 0};
        constexpr VehiclePaint::Texel red{1, 0, 0, 0};
        const auto paint = sedan.vehiclePaint->at(lit, red, none, {1, 1, 0, 0}, none);
        checkNear(paint.color[0], 0.5f); // whatever is in its masks
        checkNear(paint.color[1], 0);
        checkNear(paint.color[2], 0);
        checkNear(paint.gloss, 0.9f);
        checkNear(sedan.vehiclePaint->at(lit, red, red, none, none).color[2], 1);
        const auto chrome = sedan.vehiclePaint->at(lit, {0, 1, 0, 0}, red, none, none);
        checkNear(chrome.color[1], 1);
        checkNear(chrome.specular[0], 1);
        checkNear(chrome.gloss, 0.6f);
        number("10", 1); // dirty everywhere that its texture is
        const auto dirty = GlacierMaterial::surfaceOf(car).vehiclePaint->at(lit, red, none, {1, 1, 0, 0}, none);
        checkNear(dirty.color[0], 0);
        checkNear(dirty.color[1], 1);
        checkNear(dirty.specular[0], 0.033f);

        truck.properties["boxmap_01_scale"].values = {1, 1, 1};
        truck.properties["constantvector3d_01_value"].values = {0, 0, 1};
        car = std::move(truck);
        color("01", 0, 1, 0);
        color("10", 1, 1, 1);
        color("11", 0, 0, 0);
        for (const std::string index : {"05", "11", "13", "15", "16", "17", "20", "27"}) {
            number(index, 1);
        }
        number("12", 0);
        number("18", 0);
        const GlacierMaterial::Surface van = GlacierMaterial::surfaceOf(car);
        check(van.vehiclePaint && van.vehiclePaint->kind == VehiclePaint::Kind::Vehicle &&
                van.vehiclePaint->hasSecondPaint && van.vehiclePaint->livery.empty() &&
                van.vehiclePaint->smudges == "maptexture2d_04",
            "a truck's textures were read wrongly");
        // An edge is lighter than what is even.
        const auto even = van.vehiclePaint->at(lit, red, none, none, none);
        checkNear(even.color[0], 0);
        checkNear(even.color[1], 0.21f);
        check(van.vehiclePaint->at({0.5f, 0, 0, 1}, red, none, none, none).color[1] > even.color[1],
            "an edge should be lighter");
        checkNear(van.vehiclePaint->at(lit, {0.5f, 0, 0, 0}, none, none, none).color[0], 0.21f); // the second paint
        color("15", 0, 0, 1);
        const GlacierMaterial::Surface plane = GlacierMaterial::surfaceOf(car);
        check(plane.vehiclePaint && plane.vehiclePaint->kind == VehiclePaint::Kind::Aircraft &&
                !plane.vehiclePaint->hasSecondPaint,
            "an aircraft has a livery instead of a second paint");
        checkNear(plane.vehiclePaint->at(lit, red, none, none, none).color[2], 1);
        checkNear(plane.vehiclePaint->at(lit, red, red, none, none).color[1], 1);

        GlacierMaterial::Material seats;
        for (const std::string name : {"01", "02", "03"}) {
            seats.properties["maptexture2dcompoundnormal_" + name].textures = {name};
        }
        for (const std::string name : {"multiply_22_v2", "constantcolorrgb_05_value", "constantvector1d_09_value",
                 "constantvector1d_12_value", "constantvector1d_16_value"}) {
            seats.properties[name].values = {0.25f, 0.25f, 0.25f, 0.25f};
        }
        seats.properties["constantcolorrgb_01_value"].values = {1, 0.5f, 0};
        seats.properties["maptexture2d_01"].textures = {"BURNS"};
        const GlacierMaterial::Surface inside = GlacierMaterial::surfaceOf(seats);
        check(inside.vehicleInterior && inside.vehicleInterior->surface == "02" && inside.normal == "02" &&
                inside.diffuse.empty() && inside.vehicleInterior->color[1] == 0.5f &&
                inside.vehicleInterior->brightness == 0.25f,
            "the inside of a vehicle has the color of its numbers, not of its texture for burning");
    }

    void testGlacierMaterials() {
        // A First Light MATI: flags, the names and, after them, each property's name, size, kind and values.
        std::vector<uint8_t> mati(32);
        const auto put = [&](const auto value, const std::optional<size_t> at = std::nullopt) {
            const size_t offset = at.value_or(mati.size());
            mati.resize(std::max(mati.size(), offset + sizeof(value)));
            std::memcpy(mati.data() + offset, &value, sizeof(value));
        };
        const std::string names("\0mapTex_Basecolor\0mapTex_Normal\0BaseColor_Multiplier\0", 54);
        put(uint32_t{0x9214}, 0); // lit and cut out
        put(uint32_t{8}, 4);
        put(uint32_t{32}, 8);
        put(static_cast<uint32_t>(names.size()), 12);
        put(uint16_t{3}, 18);
        mati.insert(mati.end(), names.begin(), names.end());
        mati.resize((mati.size() + 3) / 4 * 4);
        const auto property = [&](const std::string& name, const uint32_t kind, const uint32_t first,
                                  const std::optional<uint32_t> second) {
            put(static_cast<uint16_t>(names.find(name) - 1));
            put(static_cast<uint16_t>(second ? 2 : 1));
            put(kind);
            put(first);
            if (second) {
                put(*second);
            }
        };
        property("mapTex_Basecolor", 0, 1, 1); // one color texture: reference 1
        property("mapTex_Normal", 0, 1 | 1 << 16, 0); // one normal map: reference 0
        property("BaseColor_Multiplier", 1, std::bit_cast<uint32_t>(0.25f), std::nullopt);
        const GlacierMaterial::Material material = GlacierMaterial::parseFirstLight(mati, {"NORMAL", "COLOR"});
        const GlacierMaterial::Surface surface = GlacierMaterial::surfaceOf(material);
        check(surface.isMetallic && surface.cutsOut && surface.blend == GlacierMaterial::Blend::None,
            "the material's kind was read wrongly");
        check(surface.diffuse == "COLOR" && surface.normal == "NORMAL" && surface.specular.empty(),
            "the material's textures were read wrongly");
        checkNear(surface.brightness, 0.25f);
        check(surface.minGloss == GlacierMaterial::plainGloss && surface.maxGloss == GlacierMaterial::plainGloss,
            "a surface without a specular texture should be matte, not a mirror");
        check(GlacierMaterial::layersOf(material).empty(), "a plain material has no layers");
        // The marble of statues: its textures are masks, and its color a number.
        GlacierMaterial::Material statue;
        statue.flags = GlacierMaterial::Material::flagLighting;
        statue.drawClass = 8;
        for (const std::string name : {"maptexture2d_01", "maptexture2d_02", "maptexture2d_03"}) {
            statue.properties[name].textures = {name};
        }
        statue.properties["maptexture2dnormal_01"].textures = {"NORMAL"};
        statue.properties["maptexture2dnormal_01"].isNormalMap = true;
        statue.properties["gm_mtransform2d_01"].values = {4, 0, 0, 0, 0, 4, 0, 1};
        const GlacierMaterial::Surface unlike = GlacierMaterial::surfaceOf(statue);
        check(!unlike.marble && unlike.diffuse == "maptexture2d_01", "a material without dirt is no marble");
        statue.properties["dirtammount"].values = {0.5f};
        statue.properties["dirtcolor"].values = {1, 0, 0};
        statue.properties["basecolor"].values = {0.4f};
        statue.properties["dirtroughness"].values = {1};
        statue.properties["roughnessgrease"].values = {0.25f};
        const GlacierMaterial::Surface carved = GlacierMaterial::surfaceOf(statue);
        check(carved.marble && carved.marble->veins == "maptexture2d_01" && carved.marble->mask == "maptexture2d_02" &&
                carved.marble->roughness == "maptexture2d_03" && carved.normal == "NORMAL",
            "a statue's textures were read wrongly");
        check(carved.diffuse.empty() && carved.transform[0] == 1 && carved.marble->transform[0] == 4,
            "only the marble of a statue repeats");
        const auto clean = carved.marble->at({1, 0, 1, 1}, {0, 1, 0, 1}, {0, 0, 0, 1});
        checkNear(clean.color[0], 0.8f);
        checkNear(clean.color[1], clean.color[0]);
        checkNear(clean.color[2], clean.color[0]); // whatever the blue of the veins
        checkNear(clean.specular, 1);
        checkNear(clean.roughness, 0);
        const auto dirty = carved.marble->at({1, 1, 1, 1}, {1, 0, 0, 1}, {0, 0, 0, 1});
        checkNear(dirty.color[0], 0.8f);
        checkNear(dirty.color[1], 0.4f);
        checkNear(dirty.roughness, 0.5f);
        checkNear(carved.marble->at({1, 1, 1, 1}, {1, 0, 1, 1}, {1, 0, 0, 1}).roughness, 0.25f);
        testVehicleMaterials();
        const auto stateOf = [](const std::string& mati) {
            return GlacierMaterial::hitmanRenderState({mati.begin(), mati.end()});
        };
        const std::string leaf("TwoSided"
                               "LLUC\0\0\0\0"
                               "ANEB\0\0\0\0",
            24);
        const std::string pane("DontCare"
                               "LLUC\0\0\0\0"
                               "ANEB\1\0\0\0",
            24);
        check(stateOf(leaf).isTwoSided && !stateOf(leaf).isBlended, "a leaf is drawn from both sides");
        check(!stateOf(pane).isTwoSided && stateOf(pane).isBlended, "glass is blended with what is behind it");
        check(!stateOf(pane.substr(0, 20)).isBlended && !stateOf("").isTwoSided, "a cut short MATI is neither");
        for (size_t size = 0; size < mati.size(); ++size) {
            try {
                GlacierMaterial::parseFirstLight({mati.begin(), mati.begin() + static_cast<std::ptrdiff_t>(size)}, {});
                check(false, "a MATI cut short should be refused");
            } catch (const std::runtime_error& error) {
                check(std::string(error.what()).find("MATI") != std::string::npos, error.what());
            }
        }

        const GlacierMaterial::HitmanMaterial cutOut =
            GlacierMaterial::hitmanMaterial("Test", surface, {"DIFFUSE", "NORMAL", "SPECULAR", "EMISSIVE"});
        check(cutOut.references.size() == 5 && cutOut.references[0].first == "NORMAL" &&
                cutOut.references[1].first == "SPECULAR" && cutOut.references[2].first == "DIFFUSE",
            "a HITMAN 3 material should reference its textures by their TXID");
        // NavKit reads the HITMAN 3 materials that it writes.
        const GlacierMaterial::Material readBack =
            GlacierMaterial::parseHitman(cutOut.data, {"NORMAL", "SPECULAR", "DIFFUSE", "EMISSIVE"});
        check(readBack.cutsOut() && (readBack.flags & GlacierMaterial::Material::flagLighting) != 0 &&
                readBack.find("mapTexture2D_01")->textures.front() == "DIFFUSE" &&
                !readBack.find("mapTexture2D_01")->isNormalMap &&
                readBack.find("mapTexture2DNormal_01")->textures.front() == "NORMAL" &&
                readBack.find("mapTexture2DNormal_01")->isNormalMap,
            "a HITMAN 3 material's textures were read wrongly");
        checkNear(readBack.number("ConstantVector1D_01_Value", 0), surface.brightness);
        check(readBack.find("Diffuse_Color_01_Value")->values.size() == 3, "a color has three numbers");
        for (size_t size = 0; size < cutOut.data.size(); size += 4) {
            try {
                GlacierMaterial::parseHitman(
                    {cutOut.data.begin(), cutOut.data.begin() + static_cast<std::ptrdiff_t>(size)}, {});
                check(false, "a HITMAN 3 MATI cut short should be refused");
            } catch (const std::runtime_error& error) {
                check(std::string(error.what()).find("MATI") != std::string::npos, error.what());
            }
        }
        GlacierMaterial::Surface solid = surface;
        solid.cutsOut = false;
        check(GlacierMaterial::hitmanMaterial("Test", solid, {"D", "N", "S", "E"}).references != cutOut.references,
            "a cut-out material should have a shader of its own");

        // What is drawn over what is behind it, by the material's class and whether it is lit.
        const auto kindOf = [](const uint32_t flags, const uint32_t drawClass, const float blur = 0) {
            GlacierMaterial::Material other;
            other.flags = flags;
            other.drawClass = drawClass;
            other.decalParts = GlacierMaterial::Surface::decalColor | GlacierMaterial::Surface::decalGloss;
            other.properties["maptex_basecolor"].textures = {"COLOR"};
            other.properties["maptex_emissive"].textures = {"GLOW"};
            other.properties["emissive_intensity"].values = {20};
            other.properties["alpha_scale"].values = {0.75f};
            other.properties["blur_scale"].values = {blur};
            return GlacierMaterial::surfaceOf(other);
        };
        using GlacierMaterial::Blend;
        const uint32_t lit = GlacierMaterial::Material::flagLighting;
        check(kindOf(lit, 0x08).blend == Blend::None && kindOf(lit, 0x10).blend == Blend::Decal &&
                kindOf(0, 0x0A).blend == Blend::Translucent && kindOf(0, 0x0C).blend == Blend::Additive &&
                kindOf(GlacierMaterial::Material::flagRefraction, 0x08).blend == Blend::Translucent,
            "the material's class was read wrongly");
        check(kindOf(GlacierMaterial::Material::flagRefraction, 0x08, 1.65f).blend == Blend::Translucent &&
                kindOf(GlacierMaterial::Material::flagRefraction, 0x08, 4.0f).blend == Blend::None,
            "frosted plastic that hides what is behind it should be opaque");
        const auto onlyLights = [](const uint32_t flags, const uint32_t drawClass) {
            GlacierMaterial::Material effect;
            effect.flags = flags;
            effect.drawClass = drawClass;
            return GlacierMaterial::isLightEffect(effect);
        };
        check(onlyLights(0, 0x0C) && !onlyLights(lit, 0x0C) && !onlyLights(0, 0x08) && !onlyLights(0, 0x0A),
            "only what is added and not lit is a light effect");
        checkNear(kindOf(0, 0x0A).opacity, 0.75f);
        checkNear(kindOf(lit, 0x08).emissivePower, 20);
        // Where the file says which shader it uses, its flags and its class.
        const auto headerOf = [&](const GlacierMaterial::Surface& drawn) {
            const GlacierMaterial::HitmanMaterial written =
                GlacierMaterial::hitmanMaterial("Test", drawn, {"DIFFUSE", "NORMAL", "SPECULAR", "EMISSIVE"});
            uint32_t header = 0;
            std::memcpy(&header, written.data.data(), sizeof(header));
            std::array<uint32_t, 4> fields{};
            std::memcpy(fields.data(), written.data.data() + header, sizeof(fields));
            return std::pair(written.references.at(fields[1]), fields[3]);
        };
        const auto plain = headerOf(solid);
        const auto glow = headerOf(kindOf(lit, 0x08));
        const auto decal = headerOf(kindOf(lit, 0x10));
        const auto glass = headerOf(kindOf(0, 0x0A));
        const auto light = headerOf(kindOf(0, 0x0C));
        check(plain.first.second == "1F" && glow.first.second == "1F" && glass.first.second == "1F",
            "a HITMAN 3 material should say which of its references is its shader");
        check(plain.first != glow.first && glow.first == decal.first && glow.first == light.first &&
                glass.first != glow.first && glass.first != plain.first,
            "a HITMAN 3 material should have the shader for how it is drawn");
        check(plain.second == 0x408 && glow.second == 0x409 && decal.second == 0x421 && glass.second == 0x40A &&
                light.second == 0x40C,
            "a HITMAN 3 material should have the class for how it is drawn");
        const std::string meta = GlacierBrick::referencingMetaJson(
            "[assembly:/x.mi].pc_mi", "MATI", cutOut.data.size(), 0xFFFFFFFF, cutOut.references);
        check(meta.find(R"("hash_reference_table_size":49)") != std::string::npos,
            "five references take 4 + 5 * 9 bytes: " + meta);
        const auto hasStoredSize = [](const std::string& type, const std::string& size) {
            return GlacierBrick::referencingMetaJson("[assembly:/x].pc_x", type, 100, 50, {})
                       .find(R"("hash_size":)" + size + ",") != std::string::npos;
        };
        check(hasStoredSize("MATI", "2147483748") && hasStoredSize("TEXT", "2147483648") && hasStoredSize("TEXD", "0"),
            "a TEXD should be stored as it is, as HITMAN 3 streams it from the package");
    }

    void testJsonSceneRecordRoundTrips() {
        Json::Gate gate{"gate-id", "gate-name", {1.0f, 2.0f, 3.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {4.0f, 5.0f, 6.0f},
            {7.0f, 8.0f, 9.0f}};
        std::ostringstream gateJson;
        gate.writeJson(gateJson);
        const Json::Gate parsedGate = readJsonObject<Json::Gate>(
            gateJson.str(), [](Json::Gate& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(parsedGate.id == gate.id && parsedGate.name == gate.name, "gate identity did not round trip");
        checkNear(parsedGate.position.z, 3.0f);
        checkNear(parsedGate.bboxCenter.y, 5.0f);
        checkNear(parsedGate.bboxHalfSize.z, 9.0f);

        Json::Room room{"room-id", "room-name", {10.0f, 11.0f, 12.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {"SVector3", {-1.0f, -2.0f, -3.0f}}, {"SVector3", {4.0f, 5.0f, 6.0f}}};
        std::ostringstream roomJson;
        room.writeJson(roomJson);
        const Json::Room parsedRoom = readJsonObject<Json::Room>(
            roomJson.str(), [](Json::Room& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(parsedRoom.id == room.id && parsedRoom.name == room.name, "room identity did not round trip");
        checkNear(parsedRoom.roomExtentMin.data.x, -1.0f);
        checkNear(parsedRoom.roomExtentMax.data.z, 6.0f);

        Json::AiArea area{"area-id", "area-name", {0.0f, 0.0f, 0.0f, 1.0f},
            Json::Parent{"parent-type", {"parent-id", "parent-name", "source", "type"}}};
        area.logicalParents = {"logical-a", "logical-b"};
        area.areaVolumeNames = {"volume-a"};
        std::ostringstream areaJson;
        area.writeJson(areaJson);
        const Json::AiArea parsedArea = readJsonObject<Json::AiArea>(
            areaJson.str(), [](Json::AiArea& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(parsedArea.id == area.id && parsedArea.name == area.name, "AI area identity did not round trip");
        check(parsedArea.logicalParents == area.logicalParents, "AI area logical parents did not round trip");
        check(parsedArea.areaVolumeNames == area.areaVolumeNames, "AI area volume names did not round trip");
        check(parsedArea.parent.type == "parent-type" && parsedArea.parent.data.source == "source",
            "AI area parent metadata did not round trip");

        Json::VolumeSphere sphere{
            "sphere-id", "sphere-name", {3.0f, 2.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {"SRadius", 6.5f}};
        std::ostringstream sphereJson;
        sphere.writeJson(sphereJson);
        const Json::VolumeSphere parsedSphere = readJsonObject<Json::VolumeSphere>(sphereJson.str(),
            [](Json::VolumeSphere& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(parsedSphere.id == sphere.id && parsedSphere.name == sphere.name,
            "volume sphere identity did not round trip");
        check(parsedSphere.radius.type == "SRadius", "volume sphere radius type did not round trip");
        checkNear(parsedSphere.radius.data, 6.5f);
    }

    void testJsonCrowdRoundTrip() {
        const std::string editorJson =
            R"({"id":"crowd-id","name":"Crowd","tblu":"00AB",)"
            R"("transform":{"x":{"x":0,"y":1,"z":0},"y":{"x":-1,"y":0,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":-6.5,"y":-27.5,"z":1}},"globalSize":{"x":17,"y":17.25,"z":2},"cellSize":0.45,)"
            R"("navMeshShrink":0.5,"generatorOffset":0.25,"smoothenExitFlows":false,"flowCandidates":"SPAWNED_ON_FLOW",)"
            R"("exclusionBoxes":[3,7],"inclusionBoxes":[],"panicOnlyBoxes":[1],"flowBoxes":[0],)"
            R"("flowBoxesTwoWay":[2],)"
            R"("groupBoxes":[{"id":"group-id","name":"Group","position":{"x":-6.5,"y":-27.5,"z":0},)"
            R"("rotation":{"x":0,"y":0,"z":0,"w":1},"scale":{"type":"SVector3","data":{"x":5,"y":6,"z":1}},)"
            R"("groupSize":{"type":"uint32","data":4}}],)"
            R"("exclusionSpheres":[5],"exclusionShapes":[0,2],"inclusionShapes":[],"panicOnlyShapes":[1],)"
            R"("teleports":[{"id":"tp-id","name":"Teleport","exitZone":{"id":"exit-id","name":"Exit",)"
            R"("position":{"x":1.5,"y":-32,"z":0},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":0.9,"y":8,"z":2}}},"enterZone":null,)"
            R"("exitActionAmbient":"STAY","exitActionScared":"LEAVE_CROWD"}],)"
            R"("splineFlows":[{"id":"spline-id","name":"Spline","transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},)"
            R"("z":{"x":0,"y":0,"z":1},"t":{"x":0,"y":0,"z":0}},"flowWidth":1.5,)"
            R"("lengthTessellation":8.0,"widthTessellation":0.25,"extrusionHeight":4.5,"closed":true,"points":[{"x":1,"y":2,"z":3}]}]})";
        const auto readCrowd = [](Json::Crowd& value, simdjson::ondemand::object object) { value.readJson(object); };
        const Json::Crowd crowd = readJsonObject<Json::Crowd>(editorJson, readCrowd);
        std::ostringstream savedJson;
        crowd.writeJson(savedJson);
        const Json::Crowd parsed = readJsonObject<Json::Crowd>(savedJson.str(), readCrowd);

        for (const Json::Crowd* c : {&crowd, &parsed}) {
            check(c->groupBoxes.size() == 1 && c->groupBoxes[0].groupSize == 4,
                "crowd group box size should be read from its type/data wrapper");
            check(c->teleports.size() == 1 && c->teleports[0].exitZone && !c->teleports[0].enterZone,
                "a null teleport zone should parse as unset");
        }

        check(parsed.id == "crowd-id" && parsed.name == "Crowd" && parsed.tblu == "00AB",
            "crowd identity did not round trip");
        checkNear(parsed.transform.x.y, 1.0f);
        checkNear(parsed.transform.y.x, -1.0f);
        checkNear(parsed.transform.t.y, -27.5f);
        checkNear(parsed.globalSize.y, 17.25f);
        checkNear(parsed.navMeshShrink, 0.5f);
        check(!parsed.smoothenExitFlows, "crowd smoothing flag did not round trip");
        check(parsed.exclusionBoxIndices == std::vector<size_t>{3, 7} && parsed.inclusionBoxIndices.empty() &&
                parsed.panicOnlyBoxIndices == std::vector<size_t>{1} &&
                parsed.flowBoxIndices == std::vector<size_t>{0} &&
                parsed.flowBoxTwoWayIndices == std::vector<size_t>{2},
            "crowd box indices did not round trip");
        check(parsed.exclusionSphereIndices == std::vector<size_t>{5}, "crowd sphere indices did not round trip");
        check(parsed.exclusionShapeIndices == std::vector<size_t>{0, 2} && parsed.inclusionShapeIndices.empty() &&
                parsed.panicOnlyShapeIndices == std::vector<size_t>{1},
            "crowd shape indices did not round trip");
        checkNear(parsed.groupBoxes[0].position.x, -6.5f);
        checkNear(parsed.groupBoxes[0].scale.data.y, 6.0f);
        check(
            parsed.flowCandidates == ECrowdFlowCandidates::SPAWNED_ON_FLOW, "crowd flow candidates did not round trip");
        checkNear(parsed.splineFlows[0].extrusionHeight, 4.5f);
        checkNear(parsed.teleports[0].exitZone->position.y, -32.0f);
        checkNear(parsed.teleports[0].exitZone->scale.data.y, 8.0f);
        check(parsed.teleports[0].exitActionAmbient == TeleportActionType::STAY &&
                parsed.teleports[0].exitActionScared == TeleportActionType::LEAVE_CROWD,
            "crowd teleport actions did not round trip");
        checkNear(parsed.splineFlows[0].lengthTessellation, 8.0f);
        checkNear(parsed.splineFlows[0].widthTessellation, 0.25f);
        check(
            parsed.splineFlows.size() == 1 && parsed.splineFlows[0].closed && parsed.splineFlows[0].points.size() == 1,
            "crowd spline flows did not round trip");
        check(savedJson.str().find(R"("enterZone":null)") != std::string::npos,
            "an unset teleport zone should be written as null");
        check(savedJson.str().find(R"("exclusionBoxes":[3,7])") != std::string::npos,
            "crowd volume indices should be written as an index array");
    }

    std::string absolutionCrowdJson(const std::string& id, const std::string& volumes) {
        return R"({"id":")" + id +
            R"(","name":"Market",)"
            R"("transform":{"x":{"x":0,"y":1,"z":0},"y":{"x":-1,"y":0,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":10,"y":20,"z":1}},"globalSize":{"x":40,"y":30,"z":4},"cellSize":0.5,"navMeshShrink":0,)"
            R"("generatorOffset":1,"smoothenExitFlows":true,"flowCandidates":"EVERYONE",)" +
            volumes +
            R"(,"inclusionBoxes":[],"panicOnlyBoxes":[],"flowBoxes":[],"flowBoxesTwoWay":[],"exclusionShapes":[],)"
            R"("inclusionShapes":[],"panicOnlyShapes":[],"splineFlows":[],)"
            R"("teleports":[{"id":"00000000000000e1","name":"Door","exitZone":{"id":"00000000000000e2","name":"Zone",)"
            R"("position":{"x":1,"y":2,"z":3},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":1,"y":2,"z":3}}},"enterZone":null,)"
            R"("exitActionAmbient":"STAY","exitActionScared":"LEAVE_CROWD"}],)"
            R"("groupBoxes":[{"id":"00000000000000e3","name":"Stall","position":{"x":5,"y":6,"z":7},)"
            R"("rotation":{"x":0,"y":0,"z":0,"w":1},"scale":{"type":"SVector3","data":{"x":3,"y":4,"z":5}},)"
            R"("groupSize":{"type":"uint32","data":25}}],"crowdSize":100,"idleRate":0.25,)"
            R"("actorTemplates":[{"id":"a1","name":"CHAR_1","isMale":true},{"id":"a2","name":"CHAR_2","isMale":true},)"
            R"({"id":"a3","name":"CHAR_3","isMale":false}]})";
    }

    Json::Crowd readCrowdJson(const std::string& json) {
        return readJsonObject<Json::Crowd>(
            json, [](Json::Crowd& value, simdjson::ondemand::object object) { value.readJson(object); });
    }

    void testAbsolutionCrowds() {
        const std::string volumes = R"("exclusionBoxes":[1],"exclusionSpheres":[0])";
        const Json::Crowd loaded = readCrowdJson(absolutionCrowdJson("00000000000000c1", volumes));
        std::ostringstream saved;
        loaded.writeJson(saved);
        const Json::Crowd crowd = readCrowdJson(saved.str());
        check(crowd.crowdSize == 100 && crowd.idleRate == 0.25f && crowd.actorTemplates.size() == 3 &&
                crowd.actorTemplates[1].isMale && !crowd.actorTemplates[2].isMale,
            "what only an Absolution crowd has should round trip: " + saved.str());

        // Two parts of a mission that have other boxes before the crowd's own.
        const auto part = [&](const std::string& boxes, const std::string& crowds) {
            const auto box = [](const char id) {
                return std::string(R"({"id":")") + id +
                    R"(","name":"Box","position":{"x":0,"y":0,"z":0},)"
                    R"("rotation":{"x":0,"y":0,"z":0,"w":1},"scale":{"type":"SVector3","data":{"x":1,"y":1,"z":1}}})";
            };
            std::string json = R"({"meshes":[],"crowds":[)" + crowds +
                R"(],"volumeSpheres":[{"id":"S","name":"S"}],)"
                R"("volumeBoxes":[)";
            for (const char id : boxes) {
                json += (json.back() == '[' ? "" : ",") + box(id);
            }
            return json + "]}";
        };
        const AbsolutionMission::Merged merged = AbsolutionMission::mergeScenes(
            {part("AB", absolutionCrowdJson("c1", volumes)),
                part("CDB", absolutionCrowdJson("c1", volumes) + "," + absolutionCrowdJson("c2", volumes))},
            {});
        simdjson::ondemand::parser parser;
        const simdjson::padded_string json(merged.json);
        simdjson::ondemand::document document = parser.iterate(json);
        const Json::Crowds crowds(document["crowds"].get_array().value());
        check(crowds.crowds.size() == 2 && crowds.crowds[0].exclusionBoxIndices == std::vector<size_t>{1} &&
                crowds.crowds[1].exclusionBoxIndices == std::vector<size_t>{3} &&
                crowds.crowds[1].exclusionSphereIndices == std::vector<size_t>{0},
            "a crowd should be in the mission once, with its own boxes: " + merged.json);

        // Those in no group are in one that is all over the crowd, below the others.
        GlacierBrick::Scene scene;
        scene.game = GlacierBrick::GAME_HM3;
        scene.crowds = {GlacierBrick::crowdWithEveryoneInGroups(crowd)};
        const std::vector<Json::CrowdGroupBox>& groups = scene.crowds[0].groupBoxes;
        check(groups.size() == 2 && groups[0].groupSize == 75 && groups[1].groupSize == 25,
            "a HITMAN 3 crowd should have as many people as Absolution's");
        checkNear(groups[0].position.y, 20.0f);
        checkNear(groups[0].scale.data.x, 40.0f);
        checkNear(std::abs(groups[0].rotation.z), std::sqrt(0.5f), 0.0001f);
        GlacierBrick::Resources resources;
        resources.crowdMaps = {"[assembly:/_pro/scenes/navkit/test/crowd.crmd].pc_crmd"};
        const GlacierBrick::Result brick = GlacierBrick::build(scene, resources, "Test");
        simdjson::dom::parser domParser;
        simdjson::dom::element root;
        check(domParser.parse(brick.json).get(root) == simdjson::SUCCESS, "the brick should be JSON");
        const simdjson::dom::element properties = root["subEntities"]["00000000000000c1"]["properties"];
        const auto count = [&](const std::string& name) { return properties[name]["value"].get_array().size(); };
        check(count("m_aCrowdGroupBoxes") == 2 && count("m_aCrowdTeleports") == 1 && count("m_aActorTemplates") == 16,
            "the crowd should have its groups, teleports and people: " + simdjson::minify(properties));
        const auto occurrences = [&](const std::string& text) {
            size_t found = 0;
            for (size_t at = brick.json.find(text); at != std::string::npos; at = brick.json.find(text, at + 1)) {
                ++found;
            }
            return found;
        };
        check(occurrences("crowd_casual_f_") > occurrences("crowd_casual_m_") / 4 &&
                occurrences("crowd_casual_m_") > occurrences("crowd_casual_f_"),
            "a crowd with more men than women should have more men");
        check(occurrences("crowd_casual_f_1.") == 0 && occurrences("crowd_casual_f_6_c.") == 0,
            "the people should be ones that HITMAN can have in a crowd");
        check(occurrences(R"("value":"LEAVE_CROWD")") == 1 && occurrences("zroomproxyentity.class].pc_entitytype") == 1,
            "the crowd should leave through its teleports and be drawn in the outside room");
        for (const simdjson::dom::element actor : properties["m_aActorTemplates"]["value"].get_array()) {
            const std::string id(actor.get_string().value());
            check(root["subEntities"][id]["properties"]["m_animationLibrary"].error() == simdjson::SUCCESS,
                "each of the people should have animations");
        }
        check(std::ranges::find(brick.gameResources,
                  std::string("[assembly:/_pro/design/gamecore/crowd.template?/crowd.entitytemplate].pc_entitytype")) !=
                brick.gameResources.end(),
            "the brick should say which of the game's own resources its crowd uses");
        check(std::ranges::none_of(brick.warnings,
                  [](const std::string& warning) { return warning.find("no actors") != std::string::npos; }),
            "a crowd with people should not be warned about");

        // HITMAN crashes when two crowds share their animations.
        Json::Crowd second = scene.crowds[0];
        second.id = "00000000000000c2";
        for (Json::CrowdGroupBox& group : second.groupBoxes) {
            group.id.clear();
        }
        second.teleports.clear();
        scene.crowds.push_back(second);
        resources.crowdMaps.push_back("[assembly:/_pro/scenes/navkit/test/crowd_2.crmd].pc_crmd");
        const GlacierBrick::Result two = GlacierBrick::build(scene, resources, "Test");
        check(domParser.parse(two.json).get(root) == simdjson::SUCCESS, "the brick with two crowds should be JSON");
        const auto animationsOf = [&](const char* const id) {
            std::set<std::string> animations;
            for (const simdjson::dom::element actor :
                root["subEntities"][id]["properties"]["m_aActorTemplates"]["value"].get_array()) {
                animations.insert(simdjson::minify(
                    root["subEntities"][actor.get_string().value()]["properties"]["m_animationLibrary"]["value"]));
            }
            return animations;
        };
        const std::set<std::string> first = animationsOf("00000000000000c1");
        const std::set<std::string> other = animationsOf("00000000000000c2");
        check(first.size() == 2 && other.size() == 2 &&
                std::ranges::none_of(first, [&](const std::string& id) { return other.contains(id); }),
            "each crowd should have its own animations for its men and women");
    }

    void testJsonVolumeShapeRoundTrip() {
        const std::string editorJson =
            R"({"id":"shape-id","name":"Shape","tblu":"00EF",)"
            R"("transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":2,"y":3,"z":4}},)"
            R"("points":[{"x":0,"y":0,"z":0},{"x":4,"y":0,"z":0},{"x":4,"y":4,"z":0}],)"
            R"("extrusionHeight":3,"flipSurfaceNormal":true,"closed":false})";
        const auto readShape = [](Json::VolumeShape& value, simdjson::ondemand::object object) {
            value.readJson(object);
        };
        const Json::VolumeShape shape = readJsonObject<Json::VolumeShape>(editorJson, readShape);
        std::ostringstream savedJson;
        shape.writeJson(savedJson);
        const Json::VolumeShape parsed = readJsonObject<Json::VolumeShape>(savedJson.str(), readShape);
        check(parsed.id == "shape-id" && parsed.name == "Shape" && parsed.tblu == "00EF",
            "volume shape identity did not round trip");
        checkNear(parsed.transform.t.z, 4.0f);
        check(parsed.points.size() == 3, "volume shape points did not round trip");
        checkNear(parsed.points[2].y, 4.0f);
        checkNear(parsed.extrusionHeight, 3.0f);
        check(
            parsed.flipSurfaceNormal && !parsed.closed, "volume shape normal flip and closed flag did not round trip");
    }

    void testJsonMaterialRecords() {
        Json::Mati material;
        material.hash = "mati-hash";
        material.diffuse = "diffuse-hash";
        material.normal = "normal-hash";
        material.specular = "specular-hash";
        std::ostringstream materialJson;
        material.writeJson(materialJson);
        const Json::Mati parsedMaterial = readJsonObject<Json::Mati>(materialJson.str(),
            [](Json::Mati& value, simdjson::ondemand::object object) { value.readJsonFromScene(object); });
        check(parsedMaterial.hash == material.hash && parsedMaterial.diffuse == material.diffuse,
            "material hashes did not round trip");
        check(parsedMaterial.normal == material.normal && parsedMaterial.specular == material.specular,
            "material texture records did not round trip");

        Json::PrimMati primitiveMaterial;
        primitiveMaterial.primHash = "primitive-hash";
        primitiveMaterial.matiHashes = {"mati-a", "mati-b"};
        std::ostringstream primitiveJson;
        primitiveMaterial.writeJson(primitiveJson);
        const Json::PrimMati parsedPrimitive = readJsonObject<Json::PrimMati>(primitiveJson.str(),
            [](Json::PrimMati& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(parsedPrimitive.primHash == primitiveMaterial.primHash, "primitive material hash did not round trip");
        check(parsedPrimitive.matiHashes == primitiveMaterial.matiHashes,
            "primitive material references did not round trip");
    }

    void testPathfindingBoxAggregation() {
        Scene& scene = Scene::getInstance();
        const Json::PfBox originalInclude = scene.includeBox;
        const std::vector<Json::PfBox> originalExclusions = scene.exclusionBoxes;
        Json::Entity firstInclude;
        firstInclude.id = "include-a";
        firstInclude.name = "first";
        firstInclude.position = {0.0f, 0.0f, 0.0f};
        firstInclude.scale = {"SVector3", {2.0f, 4.0f, 6.0f}};
        firstInclude.type.data = Json::PfBoxes::INCLUDE_TYPE;

        Json::Entity secondInclude = firstInclude;
        secondInclude.id = "include-b";
        secondInclude.position = {4.0f, 2.0f, -2.0f};
        secondInclude.scale.data = {2.0f, 2.0f, 2.0f};

        Json::Entity exclusion = firstInclude;
        exclusion.id = "exclude-a";
        exclusion.name = "exclude";
        exclusion.type.data = Json::PfBoxes::EXCLUDE_TYPE;

        const simdjson::padded_string emptyArray(std::string_view("[]"));
        simdjson::ondemand::parser parser;
        auto document = parser.iterate(emptyArray);
        Json::PfBoxes boxes{document.get_array().value()};
        boxes.entities = {firstInclude, secondInclude, exclusion};
        boxes.readPathfindingBBoxes();
        check(scene.includeBox.id == "include-a", "include aggregation should retain the first include identifier");
        checkNear(scene.includeBox.pos.x, 2.0f);
        checkNear(scene.includeBox.pos.y, 0.5f);
        checkNear(scene.includeBox.pos.z, 0.0f);
        checkNear(scene.includeBox.scale.x, 6.0f);
        checkNear(scene.includeBox.scale.y, 5.0f);
        checkNear(scene.includeBox.scale.z, 6.0f);
        check(scene.exclusionBoxes.size() == 1 && scene.exclusionBoxes.front().id == "exclude-a",
            "exclude boxes should be transferred to the scene");

        boxes.entities.clear();
        boxes.readPathfindingBBoxes();
        check(scene.includeBox.id == Json::PfBoxes::NO_INCLUDE_BOX_FOUND,
            "missing include box should create the documented fallback");
        checkNear(scene.includeBox.scale.x, 1000.0f);
        check(scene.exclusionBoxes.empty(), "reading an empty box list should clear old exclusions");
        scene.includeBox = originalInclude;
        scene.exclusionBoxes = originalExclusions;
    }

    void testRoomsAndVolumesLoadWithoutMapSpaceConfigs() {
        Scene& scene = Scene::getInstance();
        const std::vector<Json::MapSpaceConfig> originalConfigs = scene.mapSpaceConfigs;
        const std::vector<Json::VolumeSphere> originalSpheres = scene.volumeSpheres;
        const auto loadRoomsAndVolumes = [&scene](const std::string& mapSpaceConfigsField) {
            const std::string json =
                R"({"gates":[],"rooms":[],"aiAreaWorld":[],"aiArea":[],"volumeBoxes":[],)"
                R"("volumeSpheres":[{"id":"sphere-a","name":"Head Collision",)"
                R"("position":{"x":1.0,"y":2.0,"z":3.0},"rotation":{"x":0.0,"y":0.0,"z":0.0,"w":1.0},)"
                R"("radius":{"type":"float32","data":0.5}}])" +
                mapSpaceConfigsField + "}";
            const simdjson::padded_string input(json);
            simdjson::ondemand::parser parser;
            auto document = parser.iterate(input);
            const size_t errorsBefore = scene.getLoadErrors().size();
            bool errorCallbackCalled = false;
            scene.loadRoomsAndVolumes([&errorCallbackCalled] { errorCallbackCalled = true; }, document);
            check(!errorCallbackCalled, "loading rooms and volumes should not call the error callback");
            return scene.getLoadErrors().size() - errorsBefore;
        };

        check(loadRoomsAndVolumes(R"(,"mapSpaceConfigs":[{"id":"map-a","name":"MapSpaceConfig_00",)"
                                  R"("inclusions":{"type":"TArray<ZEntityReference>","data":["volume-a"]}}])") == 0,
            "a scene with map space configs should load without errors");
        check(scene.mapSpaceConfigs.size() == 1 && scene.mapSpaceConfigs.front().name == "MapSpaceConfig_00",
            "map space configs should be read");
        check(!scene.mapSpaceConfigs.front().bounds, "map space configs need not have bounds");

        check(loadRoomsAndVolumes(R"(,"mapSpaceConfigs":[{"id":"map-a","name":"MapSpaceConfig_SAT",)"
                                  R"("inclusions":{"type":"TArray<ZEntityReference>","data":["a","b"]},)"
                                  R"("bounds":{"min":{"x":-775,"y":-400.5},"max":{"x":300,"y":425}}}])") == 0,
            "a scene with map space bounds should load without errors");
        std::ostringstream written;
        scene.mapSpaceConfigs.front().writeJson(written);
        check(loadRoomsAndVolumes(R"(,"mapSpaceConfigs":[)" + written.str() + "]") == 0 &&
                scene.mapSpaceConfigs.size() == 1,
            "a saved map space config should load back");
        const Json::MapSpaceConfig& config = scene.mapSpaceConfigs.front();
        check(config.inclusions.data == std::vector<std::string>{"a", "b"}, "every inclusion should be saved");
        check(config.bounds && config.bounds->minX == -775 && config.bounds->minY == -400.5f &&
                config.bounds->maxX == 300 && config.bounds->maxY == 425,
            "map space bounds should be saved");

        // Scenes without a UI map (such as Hantu Port) have no mapSpaceConfigs field.
        check(loadRoomsAndVolumes("") == 0, "a scene without map space configs should load without errors");
        check(scene.volumeSpheres.size() == 1 && scene.volumeSpheres.front().id == "sphere-a",
            "volume spheres should load when map space configs are missing");
        check(scene.mapSpaceConfigs.empty(), "map space configs from the previous scene should be cleared");

        scene.mapSpaceConfigs = originalConfigs;
        scene.volumeSpheres = originalSpheres;
    }

    void testUiControlsLoadAndSave() {
        Scene& scene = Scene::getInstance();
        const std::vector<Json::UIControl> originalControls = scene.uiControls;
        const auto load = [&scene](const std::string& uiControlsField) {
            const std::string json =
                R"({"gates":[],"rooms":[],"aiAreaWorld":[],"aiArea":[],"volumeBoxes":[],"volumeSpheres":[])" +
                uiControlsField + "}";
            const simdjson::padded_string input(json);
            simdjson::ondemand::parser parser;
            auto document = parser.iterate(input);
            const size_t errorsBefore = scene.getLoadErrors().size();
            scene.loadRoomsAndVolumes([] {}, document);
            return scene.getLoadErrors().size() - errorsBefore;
        };

        check(
            load(R"(,"uiControls":[{"id":"19ff0b745b2d8b47","name":"_Scene_Mission_Polarbear_Module_005_SLICE_00",)"
                 R"("tblu":"00ABCDEF","m_sClassName":{"type":"ZString",)"
                 R"("value":"_Scene_Mission_Polarbear_Module_005.SLICE_00"}},)"
                 R"({"id":"f060a5f7c4f5266c","name":"Unreadable","m_sClassName":{"type":"ZString","value":null}}])") ==
                0,
            "a scene with UI controls should load without errors");
        check(scene.uiControls.size() == 2, "UI controls should be read");
        check(scene.uiControls[0].id == "19ff0b745b2d8b47" &&
                scene.uiControls[0].className == "_Scene_Mission_Polarbear_Module_005.SLICE_00",
            "the UI control class name should be read from m_sClassName");
        check(scene.uiControls[1].className.empty(), "an unreadable class name should be empty");

        std::ostringstream written;
        scene.uiControls[0].writeJson(written);
        check(written.str() ==
                R"({"id":"19ff0b745b2d8b47","name":"_Scene_Mission_Polarbear_Module_005_SLICE_00",)"
                R"("m_sClassName":{"type":"ZString",)"
                R"("value":"_Scene_Mission_Polarbear_Module_005.SLICE_00"}})",
            "UI controls should be saved in the format NavKitSDKMod exports");

        check(load("") == 0 && scene.uiControls.empty(), "scenes without UI controls should load and clear them");
        scene.uiControls = originalControls;
    }

    void testScattersLoadAndSave() {
        Scene& scene = Scene::getInstance();
        const std::vector<Json::Scatter> originalScatters = scene.scatters;
        const auto load = [&scene](const std::string& scattersField) {
            const std::string json =
                R"({"gates":[],"rooms":[],"aiAreaWorld":[],"aiArea":[],"volumeBoxes":[],"volumeSpheres":[])" +
                scattersField + "}";
            const simdjson::padded_string input(json);
            simdjson::ondemand::parser parser;
            auto document = parser.iterate(input);
            const size_t errorsBefore = scene.getLoadErrors().size();
            scene.loadRoomsAndVolumes([] {}, document);
            return scene.getLoadErrors().size() - errorsBefore;
        };
        const std::string grass =
            R"({"id":"19ff0b745b2d8b47","name":"Scatter_Grass","tblu":"00ABCDEF",)"
            R"("transform":{"x":{"x":0,"y":1,"z":0},"y":{"x":-1,"y":0,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":4,"y":5,"z":6}},"halfSize":{"x":10,"y":20,"z":3},"scatterData":"0012AB34CD56EF78","seed":3,)"
            R"("instance":{"id":"00ff","name":"Meadow"},"materials":[{"density":1.5,"cutoffDistance":40,)"
            R"("scaleBeginDistance":25,"surfaceAdherence":0.5,"bend":true,"bendConstraint":90,"primitives":[)"
            R"({"prim":"00AA","minSize":2,"maxSize":4,"weight":1,"baseRotation":{"x":0,"y":0,"z":-60},)"
            R"("randomRotation":{"x":0,"y":0,"z":120}}]}]})";
        check(load(R"(,"scatters":[)" + grass + "]") == 0 && scene.scatters.size() == 1,
            "a scene with scatters should load without errors");
        check(scene.scatters[0].name == "Scatter_Grass" && scene.scatters[0].scatterData == "0012AB34CD56EF78",
            "a scatter's name and SCDA should be read");
        check(scene.scatters[0].transform.x.y == 1 && scene.scatters[0].transform.y.x == -1 &&
                scene.scatters[0].transform.t.z == 6 && scene.scatters[0].halfSize.y == 20,
            "a scatter's transform and half extents should be read");

        std::ostringstream written;
        scene.scatters[0].writeJson(written);
        check(load(R"(,"scatters":[)" + written.str() + "]") == 0 && scene.scatters.size() == 1 &&
                scene.scatters[0].id == "19ff0b745b2d8b47" && scene.scatters[0].tblu == "00ABCDEF" &&
                scene.scatters[0].transform.t.x == 4 && scene.scatters[0].halfSize.z == 3 &&
                scene.scatters[0].scatterData == "0012AB34CD56EF78" && scene.scatters[0].seed == 3 &&
                scene.scatters[0].instanceId == "00ff" && scene.scatters[0].instanceName == "Meadow" &&
                scene.scatters[0].materials.size() == 1 && scene.scatters[0].materials[0].density == 1.5f &&
                scene.scatters[0].materials[0].bend && scene.scatters[0].materials[0].primitives.size() == 1 &&
                scene.scatters[0].materials[0].primitives[0].prim == "00AA" &&
                scene.scatters[0].materials[0].primitives[0].randomRotation.z == 120,
            "a saved scatter should load back");
        check(!scene.scatters[0].convertedFromScda && written.str().find("convertedFromScda") == std::string::npos,
            "a scatter of the game's is not converted until the scene is extracted");
        scene.scatters[0].convertedFromScda = true;
        written.str("");
        scene.scatters[0].writeJson(written);
        check(load(R"(,"scatters":[)" + written.str() + "]") == 0 && scene.scatters[0].convertedFromScda,
            "a converted scatter should load back converted");

        check(load("") == 0 && scene.scatters.empty(), "scenes without scatters should load and clear them");

        const std::string backdrop =
            R"({"alocHash":"","primHash":"00AB","roomName":"R","roomFolderName":"F","isWater":true,"entity":{"id":"1",)"
            R"("name":"river","position":{"x":1,"y":2,"z":3},"rotation":{"x":0,"y":0,"z":0,"w":1},)"
            R"("scale":{"type":"SVector3","data":{"x":1,"y":1,"z":1}}}})";
        check(load(R"(,"backdrops":[)" + backdrop + "]") == 0 && scene.backdrops.size() == 1 &&
                scene.backdrops[0].primHash == "00AB" && scene.backdrops[0].isWater,
            "backdrops should load apart from the meshes");
        written.str("");
        scene.backdrops[0].writeJson(written);
        check(load(R"(,"backdrops":[)" + written.str() + "]") == 0 && scene.backdrops.size() == 1 &&
                scene.backdrops[0].entity.position.z == 3,
            "a saved backdrop should load back");
        check(load("") == 0 && scene.backdrops.empty(), "scenes without backdrops should load and clear them");
        check(load(R"(,"decorations":[)" + backdrop + "]") == 0 && scene.decorations.size() == 1 &&
                scene.backdrops.empty() && scene.meshes.empty() && BrickExport::brickScene(scene).meshes.size() == 1,
            "decorations should load apart from the meshes, and go into bricks");
        check(load("") == 0 && scene.decorations.empty(), "scenes without decorations should load and clear them");
        scene.scatters = originalScatters;
    }

    void testScatterDataRoundTrip() {
        ScatterData::Kind grass{"00AA", true, 90.0f, 40.0f, 25.0f, {}};
        grass.instances.push_back({{0.25f, 0.5f, 0.75f}, {0, 1, 0}, {-1, 0, 0}, 2.0f});
        grass.instances.push_back({{1.0f, 0.0f, 0.5f}, {1, 0, 0}, {0, 1, 0}, 9.0f});
        const ScatterData::Kind pebbles{"00BB", false, 0.0f, 20.0f, 10.0f, {{{0.1f, 0.2f, 0.3f}}}};
        const std::vector<uint8_t> bytes = ScatterData::encode({grass, pebbles});
        check(bytes.size() == 8 + 2 * 20 + 3 * 11 && bytes[0] == 2 && bytes[4] == 2 && bytes[8] == 2 && bytes[12] == 1,
            "an SCDA has a header, its kinds and 11 bytes for each instance");
        const std::vector<ScatterData::Kind> read = ScatterData::decode(bytes);
        check(read.size() == 2 && read[0].instances.size() == 2 && read[1].instances.size() == 1 && read[0].bend &&
                read[0].bendConstraint == 90.0f && read[0].cutoffDistance == 40.0f &&
                read[0].scaleBeginDistance == 25.0f && !read[1].bend,
            "the kinds should be read back");
        const ScatterData::Instance& first = read[0].instances[0];
        check(glm::distance(first.position, glm::vec3(0.25f, 0.5f, 0.75f)) < 0.001f &&
                glm::distance(first.xAxis, glm::vec3(0, 1, 0)) < 0.02f &&
                glm::distance(first.yAxis, glm::vec3(-1, 0, 0)) < 0.02f && std::abs(first.scale - 2.0f) < 0.05f,
            "instances should be read back");
        check(std::abs(read[0].instances[1].scale - ScatterData::maximumScale) < 0.05f &&
                read[0].instances[1].position.x > 0.999f,
            "values past an SCDA's range should be clamped");
        bool rejected = false;
        try {
            ScatterData::decode(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1));
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "a truncated SCDA should be rejected");
        check(ScatterData::pathHash(
                  "[assembly:/runtimeresources/scatter/_pro/scenes/missions/sheep/scenario_sheep/"
                  "scattercontainer_east_3bec9a5a94d645c4a1b5b7360da412e7.scatterdata].pc_scatterdata") ==
                "0020B17C0EBA6362",
            "a path's hash should be the game's");
        const std::string meta =
            ScatterData::metaJson("[assembly:/navkit/scatter/1.scatterdata].pc_scatterdata", 81, {grass, pebbles});
        check(meta.find(R"("hash_reference_table_size":22)") != std::string::npos &&
                meta.find(R"([{"hash":"00AA","flag":"1F"},{"hash":"00BB","flag":"1F"}])") != std::string::npos,
            "an SCDA references the PRIM of each kind");
        check(ScatterData::metadataJson("[assembly:/a].pc_scatterdata", {grass, pebbles}) ==
                R"({"id":"[assembly:/a].pc_scatterdata","type":"SCDA","references":["00AA","00BB"]})",
            "SMF v3 has its own metadata");
    }

    void testScatterPlacement() {
        Json::Scatter scatter;
        scatter.name = "NavKitScatterContainer";
        scatter.instanceId = "0011223344556677";
        scatter.transform.t = {100, 50, 10};
        scatter.halfSize = {10, 5, 3};
        scatter.seed = 7;
        Json::ScatterPrimitive grass;
        grass.prim = "00AA";
        grass.minSize = 2;
        grass.maxSize = 4;
        grass.baseRotation = {0, 0, -60};
        grass.randomRotation = {0, 0, 120};
        Json::ScatterPrimitive rare = grass;
        rare.prim = "00BB";
        rare.weight = 0.25f;
        Json::ScatterMaterial material;
        material.density = 4;
        material.surfaceAdherence = 1;
        material.bend = true;
        material.bendConstraint = 90;
        material.primitives = {grass, rare};
        scatter.materials = {material};
        check(ScatterData::isBuiltByNavKit(scatter), "containers named NavKit... are built");
        check(ScatterData::scatterDataPath(scatter) ==
                "[assembly:/navkit/scatter/0011223344556677.scatterdata].pc_scatterdata",
            "the SCDA is named after the template's instance");

        const auto quad = [](std::vector<std::array<glm::vec3, 3>>& out, const glm::vec3& a, const glm::vec3& b,
                              const glm::vec3& c, const glm::vec3& d) {
            out.push_back({a, b, c});
            out.push_back({a, c, d});
        };
        std::vector<std::array<glm::vec3, 3>> triangles;
        // A slope that rises from 9 to 11 over the left half, a ditch deeper than the box right of it, and a roof over
        // the front part of the slope that is above the box.
        quad(triangles, {90, 45, 9}, {100, 45, 11}, {100, 55, 11}, {90, 55, 9});
        quad(triangles, {100, 45, 2}, {110, 45, 2}, {110, 55, 2}, {100, 55, 2});
        quad(triangles, {90, 45, 20}, {100, 45, 20}, {100, 48, 20}, {90, 48, 20});
        // A wall's top seen from above is no ground: it is too steep.
        quad(triangles, {92, 50, 9}, {92.2f, 50, 12.9f}, {92.2f, 52, 12.9f}, {92, 52, 9});
        const std::vector<ScatterData::Kind> kinds = ScatterData::scatter(scatter, triangles);
        check(kinds.size() == 2 && kinds[0].prim == "00AA" && kinds[1].prim == "00BB" && kinds[0].bend &&
                kinds[0].bendConstraint == 90.0f,
            "every primitive is a kind");
        const size_t count = kinds[0].instances.size() + kinds[1].instances.size();
        // 4 per square metre on 100 square metres.
        check(count > 380 && count <= 400, "there is one plant in each cell of the ground");
        check(kinds[0].instances.size() > 3 * kinds[1].instances.size(), "weights decide how many of each there are");
        const glm::vec3 normal = glm::normalize(glm::vec3(-0.2f, 0, 1));
        for (const ScatterData::Kind& kind : kinds) {
            for (const ScatterData::Instance& instance : kind.instances) {
                const glm::vec3 local = (instance.position * 2.0f - 1.0f) * glm::vec3(10, 5, 3);
                check(local.x <= 0 && std::abs(local.z - (1 + local.x / 5)) < 0.01f, "plants stand on the ground");
                check(instance.scale >= 2 && instance.scale <= 4, "sizes are within the primitive's");
                check(std::abs(glm::dot(instance.xAxis, normal)) < 0.01f &&
                        std::abs(glm::dot(instance.yAxis, normal)) < 0.01f,
                    "plants that adhere to the surface follow its slope");
                const float angle = glm::degrees(std::atan2(instance.xAxis.y, instance.xAxis.x));
                check(angle > -62 && angle < 62, "plants are turned as their primitive says");
            }
        }
        check(ScatterData::encode(kinds) == ScatterData::encode(ScatterData::scatter(scatter, triangles)),
            "the same scene gives the same SCDA");

        // What Open Scda shows: the decoded instances, back on the ground they were scattered on.
        const std::vector<ScatterData::Kind> read = ScatterData::decode(ScatterData::encode(kinds));
        for (const ScatterData::Kind& kind : read) {
            for (const ScatterData::Instance& instance : kind.instances) {
                const glm::vec3 position = ScatterData::worldPosition(scatter, instance);
                check(position.x >= 90 && position.x <= 100.01f &&
                        std::abs(position.z - (11 + (position.x - 100) / 5)) < 0.01f,
                    "a loaded SCDA's plants stand on the ground in the world");
                check(glm::dot(ScatterData::worldUp(scatter, instance), normal) > 0.99f,
                    "a loaded SCDA's plants lean as they were scattered");
            }
        }
        std::vector<Json::Scatter> scatters(2, scatter);
        scatters[0].instanceId = "other";
        const std::string hash = ScatterData::pathHash(ScatterData::scatterDataPath(scatter));
        check(Scda::scatterForFile(scatters, "C:/out/scda/" + hash + ".SCDA") == 1,
            "an SCDA built by NavKit is shown in the box it was built for");
        scatters[0].scatterData = "00aabbccddeeff00";
        check(Scda::scatterForFile(scatters, "00AABBCCDDEEFF00.SCDA") == 0, "an SCDA is shown in the box that uses it");
        check(!Scda::scatterForFile(scatters, "0000000000000001.SCDA"), "an SCDA that no box uses has no box");
        const std::vector<CoreProfileVertex> lines = Scda::instanceLines(scatter, read);
        check(lines.size() == 24 + 2 * count, "the box's edges and a stalk for each plant are drawn");

        scatters[1].scatterData = "00AABBCCDDEEFF00"; // the same SCDA as the first box
        scatters[1].instanceName = "Meadow";
        const std::vector<std::string> items =
            Scda::rpkgPickerItems(scatters, {"0011111111111111", "00AABBCCDDEEFF00", "0099999999999999"});
        check(items ==
                std::vector<std::string>{
                    "NavKitScatterContainer (00AABBCCDDEEFF00)", "0011111111111111", "0099999999999999"},
            "the scene's SCDAs come first, once each, named after their box");
        check(Scda::hashOfPickerItem(items[0]) == "00AABBCCDDEEFF00" &&
                Scda::hashOfPickerItem("0011111111111111") == "0011111111111111",
            "a picked item gives its SCDA's hash");
    }

    void testScdaOptions() {
        Scda& scda = Scda::getInstance();
        Json::ScatterPrimitive grass;
        grass.prim = "00AA";
        grass.minSize = grass.maxSize = 1;
        Json::ScatterMaterial material;
        material.density = 2;
        material.primitives = {grass};
        Json::Scatter box;
        box.name = "NavKitScatterContainer";
        box.instanceName = "Meadow";
        box.instanceId = "00aa";
        box.halfSize = {4, 4, 10};
        box.materials = {material};
        Json::Scatter official = box;
        official.name = "ScatterContainer_East";
        // A 45 degree slope.
        const std::vector<std::array<glm::vec3, 3>> triangles = {
            {glm::vec3(-5, -5, -5), glm::vec3(5, -5, 5), glm::vec3(5, 5, 5)},
            {glm::vec3(-5, -5, -5), glm::vec3(5, 5, 5), glm::vec3(-5, 5, -5)}};
        const std::filesystem::path directory = std::filesystem::temp_directory_path() / "navkit-scda-options-test";
        std::filesystem::remove_all(directory);
        const std::string path = ScatterData::scatterDataPath(box);
        const std::string hash = ScatterData::pathHash(path);

        Scda::Result result = scda.build({official, box}, triangles, directory);
        check(result.built.size() == 1 && result.built[0].hash == hash && result.built[0].name == "Meadow" &&
                result.built[0].instanceCount > 40 && result.built[0].needsScatterData,
            "only NavKit's scatter boxes are built");
        check(result.warnings.size() == 1 && result.warnings[0].find(path) != std::string::npos,
            "a box without its SCDA should be told which one to use");
        check(std::filesystem::file_size(directory / (hash + ".SCDA")) == 8 + 20 + 11 * result.built[0].instanceCount &&
                std::filesystem::is_regular_file(directory / (hash + ".SCDA.meta.json")),
            "the SCDA and its meta should be written");

        box.scatterData = hash;
        result = scda.build({box}, triangles, directory);
        check(result.warnings.empty() && !result.built[0].needsScatterData, "a box with its SCDA needs nothing");

        scda.maximumSlope = 40;
        scda.saveSettings();
        result = scda.build({box}, triangles, directory);
        check(result.built.empty() && result.warnings.size() == 1, "nothing is scattered on too steep ground");
        scda.maximumSlope = 50;
        check(scda.build({box}, triangles, directory).built.size() == 1, "the steepest ground can be chosen");
        scda.loadSettings();
        check(scda.maximumSlope == 40, "the steepest ground should be saved with the project");
        scda.maximumSlope = Scda::DEFAULT_MAXIMUM_SLOPE;
        scda.saveSettings();

        scda.disabled.insert(hash);
        check(scda.build({box}, triangles, directory).built.empty(), "boxes can be left out");
        scda.disabled.clear();

        // As the game's templated scatter materials were extracted before NavKitSDKMod looked inside them.
        Json::Scatter meshless = box;
        meshless.materials[0].primitives.clear();
        result = scda.build({meshless}, triangles, directory);
        check(result.built.empty() && result.warnings.size() == 1 &&
                result.warnings[0].find("no meshes") != std::string::npos,
            "a box whose materials have no meshes should say so, not that it has no ground");

        Scene& scene = Scene::getInstance();
        const std::vector<Json::Scatter> originalScatters = scene.scatters;
        box.scatterData.clear();
        scene.scatters = {official, box};
        Scda::useBuilt({{path, hash, "Meadow", {}, {}, {}, 1, true}});
        check(scene.scatters[0].scatterData.empty() && scene.scatters[1].scatterData == hash,
            "built SCDAs should be used for the scene's boxes");
        scene.scatters = originalScatters;
        std::filesystem::remove_all(directory);

        // As Hawke's Bay's containers, which are all in the scene's own instance.
        Json::Scatter east = official;
        east.id = "13986857d3ef3aae";
        east.instanceId = "00cbb0ededadbdf7";
        Json::Scatter northEast = east;
        northEast.id = "e3ea03f08d64efca";
        check(Scda::boxKey(east) != Scda::boxKey(northEast) && Scda::boxKey(east) == Scda::boxKey(Json::Scatter(east)),
            "boxes in the same instance should each show their own SCDA");
        Json::Scatter otherMeadow = box;
        otherMeadow.instanceId = "00bb";
        check(Scda::boxKey(box) != Scda::boxKey(otherMeadow),
            "two instances of NavKit's scatter box template should each show their own SCDA");
    }

    void testConvertGameScatters() {
        Json::ScatterPrimitive grass;
        grass.prim = "00AA";
        Json::ScatterMaterial material;
        material.density = 2;
        material.primitives = {grass};
        Json::Scatter official;
        official.id = "00bb";
        official.name = "ScatterContainer_Island";
        official.instanceId = "00cc";
        official.instanceName = "Scene";
        official.halfSize = {4, 4, 10};
        official.scatterData = "0047244ca1174ed4";
        official.materials = {material};
        Json::Scatter withoutMaterials = official;
        withoutMaterials.name = "ScatterContainer_Old";
        withoutMaterials.materials.clear();
        Json::Scatter withoutScda = official;
        withoutScda.name = "ScatterContainer_Empty";
        withoutScda.scatterData.clear();
        Json::Scatter box = official;
        box.name = "NavKitScatterContainer";
        box.instanceName = "Meadow";
        box.scatterData = ScatterData::pathHash(ScatterData::scatterDataPath(box));

        check(!ScatterData::isBuiltByNavKit(official), "the game's containers are not built before they are converted");
        std::vector<Json::Scatter> scatters = {official, withoutMaterials, withoutScda, box};
        const ScatterData::Conversion conversion = ScatterData::convertGameScatters(scatters);
        check(conversion.converted == std::vector<std::string>{"ScatterContainer_Island"} &&
                conversion.withoutMaterials == std::vector<std::string>{"ScatterContainer_Old"},
            "only the game's containers with an SCDA and materials are converted");
        check(scatters[0].convertedFromScda && !scatters[1].convertedFromScda && !scatters[2].convertedFromScda &&
                !scatters[3].convertedFromScda,
            "the converted container should be marked");
        check(ScatterData::isBuiltByNavKit(scatters[0]) && ScatterData::isBuiltByNavKit(scatters[3]),
            "a converted container is built like a NavKit scatter box");
        check(ScatterData::builtHash(scatters[0]) == "0047244CA1174ED4" && ScatterData::builtPath(scatters[0]).empty(),
            "a converted container's SCDA keeps the game's hash");
        check(ScatterData::builtHash(scatters[3]) == box.scatterData &&
                ScatterData::builtPath(scatters[3]) == ScatterData::scatterDataPath(box),
            "a NavKit scatter box's SCDA keeps NavKit's path");
        check(ScatterData::convertGameScatters(scatters).converted.empty(), "converting twice changes nothing");

        const std::vector<std::array<glm::vec3, 3>> triangles = {
            {glm::vec3(-5, -5, 0), glm::vec3(5, -5, 0), glm::vec3(5, 5, 0)},
            {glm::vec3(-5, -5, 0), glm::vec3(5, 5, 0), glm::vec3(-5, 5, 0)}};
        const std::filesystem::path directory = std::filesystem::temp_directory_path() / "navkit-scda-convert-test";
        std::filesystem::remove_all(directory);
        const Scda::Result unread = Scda::getInstance().build({scatters[0]}, triangles, directory);
        check(unread.built.empty() && unread.warnings.size() == 1 &&
                unread.warnings[0].find("keeps the official SCDA") != std::string::npos,
            "a converted container whose official SCDA can't be read keeps it");

        // The official SCDA has plants only in the box's quarter of lowest x and y. The material's grid has cells of
        // 1 m, 8 by 8 of them over the box.
        ScatterData::Kind officialKind;
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                officialKind.instances.push_back({glm::vec3((column + 0.5f) / 8, (row + 0.5f) / 8, 0.5f)});
            }
        }
        const std::vector<ScatterData::Kind> officialKinds = {officialKind};
        const std::vector<ScatterData::Kind> everywhere = ScatterData::scatter(scatters[0], triangles);
        const std::vector<ScatterData::Kind> matched =
            ScatterData::scatter(scatters[0], triangles, 60.0f, &officialKinds);
        check(everywhere.size() == 1 && everywhere[0].instances.size() == 64, "the whole box gets plants");
        check(matched.size() == 1 && matched[0].instances.size() == 16 &&
                std::ranges::all_of(matched[0].instances,
                    [](const ScatterData::Instance& instance) {
                        return instance.position.x < 0.5f && instance.position.y < 0.5f;
                    }),
            "with the official SCDA, plants only go in the cells where it has them");
        check(std::ranges::all_of(matched[0].instances,
                  [&everywhere](const ScatterData::Instance& instance) {
                      return std::ranges::any_of(
                          everywhere[0].instances, [&instance](const ScatterData::Instance& one) {
                              return one.position == instance.position && one.scale == instance.scale;
                          });
                  }),
            "the cells that are kept get the same plants");

        // A balcony 3 m above the ground over the whole box, as at Hawke's Bay's house.
        std::vector<std::array<glm::vec3, 3>> withBalcony = triangles;
        for (const auto& triangle : triangles) {
            withBalcony.push_back(
                {triangle[0] + glm::vec3(0, 0, 3), triangle[1] + glm::vec3(0, 0, 3), triangle[2] + glm::vec3(0, 0, 3)});
        }
        // Heights in the box: the ground (0 m) is 0.5 and the balcony (3 m) 0.65, as the box is 20 m high.
        const auto allAt = [](const std::vector<ScatterData::Kind>& kinds, const float height) {
            return !kinds.empty() && !kinds[0].instances.empty() &&
                std::ranges::all_of(kinds[0].instances, [height](const ScatterData::Instance& instance) {
                    return std::abs(instance.position.z - height) < 0.001f;
                });
        };
        check(allAt(ScatterData::scatter(scatters[0], withBalcony), 0.65f),
            "without an official SCDA, plants go on what lies on top");
        check(allAt(ScatterData::scatter(scatters[0], withBalcony, 60.0f, &officialKinds), 0.5f),
            "plants go on the ground under a balcony where the official SCDA has them there");
        ScatterData::Kind onBalcony = officialKind;
        for (ScatterData::Instance& instance : onBalcony.instances) {
            instance.position.z = 0.65f;
        }
        const std::vector<ScatterData::Kind> balconyKinds = {onBalcony};
        check(allAt(ScatterData::scatter(scatters[0], withBalcony, 60.0f, &balconyKinds), 0.65f),
            "plants stay on a balcony where the official SCDA has them there");

        std::vector<std::string> readWarnings;
        const Scda::OfficialScdas officials = Scda::readOfficialScdas(
            scatters,
            [&directory](const std::string& hash) {
                std::filesystem::create_directories(directory);
                const std::filesystem::path file = directory / (hash + ".official");
                const std::vector<uint8_t> bytes = ScatterData::encode({ScatterData::Kind{
                    "00AA", false, 0, 0, 0, {ScatterData::Instance{glm::vec3(0.0625f, 0.0625f, 0.5f)}}}});
                std::ofstream(file, std::ios::binary)
                    .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                return file;
            },
            readWarnings);
        check(readWarnings.empty() && officials.size() == 1 && officials.contains("0047244CA1174ED4") &&
                officials.at("0047244CA1174ED4")[0].instances.size() == 1,
            "only the converted containers' official SCDAs are read");
        std::vector<std::string> failedWarnings;
        check(Scda::readOfficialScdas(
                  scatters, [](const std::string&) -> std::filesystem::path { throw std::runtime_error("no RPKG"); },
                  failedWarnings)
                    .empty() &&
                failedWarnings.size() == 1 && failedWarnings[0].find("no RPKG") != std::string::npos,
            "an official SCDA that can't be read is left out with a warning");

        const Scda::Result result = Scda::getInstance().build({scatters[0]}, triangles, directory, officials);
        check(result.built.size() == 1 && result.built[0].instanceCount == 1 &&
                result.built[0].hash == "0047244CA1174ED4" && result.built[0].path.empty() &&
                result.built[0].name == "ScatterContainer_Island" && !result.built[0].needsScatterData &&
                result.warnings.empty(),
            "a converted container's SCDA is built under its own hash, with nothing to set");
        std::ifstream meta(directory / "0047244CA1174ED4.SCDA.meta.json");
        const std::string metaText((std::istreambuf_iterator<char>(meta)), std::istreambuf_iterator<char>());
        check(metaText.find(R"("hash_value":"0047244CA1174ED4","hash_path":"")") != std::string::npos,
            "its meta should name the game's hash");
        std::ifstream metadata(directory / "0047244CA1174ED4.SCDA.metadata.json");
        const std::string metadataText((std::istreambuf_iterator<char>(metadata)), std::istreambuf_iterator<char>());
        check(metadataText.starts_with(R"({"id":"0047244CA1174ED4")"), "its SMF v3 metadata should name the hash");
        meta.close();
        metadata.close();

        // As Hawke's Bay's ScatterContainer_Beach_Dry_Cliff, whose official SCDA has no plants.
        Scda::OfficialScdas emptyOfficials = officials;
        emptyOfficials.at("0047244CA1174ED4")[0].instances.clear();
        const Scda::Result empty = Scda::getInstance().build({scatters[0]}, triangles, directory, emptyOfficials);
        check(empty.built.empty() && empty.warnings.size() == 1 &&
                empty.warnings[0].find("no plants to place") != std::string::npos,
            "a converted container whose official SCDA is empty keeps it, and says so instead of blaming the ground");
        std::filesystem::remove_all(directory);
    }

    void testPlannerExcludedBridgeBoxParsing() {
        Scene& scene = Scene::getInstance();
        const Json::PfBox originalInclude = scene.includeBox;
        const std::vector<Json::PfBox> originalExclusions = scene.exclusionBoxes;
        Json::Entity bridge;
        bridge.id = "bridge-a";
        bridge.name = Json::PfBoxes::PLANNER_EXCLUDED_BRIDGE_NAME_PREFIX + "_Gate07";
        bridge.scale = {"SVector3", {0.6f, 2.0f, 3.5f}};
        bridge.type.data = Json::PfBoxes::EXCLUDE_TYPE;

        Json::Entity includeTypedBridge = bridge;
        includeTypedBridge.id = "bridge-b";
        includeTypedBridge.type.data = Json::PfBoxes::INCLUDE_TYPE;

        const simdjson::padded_string emptyArray(std::string_view("[]"));
        simdjson::ondemand::parser parser;
        auto document = parser.iterate(emptyArray);
        Json::PfBoxes boxes{document.get_array().value()};
        boxes.entities = {bridge, includeTypedBridge};
        boxes.readPathfindingBBoxes();
        check(scene.plannerExcludedBridgeBoxes.size() == 2, "named bridge boxes should be read whatever their type");
        check(scene.exclusionBoxes.empty(), "a bridge box must not be read as an exclusion box");
        check(scene.includeBox.id == Json::PfBoxes::NO_INCLUDE_BOX_FOUND, "a bridge box must not be read as include");

        const std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("navkit-bridge-scene-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".json");
        scene.saveScene(path.string());
        {
            std::ifstream savedFile(path);
            const std::string serialized((std::istreambuf_iterator<char>(savedFile)), std::istreambuf_iterator<char>());
            check(serialized.find(R"("id":"bridge-a")") != std::string::npos &&
                    serialized.find(R"("id":"bridge-b")") != std::string::npos,
                "saved scene should keep the bridge boxes");
        }
        std::filesystem::remove(path);

        boxes.entities.clear();
        boxes.readPathfindingBBoxes();
        check(scene.plannerExcludedBridgeBoxes.empty(), "reading an empty box list should clear old bridge boxes");
        scene.includeBox = originalInclude;
        scene.exclusionBoxes = originalExclusions;
    }

    void testPlannerExcludedAreaUsage() {
        Navp& navp = Navp::getInstance();
        navp.loadNavMesh("tests/resources/triangles.navp", false);
        check(Navp::getTotalAreaCount(navp.navMesh) > 0, "test NAVP should have areas");
        for (int i = 0; i < Navp::getTotalAreaCount(navp.navMesh); ++i) {
            Navp::getAreaByIndex(navp.navMesh, i).m_area->m_usageFlags =
                NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED;
        }

        const std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("navkit-planner-excluded-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".navp.json");
        {
            std::ofstream navpJson(path);
            navp.navMesh->writeJson(navpJson);
        }
        {
            std::ifstream savedFile(path);
            const std::string serialized((std::istreambuf_iterator<char>(savedFile)), std::istreambuf_iterator<char>());
            check(serialized.find(R"("Type":"PlannerExcluded")") != std::string::npos,
                "planner-excluded areas should be written by name");
        }
        const NavPower::NavMesh reloaded(path.string().c_str());
        check(Navp::getTotalAreaCount(&reloaded) == Navp::getTotalAreaCount(navp.navMesh),
            "reloaded NAVP should keep its areas");
        for (int i = 0; i < Navp::getTotalAreaCount(&reloaded); ++i) {
            check(Navp::getAreaByIndex(&reloaded, i).m_area->m_usageFlags ==
                    NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED,
                "planner-excluded usage should survive a .navp.json round trip");
        }
        std::filesystem::remove(path);
        navp.state.loaded = false;
    }

    void testUnpartitionedAreaRegionAssignment() {
        rcContext context(false);
        rcHeightfield* heightfield = rcAllocHeightfield();
        const float bmin[3] = {0.0f, 0.0f, 0.0f};
        const float bmax[3] = {5.0f, 10.0f, 1.0f};
        check(rcCreateHeightfield(&context, *heightfield, 5, 1, bmin, bmax, 1.0f, 0.1f), "heightfield allocation");
        for (int x = 0; x < 5; ++x) {
            rcAddSpan(&context, *heightfield, x, 0, 0, 10, RC_WALKABLE_AREA, 1);
        }
        rcCompactHeightfield* compact = rcAllocCompactHeightfield();
        check(rcBuildCompactHeightfield(&context, 2, 1, *heightfield, *compact), "compact heightfield build");
        constexpr unsigned char bridgeArea = 6;
        for (const int x : {0, 1, 3, 4}) {
            compact->areas[compact->cells[x].index] = bridgeArea;
        }
        compact->spans[compact->cells[2].index].reg = 5;
        compact->spans[compact->cells[4].index].reg = 3;
        compact->maxRegions = 5;

        RecastNavKitTileMesh::assignRegionsToUnpartitionedArea(*compact, bridgeArea);
        const auto region = [&](const int x) { return compact->spans[compact->cells[x].index].reg; };
        check(region(0) == 6 && region(1) == 6, "a connected patch should share one new region");
        check(region(3) == 7, "a separate patch should get its own new region");
        check(region(2) == 5 && region(4) == 3, "spans that kept a region should be untouched");
        check(compact->maxRegions == 7, "new regions should raise the region count");
        rcFreeCompactHeightfield(compact);
        rcFreeHeightField(heightfield);
    }

    /// One column per case, with a water surface spanning cells 20 to 21 (40 to 41 in the rooftop pool column).
    void testWaterSurfacesKeepDryFloorsAboveThem() {
        rcContext context(false);
        rcHeightfield* solid = rcAllocHeightfield();
        rcHeightfield* water = rcAllocHeightfield();
        const float bmin[3] = {0.0f, 0.0f, 0.0f};
        const float bmax[3] = {6.0f, 10.0f, 1.0f};
        check(rcCreateHeightfield(&context, *solid, 6, 1, bmin, bmax, 0.1f, 0.1f) &&
                rcCreateHeightfield(&context, *water, 6, 1, bmin, bmax, 0.1f, 0.1f),
            "heightfield allocation");
        const auto addSolid = [&](const int x, const unsigned short smin, const unsigned short smax) {
            rcAddSpan(&context, *solid, x, 0, smin, smax, RC_WALKABLE_AREA, 3);
        };
        addSolid(0, 0, 10); // A river bed well below the surface.
        addSolid(1, 0, 23); // A pier beam whose top is a step above the surface.
        addSolid(2, 0, 21); // A basin floor at the surface.
        addSolid(3, 0, 20); // Shallows just under the surface.
        addSolid(4, 0, 5); // A room under a rooftop pool, and the pool's bottom.
        addSolid(4, 30, 35);
        // Column 5 has open water with nothing under it.
        for (int x = 0; x < 6; ++x) {
            const unsigned short surface = x == 4 ? 40 : 20;
            rcAddSpan(&context, *water, x, 0, surface, static_cast<unsigned short>(surface + 1), RC_WALKABLE_AREA, 3);
        }
        check(RecastNavKitTileMesh::addWaterSurfaces(&context, *solid, *water), "adding the water surfaces");

        const auto spans = [&](const int x) {
            std::vector<std::tuple<int, int, int>> result;
            for (const rcSpan* span = solid->spans[x]; span; span = span->next) {
                result.emplace_back(span->smin, span->smax, span->area);
            }
            return result;
        };
        using Spans = std::vector<std::tuple<int, int, int>>;
        check(spans(0) == Spans{{0, 10, RECAST_POLYAREA_WATER}, {20, 21, RECAST_POLYAREA_WATER}},
            "a bed under the water should become water, with the surface above it");
        check(spans(1) == Spans{{0, 23, RC_WALKABLE_AREA}}, "a beam standing a step out of the water should stay dry");
        check(spans(2) == Spans{{0, 21, RECAST_POLYAREA_WATER}}, "a floor at the surface should become water");
        check(spans(3) == Spans{{0, 20, RECAST_POLYAREA_WATER}}, "shallows should become water");
        check(spans(4) ==
                Spans{{0, 5, RC_WALKABLE_AREA}, {30, 35, RECAST_POLYAREA_WATER}, {40, 41, RECAST_POLYAREA_WATER}},
            "only the pool's bottom should become water, not the room under it");
        check(spans(5) == Spans{{20, 21, RECAST_POLYAREA_WATER}}, "open water should get a water span");
        rcFreeHeightField(water);
        rcFreeHeightField(solid);
    }

    /// A 6 m strip along x, 1 m wide at 0.1 m cells: flat ground, a flight of 0.15 m steps on 0.3 m treads from x = 2 m
    /// to 4 m, and a flat landing. Spans in a 0.2 m bump on the lower ground are 0.1 m higher.
    void testStairsAreaMarking() {
        rcContext context(false);
        rcHeightfield* heightfield = rcAllocHeightfield();
        const float bmin[3] = {0.0f, 0.0f, 0.0f};
        const float bmax[3] = {6.0f, 10.0f, 1.0f};
        constexpr float cellSize = 0.1f;
        constexpr float cellHeight = 0.05f;
        check(rcCreateHeightfield(&context, *heightfield, 60, 10, bmin, bmax, cellSize, cellHeight),
            "heightfield allocation");
        // Flat ground with a small bump, then a flight of 0.15 m steps with 0.3 m treads, then a landing.
        const auto groundHeight = [](const int x) {
            if (x < 20) {
                return (x >= 8 && x < 10) ? 2 : 0;
            }
            return x < 40 ? 3 * ((x - 20) / 3 + 1) : 3 * 7;
        };
        for (int x = 0; x < 60; ++x) {
            for (int z = 0; z < 10; ++z) {
                const int top = 10 + groundHeight(x);
                rcAddSpan(&context, *heightfield, x, z, 0, static_cast<unsigned short>(top), RC_WALKABLE_AREA, 1);
            }
        }
        rcCompactHeightfield* compact = rcAllocCompactHeightfield();
        check(rcBuildCompactHeightfield(&context, 40, 6, *heightfield, *compact), "compact heightfield build");
        compact->areas[compact->cells[59 + 9 * 60].index] = RECAST_POLYAREA_WATER;

        RecastNavKitTileMesh::markStairsArea(*compact, 5, 2);
        const auto area = [&](const int x, const int z) { return compact->areas[compact->cells[x + z * 60].index]; };
        for (const int x : {24, 30, 35}) {
            check(area(x, 5) == RECAST_POLYAREA_STAIRS, "the flight should be marked as stairs");
        }
        for (const int x : {2, 9, 15, 50}) {
            check(area(x, 5) == RC_WALKABLE_AREA, "flat ground and a small bump should stay ground");
        }
        check(area(59, 9) == RECAST_POLYAREA_WATER, "other areas should be left alone");
        // Each row is marked the same way, as nothing differs across the flight.
        for (int x = 0; x < 59; ++x) {
            for (int z = 1; z < 9; ++z) {
                check(area(x, z) == area(x, 0), "the marking should not depend on z");
            }
        }
        rcFreeCompactHeightfield(compact);
        rcFreeHeightField(heightfield);
    }

    NavPower::Area squareArea(const float minX, const float minY, const float size) {
        auto* area = new NavPower::Binary::Area();
        std::vector<NavPower::Binary::Edge*> edges;
        for (const auto& [x, y] : std::vector<std::pair<float, float>>{
                 {minX, minY}, {minX + size, minY}, {minX + size, minY + size}, {minX, minY + size}}) {
            auto* edge = new NavPower::Binary::Edge();
            edge->m_pAdjArea = nullptr;
            edge->m_pos = Vec3(x, y, 0.0f);
            edges.push_back(edge);
        }
        return {area, edges};
    }

    /// Links each edge of the areas to the area with the same edge the other way round.
    void linkAreaEdges(std::vector<NavPower::Area>& areas) {
        for (NavPower::Area& area : areas) {
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                const Vec3& start = area.m_edges[i]->m_pos;
                const Vec3& end = area.m_edges[(i + 1) % area.m_edges.size()]->m_pos;
                for (NavPower::Area& other : areas) {
                    for (size_t j = 0; j < other.m_edges.size() && &other != &area; ++j) {
                        if ((other.m_edges[j]->m_pos - end).GetMagnitude() < 0.001f &&
                            (other.m_edges[(j + 1) % other.m_edges.size()]->m_pos - start).GetMagnitude() < 0.001f) {
                            area.m_edges[i]->m_pAdjArea = other.m_area;
                        }
                    }
                }
            }
        }
    }

    /// Whether each edge's area has the same edge the other way round, linked back.
    bool areaLinksAreMutual(const std::vector<NavPower::Area>& areas) {
        for (const NavPower::Area& area : areas) {
            for (size_t i = 0; i < area.m_edges.size(); ++i) {
                const NavPower::Binary::Area* across = area.m_edges[i]->m_pAdjArea;
                if (across == nullptr) {
                    continue;
                }
                const Vec3& start = area.m_edges[i]->m_pos;
                const Vec3& end = area.m_edges[(i + 1) % area.m_edges.size()]->m_pos;
                bool found = false;
                for (const NavPower::Area& other : areas) {
                    for (size_t j = 0; j < other.m_edges.size() && other.m_area == across; ++j) {
                        found = found ||
                            ((other.m_edges[j]->m_pos - end).GetMagnitude() < 0.001f &&
                                (other.m_edges[(j + 1) % other.m_edges.size()]->m_pos - start).GetMagnitude() <
                                    0.001f &&
                                other.m_edges[j]->m_pAdjArea == area.m_area);
                    }
                }
                if (!found) {
                    return false;
                }
            }
        }
        return true;
    }

    void testCoplanarAreaMerging() {
        // Two flat squares side by side are one rectangle, without the vertices left partway along its long sides.
        std::vector<NavPower::Area> pair{squareArea(0, 0, 1), squareArea(1, 0, 1)};
        linkAreaEdges(pair);
        check(RecastAdapter::mergeCoplanarAreas(pair) == 1, "two flat squares merge");
        check(pair.size() == 1 && pair[0].m_edges.size() == 4, "the merged rectangle has four vertices");
        for (const NavPower::Binary::Edge* edge : pair[0].m_edges) {
            check(edge->m_pAdjArea == nullptr, "the merged rectangle has no neighbours");
        }

        // An L of flat squares can only be two convex areas. A square tilted up and a square of stairs stay apart.
        std::vector<NavPower::Area> areas{
            squareArea(0, 0, 1), squareArea(1, 0, 1), squareArea(0, 1, 1), squareArea(2, 0, 1), squareArea(-1, 0, 1)};
        NavPower::Area& tilted = areas[3];
        tilted.m_edges[1]->m_pos.Z = 0.5f;
        tilted.m_edges[2]->m_pos.Z = 0.5f;
        areas[4].m_area->m_usageFlags = NavPower::AreaUsageFlags::AREA_STEPS;
        linkAreaEdges(areas);
        check(RecastAdapter::mergeCoplanarAreas(areas) == 1, "one pair of the L merges");
        check(areas.size() == 4, "the L, tilted square and stairs are four areas");
        check(areaLinksAreMutual(areas), "merged areas stay linked edge to edge with their neighbours");
        size_t fiveSided = 0;
        for (const NavPower::Area& area : areas) {
            fiveSided += area.m_edges.size() == 5 ? 1 : 0;
        }
        check(fiveSided == 1, "the merged half of the L keeps the vertex where the other half meets it");
    }

    void checkBridgeJoinAcrossGap(const Json::Rotation& rotation, const Json::Vec3& scale, const std::string& label) {
        NavPower::NavMesh navMesh;
        navMesh.m_aSections.emplace_back();
        navMesh.m_aSections[0].m_aNavGraphs.emplace_back();
        std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        areas.push_back(squareArea(0.0f, 0.0f, 1.0f));
        areas.push_back(squareArea(0.0f, 1.5f, 1.0f));
        const Json::PfBox box("id", "bridge", {0.5f, 1.25f, 0.0f}, scale, rotation, {});

        const std::vector<BridgeJoinResult> results = joinPlannerExcludedBridges(navMesh, {box});
        check(results.size() == 1 && results[0].joined, label + ": the facing edges should be joined");
        check(areas.size() == 3, label + ": one bridge area should be added");
        const NavPower::Area& bridge = areas[2];
        check(bridge.m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED,
            label + ": the bridge should be planner-excluded");
        const std::vector<std::pair<float, float>> expectedCorners{{0, 1}, {1, 1}, {1, 1.5f}, {0, 1.5f}};
        for (size_t i = 0; i < 4; ++i) {
            check(bridge.m_edges[i]->m_pos.X == expectedCorners[i].first &&
                    bridge.m_edges[i]->m_pos.Y == expectedCorners[i].second,
                label + ": bridge corners should reuse the facing edge endpoints in order");
        }
        check(bridge.m_edges[0]->m_pAdjArea == areas[0].m_area && bridge.m_edges[1]->m_pAdjArea == nullptr &&
                bridge.m_edges[2]->m_pAdjArea == areas[1].m_area && bridge.m_edges[3]->m_pAdjArea == nullptr,
            label + ": bridge ends should link to both floors and its sides to nothing");
        check(areas[0].m_edges[2]->m_pAdjArea == bridge.m_area && areas[1].m_edges[0]->m_pAdjArea == bridge.m_area,
            label + ": both floor edges should link back to the bridge");
        check(areas[0].m_edges[1]->m_pAdjArea == nullptr && areas[0].m_edges[3]->m_pAdjArea == nullptr,
            label + ": side edges inside the box should stay unlinked");
    }

    void testBridgeJoinAcrossGap() {
        checkBridgeJoinAcrossGap({0, 0, 0, 1}, {1.2f, 2.0f, 2.0f}, "unrotated box");
        const float halfTurn = std::sqrt(0.5f);
        checkBridgeJoinAcrossGap({0, 0, halfTurn, halfTurn}, {2.0f, 1.2f, 2.0f}, "box turned 90 degrees");
    }

    void testBridgeJoinFindsEdgesLongerThanTheBox() {
        NavPower::NavMesh navMesh;
        navMesh.m_aSections.emplace_back();
        navMesh.m_aSections[0].m_aNavGraphs.emplace_back();
        std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        areas.push_back(squareArea(0.0f, 0.0f, 4.0f));
        areas.push_back(squareArea(0.0f, 4.5f, 4.0f));
        const Json::PfBox box("id", "bridge", {0.5f, 4.25f, 0.0f}, {1.0f, 2.0f, 2.0f}, {0, 0, 0, 1}, {});

        const std::vector<BridgeJoinResult> results = joinPlannerExcludedBridges(navMesh, {box});
        check(results[0].joined, "facing edges whose midpoints are outside the box should still be joined");
        check(areas.size() == 3 && areas[0].m_edges[2]->m_pAdjArea == areas[2].m_area &&
                areas[1].m_edges[0]->m_pAdjArea == areas[2].m_area,
            "the edges crossing the box should be linked to the bridge");
    }

    void testBridgeJoinIgnoresEdgesTouchingTheBoxSide() {
        NavPower::NavMesh navMesh;
        navMesh.m_aSections.emplace_back();
        navMesh.m_aSections[0].m_aNavGraphs.emplace_back();
        std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        areas.push_back(squareArea(0.0f, 0.0f, 1.0f));
        areas.push_back(squareArea(0.0f, 2.0f, 1.0f));
        areas.push_back(squareArea(1.0f, 0.5f, 1.0f));
        areas.push_back(squareArea(1.0f, 1.8f, 1.0f));
        const Json::PfBox box("id", "bridge", {0.5f, 1.5f, 0.0f}, {1.0f, 3.0f, 2.0f}, {0, 0, 0, 1}, {});

        joinPlannerExcludedBridges(navMesh, {box});
        check(areas.size() == 5 && areas[0].m_edges[2]->m_pAdjArea == areas[4].m_area &&
                areas[1].m_edges[0]->m_pAdjArea == areas[4].m_area,
            "the pads inside the box should be joined, not the closer edges that only touch its side");
    }

    void testNavKitSDKModWelcomeVersion() {
        check(GameConnection::welcomeVersion(R"({"type":"welcome","version":"v1.0.0"})") == "v1.0.0",
            "the welcome message's version was not read");
        check(GameConnection::welcomeVersion(R"({"type":"welcome"})") == "",
            "a welcome message without a version should give an empty version");
        check(!GameConnection::welcomeVersion(R"({"type":"sceneLoading"})").has_value(),
            "other messages are not welcome messages");
        check(!GameConnection::welcomeVersion("Done sending entities.").has_value(), "text is not a welcome message");
    }

    void testNavKitSDKModWelcomeGame() {
        check(GameConnection::welcomeGame(R"({"type":"welcome","version":"v1.2.0","game":"KNT"})") == "KNT",
            "the welcome message's game was not read");
        check(GameConnection::welcomeGame(R"({"type":"welcome","version":"v1.1.0"})") == Scene::GAME_HM3,
            "a welcome message from a mod that names no game is from HITMAN 3");
        check(!GameConnection::welcomeGame(R"({"type":"sceneLoading"})").has_value(),
            "other messages are not welcome messages");
        check(Scene::canExtractMeshesFromGameFiles(Scene::GAME_HM3) &&
                Scene::canExtractMeshesFromGameFiles(Scene::GAME_KNT) &&
                Scene::canExtractMeshesFromGameFiles(Scene::GAME_HMA) && !Scene::canExtractMeshesFromGameFiles("H2"),
            "NavKit builds GLBs from the game files of HITMAN 3, 007 First Light and Hitman: Absolution only");
        check(Scene::gameName(Scene::GAME_HMA) == "Hitman: Absolution", "Absolution's name was wrong");
    }

    void testSceneGame() {
        Scene& scene = Scene::getInstance();
        const std::string originalGame = scene.game;

        const auto readGame = [&scene](const std::string& json) {
            const simdjson::padded_string padded(json);
            simdjson::ondemand::parser parser;
            auto document = parser.iterate(padded);
            scene.loadGame(document);
            return scene.game;
        };
        check(
            readGame(R"({"version":1,"game":"HMA","meshes":[]})") == Scene::GAME_HMA, "the scene's game was not read");
        check(readGame(R"({"version":1,"meshes":[]})") == Scene::GAME_HM3, "a scene without a game is from HITMAN 3");

        scene.game = Scene::GAME_KNT;
        const std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("navkit-game-scene-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".json");
        scene.saveScene(path.string());
        {
            std::ifstream savedFile(path);
            const std::string serialized((std::istreambuf_iterator<char>(savedFile)), std::istreambuf_iterator<char>());
            check(serialized.find(R"("game":"KNT")") != std::string::npos, "the saved scene should keep its game");
        }
        std::filesystem::remove(path);
        scene.game = originalGame;
    }

    void testResolveBlenderExecutable() {
        const std::filesystem::path root = std::filesystem::temp_directory_path() / "navkit-blender-path-test";
        std::filesystem::remove_all(root);
        const std::filesystem::path bundle = root / "Blender 4.3.app";
        const std::filesystem::path executable = bundle / "Contents" / "MacOS" / "Blender";
        std::filesystem::create_directories(executable.parent_path());
        std::ofstream(executable) << "blender";
#ifdef __APPLE__
        check(FileUtil::resolveBlenderExecutable(bundle.string()) == executable.string(),
            "a Blender app bundle should resolve to the executable inside it");
#endif
        check(FileUtil::resolveBlenderExecutable(executable.string()) == executable.string(),
            "a Blender executable should be kept as is");
        check(FileUtil::resolveBlenderExecutable(root.string()) == root.string(),
            "a folder that is not a Blender app should be kept as is");
        check(FileUtil::resolveBlenderExecutable("").empty(), "an unset Blender path should stay unset");
        std::filesystem::remove_all(root);
    }

    void testUpdateVersionComparison() {
        check(UpdateChecker::isVersionGreaterThan("2.0.0", "1.99.99"), "major version increase was not detected");
        check(UpdateChecker::isVersionGreaterThan("1.3.0", "1.2.99"), "minor version increase was not detected");
        check(UpdateChecker::isVersionGreaterThan("1.2.4", "1.2.3"), "patch version increase was not detected");
        check(!UpdateChecker::isVersionGreaterThan("1.2.3", "1.2.3"), "equal versions should not be newer");
        check(!UpdateChecker::isVersionGreaterThan("1.2.3", "1.2.4"), "older version was reported as newer");
        check(!UpdateChecker::isVersionGreaterThan("1.2", "1.2.0"),
            "missing trailing version components should compare as zero");
    }

    void testSceneMeshLookup() {
        Scene& scene = Scene::getInstance();
        const std::vector<Json::Mesh> originalMeshes = scene.meshes;
        Json::Mesh farther;
        farther.alocHash = "asset-hash";
        farther.entity.id = "entity-id";
        // The entity positions are in the game's axes and the point is in NavKit's, (x, z, -y) of the game's: the
        // farther mesh would be the nearest if the axes were not converted.
        farther.entity.position = {0.0f, 1.0f, 0.0f};
        Json::Mesh nearest;
        nearest.primHash = "asset-hash";
        nearest.entity.id = "entity-id";
        nearest.entity.position = {0.0f, 0.0f, 1.0f};
        Json::Mesh wrongEntity = nearest;
        wrongEntity.entity.id = "other-entity";
        scene.meshes = {farther, wrongEntity, nearest};
        const float position[3] = {0.0f, 1.0f, 0.0f};

        check(scene.findMeshByHashAndIdAndPos("asset-hash", "entity-id", position) == &scene.meshes[2],
            "scene lookup should select the nearest matching mesh");
        check(scene.findMeshByHashAndIdAndPos("missing-hash", "entity-id", position) == nullptr,
            "scene lookup should return null when no hash matches");
        check(scene.findMeshByHashAndIdAndPos("asset-hash", "missing-id", position) == nullptr,
            "scene lookup should return null when no entity matches");
        scene.meshes = originalMeshes;
    }

    void testGridBoundsFromAirg() {
        Airg& airg = Airg::getInstance();
        Grid& grid = Grid::getInstance();
        ReasoningGrid* const originalReasoningGrid = airg.reasoningGrid;
        const float originalXMin = grid.xMin;
        const float originalYMin = grid.yMin;
        const float originalXMax = grid.xMax;
        const float originalYMax = grid.yMax;
        const float originalSpacing = grid.spacing;
        const int originalWidth = grid.gridWidth;
        auto reasoningGrid = std::make_unique<ReasoningGrid>();
        reasoningGrid->m_Properties.vMin = {-4.0f, -3.0f, -2.0f, 0.0f};
        reasoningGrid->m_Properties.vMax = {5.0f, 6.0f, 2.0f, 0.0f};
        reasoningGrid->m_Properties.fGridSpacing = 2.5f;
        airg.reasoningGrid = reasoningGrid.get();

        grid.loadBoundsFromAirg();
        checkNear(grid.xMin, -4.0f);
        checkNear(grid.yMin, -3.0f);
        checkNear(grid.xMax, 5.0f);
        checkNear(grid.yMax, 6.0f);
        checkNear(grid.spacing, 2.5f);
        check(grid.gridWidth == 4, "grid width should ceil the bounds-to-spacing ratio");

        airg.reasoningGrid = originalReasoningGrid;
        grid.xMin = originalXMin;
        grid.yMin = originalYMin;
        grid.xMax = originalXMax;
        grid.yMax = originalYMax;
        grid.spacing = originalSpacing;
        grid.gridWidth = originalWidth;
    }

    void testReasoningGridAirgRoundTrip() {
        ReasoningGrid original;
        original.m_Properties.vMin = {-10.0f, -20.0f, -30.0f, 1.0f};
        original.m_Properties.vMax = {10.0f, 20.0f, 30.0f, 1.0f};
        original.m_Properties.nGridWidth = 8;
        original.m_Properties.fGridSpacing = 2.25f;
        original.m_Properties.nVisibilityRange = 23;
        original.m_nNodeCount = 2;
        original.m_HighVisibilityBits = {{1, 2, 3}, 7};
        original.m_LowVisibilityBits = {{4, 5}, 9};
        original.m_deadEndData = {{6, 7}, 2};
        original.m_pVisibilityData = {10, 11, 12, 13, 14, 15};

        Waypoint first;
        first.vPos = {-3.0f, -4.0f, 5.0f, 1.0f};
        first.nVisionDataOffset = 0;
        first.nLayerIndex = 2;
        first.nNeighbors[0] = 1;
        Waypoint second;
        second.vPos = {6.0f, 7.0f, -8.0f, 1.0f};
        second.nVisionDataOffset = 3;
        second.nLayerIndex = 4;
        second.nNeighbors[4] = 0;
        original.m_WaypointList = {first, second};

        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() / ("navkit-airg-roundtrip-" + std::to_string(stamp) + ".airg");
        original.writeAirg(path);

        ReasoningGrid loaded;
        loaded.readAirg(path);
        check(loaded.m_nNodeCount == 2 && loaded.m_WaypointList.size() == 2, "AIRG round trip lost waypoint count");
        checkNear(loaded.m_Properties.vMin.y, -20.0f);
        checkNear(loaded.m_Properties.vMax.z, 30.0f);
        check(loaded.m_Properties.nGridWidth == 8 && loaded.m_Properties.nVisibilityRange == 23,
            "AIRG round trip lost grid properties");
        checkNear(loaded.m_Properties.fGridSpacing, 2.25f);
        check(loaded.m_WaypointList[0].nNeighbors[0] == 1 && loaded.m_WaypointList[1].nNeighbors[4] == 0,
            "AIRG round trip lost waypoint connections");
        checkNear(loaded.m_WaypointList[1].vPos.z, -8.0f);
        check(loaded.m_WaypointList[0].nVisionDataOffset == 0 && loaded.m_WaypointList[1].nVisionDataOffset == 3 &&
                loaded.m_WaypointList[1].nLayerIndex == 4,
            "AIRG round trip lost waypoint metadata");
        check(loaded.m_HighVisibilityBits.m_aBytes == original.m_HighVisibilityBits.m_aBytes &&
                loaded.m_HighVisibilityBits.m_nSize == 7,
            "AIRG round trip lost high visibility data");
        check(loaded.m_LowVisibilityBits.m_aBytes == original.m_LowVisibilityBits.m_aBytes &&
                loaded.m_LowVisibilityBits.m_nSize == 9,
            "AIRG round trip lost low visibility data");
        check(loaded.m_deadEndData.m_aBytes == original.m_deadEndData.m_aBytes && loaded.m_deadEndData.m_nSize == 2 &&
                loaded.m_pVisibilityData == original.m_pVisibilityData,
            "AIRG round trip lost dead-end or waypoint visibility data");
        check(loaded.getWaypointVisionData(0) == std::vector<uint8_t>{10, 11, 12},
            "first waypoint visibility range should end at the next waypoint offset");
        check(loaded.getWaypointVisionData(1) == std::vector<uint8_t>{13, 14, 15},
            "last waypoint visibility range should extend to the data end");
        std::filesystem::remove(path);
    }

    void testReasoningGridRejectsInvalidAirg() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() / ("navkit-airg-invalid-" + std::to_string(stamp) + ".airg");
        {
            std::ofstream invalid(path, std::ios::binary);
            invalid << "not an airg file";
        }

        ReasoningGrid target;
        target.m_nNodeCount = 42;
        bool threw = false;
        try {
            target.readAirg(path);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "invalid AIRG input should throw a clear parse error");
        check(target.m_nNodeCount == 42, "failed AIRG load should preserve the existing grid");
        std::filesystem::remove(path);
    }

    void testCrmdFixtureLoading() {
        Crmd crmd;
        crmd.loadCrowdMapData("tests/resources/yacht.crmd", "yacht.crmd");

        const SCrowdMapData* data = crmd.crowdMapData(0);
        check(crmd.crowdMapCount() == 1 && crmd.crowdMapVisibility() == std::vector<bool>{true},
            "CRMD fixture should load successfully and be shown");
        check(data != nullptr, "CRMD fixture should populate crowd-map data");
        check(data->m_nGridSizeX == 163 && data->m_nGridSizeY == 249, "CRMD fixture should load grid dimensions");
        check(data->m_nCellSizeX == 162 && data->m_nCellSizeY == 248,
            "CRMD fixture should load cell dimensions separately from map dimensions");
        check(data->m_GridMap.size() == 163 * 249, "CRMD fixture should load grid map cells");
        check(data->m_CellFlags.size() == 314, "CRMD fixture should load cell flags");
        check(data->m_CellGroups.size() == 314, "CRMD fixture should load cell groups");
        check(data->m_aFlowChannels.size() == 6, "CRMD fixture should load flow channels");

        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path copyPath =
            std::filesystem::temp_directory_path() / ("navkit-crmd-copy-" + std::to_string(stamp) + ".crmd");
        std::filesystem::copy_file(
            "tests/resources/yacht.crmd", copyPath, std::filesystem::copy_options::overwrite_existing);
        crmd.loadCrowdMapData(copyPath.string(), "second.crmd");
        check(crmd.crowdMapCount() == 2 && crmd.crowdMapNames()[1] == "second.crmd" &&
                crmd.crowdMapVisibility() == std::vector<bool>{true, true},
            "loading another CRMD should add it alongside the first and show both");
        crmd.setCrowdMapVisible(0, false);
        crmd.loadCrowdMapData("tests/../tests/resources/yacht.crmd", "again.crmd");
        check(crmd.crowdMapCount() == 2 && crmd.crowdMapNames()[0] == "again.crmd" && crmd.crowdMapVisibility()[0],
            "reopening the same CRMD file should reload it in place, shown, rather than add another");
        crmd.loadCrowdMapData(copyPath.string(), "linked.crmd", FileSource::disk(copyPath.string()), "AB:01");
        check(crmd.crowdMapCount() == 2 &&
                crmd.crowdMapSources()[1] == CrmdSource{FileSource::disk(copyPath.string()), "AB:01"},
            "a CRMD loaded with a crowd key should keep it");
        crmd.loadCrowdMapData("tests/resources/yacht.crmd", "relinked.crmd", FileSource::rpkg("0011"), "AB:01");
        check(crmd.crowdMapCount() == 2 && crmd.crowdMapSources()[1] == CrmdSource{FileSource::rpkg("0011"), "AB:01"},
            "a CRMD for an already loaded crowd should replace it rather than add another");
        std::filesystem::remove(copyPath);
        crmd.setCrowdMapVisible(0, false);
        crmd.setCrowdMapVisible(1, false);
        check(crmd.canSave(), "hidden CRMDs should still be saveable");
        crmd.clear();
        check(crmd.crowdMapCount() == 0 && !crmd.canSave(), "clearing should remove every loaded CRMD");
    }

    void testCrmdSaveRoundTrip() {
        const std::string fixturePath = "tests/resources/yacht.crmd";
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path savedPath =
            std::filesystem::temp_directory_path() / ("navkit-crmd-roundtrip-" + std::to_string(stamp) + ".crmd");
        Crmd crmd;
        crmd.loadCrowdMapData(fixturePath, "yacht.crmd");
        check(crmd.crowdMapCount() == 1, "CRMD fixture should load before saving");
        crmd.saveCrmd(savedPath.string(), 0);

        const auto readBytes = [](const std::filesystem::path& path) {
            std::ifstream stream(path, std::ios::binary);
            return std::vector<char>(std::istreambuf_iterator<char>(stream), {});
        };
        check(readBytes(fixturePath) == readBytes(savedPath), "saved CRMD should be byte-identical to the fixture");

        std::filesystem::remove(savedPath);
    }

    std::vector<unsigned char> readGfxfTestBytes(const std::filesystem::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::vector<unsigned char>(std::istreambuf_iterator<char>(stream), {});
    }

    std::filesystem::path gfxfTestTempPath(const std::string& name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        return std::filesystem::temp_directory_path() / ("navkit-gfxf-" + std::to_string(stamp) + "-" + name);
    }

    void testGfxfLoadExtractsGfx() {
        const std::vector<unsigned char> gfx =
            Gfxf::loadGfxFromFile("tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf");
        const std::vector<unsigned char> extracted =
            Gfxf::extractGfxFromGfxf(readGfxfTestBytes("tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf"));

        check(gfx == extracted, "loading a GFXF should yield the GFX extracted from its container");
        check(gfx.size() == 29682, "extracted GFX should have the vanilla payload size");
        check(std::equal(gfx.begin(), gfx.begin() + 3, "GFX"), "extracted GFX should start with the GFX signature");
        const std::uint32_t declaredLength = static_cast<std::uint32_t>(gfx[4]) |
            static_cast<std::uint32_t>(gfx[5]) << 8 | static_cast<std::uint32_t>(gfx[6]) << 16 |
            static_cast<std::uint32_t>(gfx[7]) << 24;
        check(declaredLength == gfx.size(), "extracted GFX header length should match its payload size");
    }

    void testGfxLoadReadsRawGfx() {
        const std::vector<unsigned char> gfx = Gfxf::loadGfxFromFile("src/resource/map_template.gfx");
        check(gfx == readGfxfTestBytes("src/resource/map_template.gfx"), "loading a raw GFX should return its bytes");
    }

    void testGfxfRejectsInvalidContainers() {
        const auto throws = [](const std::vector<unsigned char>& bytes) {
            try {
                Gfxf::extractGfxFromGfxf(bytes);
            } catch (const std::runtime_error&) {
                return true;
            }
            return false;
        };
        check(throws(readGfxfTestBytes("src/resource/map_template.gfx")), "a raw GFX is not a GFXF container");
        std::vector<unsigned char> truncated =
            readGfxfTestBytes("tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf");
        truncated.resize(truncated.size() / 2);
        check(throws(truncated), "a truncated GFXF should be rejected");
    }

    constexpr size_t gfxfDataSectionOffset = 16;

    std::uint64_t readGfxfPayloadOffset(const std::vector<unsigned char>& gfxf) {
        std::uint64_t value = 0;
        for (size_t i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(gfxf[gfxfDataSectionOffset + i]) << (8 * i);
        }
        return value;
    }

    std::uint32_t readGfxfDataSize(const std::vector<unsigned char>& gfxf) {
        return static_cast<std::uint32_t>(gfxf[8]) << 24 | static_cast<std::uint32_t>(gfxf[9]) << 16 |
            static_cast<std::uint32_t>(gfxf[10]) << 8 | static_cast<std::uint32_t>(gfxf[11]);
    }

    // The game's GFXF files store a 32-bit element count directly before the GFX payload. The glacier_bin1
    // serializer leaves array and string counts out, which the game accepts. Returns the vanilla GFXF as that
    // serializer writes it: without the count, with the payload offset and data size 4 bytes smaller.
    std::vector<unsigned char> withoutBin1ArrayCount(std::vector<unsigned char> gfxf) {
        const std::uint64_t payloadOffset = readGfxfPayloadOffset(gfxf);
        const std::uint32_t dataSize = readGfxfDataSize(gfxf);
        const size_t countPosition = gfxfDataSectionOffset + static_cast<size_t>(payloadOffset) - 4;
        gfxf.erase(gfxf.begin() + static_cast<std::ptrdiff_t>(countPosition),
            gfxf.begin() + static_cast<std::ptrdiff_t>(countPosition + 4));
        const std::uint64_t newOffset = payloadOffset - 4;
        for (size_t i = 0; i < 8; ++i) {
            gfxf[gfxfDataSectionOffset + i] = static_cast<unsigned char>(newOffset >> (8 * i));
        }
        const std::uint32_t newSize = dataSize - 4;
        for (size_t i = 0; i < 4; ++i) {
            gfxf[8 + i] = static_cast<unsigned char>(newSize >> (8 * (3 - i)));
        }
        return gfxf;
    }

    void testGfxfSaveMatchesVanillaGfxf() {
        const std::filesystem::path savedPath = gfxfTestTempPath("vanilla.gfxf");
        const std::vector<unsigned char> vanilla =
            readGfxfTestBytes("tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf");
        const std::vector<unsigned char> gfx = Gfxf::extractGfxFromGfxf(vanilla);

        // The vanilla file carries the count the serializer leaves out: the payload size, right before the payload.
        const std::uint64_t vanillaOffset = readGfxfPayloadOffset(vanilla);
        check(vanillaOffset == 0x44, "the vanilla GFXF payload should follow its 32-bit element count");
        const size_t countPosition = gfxfDataSectionOffset + static_cast<size_t>(vanillaOffset) - 4;
        const std::uint32_t vanillaCount = static_cast<std::uint32_t>(vanilla[countPosition]) |
            static_cast<std::uint32_t>(vanilla[countPosition + 1]) << 8 |
            static_cast<std::uint32_t>(vanilla[countPosition + 2]) << 16 |
            static_cast<std::uint32_t>(vanilla[countPosition + 3]) << 24;
        check(vanillaCount == gfx.size(), "the vanilla GFXF element count should be the GFX payload size");

        check(Gfxf::packGfxToGfxfFile(gfx, savedPath.string()), "packing the extracted GFX should succeed");
        const std::vector<unsigned char> repacked = readGfxfTestBytes(savedPath);
        std::filesystem::remove(savedPath);
        check(readGfxfPayloadOffset(repacked) == 0x40, "the serializer should write the payload without a count");
        check(repacked.size() + 4 == vanilla.size(), "the repacked GFXF should only lack the 4-byte count");
        check(repacked == withoutBin1ArrayCount(vanilla),
            "repacking a vanilla GFXF's GFX should match the vanilla GFXF apart from the missing count");
        check(Gfxf::extractGfxFromGfxf(repacked) == gfx, "the repacked GFXF should read back to the vanilla GFX");
    }

    void testGfxfReadsBothCountLayouts() {
        const std::vector<unsigned char> vanilla =
            readGfxfTestBytes("tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf");
        const std::vector<unsigned char> withoutCount = withoutBin1ArrayCount(vanilla);
        const std::vector<unsigned char> gfx = Gfxf::extractGfxFromGfxf(vanilla);
        check(Gfxf::extractGfxFromGfxf(withoutCount) == gfx,
            "a GFXF without the array count should read to the same GFX as one with it");

        std::vector<unsigned char> wrongSize = vanilla;
        const size_t sizeField = gfxfDataSectionOffset + 8;
        wrongSize[sizeField] = static_cast<unsigned char>(wrongSize[sizeField] - 1);
        bool rejected = false;
        try {
            Gfxf::extractGfxFromGfxf(wrongSize);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        check(rejected, "a GFXF whose payload size disagrees with the GFX header should be rejected");
    }

    void testGfxPackRoundTrip() {
        const std::filesystem::path savedPath = gfxfTestTempPath("roundtrip.gfxf");
        const std::vector<unsigned char> gfx = Gfxf::loadGfxFromFile("src/resource/map_template.gfx");

        check(Gfxf::packGfxToGfxfFile(gfx, savedPath.string()), "packing the GFX should succeed");
        const std::vector<unsigned char> reloaded = Gfxf::loadGfxFromFile(savedPath.string());
        std::filesystem::remove(savedPath);
        check(reloaded == gfx, "a GFX packed into a GFXF should extract back unchanged");
    }

    void testGfxfSaveFromStoredGfx() {
        const std::filesystem::path savedPath = gfxfTestTempPath("saved.gfxf");
        Gfxf& gfxf = Gfxf::getInstance();
        gfxf.setGfxData(Gfxf::loadGfxFromFile("src/resource/map_template.gfx"));

        check(gfxf.canSave(), "Save Gfxf should be enabled once GFX data is stored");
        gfxf.exportGfxfToGfxfFile(savedPath.string());
        const std::vector<unsigned char> reloaded = Gfxf::loadGfxFromFile(savedPath.string());
        std::filesystem::remove(savedPath);
        gfxf.setGfxData({});
        check(!gfxf.state.saving, "Save Gfxf should clear the saving flag when it finishes");
        check(reloaded == readGfxfTestBytes("src/resource/map_template.gfx"),
            "Save Gfxf should write the stored GFX into the GFXF");
    }

    void testGfxSaveFromStoredGfx() {
        const std::filesystem::path savedPath = gfxfTestTempPath("saved.gfx");
        Gfxf& gfxf = Gfxf::getInstance();
        const std::vector<unsigned char> gfx = Gfxf::loadGfxFromFile("src/resource/map_template.gfx");
        gfxf.setGfxData(gfx);

        check(gfxf.canSave(), "Save Gfx should be enabled once GFX data is stored");
        gfxf.exportGfxToGfxFile(savedPath.string());
        const std::vector<unsigned char> saved = readGfxfTestBytes(savedPath);
        const std::vector<unsigned char> reloaded = Gfxf::loadGfxFromFile(savedPath.string());
        std::filesystem::remove(savedPath);
        check(!gfxf.state.saving, "Save Gfx should clear the saving flag when it finishes");
        check(saved == gfx, "Save Gfx should write the raw GFX, without a Gfxf container");
        check(reloaded == gfx, "a saved GFX should load back unchanged");

        gfxf.clear();
        check(!gfxf.canSave(), "clearing the map should leave nothing to save");
    }

    Json::Entity crowdTestBox(const std::string& name, const Json::Vec3& position, const Json::Vec3& size) {
        Json::Entity box;
        box.name = name;
        box.position = position;
        box.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        box.scale = {"SVector3", size};
        return box;
    }

    Json::Crowd syntheticCrowd() {
        Json::Crowd crowd;
        crowd.name = "Synthetic";
        crowd.globalSize = {4.0f, 4.0f, 2.0f};
        crowd.cellSize = 0.5f;
        crowd.navMeshShrink = 0.0f;
        crowd.exclusionBoxIndices.push_back(1);
        Json::CrowdTeleport exit;
        exit.name = "West";
        exit.exitZone = crowdTestBox("WestZone", {-1.75f, 0.0f, 0.0f}, {0.6f, 4.2f, 2.0f});
        exit.exitActionScared = TeleportActionType::LEAVE_CROWD;
        crowd.teleports.push_back(exit);
        Json::CrowdGroupBox group;
        static_cast<Json::Entity&>(group) = crowdTestBox("East", {1.5f, -1.5f, 0.0f}, {1.1f, 1.1f, 2.0f});
        crowd.groupBoxes.push_back(group);
        return crowd;
    }

    CrowdMapBuilder::SceneVolumes syntheticSceneVolumes() {
        static const std::vector<Json::Entity> boxes = {
            crowdTestBox("Unreferenced", {-0.5f, -1.5f, 0.0f}, {0.9f, 0.9f, 2.0f}),
            crowdTestBox("Pillar", {0.5f, 0.5f, 0.0f}, {0.9f, 0.9f, 2.0f}),
            crowdTestBox("FlowEast", {-1.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 2.0f}),
            crowdTestBox("EastCorner", {1.75f, -1.75f, 0.0f}, {0.6f, 0.6f, 2.0f})};
        static const std::vector<Json::VolumeSphere> spheres;
        static const std::vector<Json::VolumeShape> shapes;
        return {boxes, spheres, shapes};
    }

    std::vector<glm::dvec3> syntheticFloor(const double slope = 0.0) {
        const auto corner = [slope](const double x, const double y) { return glm::dvec3(x, y, slope * x); };
        return {corner(-3, -3), corner(3, -3), corner(3, 3), corner(-3, -3), corner(3, 3), corner(-3, 3)};
    }

    size_t syntheticCell(const int x, const int y) {
        return static_cast<size_t>(y) * 8 + x;
    }

    float crmdPointHeight(const CrowdMapBuilder::CrowdMap& map, const size_t index) {
        return static_cast<float>(map.gridMap[index].heightOffset) * map.heightScale + map.heightBias;
    }

    void testCrmdBuilderFromSyntheticFloor() {
        const Json::Crowd crowd = syntheticCrowd();
        CrowdMapBuilder::Report report;
        const CrowdMapBuilder::CrowdMap map =
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), syntheticFloor(), {}, report);

        check(map.cellsX == 8 && map.cellsY == 8, "crowd map should have size / cell size cells");
        check(map.gridMap.size() == 81, "crowd map should have one grid point per cell corner");
        check(report.gridPointsOnGeometry == 80 && report.gridPointsOffGrid == 1,
            "only the grid point whose floor hit is inside the pillar exclusion should be off the grid");
        check(report.walkableCells == 60, "the four cells around the excluded grid point should not be walkable");
        check(report.exitCells == std::vector<size_t>{8}, "the exit zone should cover the west column");
        check(report.groupCells == std::vector<size_t>{4}, "the group box should cover four cells");
        check(map.cellFlags.size() == CrowdMapBuilder::cellsPerBlock && map.cellGroups.size() == map.cellFlags.size(),
            "cell arrays should be padded to whole blocks");
        const auto cell = syntheticCell;
        check(map.cellFlags[cell(4, 4)] == 0, "excluded cells should not be walkable");
        check(map.cellFlags[cell(0, 3)] == (CrowdMapBuilder::cellFlagWalkable | CrowdMapBuilder::cellFlagTeleportOut),
            "exit cells should be walkable teleport-out cells");
        check(map.cellGroups[cell(6, 0)] == 0 && map.cellGroups[cell(0, 0)] == CrowdMapBuilder::noGroup,
            "group cells should carry the group index");

        check(map.flowChannels.size() == 3 && map.groupFlowStartChannel == 2,
            "flow channels should be ambient flow, then exits, then groups");
        check(map.flowChannels[0].costs.empty() &&
                std::ranges::all_of(map.flowChannels[0].directions,
                    [](const uint8_t direction) { return direction == CrowdMapBuilder::noDirection; }),
            "channel 0 should have no directions without flow boxes");
        check(map.flowChannels[1].costs[cell(0, 1)] == 0, "exit cells should cost nothing in their own channel");
        check(map.flowChannels[1].directions[cell(2, 1)] == 60, "a cell east of the west exit should flow west");
        check(map.flowChannels[1].costs[cell(4, 4)] == CrowdMapBuilder::unreachableCost,
            "excluded cells should be unreachable");
        check(map.flowChannels[2].costs[cell(7, 1)] == 0, "group cells should cost nothing in their own channel");
        check(std::ranges::max(map.flowChannels[1].costs, {},
                  [](const uint16_t cost) { return cost == CrowdMapBuilder::unreachableCost ? 0 : cost; }) == 65534 ||
                std::ranges::max(map.flowChannels[2].costs, {},
                    [](const uint16_t cost) { return cost == CrowdMapBuilder::unreachableCost ? 0 : cost; }) == 65534,
            "the most expensive reachable cell across all channels should cost 65534");
        for (size_t i = 0; i < map.gridMap.size(); ++i) {
            checkNear(crmdPointHeight(map, i), 0.0f, 1e-3f);
        }

        CrowdMapBuilder::Report withoutGlbReport;
        bool threwWithoutGlb = false;
        try {
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), {}, {}, withoutGlbReport);
        } catch (const std::runtime_error&) {
            threwWithoutGlb = true;
        }
        check(threwWithoutGlb, "building without ground geometry under the crowd should fail");

        Json::Crowd danglingCrowd = crowd;
        danglingCrowd.exclusionShapeIndices.push_back(0);
        CrowdMapBuilder::Report danglingReport;
        bool threwOnDanglingIndex = false;
        try {
            CrowdMapBuilder::build(danglingCrowd, syntheticSceneVolumes(), syntheticFloor(), {}, danglingReport);
        } catch (const std::runtime_error&) {
            threwOnDanglingIndex = true;
        }
        check(threwOnDanglingIndex, "a crowd volume index past the end of its scene list should fail the build");

        const std::vector<float> recastVerts = {-3.0f, -0.1f, 3.0f, 3.0f, -0.1f, 3.0f, 3.0f, -0.1f, -3.0f, -3.0f, -0.1f,
            -3.0f, 100.0f, 0.0f, 0.0f, 101.0f, 0.0f, 0.0f, 100.0f, 0.0f, -1.0f};
        const std::vector<int> tris = {0, 1, 2, 0, 2, 3, 4, 5, 6};
        const std::vector<glm::dvec3> glbTriangles =
            CrowdMapBuilder::groundTrianglesNearCrowd(crowd, recastVerts.data(), tris.data(), 3);
        check(glbTriangles.size() == 6, "only GLB triangles near the crowd box should be kept");
        checkNear(static_cast<float>(glbTriangles[2].y), 3.0f);
        checkNear(static_cast<float>(glbTriangles[2].z), -0.1f);
        CrowdMapBuilder::Report snappedReport;
        const CrowdMapBuilder::CrowdMap snapped =
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), syntheticFloor(), glbTriangles, snappedReport);
        for (size_t i = 0; i < snapped.gridMap.size(); ++i) {
            if (snapped.gridMap[i].onNavGrid != CrowdMapBuilder::offNavGrid) {
                checkNear(crmdPointHeight(snapped, i), -0.1f, 1e-3f);
            }
        }

        Crmd crmd;
        crmd.setCrowdMap(map, crowd.name, "synthetic-crowd");
        const SCrowdMapData* data = crmd.crowdMapData(0);
        check(data != nullptr && data->m_nCellSizeX == 8 && data->m_CellFlags.size() == 1 &&
                data->m_aFlowChannels.size() == 3 && data->m_aFlowChannels[1].m_aFlowCost.size() == 64,
            "a built crowd map should become the loaded CRMD");
        crmd.setCrowdMap(snapped, crowd.name, "other-crowd");
        crmd.setCrowdMap(map, crowd.name, "synthetic-crowd");
        check(crmd.crowdMapCount() == 2, "rebuilding a crowd should replace its CRMD rather than add another");

        Json::Crowd keyed;
        check(Crmd::crowdKey(keyed).empty(), "a crowd without an id has no key");
        keyed.id = "0123456789abcdef";
        check(Crmd::crowdKey(keyed) == "0123456789abcdef", "a crowd without a tblu is keyed by its id");
        keyed.tblu = "00ABCDEF01234567";
        check(Crmd::crowdKey(keyed) == "00ABCDEF01234567:0123456789abcdef", "a crowd key holds its tblu and id");
    }

    void testCrmdBuilderReservesChannelsForSkippedExits() {
        Json::Crowd crowd = syntheticCrowd();
        crowd.teleports[0].exitZone->position = {50.0f, 50.0f, 0.0f};
        CrowdMapBuilder::Report report;
        const CrowdMapBuilder::CrowdMap map =
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), syntheticFloor(), {}, report);
        check(report.skippedExits == std::vector<std::string>{"West"} && report.exitCells.empty(),
            "an exit that covers no walkable cells should be skipped and reported");
        check(map.flowChannels.size() == 3 && map.groupFlowStartChannel == 1,
            "a skipped exit should still reserve a channel, left after the group channels");
        check(std::ranges::all_of(map.flowChannels[2].directions, [](const uint8_t d) { return d == 0; }) &&
                std::ranges::all_of(map.flowChannels[2].costs, [](const uint16_t c) { return c == 0; }),
            "the reserved channel of a skipped exit should be all zeros");
        check(std::ranges::none_of(map.cellFlags,
                  [](const uint8_t flags) { return (flags & CrowdMapBuilder::cellFlagTeleportOut) != 0; }),
            "a skipped exit should not mark teleport-out cells");
    }

    void testCrmdBuilderAmbientFlowAndTeleportIn() {
        Json::Crowd crowd = syntheticCrowd();
        crowd.flowBoxTwoWayIndices.push_back(2);
        crowd.teleports[0].enterZone = crowdTestBox("EastEnter", {1.75f, 0.0f, 0.0f}, {0.6f, 4.2f, 2.0f});
        CrowdMapBuilder::Report report;
        const CrowdMapBuilder::CrowdMap map =
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), syntheticFloor(), {}, report);
        check(map.flowChannels[0].directions[syntheticCell(1, 6)] == CrowdMapBuilder::directionTwoWay,
            "a cell in an east-facing two-way flow box should flow east with the two-way bit");
        check(map.flowChannels[0].directions[syntheticCell(5, 1)] == CrowdMapBuilder::noDirection,
            "a cell outside every flow box should have no ambient direction");
        check((map.cellFlags[syntheticCell(7, 5)] & CrowdMapBuilder::cellFlagTeleportIn) != 0 &&
                (map.cellFlags[syntheticCell(6, 5)] & CrowdMapBuilder::cellFlagTeleportIn) == 0,
            "cells inside a teleport enter zone should be flagged");
    }

    void testCrmdBuilderSplineLanesSpanFlowWidth() {
        Json::Crowd crowd = syntheticCrowd();
        crowd.flowBoxTwoWayIndices.push_back(2);
        Json::CrowdSplineFlow spline;
        spline.transform.x = {1.0f, 0.0f, 0.0f};
        spline.transform.y = {0.0f, 1.0f, 0.0f};
        spline.transform.z = {0.0f, 0.0f, 1.0f};
        spline.flowWidth = 1.5f;
        spline.widthTessellation = 0.5f;
        spline.lengthTessellation = 0.25f;
        spline.points = {{1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}};
        crowd.splineFlows.push_back(spline);
        const auto northDirection = static_cast<uint8_t>(30);

        CrowdMapBuilder::Report report;
        const CrowdMapBuilder::CrowdMap map =
            CrowdMapBuilder::build(crowd, syntheticSceneVolumes(), syntheticFloor(), {}, report);
        const auto& directions = map.flowChannels[0].directions;
        check(directions[syntheticCell(4, 3)] == northDirection && directions[syntheticCell(5, 3)] == northDirection &&
                directions[syntheticCell(6, 3)] == northDirection,
            "spline lanes should steer every cell across the flow width");
        check(directions[syntheticCell(7, 3)] == CrowdMapBuilder::noDirection,
            "spline lanes start at one edge, so the last lane stops one spacing short of the other");
    }

    void testCrmdBuilderGroupSeedPointsAndExclusions() {
        Json::Crowd seeded = syntheticCrowd();
        seeded.groupBoxes[0].seedPointIndices.push_back(3);
        CrowdMapBuilder::Report seededReport;
        const CrowdMapBuilder::CrowdMap seededMap =
            CrowdMapBuilder::build(seeded, syntheticSceneVolumes(), syntheticFloor(), {}, seededReport);
        check(seededReport.groupCells == std::vector<size_t>{1} && seededMap.cellGroups[syntheticCell(6, 0)] == 0,
            "seed points should limit a group's flow sources but not its membership");

        Json::Crowd excluded = syntheticCrowd();
        excluded.groupBoxes[0].exclusionBoxIndices.push_back(3);
        CrowdMapBuilder::Report excludedReport;
        const CrowdMapBuilder::CrowdMap excludedMap =
            CrowdMapBuilder::build(excluded, syntheticSceneVolumes(), syntheticFloor(), {}, excludedReport);
        check(excludedReport.groupCells == std::vector<size_t>{3} &&
                excludedMap.cellGroups[syntheticCell(7, 0)] == CrowdMapBuilder::noGroup,
            "a group's exclusion boxes should remove cells from the group");
    }

    void testWaypointConnectivityMapGeneration() {
        Airg& airg = Airg::getInstance();
        GridGenerator& generator = GridGenerator::getInstance();
        ReasoningGrid* const originalGrid = airg.reasoningGrid;
        const auto originalCells = generator.waypointCells;
        const auto originalWaypointMap = generator.m_WaypointMap;
        auto grid = std::make_unique<ReasoningGrid>();
        grid->m_Properties.vMin = {0.0f, 0.0f, 0.0f, 1.0f};
        grid->m_Properties.nGridWidth = 3;
        grid->m_Properties.fGridSpacing = 2.0f;
        Pathfinding::SGCell firstCell;
        firstCell.fZ = 0.0f;
        firstCell.m_Points.push_back({0.5f, 1.5f, 2.0f, 0.0f});
        Pathfinding::SGCell secondCell;
        secondCell.fZ = 3.0f;
        secondCell.m_Points.push_back({2.5f, 1.5f, 4.0f, 0.0f});
        Pathfinding::SGCell outOfBoundsCell;
        outOfBoundsCell.fZ = 0.0f;
        outOfBoundsCell.m_Points.push_back({6.5f, 1.5f, 1.0f, 0.0f});
        generator.waypointCells = {{0, {firstCell}}, {1, {secondCell}}, {2, {outOfBoundsCell}}};
        airg.reasoningGrid = grid.get();

        generator.GenerateWaypointConnectivityMap();
        check(grid->m_WaypointList.size() == 2 && grid->m_nNodeCount == 2,
            "connectivity-map generation should skip out-of-bounds candidate cells");
        check(grid->m_WaypointList[0].xi == 0 && grid->m_WaypointList[0].yi == 0 && grid->m_WaypointList[0].zi == 2,
            "first generated waypoint has incorrect grid coordinates");
        checkNear(grid->m_WaypointList[0].vPos.z, 2.001f);
        check(grid->m_WaypointList[0].nLayerIndex == -1,
            "generated waypoint should remain unlayered until layer generation");
        check(generator.m_WaypointMap.at(0) == std::vector<int>{0} &&
                generator.m_WaypointMap.at(1) == std::vector<int>{1},
            "generated waypoint-to-cell mapping is incorrect");

        airg.reasoningGrid = originalGrid;
        generator.waypointCells = originalCells;
        generator.m_WaypointMap = originalWaypointMap;
    }

    void testWaypointLayerGeneration() {
        Airg& airg = Airg::getInstance();
        GridGenerator& generator = GridGenerator::getInstance();
        ReasoningGrid* const originalGrid = airg.reasoningGrid;
        const auto originalWaypointMap = generator.m_WaypointMap;
        auto grid = std::make_unique<ReasoningGrid>();
        grid->m_Properties.vMin = {0.0f, 0.0f, 0.0f, 1.0f};
        grid->m_Properties.nGridWidth = 2;
        grid->m_Properties.fGridSpacing = 2.0f;
        Waypoint lower;
        lower.vPos = {0.5f, 0.5f, 0.0f, 1.0f};
        lower.nLayerIndex = -1;
        Waypoint upper;
        upper.vPos = {0.5f, 0.5f, 3.0f, 1.0f};
        upper.nLayerIndex = -1;
        grid->m_WaypointList = {lower, upper};
        airg.reasoningGrid = grid.get();
        generator.m_WaypointMap = {{0, {0, 1}}};

        generator.GenerateLayerIndices();
        check(grid->m_WaypointList[0].nLayerIndex == 0, "first waypoint in a cell should be assigned the first layer");
        check(grid->m_WaypointList[1].nLayerIndex == 1,
            "stacked waypoint in the same cell should receive a separate layer");

        airg.reasoningGrid = originalGrid;
        generator.m_WaypointMap = originalWaypointMap;
    }

    void testVisionDataTypes() {
        constexpr std::array<std::pair<int, std::string_view>, 8> types = {{{556, "blue"}, {1110, "red"},
            {1664, "indigo"}, {2218, "yellow"}, {2772, "purple"}, {3326, "teal"}, {3880, "white"}, {0, "black"}}};
        for (const auto& [size, expectedName] : types) {
            const VisionData data = VisionData::GetVisionDataType(size);
            check(data.getName() == expectedName, "visibility size mapped to the wrong type");
            checkNear(data.getColor().w, 0.6f);
        }
    }

    void testPackedWaypointVisibilityLookup() {
        ReasoningGrid grid;
        grid.m_Properties.vMin = {0.0f, 0.0f, 0.0f, 1.0f};
        grid.m_Properties.vMax = {4.0f, 4.0f, 1.0f, 1.0f};
        grid.m_Properties.nGridWidth = 4;
        grid.m_Properties.fGridSpacing = 1.0f;
        grid.m_Properties.nVisibilityRange = 1;

        for (const auto& [x, y, layer] : {std::tuple{1.5f, 1.5f, 1}, std::tuple{2.5f, 1.5f, 7},
                 std::tuple{0.5f, 1.5f, 7}, std::tuple{1.5f, 2.5f, 7}, std::tuple{3.5f, 3.5f, 7}}) {
            Waypoint waypoint;
            waypoint.vPos = {x, y, 0.0f, 1.0f};
            waypoint.nLayerIndex = layer;
            waypoint.nVisionDataOffset = static_cast<uint32_t>(grid.m_pVisibilityData.size());
            grid.m_WaypointList.push_back(waypoint);
            grid.m_pVisibilityData.insert(grid.m_pVisibilityData.end(), 9, 0);
        }
        grid.m_pVisibilityData[0] = 1;
        grid.m_pVisibilityData[2] = 7;
        const auto setBit = [&grid](const size_t recordOffset, const size_t bitIndex) {
            grid.m_pVisibilityData[recordOffset + 4 + bitIndex / 8] |= static_cast<uint8_t>(1u << (bitIndex % 8));
        };
        setBit(0, 4);
        setBit(0, 13);
        setBit(0, 21);
        setBit(0, 32);

        const auto selfVisibility = grid.getVisibility(0, 0);
        check(selfVisibility.has_value() && selfVisibility->low && selfVisibility->high,
            "source-layer visibility should read the first packed layer in low/high channel order");
        const auto otherLayerVisibility = grid.getVisibility(0, 1);
        check(otherLayerVisibility.has_value() && otherLayerVisibility->low && !otherLayerVisibility->high,
            "other-layer low visibility should decode from its layer offset and LSB-first bit position");
        const auto highOnlyVisibility = grid.getVisibility(0, 2);
        check(highOnlyVisibility.has_value() && !highOnlyVisibility->low && highOnlyVisibility->high,
            "other-layer high visibility should decode independently from the low channel");
        check(!grid.getVisibility(0, 4).has_value(),
            "visibility lookup should reject targets outside the source waypoint range");
    }

    void testSceneSaveSerializesCollections() {
        Scene& scene = Scene::getInstance();
        scene.version = 17;
        scene.meshes.clear();
        Json::Mesh mesh;
        mesh.alocHash = "aloc";
        mesh.primHash = "prim";
        mesh.roomName = "room";
        mesh.roomFolderName = "folder";
        mesh.isWater = true;
        mesh.entity.id = "mesh-id";
        mesh.entity.name = "mesh-name";
        mesh.entity.position = {1.0f, 2.0f, 3.0f};
        mesh.entity.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        mesh.entity.scale = {"SVector3", {1.0f, 1.0f, 1.0f}};
        scene.meshes.push_back(mesh);

        const std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("navkit-scene-serialization-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
        scene.saveScene(path.string());
        {
            std::ifstream savedFile(path);
            const std::string serialized((std::istreambuf_iterator<char>(savedFile)), std::istreambuf_iterator<char>());
            check(serialized.find(R"("version":17)") != std::string::npos, "saved scene has the wrong version");
            check(serialized.find(R"("alocHash":"aloc")") != std::string::npos,
                "saved scene did not serialize its mesh list");
            check(serialized.find(R"("isWater":true)") != std::string::npos,
                "saved scene did not serialize the mesh water flag");
            check(serialized.find(R"("pfSeedPoints":[])") != std::string::npos,
                "empty scene collections should serialize as empty arrays");
        }
        scene.meshes.clear();
        scene.version = 2;
        std::filesystem::remove(path);
    }

    void testMeshCpuProperties() {
        const std::vector<Vertex> vertices = {{{-1.0f, 2.0f, 0.0f}, {}, {1.0f, 1.0f, 1.0f, 1.0f}, {}},
            {{3.0f, -2.0f, 5.0f}, {}, {1.0f, 1.0f, 1.0f, 0.5f}, {}}};
        Mesh blended(vertices, {0, 1}, {});
        checkNear(blended.aabbMin.x, -1.0f);
        checkNear(blended.aabbMin.y, -2.0f);
        checkNear(blended.aabbMax.x, 3.0f);
        checkNear(blended.aabbMax.z, 5.0f);
        check(blended.isTransparent, "partially transparent vertex should mark mesh transparent");
        check(blended.isBlended, "partially transparent vertex should mark mesh blended");
        check(blended.VAO == 0 && blended.VBO == 0 && blended.EBO == 0,
            "CPU mesh construction should not allocate OpenGL resources");

        Texture rgba{};
        rgba.uploadFormat = GL_RGBA;
        Mesh alphaTexture({}, {}, {rgba});
        check(alphaTexture.isTransparent, "RGBA texture should mark mesh transparent");
        check(!alphaTexture.isBlended, "RGBA texture alone should not classify vertex blending");

        rgba.data = {255, 255, 255, 255, 255, 255, 255, 128};
        rgba.hasBlendedAlpha = true;
        Mesh blendedTexture({}, {}, {rgba});
        check(blendedTexture.isTransparent, "RGBA texture should mark mesh transparent");
        check(blendedTexture.isBlended, "texture alpha should mark mesh blended");

        rgba.data = {255, 255, 255, 0, 255, 255, 255, 25};
        rgba.hasBlendedAlpha = false;
        Mesh cutoutTexture({}, {}, {rgba});
        check(cutoutTexture.isTransparent, "cutout texture should mark mesh transparent");
        check(!cutoutTexture.isBlended, "fully transparent texels should not mark mesh blended");

        Mesh opaque({{{0.0f, 0.0f, 0.0f}, {}, {1.0f, 1.0f, 1.0f, 1.0f}, {}}}, {}, {});
        check(!opaque.isTransparent && !opaque.isBlended, "opaque vertex should remain opaque");
    }

    void testModelMeshBatching() {
        aiMesh source;
        source.mNumVertices = 3;
        source.mVertices = new aiVector3D[3]{{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
        source.mNumFaces = 1;
        source.mFaces = new aiFace[1];
        source.mFaces[0].mNumIndices = 3;
        source.mFaces[0].mIndices = new unsigned int[3]{0, 1, 2};
        std::vector<Texture> loadedTextures;

        Mesh batch = Model::processBatchedMeshes({&source}, nullptr, {}, loadedTextures);
        check(batch.vertices.size() == 3 && batch.indices == std::vector<unsigned int>{0, 1, 2},
            "model batching should copy vertices and face indices");
        checkNear(batch.vertices[1].position.x, 1.0f);
        checkNear(batch.vertices[2].position.y, 1.0f);
        checkNear(batch.vertices[0].normal.x, 0.0f);
        checkNear(batch.vertices[0].color.w, 1.0f);
        check(loadedTextures.empty(), "batching without a scene should not attempt material texture loads");
    }

    void testRecastAdapterGeometrySurface() {
        const Vec3 recast = RecastAdapter::convertFromNavPowerToRecast({2.0f, 3.0f, 4.0f});
        checkNear(recast.X, 2.0f);
        checkNear(recast.Y, 4.0f);
        checkNear(recast.Z, -3.0f);
        const Vec3 navPower = RecastAdapter::convertFromRecastToNavPower(recast);
        checkNear(navPower.X, 2.0f);
        checkNear(navPower.Y, 3.0f);
        checkNear(navPower.Z, 4.0f);

        check(RecastAdapter::getEdges(nullptr, 1).empty(), "edge lookup without a query should be empty");
        RecastAdapter& adapter = RecastAdapter::getInstance();
        const Vec3 fallbackNormal = adapter.calculateNormal(nullptr, 1);
        const Vec3 fallbackCentroid = adapter.calculateCentroid(nullptr, 1);
        checkNear(fallbackNormal.X, 0.0f);
        checkNear(fallbackNormal.Y, 1.0f);
        checkNear(fallbackNormal.Z, 0.0f);
        checkNear(fallbackCentroid.GetMagnitude(), 0.0f);
        check(adapter.getPoly(-1, 0) == 0, "invalid Recast tile should not produce a polygon reference");
        check(adapter.getClosestPolys(nullptr, {}, 5).empty(), "polygon query without a query object should be empty");
        check(adapter.getClosestReachablePolys(nullptr, {}, 1, 5).empty(),
            "reachable polygon query without a query object should be empty");
        auto scene = std::make_unique<aiScene>();
        scene->mRootNode = new aiNode();
        scene->mRootNode->mTransformation.a4 = 100.0f;
        scene->mRootNode->mTransformation.b4 = 5.0f;
        scene->mRootNode->mTransformation.c4 = 7.0f;
        scene->mRootNode->mNumMeshes = 1;
        scene->mRootNode->mMeshes = new unsigned int[1]{0};
        scene->mNumMaterials = 1;
        scene->mMaterials = new aiMaterial*[1]{new aiMaterial()};
        scene->mNumTextures = 1;
        scene->mTextures = new aiTexture*[1]{new aiTexture()};
        constexpr std::array<unsigned char, 70> pngData = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00,
            0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
            0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf,
            0xc0, 0xf0, 0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
            0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
        scene->mTextures[0]->mWidth = static_cast<unsigned int>(pngData.size());
        scene->mTextures[0]->mHeight = 0;
        scene->mTextures[0]->pcData = new aiTexel[(pngData.size() + sizeof(aiTexel) - 1) / sizeof(aiTexel)];
        std::copy(pngData.begin(), pngData.end(), reinterpret_cast<unsigned char*>(scene->mTextures[0]->pcData));
        std::copy_n("png", 3, scene->mTextures[0]->achFormatHint);
        aiString embeddedTexturePath;
        embeddedTexturePath.Set("*0");
        scene->mMaterials[0]->AddProperty(&embeddedTexturePath, AI_MATKEY_TEXTURE(aiTextureType_DIFFUSE, 0));
        scene->mNumMeshes = 1;
        scene->mMeshes = new aiMesh*[1]{new aiMesh()};
        aiMesh* mesh = scene->mMeshes[0];
        mesh->mMaterialIndex = 0;
        mesh->mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
        const std::array<aiVector3D, 10> vertices = {{{0, 0, 0}, {3, 0, 0}, {3, 0, -3}, {0, 0, -3}, {4, 0, -3},
            {4, 0, 0}, {7, 0, 0}, {7, 0, -3}, {10, 0, 0}, {10, 0, -3}}};
        mesh->mNumVertices = static_cast<unsigned int>(vertices.size());
        mesh->mVertices = new aiVector3D[vertices.size()];
        std::copy(vertices.begin(), vertices.end(), mesh->mVertices);
        mesh->mTextureCoords[0] = new aiVector3D[vertices.size()]{};
        constexpr std::array<std::array<unsigned int, 3>, 6> faces = {
            {{0, 1, 2}, {0, 2, 3}, {4, 5, 6}, {4, 6, 7}, {7, 6, 8}, {7, 8, 9}}};
        mesh->mNumFaces = static_cast<unsigned int>(faces.size());
        mesh->mFaces = new aiFace[faces.size()];
        for (size_t i = 0; i < faces.size(); ++i) {
            mesh->mFaces[i].mNumIndices = 3;
            mesh->mFaces[i].mIndices = new unsigned int[3]{faces[i][0], faces[i][1], faces[i][2]};
        }
        const std::filesystem::path geometryPath = std::filesystem::temp_directory_path() /
            ("NavKitTestGeometry_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".glb");
        Assimp::Exporter exporter;
        check(exporter.Export(scene.get(), "glb2", geometryPath.string()) == AI_SUCCESS,
            "Assimp should export test geometry as GLB");
        Model loadedModel;
        loadedModel.loadModelData(geometryPath.string());
        check(!loadedModel.texturesLoaded.empty(), "GLB loader should discover its embedded material texture");
        check(loadedModel.texturesLoaded[0].loaded, "GLB loader should load its embedded material texture");
        check(!loadedModel.meshes.empty() && !loadedModel.meshes[0].vertices.empty(),
            "GLB loader should load mesh vertices");
        checkNear(loadedModel.meshes[0].vertices[0].position.x, 100.0f);
        checkNear(loadedModel.meshes[0].vertices[0].position.y, 5.0f);
        checkNear(loadedModel.meshes[0].vertices[0].position.z, 7.0f);
        check(adapter.loadInputGeom(geometryPath.string()), "Recast adapter should load test GLB geometry");
        check(adapter.getVertCount() == 10, "Recast adapter loaded the wrong vertex count");
        check(adapter.getTriCount() == 6, "Recast adapter loaded the wrong triangle count");
        checkNear(adapter.inputGeom->getMesh()->getVerts()[0], 100.0f);
        checkNear(adapter.inputGeom->getMesh()->getVerts()[1], 5.0f);
        checkNear(adapter.inputGeom->getMesh()->getVerts()[2], 7.0f);
        ReasoningGrid vision;
        vision.m_Properties.fGridSpacing = 1;
        vision.m_Properties.nVisibilityRange = 1;
        vision.m_Properties.vMin = {100, -7, 0, 1};
        Waypoint below, above;
        below.vPos = {100.5f, -6.5f, 4, 1};
        above.vPos = {101.0f, -6.5f, 6, 1};
        above.nLayerIndex = 1;
        vision.m_WaypointList = {below, above};
        const auto savedThreads = Threading::getMaxThreads();
        Threading::setMaxThreads(1);
        GridGenerator::addVisibilityData(&vision);
        const auto serialVision = vision.m_pVisibilityData;
        Threading::setMaxThreads(4);
        GridGenerator::addVisibilityData(&vision);
        check(vision.m_pVisibilityData == serialVision, "parallel collision visibility differs from serial");
        Threading::setMaxThreads(savedThreads);
        const auto forward = vision.getVisibility(0, 1), reverse = vision.getVisibility(1, 0);
        check(forward && !forward->low && forward->high, "collision floor should block only the low ray");
        check(reverse && !reverse->low && reverse->high, "collision must block from either triangle side");
        float rayStart[3] = {100.5f, 4.6f, 6.5f}, rayEnd[3] = {101.0f, 6.6f, 6.5f};
        float hitTime = 1;
        const bool directHit = adapter.inputGeom->raycastMesh(rayStart, rayEnd, hitTime) != -1;
        std::swap_ranges(rayStart, rayStart + 3, rayEnd);
        const bool reverseHit = adapter.inputGeom->raycastMesh(rayStart, rayEnd, hitTime) != -1;
        check(directHit || reverseHit, "generated blocked bit must agree with direct collision raycast");
        std::error_code removeError;
        std::filesystem::remove(geometryPath, removeError);

        const float minimum[3] = {-2.0f, -1.0f, -4.0f};
        const float maximum[3] = {12.0f, 3.0f, 2.0f};
        adapter.setMeshBBox(minimum, maximum);
        check(adapter.tileMesh->maxTiles > 0 && adapter.tileMesh->maxPolysPerTile > 0,
            "tile settings should remain valid after setting a mesh bound");
    }

    /// A GLB like an instance or copy scene mesh build's: one triangle mesh with no material, used by two nodes
    /// named <hash>_<entity ID> and moved to x = 10 and x = -20.
    std::string buildSharedMeshGlb() {
        const float positions[] = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
        const std::string json =
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],)"
            R"("nodes":[{"name":"00000000000000AA_00000000000000a1","mesh":0,"translation":[10,0,0]},)"
            R"({"name":"00000000000000AA_00000000000000a2","mesh":0,"translation":[-20,0,0]}],)"
            R"("meshes":[{"name":"00000000000000AA","primitives":[{"attributes":{"POSITION":0}}]}],)"
            R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
            R"("min":[0,0,0],"max":[1,0,1]}],"bufferViews":[{"buffer":0,"byteLength":36}],)"
            R"("buffers":[{"byteLength":36}]})";
        std::string paddedJson = json + std::string((4 - json.size() % 4) % 4, ' ');
        std::string glb;
        const auto put = [&glb](const uint32_t value) {
            glb.append(reinterpret_cast<const char*>(&value), sizeof(value));
        };
        glb += "glTF";
        put(2);
        put(static_cast<uint32_t>(12 + 8 + paddedJson.size() + 8 + sizeof(positions)));
        put(static_cast<uint32_t>(paddedJson.size()));
        glb += "JSON";
        glb += paddedJson;
        put(sizeof(positions));
        glb.append("BIN\0", 4);
        glb.append(reinterpret_cast<const char*>(positions), sizeof(positions));
        return glb;
    }

    void testGlbObjectsAreNamedByNode() {
        const std::filesystem::path glbPath = std::filesystem::temp_directory_path() /
            ("NavKitSharedMesh_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".glb");
        {
            std::ofstream file(glbPath, std::ios::binary);
            file << buildSharedMeshGlb();
        }
        auto& ranges = SceneMesh::getInstance().objectTriangleRanges;
        const auto savedRanges = ranges;
        {
            GlbMesh loader;
            check(loader.load(glbPath.string()), "a GLB of nodes sharing a mesh should load");
            // The meshes have no material, which once made the loader join them into one object.
            check(loader.getTriCount() == 2, "each node should get its own copy of the shared mesh");
            check(ranges.size() == 2, "each node should get its own triangle range");
            if (ranges.size() == 2) {
                check(
                    ranges[0].first == "00000000000000AA_00000000000000a1" && ranges[0].second == std::make_pair(0, 1),
                    "the first node's triangle should carry its name, not the mesh's");
                check(
                    ranges[1].first == "00000000000000AA_00000000000000a2" && ranges[1].second == std::make_pair(1, 2),
                    "the second node's triangle should carry its name, not the mesh's");
            }
            const float* verts = loader.getVerts();
            const int* tris = loader.getTris();
            checkNear(verts[tris[0] * 3], 10.f);
            checkNear(verts[tris[3] * 3], -20.f);
            checkNear(verts[tris[4] * 3], -19.f);
        }
        ranges = savedRanges;
        std::filesystem::remove(glbPath);
    }

    void testMarkerObjectNames() {
        auto& adapter = RecastAdapter::getInstance();
        auto& scene = Scene::getInstance();
        auto& ranges = SceneMesh::getInstance().objectTriangleRanges;
        const auto savedRanges = ranges;
        const bool loaded = scene.state.loaded;
        const auto selected = adapter.selectedObject;
        const bool markerSet = adapter.markerPositionSet;
        const std::array<float, 3> marker = {
            adapter.markerPosition[0], adapter.markerPosition[1], adapter.markerPosition[2]};
        scene.state.loaded = true;
        SceneMeshHitTestResult hit;
        hit.hitIndex = 0;
        hit.hitTime = 0.5f;
        hit.rayEnd[0] = 2;
        for (const std::string name : {"", "Mesh 1", "0123456789ABCDEF", "0123456789ABCDEF_",
                 "0123456789ABCDEF_0123456789ABCDEF", "0123456789ABCDEF_0123456789ABCDEF.001"}) {
            ranges = {{name, {0, 1}}};
            adapter.setMarker(hit);
            check(adapter.selectedObject == name, "marker should retain arbitrary mesh names safely");
            checkNear(adapter.markerPosition[0], 1);
        }
        ranges.clear();
        adapter.setMarker(hit);
        check(adapter.selectedObject.empty(), "unmatched triangle should clear stale selected object");
        hit.hitIndex = -1;
        hit.rayEnd[0] = 10;
        adapter.setMarker(hit);
        checkNear(adapter.markerPosition[0], 1);
        ranges = savedRanges;
        scene.state.loaded = loaded;
        adapter.selectedObject = selected;
        adapter.markerPositionSet = markerSet;
        std::copy(marker.begin(), marker.end(), adapter.markerPosition);
    }

    void testNavpBinaryLoading() {
        Navp& navp = Navp::getInstance();
        navp.loadNavMesh("tests/resources/triangles.navp", false);
        check(navp.state.loaded, "valid test NAVP should mark the module loaded");
        check(Navp::getTotalAreaCount(navp.navMesh) > 0, "binary NAVP should expose test areas");
        check(!navp.canSave() || (!navp.state.loading && !navp.state.building),
            "Navp load should finish its loading state");

        NavKitSettings& settings = NavKitSettings::getInstance();
        const std::string originalOutputFolder = settings.outputFolder;
        const std::filesystem::path outputDirectory = std::filesystem::temp_directory_path() /
            ("NavKitNavpGlb_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(outputDirectory);
        settings.outputFolder = outputDirectory.string();
        SceneMesh::getInstance().buildGlbFromNavp(false, true);
        const std::filesystem::path generatedGlb = outputDirectory / "outputNavp.glb";
        check(std::filesystem::exists(generatedGlb), "building a GLB from Navp should create the output file");
        RecastAdapter& adapter = RecastAdapter::getInstance();
        check(adapter.loadInputGeom(generatedGlb.string()), "Recast should load a GLB exported from Navmesh");
        check(adapter.getTriCount() > 0, "Navp GLB export should contain triangles");
        std::filesystem::remove_all(outputDirectory);
        settings.outputFolder = originalOutputFolder;
        navp.state.loaded = false;
    }

    /// Two unit squares side by side, in NMSH's layout: polygon 0 is flat, polygon 1 is steps, and they share the edge
    /// from (1, 0) to (1, 1).
    std::vector<uint8_t> buildTwoSquareNmsh() {
        std::vector<uint8_t> data;
        const auto put = [&data](const auto value) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            data.insert(data.end(), bytes, bytes + sizeof(value));
        };
        data.insert(data.end(), {'H', 'S', 'M', 'N'});
        for (const uint32_t value : {2000u, 2u, 8u, 6u, 0u}) {
            put(value);
        }
        for (const uint16_t offset : {0, 4, 8}) {
            put(offset);
        }
        // Counter-clockwise from above. Neighbor i is across the edge from vertex i to vertex i + 1.
        for (const uint16_t value : {0, 1, 2, 3, 0xFFFF, 1, 0xFFFF, 0xFFFF}) {
            put(value);
        }
        for (const uint16_t value : {1, 4, 5, 2, 0xFFFF, 0xFFFF, 0xFFFF, 0}) {
            put(value);
        }
        for (const float value :
            {0.f, 0.f, 3.f, 1.f, 0.f, 3.f, 1.f, 1.f, 3.f, 0.f, 1.f, 3.f, 2.f, 0.f, 3.f, 2.f, 1.f, 3.f}) {
            put(value);
        }
        for (const uint16_t value :
            std::initializer_list<uint16_t>{Nmsh::RM_NONE, Nmsh::RM_STAIRS | Nmsh::RM_USER_1, 0, 0}) {
            put(value);
        }
        for (int i = 0; i < 4; ++i) {
            put(0.f);
        }
        return data;
    }

    void testNmshParsing() {
        std::vector<uint8_t> data = buildTwoSquareNmsh();
        check(Nmsh::hasMagic(data.data(), data.size()), "NMSH data should be recognized by its magic");
        const Nmsh nmsh = Nmsh::parse(data);
        check(nmsh.version == 2000, "NMSH version should be read");
        check(nmsh.polygons.size() == 2 && nmsh.vertices.size() == 6, "NMSH counts should be read");
        check(nmsh.polygons[1].vertices == std::vector<uint16_t>{1, 4, 5, 2}, "NMSH vertex indices should be read");
        check(
            nmsh.polygons[0].neighbors[1] == 1 && nmsh.polygons[1].neighbors[3] == 0, "NMSH neighbors should be read");
        check(nmsh.polygons[1].annotations == (Nmsh::RM_STAIRS | Nmsh::RM_USER_1),
            "NMSH polygon annotations should be read");
        check(nmsh.groups.size() == 1, "NMSH group data should be read");
        checkNear(nmsh.vertices[5][0], 2.0f);
        checkNear(nmsh.vertices[5][2], 3.0f);

        const auto rejects = [](const std::vector<uint8_t>& bytes) {
            try {
                Nmsh::parse(bytes);
            } catch (const std::runtime_error&) {
                return true;
            }
            return false;
        };
        std::vector<uint8_t> wrongMagic = data;
        wrongMagic[0] = 'X';
        check(rejects(wrongMagic), "NMSH without its magic should be rejected");
        std::vector<uint8_t> badVertex = data;
        badVertex[24 + 6] = 9;
        check(rejects(badVertex), "NMSH with a vertex index past the vertices should be rejected");
        check(rejects(std::vector<uint8_t>(data.begin(), data.begin() + 60)), "truncated NMSH should be rejected");
    }

    void testNmshLoadsAsNavp() {
        NavPower::NavMesh navMesh = Nmsh::parse(buildTwoSquareNmsh()).toNavMesh();
        check(navMesh.m_aSections.size() == 1 && navMesh.m_aSections[0].m_aNavGraphs.size() == 1,
            "NMSH should convert to one nav graph");
        std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        check(areas.size() == 2, "each NMSH polygon should become an area");
        check(areas[0].m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_FLAT, "flat polygons should be flat");
        check(areas[1].m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS, "stairs polygons should be steps");
        for (NavPower::Area& area : areas) {
            check(area.m_edges.size() == 4, "areas should keep their polygon's sides");
            check(area.CalculateNormal().Z > 0.99f, "areas should wind clockwise as NavPower areas do");
        }
        // Area 0 runs (0,0) (0,1) (1,1) (1,0): its third edge is the one shared with area 1.
        checkNear(areas[0].m_edges[1]->m_pos.Y, 1.0f);
        check(areas[0].m_edges[2]->m_pAdjArea == areas[1].m_area, "the shared edge should link area 0 to area 1");
        int linkedEdges = 0;
        for (const NavPower::Area& area : areas) {
            for (const NavPower::Binary::Edge* edge : area.m_edges) {
                linkedEdges += edge->m_pAdjArea != nullptr;
            }
        }
        check(linkedEdges == 2, "only the shared edge should link the areas, once from each side");
        checkNear(areas[1].m_edges[0]->m_pos.Z, 3.0f);
    }

    /// GfxMap.py reads the Navp as fanned triangles with a stairs flag each.
    void testNavMeshTrianglesFile() {
        NavPower::NavMesh navMesh = Nmsh::parse(buildTwoSquareNmsh()).toNavMesh();
        const std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("navkit-navtris-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                ".navtris");
        NavMeshTriangles::write(navMesh, path);
        std::ifstream file(path, std::ios::binary);
        const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();
        std::filesystem::remove(path);
        check(data.size() == 12 + 4 * 36 + 4, "two quads should give four triangles");
        check(std::memcmp(data.data(), "NKTR", 4) == 0, "the triangle file should start with its magic");
        uint32_t version = 0;
        uint32_t count = 0;
        std::memcpy(&version, data.data() + 4, 4);
        std::memcpy(&count, data.data() + 8, 4);
        check(version == NavMeshTriangles::version && count == 4, "the header should hold the version and count");
        const std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        float firstCorner[3];
        std::memcpy(firstCorner, data.data() + 12, sizeof(firstCorner));
        checkNear(firstCorner[0], areas[0].m_edges[0]->m_pos.X);
        checkNear(firstCorner[1], areas[0].m_edges[0]->m_pos.Y);
        checkNear(firstCorner[2], areas[0].m_edges[0]->m_pos.Z);
        const uint8_t* stairs = data.data() + 12 + 4 * 36;
        check(stairs[0] == 0 && stairs[1] == 0 && stairs[2] == 1 && stairs[3] == 1,
            "triangles should carry their area's stairs flag");
    }

    /// Little-endian bytes for the synthetic Absolution files.
    class ByteWriter {
    public:
        template <typename T> void set(const size_t offset, const T value) {
            if (data.size() < offset + sizeof(T)) {
                data.resize(offset + sizeof(T));
            }
            std::memcpy(data.data() + offset, &value, sizeof(T));
        }
        /// A pointer stored, as in a BIN2 block, as the offset from its own position.
        void setPointer(const size_t offset, const size_t target) {
            set<uint32_t>(offset, static_cast<uint32_t>(target - offset));
        }
        std::vector<uint8_t> data;
    };

    /// The texture coordinates buildAbsolutionPrim gives its triangle's vertices.
    constexpr float absolutionPrimUvs[3][2] = {{0.75f, 0.5f}, {1.0f, 1.5f}, {1.25f, 2.5f}};

    /// A PRIM with a decal object, which is skipped, then a mesh of one triangle at (1, 2, 3), (4, 5, 6), (7, 8, 9),
    /// with the texture coordinates absolutionPrimUvs and material ID 3, drawn at the most detailed level of detail.
    std::vector<uint8_t> buildAbsolutionPrim(const bool highResolution, const uint8_t subType) {
        ByteWriter prim;
        constexpr size_t header = 16;
        constexpr size_t table = header + 44;
        constexpr size_t decal = table + 8;
        constexpr size_t mesh = decal + 44;
        // A linked or weighted mesh is an SPrimMeshWeighted, 16 bytes longer.
        const size_t meshSize = subType == 0 ? 104 : 120;
        const size_t subMeshTable = mesh + meshSize;
        const size_t subMesh = subMeshTable + 4;
        const size_t vertices = subMesh + 68;
        const size_t positionSize = highResolution ? 12 : 8;
        // One UV channel, though the sub-mesh says it has none, as some PRIMs do.
        const size_t stride = subType == 0 ? positionSize + 20 : positionSize;
        // A weighted mesh has each vertex's bone weights after the positions.
        const size_t weights = subType == 2 ? 3 * 8 : 0;
        const size_t indices = vertices + 3 * stride + (subType == 0 ? 0 : weights + 3 * 20);

        prim.set<uint32_t>(0, header);
        prim.set<uint16_t>(header + 2, 1);
        prim.set<uint32_t>(header + 4, highResolution ? 512u : 0u);
        prim.set<uint32_t>(header + 12, 2);
        prim.set<uint32_t>(header + 16, table);
        prim.set<uint32_t>(table, decal);
        prim.set<uint32_t>(table + 4, mesh);
        prim.set<uint16_t>(decal + 2, 3);
        prim.set<uint16_t>(mesh + 2, 2);
        prim.set<uint8_t>(mesh + 4, subType);
        prim.set<uint8_t>(mesh + 6, 1);
        prim.set<uint16_t>(mesh + 10, 3);
        prim.set<uint32_t>(mesh + 44, subMeshTable);
        // Texture coordinates are scaled by (2, 4) and biased by (0.5, 0.25).
        const float textureScale[2] = {2.0f, 4.0f};
        const float textureBias[2] = {0.5f, 0.25f};
        for (size_t i = 0; i < 2; ++i) {
            prim.set<float>(mesh + 88 + i * 4, textureScale[i]);
            prim.set<float>(mesh + 96 + i * 4, textureBias[i]);
        }
        // Quantized positions are scaled by 10 and biased by (4, 5, 6).
        const float scale[4] = {10.0f, 10.0f, 10.0f, 1.0f};
        const float bias[4] = {4.0f, 5.0f, 6.0f, 0.0f};
        for (size_t i = 0; i < 4; ++i) {
            prim.set<float>(mesh + 56 + i * 4, scale[i]);
            prim.set<float>(mesh + 72 + i * 4, bias[i]);
        }
        prim.set<uint32_t>(subMeshTable, subMesh);
        prim.set<uint16_t>(subMesh + 2, 2);
        prim.set<uint32_t>(subMesh + 44, 3);
        prim.set<uint32_t>(subMesh + 48, vertices);
        prim.set<uint32_t>(subMesh + 52, 3);
        prim.set<uint32_t>(subMesh + 56, indices);
        prim.set<uint8_t>(subMesh + 66, 0);
        const float positions[3][3] = {{1.0f, 2.0f, 3.0f}, {4.0f, 5.0f, 6.0f}, {7.0f, 8.0f, 9.0f}};
        for (size_t vertex = 0; vertex < 3; ++vertex) {
            for (size_t axis = 0; axis < 3; ++axis) {
                const size_t offset = vertices + vertex * stride;
                if (highResolution) {
                    prim.set<float>(offset + axis * 4, positions[vertex][axis]);
                } else {
                    const float quantized = (positions[vertex][axis] - bias[axis]) / scale[axis] * 32767.0f;
                    prim.set<int16_t>(offset + axis * 2, static_cast<int16_t>(std::lround(quantized)));
                }
            }
            // A standard vertex's normal, color, tangent and binormal come before its UV; a linked or weighted
            // vertex's normal, tangent and binormal.
            const size_t uv = subType == 0 ? vertices + vertex * stride + positionSize + 16
                                           : vertices + 3 * stride + weights + vertex * 20 + 12;
            if (subType == 0) {
                prim.set<uint32_t>(vertices + vertex * stride + positionSize, 0xFFFFFFFF);
            }
            for (size_t axis = 0; axis < 2; ++axis) {
                const float quantized =
                    (absolutionPrimUvs[vertex][axis] - textureBias[axis]) / textureScale[axis] * 32767.0f;
                prim.set<int16_t>(uv + axis * 2, static_cast<int16_t>(std::lround(quantized)));
            }
        }
        for (uint16_t index = 0; index < 3; ++index) {
            prim.set<uint16_t>(indices + index * 2, index);
        }
        return prim.data;
    }

    void checkAbsolutionTriangle(const std::vector<AbsolutionPrim::SubMesh>& meshes, const float epsilon) {
        check(meshes.size() == 1, "the decal should be skipped and the mesh read");
        if (meshes.size() != 1) {
            return;
        }
        check(meshes[0].lodMask == 1, "the mesh's level of detail should be read");
        check(meshes[0].indices == std::vector<uint32_t>{0, 1, 2}, "the mesh's triangle should be read");
        check(meshes[0].positions.size() == 9, "the mesh should have three vertices");
        for (size_t i = 0; i < meshes[0].positions.size() && i < 9; ++i) {
            checkNear(meshes[0].positions[i], static_cast<float>(i + 1), epsilon);
        }
        check(meshes[0].materialId == 3, "the mesh's material ID should be read");
        check(meshes[0].uvs.size() == 6, "every vertex should have texture coordinates");
        for (size_t i = 0; i < meshes[0].uvs.size() && i < 6; ++i) {
            checkNear(meshes[0].uvs[i], absolutionPrimUvs[i / 2][i % 2], 0.001f);
        }
    }

    void testAbsolutionPrimParsing() {
        checkAbsolutionTriangle(AbsolutionPrim::parse(buildAbsolutionPrim(true, 0)), 0.0001f);
        checkAbsolutionTriangle(AbsolutionPrim::parse(buildAbsolutionPrim(false, 0)), 0.001f);
        checkAbsolutionTriangle(AbsolutionPrim::parse(buildAbsolutionPrim(false, 1)), 0.001f);
        checkAbsolutionTriangle(AbsolutionPrim::parse(buildAbsolutionPrim(true, 2)), 0.0001f);

        bool threw = false;
        try {
            AbsolutionPrim::parse({1, 2, 3});
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a PRIM that ends early should be rejected");

        check(AbsolutionPrim::parsePrimHash("80000292BA2C5E17") == 0x80000292BA2C5E17ull,
            "a scene's PRIM hash should be read as a runtime resource ID");
        check(!AbsolutionPrim::parsePrimHash("[assembly:/x].pc_prim").has_value() &&
                !AbsolutionPrim::parsePrimHash("80000292BA2C5E1").has_value(),
            "only 16 hex digits are a PRIM hash");
        check(AbsolutionPrim::subMeshNodeName("80000292BA2C5E17", 2, 0x0E) == "80000292BA2C5E17_2_lod0E",
            "the node name should carry the level of detail");
    }

    /// A header library with one library of a sound bank, whose file has 24 bytes more than its header says, and the
    /// PRIM. The sound bank is listed first, so finding the PRIM counts them.
    std::filesystem::path uniqueTestFolder(const std::string& name) {
        const std::filesystem::path folder = std::filesystem::temp_directory_path() /
            (name + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(folder);
        return folder;
    }

    std::vector<uint8_t> readTestFile(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    /// A resource of a test header library.
    struct TestResource {
        /// The type as a multi-character literal, such as 0x5052494D for "PRIM".
        uint32_t type = 0;
        uint32_t size = 0;
        /// 0 for none.
        uint64_t id = 0;
        std::vector<uint64_t> references;
    };

    /// A header library with one library of @p resources, each resource's references listed by runtime ID as the
    /// game's own header libraries list them.
    std::vector<uint8_t> buildAbsolutionHeaderLibrary(
        const std::string& libraryId, const std::vector<TestResource>& resources) {
        ByteWriter file;
        file.set<uint32_t>(0, 0x484C4942); // "BILH"
        constexpr size_t tag = 16;
        file.set<uint32_t>(tag, 0x324E4942); // "BIN2"
        constexpr size_t root = tag + 12;
        constexpr size_t entry = root + 32;
        constexpr size_t idText = entry + 80;
        const size_t headers = idText + libraryId.size() + 4 - libraryId.size() % 4;
        file.setPointer(root + 4, entry);
        file.setPointer(root + 8, entry + 80);
        file.set<uint32_t>(entry, static_cast<uint32_t>(libraryId.size()));
        file.setPointer(entry + 4, idText);
        file.data.resize(idText + libraryId.size());
        std::memcpy(file.data.data() + idText, libraryId.data(), libraryId.size());
        file.setPointer(entry + 44, headers);
        file.setPointer(entry + 48, headers + resources.size() * 12);
        size_t blob = headers + resources.size() * 12;
        std::vector<size_t> mapped;
        for (size_t i = 0; i < resources.size(); ++i) {
            const TestResource& resource = resources[i];
            // The references chunk: the count with its top bit set, the IDs, then a flag byte each.
            const size_t referencesSize = resource.references.empty() ? 0 : 4 + resource.references.size() * 9;
            file.setPointer(headers + i * 12, blob);
            file.setPointer(headers + i * 12 + 4, blob + 24 + referencesSize);
            file.set<uint32_t>(blob, resource.type);
            file.set<uint32_t>(blob + 4, static_cast<uint32_t>(referencesSize));
            file.set<uint32_t>(blob + 12, resource.size);
            if (referencesSize > 0) {
                file.set<uint32_t>(blob + 24, static_cast<uint32_t>(resource.references.size()) | 0x80000000u);
                for (size_t reference = 0; reference < resource.references.size(); ++reference) {
                    file.set<uint64_t>(blob + 28 + reference * 8, resource.references[reference]);
                }
                file.set<uint8_t>(blob + 24 + referencesSize - 1, 0);
            }
            blob += (24 + referencesSize + 3) / 4 * 4;
            if (resource.id != 0) {
                mapped.push_back(i);
            }
        }
        // ridMappingIndices says which resource each ID is.
        const size_t indices = blob;
        const size_t ids = indices + mapped.size() * 4;
        file.setPointer(entry + 56, indices);
        file.setPointer(entry + 60, ids);
        file.setPointer(entry + 68, ids);
        file.setPointer(entry + 72, ids + mapped.size() * 8);
        for (size_t i = 0; i < mapped.size(); ++i) {
            file.set<uint32_t>(indices + i * 4, static_cast<uint32_t>(mapped[i]));
            file.set<uint64_t>(ids + i * 8, resources[mapped[i]].id);
        }
        return file.data;
    }

    std::vector<uint8_t> buildAbsolutionHeaderLibrary(
        const std::string& libraryId, const uint32_t primSize, const uint64_t primId) {
        ByteWriter file;
        file.set<uint32_t>(0, 0x484C4942); // "BILH"
        constexpr size_t tag = 16;
        file.set<uint32_t>(tag, 0x324E4942); // "BIN2"
        constexpr size_t root = tag + 12;
        constexpr size_t entry = root + 32;
        constexpr size_t idText = entry + 80;
        const size_t headers = idText + libraryId.size() + 4 - libraryId.size() % 4;
        const size_t blobs = headers + 2 * 12;
        const size_t indices = blobs + 2 * 24;
        const size_t ids = indices + 8;
        file.setPointer(root + 4, entry);
        file.setPointer(root + 8, entry + 80);
        file.set<uint32_t>(entry, static_cast<uint32_t>(libraryId.size()));
        file.setPointer(entry + 4, idText);
        file.data.resize(idText + libraryId.size());
        std::memcpy(file.data.data() + idText, libraryId.data(), libraryId.size());
        file.setPointer(entry + 44, headers);
        file.setPointer(entry + 48, headers + 2 * 12);
        const std::array<std::pair<uint32_t, uint32_t>, 2> resources = {{{0x4653424D, 10}, {0x5052494D, primSize}}};
        for (size_t i = 0; i < resources.size(); ++i) {
            const size_t blob = blobs + i * 24;
            file.setPointer(headers + i * 12, blob);
            file.setPointer(headers + i * 12 + 4, blob + 24);
            file.set<uint32_t>(blob, resources[i].first);
            file.set<uint32_t>(blob + 12, resources[i].second);
        }
        // Only the PRIM, the second resource, has an ID: ridMappingIndices says which resource it is.
        file.setPointer(entry + 56, indices);
        file.setPointer(entry + 60, indices + 4);
        file.set<uint32_t>(indices, 1);
        file.setPointer(entry + 68, ids);
        file.setPointer(entry + 72, ids + 8);
        file.set<uint64_t>(ids, primId);
        return file.data;
    }

    void testAbsolutionPrimExtraction() {
        const std::filesystem::path install = std::filesystem::temp_directory_path() /
            ("navkit-absolution-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path runtime = install / "runtime";
        const std::filesystem::path layouts = runtime / "common" / "pc.layoutconfig";
        std::filesystem::create_directories(layouts);
        const std::string libraryId = "[[assembly:/Common/PC.layoutconfig].pc_layoutdef](42).pc_resourcelib";
        constexpr uint64_t primId = 0x8000000112345678ull;
        const std::vector<uint8_t> prim = buildAbsolutionPrim(true, 0);
        {
            const std::vector<uint8_t> headerLibrary =
                buildAbsolutionHeaderLibrary(libraryId, static_cast<uint32_t>(prim.size()), primId);
            std::ofstream file(layouts / "scene.pc_headerlib", std::ios::binary);
            file.write(reinterpret_cast<const char*>(headerLibrary.data()),
                static_cast<std::streamsize>(headerLibrary.size()));
        }
        const std::filesystem::path libraryPath = AbsolutionResources::resourceLibraryPath(runtime, libraryId);
        check(libraryPath.parent_path() == layouts, "a library's file should be in the folder its ID names");
        check(libraryPath.filename().string().size() == 32 + std::string(".pc_resourcelib").size() &&
                libraryPath.extension() == ".pc_resourcelib",
            "a library's file should be named by the MD5 of its ID");
        {
            ByteWriter library;
            library.set<uint32_t>(0, 0x524C4942); // "BILR"
            library.set<uint32_t>(12, static_cast<uint32_t>(34 + prim.size()));
            library.data.resize(24 + 34);
            library.data.insert(library.data.end(), prim.begin(), prim.end());
            std::ofstream file(libraryPath, std::ios::binary);
            file.write(
                reinterpret_cast<const char*>(library.data.data()), static_cast<std::streamsize>(library.data.size()));
        }

        {
            const AbsolutionResources::HeaderLibrary headerLibrary =
                AbsolutionResources::parseHeaderLibrary(readTestFile(layouts / "scene.pc_headerlib"));
            check(headerLibrary.libraries.size() == 1 &&
                    headerLibrary.libraries[0].resourceIds == std::vector<uint64_t>{0, primId},
                "a resource ID should belong to the resource its mapping index names");
        }
        const auto locations = AbsolutionResources::findResources(install, {primId, 0x1234});
        check(locations.size() == 1 && locations.contains(primId), "only the listed PRIM should be found");
        if (locations.contains(primId)) {
            const AbsolutionResources::ResourceLocation& location = locations.at(primId);
            check(location.type == "PRIM" && location.offset == 24 + 34 && location.size == prim.size(),
                "the PRIM should be found after the sound bank and its extra 24 bytes");
            check(AbsolutionResources::readResource(location) == prim, "the PRIM's data should be read back");
        }

        const std::filesystem::path output = install / "output" / "prim";
        const AbsolutionPrim::ExtractResult result =
            AbsolutionPrim::extract(install, {"8000000112345678", "8000000212345678", "not a hash"}, output);
        check(result.written == 1 && result.missing.size() == 2, "the listed PRIM should be written, the rest missed");
        Assimp::Importer importer;
        const aiScene* scene = importer.ReadFile((output / "8000000112345678.glb").string(), 0);
        check(scene != nullptr && scene->mRootNode != nullptr && scene->mNumMeshes == 1,
            "the PRIM's GLB should load with its mesh");
        if (scene != nullptr && scene->mRootNode != nullptr && scene->mNumMeshes == 1) {
            const aiNode* node = scene->mRootNode->FindNode("8000000112345678_0_lod01");
            check(node != nullptr, "the mesh's node should be named with its level of detail");
            const aiMesh* mesh = scene->mMeshes[0];
            check(mesh->mNumVertices == 3 && mesh->mNumFaces == 1, "the GLB should have the triangle");
            if (mesh->mNumVertices == 3) {
                // Z up becomes Y up.
                checkNear(mesh->mVertices[0].x, 1.0f);
                checkNear(mesh->mVertices[0].y, 3.0f);
                checkNear(mesh->mVertices[0].z, -2.0f);
            }
        }
        std::error_code error;
        std::filesystem::remove_all(install, error);
    }

    /// A MATI with a texture property for each of @p textures, a name and a texture ID, and the class flags @p flags.
    std::vector<uint8_t> buildAbsolutionMati(
        const std::vector<std::pair<std::string, uint32_t>>& textures, const uint32_t flags) {
        constexpr uint32_t list = 3;
        constexpr uint32_t text = 1;
        constexpr uint32_t uint32 = 2;
        const auto fourcc = [](const char* code) {
            return static_cast<uint32_t>(code[0]) << 24 | static_cast<uint32_t>(code[1]) << 16 |
                static_cast<uint32_t>(code[2]) << 8 | static_cast<uint32_t>(code[3]);
        };
        ByteWriter mati;
        constexpr size_t info = 4;
        constexpr size_t root = 64;
        const size_t children = root + 16;
        const size_t grandchildren = children + textures.size() * 16;
        size_t strings = grandchildren + textures.size() * 32;
        const auto addString = [&](const std::string& value) {
            const size_t offset = strings;
            mati.data.resize(std::max(mati.data.size(), offset + value.size() + 1));
            std::memcpy(mati.data.data() + offset, value.c_str(), value.size() + 1);
            strings += value.size() + 1;
            return static_cast<uint32_t>(offset);
        };
        const auto setProperty = [&](const size_t offset, const uint32_t name, const uint32_t data, const uint32_t size,
                                     const uint32_t type) {
            mati.set<uint32_t>(offset, name);
            mati.set<uint32_t>(offset + 4, data);
            mati.set<uint32_t>(offset + 8, size);
            mati.set<uint32_t>(offset + 12, type);
        };
        mati.set<uint32_t>(0, info);
        mati.set<uint32_t>(info, addString("Standard"));
        mati.set<uint32_t>(info + 8, flags);
        mati.set<uint32_t>(info + 28, root);
        setProperty(
            root, fourcc("INST"), static_cast<uint32_t>(children), static_cast<uint32_t>(textures.size()), list);
        for (size_t i = 0; i < textures.size(); ++i) {
            const size_t texture = grandchildren + i * 32;
            setProperty(children + i * 16, fourcc("TEXT"), static_cast<uint32_t>(texture), 2, list);
            setProperty(texture, fourcc("NAME"), addString(textures[i].first), 1, text);
            setProperty(texture + 16, fourcc("TXID"), textures[i].second, 1, uint32);
        }
        return mati.data;
    }

    /// A TEXT of a 4 by 4 image in format @p format, with @p data after its header.
    std::vector<uint8_t> buildAbsolutionText(
        const uint16_t format, const std::vector<uint8_t>& data, const uint16_t width = 4, const uint16_t height = 4) {
        ByteWriter text;
        text.set<uint32_t>(8, 8); // TEXF_GAMMA
        text.set<uint16_t>(12, width);
        text.set<uint16_t>(14, height);
        text.set<uint16_t>(16, format);
        text.set<uint32_t>(28, 0);
        text.data.insert(text.data.end(), data.begin(), data.end());
        return text.data;
    }

    /// A BC1 block of red and blue: index 0 is the first color, 1 the second, 2 and 3 between them, or, when the
    /// first color is not the greater, 2 halfway and 3 transparent.
    std::vector<uint8_t> buildBc1Block(const uint16_t first, const uint16_t second) {
        ByteWriter block;
        block.set<uint16_t>(0, first);
        block.set<uint16_t>(2, second);
        // Pixel i has index i % 4.
        block.set<uint32_t>(4, 0xE4E4E4E4u);
        return block.data;
    }

    void testAbsolutionMaterialsAndTextures() {
        const std::vector<uint8_t> mati =
            buildAbsolutionMati({{"mapTextureNormal_01", 0}, {"mapTexture_02", 3}, {"mapTexture_01", 2},
                                    {"mapDif_01", 1}, {"mapTexture_03", 0xFFFFFFFF}},
                16);
        const std::vector<AbsolutionTexture::DiffuseCandidate> candidates =
            AbsolutionTexture::diffuseTextureCandidates(mati);
        check(candidates.size() == 3, "the normal map and the texture without an ID should not be candidates");
        if (candidates.size() == 3) {
            check(candidates[0].reference == 1 && candidates[0].named,
                "a texture named for a diffuse map should come first");
            check(candidates[1].reference == 2 && !candidates[1].named && candidates[2].reference == 3,
                "the numbered maps should follow in order");
        }
        check(AbsolutionTexture::usesAlpha(mati), "a material with MF_DISCARD should use its texture's alpha");
        check(!AbsolutionTexture::usesAlpha(buildAbsolutionMati({}, 64)), "a plain material should not use alpha");
        bool threw = false;
        try {
            AbsolutionTexture::diffuseTextureCandidates({1, 2});
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a short MATI should be refused");

        // HITMAN 3's materials have the same layout.
        GlacierMaterial::Surface light;
        light.blend = GlacierMaterial::Blend::Additive;
        light.emissivePower = 1;
        light.bump = 0.75f;
        light.emissiveColor = {0.25f, 0.5f, 1};
        const AbsolutionTexture::MaterialProperties read =
            AbsolutionTexture::readMaterial(GlacierMaterial::hitmanMaterial("light", light, {"d", "n", "s", "e"}).data);
        check(read.blend == AbsolutionTexture::MaterialProperties::Blend::Additive && read.drawClass == 0x40C &&
                read.textures.at("mapTexture2DNormal_01") == 0 && read.textures.at("mapTexture2D_01") == 2 &&
                read.numbers.at("ConstantVector1D_06_Value") == std::vector<float>{0.75f} &&
                read.numbers.at("ConstantColorRGB_01_Value") == std::vector<float>{0.25f, 0.5f, 1.0f},
            "a material's textures, numbers and colors should be read");

        using Properties = AbsolutionTexture::MaterialProperties;
        using GlacierMaterial::Blend;
        Properties wall;
        wall.flags = 0x4444;
        wall.textures = {{"mapDiffuse_01", 0}, {"mapTextureNormal_01", 1}, {"mapSpecular_01", 2}, {"mapTexture_01", 3}};
        wall.numbers = {{"Lighting_01_SpecularPower", {20}}, {"TextureNormal_01_BumpScale", {0.5f}}};
        const AbsolutionMaterials::Surface solid = AbsolutionMaterials::surfaceOf(wall);
        check(solid.surface.blend == Blend::None && solid.surface.diffuse == "mapDiffuse_01" &&
                solid.surface.normal == "mapTextureNormal_01" && solid.surface.specular == "mapSpecular_01" &&
                solid.surface.emissive.empty() && solid.mask.empty() && !solid.isLightEffect,
            "a lit material should be a solid surface");
        checkNear(solid.surface.bump, 0.5f);
        check(solid.surface.maxGloss > 0.4f && solid.surface.maxGloss < 0.5f &&
                AbsolutionMaterials::glossOf(64) > AbsolutionMaterials::glossOf(6),
            "a sharper highlight should be glossier");
        Properties leaves = wall;
        leaves.flags |= 0x10;
        leaves.blend = Properties::Blend::Translucent;
        check(AbsolutionMaterials::surfaceOf(leaves).surface.cutsOut &&
                AbsolutionMaterials::surfaceOf(leaves).surface.blend == Blend::None,
            "a lit material that cuts out should be solid where it is not cut out");
        Properties dirt = wall;
        dirt.drawClass = 0x21;
        check(AbsolutionMaterials::surfaceOf(dirt).surface.blend == Blend::Decal &&
                AbsolutionMaterials::surfaceOf(dirt).mask == "mapTexture_01",
            "a decal should have the mask of a diffuse texture without alpha");
        Properties beam;
        beam.flags = 0x4048;
        beam.blend = Properties::Blend::Additive;
        beam.textures = {{"mapTexture_01", 0}};
        check(AbsolutionMaterials::surfaceOf(beam).isLightEffect, "a beam of light should be a light effect");
        beam.textures.emplace("mapTextureCube_01", 1);
        const AbsolutionMaterials::Surface glass = AbsolutionMaterials::surfaceOf(beam);
        check(!glass.isLightEffect && glass.surface.blend == Blend::Translucent && glass.surface.opacity < 0.5f,
            "what adds a reflection should be clear glass");
        Properties screen;
        screen.flags = 0x4448 & ~0x04u;
        screen.textures = {{"mapDiffuse_01", 0}};
        check(AbsolutionMaterials::surfaceOf(screen).surface.emissive == "mapDiffuse_01",
            "what isn't lit should give off its color");
        Properties bulb = wall;
        bulb.textures.emplace("mapEmissive_01", 4);
        bulb.numbers.insert({{"Multiply_01_V2", {3, 3, 3, 3}}, {"ColorModulate_03_Color2", {1, 0.5f, 0.25f}}});
        const GlacierMaterial::Surface lit = AbsolutionMaterials::surfaceOf(bulb).surface;
        check(lit.emissive == "mapEmissive_01" && lit.diffuse == "mapDiffuse_01" && lit.emissivePower == 3.0f &&
                lit.emissiveColor == std::array<float, 3>{1, 0.5f, 0.25f},
            "a lit material that glows should have its glow's texture, strength and color");
        bulb.numbers["Multiply_01_V2"] = {100, 100, 100, 100};
        check(AbsolutionMaterials::surfaceOf(bulb).surface.emissivePower == 5.0f, "a glow should have a limit");
        Properties neon;
        neon.flags = 0x4458;
        neon.blend = Properties::Blend::Translucent;
        neon.textures = {{"mapTextureCube_01", 0}, {"mapTexture_01", 1}};
        neon.numbers = {{"AnimateFrame_01_NumFrames", {4}}, {"UVSelectFrame_01_NumFrameColumns", {1}},
            {"UVSelectFrame_01_NumFrameRows", {4}}, {"Multiply_05_V2", {2, 2, 2, 2}}};
        const AbsolutionMaterials::Surface tubes = AbsolutionMaterials::surfaceOf(neon);
        check(!tubes.isLightEffect && tubes.surface.blend == Blend::Additive && tubes.surface.emissivePower == 2.0f &&
                tubes.surface.emissive == "mapTexture_01" && tubes.surface.transform[0] == 1.0f &&
                tubes.surface.transform[5] == 0.25f,
            "a neon sign should glow as the first frame of its picture");
        const GlacierTexture::Image white{1, 1, {255, 255, 255, 0}};
        const GlacierTexture::Image specular = AbsolutionMaterials::specularOf(white, 24);
        check(specular.rgba[0] > 130 && specular.rgba[0] < 145 && specular.rgba[3] == 255,
            "a wide highlight's specular color should be a quarter of the light");

        // BC1, opaque: red, blue, then two thirds and one third of the way to blue.
        const AbsolutionTexture::Image opaque =
            AbsolutionTexture::decode(buildAbsolutionText(73, buildBc1Block(0xF800, 0x001F)));
        check(opaque.width == 4 && opaque.height == 4 && opaque.rgba.size() == 64, "the image should be 4 by 4");
        if (opaque.rgba.size() == 64) {
            const std::array<std::array<uint8_t, 4>, 4> expected = {
                {{255, 0, 0, 255}, {0, 0, 255, 255}, {170, 0, 85, 255}, {85, 0, 170, 255}}};
            for (size_t pixel = 0; pixel < 16; ++pixel) {
                check(std::equal(expected[pixel % 4].begin(), expected[pixel % 4].end(), &opaque.rgba[pixel * 4]),
                    "BC1 pixel " + std::to_string(pixel) + " should have its palette color");
            }
        }
        // BC1 with the smaller color first has a transparent fourth color.
        const AbsolutionTexture::Image transparent =
            AbsolutionTexture::decode(buildAbsolutionText(73, buildBc1Block(0x001F, 0xF800)));
        check(transparent.rgba.size() == 64 && transparent.rgba[2 * 4] == 127 && transparent.rgba[3 * 4 + 3] == 0,
            "BC1's three-color mode should have a halfway color and a transparent one");

        const AbsolutionTexture::Image rgba =
            AbsolutionTexture::decode(buildAbsolutionText(28, {1, 2, 3, 4, 5, 6, 7, 8}, 2, 1));
        check(rgba.rgba == std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8}, "an RGBA texture should be read as it is");
        threw = false;
        try {
            AbsolutionTexture::decode(buildAbsolutionText(73, {1, 2, 3}));
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a texture with too little data should be refused");
        threw = false;
        try {
            AbsolutionTexture::decode(buildAbsolutionText(2, std::vector<uint8_t>(256)));
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a texture of a format NavKit does not read should be refused");

        const AbsolutionTexture::TextureHeader header =
            AbsolutionTexture::readHeader(buildAbsolutionText(73, buildBc1Block(0, 0)));
        check(header.width == 4 && header.format == 73 && header.isColorMap(), "the header should be a color map");

        const std::filesystem::path folder = uniqueTestFolder("navkit-absolution-texture");
        AbsolutionTexture::writePng(opaque, folder / "image.png");
        const std::vector<uint8_t> png = readTestFile(folder / "image.png");
        check(png.size() > 8 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G',
            "the image should be written as a PNG");
        std::error_code error;
        std::filesystem::remove_all(folder, error);
    }

    /// Extracts a PRIM whose material's diffuse texture is a TEXT, from a test install, with textures.
    void testAbsolutionPrimTextureExtraction() {
        const std::filesystem::path install = uniqueTestFolder("navkit-absolution-textures");
        const std::filesystem::path runtime = install / "runtime";
        const std::filesystem::path layouts = runtime / "common" / "pc.layoutconfig";
        std::filesystem::create_directories(layouts);
        const std::string libraryId = "[[assembly:/Common/PC.layoutconfig].pc_layoutdef](43).pc_resourcelib";
        constexpr uint64_t primId = 0x8000000112345679ull;
        constexpr uint64_t matiId = 0x8000000212345679ull;
        constexpr uint64_t textId = 0x8000000312345679ull;
        constexpr uint64_t absentId = 0x8000000412345679ull;
        const std::vector<uint8_t> prim = buildAbsolutionPrim(true, 0);
        const std::vector<uint8_t> mati = buildAbsolutionMati({{"mapDiffuse_01", 0}}, 0);
        const std::vector<uint8_t> text = buildAbsolutionText(73, buildBc1Block(0xF800, 0x001F));
        {
            // The mesh's material ID is 3: the fourth of the PRIM's references.
            const std::vector<uint8_t> headerLibrary = buildAbsolutionHeaderLibrary(libraryId,
                {{0x5052494D, static_cast<uint32_t>(prim.size()), primId, {absentId, absentId, absentId, matiId}},
                    {0x4D415449, static_cast<uint32_t>(mati.size()), matiId, {textId}},
                    {0x54455854, static_cast<uint32_t>(text.size()), textId, {}}});
            std::ofstream file(layouts / "scene.pc_headerlib", std::ios::binary);
            file.write(reinterpret_cast<const char*>(headerLibrary.data()),
                static_cast<std::streamsize>(headerLibrary.size()));
        }
        {
            ByteWriter library;
            library.set<uint32_t>(0, 0x524C4942); // "BILR"
            library.set<uint32_t>(12, static_cast<uint32_t>(prim.size() + mati.size() + text.size()));
            library.data.resize(24);
            for (const std::vector<uint8_t>* resource : {&prim, &mati, &text}) {
                library.data.insert(library.data.end(), resource->begin(), resource->end());
            }
            std::ofstream file(AbsolutionResources::resourceLibraryPath(runtime, libraryId), std::ios::binary);
            file.write(
                reinterpret_cast<const char*>(library.data.data()), static_cast<std::streamsize>(library.data.size()));
        }
        const auto locations = AbsolutionResources::findResources(install, {primId, matiId});
        check(locations.contains(primId) &&
                locations.at(primId).references == std::vector<uint64_t>{absentId, absentId, absentId, matiId},
            "a resource's references should be read from its header");
        check(locations.contains(matiId) && locations.at(matiId).references == std::vector<uint64_t>{textId},
            "the material should reference its texture");

        const std::filesystem::path output = install / "output" / "prim";
        const AbsolutionPrim::ExtractResult result =
            AbsolutionPrim::extract(install, {AbsolutionPrim::resourceIdName(primId)}, output, true);
        check(result.written == 1 && result.texturesWritten == 1 && result.missingTextures.empty(),
            "the PRIM and its material's texture should be extracted");
        const std::string textureName = AbsolutionPrim::resourceIdName(textId) + ".png";
        check(std::filesystem::is_regular_file(output / AbsolutionPrim::TEXTURE_FOLDER_NAME / textureName),
            "the texture should be written as a PNG in the textures folder");
        Assimp::Importer importer;
        const aiScene* scene =
            importer.ReadFile((output / (AbsolutionPrim::resourceIdName(primId) + ".glb")).string(), 0);
        check(scene != nullptr && scene->mNumMeshes == 1, "the textured PRIM's GLB should load");
        if (scene != nullptr && scene->mNumMeshes == 1) {
            const aiMesh* mesh = scene->mMeshes[0];
            check(mesh->HasTextureCoords(0), "the mesh should have texture coordinates");
            if (mesh->HasTextureCoords(0)) {
                // Assimp's importer leaves glTF's v down from the top as it is written.
                checkNear(mesh->mTextureCoords[0][0].x, absolutionPrimUvs[0][0], 0.001f);
                checkNear(mesh->mTextureCoords[0][0].y, 1.0f - absolutionPrimUvs[0][1], 0.001f);
            }
            aiString path;
            check(mesh->mMaterialIndex < scene->mNumMaterials &&
                    scene->mMaterials[mesh->mMaterialIndex]->GetTexture(aiTextureType_DIFFUSE, 0, &path) ==
                        AI_SUCCESS &&
                    std::string(path.C_Str()) == AbsolutionPrim::TEXTURE_FOLDER_NAME + "/" + textureName,
                "the mesh's material should draw the texture");
        }

        const AbsolutionPrim::ExtractResult untextured =
            AbsolutionPrim::extract(install, {AbsolutionPrim::resourceIdName(primId)}, install / "plain", false);
        check(untextured.written == 1 && untextured.texturesWritten == 0 &&
                !std::filesystem::exists(install / "plain" / AbsolutionPrim::TEXTURE_FOLDER_NAME),
            "without textures no textures should be written");
        std::error_code error;
        std::filesystem::remove_all(install, error);
    }

    /// Finds every navmesh of the Hitman: Absolution install in NAVKIT_ABSOLUTION_FOLDER and loads each as a Navp.
    void testAbsolutionNavMeshes(const std::filesystem::path& absolutionFolder) {
        const std::vector<AbsolutionResources::LevelResource> navMeshes =
            AbsolutionResources::findNavMeshes(absolutionFolder);
        check(!navMeshes.empty(), "an Absolution install should have navmeshes");
        for (const AbsolutionResources::LevelResource& resource : navMeshes) {
            const Nmsh nmsh = Nmsh::parse(AbsolutionResources::readResource(resource));
            NavPower::NavMesh navMesh = nmsh.toNavMesh();
            const size_t areaCount = navMesh.m_aSections.at(0).m_aNavGraphs.at(0).m_areas.size();
            check(areaCount == nmsh.polygons.size(), "every Absolution polygon should become an area");
            std::cout << "  " << resource.displayName() << ": " << areaCount << " areas" << std::endl;
        }
    }

    void testNmshSaveRoundTrip() {
        const std::vector<uint8_t> data = buildTwoSquareNmsh();
        check(Nmsh::parse(data).serialize() == data, "a parsed NMSH should serialize to the same bytes");
        const std::filesystem::path folder = uniqueTestFolder("navkit-nmsh");
        const std::filesystem::path path = folder / "two_squares.NMSH";
        Nmsh::parse(data).save(path);
        check(readTestFile(path) == data, "a saved NMSH should be the resource it was loaded from");
        check(Nmsh::load(path).serialize() == data, "a saved NMSH should load back as the same mesh");

        Nmsh broken = Nmsh::parse(data);
        broken.polygons[0].neighbors.pop_back();
        bool threw = false;
        try {
            (void)broken.serialize();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a polygon without a neighbor per edge should not be saved");
        std::filesystem::remove_all(folder);
    }

    /// Any Navp saves as an NMSH, and one loaded from an NMSH saves back to it, with only its stairs following edits.
    void testNavMeshSavesAsNmsh() {
        const std::vector<uint8_t> data = buildTwoSquareNmsh();
        const Nmsh original = Nmsh::parse(data);
        NavPower::NavMesh navMesh = original.toNavMesh();
        check(Nmsh::fromNavMesh(navMesh, &original).serialize() == data,
            "an unchanged nav mesh loaded from an NMSH should save back to the same bytes");

        std::vector<NavPower::Area>& areas = navMesh.m_aSections[0].m_aNavGraphs[0].m_areas;
        areas[0].m_area->m_usageFlags = NavPower::AreaUsageFlags::AREA_STEPS;
        areas[1].m_area->m_usageFlags = NavPower::AreaUsageFlags::AREA_FLAT;
        const Nmsh edited = Nmsh::fromNavMesh(navMesh, &original);
        check(edited.polygons[0].annotations == Nmsh::RM_STAIRS, "a polygon made stairs should be RM_STAIRS alone");
        check(edited.polygons[1].annotations == Nmsh::RM_USER_1, "a polygon made flat should lose only its stairs bit");
        check(edited.vertices == original.vertices && edited.groups == original.groups,
            "a stairs edit should keep the NMSH's vertices and groups");

        // Without the NMSH it came from, the nav mesh is converted from its areas.
        const Nmsh converted = Nmsh::fromNavMesh(navMesh);
        check(converted.version == Nmsh::supportedVersion, "a converted NMSH should have the supported version");
        check(converted.polygons.size() == 2, "each area should become a polygon");
        check(converted.vertices.size() == 6, "the corners the areas share should be merged");
        check(converted.polygons[0].neighbors == original.polygons[0].neighbors &&
                converted.polygons[1].neighbors == original.polygons[1].neighbors,
            "the polygons should be wound as the NMSH's were, with the same neighbors");
        for (size_t polygonIndex = 0; polygonIndex < 2; ++polygonIndex) {
            const Nmsh::Polygon& polygon = converted.polygons[polygonIndex];
            for (size_t slot = 0; slot < 4; ++slot) {
                check(converted.vertices[polygon.vertices[slot]] ==
                        original.vertices[original.polygons[polygonIndex].vertices[slot]],
                    "the polygons should have the NMSH's corners in its order");
            }
            check(polygon.group == polygonIndex, "each polygon should have its own group");
        }
        check(converted.polygons[0].annotations == Nmsh::RM_STAIRS &&
                converted.polygons[1].annotations == Nmsh::RM_USER_1,
            "Steps areas should be stairs and the others keep their region mask");
        areas[1].m_regionMask = 0;
        check(Nmsh::fromNavMesh(navMesh).polygons[1].annotations == Nmsh::RM_NONE,
            "an area that is not stairs and has no region mask should be RM_NONE");
        check(converted.groups.size() == 3, "there should be a group per polygon and the bounds");
        checkNear(converted.groups[0][2], 1.0f);
        checkNear(converted.groups[0][3], -3.0f);
        check(converted.groups[2] == std::array<float, 4>{0.f, 0.f, 2.f, 1.f},
            "the last group row should be the bounds from above");
        const std::vector<uint8_t> convertedData = converted.serialize();
        check(Nmsh::parse(convertedData).serialize() == convertedData, "a converted NMSH should parse back");
        NavPower::NavMesh reloaded = Nmsh::parse(convertedData).toNavMesh();
        check(Navp::getTotalAreaCount(&reloaded) == 2, "a converted NMSH should load back with its areas");

        check(Navp::gameOfNavp(navMesh) == Scene::GAME_HM3, "a Navp with a HITMAN header should be for HM3");
        NavPower::NavGraph& graph = navMesh.m_aSections[0].m_aNavGraphs[0];
        delete graph.m_hdr;
        graph.m_hdr = new NavPower::Binary::NavGraphHeaderKnt();
        check(Navp::gameOfNavp(navMesh) == Scene::GAME_KNT, "a Navp with a First Light header should be for KNT");
    }

    /// Every NMSH of the install saves back to the bytes it was loaded from.
    void testAbsolutionNavMeshRoundTrip(const std::filesystem::path& absolutionFolder) {
        const std::vector<AbsolutionResources::LevelResource> navMeshes =
            AbsolutionResources::findNavMeshes(absolutionFolder);
        check(!navMeshes.empty(), "an Absolution install should have navmeshes");
        size_t identical = 0;
        for (const AbsolutionResources::LevelResource& resource : navMeshes) {
            const std::vector<uint8_t> data = AbsolutionResources::readResource(resource);
            const Nmsh nmsh = Nmsh::parse(data);
            const bool same = nmsh.serialize() == data;
            check(same, resource.displayName() + " should save back to the bytes it was loaded from");
            identical += same ? 1 : 0;
            // Through the Navp NavKit shows it as: unchanged, it saves back to the NMSH; converted afresh, it keeps
            // its polygons.
            const NavPower::NavMesh navMesh = nmsh.toNavMesh();
            check(Nmsh::fromNavMesh(navMesh, &nmsh).serialize() == data,
                resource.displayName() + " should save back unchanged from its Navmesh");
            const Nmsh converted = Nmsh::parse(Nmsh::fromNavMesh(navMesh).serialize());
            check(converted.polygons.size() == nmsh.polygons.size(),
                resource.displayName() + " converted from its Navp should keep its polygons");
            check(std::ranges::equal(
                      converted.polygons, nmsh.polygons, {}, &Nmsh::Polygon::annotations, &Nmsh::Polygon::annotations),
                resource.displayName() + " converted from its Navp should keep its region masks");
        }
        std::cout << "  " << identical << " of " << navMeshes.size() << " NMSHs saved back unchanged" << std::endl;
    }

    /// A Hitman: Absolution AIRG of three waypoints in a row, the second of which sees both others standing, and the
    /// first crouched.
    std::vector<uint8_t> buildAbsolutionAirg() {
        std::vector<uint8_t> data(16 + 0x88, 0);
        std::memcpy(data.data(), "BIN2", 4);
        const auto put = [&data](const size_t offset, const auto value) {
            std::memcpy(data.data() + offset, &value, sizeof(value));
        };
        const auto putArray = [&](const size_t offset, const std::vector<uint8_t>& bytes) {
            while (data.size() % 4 != 0) {
                data.push_back(0);
            }
            const size_t begin = data.size();
            data.insert(data.end(), bytes.begin(), bytes.end());
            for (size_t pointer = 0; pointer < 3; ++pointer) {
                const size_t position = offset + pointer * 4;
                put(position, static_cast<uint32_t>((pointer == 0 ? begin : data.size()) - position));
            }
        };
        constexpr size_t root = 16;
        std::vector<uint8_t> waypoints(3 * 32, 0xFF);
        for (uint16_t index = 0; index < 3; ++index) {
            const std::array<float, 4> position = {1.0f + 2.25f * static_cast<float>(index), 1.0f, 0.5f, 1.0f};
            std::memcpy(waypoints.data() + index * 32 + 16, position.data(), sizeof(position));
            if (index < 2) {
                const auto next = static_cast<uint16_t>(index + 1);
                std::memcpy(waypoints.data() + index * 32 + 2 * 2, &next, sizeof(next));
            }
            if (index > 0) {
                const auto previous = static_cast<uint16_t>(index - 1);
                std::memcpy(waypoints.data() + index * 32 + 6 * 2, &previous, sizeof(previous));
            }
        }
        putArray(root, waypoints);
        // Crouched, bit to + from * 3: 1 sees 0. Standing, the pairs 0-1, 0-2 and 1-2.
        putArray(root + 0x0c, {0x08, 0x00});
        put(root + 0x18, uint32_t{9});
        putArray(root + 0x1c, {0x05});
        put(root + 0x28, uint32_t{4});
        put(root + 0x60, 6.75f);
        put(root + 0x64, 2.25f);
        put(root + 0x70, uint32_t{3});
        put(root + 0x74, 2.25f);
        put(root + 0x80, uint32_t{3});
        put(root + 0x84, uint32_t{3});
        return data;
    }

    void testAbsolutionAirg() {
        const std::filesystem::path folder = uniqueTestFolder("navkit-absolution-airg");
        const std::filesystem::path path = folder / "row.AIRG";
        const auto write = [&path](const std::vector<uint8_t>& bytes) {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        const std::vector<uint8_t> data = buildAbsolutionAirg();
        write(data);
        ReasoningGrid grid;
        grid.readAirg(path);
        check(grid.isAbsolution() && grid.m_nNodeCount == 3 && grid.m_WaypointList.size() == 3,
            "an Absolution AIRG should load its waypoints");
        checkNear(grid.m_Properties.fGridSpacing, 2.25f);
        checkNear(grid.m_WaypointList[2].vPos.x, 5.5f);
        check(grid.m_Properties.nGridWidth == 3, "an Absolution AIRG should load its grid width");
        check(grid.m_WaypointList[0].nNeighbors[2] == 1 && grid.m_WaypointList[0].nNeighbors[6] == 65535 &&
                grid.m_WaypointList[2].nNeighbors[6] == 1,
            "an Absolution AIRG should load its waypoints' connections");
        const auto sees = [&grid](const int from, const int to, const bool low, const bool high) {
            const std::optional<WaypointVisibility> visibility = grid.getVisibility(from, to);
            return visibility && visibility->low == low && visibility->high == high;
        };
        check(sees(1, 0, true, true) && sees(0, 1, false, true) && sees(0, 2, false, false) &&
                sees(2, 1, false, true) && sees(1, 1, true, true),
            "an Absolution AIRG should say which waypoints see each other");
        check(!grid.getVisibility(0, 3), "a waypoint that does not exist should have no visibility");

        // Two parts of a level as one HITMAN 3 grid: the second is a copy 100 m along whose cells don't line up.
        ReasoningGrid moved = grid;
        moved.m_Properties.vMin.x += 100;
        moved.m_Properties.vMax.x += 100;
        for (Waypoint& waypoint : moved.m_WaypointList) {
            waypoint.vPos.x += 100;
        }
        const std::filesystem::path convertedPath = folder / "converted.AIRG";
        ReasoningGrid::fromAbsolution({grid, moved}).writeAirg(convertedPath);
        ReasoningGrid converted;
        converted.readAirg(convertedPath);
        check(!converted.isAbsolution() && converted.m_WaypointList.size() == 6 && converted.m_nNodeCount == 6 &&
                converted.m_deadEndData.m_nSize == 6 && converted.m_Properties.nVisibilityRange == 23 &&
                converted.m_Properties.nGridWidth == 48,
            "Absolution AIRGs should become one HITMAN 3 grid");
        checkNear(converted.m_WaypointList[5].vPos.x, 105.5f);
        check(converted.m_WaypointList[3].nNeighbors[2] == 4 && converted.m_WaypointList[4].nNeighbors[6] == 3 &&
                converted.m_WaypointList[5].nNeighbors[2] == 65535,
            "a merged grid should keep its own connections");
        for (int from = 0; from < 3; ++from) {
            for (int to = 0; to < 3; ++to) {
                const auto before = grid.getVisibility(from, to);
                for (const int first : {0, 3}) {
                    const auto after = converted.getVisibility(first + from, first + to);
                    check(before && after && before->low == after->low && before->high == after->high,
                        "a converted grid's waypoints should see what they did");
                }
            }
        }
        const auto refuses = [](const std::vector<ReasoningGrid>& grids) {
            try {
                (void)ReasoningGrid::fromAbsolution(grids);
            } catch (const std::invalid_argument&) {
                return true;
            }
            return false;
        };
        check(refuses({}) && refuses({converted}), "only Absolution's grids should be converted");

        grid.writeAirg(path);
        check(readTestFile(path) == data, "an unchanged Absolution AIRG should save back to the same bytes");
        grid.m_WaypointList[0].nNeighbors[2] = 65535;
        grid.writeAirg(path);
        ReasoningGrid edited;
        edited.readAirg(path);
        check(edited.m_WaypointList[0].nNeighbors[2] == 65535 && edited.m_WaypointList[1].nNeighbors[6] == 0,
            "a connection removed from an Absolution AIRG should stay removed");

        const auto rejects = [&](const std::vector<uint8_t>& bytes) {
            write(bytes);
            try {
                ReasoningGrid().readAirg(path);
            } catch (const std::runtime_error&) {
                return true;
            }
            return false;
        };
        check(rejects({data.begin(), data.begin() + 100}), "an Absolution AIRG that ends early should be rejected");
        std::vector<uint8_t> wrongCount = data;
        wrongCount[16 + 0x84] = 4;
        check(rejects(wrongCount), "an Absolution AIRG whose node count is wrong should be rejected");
        std::filesystem::remove_all(folder);
    }

    /// Every AIRG of the install loads, and saves back to the bytes it was loaded from.
    void testAbsolutionAirgs(const std::filesystem::path& absolutionFolder) {
        const std::vector<AbsolutionResources::LevelResource> airgs =
            AbsolutionResources::findReasoningGrids(absolutionFolder);
        check(!airgs.empty(), "an Absolution install should have AIRGs");
        const std::filesystem::path folder = uniqueTestFolder("navkit-absolution-airgs");
        size_t waypoints = 0;
        std::map<std::string, std::vector<ReasoningGrid>> gridsOfLevels;
        for (const AbsolutionResources::LevelResource& resource : airgs) {
            const std::vector<uint8_t> data = AbsolutionResources::readResource(resource);
            const std::filesystem::path path = folder / resource.fileName();
            {
                std::ofstream file(path, std::ios::binary);
                file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            }
            ReasoningGrid grid;
            grid.readAirg(path);
            const size_t count = grid.m_WaypointList.size();
            check(grid.m_LowVisibilityBits.m_nSize == count * count,
                resource.displayName() + " should have a crouched visibility bit for each ordered pair of waypoints");
            grid.writeAirg(path);
            check(readTestFile(path) == data, resource.displayName() + " should save back unchanged");
            waypoints += count;
            gridsOfLevels[resource.headerLibraryPath.string()].push_back(std::move(grid));
        }
        // Each level's grids make one of HITMAN 3's, with the same connections and visibility.
        for (const auto& [level, grids] : gridsOfLevels) {
            size_t count = 0;
            for (const ReasoningGrid& grid : grids) {
                count += grid.m_WaypointList.size();
            }
            if (count == 0) {
                continue;
            }
            const ReasoningGrid converted = ReasoningGrid::fromAbsolution(grids);
            check(converted.m_WaypointList.size() == count, level + " should keep its waypoints");
            size_t first = 0;
            size_t different = 0;
            for (const ReasoningGrid& grid : grids) {
                const size_t own = grid.m_WaypointList.size();
                for (size_t from = 0; from < own; from += 7) {
                    for (size_t to = 0; to < own; to += 3) {
                        const auto before = grid.getVisibility(static_cast<int>(from), static_cast<int>(to));
                        const auto after =
                            converted.getVisibility(static_cast<int>(first + from), static_cast<int>(first + to));
                        // Those out of range have none.
                        different += after && (after->low != before->low || after->high != before->high) ? 1 : 0;
                    }
                }
                first += own;
            }
            check(different == 0, level + " should have the same visibility: " + std::to_string(different));
        }
        // A level's own library finds its navmesh and AIRGs, and no other's.
        const std::vector<AbsolutionResources::LevelResource> navMeshes =
            AbsolutionResources::findNavMeshes(absolutionFolder);
        for (const AbsolutionResources::LevelResource& navMesh : navMeshes) {
            const auto library = static_cast<uint32_t>(navMesh.resourceId);
            const std::vector<AbsolutionResources::LevelResource> own =
                AbsolutionResources::findLevelResources(absolutionFolder, "NMSH", library);
            check(own.size() == 1 && own.front().resourceId == navMesh.resourceId,
                navMesh.displayName() + "'s library should find its navmesh, not " + std::to_string(own.size()));
            const auto isOfLevel = [&](const AbsolutionResources::LevelResource& resource) {
                return resource.headerLibraryPath == navMesh.headerLibraryPath;
            };
            const std::vector<AbsolutionResources::LevelResource> ownAirgs =
                AbsolutionResources::findLevelResources(absolutionFolder, "AIRG", library);
            check(std::ranges::all_of(ownAirgs, isOfLevel) &&
                    ownAirgs.size() == static_cast<size_t>(std::ranges::count_if(airgs, isOfLevel)),
                navMesh.displayName() + "'s library should find its AIRGs");
        }
        std::cout << "  " << airgs.size() << " AIRGs with " << waypoints << " waypoints" << std::endl;
        std::filesystem::remove_all(folder);
    }

    /// An ALOC with a triangle mesh on the actors' stairs layer and a box, which is 2 by 4 by 6 around (10, 20, 30) and
    /// turned so that its x axis is the game's y.
    std::vector<uint8_t> buildAbsolutionAloc() {
        std::vector<uint8_t> data;
        const auto put = [&data](const auto value) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            data.insert(data.end(), bytes, bytes + sizeof(value));
        };
        const auto putText = [&data](
                                 const std::string_view text) { data.insert(data.end(), text.begin(), text.end()); };
        put(uint32_t{2 | 4});
        put(uint32_t{1});
        putText("ID");
        put(uint32_t{0});
        putText("PhysX");
        putText(std::string_view("TRI\0", 4));
        put(uint32_t{1});
        put(uint32_t{13});
        putText(std::string_view("NXS\1MESH", 8));
        for (const uint32_t value : {1u, 1u | 8u, 0u, 0u, 0u, 3u, 1u}) {
            put(value);
        }
        for (const float value : {0.f, 0.f, 0.f, 2.f, 0.f, 0.f, 0.f, 2.f, 1.f}) {
            put(value);
        }
        for (const uint8_t index : {0, 1, 2}) {
            put(index);
        }
        put(uint16_t{0});
        putText("the rest of the cooked mesh");
        putText(std::string_view("ICP\0", 4));
        put(uint32_t{1});
        putText(std::string_view("BOX\0", 4));
        for (const float value : {1.f, 2.f, 3.f}) {
            put(value);
        }
        put(uint32_t{2});
        for (const float value : {10.f, 20.f, 30.f, 0.f, 1.f, 0.f, -1.f, 0.f, 0.f, 0.f, 0.f, 1.f}) {
            put(value);
        }
        return data;
    }

    void testAbsolutionCollisionParsing() {
        const std::vector<uint8_t> data = buildAbsolutionAloc();
        const std::vector<AbsolutionCollision::Shape> shapes = AbsolutionCollision::parse(data);
        check(shapes.size() == 2, "an ALOC should have its triangle mesh and its box");
        check(shapes[0].layer == 13 && AbsolutionCollision::STAIRS_LAYERS.contains(shapes[0].layer) &&
                shapes[0].indices == std::vector<uint32_t>{0, 1, 2} && shapes[0].positions.size() == 9,
            "an ALOC's triangle mesh should be read with its layer");
        checkNear(shapes[0].positions[8], 1.0f);
        check(shapes[1].layer == 2 && shapes[1].positions.size() == 24 && shapes[1].indices.size() == 36,
            "an ALOC's box should become twelve triangles");
        std::array<float, 3> low{FLT_MAX, FLT_MAX, FLT_MAX};
        std::array<float, 3> high{-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (size_t value = 0; value < shapes[1].positions.size(); ++value) {
            low[value % 3] = std::min(low[value % 3], shapes[1].positions[value]);
            high[value % 3] = std::max(high[value % 3], shapes[1].positions[value]);
        }
        checkNear(low[0], 8.0f);
        checkNear(high[0], 12.0f);
        checkNear(low[1], 19.0f);
        checkNear(high[1], 21.0f);
        checkNear(low[2], 27.0f);
        checkNear(high[2], 33.0f);

        const auto rejects = [](const std::vector<uint8_t>& bytes) {
            try {
                (void)AbsolutionCollision::parse(bytes);
            } catch (const std::runtime_error&) {
                return true;
            }
            return false;
        };
        check(rejects({data.begin(), data.begin() + 60}), "an ALOC that ends early should be rejected");
        check(rejects({data.begin(), data.end() - 4}), "an ALOC whose last box ends early should be rejected");
        std::vector<uint8_t> notAloc = data;
        notAloc[8] = 'X';
        check(rejects(notAloc), "data that is not an ALOC should be rejected");
    }

    /// An entity template of a group at (100, 0, 0), turned so that its x axis is the game's y, and three boxes
    /// attached to it: a region with RM_USER_3, an exclusion box, and one that is ignored. Returns it and its
    /// blueprint.
    std::pair<std::vector<uint8_t>, std::vector<uint8_t>> buildAbsolutionEntityTemplate() {
        std::vector<uint8_t> data(16 + 24, 0);
        const auto align = [](std::vector<uint8_t>& bytes) { bytes.resize((bytes.size() + 3) / 4 * 4); };
        const auto putAt = [](std::vector<uint8_t>& bytes, const size_t offset, const auto value) {
            std::memcpy(bytes.data() + offset, &value, sizeof(value));
        };
        const auto append = [&](std::vector<uint8_t>& bytes, const auto& values) {
            align(bytes);
            const size_t offset = bytes.size();
            for (const auto value : values) {
                bytes.resize(bytes.size() + sizeof(value));
                putAt(bytes, bytes.size() - sizeof(value), value);
            }
            return offset;
        };
        const auto point = [&](std::vector<uint8_t>& bytes, const size_t pointer, const size_t target) {
            putAt(bytes, pointer, static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(pointer)));
        };
        struct Property {
            uint32_t id;
            uint32_t type;
            size_t value;
        };
        constexpr uint32_t transform = 0x113D1A0B, size = 0x24DC3226, boxType = 0xD6AF974F, mask = 0x676BF61E,
                           parent = 0x95916441;
        const size_t turned = append(data, std::vector<float>{0, 1, 0, -1, 0, 0, 0, 0, 1, 100, 0, 0});
        const size_t offset = append(data, std::vector<float>{1, 0, 0, 0, 1, 0, 0, 0, 1, 5, 0, 2});
        const size_t extent = append(data, std::vector<float>{2, 4, 6});
        const size_t excludes = append(data, std::vector<int32_t>{1});
        const size_t ignored = append(data, std::vector<int32_t>{4});
        const size_t user3 = append(data, std::vector<uint32_t>{Nmsh::RM_USER_3});
        const size_t group = append(data, std::vector<int32_t>{0});
        const std::vector<std::vector<Property>> entityProperties = {{{transform, 1, turned}},
            {{transform, 1, offset}, {size, 2, extent}, {mask, 8, user3}},
            {{transform, 1, offset}, {size, 2, extent}, {boxType, 7, excludes}}, {{boxType, 7, ignored}}};
        const size_t entities = append(data, std::vector<uint32_t>(entityProperties.size() * 8, 0));
        point(data, 24, entities);
        point(data, 28, data.size());
        for (size_t entity = 0; entity < entityProperties.size(); ++entity) {
            const size_t at = entities + entity * 32;
            putAt(data, at + 4, static_cast<uint32_t>(entity == 0 ? 0 : 1));
            const auto putProperties = [&](const size_t array, const std::vector<Property>& properties) {
                const size_t begin = append(data, std::vector<uint32_t>(properties.size() * 3, 0));
                for (size_t index = 0; index < properties.size(); ++index) {
                    putAt(data, begin + index * 12, properties[index].id);
                    putAt(data, begin + index * 12 + 4, properties[index].type);
                    point(data, begin + index * 12 + 8, properties[index].value);
                }
                point(data, array, begin);
                point(data, array + 4, data.size());
            };
            putProperties(at + 8, entityProperties[entity]);
            if (entity > 0) {
                putProperties(at + 20, {{parent, 3, group}});
            }
        }
        for (const auto& [index, name] :
            {std::pair<int32_t, std::string>{7, "EPathFinderBoxType"}, {8, "ERegionMask"}}) {
            append(data, std::vector<int32_t>{index, -1, static_cast<int32_t>(name.size() + 1)});
            append(data, name + '\0');
        }

        std::vector<uint8_t> blueprint(72 + 4 * 64, 0);
        point(blueprint, 20, 72);
        const std::array<std::string, 4> names = {"Group", "PFBox_User", "PFBox_Exclude", "PFBox_Ignored"};
        for (size_t entity = 0; entity < names.size(); ++entity) {
            const size_t name = append(blueprint, names[entity]);
            putAt(blueprint, 72 + entity * 64 + 8, static_cast<uint32_t>(names[entity].size()) | 0x40000000u);
            point(blueprint, 72 + entity * 64 + 12, name);
        }
        return {data, blueprint};
    }

    void testAbsolutionPathfinderBoxes() {
        const auto [entityTemplate, blueprint] = buildAbsolutionEntityTemplate();
        const std::vector<Json::Entity> boxes =
            AbsolutionLevel::parsePathfinderBoxes(entityTemplate, blueprint, 0x93D61C2A);
        check(boxes.size() == 2, "the region and exclusion boxes should be read, and the ignored one left out");
        check(boxes[0].id == "93d61c2a00000001" && boxes[0].name == "PFBox_User" &&
                boxes[0].type.data == Json::PfBoxes::REGION_TYPE && boxes[0].regionMask == Nmsh::RM_USER_3,
            "a box without a type should be a region with its mask");
        check(boxes[1].name == "PFBox_Exclude" && boxes[1].type.data == Json::PfBoxes::EXCLUDE_TYPE &&
                boxes[1].regionMask == 0,
            "an exclusion box should have no mask");
        // 5 along the group's x axis, which is the game's y.
        checkNear(boxes[0].position.x, 100.0f);
        checkNear(boxes[0].position.y, 5.0f);
        checkNear(boxes[0].position.z, 2.0f);
        checkNear(boxes[0].scale.data.y, 4.0f);
        const Vec3 axis = Math::rotatePoint(
            {1, 0, 0}, {boxes[0].rotation.x, boxes[0].rotation.y, boxes[0].rotation.z, boxes[0].rotation.w});
        checkNear(axis.X, 0.0f);
        checkNear(axis.Y, 1.0f);
        bool threw = false;
        try {
            (void)AbsolutionLevel::parsePathfinderBoxes(
                {entityTemplate.begin(), entityTemplate.begin() + 20}, blueprint, 1);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "an entity template that ends early should be rejected");

        std::vector<Json::Mesh> meshes(3);
        meshes[0].entity.id = "adedd10200000112";
        meshes[1].entity.id = "adedd10200000113";
        meshes[2].entity.id = "451a478400000001";
        check(AbsolutionLevel::levelLibrary(meshes) == 0xADEDD102, "the level's library should be that of most meshes");
        check(AbsolutionLevel::levelLibrary({}) == 0, "a scene without meshes should have no library");

        // The scene keeps region boxes apart, and its file keeps their masks.
        std::ostringstream json;
        Json::PfBox(boxes[0].id, boxes[0].name, boxes[0].position, boxes[0].scale.data, boxes[0].rotation,
            boxes[0].type, boxes[0].regionMask)
            .writeJson(json);
        const Json::Entity read = readJsonObject<Json::Entity>(
            json.str(), [](Json::Entity& value, simdjson::ondemand::object object) { value.readJson(object); });
        check(read.regionMask == Nmsh::RM_USER_3 && read.type.data == Json::PfBoxes::REGION_TYPE,
            "a region box's mask should be saved with the scene");
        Scene& scene = Scene::getInstance();
        Json::PfBoxes pfBoxes;
        pfBoxes.entities = boxes;
        pfBoxes.readPathfindingBBoxes();
        check(scene.regionBoxes.size() == 1 && scene.exclusionBoxes.size() == 1 &&
                scene.regionBoxes[0].regionMask == Nmsh::RM_USER_3,
            "the scene should have the region box and the exclusion box");
        scene.clear();
        check(scene.regionBoxes.empty(), "clearing the scene should clear its region boxes");
    }

    /// A floor of 12 m by 4 m, whose middle third is stairs by its material and the rest collision, built into a
    /// navmesh with region boxes over it: the areas have the lowest mask over them, and the NMSH saves it.
    void testRegionMasksInNavMesh() {
        const std::filesystem::path folder = uniqueTestFolder("navkit-region-masks");
        const std::string glb = (folder / "floor.glb").string();
        const auto slab = [](const float fromX, const float toX, const uint16_t material) {
            AbsolutionPrim::SubMesh mesh;
            mesh.lodMask = 0xFF;
            mesh.materialId = material;
            mesh.positions = {fromX, 0, 0, toX, 0, 0, toX, 4, 0, fromX, 4, 0};
            mesh.indices = {0, 1, 2, 0, 2, 3};
            return mesh;
        };
        AbsolutionPrim::writeGlb({slab(0, 4, 0), slab(4, 8, 1), slab(8, 12, 0)}, "floor", glb, {},
            {{0, COLLISION_MATERIAL_NAME}, {1, STAIRS_MATERIAL_NAME}});
        auto& ranges = SceneMesh::getInstance().objectTriangleRanges;
        const auto savedRanges = ranges;
        {
            GlbMesh loader;
            check(loader.load(glb) && loader.getTriCount() == 6 && loader.getStairsTris(),
                "a GLB with the collision material should say which triangles are stairs");
            const unsigned char* stairs = loader.getStairsTris();
            check(std::count(stairs, stairs + 6, 1) == 2, "the triangles with the stairs material should be stairs");
        }

        Scene& scene = Scene::getInstance();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        const bool meshLoaded = sceneMesh.state.loaded;
        scene.clear();
        sceneMesh.state.loaded = true;
        RecastAdapter& adapter = RecastAdapter::getInstance();
        adapter.resetSettings();
        check(adapter.loadInputGeom(glb), "the floor should load into Recast");
        adapter.handleMeshChanged();
        adapter.setSceneBBoxToMesh();
        const auto box = [](const float fromX, const float toX, const uint32_t mask) {
            return Json::PfBox("", "", {(fromX + toX) / 2, 2, 0.5f}, {toX - fromX, 6, 2}, {0, 0, 0, 1}, {}, mask);
        };
        // Over the first slab USER_2 and USER_5 overlap, over half of the stairs is a box with no mask, and over the
        // other half and the last slab is USER_1.
        scene.regionBoxes = {box(-1, 4, Nmsh::RM_USER_2), box(-1, 4, Nmsh::RM_USER_5), box(4, 6, Nmsh::RM_NONE),
            box(6, 13, Nmsh::RM_USER_1)};
        Navp::updateExclusionBoxConvexVolumes();
        check(adapter.handleBuild(), "the floor should build");
        NavPower::NavMesh navMesh = adapter.buildNavMesh(false);
        navMesh.finalize();
        const Nmsh nmsh = Nmsh::fromNavMesh(navMesh);
        std::set<uint16_t> masks;
        for (const Nmsh::Polygon& polygon : nmsh.polygons) {
            float x = 0;
            for (const uint16_t vertex : polygon.vertices) {
                x += nmsh.vertices[vertex][0] / static_cast<float>(polygon.vertices.size());
            }
            const uint16_t expected = x < 4 ? Nmsh::RM_USER_2
                : x < 6                     ? Nmsh::RM_NONE
                : x < 8                     ? Nmsh::RM_STAIRS
                                            : Nmsh::RM_USER_1;
            check(polygon.annotations == expected, "each polygon should have the lowest mask over it");
            masks.insert(polygon.annotations);
        }
        check(masks.size() == 4, "the navmesh should have a polygon for each mask");
        check(regionMaskOfArea(regionMaskArea(Nmsh::RM_USER_8)) == Nmsh::RM_USER_8 &&
                regionMaskOfArea(RECAST_POLYAREA_STAIRS) == 0 && regionMaskOfArea(RC_WALKABLE_AREA) == 0,
            "only the areas of region boxes should have a mask");

        scene.clear();
        adapter.clearConvexVolumes();
        sceneMesh.state.loaded = meshLoaded;
        ranges = savedRanges;
        std::filesystem::remove_all(folder);
    }

    /// A mesh loaded after its scene, as when NavKit builds the GLB of a scene it extracted, is what the navmesh is
    /// built over when the scene has no include box; otherwise the include box is, also once the mesh is cleared.
    void testNavMeshBoundsOfLaterMesh() {
        const std::filesystem::path folder = uniqueTestFolder("navkit-navmesh-bounds");
        const std::string glb = (folder / "floor.glb").string();
        AbsolutionPrim::SubMesh floor;
        floor.lodMask = 0xFF;
        floor.positions = {600, 200, 70, 610, 200, 70, 610, 204, 70, 600, 204, 70};
        floor.indices = {0, 1, 2, 0, 2, 3};
        AbsolutionPrim::writeGlb({floor}, "floor", glb);
        auto& ranges = SceneMesh::getInstance().objectTriangleRanges;
        const auto savedRanges = ranges;
        Scene& scene = Scene::getInstance();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        const bool meshLoaded = sceneMesh.state.loaded;
        RecastAdapter& adapter = RecastAdapter::getInstance();
        adapter.resetSettings();
        const auto newProject = [&] {
            scene.clear();
            adapter.resetMesh();
            sceneMesh.state.loaded = false;
        };
        const auto areasOfLoadedMesh = [&] {
            check(adapter.loadInputGeom(glb), "the floor should load into Recast");
            adapter.handleMeshChanged();
            check(adapter.handleBuild(), "the floor should build");
            return adapter.buildNavMesh(false).m_aSections[0].m_aNavGraphs[0].m_areas.size();
        };

        newProject();
        Json::PfBoxes().readPathfindingBBoxes();
        check(areasOfLoadedMesh() > 0, "a scene without an include box should be built over the mesh loaded after it");

        newProject();
        Json::PfBoxes pfBoxes;
        Json::Entity& box = pfBoxes.entities.emplace_back();
        box.id = "include";
        box.type.data = Json::PfBoxes::INCLUDE_TYPE;
        pfBoxes.readPathfindingBBoxes();
        const float position[3] = {602, 70, -202};
        const float size[3] = {4, 10, 10};
        scene.setBBox(position, size);
        adapter.resetMesh();
        check(areasOfLoadedMesh() > 0, "clearing the mesh should keep the bounds of the scene's include box");
        check(adapter.getBBoxMin()[0] == 600 && adapter.getBBoxMax()[0] == 604,
            "a scene with an include box should be built over that box, not over the mesh");

        newProject();
        sceneMesh.state.loaded = meshLoaded;
        ranges = savedRanges;
        std::filesystem::remove_all(folder);
    }

    /// The boxes and ALOCs read for each level of the install: every polygon of the game's navmesh with a user mask
    /// lies in a region box with that mask, and the ALOCs parse.
    void testAbsolutionLevels(const std::filesystem::path& absolutionFolder) {
        size_t masked = 0;
        size_t unexplained = 0;
        std::map<uint64_t, uint64_t> alocOfPrim;
        for (const AbsolutionResources::LevelResource& resource :
            AbsolutionResources::findNavMeshes(absolutionFolder)) {
            // A navmesh is in the library of its level, but for l02d's.
            const auto library = static_cast<uint32_t>(resource.resourceId);
            AbsolutionLevel::Level level = AbsolutionLevel::read(absolutionFolder, library);
            alocOfPrim = std::move(level.alocOfPrim);
            const Nmsh nmsh = Nmsh::parse(AbsolutionResources::readResource(resource));
            for (const Nmsh::Polygon& polygon : nmsh.polygons) {
                if (polygon.annotations < Nmsh::RM_USER_1) {
                    continue;
                }
                Vec3 centre{0, 0, 0};
                for (const uint16_t vertex : polygon.vertices) {
                    const auto& [x, y, z] = nmsh.vertices[vertex];
                    centre = centre + Vec3{x, y, z} * (1.0f / static_cast<float>(polygon.vertices.size()));
                }
                ++masked;
                unexplained += std::ranges::none_of(level.pathfinderBoxes, [&](const Json::Entity& box) {
                    const Vec3 local = Math::rotatePoint(centre - Vec3{box.position.x, box.position.y, box.position.z},
                        {-box.rotation.x, -box.rotation.y, -box.rotation.z, box.rotation.w});
                    constexpr float slack = 0.25f;
                    return box.regionMask == polygon.annotations && std::abs(local.X) <= box.scale.data.x / 2 + slack &&
                        std::abs(local.Y) <= box.scale.data.y / 2 + slack &&
                        std::abs(local.Z) <= box.scale.data.z / 2 + slack;
                });
            }
        }
        check(masked > 0, "the game's navmeshes should have user masks");
        check(unexplained == 0,
            std::to_string(unexplained) + " of " + std::to_string(masked) +
                " polygons with a user mask are in no region box with it");
        std::set<std::string> alocs;
        for (const auto& [prim, aloc] : alocOfPrim) {
            alocs.insert(AbsolutionPrim::resourceIdName(aloc));
        }
        check(!alocs.empty(), "the install's PRIMs should have ALOCs");
        const std::filesystem::path folder = uniqueTestFolder("navkit-absolution-alocs");
        const AbsolutionCollision::ExtractResult extracted =
            AbsolutionCollision::extract(absolutionFolder, alocs, folder);
        check(extracted.missing.empty(),
            std::to_string(extracted.missing.size()) + " ALOCs could not be read, such as " +
                (extracted.missing.empty() ? "" : extracted.missing.front()));
        std::cout << "  " << masked << " polygons with user masks are in their boxes, and " << extracted.written
                  << " of " << alocs.size() << " ALOCs have what can be walked on" << std::endl;
        std::filesystem::remove_all(folder);
    }

    /// The collision meshes NavKit builds an Absolution scene from: PRIMs, which become GLBs that Blender imports.
    void testAbsolutionPrimsExtractToGlbs(const std::filesystem::path& absolutionFolder) {
        constexpr size_t primLimit = 40;
        std::set<std::string> primHashes;
        const std::filesystem::path runtime = AbsolutionResources::runtimeFolder(absolutionFolder);
        check(!runtime.empty(), "the Absolution folder should have a runtime folder");
        std::error_code error;
        for (auto entry = std::filesystem::recursive_directory_iterator(runtime, error);
            !error && entry != std::filesystem::recursive_directory_iterator() && primHashes.size() < primLimit;
            entry.increment(error)) {
            if (entry->path().extension() != ".pc_headerlib") {
                continue;
            }
            AbsolutionResources::HeaderLibrary headerLibrary;
            try {
                headerLibrary = AbsolutionResources::parseHeaderLibrary(readTestFile(entry->path()));
            } catch (const std::runtime_error&) {
                continue;
            }
            for (const AbsolutionResources::Library& library : headerLibrary.libraries) {
                for (size_t i = 0; i < library.resources.size() && primHashes.size() < primLimit; ++i) {
                    if (library.resources[i].type == "PRIM" && library.resourceIds[i] != 0) {
                        char primHash[17];
                        std::snprintf(primHash, sizeof(primHash), "%016llX",
                            static_cast<unsigned long long>(library.resourceIds[i]));
                        primHashes.insert(primHash);
                    }
                }
            }
        }
        check(!primHashes.empty(), "an Absolution install should have PRIMs");
        const std::filesystem::path output = uniqueTestFolder("navkit-absolution-prims");
        const AbsolutionPrim::ExtractResult result =
            AbsolutionPrim::extract(absolutionFolder, primHashes, output, true);
        check(result.texturesWritten > 0, "the PRIMs' materials should have diffuse textures");
        for (const std::string& missing : result.missing) {
            std::cout << "  not extracted: " << missing << std::endl;
        }
        check(result.missing.empty(), "every PRIM a header library lists should be extracted");
        check(result.written == primHashes.size(), "a GLB should be written for every PRIM");
        size_t meshes = 0;
        for (const std::string& primHash : primHashes) {
            Assimp::Importer importer;
            const aiScene* scene = importer.ReadFile((output / (primHash + ".glb")).string(), 0);
            check(scene != nullptr && scene->mRootNode != nullptr, primHash + ".glb should be a readable GLB");
            if (scene != nullptr) {
                meshes += scene->mNumMeshes;
                for (unsigned int i = 0; i < scene->mNumMeshes; ++i) {
                    check(scene->mMeshes[i]->mNumVertices > 0 && scene->mMeshes[i]->mNumFaces > 0,
                        primHash + " should have triangles in every mesh");
                }
            }
        }
        std::cout << "  " << result.written << " PRIMs extracted to GLBs with " << meshes << " meshes and "
                  << result.texturesWritten << " textures (" << result.missingTextures.size() << " not extracted)"
                  << std::endl;
        std::filesystem::remove_all(output);
    }

    /// Scans the resource packages of a Hitman (2016) Alpha install that is set as the Hitman Directory, and extracts
    /// and loads its navmeshes (NAVP) and reasoning grids (AIRG).
    void testHitman2016AlphaGameFiles(const std::filesystem::path& alphaFolder) {
        check(Rpkg::isHitman2016AlphaFolder(alphaFolder),
            "NAVKIT_HITMAN_ALPHA_FOLDER should hold hitman5.dll and Runtime/chunk0.rpkg");
        NavKitSettings& settings = NavKitSettings::getInstance();
        const std::string originalHitmanFolder = settings.hitmanFolder;
        const std::string originalGameVersion = Rpkg::gameVersion;
        PartitionManager* const originalPartitionManager = Rpkg::partitionManager;
        const bool originalComplete = Rpkg::extractionDataInitComplete;
        const std::filesystem::path output = uniqueTestFolder("navkit-hitman-alpha");
        settings.hitmanFolder = alphaFolder.string();
        Rpkg::gameVersion = Rpkg::GAME_HM3;
        Rpkg::partitionManager = nullptr;
        Rpkg::rescan();
        Rpkg::backgroundWorker.reset();
        check(Rpkg::gameVersion == Rpkg::GAME_HM2016_ALPHA, "The Alpha should be recognized in the Hitman Directory");
        const bool scanned = Rpkg::canExtract() && Rpkg::partitionManager != nullptr;
        check(scanned, "The Alpha's packages should be scanned (this needs a navkit-rpkg-lib that reads HM2016ALPHA)");

        if (scanned) {
            const auto extract = [&output](const std::string& type) {
                const std::set<std::string> found = Rpkg::resourceHashesInRpkgs(type);
                check(!found.empty(), "The Alpha should have " + type + " resources");
                check(Rpkg::extractResourcesFromRpkgs({found.begin(), found.end()}, type, output) == 0,
                    "The Alpha's " + type + "s should be extracted");
                return found;
            };
            const std::set<std::string> navps = extract("NAVP");
            for (const std::string& hash : navps) {
                const NavPower::NavMesh navMesh =
                    NavWeakness::LoadNavMeshFromBinary((output / (hash + ".NAVP")).string().c_str());
                check(Navp::getTotalAreaCount(&navMesh) > 0, hash + ".NAVP should have areas");
            }
            const std::set<std::string> airgs = extract("AIRG");
            for (const std::string& hash : airgs) {
                ReasoningGrid grid;
                grid.readAirg(output / (hash + ".AIRG"));
                check(!grid.m_WaypointList.empty() && grid.m_WaypointList.size() == grid.m_nNodeCount,
                    hash + ".AIRG should have its waypoints");
                const std::optional<WaypointVisibility> self = grid.getVisibility(0, 0);
                check(self && self->high, hash + ".AIRG's first waypoint should see itself");
                grid.writeAirg(output / (hash + "_saved.AIRG"));
                ReasoningGrid saved;
                saved.readAirg(output / (hash + "_saved.AIRG"));
                check(saved.m_WaypointList.size() == grid.m_WaypointList.size() &&
                        saved.m_pVisibilityData == grid.m_pVisibilityData,
                    hash + ".AIRG should save and load back");
            }
            std::cout << "  " << navps.size() << " NAVPs and " << airgs.size() << " AIRGs extracted and loaded"
                      << std::endl;
        }

        if (Rpkg::partitionManager != nullptr) {
            free_partition_manager(Rpkg::partitionManager);
        }
        Rpkg::partitionManager = originalPartitionManager;
        Rpkg::extractionDataInitComplete = originalComplete;
        Rpkg::gameVersion = originalGameVersion;
        settings.hitmanFolder = originalHitmanFolder;
        std::filesystem::remove_all(output);
    }

    /// Scans a 007 First Light install's resource packages as NavKit does while a First Light scene is loaded, extracts
    /// its collision meshes (ALOC), and loads and saves its navmeshes (NAVP).
    void testFirstLightGameFiles(const std::filesystem::path& firstLightFolder) {
        check(Rpkg::isFirstLightFolder(firstLightFolder),
            "NAVKIT_FIRST_LIGHT_FOLDER should hold Retail/007FirstLight.exe");
        NavKitSettings& settings = NavKitSettings::getInstance();
        const std::string originalFirstLightFolder = settings.firstLightFolder;
        const std::string originalOutputFolder = settings.outputFolder;
        const std::string originalGameVersion = Rpkg::gameVersion;
        PartitionManager* const originalPartitionManager = Rpkg::partitionManager;
        const bool originalComplete = Rpkg::extractionDataInitComplete;
        const std::filesystem::path output = uniqueTestFolder("navkit-first-light");
        settings.firstLightFolder = firstLightFolder.string();
        settings.outputFolder = output.string();
        Rpkg::gameVersion = Rpkg::GAME_KNT;
        Rpkg::partitionManager = nullptr;
        Rpkg::initExtractionData();
        check(Rpkg::canExtract() && Rpkg::partitionManager != nullptr,
            "First Light's resource packages should be scanned (this needs a navkit-rpkg-lib that reads KNT)");

        if (Rpkg::canExtract() && Rpkg::partitionManager != nullptr) {
            const std::set<std::string> alocs = Rpkg::resourceHashesInRpkgs("ALOC");
            check(!alocs.empty(), "First Light should have collision meshes (ALOC)");
            std::vector<std::string> someAlocs;
            for (const std::string& hash : alocs) {
                if (someAlocs.size() == 20) {
                    break;
                }
                someAlocs.push_back(hash);
            }
            check(Rpkg::extractResourcesFromRpkgs(someAlocs, "ALOC", output / "aloc") == 0,
                "First Light's ALOCs should be extracted");
            for (const std::string& hash : someAlocs) {
                const std::filesystem::path path = output / "aloc" / (hash + ".ALOC");
                check(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) > 0,
                    hash + ".ALOC should be extracted with its data");
            }
            std::cout << "  " << someAlocs.size() << " of " << alocs.size() << " ALOCs extracted" << std::endl;

            const std::set<std::string> navps = Rpkg::resourceHashesInRpkgs("NAVP");
            std::vector<std::string> someNavps;
            for (const std::string& hash : navps) {
                if (someNavps.size() == 3) {
                    break;
                }
                someNavps.push_back(hash);
            }
            if (someNavps.empty()) {
                std::cout << "  [skip] First Light has no NAVP resources to load and save" << std::endl;
            } else {
                check(Rpkg::extractResourcesFromRpkgs(someNavps, "NAVP", output / "navp") == 0,
                    "First Light's NAVPs should be extracted");
            }
            for (const std::string& hash : someNavps) {
                const std::filesystem::path path = output / "navp" / (hash + ".NAVP");
                const std::filesystem::path saved = output / "navp" / (hash + "_saved.NAVP");
                NavPower::NavMesh loaded = NavWeakness::LoadNavMeshFromBinary(path.string().c_str());
                NavWeakness::OutputNavMesh_NAVP_Write(&loaded, saved.string().c_str());
                const NavPower::NavMesh reloaded = NavWeakness::LoadNavMeshFromBinary(saved.string().c_str());
                const int areas = Navp::getTotalAreaCount(&loaded);
                check(areas > 0, hash + ".NAVP should have areas");
                check(Navp::getTotalAreaCount(&reloaded) == areas, hash + ".NAVP should save and load back its areas");
                std::cout << "  " << hash << ".NAVP: " << areas << " areas, saved "
                          << (readTestFile(path) == readTestFile(saved) ? "byte for byte" : "with different bytes")
                          << std::endl;
                check(
                    Navp::gameOfNavp(loaded) == Scene::GAME_KNT, hash + ".NAVP should be recognized as First Light's");
                const Nmsh nmsh = Nmsh::parse(Nmsh::fromNavMesh(loaded).serialize());
                check(nmsh.polygons.size() == static_cast<size_t>(areas), hash + ".NAVP should save as an NMSH");
                NavPower::NavMesh fromNmsh = nmsh.toNavMesh();
                check(Navp::getTotalAreaCount(&fromNmsh) == areas, hash + ".NAVP's NMSH should load back its areas");
            }
        }

        if (Rpkg::partitionManager != nullptr) {
            free_partition_manager(Rpkg::partitionManager);
        }
        Rpkg::partitionManager = originalPartitionManager;
        Rpkg::extractionDataInitComplete = originalComplete;
        Rpkg::gameVersion = originalGameVersion;
        settings.firstLightFolder = originalFirstLightFolder;
        settings.outputFolder = originalOutputFolder;
        std::filesystem::remove_all(output);
    }

    void testModuleDefaultsAndRpkgGating() {
        Grid& grid = Grid::getInstance();
        const float originalSpacing = grid.spacing;
        const float originalXOffset = grid.xOffset;
        const float originalYOffset = grid.yOffset;
        Airg::resetDefaults();
        checkNear(grid.spacing, 2.25f);
        checkNear(grid.xOffset, 0.0f);
        checkNear(grid.yOffset, 0.0f);
        grid.spacing = originalSpacing;
        grid.xOffset = originalXOffset;
        grid.yOffset = originalYOffset;

        const bool originalReady = Rpkg::extractionDataInitComplete;
        const bool originalUnknownVersion = Rpkg::unknownGameVersion;
        Rpkg::extractionDataInitComplete = false;
        Rpkg::unknownGameVersion = false;
        check(!Rpkg::canExtract(), "Rpkg extraction should wait for initialization");
        Rpkg::extractionDataInitComplete = true;
        check(Rpkg::canExtract(), "Rpkg extraction should be enabled when initialization completes");
        Rpkg::unknownGameVersion = true;
        check(!Rpkg::canExtract(), "Rpkg extraction should reject unknown game versions");
        Rpkg::extractionDataInitComplete = originalReady;
        Rpkg::unknownGameVersion = originalUnknownVersion;

        const std::filesystem::path gameFolder =
            std::filesystem::temp_directory_path() / ("navkit-game-detection-" + std::to_string(std::rand()));
        std::filesystem::create_directories(gameFolder / "Retail");
        std::ofstream(gameFolder / "Retail" / "HITMAN3.exe").put('x');
        check(!Rpkg::isFirstLightFolder(gameFolder), "A HITMAN 3 install is not a First Light folder");
        std::ofstream(gameFolder / "Retail" / "007FirstLight.exe").put('x');
        check(Rpkg::isFirstLightFolder(gameFolder), "A folder with Retail\\007FirstLight.exe is a First Light folder");
        const std::string originalGameVersion = Rpkg::gameVersion;
        NavKitSettings& gameSettings = NavKitSettings::getInstance();
        const std::string originalHitmanFolder = gameSettings.hitmanFolder;
        const std::string originalFirstLightFolder = gameSettings.firstLightFolder;
        gameSettings.hitmanFolder = "hitman";
        gameSettings.firstLightFolder = gameFolder.string();
        Rpkg::gameVersion = Rpkg::GAME_HM3;
        check(Rpkg::gameFolder() == std::filesystem::path("hitman"), "HITMAN 3 packages come from the Hitman folder");
        Rpkg::gameVersion = Rpkg::GAME_KNT;
        check(Rpkg::gameFolder() == gameFolder, "First Light packages come from the First Light folder");
        Rpkg::useGame(Scene::GAME_HMA);
        check(Rpkg::gameVersion == Rpkg::GAME_KNT, "An Absolution scene should not change the packages scanned");
        // The Hitman (2016) Alpha has no Retail folder, and takes the place of HITMAN 3 in the Hitman Directory.
        const std::filesystem::path alphaFolder = gameFolder / "alpha";
        std::filesystem::create_directories(alphaFolder / "Runtime");
        std::ofstream(alphaFolder / "Runtime" / "chunk0.rpkg").put('x');
        check(!Rpkg::isHitman2016AlphaFolder(alphaFolder), "Packages alone are not an Alpha install");
        std::ofstream(alphaFolder / "hitman5.dll").put('x');
        check(Rpkg::isHitman2016AlphaFolder(alphaFolder), "A folder with hitman5.dll and packages is an Alpha install");
        check(!Rpkg::isHitman2016AlphaFolder(gameFolder), "A HITMAN 3 install is not an Alpha install");
        gameSettings.hitmanFolder = alphaFolder.string();
        Rpkg::gameVersion = Rpkg::GAME_HM2016_ALPHA;
        check(Rpkg::gameFolder() == alphaFolder, "Alpha packages come from the Hitman folder");
        Rpkg::useGame(Scene::GAME_HM3);
        check(Rpkg::gameVersion == Rpkg::GAME_HM2016_ALPHA, "A HITMAN 3 scene should not rescan the Alpha as HITMAN 3");
        // A folder that is not a Windows HITMAN install, such as the macOS one, has no HITMAN3.exe to hash.
        const std::filesystem::path otherInstall = gameFolder / "other";
        std::filesystem::create_directories(otherInstall / "Retail");
        gameSettings.hitmanFolder = otherInstall.string();
        Rpkg::gameVersion = Rpkg::GAME_HM3;
        const bool versionUnknownBefore = Rpkg::unknownGameVersion;
        bool versionCheckThrew = false;
        try {
            Rpkg::checkHitmanVersion();
        } catch (...) {
            versionCheckThrew = true;
        }
        check(!versionCheckThrew, "The version check should not throw for a folder without HITMAN3.exe");
        check(Rpkg::unknownGameVersion, "A folder without HITMAN3.exe should not be read as HITMAN 3");
        Rpkg::unknownGameVersion = versionUnknownBefore;
        gameSettings.hitmanFolder = originalHitmanFolder;
        gameSettings.firstLightFolder = originalFirstLightFolder;
        Rpkg::gameVersion = originalGameVersion;
        std::filesystem::remove_all(gameFolder);

        SceneMesh& sceneMesh = SceneMesh::getInstance();
        std::array<bool, 8> lods{};
        std::copy_n(sceneMesh.primLods, lods.size(), lods.begin());
        const MeshType originalMeshType = sceneMesh.meshTypeForBuild;
        const SceneMeshBuildType originalBuildType = sceneMesh.sceneMeshBuildType;
        const bool originalSkipExtraction = sceneMesh.skipExtractingAlocsOrPrims;
        const bool originalFilter = sceneMesh.filterToIncludeBox;
        sceneMesh.resetDefaults();
        check(sceneMesh.buildPrimLodsString() == "11111111", "scene mesh defaults should enable all Prim LODs");
        std::copy(lods.begin(), lods.end(), sceneMesh.primLods);
        sceneMesh.meshTypeForBuild = originalMeshType;
        sceneMesh.sceneMeshBuildType = originalBuildType;
        sceneMesh.skipExtractingAlocsOrPrims = originalSkipExtraction;
        sceneMesh.filterToIncludeBox = originalFilter;
    }

    void testModuleStateAndCapabilities() {
        Airg& airg = Airg::getInstance();
        Navp& navp = Navp::getInstance();
        Scene& scene = Scene::getInstance();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        NavKitSettings& settings = NavKitSettings::getInstance();

        check(sceneMesh.canLoad(), "scene mesh should load when no path is pending");
        sceneMesh.glbToLoad = "pending.glb";
        check(!sceneMesh.canLoad(), "scene mesh should not load while another path is pending");
        sceneMesh.glbToLoad.clear();

        for (int i = 0; i < 8; ++i) {
            sceneMesh.primLods[i] = (i % 2) == 0;
        }
        check(sceneMesh.buildPrimLodsString() == "10101010", "Prim LOD string should preserve all LOD toggles");
        sceneMesh.blendFileBuilt = true;
        check(sceneMesh.canSaveBlend(), "built Blender scene should be saveable");
        sceneMesh.blendFileBuilt = false;
        check(!sceneMesh.canSaveBlend(), "unbuilt Blender scene should not be saveable");

        airg.state.loaded = false;
        airg.state.loading = false;
        airg.state.saving = false;
        navp.state.loaded = false;
        check(airg.canLoad(), "Airg load should be available when idle");
        check(!airg.canSave(), "Airg save should be unavailable without loaded data");
        check(!airg.canBuildAirg(), "Airg build should require a loaded Navmesh");
        navp.state.loaded = true;
        sceneMesh.state.loaded = false;
        check(!airg.canBuildAirg(), "Airg build should require loaded collision geometry");
        sceneMesh.state.loaded = true;
        check(airg.canBuildAirg(), "Airg build should be enabled with Navp and collision geometry");
        airg.state.building = true;
        check(!airg.canBuildAirg(), "Airg build should be disabled while already building");
        airg.state.building = false;
        airg.state.loaded = true;
        check(airg.canSave(), "loaded Airg should be saveable");
        airg.state.loading = true;
        check(!airg.canLoad(), "Airg load should be disabled while loading");
        airg.state.loading = false;
        airg.state.saving = true;
        check(!airg.canLoad() && !airg.canSave() && !airg.canBuildAirg(),
            "Airg save transaction should lock load, save, and build actions");
        airg.state.saving = false;

        navp.state.loaded = true;
        navp.state.loading = false;
        navp.state.building = false;
        check(navp.canSave(), "loaded idle Navp should be saveable");
        navp.state.loading = true;
        check(!navp.canSave(), "Navp should not be saveable while loading");
        navp.state.loading = false;
        navp.state.building = true;
        check(!navp.canSave(), "Navp should not be saveable while building");
        navp.state.building = false;
        navp.state.loaded = false;

        const std::string oldHitmanFolder = settings.hitmanFolder;
        const std::string oldOutputFolder = settings.outputFolder;
        const std::string oldBlenderPath = settings.blenderPath;
        const bool oldExtracting = sceneMesh.extractingResources;
        const bool oldSceneLoaded = scene.state.loaded;
        const bool oldBuildStarted = sceneMesh.blenderSceneMeshBuildStarted;
        const bool oldBuildDone = sceneMesh.blenderSceneMeshGenerationDone;
        const bool oldExtractionReady = Rpkg::extractionDataInitComplete;
        settings.hitmanFolder = "hitman";
        settings.outputFolder = "output";
        settings.blenderPath = "blender";
        sceneMesh.extractingResources = false;
        scene.state.loaded = true;
        sceneMesh.blenderSceneMeshBuildStarted = false;
        sceneMesh.blenderSceneMeshGenerationDone = false;
        Rpkg::extractionDataInitComplete = true;
        check(sceneMesh.canBuildGlbFromScene(), "scene mesh build should be enabled when prerequisites are ready");
        sceneMesh.extractingResources = true;
        check(!sceneMesh.canBuildGlbFromScene(), "scene mesh build should wait for resource extraction");
        sceneMesh.extractingResources = false;
        sceneMesh.blenderSceneMeshBuildStarted = true;
        check(!sceneMesh.canBuildGlbFromScene(), "scene mesh build should not start twice");

        settings.hitmanFolder = oldHitmanFolder;
        settings.outputFolder = oldOutputFolder;
        settings.blenderPath = oldBlenderPath;
        sceneMesh.extractingResources = oldExtracting;
        scene.state.loaded = oldSceneLoaded;
        sceneMesh.blenderSceneMeshBuildStarted = oldBuildStarted;
        sceneMesh.blenderSceneMeshGenerationDone = oldBuildDone;
        Rpkg::extractionDataInitComplete = oldExtractionReady;
    }

    void testClearAndNewProjectOptions() {
        Scene& scene = Scene::getInstance();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        Navp& navp = Navp::getInstance();
        Airg& airg = Airg::getInstance();

        // 1. Test Scene::clear and Menu New Scene
        scene.state.loaded = true;
        scene.loadedSceneFile = "test.nav.json";
        scene.version = 3;
        scene.gates.push_back({});
        scene.rooms.push_back({});
        scene.exclusionBoxes.push_back({});
        scene.pfSeedPoints.push_back({});
        navp.selectedExclusionBoxIndex = 0;
        navp.selectedPfSeedPointIndex = 0;

        Menu::handleMenuClicked(IDM_FILE_NEW_SCENE);
        check(!scene.state.loaded, "New Scene should set sceneLoaded to false");
        check(scene.loadedSceneFile.empty(), "New Scene should clear loadedSceneFile");
        check(scene.gates.empty(), "New Scene should clear gates");
        check(scene.rooms.empty(), "New Scene should clear rooms");
        check(scene.exclusionBoxes.empty(), "New Scene should clear exclusionBoxes");
        check(scene.pfSeedPoints.empty(), "New Scene should clear pfSeedPoints");
        check(navp.selectedExclusionBoxIndex == -1, "New Scene should reset selectedExclusionBoxIndex");
        check(navp.selectedPfSeedPointIndex == -1, "New Scene should reset selectedPfSeedPointIndex");

        // 2. Test SceneMesh::clear and Menu New Scene Mesh
        sceneMesh.state.loaded = true;
        sceneMesh.loadedGlbFile = "test.glb";
        sceneMesh.blendFileBuilt = true;
        RecastAdapter::getInstance().selectedObject = "SomeObject";
        RecastAdapter::getInstance().markerPositionSet = true;

        Menu::handleMenuClicked(IDM_FILE_NEW_SCENE_MESH);
        check(!sceneMesh.state.loaded, "New Scene Mesh should clear the loaded GLB");
        check(!sceneMesh.blendFileBuilt, "New Scene Mesh should set blendFileBuilt to false");
        check(sceneMesh.model.meshes.empty(), "New Scene Mesh should clear model meshes");
        check(RecastAdapter::getInstance().selectedObject.empty(),
            "New Scene Mesh should clear selectedObject in RecastAdapter");
        check(!RecastAdapter::getInstance().markerPositionSet, "New Scene Mesh should clear markerPositionSet");

        // 3. Test Navp::clear and Menu New Navmesh
        navp.state.loaded = true;
        navp.selectedNavpAreaIndex = 5;
        navp.loadedNavpText = "test.navp";
        navp.kdTreeNodes.push_back({});

        Menu::handleMenuClicked(IDM_FILE_NEW_NAVP);
        check(!navp.state.loaded, "New Navmesh should clear the loaded state");
        check(navp.selectedNavpAreaIndex == -1, "New Navmesh should reset selectedNavpAreaIndex");
        check(navp.loadedNavpText.empty(), "New Navmesh should clear loadedNavpText");
        check(navp.kdTreeNodes.empty(), "New Navmesh should clear kdTreeNodes");

        // 4. Test Airg::clear and Menu New Airg
        airg.state.loaded = true;
        airg.selectedWaypointIndex = 3;
        airg.loadedAirgText = "test.airg";
        airg.reasoningGrid->m_WaypointList.push_back({});

        Menu::handleMenuClicked(IDM_FILE_NEW_AIRG);
        check(!airg.state.loaded, "New Airg should clear the loaded state");
        check(airg.selectedWaypointIndex == -1, "New Airg should reset selectedWaypointIndex");
        check(airg.reasoningGrid->m_WaypointList.empty(), "New Airg should reset reasoningGrid");

        // 5. Test New Project clears everything
        scene.state.loaded = true;
        sceneMesh.state.loaded = true;
        navp.state.loaded = true;
        airg.state.loaded = true;
        Gfxf::getInstance().state.loaded = true;
        Gfxf::getInstance().loadedFile = "test.gfx";
        Gfxf::getInstance().layerNames = {"Level 00", "Level 01"};
        Gfxf::getInstance().selectedLayerIndex = 1;
        scene.gates.push_back({});
        navp.selectedNavpAreaIndex = 2;
        airg.selectedWaypointIndex = 1;

        Menu::handleMenuClicked(IDM_FILE_NEW_PROJECT);
        check(!scene.state.loaded, "New Project should clear Scene");
        check(!sceneMesh.state.loaded, "New Project should clear SceneMesh");
        check(!navp.state.loaded, "New Project should clear Navmesh");
        check(!airg.state.loaded, "New Project should clear Airg");
        check(scene.gates.empty(), "New Project should clear scene gates");
        check(navp.selectedNavpAreaIndex == -1, "New Project should reset navp selection");
        check(airg.selectedWaypointIndex == -1, "New Project should reset airg selection");
        check(!Gfxf::getInstance().state.loaded, "New Project should clear GFXF");
        check(Gfxf::getInstance().loadedFile.empty(), "New Project should clear the loaded GFXF path");
        check(Gfxf::getInstance().layerNames.empty(), "New Project should clear the loaded map layers");
        check(Gfxf::getInstance().selectedLayerIndex == 0, "New Project should reset the selected map layer");

        Gfxf::getInstance().state.loaded = true;
        Gfxf::getInstance().loadedFile = "test.gfx";
        Gfxf::getInstance().layerNames = {"Level 00", "Level 01"};
        Gfxf::getInstance().selectedLayerIndex = 1;
        Menu::handleMenuClicked(IDM_FILE_NEW_GFXF);
        check(!Gfxf::getInstance().state.loaded, "New GFXF should clear the loaded GFXF");
        check(Gfxf::getInstance().loadedFile.empty(), "New GFXF should clear the loaded GFXF path");
        check(Gfxf::getInstance().layerNames.empty(), "New GFXF should clear the loaded map layers");
        check(Gfxf::getInstance().selectedLayerIndex == 0, "New GFXF should reset the selected map layer");

        Gfxf::getInstance().showGfxf = true;
        Menu::handleMenuClicked(IDM_VIEW_GFXF_SHOW_GFXF);
        check(!Gfxf::getInstance().showGfxf, "Show GFXF should toggle viewport visibility");
        Gfxf::getInstance().showGfxf = true;

        Crmd::getInstance().showCrmd = true;
        Menu::handleMenuClicked(IDM_VIEW_CRMD_SHOW_CRMD);
        check(!Crmd::getInstance().showCrmd, "Show Crmd should toggle viewport visibility");
        Crmd::getInstance().showCrmd = true;
    }

    std::filesystem::path makeProjectTestDirectory() {
        const std::filesystem::path directory = std::filesystem::temp_directory_path() /
            ("navkit-project-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        return directory;
    }

    void testProjectJsonRoundTrip() {
        const std::filesystem::path directory = makeProjectTestDirectory();
        const std::filesystem::path outside = std::filesystem::temp_directory_path() / "navkit-outside" / "scene.glb";
        ProjectFile project;
        project.scene = FileSource::disk((directory / "sub" / "scene \"quoted\".nav.json").string());
        project.sceneMesh = FileSource::disk(outside.string());
        project.navp = FileSource::rpkg("00ABCDEF01234567");
        project.airg = FileSource::generated();
        project.crmds = {{FileSource::disk((directory / "a.CRMD").string()), "00ABCDEF01234567:0123456789abcdef"},
            {FileSource::rpkg("0011223344556677"), {}}, {FileSource::generated(), {}}};
        project.settings["Recast"]["cellSize"] = "0.250000";
        project.settings["Crmd"]["snapHeightsToGlb"] = "false";

        const std::string json = Project::toJson(project, directory);
        check(json.find(R"("path":"sub/scene \"quoted\".nav.json")") != std::string::npos,
            "Paths inside the project folder are stored relative to it");
        check(json.find(outside.lexically_normal().generic_string()) != std::string::npos,
            "Paths outside the project folder are stored absolute");
        check(json.find("gfxf") == std::string::npos, "Files that are not loaded are left out");

        const ProjectFile loaded = Project::fromJson(json, directory);
        check(loaded.scene ==
                FileSource::disk((directory / "sub" / "scene \"quoted\".nav.json").lexically_normal().string()),
            "Relative scene path resolves against the project folder");
        check(loaded.sceneMesh == FileSource::disk(outside.lexically_normal().string()), "Absolute path round trips");
        check(loaded.navp == FileSource::rpkg("00ABCDEF01234567"), "Rpkg source keeps only its hash");
        check(loaded.airg == FileSource::generated(), "Generated source round trips");
        check(loaded.gfxf.kind == FileSource::Kind::None, "Missing entries stay empty");
        check(loaded.crmds.size() == 3, "All Crmd sources round trip");
        check(loaded.crmds[0].crowdKey == "00ABCDEF01234567:0123456789abcdef", "Crmd crowd key round trips");
        check(loaded.crmds[1] == CrmdSource{FileSource::rpkg("0011223344556677"), {}}, "Crmd rpkg source round trips");
        check(loaded.settings == project.settings, "Settings round trip");
        std::filesystem::remove_all(directory);
    }

    void testProjectVoxlSourcesRoundTrip() {
        const std::filesystem::path directory = makeProjectTestDirectory();
        ProjectFile project;
        project.voxls = {{FileSource::disk((directory / "built.VOXL").string()), {}, "3e1d1b3a8c2f0011"},
            {FileSource::rpkg("00C30495ACD7992A"), "00C30495ACD7992A", {}},
            {FileSource::disk((directory / "00C30495ACD7992A.VOXL").string()), "00C30495ACD7992A", {}},
            {FileSource::generated(), {}, "0011"}};
        const std::string json = Project::toJson(project, directory);
        check(json.find(R"("voxls":[{"source":"disk","path":"built.VOXL","entity":"3e1d1b3a8c2f0011"})") !=
                std::string::npos,
            "A built Voxl is stored with the voxel space it was built for");
        check(json.find(R"({"source":"rpkg","hash":"00C30495ACD7992A"})") != std::string::npos,
            "An rpkg Voxl's resource hash is its source's hash");
        const ProjectFile loaded = Project::fromJson(json, directory);
        check(loaded.voxls.size() == 4, "All Voxl sources round trip");
        check(loaded.voxls[0] ==
                VoxlSource{
                    FileSource::disk((directory / "built.VOXL").lexically_normal().string()), {}, "3e1d1b3a8c2f0011"},
            "A disk Voxl and its voxel space round trip");
        check(loaded.voxls[1] == project.voxls[1], "An rpkg Voxl round trips with its resource hash");
        check(loaded.voxls[2].resourceHash == "00C30495ACD7992A", "A saved game Voxl keeps its resource hash");
        check(loaded.voxls[3] == project.voxls[3], "A generated Voxl round trips");
        check(Project::fromJson(Project::toJson(ProjectFile{}, directory), directory).voxls.empty(),
            "A project without Voxls has none");
        std::filesystem::remove_all(directory);
    }

    void testProjectSavesAndReopensVoxls() {
        const std::filesystem::path directory = makeProjectTestDirectory();
        Project& project = Project::getInstance();
        project.newProject();
        Voxl& voxl = Voxl::getInstance();
        Json::VoxelSpace voxelSpace;
        voxelSpace.id = "3e1d1b3a8c2f0011";
        voxelSpace.name = "VoxelSpace";
        voxelSpace.transform.x = {1, 0, 0};
        voxelSpace.transform.y = {0, 1, 0};
        voxelSpace.transform.z = {0, 0, 1};
        voxelSpace.globalSize = {8, 4, 4};
        const std::vector<std::array<glm::vec3, 3>> floor = {
            {glm::vec3(-10, -10, -1.75f), glm::vec3(10, -10, -1.75f), glm::vec3(10, 10, -1.75f)},
            {glm::vec3(-10, -10, -1.75f), glm::vec3(10, 10, -1.75f), glm::vec3(-10, 10, -1.75f)}};
        voxl.buildForVoxelSpace(voxelSpace, floor);
        check(voxl.voxelSpaceCount() == 1, "A Voxl is built for the voxel space");
        const ProjectFile built = Project::captureCurrentProject();
        check(built.voxls.size() == 1 && built.voxls[0].file == FileSource::generated() &&
                built.voxls[0].entityId == voxelSpace.id,
            "A built Voxl is captured as generated, with its voxel space");

        const std::string voxlPath = (directory / "VoxelSpace.VOXL").string();
        voxl.saveVoxl(voxlPath, 0);
        voxl.setVoxelSpaceSource(0, FileSource::disk(voxlPath));
        const std::optional<VoxelSpace::Summary> summary = voxl.summary();
        const std::string projectPath = (directory / "Voxl.nvproj.json").string();
        check(project.saveProject(projectPath), "A project with a Voxl saves");

        project.newProject();
        check(voxl.voxelSpaceCount() == 0, "New Project clears the Voxls");
        check(project.openProject(projectPath), "A project with a Voxl opens");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (project.isBusy() && std::chrono::steady_clock::now() < deadline) {
            project.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(!project.isBusy(), "Opening the project finishes loading the Voxl");
        const std::vector<VoxlSource> sources = voxl.voxelSpaceSources();
        check(sources.size() == 1 &&
                sources[0].file == FileSource::disk(std::filesystem::u8path(voxlPath).lexically_normal().string()) &&
                sources[0].entityId == voxelSpace.id,
            "The Voxl reopens from its file, still belonging to its voxel space");
        const std::optional<VoxelSpace::Summary> reopened = voxl.summary();
        check(summary && reopened && reopened->leaves == summary->leaves && reopened->nodes == summary->nodes,
            "The reopened Voxl is the one that was saved");

        project.newProject();
        if (voxl.backgroundWorker) {
            voxl.backgroundWorker.reset();
        }
        std::filesystem::remove_all(directory);
    }

    void testProjectSettingsApplyAndReset() {
        ProjectSettings& projectSettings = ProjectSettings::getInstance();
        projectSettings.replaceValues({{"Crmd", {{"snapHeightsToGlb", "false"}}}, {"Airg", {{"spacing", "1.5"}}},
            {"Obj", {{"meshTypeForBuild", "PRIM"}}}});
        projectSettings.applyToModules();
        check(!Crmd::getInstance().snapHeightsToGlb, "Crmd reads its settings from the project");
        checkNear(Grid::getInstance().spacing, 1.5f);
        check(SceneMesh::getInstance().meshTypeForBuild == PRIM, "Scene mesh reads its settings from the project");

        Project::getInstance().projectFile = "somewhere.nvproj.json";
        Menu::handleMenuClicked(IDM_FILE_NEW_PROJECT);
        check(projectSettings.getValues().empty(), "New Project clears the project settings");
        check(Crmd::getInstance().snapHeightsToGlb, "New Project restores the Crmd default");
        checkNear(Grid::getInstance().spacing, 2.25f);
        check(SceneMesh::getInstance().meshTypeForBuild == ALOC, "New Project restores the scene mesh default");
        check(Project::getInstance().projectFile.empty(), "New Project forgets the project file");
    }

    void testProjectSettingsOnlyStoreChanges() {
        Project::getInstance().newProject();
        ProjectSettings& projectSettings = ProjectSettings::getInstance();
        RecastAdapter::getInstance().saveSettings();
        SceneMesh::getInstance().saveSceneMeshSettings();
        Crmd::getInstance().saveSettings();
        check(projectSettings.getValues().empty(), "Saving default settings stores nothing");

        projectSettings.setValue("Recast", "cellSize", "0.300000");
        check(projectSettings.getValues().at("Recast").at("cellSize") == "0.300000", "A changed setting is stored");
        projectSettings.setValue("Recast", "cellSize", std::to_string(0.1f));
        check(projectSettings.getValues().empty(), "Setting a value back to its default removes it");
        check(std::string(projectSettings.getValue("Recast", "agentHeight")) == "1.8", "Unset settings read defaults");

        projectSettings.replaceValues({{"Airg", {{"spacing", "2.250000"}}}, {"Crmd", {{"snapHeightsToGlb", "false"}}}});
        check(projectSettings.getValues().size() == 1 && projectSettings.getValues().contains("Crmd"),
            "Loaded settings that match their defaults are dropped");
        Project::getInstance().newProject();
    }

    void testProjectRejectsInvalidAirgSpacing() {
        ProjectSettings& projectSettings = ProjectSettings::getInstance();
        for (const char* invalidSpacing : {"0", "-1", "abc", "inf"}) {
            projectSettings.replaceValues({{"Airg", {{"spacing", invalidSpacing}}}});
            projectSettings.applyToModules();
            checkNear(Grid::getInstance().spacing, Grid::defaultSpacing());
        }
        projectSettings.replaceValues({{"Airg", {{"spacing", "1.25"}}}});
        projectSettings.applyToModules();
        checkNear(Grid::getInstance().spacing, 1.25f);
        Project::getInstance().newProject();
    }

    void testEditedRpkgSourcesBecomeGenerated() {
        FileSource source = FileSource::rpkg("00ABCDEF01234567");
        source.markEdited();
        check(source == FileSource::generated(), "Editing rpkg data makes it generated");
        FileSource diskSource = FileSource::disk("a.navp");
        diskSource.markEdited();
        check(diskSource == FileSource::disk("a.navp"), "Editing disk data keeps its path");

        Airg& airg = Airg::getInstance();
        airg.clear();
        airg.reasoningGrid->m_WaypointList.resize(2);
        airg.reasoningGrid->m_WaypointList[0].nNeighbors[2] = 1;
        airg.reasoningGrid->m_WaypointList[1].nNeighbors[6] = 0;
        airg.source = FileSource::rpkg("00ABCDEF01234567");
        airg.disconnectWaypoints(0, 1);
        check(airg.source == FileSource::generated(), "Disconnecting waypoints in an rpkg Airg makes it generated");
        airg.clear();
    }

    void testSceneClearResetsLoading() {
        Scene& scene = Scene::getInstance();
        scene.state.loading = true;
        scene.clear();
        check(!scene.state.loading, "Clearing the scene resets its loading flag");
    }

    void testRpkgDisplayNames() {
        check(Rpkg::displayName("00AB", "") == "00AB", "Resources without an IOI string show their hash");
        check(Rpkg::displayName("00AB", "[assembly:/a.navp]") == "[assembly:/a.navp]", "IOI strings are preferred");
        std::map<std::string, std::string> names = {{"00AB", "[assembly:/a.navp]"}};
        std::mutex mutex;
        check(Rpkg::displayNameForHash(names, mutex, "00AB") == "[assembly:/a.navp]", "Known hashes show their name");
        check(Rpkg::displayNameForHash(names, mutex, "00CD") == "00CD", "Unknown hashes show the hash");
    }

    void testProjectCapturesLoadedSources() {
        Project::getInstance().newProject();
        Scene& scene = Scene::getInstance();
        Navp& navp = Navp::getInstance();
        Airg& airg = Airg::getInstance();
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        scene.state.loaded = true;
        scene.source = FileSource::disk("scene.nav.json");
        navp.state.loaded = true;
        navp.source = FileSource::rpkg("00ABCDEF01234567");
        airg.state.loaded = true;
        sceneMesh.source = FileSource::disk("not-loaded.glb");

        const ProjectFile project = Project::captureCurrentProject();
        check(project.scene == FileSource::disk("scene.nav.json"), "Loaded scene source is captured");
        check(project.navp == FileSource::rpkg("00ABCDEF01234567"), "Loaded navp rpkg source is captured");
        check(project.airg == FileSource::generated(), "Loaded data with no recorded source counts as generated");
        check(project.sceneMesh.kind == FileSource::Kind::None, "Sources of unloaded files are left out");
        Project::getInstance().newProject();
        check(scene.source.kind == FileSource::Kind::None && navp.source.kind == FileSource::Kind::None,
            "Clearing a module forgets its source");
    }

    void testSaveAndOpenProject() {
        const std::filesystem::path directory = makeProjectTestDirectory();
        Project& project = Project::getInstance();
        project.newProject();
        ProjectSettings::getInstance().setValue("Crmd", "snapHeightsToGlb", "false");
        const std::string projectPath = (directory / "Test.nvproj.json").string();
        check(project.saveProject(projectPath), "Project saves");
        check(project.projectFile == projectPath, "Saving remembers the project file");
        {
            std::ifstream in(projectPath);
            std::stringstream contents;
            contents << in.rdbuf();
            const ProjectFile saved = Project::fromJson(contents.str(), directory);
            check(saved.settings.at("Crmd").at("snapHeightsToGlb") == "false", "Saved project holds the settings");
        }

        {
            std::ofstream out(directory / "Broken.nvproj.json");
            out << R"({"version":1,"files":{"scene":{"source":"generated"},)"
                << R"("navp":{"source":"disk","path":"missing.navp"}},"settings":{"Airg":{"spacing":"3.5"}}})";
        }
        project.newProject();
        check(project.openProject((directory / "Broken.nvproj.json").string()), "Project with problems still opens");
        checkNear(Grid::getInstance().spacing, 3.5f);
        check(project.isBusy(), "The missing navp is queued for loading");
        project.update();
        check(!project.isBusy(), "A missing file is skipped");
        check(!Navp::getInstance().state.loaded, "Nothing is loaded for a missing file");
        check(!Scene::getInstance().state.loaded, "Nothing is loaded for a generated file");

        project.newProject();
        std::filesystem::remove_all(directory);
    }

    void testSavingOneFileUpdatesProject() {
        const std::filesystem::path directory = makeProjectTestDirectory();
        Project& project = Project::getInstance();
        project.newProject();
        Navp& navp = Navp::getInstance();
        navp.state.loaded = true;
        navp.source = FileSource::generated();
        const std::string navpPath = (directory / "Saved.NAVP").string();

        Project::fileSaved([&navp, navpPath] { navp.source = FileSource::disk(navpPath); });
        check(navp.source == FileSource::disk(navpPath), "Saving a file without a project still records its path");
        check(!std::filesystem::exists(directory / "Test.nvproj.json"), "No project file is written without a project");

        const std::string projectPath = (directory / "Test.nvproj.json").string();
        check(project.saveProject(projectPath), "Project saves");
        const std::string otherPath = (directory / "Other.NAVP").string();
        Project::fileSaved([&navp, otherPath] { navp.source = FileSource::disk(otherPath); });
        {
            std::ifstream in(projectPath);
            std::stringstream contents;
            contents << in.rdbuf();
            check(Project::fromJson(contents.str(), directory).navp == FileSource::disk(otherPath),
                "Saving a file rewrites the open project to point at it");
        }

        project.newProject();
        std::filesystem::remove_all(directory);
    }

    // Navmesh fixture for the waypoint connection tests: a walkable plane with a wall sliver between
    // x=4.6 and x=4.7 running from z=1 to z=9, with an open corridor along the bottom (z < 1) that connects
    // both sides of the wall. The two regions are joined exclusively through that corridor, so the path
    // between points placed above the bottom strip walks all the way down, across, and back up.
    struct WaypointNavFixture {
        dtNavMesh* navMesh = nullptr;
        dtNavMeshQuery* navQuery = nullptr;
        dtPolyRef polyBase = 0;

        dtPolyRef poly(const int index) const {
            return polyBase | static_cast<dtPolyRef>(index);
        }

        ~WaypointNavFixture() {
            if (navQuery != nullptr)
                dtFreeNavMeshQuery(navQuery);
            if (navMesh != nullptr)
                dtFreeNavMesh(navMesh);
        }
    };

    bool buildWaypointNavmesh(WaypointNavFixture& fixture) {
        // Coordinates are quantized (x10) against cs = 0.1, so 46 means x = 4.6.
        const unsigned short verts[] = {
            0, 0,
            0, // 0 (0, 0)
            46, 0,
            0, // 1 (4.6, 0)
            46, 0,
            10, // 2 (4.6, 1)
            0, 0,
            10, // 3 (0, 1)
            90, 0,
            0, // 4 (9, 0)
            90, 0,
            10, // 5 (9, 1)
            0, 0,
            90, // 6 (0, 9)
            46, 0,
            90, // 7 (4.6, 9)
            47, 0,
            90, // 8 (4.7, 9)
            47, 0,
            10, // 9 (4.7, 1)
            90, 0,
            90, // 10 (9, 9)
        };
        // Polygon i is followed by the neighbor indices of its four edges (0xffff = border):
        //   0: lower left,  1: upper left,  2: lower right,  3: right.
        // The passage between the left and right regions only exists along the bottom strip. The wall sliver
        // edges at x = 4.6 (polygon 1) and x = 4.7 (polygon 3) are borders without links.
        const unsigned short polyData[] = {
            0, 1, 2, 3, 0xffff, 2, 1,
            0xffff, // polygon 0 edges: bottom, right(sliver open), top(-x), left
            3, 2, 7, 6, 0, 0xffff, 0xffff,
            0xffff, // polygon 1 edges: bottom, right(sliver wall), top, left
            1, 4, 5, 2, 0xffff, 0xffff, 3,
            0, // polygon 2 edges: bottom, right, top, left(sliver open)
            9, 5, 10, 8, 2, 0xffff, 0xffff,
            0xffff, // polygon 3 edges: bottom, right, top, left(sliver wall)
        };
        constexpr int polyCount = 4;
        constexpr int nvp = 4;

        std::vector<unsigned short> polyFlags(polyCount, 0x01);
        std::vector<unsigned char> polyAreas(polyCount, 0);

        dtNavMeshCreateParams params;
        memset(&params, 0, sizeof(params));
        params.verts = const_cast<unsigned short*>(verts);
        params.vertCount = 11;
        params.polys = const_cast<unsigned short*>(polyData);
        params.polyFlags = polyFlags.data();
        params.polyAreas = polyAreas.data();
        params.polyCount = polyCount;
        params.nvp = nvp;
        params.tileX = 0;
        params.tileY = 0;
        params.tileLayer = 0;
        params.bmin[0] = -0.1f;
        params.bmin[1] = -0.1f;
        params.bmin[2] = -0.1f;
        params.bmax[0] = 9.1f;
        params.bmax[1] = 0.2f;
        params.bmax[2] = 9.1f;
        params.walkableHeight = 2.0f;
        params.walkableRadius = 0.1f;
        params.walkableClimb = 0.2f;
        params.cs = 0.1f;
        params.ch = 0.1f;
        params.buildBvTree = true;

        unsigned char* navData = nullptr;
        int navDataSize = 0;
        if (!dtCreateNavMeshData(&params, &navData, &navDataSize))
            return false;

        fixture.navMesh = dtAllocNavMesh();
        if (dtStatusFailed(fixture.navMesh->init(navData, navDataSize, DT_TILE_FREE_DATA))) {
            dtFreeNavMesh(fixture.navMesh);
            fixture.navMesh = nullptr;
            return false;
        }

        fixture.navQuery = dtAllocNavMeshQuery();
        if (dtStatusFailed(fixture.navQuery->init(fixture.navMesh, 2048))) {
            dtFreeNavMeshQuery(fixture.navQuery);
            fixture.navQuery = nullptr;
            dtFreeNavMesh(fixture.navMesh);
            fixture.navMesh = nullptr;
            return false;
        }

        const dtMeshTile* tile = fixture.navMesh->getTileAt(0, 0, 0);
        fixture.polyBase = fixture.navMesh->getPolyRefBase(tile);
        return true;
    }

    // Matches the RecastAdapter query filter that runs with generated areas.
    class WaypointQueryFilter final : public dtQueryFilter {
    public:
        WaypointQueryFilter() {
            setIncludeFlags(0xffff);
            setExcludeFlags(0);
            for (int i = 0; i < DT_MAX_AREAS; ++i)
                setAreaCost(i, 1.0f);
        }
    };

    void testWaypointConnectionsRespectWalls() {
        RecastAdapter& adapter = RecastAdapter::getInstance();
        WaypointNavFixture fixture;
        check(buildWaypointNavmesh(fixture), "waypoint navmesh should build");
        WaypointQueryFilter queryFilter;
        constexpr float spacing = 2.25f;
        constexpr float maxNeighborPathCost = spacing * 1.41421356f;
        constexpr float unlimited = FLT_MAX;

        // Start and end sit in adjacent walkable regions on opposite sides of a wall sliver and are close in
        // a straight line, but the open connecting corridor is along the bottom of the mesh, so the walked
        // distance is far larger than the budget.
        const Vec3 wallStart{4.8f, 0.0f, 8.2f};
        const Vec3 wallEnd{4.4f, 0.0f, 8.2f};
        check(!adapter.pfWaypointsConnected(fixture.navQuery, &queryFilter, wallStart, wallEnd, maxNeighborPathCost),
            "waypoints on opposite sides of a wall must not connect via the far away opening at the budget");
        check(adapter.pfWaypointsConnected(fixture.navQuery, &queryFilter, wallStart, wallEnd, unlimited),
            "waypoints on opposite sides of a wall connect without a cost budget");

        // Flat ground inside one large polygon: adjacent waypoints connect when the corridor matches the
        // straight line distance.
        const Vec3 flatStart{5.0f, 0.0f, 2.0f};
        const Vec3 flatEnd{6.6f, 0.0f, 3.6f};
        check(adapter.pfWaypointsConnected(fixture.navQuery, &queryFilter, flatStart, flatEnd, maxNeighborPathCost),
            "waypoints on flat ground within the diagonal spacing budget connect");

        const Vec3 exactDiagStart{5.0f, 0.0f, 2.0f};
        const Vec3 exactDiagEnd{7.25f, 0.0f, 4.25f};
        check(adapter.pfWaypointsConnected(
                  fixture.navQuery, &queryFilter, exactDiagStart, exactDiagEnd, maxNeighborPathCost),
            "waypoints separated by the exact diagonal spacing connect");

        // Large polygons cover multiple waypoints: positions inside one polygon can still be farther apart
        // than the budget, and the string-pulled distance decides, not the polygon cost.
        const Vec3 farSamePolyStart{8.8f, 0.0f, 1.5f};
        const Vec3 farSamePolyEnd{4.8f, 0.0f, 8.5f};
        check(!adapter.pfWaypointsConnected(
                  fixture.navQuery, &queryFilter, farSamePolyStart, farSamePolyEnd, maxNeighborPathCost),
            "same-polygon waypoints farther apart than the budget must not connect");
        check(adapter.pfWaypointsConnected(fixture.navQuery, &queryFilter, farSamePolyStart, farSamePolyEnd, unlimited),
            "same-polygon waypoints connect without a cost budget");
    }

    // The leaves that each leaf of a VOXL lists as its neighbours, in order.
    std::vector<std::vector<uint32_t>> voxlNeighbourLeaves(const VoxelSpace::Data& data) {
        std::vector<std::vector<uint32_t>> lists(data.leaves.size());
        for (size_t i = 0; i < data.leaves.size(); ++i) {
            const VoxelSpace::Leaf& leaf = data.leaves[i];
            for (uint32_t n = 0; n < leaf.neighbourCount; ++n) {
                const std::optional<uint32_t> other = data.neighbourLeaf(static_cast<size_t>(leaf.firstNeighbour) + n);
                check(other.has_value(), "every VOXL neighbour should be a leaf");
                lists[i].push_back(*other);
            }
        }
        return lists;
    }

    bool voxlLeavesTouch(const VoxelSpace::Leaf& a, const VoxelSpace::Leaf& b) {
        const std::array<int, 3> lowerA = {a.x, a.y, a.z};
        const std::array<int, 3> lowerB = {b.x, b.y, b.z};
        int overlapping = 0;
        int touching = 0;
        for (int axis = 0; axis < 3; ++axis) {
            const int lower = std::max(lowerA[axis], lowerB[axis]);
            const int upper =
                std::min(lowerA[axis] + static_cast<int>(a.size()), lowerB[axis] + static_cast<int>(b.size()));
            if (upper > lower) {
                ++overlapping;
            } else if (upper == lower) {
                ++touching;
            } else {
                return false;
            }
        }
        return overlapping == 2 && touching == 1;
    }

    // A floor, a pillar standing on it and a closed box, in a grid that is not a power of two.
    VoxelSpace::Grid syntheticVoxelGrid() {
        VoxelSpace::Grid grid(glm::uvec3(20, 12, 6));
        for (uint32_t y = 0; y < 12; ++y) {
            for (uint32_t x = 0; x < 20; ++x) {
                grid.setBlocked(x, y, 0);
            }
        }
        for (uint32_t z = 1; z < 6; ++z) {
            grid.setBlocked(5, 5, z);
            grid.setBlocked(6, 5, z);
        }
        for (uint32_t z = 1; z <= 3; ++z) {
            for (uint32_t y = 7; y <= 9; ++y) {
                for (uint32_t x = 13; x <= 15; ++x) {
                    if (x == 14 && y == 8 && z == 2) {
                        continue;
                    }
                    grid.setBlocked(x, y, z);
                }
            }
        }
        return grid;
    }

    void testVoxlBuildFromSyntheticGrid() {
        const VoxelSpace::Grid grid = syntheticVoxelGrid();
        const VoxelSpace::Data data = VoxelSpace::build(grid);
        VoxelSpace::validate(data);
        const VoxelSpace::Summary summary = VoxelSpace::summarize(data);
        check(summary.rootSize == 32, "a 20 x 12 x 6 voxel space should have a root of 32 voxels");
        check(
            summary.freeVoxels == grid.cells.size() - grid.blockedCount(), "the leaves should cover every free voxel");
        check(VoxelSpace::gridFromData(data, grid.size).cells == grid.cells,
            "the blocked voxels should be those that no leaf covers");
        check(data.nodes[0] == 1, "the root's children should follow it");

        const std::vector<std::vector<uint32_t>> neighbours = voxlNeighbourLeaves(data);
        size_t links = 0;
        for (size_t i = 0; i < neighbours.size(); ++i) {
            for (const uint32_t other : neighbours[i]) {
                check(voxlLeavesTouch(data.leaves[i], data.leaves[other]), "VOXL neighbours should share a face");
                check(std::ranges::count(neighbours[other], static_cast<uint32_t>(i)) == 1,
                    "VOXL neighbours should list each other once");
                ++links;
            }
        }
        check(links == data.neighbourCount && data.neighbourClearance.size() == links,
            "every neighbour should have a clearance");
        std::vector<VoxelSpace::Leaf> byList = data.leaves;
        std::ranges::sort(byList, {},
            [](const VoxelSpace::Leaf& leaf) { return std::pair(leaf.firstNeighbour, leaf.neighbourCount); });
        uint32_t listEnd = 0;
        for (const VoxelSpace::Leaf& leaf : byList) {
            check(leaf.firstNeighbour == listEnd, "each leaf's neighbours should follow the last's");
            listEnd += leaf.neighbourCount;
        }

        // The air inside the closed box touches nothing else.
        const auto inside = std::ranges::find_if(
            data.leaves, [](const VoxelSpace::Leaf& leaf) { return leaf.x == 14 && leaf.y == 8 && leaf.z == 2; });
        check(inside != data.leaves.end() && inside->size() == 1 && inside->neighbourCount == 0,
            "the air inside a closed box should be a leaf with no neighbours");
        check(inside->clearanceVoxels == 1, "air with blocked voxels beside it should have a clearance of one voxel");
        for (const VoxelSpace::Leaf& leaf : data.leaves) {
            check(leaf.clearanceVoxels >= 1 && leaf.clearanceDir != VoxelSpace::noDirection,
                "every leaf should have a clearance and a direction");
            if (leaf.z == 1 && leaf.size() == 1 && !(leaf.x >= 11 && leaf.x <= 17 && leaf.y >= 5 && leaf.y <= 11) &&
                !(leaf.x >= 3 && leaf.x <= 8 && leaf.y >= 3 && leaf.y <= 7)) {
                check(glm::dot(VoxelSpace::decodeDirection(leaf.clearanceDir), glm::vec3(0, 0, 1)) > 0.9f,
                    "air just above the floor should point up, away from it");
            }
        }

        const std::vector<uint8_t> bytes = VoxelSpace::write(data);
        check(VoxelSpace::read(bytes) == data, "a VOXL should read back as it was written");
        check(VoxelSpace::write(VoxelSpace::read(bytes)) == bytes, "a VOXL should write back byte for byte");
    }

    void testVoxlGridComparison() {
        VoxelSpace::Grid first(glm::uvec3(2, 2, 1));
        VoxelSpace::Grid second(glm::uvec3(2, 2, 1));
        first.setBlocked(0, 0, 0);
        second.setBlocked(0, 0, 0);
        second.setBlocked(1, 0, 0);
        const VoxelSpace::GridComparison comparison = VoxelSpace::compare(first, second);
        check(comparison.voxels == 4 && comparison.freeInBoth == 2 && comparison.freeOnlyInFirst == 1 &&
                comparison.freeOnlyInSecond == 0,
            "the comparison should count the voxels free in each grid");
        checkNear(static_cast<float>(comparison.agreement()), 0.75f);
        checkNear(static_cast<float>(comparison.freeOverlap()), 2.0f / 3.0f);
        bool rejected = false;
        try {
            static_cast<void>(VoxelSpace::compare(first, VoxelSpace::Grid(glm::uvec3(1, 1, 1))));
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "grids of different sizes should not be compared");
    }

    void testVoxlEmptyAndFullGrids() {
        const VoxelSpace::Grid open(glm::uvec3(8, 8, 8));
        const VoxelSpace::Data openData = VoxelSpace::build(open);
        check(openData.nodes.size() == 1 && openData.leaves.size() == 1 && openData.leaves[0].cellSizePow2 == 3,
            "a cube of free air should be one leaf");
        check(openData.leaves[0].clearanceVoxels == 255, "air with nothing blocked should have the most clearance");
        VoxelSpace::validate(openData);
        VoxelSpace::Grid full(glm::uvec3(3, 3, 3));
        std::ranges::fill(full.cells, uint8_t{1});
        const VoxelSpace::Data fullData = VoxelSpace::build(full);
        check(fullData.nodes == std::vector<uint32_t>{VoxelSpace::blockedFlag} && fullData.leaves.empty(),
            "a voxel space with no free air should be one blocked node");
        check(VoxelSpace::read(VoxelSpace::write(fullData)) == fullData, "an empty VOXL should round trip");
        bool rejected = false;
        try {
            static_cast<void>(VoxelSpace::read(std::vector<uint8_t>{'B', 'I', 'N', '1'}));
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "a truncated VOXL should be rejected");
    }

    void testVoxlVoxelize() {
        VoxelSpace::Grid grid(glm::uvec3(10, 10, 10));
        // A floor through the middle of the third layer of voxels, and a wall across x = 7.2.
        const std::vector<std::array<glm::vec3, 3>> triangles = {
            {glm::vec3(-5, -5, 2.5f), glm::vec3(15, -5, 2.5f), glm::vec3(15, 15, 2.5f)},
            {glm::vec3(-5, -5, 2.5f), glm::vec3(15, 15, 2.5f), glm::vec3(-5, 15, 2.5f)},
            {glm::vec3(7.2f, 0.5f, 3.5f), glm::vec3(7.2f, 9.5f, 3.5f), glm::vec3(7.2f, 0.5f, 9.5f)},
        };
        VoxelSpace::voxelize(grid, triangles);
        check(grid.blocked(0, 0, 2) && grid.blocked(9, 9, 2) && !grid.blocked(4, 4, 1) && !grid.blocked(4, 4, 3),
            "a floor should block one layer of voxels");
        check(grid.blocked(7, 1, 4) && !grid.blocked(6, 1, 4) && !grid.blocked(8, 1, 4),
            "a wall should block the voxels it passes through");
        check(!grid.blocked(7, 8, 8), "a triangle should not block voxels outside it");
    }

    void testVoxlDirectionsAndPlacement() {
        check(VoxelSpace::encodeDirection(glm::vec3(0, 0, 1)) == 0x8080, "up should encode to the octahedron's centre");
        check(VoxelSpace::encodeDirection(glm::vec3(0, 1, 0)) == 0xff80, "+y should encode as in the game's VOXL");
        check(VoxelSpace::encodeDirection(glm::vec3(1, 0, 0)) == 0x80ff, "+x should encode as in the game's VOXL");
        check(VoxelSpace::encodeDirection(glm::vec3(0, -1, 0)) == 0x0080, "-y should encode as in the game's VOXL");
        check(
            VoxelSpace::encodeDirection(glm::vec3(0)) == VoxelSpace::noDirection, "no direction should encode as none");
        for (const glm::vec3& direction : {glm::vec3(1, 2, 3), glm::vec3(-1, 0.5f, -2), glm::vec3(0, 0, -1)}) {
            check(glm::dot(VoxelSpace::decodeDirection(VoxelSpace::encodeDirection(direction)),
                      glm::normalize(direction)) > 0.99f,
                "a direction should decode to about what was encoded");
        }

        // The size of the game's opulent voxel space: a 75 x 57.5 x 15 m box of 0.5 m voxels.
        VoxelSpace::Placement placement;
        placement.objectToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(-3.5f, -6.0f, 5.8f));
        placement.globalSize = glm::vec3(75.0f, 57.5f, 15.0f);
        check(placement.gridSize() == glm::uvec3(150, 115, 30), "the box should be 150 x 115 x 30 voxels");
        const glm::vec3 corner = glm::vec3(placement.voxelToWorld() * glm::vec4(0, 0, 0, 1));
        const glm::vec3 farCorner = glm::vec3(placement.voxelToWorld() * glm::vec4(150, 115, 30, 1));
        check(glm::length(corner - glm::vec3(-41.0f, -34.75f, -1.7f)) < 1e-3f &&
                glm::length(farCorner - glm::vec3(34.0f, 22.75f, 13.3f)) < 1e-3f,
            "voxel coordinates should start at the box's lowest corner");
        const std::vector<std::array<glm::vec3, 3>> triangles = {
            {corner, corner + glm::vec3(1, 0, 0), corner + glm::vec3(0, 1, 0)},
            {glm::vec3(500), glm::vec3(501), glm::vec3(502, 500, 500)}};
        const std::vector<std::array<glm::vec3, 3>> inside = VoxelSpace::trianglesInVoxels(triangles, placement);
        check(inside.size() == 1 && glm::length(inside[0][1] - glm::vec3(2, 0, 0)) < 1e-3f,
            "triangles should move into voxel coordinates, without those far from the box");
    }

    void testVoxlPath() {
        const std::string path =
            VoxelSpace::voxlPath("assembly:/_pro/scenes/missions/opulent/scene_greentini.entity", "Underground");
        check(path == "[assembly:/_pro/scenes/missions/opulent/scene_greentini_underground.voxelspace].pc_voxl",
            "a voxel space's VOXL should be named after the scene and the entity");
        check(ScatterData::pathHash(path) == "00C30495ACD7992A", "it should be the hash of greentini's official VOXL");
        check(VoxelSpace::voxlPath("[assembly:/_pro/scenes/missions/opulent/scene_greentini.entity].pc_entitytype",
                  "Underground") == path,
            "a bracketed scene path should give the same");
        check(VoxelSpace::voxlPath("assembly:/_pro/scenes/missions/opulent/scene_greentini.entity", "").empty(),
            "an entity with no name should have no path");
        check(
            VoxelSpace::voxlPath("assembly:/_pro/scenes/missions/opulent/scene_greentini.brick", "Underground").empty(),
            "a scene that is not an .entity should have no path");
        const std::string meta = VoxelSpace::metaJson(path, "00C30495ACD7992A", 100);
        check(meta.find(R"("hash_value":"00C30495ACD7992A")") != std::string::npos &&
                meta.find(R"("hash_path":")" + path + "\"") != std::string::npos &&
                meta.find(R"("hash_resource_type":"VOXL")") != std::string::npos &&
                meta.find(R"("hash_size":2147483748)") != std::string::npos &&
                meta.find(R"("hash_reference_data":[])") != std::string::npos,
            "the meta should name the VOXL with no references");
        check(VoxelSpace::metadataJson(path) == R"({"id":")" + path + R"(","type":"VOXL","references":[]})",
            "the metadata should name the VOXL with no references");
    }

    void testVoxelSpacesLoadAndSave() {
        Scene& scene = Scene::getInstance();
        const std::vector<Json::VoxelSpace> original = scene.voxelSpaces;
        const auto load = [&scene](const std::string& field) {
            const std::string json =
                R"({"gates":[],"rooms":[],"aiAreaWorld":[],"aiArea":[],"volumeBoxes":[],"volumeSpheres":[])" + field +
                "}";
            const simdjson::padded_string input(json);
            simdjson::ondemand::parser parser;
            auto document = parser.iterate(input);
            const size_t errorsBefore = scene.getLoadErrors().size();
            scene.loadRoomsAndVolumes([] {}, document);
            return scene.getLoadErrors().size() - errorsBefore;
        };
        const std::string drones =
            R"({"id":"3e1d1b3a8c2f0011","name":"VoxelSpace","tblu":"00ABCDEF",)"
            R"("transform":{"x":{"x":1,"y":0,"z":0},"y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},)"
            R"("t":{"x":-3.5,"y":-6,"z":5.8}},"globalSize":{"x":75,"y":57.5,"z":15},)"
            R"("voxelData":"00C30495ACD7992A","voxelSize":0.5,"svoCellSize":{"x":4,"y":2}})";
        check(load(R"(,"voxelSpaces":[)" + drones + "]") == 0 && scene.voxelSpaces.size() == 1,
            "a scene with voxel spaces should load without errors");
        const Json::VoxelSpace& voxelSpace = scene.voxelSpaces[0];
        check(voxelSpace.name == "VoxelSpace" && voxelSpace.voxelData == "00C30495ACD7992A" &&
                voxelSpace.globalSize.y == 57.5f && voxelSpace.transform.t.z == 5.8f && voxelSpace.voxelSize == 0.5f &&
                voxelSpace.svoCellSizeX == 4.0f && voxelSpace.svoCellSizeY == 2.0f,
            "a voxel space's box, VOXL and bake options should be read");
        check(Voxl::findVoxelSpace(scene.voxelSpaces, "00c30495acd7992a", {}) == &scene.voxelSpaces[0] &&
                Voxl::placementOf(voxelSpace).gridSize() == glm::uvec3(150, 115, 30),
            "a VOXL should be placed in the voxel space that uses it");
        std::ostringstream written;
        voxelSpace.writeJson(written);
        check(load(R"(,"voxelSpaces":[)" + written.str() + "]") == 0 && scene.voxelSpaces.size() == 1 &&
                scene.voxelSpaces[0].id == "3e1d1b3a8c2f0011" && scene.voxelSpaces[0].globalSize.x == 75.0f &&
                scene.voxelSpaces[0].voxelSize == 0.5f && scene.voxelSpaces[0].svoCellSizeY == 2.0f,
            "a voxel space should round trip through the scene file");
        check(load(R"(,"voxelSpaces":[{"id":"01","name":"Old","transform":{"x":{"x":1,"y":0,"z":0},)"
                   R"("y":{"x":0,"y":1,"z":0},"z":{"x":0,"y":0,"z":1},"t":{"x":0,"y":0,"z":0}},)"
                   R"("globalSize":{"x":4,"y":4,"z":4},"voxelData":""}])") == 0 &&
                !scene.voxelSpaces[0].voxelSize && Voxl::placementOf(scene.voxelSpaces[0]).voxelSize == 0.5f,
            "a voxel space without bake options should use 0.5 m voxels");
        check(load("") == 0 && scene.voxelSpaces.empty(), "a scene without voxel spaces should still load");
        scene.voxelSpaces = original;
    }

    // The game's only VOXL, opulent's scene_greentini_underground.voxelspace.
    const std::filesystem::path gameVoxl = "tests/resources/00C30495ACD7992A.VOXL";

    void testVoxlGameFileRoundTrip() {
        std::ifstream stream(gameVoxl, std::ios::binary);
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        const VoxelSpace::Data data = VoxelSpace::read(bytes);
        VoxelSpace::validate(data);
        const VoxelSpace::Summary summary = VoxelSpace::summarize(data);
        check(summary.nodes == 155537 && summary.leaves == 68786, "the game's VOXL should have its nodes and leaves");
        check(summary.rootSize == 256 && summary.extent == glm::uvec3(150, 115, 30),
            "the game's VOXL should span its 150 x 115 x 30 voxel box");
        check(VoxelSpace::write(data) == bytes, "the game's VOXL should write back byte for byte");
        const std::vector<std::vector<uint32_t>> neighbours = voxlNeighbourLeaves(data);
        for (size_t i = 0; i < data.leaves.size(); ++i) {
            for (const uint32_t other : neighbours[i]) {
                check(voxlLeavesTouch(data.leaves[i], data.leaves[other]), "the game's VOXL neighbours share a face");
            }
        }
    }

    void testVoxlBuildMatchesGameOctree() {
        const VoxelSpace::Data game = VoxelSpace::readFile(gameVoxl);
        const VoxelSpace::Data built = VoxelSpace::build(VoxelSpace::gridFromData(game, glm::uvec3(150, 115, 30)));
        // The game's grid runs past the top of the box, so it split two cubes there for air outside the box that the
        // VOXL doesn't keep, giving them eight blocked children each. The leaves and neighbours are the same.
        size_t allBlockedSplits = 0;
        for (const uint32_t node : game.nodes) {
            if ((node & (VoxelSpace::leafFlag | VoxelSpace::blockedFlag)) == 0 &&
                std::all_of(game.nodes.begin() + node, game.nodes.begin() + node + 8,
                    [](const uint32_t child) { return (child & VoxelSpace::blockedFlag) != 0; })) {
                ++allBlockedSplits;
            }
        }
        check(allBlockedSplits == 2 && built.nodes.size() + 8 * allBlockedSplits == game.nodes.size(),
            "a VOXL built from the game's voxels should have the game's octree but for cubes with no air in the box");
        check(built.leaves.size() == game.leaves.size() && built.neighbourBitWidth == game.neighbourBitWidth &&
                built.neighbourCount == game.neighbourCount,
            "a VOXL built from the game's voxels should have the game's leaves and neighbours");
        check(voxlNeighbourLeaves(built) == voxlNeighbourLeaves(game),
            "a VOXL built from the game's voxels should list the game's neighbours in the game's order");
        size_t sameClearance = 0;
        for (size_t i = 0; i < game.leaves.size(); ++i) {
            const VoxelSpace::Leaf& a = built.leaves[i];
            const VoxelSpace::Leaf& b = game.leaves[i];
            check(a.x == b.x && a.y == b.y && a.z == b.z && a.cellSizePow2 == b.cellSizePow2 &&
                    a.neighbourCount == b.neighbourCount && a.firstNeighbour == b.firstNeighbour,
                "a built leaf should match the game's");
            sameClearance += a.clearanceVoxels == b.clearanceVoxels ? 1 : 0;
        }
        std::cout << "  built clearances matching the game's: " << sameClearance << " of " << game.leaves.size()
                  << std::endl;
        check(sameClearance * 10 >= game.leaves.size() * 8, "most built clearances should match the game's");
    }

    void run(const std::string_view name, const auto& test) {
        test();
        std::cout << "[pass] " << name << std::endl;
    }

    // Game files are not part of this repository: tests that compare against one run where it has been provided.
    void runWithGameFile(const std::string_view name, const std::filesystem::path& gameFile, const auto& test) {
        if (!std::filesystem::exists(gameFile)) {
            std::cout << "[skip] " << name << " (needs " << gameFile.generic_string() << ")" << std::endl;
            return;
        }
        run(name, test);
    }

    void testCampaignPictures() {
        // The views are told apart by where the camera is.
        const auto viewAt = [](const float x) { return CampaignPictures::View{{x, 0.0f, 0.0f}, {}, {}}; };
        CampaignPictures::Views views;
        views.scenery = {viewAt(0.0f), viewAt(1.0f), viewAt(2.0f)};
        views.entrance = viewAt(1.0f);
        views.targets = {viewAt(1.0f), viewAt(3.0f)};
        const CampaignPictures::TakeScreenshot takeScreenshot = [](const CampaignPictures::View& view) {
            if (view.eye.x > 2.5f) {
                throw std::runtime_error("the target is gone");
            }
            CampaignPictures::Screenshot screenshot{320, 180, {}};
            for (int y = 0; y < screenshot.height; ++y) {
                for (int x = 0; x < screenshot.width; ++x) {
                    // The first is dark, the second full of things and the third a bare wall.
                    const int light = view.eye.x < 0.5f ? 9 : view.eye.x > 1.5f ? 128 : (x / 8 + y / 8) % 2 * 200 + 20;
                    screenshot.pixels.insert(screenshot.pixels.end(), 3, static_cast<uint8_t>(light));
                }
            }
            return screenshot;
        };
        GlacierCampaign::Campaign campaign;
        campaign.targets.resize(2);
        const std::filesystem::path folder = std::filesystem::temp_directory_path() / "navkit-campaign-pictures-test";
        std::filesystem::remove_all(folder);
        const std::set<std::string> taken = CampaignPictures::take(campaign, views, folder, takeScreenshot);
        check(taken.size() == GlacierCampaign::pictures(2).size() - 1 &&
                !taken.contains(GlacierCampaign::targetPicture(1)),
            "each picture should be taken but that of the target who is gone");
        for (const GlacierCampaign::Picture& picture : GlacierCampaign::pictures(2)) {
            const std::filesystem::path file = folder / (picture.name + ".jpg");
            check(
                std::filesystem::exists(file) == taken.contains(picture.name), "the pictures that it names are there");
            if (!taken.contains(picture.name)) {
                continue;
            }
            std::ifstream in(file, std::ios::binary);
            const std::string jpeg((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const size_t frame = jpeg.find("\xFF\xC0");
            check(frame != std::string::npos, "a picture should be a JPEG");
            const auto sizeAt = [&](const size_t at) {
                return static_cast<uint8_t>(jpeg[frame + at]) * 256 + static_cast<uint8_t>(jpeg[frame + at + 1]);
            };
            check(sizeAt(5) == picture.height && sizeAt(7) == picture.width, "a picture should have the game's size");
        }
        const std::vector<GlacierCampaign::Picture> pictures = GlacierCampaign::pictures(0);
        check(std::filesystem::file_size(folder / (pictures[0].name + ".jpg")) >
                2 * std::filesystem::file_size(folder / (pictures[1].name + ".jpg")),
            "the view with the most to see should be the first picture");
        bool failed = false;
        try {
            views = {{viewAt(3.0f)}, viewAt(3.0f), {}};
            (void)CampaignPictures::take({}, views, folder, takeScreenshot);
        } catch (const std::runtime_error& error) {
            failed = std::string(error.what()) == "the target is gone";
        }
        check(failed, "it should say why there are no pictures");
        std::filesystem::remove_all(folder);
    }

    void testAbsolutionMissionMerge() {
        check(!AbsolutionMission::readStatus(R"({"type":"hitmanEntity"})"), "another message is no mission status");
        const auto status = AbsolutionMission::readStatus(
            R"({"msgId":3,"type":"missionParts","scene":"assembly:/a.entity","currentPart":1,"started":true,"parts":[)"
            R"({"part":0,"name":"Gates","sections":["a","b"],"seedPoints":[{"id":"1","name":"Jump"}]},)"
            R"({"part":1,"name":"House","sections":["b","c"],"seedPoints":[{"id":"2","name":"Hall"}]},)"
            R"({"part":2,"name":"Again","sections":["c","b"],"seedPoints":[{"id":"3","name":"Hall"}]},)"
            R"({"part":3,"name":"End","sections":["b","c","d"],"seedPoints":[]}]})");
        check(status && status->scene == "assembly:/a.entity" && status->currentPart == 1 && status->started &&
                status->parts.size() == 4 &&
                status->parts[0].seedPoints == std::vector<std::string>{R"({"id":"1","name":"Jump"})"},
            "the mission status should be read");
        const std::vector<AbsolutionMission::Part> parts = AbsolutionMission::partsToExtract(status->parts);
        check(parts.size() == 2 && parts[0].name == "Gates" && parts[1].name == "House",
            "a part with nothing that another lacks, or that can't start, should be left out");
        std::vector<AbsolutionMission::Part> nowhere = status->parts;
        for (AbsolutionMission::Part& part : nowhere) {
            part.seedPoints.clear();
        }
        check(AbsolutionMission::partsToExtract(nowhere).size() == 2,
            "a mission that says nowhere where 47 can stand should have its parts");

        const auto mesh = [](const std::string& prim, const int treeIndex, const std::string& x,
                              const std::string& flags = "") {
            return R"({"alocHash":"","primHash":")" + prim + R"(","roomName":"","roomFolderName":"","isWater":false,)" +
                "\"treeIndex\":" + std::to_string(treeIndex) + "," + flags +
                R"("entity":{"id":"1","name":"m","position":{"x":)" + x +
                R"(,"y":0,"z":0},"rotation":{"x":0,"y":0,"z":0,"w":1},"scale":{"type":"SVector3","data":)"
                R"({"x":1,"y":1,"z":1}}}})";
        };
        const std::string light = R"({"id":"L","name":"l","properties":{"m_bVisible":{"type":"bool","data":)";
        const auto scene = [&](const std::string& meshes, const std::string& lights) {
            return R"({"version":1,"game":"HMA","meshes":[)" + meshes + R"(],"pfSeedPoints":[],"lights":[)" + lights +
                "]}";
        };
        const AbsolutionMission::Merged merged = AbsolutionMission::mergeScenes(
            {scene(mesh("A", 1, "0", R"("hasCollision":false,)") + "," + mesh("B", 2, "5") + "," + mesh("B", 3, "6"),
                 light + "false}}}," + light + "true}}}"),
                // A has gone elsewhere, B's third is new but where another is, and C is new.
                scene(mesh("A", 1, "9") + "," + mesh("B", 2, "5") + "," + mesh("B", 4, "6.001") + "," +
                        mesh("C", 5, "5", R"("visible":false,)"),
                    light + "true}}}," + light + "true}}}")},
            {R"({"id":"J","name":"Jump","position":{"x":1,"y":2,"z":3},"rotation":{"x":0,"y":0,"z":0,"w":1}})"});
        check(merged.meshes == 4 && merged.duplicates == 3, "a mesh of two parts should be in the mission once");

        simdjson::ondemand::parser parser;
        const simdjson::padded_string json(merged.json);
        simdjson::ondemand::document document = parser.iterate(json);
        const Json::Meshes meshes(document["meshes"].get_array().value());
        check(meshes.meshes.size() == 4 && meshes.meshes[0].primHash == "A" && meshes.meshes[3].primHash == "C" &&
                meshes.meshes[0].entity.position.x == 0.0f,
            "each mesh should be where the first part has it");
        check(meshes.meshes[0].hasCollision && !meshes.meshes[3].isVisible && meshes.meshes[1].isVisible,
            "a mesh should collide when it does in one of the parts");
        check(Json::PfSeedPoints(document["pfSeedPoints"].get_array().value()).entities.size() == 1,
            "the jump points should be seed points");
        const Json::Lights lights(document["lights"].get_array().value());
        check(lights.lights.size() == 2 && lights.lights[0].visible,
            "a light should be on when it is in one of the parts");

        bool threw = false;
        try {
            (void)AbsolutionMission::mergeScenes({R"({"meshes":[)"}, {});
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "half a scene should not be merged");
    }
} // namespace

void runDomainTests() {
    const std::filesystem::path vanillaGfxf = "tests/resources/polarbear005 00B7DDECA456B2EE official.gfxf";
    const std::filesystem::path crmdFixture = "tests/resources/yacht.crmd";
    run("Math vector and plane operations", testMathFunctions);
    run("Recent files and the File menu's submenus", testRecentFiles);
    run("Math ray/AABB intersections", testMathRayAabbIntersection);
    run("Pathfinding segment, neighbor, and intersection helpers", testPathfindingHelpers);
    run("JSON entity serialization and parsing", testJsonSerializationAndParsing);
    run("JSON scene-record round trips", testJsonSceneRecordRoundTrips);
    run("JSON mesh water flag", testJsonMeshWaterFlag);
    run("Glacier brick rotations and names", testGlacierBrickRotations);
    run("Glacier brick of a scene", testGlacierBrickBuild);
    run("Glacier brick of a First Light scene", testGlacierBrickFirstLight);
    run("Glacier brick of converted PRIMs", testGlacierBrickConvertedPrims);
    run("Glacier brick of a terrain's ground", testGlacierBrickGround);
    run("Glacier brick rooms, gates and lights", testGlacierBrickRoomsAndLights);
    run("Glacier brick room volumes", testGlacierBrickRoomVolumes);
    run("Absolution crowds", testAbsolutionCrowds);
    run("Glacier textures", testGlacierTextures);
    run("Glacier materials", testGlacierMaterials);
    run("Meshes without collision", testMeshesWithoutCollision);
    run("Meshes without a PRIM", testMeshesWithoutPrim);
    run("Scene lights", testSceneLights);
    run("Shadow views", testShadowViews);
    run("Absolution scene meshes without collision or not drawn", testAbsolutionSceneMeshes);
    run("Scene terrains", testSceneTerrains);
    run("JSON material-record round trips", testJsonMaterialRecords);
    run("Pathfinding box aggregation and fallback", testPathfindingBoxAggregation);
    run("Rooms and volumes load without map space configs", testRoomsAndVolumesLoadWithoutMapSpaceConfigs);
    run("UI controls load and save", testUiControlsLoadAndSave);
    run("Scatters load and save", testScattersLoadAndSave);
    run("Scatter data round trip", testScatterDataRoundTrip);
    run("Scatter placement", testScatterPlacement);
    run("SCDA options", testScdaOptions);
    run("Converting the game's scatter containers", testConvertGameScatters);
    run("VOXL build from a synthetic grid", testVoxlBuildFromSyntheticGrid);
    run("VOXL grid comparison", testVoxlGridComparison);
    run("VOXL empty and full grids", testVoxlEmptyAndFullGrids);
    run("VOXL voxelization", testVoxlVoxelize);
    run("VOXL directions and placement", testVoxlDirectionsAndPlacement);
    run("VOXL path and meta of a voxel space", testVoxlPath);
    run("Voxel spaces load and save", testVoxelSpacesLoadAndSave);
    runWithGameFile("VOXL game file round trip", gameVoxl, testVoxlGameFileRoundTrip);
    runWithGameFile("VOXL build matches the game's octree", gameVoxl, testVoxlBuildMatchesGameOctree);
    run("Planner-excluded bridge box parsing", testPlannerExcludedBridgeBoxParsing);
    run("Planner-excluded area usage", testPlannerExcludedAreaUsage);
    run("Unpartitioned bridge area region assignment", testUnpartitionedAreaRegionAssignment);
    run("Stairs area marking", testStairsAreaMarking);
    run("Water surfaces keep dry floors above them", testWaterSurfacesKeepDryFloorsAboveThem);
    run("Coplanar area merging", testCoplanarAreaMerging);
    run("Bridge join across a gap", testBridgeJoinAcrossGap);
    run("Bridge join finds edges longer than the box", testBridgeJoinFindsEdgesLongerThanTheBox);
    run("Bridge join ignores edges touching the box side", testBridgeJoinIgnoresEdgesTouchingTheBoxSide);
    run("NavKitSDKMod welcome version", testNavKitSDKModWelcomeVersion);
    run("NavKitSDKMod welcome game", testNavKitSDKModWelcomeGame);
    run("Scene game", testSceneGame);
    run("Resolve Blender executable", testResolveBlenderExecutable);
    run("Update version comparison", testUpdateVersionComparison);
    run("Scene mesh lookup", testSceneMeshLookup);
    run("Grid bounds from AIRG", testGridBoundsFromAirg);
    run("Reasoning grid AIRG persistence", testReasoningGridAirgRoundTrip);
    run("Reasoning grid rejects invalid AIRG", testReasoningGridRejectsInvalidAirg);
    run("Absolution AIRG reading and saving", testAbsolutionAirg);
    run("Absolution ALOC parsing", testAbsolutionCollisionParsing);
    run("Absolution pathfinder boxes", testAbsolutionPathfinderBoxes);
    run("Region masks in a built navmesh", testRegionMasksInNavMesh);
    run("Navmesh bounds of a mesh loaded after its scene", testNavMeshBoundsOfLaterMesh);
    runWithGameFile("CRMD binary fixture loading", crmdFixture, testCrmdFixtureLoading);
    runWithGameFile("CRMD save round trip", crmdFixture, testCrmdSaveRoundTrip);
    run("CRMD builder from a synthetic floor", testCrmdBuilderFromSyntheticFloor);
    run("CRMD builder reserves channels for skipped exits", testCrmdBuilderReservesChannelsForSkippedExits);
    run("CRMD builder ambient flow and teleport-in cells", testCrmdBuilderAmbientFlowAndTeleportIn);
    run("CRMD builder spline lanes span the flow width", testCrmdBuilderSplineLanesSpanFlowWidth);
    run("CRMD builder group seed points and exclusions", testCrmdBuilderGroupSeedPointsAndExclusions);
    runWithGameFile("GFXF load extracts GFX", vanillaGfxf, testGfxfLoadExtractsGfx);
    run("GFX load reads raw GFX", testGfxLoadReadsRawGfx);
    runWithGameFile("GFXF rejects invalid containers", vanillaGfxf, testGfxfRejectsInvalidContainers);
    run("GFX pack round trip", testGfxPackRoundTrip);
    run("GFXF save from stored GFX", testGfxfSaveFromStoredGfx);
    run("GFX save from stored GFX", testGfxSaveFromStoredGfx);
    run("Waypoint connectivity-map generation", testWaypointConnectivityMapGeneration);
    run("Waypoint layer generation", testWaypointLayerGeneration);
    run("AIRG visibility type mapping", testVisionDataTypes);
    run("Packed waypoint visibility lookup", testPackedWaypointVisibilityLookup);
    run("Scene JSON persistence", testSceneSaveSerializesCollections);
    run("Crowd JSON round trip", testJsonCrowdRoundTrip);
    run("Volume shape JSON round trip", testJsonVolumeShapeRoundTrip);
    run("Render mesh CPU properties", testMeshCpuProperties);
    run("Render model mesh batching", testModelMeshBatching);
    run("Recast adapter geometry loading and coordinate conversion", testRecastAdapterGeometrySurface);
    run("Waypoint connections respect walls and the path budget", testWaypointConnectionsRespectWalls);
    run("Navp binary fixture loading", testNavpBinaryLoading);
    run("NMSH parsing", testNmshParsing);
    run("NMSH loads as a Navmesh", testNmshLoadsAsNavp);
    run("NMSH save round trip", testNmshSaveRoundTrip);
    run("Navp saves as an NMSH", testNavMeshSavesAsNmsh);
    run("Absolution PRIM parsing", testAbsolutionPrimParsing);
    run("Absolution PRIM extraction to GLB", testAbsolutionPrimExtraction);
    run("Absolution materials and textures", testAbsolutionMaterialsAndTextures);
    run("Absolution PRIM extraction with textures", testAbsolutionPrimTextureExtraction);
    run("Navp triangle file for the map", testNavMeshTrianglesFile);
    if (const char* absolutionFolder = std::getenv("NAVKIT_ABSOLUTION_FOLDER")) {
        run("Absolution navmeshes load as Navps",
            [absolutionFolder] { testAbsolutionNavMeshes(std::filesystem::u8path(absolutionFolder)); });
        run("Absolution navmeshes save back unchanged",
            [absolutionFolder] { testAbsolutionNavMeshRoundTrip(std::filesystem::u8path(absolutionFolder)); });
        run("Absolution AIRGs load and save back unchanged",
            [absolutionFolder] { testAbsolutionAirgs(std::filesystem::u8path(absolutionFolder)); });
        run("Absolution region boxes and ALOCs match the navmeshes",
            [absolutionFolder] { testAbsolutionLevels(std::filesystem::u8path(absolutionFolder)); });
        run("Absolution PRIMs extract to GLBs",
            [absolutionFolder] { testAbsolutionPrimsExtractToGlbs(std::filesystem::u8path(absolutionFolder)); });
    } else {
        std::cout << "[skip] Absolution install tests (need NAVKIT_ABSOLUTION_FOLDER)" << std::endl;
    }
    if (const char* firstLightFolder = std::getenv("NAVKIT_FIRST_LIGHT_FOLDER")) {
        run("First Light collision meshes extract and navmeshes load and save",
            [firstLightFolder] { testFirstLightGameFiles(std::filesystem::u8path(firstLightFolder)); });
    } else {
        std::cout << "[skip] First Light install tests (need NAVKIT_FIRST_LIGHT_FOLDER)" << std::endl;
    }
    if (const char* alphaFolder = std::getenv("NAVKIT_HITMAN_ALPHA_FOLDER")) {
        run("Hitman (2016) Alpha navmeshes and reasoning grids extract and load",
            [alphaFolder] { testHitman2016AlphaGameFiles(std::filesystem::u8path(alphaFolder)); });
    } else {
        std::cout << "[skip] Hitman (2016) Alpha install tests (need NAVKIT_HITMAN_ALPHA_FOLDER)" << std::endl;
    }
    run("Marker handles arbitrary mesh names", testMarkerObjectNames);
    run("GLB objects are named by node", testGlbObjectsAreNamedByNode);
    run("Module defaults and extraction gating", testModuleDefaultsAndRpkgGating);
    run("Module state and capability predicates", testModuleStateAndCapabilities);
    run("Clear and New Project file menu options", testClearAndNewProjectOptions);
    run("Project JSON round trip", testProjectJsonRoundTrip);
    run("Project Voxl sources round trip", testProjectVoxlSourcesRoundTrip);
    run("Project saves and reopens Voxls", testProjectSavesAndReopensVoxls);
    run("Project settings apply and reset", testProjectSettingsApplyAndReset);
    run("Project settings only store changes", testProjectSettingsOnlyStoreChanges);
    run("Project rejects invalid Airg spacing", testProjectRejectsInvalidAirgSpacing);
    run("Edited rpkg sources become generated", testEditedRpkgSourcesBecomeGenerated);
    run("Scene clear resets loading", testSceneClearResetsLoading);
    run("Absolution mission parts merge into one scene", testAbsolutionMissionMerge);
    run("campaign pictures", testCampaignPictures);
    run("Rpkg display names", testRpkgDisplayNames);
    run("Project captures loaded sources", testProjectCapturesLoadedSources);
    run("Project save and open", testSaveAndOpenProject);
    run("Saving one file updates the project", testSavingOneFileUpdatesProject);
    runWithGameFile(
        "GFXF save matches vanilla GFXF apart from the array count", vanillaGfxf, testGfxfSaveMatchesVanillaGfxf);
    runWithGameFile("GFXF reads payloads with and without the array count", vanillaGfxf, testGfxfReadsBothCountLayouts);
}
