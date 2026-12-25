#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/util/FilteredListPicker.h"
#include "../../include/NavKit/module/ProcessFlow.h"
#include <numbers>
#include <fstream>
#include <functional>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <vector>
#include <glm/glm.hpp>
#include <cpptrace/from_current.hpp>

#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/model/Nmsh.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/InputHandler.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/PersistedSettings.h"
#include "../../include/NavKit/module/Renderer.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/WxApplication.h"
#include <wx/button.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/util/AbsolutionLevel.h"
#include "../../include/NavKit/util/AbsolutionResources.h"
#include "../../include/NavKit/util/BridgeJoiner.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/NavpDetour.h"
#include "../../include/NavWeakness/NavPower.h"
#include "../../include/NavWeakness/NavWeakness.h"
#include "../../include/NavKit/model/InputGeometry.h"
#include "../../include/NavKit/render/TextRenderer.h"

Navp::Navp() :
    navMesh(new NavPower::NavMesh()), selectedNavpAreaIndex(-1), selectedPfSeedPointIndex(-1),
    selectedExclusionBoxIndex(-1), showNavp(true), showKdTree(false), showNavpIndices(false),
    showPfExclusionBoxes(true), showPfBridgeBoxes(true), showPfSeedPoints(true), showRecastDebugInfo(false),
    doZRenderOffset(false), doNavpHitTest(false), doNavpExclusionBoxHitTest(false), doNavpPfSeedPointHitTest(false) {}

Navp::~Navp() = default;

wxDialog* Navp::hNavpDialog = nullptr;
wxDialog* Navp::hAbsolutionNavpDialog = nullptr;
std::vector<AbsolutionResources::LevelResource> Navp::absolutionNavMeshes;
std::string Navp::selectedRpkgNavp{};
std::map<std::string, std::string> Navp::navpHashIoiStringMap;
std::mutex Navp::navpHashIoiStringMapMutex;

GLuint Navp::navMeshTriVAO = 0;
GLuint Navp::navMeshTriVBO = 0;
GLuint Navp::navMeshLineVAO = 0;
GLuint Navp::navMeshLineVBO = 0;
GLuint Navp::hitTestVAO = 0;
GLuint Navp::hitTestVBO = 0;
int Navp::navMeshTriCount = 0;
int Navp::navMeshLineCount = 0;
int Navp::hitTestTriCount = 0;
bool Navp::navMeshDirty = true;
bool Navp::hitTestDirty = true;
int Navp::lastSelectedArea = -2;

struct NavVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec4 color;
};

void Navp::updateNavMeshBuffers(const NavPower::NavMesh* navMesh, int selectedIndex) {
    if (!navMesh) {
        return;
    }

    std::vector<NavVertex> triVertices;
    std::vector<NavVertex> lineVertices;

    for (int i = 0; i < getTotalAreaCount(navMesh); ++i) {
        const auto& [area, edges, regionMask] = getAreaByIndex(navMesh, i);
        bool selected = (i == selectedIndex);

        // Determine Area Color
        glm::vec4 areaColor;
        if (area->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS) {
            areaColor = selected ? glm::vec4(1.0, 1.0, 0.5, 1.0) : glm::vec4(0.5, 0.5, 0.0, 1.0);
        } else if (area->m_usageFlags == NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED) {
            areaColor = selected ? glm::vec4(1.0, 0.5, 1.0, 1.0) : glm::vec4(0.6, 0.0, 0.6, 1.0);
        } else if (regionMask != 0) {
            areaColor = selected ? glm::vec4(0.4, 0.7, 1.0, 1.0) : glm::vec4(0.0, 0.3, 0.7, 1.0);
        } else {
            areaColor = selected ? glm::vec4(0.0, 0.9, 0.0, 1.0) : glm::vec4(0.0, 0.5, 0.0, 1.0);
        }
        float zRenderOffset = getInstance().doZRenderOffset ? 0.5f : 0.0f;
        // Triangulate (Fan)
        if (edges.size() >= 3) {
            const auto& v0 = edges[0];
            glm::vec3 p0(v0->m_pos.X, v0->m_pos.Z + zRenderOffset, -v0->m_pos.Y);

            for (size_t j = 1; j < edges.size() - 1; ++j) {
                const auto& v1 = edges[j];
                const auto& v2 = edges[j + 1];

                glm::vec3 p1(v1->m_pos.X, v1->m_pos.Z + zRenderOffset, -v1->m_pos.Y);
                glm::vec3 p2(v2->m_pos.X, v2->m_pos.Z + zRenderOffset, -v2->m_pos.Y);

                triVertices.push_back({p0, glm::vec3(0, 1, 0), areaColor});
                triVertices.push_back({p1, glm::vec3(0, 1, 0), areaColor});
                triVertices.push_back({p2, glm::vec3(0, 1, 0), areaColor});
            }
        }

        // Lines
        for (size_t j = 0; j < edges.size(); ++j) {
            auto vStart = edges[j];
            auto vEnd = edges[(j + 1) % edges.size()];

            glm::vec3 pStart(vStart->m_pos.X, vStart->m_pos.Z + zRenderOffset + 0.01f, -vStart->m_pos.Y);
            glm::vec3 pEnd(vEnd->m_pos.X, vEnd->m_pos.Z + zRenderOffset + 0.01f, -vEnd->m_pos.Y);

            auto getEdgeColor = [&](const NavPower::Binary::Edge* v) {
                if (v->GetType() == NavPower::EdgeType::EDGE_PORTAL) {
                    return glm::vec4(1.0, 1.0, 1.0, 1.0);
                }
                return selected ? glm::vec4(0.0, 1.0, 1.0, 1.0) : glm::vec4(0.0, 1.0, 0.0, 1.0);
            };

            lineVertices.push_back({pStart, glm::vec3(0, 1, 0), getEdgeColor(vStart)});
            lineVertices.push_back({pEnd, glm::vec3(0, 1, 0), getEdgeColor(vEnd)});
        }

        // Portal Loops (Circles)
        for (auto vertex : edges) {
            if (vertex->GetType() == NavPower::EdgeType::EDGE_PORTAL) {
                const float r = 0.05f;
                glm::vec4 circleColor(1.0, 1.0, 1.0, 1.0);

                for (int k = 0; k < 8; ++k) {
                    float a1 = static_cast<float>(k) / 8.0f * std::numbers::pi * 2;
                    float a2 = static_cast<float>(k + 1) / 8.0f * std::numbers::pi * 2;

                    glm::vec3 glP1(vertex->m_pos.X + cosf(a1) * r, vertex->m_pos.Z + zRenderOffset,
                        -(vertex->m_pos.Y + sinf(a1) * r));
                    glm::vec3 glP2(vertex->m_pos.X + cosf(a2) * r, vertex->m_pos.Z + zRenderOffset,
                        -(vertex->m_pos.Y + sinf(a2) * r));

                    lineVertices.push_back({glP1, glm::vec3(0, 1, 0), circleColor});
                    lineVertices.push_back({glP2, glm::vec3(0, 1, 0), circleColor});
                }
            }
        }
    }

    // Upload Triangles
    if (navMeshTriVAO == 0) {
        glGenVertexArrays(1, &navMeshTriVAO);
    }
    if (navMeshTriVBO == 0) {
        glGenBuffers(1, &navMeshTriVBO);
    }

    glBindVertexArray(navMeshTriVAO);
    glBindBuffer(GL_ARRAY_BUFFER, navMeshTriVBO);
    glBufferData(GL_ARRAY_BUFFER, triVertices.size() * sizeof(NavVertex), triVertices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0); // Pos
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, pos));
    glEnableVertexAttribArray(1); // Normal
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, normal));
    glEnableVertexAttribArray(2); // Color
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, color));

    navMeshTriCount = triVertices.size();

    // Upload Lines
    if (navMeshLineVAO == 0) {
        glGenVertexArrays(1, &navMeshLineVAO);
    }
    if (navMeshLineVBO == 0) {
        glGenBuffers(1, &navMeshLineVBO);
    }

    glBindVertexArray(navMeshLineVAO);
    glBindBuffer(GL_ARRAY_BUFFER, navMeshLineVBO);
    glBufferData(GL_ARRAY_BUFFER, lineVertices.size() * sizeof(NavVertex), lineVertices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, color));

    navMeshLineCount = lineVertices.size();

    glBindVertexArray(0);
}

int Navp::getTotalAreaCount(const NavPower::NavMesh* navMesh) {
    int areaCount = 0;
    for (const auto& section : navMesh->m_aSections) {
        for (const auto& navGraph : section.m_aNavGraphs) {
            areaCount += navGraph.m_areas.size();
        }
    }
    return areaCount;
}

NavPower::Area& Navp::getAreaByIndex(const NavPower::NavMesh* navMesh, const int index) {
    int curAreaIndex = 0;
    for (auto& section : const_cast<NavPower::NavMesh*>(navMesh)->m_aSections) {
        for (auto& navGraph : section.m_aNavGraphs) {
            if (index < curAreaIndex + static_cast<int>(navGraph.m_areas.size())) {
                return navGraph.m_areas[index - curAreaIndex];
            }
            curAreaIndex += navGraph.m_areas.size();
        }
    }
    throw std::runtime_error("Area index out of bounds");
}

void Navp::updateHitTestBuffers(const NavPower::NavMesh* navMesh) {
    if (!navMesh) {
        return;
    }
    std::vector<NavVertex> vertices;

    for (int i = 0; i < getTotalAreaCount(navMesh); ++i) {
        const auto& edges = getAreaByIndex(navMesh, i).m_edges;

        const float r = static_cast<float>(NAVMESH_AREA) / 255.0f;
        const float g = static_cast<float>(i >> 8 & 0xFF) / 255.0f;
        const float b = static_cast<float>(i & 0xFF) / 255.0f;
        const glm::vec4 color(r, g, b, 1.0f);

        if (edges.size() >= 3) {
            float zRenderOffset = getInstance().doZRenderOffset ? 0.5f : 0.0f;
            const auto& v0 = edges[0];
            const glm::vec3 p0(v0->m_pos.X, v0->m_pos.Z + zRenderOffset, -v0->m_pos.Y);

            for (size_t j = 1; j < edges.size() - 1; ++j) {
                const auto& v1 = edges[j];
                const auto& v2 = edges[j + 1];
                const glm::vec3 p1(v1->m_pos.X, v1->m_pos.Z + zRenderOffset, -v1->m_pos.Y);
                const glm::vec3 p2(v2->m_pos.X, v2->m_pos.Z + zRenderOffset, -v2->m_pos.Y);

                vertices.push_back({p0, glm::vec3(0, 1, 0), color});
                vertices.push_back({p1, glm::vec3(0, 1, 0), color});
                vertices.push_back({p2, glm::vec3(0, 1, 0), color});
            }
        }
    }

    if (hitTestVAO == 0) {
        glGenVertexArrays(1, &hitTestVAO);
    }
    if (hitTestVBO == 0) {
        glGenBuffers(1, &hitTestVBO);
    }

    glBindVertexArray(hitTestVAO);
    glBindBuffer(GL_ARRAY_BUFFER, hitTestVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(NavVertex), vertices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(NavVertex), (void*)offsetof(NavVertex, color));

    hitTestTriCount = vertices.size();
    glBindVertexArray(0);
}

void Navp::renderPfSeedPoints() const {
    if (showPfSeedPoints) {
        Renderer& renderer = Renderer::getInstance();
        int i = 0;
        for (const Json::PfSeedPoint& seedPoint : Scene::getInstance().pfSeedPoints) {
            Vec3 fill = {0, 0, 0.6};
            Vec3 outline = {0, 0, 0.8};
            if (selectedPfSeedPointIndex == i) {
                fill = {0, 0, 0.8};
                outline = {0, 0, 1.0};
            }
            renderer.drawBox({seedPoint.pos.x, seedPoint.pos.z + 0.5f, -seedPoint.pos.y}, {0.25, 0.5, 0.25},
                {0, 0, 0, 1}, true, fill, true, outline, 1.0);
            i++;
        }
    }
}

void Navp::renderPfSeedPointsForHitTest() const {
    if (showPfSeedPoints && Scene::getInstance().state.loaded) {
        Renderer& renderer = Renderer::getInstance();
        int i = 0;
        for (const Json::PfSeedPoint& seedPoint : Scene::getInstance().pfSeedPoints) {
            const int highByte = (i >> 8) & 0xFF;
            const int lowByte = i & 0xFF;
            renderer.drawBox({seedPoint.pos.x, seedPoint.pos.z + 0.5f, -seedPoint.pos.y}, {0.25, 0.5, 0.25},
                {0, 0, 0, 1}, true,
                {static_cast<float>(PF_SEED_POINT) / 255.0f, static_cast<float>(highByte) / 255.0f,
                    static_cast<float>(lowByte) / 255.0f},
                true,
                {static_cast<float>(PF_SEED_POINT) / 255.0f, static_cast<float>(highByte) / 255.0f,
                    static_cast<float>(lowByte) / 255.0f},
                1.0);
            i++;
        }
    }
}

void Navp::renderExclusionBoxes() const {
    if (showPfExclusionBoxes) {
        Renderer& renderer = Renderer::getInstance();
        int i = 0;
        for (const Json::PfBox& exclusionBox : Scene::getInstance().exclusionBoxes) {
            Vec3 fill = {0.6, 0, 0};
            Vec3 outline = {0.8, 0, 0};
            if (selectedExclusionBoxIndex == i) {
                fill = {0.8, 0, 0};
                outline = {1.0, 0, 0};
            }
            renderer.drawBox({exclusionBox.pos.x, exclusionBox.pos.z, -exclusionBox.pos.y},
                {exclusionBox.scale.x, exclusionBox.scale.z, -exclusionBox.scale.y},
                {exclusionBox.rotation.x, exclusionBox.rotation.z, -exclusionBox.rotation.y, exclusionBox.rotation.w},
                true, fill, true, outline, 1.0);
            i++;
        }
    }
}

void Navp::renderPlannerExcludedBridgeBoxes() const {
    if (showPfBridgeBoxes) {
        Renderer& renderer = Renderer::getInstance();
        for (const Json::PfBox& bridgeBox : Scene::getInstance().plannerExcludedBridgeBoxes) {
            renderer.drawBox({bridgeBox.pos.x, bridgeBox.pos.z, -bridgeBox.pos.y},
                {bridgeBox.scale.x, bridgeBox.scale.z, -bridgeBox.scale.y},
                {bridgeBox.rotation.x, bridgeBox.rotation.z, -bridgeBox.rotation.y, bridgeBox.rotation.w}, true,
                {0.5, 0, 0.6}, true, {0.8, 0, 1.0}, 1.0);
        }
    }
}

void Navp::renderExclusionBoxesForHitTest() const {
    if (showPfExclusionBoxes && Scene::getInstance().state.loaded) {
        Renderer& renderer = Renderer::getInstance();
        int i = 0;
        for (const Json::PfBox& exclusionBox : Scene::getInstance().exclusionBoxes) {
            const int highByte = (i >> 8) & 0xFF;
            const int lowByte = i & 0xFF;
            renderer.drawBox({exclusionBox.pos.x, exclusionBox.pos.z, -exclusionBox.pos.y},
                {exclusionBox.scale.x, exclusionBox.scale.z, -exclusionBox.scale.y},
                {exclusionBox.rotation.x, exclusionBox.rotation.z, -exclusionBox.rotation.y, exclusionBox.rotation.w},
                true,
                {static_cast<float>(PF_EXCLUSION_BOX) / 255.0f, static_cast<float>(highByte) / 255.0f,
                    static_cast<float>(lowByte) / 255.0f},
                true,
                {static_cast<float>(PF_EXCLUSION_BOX) / 255.0f, static_cast<float>(highByte) / 255.0f,
                    static_cast<float>(lowByte) / 255.0f},
                1.0);
            i++;
        }
    }
}

char* Navp::openLoadNavpFileDialog() {
    nfdu8filteritem_t filters[3] = {
        {"Navp files", "NAVP"}, {"Navp.json files", "navp.json"}, {"Hitman: Absolution navmesh files", "NMSH"}};
    return FileUtil::openNfdLoadDialog(filters, 3);
}

char* Navp::openSaveNavpFileDialog() {
    nfdu8filteritem_t filters[2] = {{"Navp files", "NAVP"}, {"Navp.json files", "navp.json"}};
    return FileUtil::openNfdSaveDialog(filters, 2, "output.NAVP");
}

char* Navp::openSaveFirstLightNavpFileDialog() {
    nfdu8filteritem_t filters[1] = {{"First Light Navp files", "NAVP"}};
    return FileUtil::openNfdSaveDialog(filters, 1, "output.NAVP");
}

char* Navp::openSaveNmshFileDialog() {
    nfdu8filteritem_t filters[1] = {{"Hitman: Absolution navmesh files", "NMSH"}};
    return FileUtil::openNfdSaveDialog(filters, 1, "output.NMSH");
}

std::string Navp::gameOfNavp(const NavPower::NavMesh& navMesh) {
    for (const NavPower::Section& section : navMesh.m_aSections) {
        for (const NavPower::NavGraph& graph : section.m_aNavGraphs) {
            if (dynamic_cast<const NavPower::Binary::NavGraphHeaderKnt*>(graph.m_hdr)) {
                return Scene::GAME_KNT;
            }
        }
    }
    return Scene::GAME_HM3;
}

void Navp::updateExclusionBoxConvexVolumes() {
    if (SceneMesh::getInstance().state.loaded) {
        if (const RecastAdapter& recastAdapter = RecastAdapter::getInstance(); recastAdapter.inputGeom) {
            const Scene& scene = Scene::getInstance();
            recastAdapter.clearConvexVolumes();
            // Where region boxes overlap, the game's navmeshes have the lowest of their masks, and the last volume
            // wins.
            std::vector<Json::PfBox> regionBoxes = scene.regionBoxes;
            std::ranges::stable_sort(
                regionBoxes, std::greater(), [](const Json::PfBox& box) { return regionMaskArea(box.regionMask); });
            for (const Json::PfBox& regionBox : regionBoxes) {
                if (const unsigned char area = regionMaskArea(regionBox.regionMask);
                    area <= RECAST_POLYAREA_REGION_MASK_LAST) {
                    recastAdapter.addConvexVolume(regionBox, area);
                }
            }
            for (const Json::PfBox& exclusionBox : scene.exclusionBoxes) {
                recastAdapter.addConvexVolume(exclusionBox, RECAST_POLYAREA_WATER);
            }
            for (const Json::PfBox& bridgeBox : scene.plannerExcludedBridgeBoxes) {
                recastAdapter.addConvexVolume(bridgeBox, RECAST_POLYAREA_BRIDGE_PAD);
            }
        }
    }
}

bool Navp::areaIsStairs(const NavPower::Area& area) {
    return area.m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS;
}

void Navp::setSelectedNavpAreaIndex(const int index) {
    if (index == -1 && selectedNavpAreaIndex != -1) {
        Logger::log(NK_INFO, ("Deselected area: " + std::to_string(selectedNavpAreaIndex + 1)).c_str());
    }
    selectedNavpAreaIndex = index;

    // Always reset the leaf BBox when selection changes to avoid showing stale data
    // if the subsequent KD-tree lookup fails.
    selectedLeafBBox.reset();

    if (index != -1 && index < getTotalAreaCount(navMesh)) {
        auto& selectedArea = getAreaByIndex(navMesh, index);
        Logger::log(NK_INFO, ("Selected area: " + std::to_string(index + 1)).c_str());
        const Vec3 pos = selectedArea.m_area->m_pos;
        char v[16];
        snprintf(v, sizeof(v), "%.2f", pos.X);
        std::string msg = "Area " + std::to_string(index + 1) + ": pos: (";
        msg += std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Y);
        msg += ", " + std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Z);
        msg += ", " + std::string{v} + ") Edges: [";
        int edgeIndex = 0;
        for (const auto vertex : selectedArea.m_edges) {
            msg += std::to_string(edgeIndex + 1) + ": (";
            snprintf(v, sizeof(v), "%.2f", vertex->m_pos.X);
            msg += std::string{v};
            snprintf(v, sizeof(v), "%.2f", vertex->m_pos.Y);
            msg += ", " + std::string{v};
            snprintf(v, sizeof(v), "%.2f", vertex->m_pos.Z);
            msg += ", " + std::string{v} + ") ";
            edgeIndex++;
        }
        msg += "]";
        if (selectedArea.m_regionMask != 0) {
            msg += " Region mask: " + std::to_string(selectedArea.m_regionMask);
        }
        const Vec3 normal = selectedArea.CalculateNormal();
        const Vec3 horizontalProjection = {normal.Y, 0.0f, normal.Z};
        const float horizontalMagnitude = std::sqrt(
            horizontalProjection.X * horizontalProjection.X + horizontalProjection.Z * horizontalProjection.Z);
        float angleDegrees = 0;
        if (horizontalMagnitude == 0.0f) {
            angleDegrees = 90;
        } else {
            const float dotProduct = normal.X * horizontalProjection.X + normal.Z * horizontalProjection.Z;
            const float normalMagnitude = std::sqrt(normal.X * normal.X + normal.Y * normal.Y + normal.Z * normal.Z);
            float cosineAngle = dotProduct / (normalMagnitude * horizontalMagnitude);
            cosineAngle = std::clamp(cosineAngle, -1.0f, 1.0f);
            const float angleRadians = std::acos(cosineAngle);
            angleDegrees = angleRadians * 180.0f / std::numbers::pi_v<float>;
        }
        msg += " Angle: " + std::to_string(angleDegrees);
        Logger::log(NK_INFO, (msg).c_str());

        const CachedKdNode* leafNode = nullptr;
        if (auto it = cachedKdNodes.find(selectedArea.m_area); it != cachedKdNodes.end()) {
            leafNode = it->second;
        }

        if (leafNode) {
            std::vector<const CachedKdNode*> path;
            for (const CachedKdNode* curr = leafNode; curr != nullptr;) {
                path.emplace_back(curr);
                curr = (curr->parentIndex != -1) ? &kdTreeNodes[curr->parentIndex] : nullptr;
            }
            std::reverse(path.begin(), path.end());

            std::string kdLog = "Area " + std::to_string(index + 1) + " KD Path: ";
            for (size_t i = 0; i < path.size(); ++i) {
                const auto* curr = path[i];
                if (curr->isLeaf) {
                    kdLog += "[Leaf Depth " + std::to_string(curr->depth) + "]";
                } else {
                    const auto* next = path[i + 1];
                    char axis = 'X';
                    float val = 0.0f;
                    std::string axisString = NavPower::AxisToString(curr->axis).substr(0, 1);
                    if (std::abs(curr->bbox.m_min.X - next->bbox.m_min.X) > 0.001f) {
                        axis = 'X';
                        val = next->bbox.m_min.X;
                    } else if (std::abs(curr->bbox.m_max.X - next->bbox.m_max.X) > 0.001f) {
                        axis = 'X';
                        val = next->bbox.m_max.X;
                    } else if (std::abs(curr->bbox.m_min.Y - next->bbox.m_min.Y) > 0.001f) {
                        axis = 'Y';
                        val = next->bbox.m_min.Y;
                    } else if (std::abs(curr->bbox.m_max.Y - next->bbox.m_max.Y) > 0.001f) {
                        axis = 'Y';
                        val = next->bbox.m_max.Y;
                    } else if (std::abs(curr->bbox.m_min.Z - next->bbox.m_min.Z) > 0.001f) {
                        axis = 'Z';
                        val = next->bbox.m_min.Z;
                    } else {
                        axis = 'Z';
                        val = next->bbox.m_max.Z;
                    }
                    kdLog += "D" + std::to_string(curr->depth) + "(" + axisString + ":" +
                        std::to_string(val).substr(0, std::to_string(val).find('.') + 3) + ") ";
                    kdLog += "Left: " + std::to_string(curr->node->m_dLeft) +
                        " Right: " + std::to_string(curr->node->m_dRight) + " -> ";
                }
            }
            Logger::log(NK_INFO, kdLog.c_str());
        }
    }
    Menu::updateMenuState();
}

void Navp::setSelectedPfSeedPointIndex(const int index) {
    const Scene& scene = Scene::getInstance();

    if (index == -1 && selectedPfSeedPointIndex != -1) {
        auto& selectedPFSeedPoint = scene.pfSeedPoints[selectedPfSeedPointIndex];
        Logger::log(NK_INFO,
            ("Deselected PF Seed point: name: '" + selectedPFSeedPoint.name + "' id: '" + selectedPFSeedPoint.id + "'")
                .c_str());
    }
    selectedPfSeedPointIndex = index;
    if (index != -1 && index < scene.pfSeedPoints.size()) {
        auto& selectedPFSeedPoint = scene.pfSeedPoints[index];
        Logger::log(NK_INFO,
            ("Selected PF Seed point: name: '" + selectedPFSeedPoint.name + "' id: '" + selectedPFSeedPoint.id + "'")
                .c_str());
        const Vec3 pos = {selectedPFSeedPoint.pos.x, selectedPFSeedPoint.pos.y, selectedPFSeedPoint.pos.z};
        char v[16];
        snprintf(v, sizeof(v), "%.2f", pos.X);
        std::string msg =
            "PF Seed point name: '" + selectedPFSeedPoint.name + "' id: '" + selectedPFSeedPoint.id + "' pos: (";
        msg += std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Y);
        msg += ", " + std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Z);
        msg += ", " + std::string{v} + ")";
        Logger::log(NK_INFO, (msg).c_str());
    }
}

void Navp::setSelectedExclusionBoxIndex(const int index) {
    const Scene& scene = Scene::getInstance();

    if (index == -1 && selectedExclusionBoxIndex != -1) {
        const auto& selectedExclusionBox = scene.exclusionBoxes[selectedExclusionBoxIndex];
        Logger::log(NK_INFO,
            ("Deselected Exclusion Box: name '" + selectedExclusionBox.name + "' id: '" + selectedExclusionBox.id + "'")
                .c_str());
    }
    selectedExclusionBoxIndex = index;
    if (index != -1 && index < scene.exclusionBoxes.size()) {
        const auto& selectedExclusionBox = scene.exclusionBoxes[index];

        Logger::log(NK_INFO,
            ("Selected Exclusion Box: name '" + selectedExclusionBox.name + "' id: '" + selectedExclusionBox.id + "'")
                .c_str());
        const Vec3 pos = {selectedExclusionBox.pos.x, selectedExclusionBox.pos.y, selectedExclusionBox.pos.z};
        char v[16];
        snprintf(v, sizeof(v), "%.2f", pos.X);
        std::string msg =
            "Exclusion Box name '" + selectedExclusionBox.name + "' id: '" + selectedExclusionBox.id + "' pos: (";
        msg += std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Y);
        msg += ", " + std::string{v};
        snprintf(v, sizeof(v), "%.2f", pos.Z);
        msg += ", " + std::string{v} + ")";
        Logger::log(NK_INFO, (msg).c_str());
    }
}

void Navp::renderNavMesh() {
    if (!state.loading) {
        Renderer& renderer = Renderer::getInstance();

        if (navMeshDirty || selectedNavpAreaIndex != lastSelectedArea) {
            updateNavMeshBuffers(navMesh, selectedNavpAreaIndex);
            lastSelectedArea = selectedNavpAreaIndex;
            navMeshDirty = false;
        }

        renderer.shader.use();
        renderer.shader.setMat4("view", renderer.view);
        renderer.shader.setMat4("projection", renderer.projection);
        renderer.shader.setMat4("model", glm::mat4(1.0f));
        renderer.shader.setBool("useFlatColor", true);
        renderer.shader.setBool("useVertexColor", true);

        if (navMeshTriCount > 0) {
            glBindVertexArray(navMeshTriVAO);
            glDrawArrays(GL_TRIANGLES, 0, navMeshTriCount);
        }
        if (navMeshLineCount > 0) {
            glBindVertexArray(navMeshLineVAO);
            glDrawArrays(GL_LINES, 0, navMeshLineCount);
        }
        glBindVertexArray(0);
        renderer.shader.setBool("useVertexColor", false);

        const Vec3 colorRed = {1.0f, 0.4f, 0.4f};
        const Vec3 colorGreen = {.7f, 1.0f, .7f};
        const Vec3 colorBlue = {.7f, .7f, 1.0f};
        const Vec3 colorPink = {1.0f, .7f, 1.0f};
        if (showNavpIndices) {
            std::vector<WorldTextLabel> labels;
            const int totalAreaCount = getTotalAreaCount(navMesh);
            labels.reserve(totalAreaCount);
            int areaIndex = 0;
            float zRenderOffset = getInstance().doZRenderOffset ? 0.5f : 0.0f;
            for (int i = 0; i < totalAreaCount; ++i) {
                const auto& area = getAreaByIndex(navMesh, i);
                const auto& edges = area.m_edges;
                const Vec3 pos = area.m_area->m_pos;
                const glm::vec3 labelPosition(pos.X, pos.Z + 0.1f + zRenderOffset, -pos.Y);
                if (TextRenderer::getInstance().isWorldTextInRange(labelPosition)) {
                    labels.push_back(
                        {std::to_string(areaIndex + 1), labelPosition, {colorBlue.X, colorBlue.Y, colorBlue.Z}, 20.0f});
                }
                if (selectedNavpAreaIndex == areaIndex) {
                    int edgeIndex = 0;
                    for (const auto vertex : edges) {
                        const Vec3 edgeColor =
                            vertex->GetType() == NavPower::EdgeType::EDGE_PORTAL ? colorRed : colorGreen;
                        const glm::vec3 edgePosition(
                            vertex->m_pos.X, vertex->m_pos.Z + 0.1f + zRenderOffset, -vertex->m_pos.Y);
                        if (TextRenderer::getInstance().isWorldTextInRange(edgePosition)) {
                            labels.push_back({std::to_string(edgeIndex + 1), edgePosition,
                                {edgeColor.X, edgeColor.Y, edgeColor.Z}, 20.0f});
                        }
                        if (vertex->m_pAdjArea != nullptr) {
                            const auto nextVertex = edges[(edgeIndex + 1) % edges.size()];
                            Vec3 midpoint = (vertex->m_pos + nextVertex->m_pos) / 2.0f;
                            const int neighborAreaIndex = binaryAreaToAreaIndexMap[vertex->m_pAdjArea];
                            const glm::vec3 neighborPosition(
                                midpoint.X, midpoint.Z + 0.1f + zRenderOffset, -midpoint.Y);
                            if (TextRenderer::getInstance().isWorldTextInRange(neighborPosition)) {
                                labels.push_back({std::to_string(neighborAreaIndex), neighborPosition,
                                    {colorPink.X, colorPink.Y, colorPink.Z}, 20.0f});
                            }
                        }
                        edgeIndex++;
                    }
                }
                areaIndex++;
            }
            TextRenderer::getInstance().drawWorldText(labels);
        }
    }
}

void Navp::renderNavMeshForHitTest() const {
    if (!state.loading && showNavp && state.loaded) {
        if (hitTestDirty) {
            updateHitTestBuffers(navMesh);
            hitTestDirty = false;
        }

        const Renderer& renderer = Renderer::getInstance();
        renderer.shader.use();
        renderer.shader.setMat4("view", renderer.view);
        renderer.shader.setMat4("projection", renderer.projection);
        renderer.shader.setMat4("model", glm::mat4(1.0f));
        renderer.shader.setBool("useFlatColor", true);
        renderer.shader.setBool("useVertexColor", true);

        glBindVertexArray(hitTestVAO);
        glDrawArrays(GL_TRIANGLES, 0, hitTestTriCount);
        glBindVertexArray(0);
        renderer.shader.setBool("useVertexColor", false);
    }
}

void Navp::renderKdTree() {
    if (!showKdTree || !navMesh || state.loading || !state.loaded || selectedNavpAreaIndex == -1) {
        return;
    }

    Renderer& renderer = Renderer::getInstance();
    float zRenderOffset = getInstance().doZRenderOffset ? 0.5f : 0.0f;
    NavPower::Binary::Area* selectedAreaPtr = getAreaByIndex(navMesh, selectedNavpAreaIndex).m_area;

    const CachedKdNode* selectedLeafNode = nullptr;
    if (auto it = cachedKdNodes.find(selectedAreaPtr); it != cachedKdNodes.end()) {
        selectedLeafNode = it->second;
    }

    if (!selectedLeafNode)
        return;

    // Structural ancestor lookup: follow the parentIndex chain
    std::set<const CachedKdNode*> pathNodes;
    for (const CachedKdNode* curr = selectedLeafNode; curr != nullptr;) {
        pathNodes.insert(curr);
        if (curr->parentIndex != -1) {
            curr = &kdTreeNodes[curr->parentIndex];
        } else {
            curr = nullptr;
        }
    }

    for (const auto& node : kdTreeNodes) {
        if (pathNodes.find(&node) == pathNodes.end()) {
            continue;
        }

        const int depth = node.depth;
        const auto& bbox = node.bbox;
        bool isSelectedLeaf = (&node == selectedLeafNode);

        glm::vec3 color; // Base level color
        switch (depth % 6) {
        case 0:
            color = {1.0f, 0.3f, 0.3f};
            break; // Soft Red
        case 1:
            color = {0.3f, 1.0f, 0.3f};
            break; // Soft Green
        case 2:
            color = {0.3f, 0.3f, 1.0f};
            break; // Soft Blue
        case 3:
            color = {1.0f, 1.0f, 0.3f};
            break; // Yellow
        case 4:
            color = {1.0f, 0.3f, 1.0f};
            break; // Magenta
        case 5:
            color = {0.3f, 1.0f, 1.0f};
            break; // Cyan
        }

        Vec3 outlineColor = isSelectedLeaf ? Vec3{1.0f, 1.0f, 1.0f} : Vec3{color.r, color.g, color.b};
        Vec3 dimmedColor = {outlineColor.X * 0.33f, outlineColor.Y * 0.33f, outlineColor.Z * 0.33f};

        Vec3 center = (bbox.m_min + bbox.m_max) * 0.5f;
        float inset = 0.0f; // static_cast<float>(depth) * 0.05f;

        auto drawPart = [&](const NavPower::BBox& partBbox, bool dimmed, bool isLeaf) {
            if (dimmed) {
                return;
            }
            Vec3 partCenter = (partBbox.m_min + partBbox.m_max) * 0.5f;
            Vec3 partSize = partBbox.m_max - partBbox.m_min;

            float szX = (std::max)(0.01f, partSize.X - (isLeaf ? 0.0f : inset));
            float szY = (std::max)(0.01f, partSize.Y - (isLeaf ? 0.0f : inset));
            float szZ = (std::max)(0.01f, partSize.Z - (isLeaf ? 0.0f : inset));

            Vec3 pCenter = {partCenter.X, partCenter.Z + zRenderOffset, -partCenter.Y};
            Vec3 pSize = {szX, szZ, -szY};

            renderer.drawBox(
                pCenter, pSize, {0, 0, 0, 1}, false, {0, 0, 0}, true, dimmed ? dimmedColor : outlineColor, 1.0f);
        };

        if (node.isLeaf) {
            drawPart(bbox, false, true);
        } else {
            const float splitVal = (node.node->m_dLeft + node.node->m_dRight) * 0.5f;
            float bboxSplitMin = 0.0f;
            float bboxSplitMax = 0.0f;
            switch (node.axis) {
            case NavPower::Axis::X:
                bboxSplitMin = selectedLeafNode->bbox.m_min.X;
                bboxSplitMax = selectedLeafNode->bbox.m_max.X;
                break;
            case NavPower::Axis::Y:
                bboxSplitMin = selectedLeafNode->bbox.m_min.Y;
                bboxSplitMax = selectedLeafNode->bbox.m_max.Y;
                break;
            case NavPower::Axis::Z:
                bboxSplitMin = selectedLeafNode->bbox.m_min.Z;
                bboxSplitMax = selectedLeafNode->bbox.m_max.Z;
                break;
            case NavPower::UNDEF:
                break;
            }
            const float leafCenterOnAxis = (bboxSplitMin + bboxSplitMax) * 0.5f;
            const bool leafIsLeft = leafCenterOnAxis < splitVal;

            NavPower::BBox leftBbox = bbox;
            leftBbox.m_max[node.axis] = node.node->m_dLeft;
            drawPart(leftBbox, !leafIsLeft, false);

            NavPower::BBox rightBbox = bbox;
            rightBbox.m_min[node.axis] = node.node->m_dRight;
            drawPart(rightBbox, leafIsLeft, false);

            if (leafIsLeft) {
                center = (leftBbox.m_min + leftBbox.m_max) * 0.5f;
            } else {
                center = (rightBbox.m_min + rightBbox.m_max) * 0.5f;
            }
        }
        std::string text = std::to_string(depth) + " " +
            (depth == 1 ? "Root" : (isSelectedLeaf ? "Leaf" : NavPower::AxisToString(node.axis)));
        renderer.drawText(text, {center.X, center.Z + zRenderOffset + static_cast<float>(depth) / 5.0f, -center.Y},
            outlineColor, 20.0);
    }
}

void Navp::joinBridges(NavPower::NavMesh& targetNavMesh) {
    for (const BridgeJoinResult& result :
        joinPlannerExcludedBridges(targetNavMesh, Scene::getInstance().plannerExcludedBridgeBoxes)) {
        Logger::log(result.joined ? NK_INFO : NK_WARN,
            ("Bridge box " + result.boxName + (result.joined ? " joined: " : " not joined: ") + result.detail).c_str());
    }
}

void Navp::loadNavMesh(const std::string& fileName, const bool isFromJson) {
    replaceNavMesh(
        "Navp file '" + fileName + "'",
        [&fileName, isFromJson] {
            return isFromJson ? NavWeakness::LoadNavMeshFromJson(fileName.c_str())
                              : NavWeakness::LoadNavMeshFromBinary(fileName.c_str());
        },
        &Navp::gameOfNavp);
}

void Navp::loadBuiltNavMesh(const RecastAdapter& adapter) {
    replaceNavMesh(
        "built Navmesh",
        [&adapter] {
            // A First Light scene's Navp has First Light's nav graph header.
            NavPower::NavMesh builtNavMesh = adapter.buildNavMesh(Scene::getInstance().game == Scene::GAME_KNT);
            joinBridges(builtNavMesh);
            builtNavMesh.finalize();
            return builtNavMesh;
        },
        [](const NavPower::NavMesh&) { return Scene::getInstance().game; });
}

bool Navp::buildDetourNavMesh() {
    if (detourNavMeshCurrent) {
        return true;
    }
    const auto start = std::chrono::high_resolution_clock::now();
    dtNavMesh* detourNavMesh = NavpDetour::build(*navMesh);
    if (!detourNavMesh) {
        Logger::log(NK_ERROR, "Could not build the Detour navmesh from the Navp.");
        return false;
    }
    RecastAdapter::getInstance().setNavMesh(detourNavMesh);
    detourNavMeshCurrent = true;
    const auto duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - start);
    Logger::log(NK_INFO, "Built the Detour navmesh from the Navp in %lld ms.", duration.count());
    return true;
}

void Navp::replaceNavMesh(const std::string& description, const std::function<NavPower::NavMesh()>& makeNavMesh,
    const std::function<std::string(const NavPower::NavMesh&)>& game, std::optional<Nmsh>* nmsh) {
    const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::string msg = "Loading " + description + " at ";
    msg += std::ctime(&start_time);
    Logger::log(NK_INFO, msg.c_str());
    const auto start = std::chrono::high_resolution_clock::now();
    state.loading = true;
    Menu::updateMenuState();
    CPPTRACE_TRY {
        NavPower::NavMesh newNavMesh = makeNavMesh();
        std::string newGame = game(newNavMesh);
        std::swap(*navMesh, newNavMesh);
        sourceGame = std::move(newGame);
        sourceFormat = nmsh ? NavMeshFormat::Nmsh : NavMeshFormat::Navp;
        sourceNmsh = nmsh ? std::move(*nmsh) : std::nullopt;
        detourNavMeshCurrent = false;
        // Built now so that generating the AIRG need not wait for it.
        buildDetourNavMesh();
    }
    CPPTRACE_CATCH(const std::exception& e) {
        ErrorHandler::openErrorDialog("Error loading " + description + ": " + std::string(e.what()) +
            "\n\nStack Trace:\n" + cpptrace::from_current_exception().to_string());
        msg = "Error loading " + description + ": ";
        msg += e.what();
        msg += " Stack trace: ";
        msg += cpptrace::from_current_exception().to_string();
        Logger::log(NK_ERROR, msg.c_str());
        state.loading = false;
        Menu::updateMenuState();
        return;
    }
    catch (...) {
        msg = "Invalid " + description + "...";
        Logger::log(NK_ERROR, msg.c_str());
        state.loading = false;
        Menu::updateMenuState();
        return;
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
    msg = "Finished loading Navp in ";
    msg += std::to_string(duration.count());
    msg += " seconds";
    Logger::log(NK_INFO, msg.c_str());
    setSelectedNavpAreaIndex(-1);
    state.loading = false;
    state.loaded = true;
    navMeshDirty = true;
    hitTestDirty = true;
    Menu::updateMenuState();
    buildAreaMaps();
    if (Airg& airg = Airg::getInstance(); SceneExtract::getInstance().alsoBuildAll && airg.canBuildAirg()) {
        if (nmsh && Scene::getInstance().game == Scene::GAME_HMA) {
            airg.handleOpenAirgOfAbsolutionLevel(true);
        } else {
            airg.handleBuildAirgClicked();
        }
    }
}

void Navp::buildNavp() {
    CPPTRACE_TRY {
        const std::time_t start_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::string msg = "Building Navp at ";
        msg += std::ctime(&start_time);
        Logger::log(NK_INFO, msg.data());
        const auto start = std::chrono::high_resolution_clock::now();
        RecastAdapter& recastAdapter = RecastAdapter::getInstance();
        updateExclusionBoxConvexVolumes();
        // The Recast build replaces the adapter's Detour nav mesh.
        detourNavMeshCurrent = false;
        state.building = true;
        Menu::updateMenuState();
        Logger::log(NK_INFO, "Beginning Recast build...");
        const bool buildSucceeded =
            NavKit::ProcessFlow::buildNavp([&recastAdapter] { return recastAdapter.handleBuild(); },
                [&recastAdapter] {
                    recastAdapter.findPfSeedPointAreas();
                    recastAdapter.excludeNonReachableAreas();
                });
        if (buildSucceeded) {
            Logger::log(NK_INFO, "Done with Recast build.");
            Logger::log(NK_INFO, "Pruning areas unreachable by PF Seed Points.");
            const auto end = std::chrono::high_resolution_clock::now();
            const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
            msg = "Finished building Navp in ";
            msg += std::to_string(duration.count());
            msg += " seconds";
            Logger::log(NK_INFO, msg.data());
            setSelectedNavpAreaIndex(-1);
            source = FileSource::generated();
            state.loading = true;
            state.building = false;
            loadBuiltNavMesh(recastAdapter);
        } else {
            Logger::log(NK_ERROR, "Error building Navmesh");
            state.building = false;
            Menu::updateMenuState();
        }
    }
    CPPTRACE_CATCH(const std::exception& e) {
        state.building = false;
        Menu::updateMenuState();
        std::string msg = "Error building Navp: ";
        msg += e.what();
        msg += " Stack trace: ";
        msg += cpptrace::from_current_exception().to_string();
        Logger::log(NK_ERROR, msg.c_str());
    }
    catch (...) {
        state.building = false;
        Menu::updateMenuState();
        Logger::log(NK_ERROR, "Error building Navp.");
    }
}

bool Navp::loadNavpFromFile(const std::string& fileName) {
    const std::string extension = FileUtil::upperExtension(fileName);
    if (extension != "JSON" && extension != "NAVP" && extension != "NMSH") {
        return false;
    }
    Logger::log(NK_INFO, "Loading %s file: '%s'...", extension.c_str(), fileName.c_str());
    state.loading = true;
    source = FileSource::disk(fileName);
    if (extension == "NMSH") {
        backgroundWorker.emplace(&Navp::loadNmsh, this, fileName);
    } else {
        backgroundWorker.emplace(&Navp::loadNavMesh, this, fileName, extension == "JSON");
    }
    return true;
}

void Navp::loadNmsh(const std::string& fileName) {
    std::optional<Nmsh> nmsh;
    replaceNavMesh(
        "Nmsh file '" + fileName + "'",
        [&fileName, &nmsh] {
            nmsh = Nmsh::load(std::filesystem::u8path(fileName));
            Logger::log(
                NK_INFO, "Read Nmsh with %zu polygons and %zu vertices.", nmsh->polygons.size(), nmsh->vertices.size());
            return nmsh->toNavMesh();
        },
        [](const NavPower::NavMesh&) { return Scene::GAME_HMA; }, &nmsh);
}

void Navp::handleOpenNavpClicked() {
    if (const char* fileName = openLoadNavpFileDialog()) {
        RecentFiles::getInstance().add(RecentFiles::Kind::Navp, fileName);
        loadedNavpText = fileName;
        loadNavpFromFile(fileName);
    }
}

void Navp::writeNavp(NavPower::NavMesh& navMesh, const std::filesystem::path& file, const std::string& game) {
    if (game != Scene::GAME_HM3 && game != Scene::GAME_KNT) {
        throw std::runtime_error(Scene::gameName(game) + " has no NAVPs");
    }
    navMesh.finalize();
    if (gameOfNavp(navMesh) == game) {
        NavWeakness::OutputNavMesh_NAVP_Write(&navMesh, file.string().c_str());
        return;
    }
    const std::filesystem::path json = std::filesystem::path(file).replace_extension(".converted.navp.json");
    NavWeakness::OutputNavMesh_JSON_Write(&navMesh, json.string().c_str());
    std::string text;
    {
        std::ifstream in(json, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    // NavWeakness names the games "Knt" and "HM".
    const std::string from = game == Scene::GAME_KNT ? R"("Game":"HM")" : R"("Game":"Knt")";
    const std::string to = game == Scene::GAME_KNT ? R"("Game":"Knt")" : R"("Game":"HM")";
    const size_t found = text.find(from);
    if (found == std::string::npos) {
        throw std::runtime_error("the navmesh's JSON doesn't name its game");
    }
    text.replace(found, from.size(), to);
    {
        std::ofstream out(json, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) {
            throw std::runtime_error("could not write " + json.string());
        }
    }
    NavPower::NavMesh converted = NavWeakness::LoadNavMeshFromJson(json.string().c_str());
    std::error_code ignored;
    std::filesystem::remove(json, ignored);
    converted.finalize();
    NavWeakness::OutputNavMesh_NAVP_Write(&converted, file.string().c_str());
    if (!std::filesystem::exists(file)) {
        throw std::runtime_error("could not write " + file.string());
    }
}

bool Navp::saveNavMesh(const std::string& fileName, const std::string& extension) {
    state.saving = true;
    bool saved = false;

    const auto start = std::chrono::high_resolution_clock::now();
    Logger::log(NK_INFO, "Saving Navp to file: '%s'...", fileName.c_str());

    try {
        std::string upper_extension = extension;
        std::ranges::transform(upper_extension, upper_extension.begin(), ::toupper);

        if (upper_extension == "JSON") {
            NavWeakness::OutputNavMesh_JSON_Write(navMesh, fileName.c_str());
        } else if (upper_extension == "NAVP") {
            // Area usage edits change the derived data (flags, k-d tree, checksum), so it is recalculated first.
            navMesh->finalize();
            NavWeakness::OutputNavMesh_NAVP_Write(navMesh, fileName.c_str());
            buildAreaMaps();
        } else {
            throw std::runtime_error("Unsupported Navp extension '" + extension + "'.");
        }

        const auto end = std::chrono::high_resolution_clock::now();
        const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
        Logger::log(NK_INFO, "Finished saving Navp in %lld ms.", duration.count());
        saved = true;
    } catch (const std::exception& e) {
        Logger::log(NK_ERROR, "Error saving Navp file '%s': %s", fileName.c_str(), e.what());
    } catch (...) {
        Logger::log(NK_ERROR, "An unknown error occurred while saving Navp file '%s'", fileName.c_str());
    }

    state.saving = false;
    return saved;
}

void Navp::handleSaveNavpClicked() {
    if (const char* chosenFile = openSaveNavpFileDialog()) {
        backgroundWorker.emplace(
            [this, fileName = std::string(chosenFile), extension = FileUtil::upperExtension(chosenFile)] {
                if (saveNavMesh(fileName, extension)) {
                    Project::fileSaved([this, fileName] { source = FileSource::disk(fileName); });
                }
            });
    }
}

bool Navp::saveNavpForGame(const std::string& fileName, const std::string& game) {
    state.saving = true;
    bool saved = false;
    const auto start = std::chrono::high_resolution_clock::now();
    Logger::log(NK_INFO, "Saving %s Navp to file: '%s'...", Scene::gameName(game).c_str(), fileName.c_str());
    try {
        // writeNavp recalculates the derived data (flags, k-d tree, checksum), so the area maps are rebuilt after.
        writeNavp(*navMesh, std::filesystem::u8path(fileName), game);
        buildAreaMaps();
        const auto duration =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - start);
        Logger::log(NK_INFO, "Finished saving %s Navp in %lld ms.", Scene::gameName(game).c_str(), duration.count());
        saved = true;
    } catch (const std::exception& e) {
        Logger::log(
            NK_ERROR, "Error saving %s Navp file '%s': %s", Scene::gameName(game).c_str(), fileName.c_str(), e.what());
    } catch (...) {
        Logger::log(NK_ERROR, "An unknown error occurred while saving Navp file '%s'", fileName.c_str());
    }
    state.saving = false;
    return saved;
}

void Navp::handleSaveFirstLightNavpClicked() {
    if (const char* chosenFile = openSaveFirstLightNavpFileDialog()) {
        backgroundWorker.emplace([this, fileName = std::string(chosenFile)] {
            // A navmesh of another game stays as it is, so only a First Light one is now the saved file.
            if (saveNavpForGame(fileName, Scene::GAME_KNT) && gameOfNavp(*navMesh) == Scene::GAME_KNT) {
                Project::fileSaved([this, fileName] { source = FileSource::disk(fileName); });
            }
        });
    }
}

bool Navp::saveNmsh(const std::string& fileName) {
    state.saving = true;
    bool saved = false;
    const auto start = std::chrono::high_resolution_clock::now();
    Logger::log(NK_INFO, "Saving Nmsh to file: '%s'...", fileName.c_str());
    try {
        const Nmsh nmsh = Nmsh::fromNavMesh(*navMesh, sourceNmsh ? &*sourceNmsh : nullptr);
        nmsh.save(std::filesystem::u8path(fileName));
        const auto duration =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - start);
        Logger::log(NK_INFO, "Finished saving Nmsh with %zu polygons and %zu vertices in %lld ms.",
            nmsh.polygons.size(), nmsh.vertices.size(), duration.count());
        saved = true;
    } catch (const std::exception& e) {
        Logger::log(NK_ERROR, "Error saving Nmsh file '%s': %s", fileName.c_str(), e.what());
    }
    state.saving = false;
    return saved;
}

void Navp::handleSaveNmshClicked() {
    if (const char* chosenFile = openSaveNmshFileDialog()) {
        backgroundWorker.emplace([this, fileName = std::string(chosenFile)] {
            if (saveNmsh(fileName)) {
                Project::fileSaved([this, fileName] { source = FileSource::disk(fileName); });
            }
        });
    }
}

bool Navp::stairsAreaSelected() const {
    return selectedAreaHasUsage(NavPower::AreaUsageFlags::AREA_STEPS);
}

bool Navp::plannerExcludedAreaSelected() const {
    return selectedAreaHasUsage(NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED);
}

bool Navp::selectedAreaHasUsage(const NavPower::AreaUsageFlags usage) const {
    return selectedNavpAreaIndex != -1 && selectedNavpAreaIndex < getTotalAreaCount(navMesh) &&
        getAreaByIndex(navMesh, selectedNavpAreaIndex).m_area->m_usageFlags == usage;
}

bool Navp::canBuildNavp() const {
    const RecastAdapter& recastAdapter = RecastAdapter::getInstance();
    const SceneMesh& obj = SceneMesh::getInstance();
    const Scene& scene = Scene::getInstance();
    return !state.busy() && recastAdapter.inputGeom && obj.state.loaded && !Airg::getInstance().state.building &&
        scene.state.loaded;
}

bool Navp::canSave() const {
    return state.loaded && !state.busy();
}

void Navp::handleEditStairsClicked() {
    toggleSelectedAreaUsage(NavPower::AreaUsageFlags::AREA_STEPS);
}

void Navp::handleEditPlannerExcludedClicked() {
    toggleSelectedAreaUsage(NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED);
}

void Navp::toggleSelectedAreaUsage(const NavPower::AreaUsageFlags usage) {
    if (selectedNavpAreaIndex == -1) {
        return;
    }
    NavPower::AreaUsageFlags& areaUsage = getAreaByIndex(navMesh, selectedNavpAreaIndex).m_area->m_usageFlags;
    areaUsage = areaUsage == usage ? NavPower::AreaUsageFlags::AREA_FLAT : usage;
    if (usage == NavPower::AreaUsageFlags::AREA_PLANNER_EXCLUDED) {
        // The AIRG leaves planner-excluded areas out.
        detourNavMeshCurrent = false;
    }
    source.markEdited();
    Logger::log(NK_INFO, ("Setting area type to: " + NavPower::AreaUsageFlagToString(areaUsage)).c_str());
    navMeshDirty = true;
    Menu::updateMenuState();
}

void Navp::handleBuildNavpClicked() {
    backgroundWorker.emplace(&Navp::buildNavp, this);
}

void Navp::buildAreaMaps() {
    binaryAreaToAreaMap.clear();
    binaryAreaToAreaIndexMap.clear();
    posToAreaMap.clear();
    kdTreeNodes.clear();
    cachedKdNodes.clear();

    if (!navMesh)
        return;

    kdTreeNodes.reserve(getTotalAreaCount(navMesh) * 2);

    int globalAreaIndex = 1;
    for (auto& section : const_cast<NavPower::NavMesh*>(navMesh)->m_aSections) {
        for (auto& navGraph : section.m_aNavGraphs) {
            for (auto& area : navGraph.m_areas) {
                binaryAreaToAreaIndexMap.emplace(area.m_area, globalAreaIndex++);
                binaryAreaToAreaMap.emplace(area.m_area, &area);
                posToAreaMap.emplace(area.m_area->m_pos, &area);
            }

            // Build a temporary map for leaf area resolution
            std::map<uint32_t, NavPower::Binary::Area*> offsetToAreaMap;
            for (auto const& [ptr, offset] :
                const_cast<NavPower::NavGraph&>(navGraph).AreaPointerToNavGraphOffsetMap()) {
                offsetToAreaMap[offset] = ptr;
            }

            // Perform a manual traversal to capture structural parent hierarchy
            struct TraversalState {
                NavPower::Binary::KDNode* node;
                NavPower::BBox bbox;
                uint32_t depth;
                int parentIdx;
            };

            std::vector<TraversalState> stack;
            stack.push_back({navGraph.m_rootKDNode, navGraph.m_kdTreeData->m_bbox, 1, -1});

            while (!stack.empty()) {
                TraversalState current = stack.back();
                stack.pop_back();

                NavPower::Binary::Area* pArea = nullptr;
                bool isLeaf = current.node->IsLeaf();
                NavPower::Axis axis = isLeaf ? NavPower::Axis::UNDEF : current.node->GetSplitAxis();

                if (isLeaf) {
                    uint32_t offset = ((NavPower::Binary::KDLeaf*)current.node)->GetPrimOffset();
                    if (offsetToAreaMap.count(offset))
                        pArea = offsetToAreaMap[offset];
                }

                int currentIdx = static_cast<int>(kdTreeNodes.size());
                kdTreeNodes.push_back(
                    {current.depth, current.bbox, pArea, isLeaf, axis, current.node, current.parentIdx});

                if (!isLeaf) {
                    NavPower::Axis splitAxis = current.node->GetSplitAxis();
                    NavPower::BBox rightBbox = current.bbox;
                    rightBbox.m_min[splitAxis] = current.node->m_dRight;
                    stack.push_back({current.node->GetRight(), rightBbox, current.depth + 1, currentIdx});

                    NavPower::BBox leftBbox = current.bbox;
                    leftBbox.m_max[splitAxis] = current.node->m_dLeft;
                    stack.push_back({current.node->GetLeft(), leftBbox, current.depth + 1, currentIdx});
                }
            }
        }
    }

    for (auto& node : kdTreeNodes) {
        if (node.isLeaf && node.pArea) {
            cachedKdNodes[node.pArea] = &node;
        }
    }
    uint32_t areaIndex = 0;
    bool missingArea = false;
    for (auto& area : navMesh->m_aSections[0].m_aNavGraphs[0].m_areas) {
        auto node = cachedKdNodes.find(area.m_area);
        if (node == cachedKdNodes.end()) {
            Logger::log(NK_ERROR, "Area not found in cached KD tree: %u", areaIndex);
            missingArea = true;
        }
        areaIndex++;
    }
    if (!missingArea) {
        Logger::log(NK_INFO, "Area map built successfully.");
    }
}

void Navp::updateNavpDialogControls(wxDialog* dialog) {
    auto* picker = static_cast<FilteredListPicker*>(dialog->FindWindow(IDC_COMBOBOX_NAVP));
    std::vector<std::pair<std::string, std::string>> entries(navpHashIoiStringMap.begin(), navpHashIoiStringMap.end());
    std::ranges::sort(entries,
        [](const auto& a, const auto& b) { return a.second != b.second ? a.second < b.second : a.first < b.first; });
    std::vector<std::string> items;
    items.reserve(entries.size());
    for (const auto& [hash, ioiString] : entries) {
        items.push_back(Rpkg::displayName(hash, ioiString));
    }
    picker->setItems(std::move(items));
}

bool Navp::extractNavpFromRpkgs(const std::string& hash) {
    if (Rpkg::extractResourcesFromRpkgs({hash}, NAVP)) {
        return false;
    }
    const std::string fileName =
        (std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "navp" / (hash + ".NAVP")).string();
    Navp& navp = getInstance();
    if (!navp.loadNavpFromFile(fileName)) {
        return false;
    }
    navp.source = FileSource::rpkg(hash);
    return true;
}

void Navp::showExtractNavpDialog() {
    if (hNavpDialog) {
        hNavpDialog->Raise();
        return;
    }
    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Navp from resource package", wxDefaultPosition,
        wxSize(750, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hNavpDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_NAVP);
    updateNavpDialogControls(dialog);
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Navp");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(
        new wxStaticText(dialog, wxID_ANY, "Navp file in resource packages (Rpkg) to extract and load"), 0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [dialog, picker](wxCommandEvent&) {
        selectedRpkgNavp = picker->getSelection();
        for (auto& [hash, ioiString] : navpHashIoiStringMap) {
            if (hash == selectedRpkgNavp) {
                getInstance().loadedNavpText = hash;
            } else if (ioiString == selectedRpkgNavp) {
                getInstance().loadedNavpText = ioiString;
            } else {
                continue;
            }
            extractNavpFromRpkgs(hash);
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
        if (hNavpDialog == dialog) {
            hNavpDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

bool Navp::loadFromAbsolutionLevel() {
    const Scene& scene = Scene::getInstance();
    const NavKitSettings& settings = NavKitSettings::getInstance();
    if (scene.game != Scene::GAME_HMA || !settings.hasAbsolutionFolder()) {
        return false;
    }
    try {
        const std::vector<AbsolutionResources::LevelResource> found = AbsolutionResources::findLevelResources(
            std::filesystem::u8path(settings.absolutionFolder), "NMSH", AbsolutionLevel::levelLibrary(scene.meshes));
        if (found.empty()) {
            Logger::log(NK_WARN, "Found no navmesh of the scene's level in the Hitman: Absolution install.");
            return false;
        }
        const std::filesystem::path file = AbsolutionResources::extractResource(
            found.front(), std::filesystem::u8path(settings.outputFolder) / "nmsh");
        state.loaded = false;
        loadNmsh(file.string());
        if (state.loaded) {
            source = FileSource::disk(file.string());
            loadedNavpText = found.front().displayName();
        }
    } catch (const std::exception& error) {
        Logger::log(
            NK_WARN, "Could not read the level's navmesh from the Hitman: Absolution install: %s", error.what());
        return false;
    }
    return state.loaded;
}

void Navp::handleOpenNavpOfAbsolutionLevel(const bool orBuild) {
    backgroundWorker.emplace([this, orBuild] {
        if (!loadFromAbsolutionLevel() && orBuild) {
            Logger::log(NK_INFO, "Building Navp...");
            buildNavp();
        }
    });
}

bool Navp::extractNavpFromAbsolution(const AbsolutionResources::LevelResource& resource) {
    std::filesystem::path nmshPath;
    try {
        nmshPath = AbsolutionResources::extractResource(
            resource, std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "nmsh");
    } catch (const std::exception& e) {
        ErrorHandler::openErrorDialog("Error extracting Nmsh " + resource.displayName() + ": " + e.what());
        Logger::log(NK_ERROR, ("Error extracting Nmsh " + resource.displayName() + ": " + e.what()).c_str());
        return false;
    }
    Navp& navp = getInstance();
    navp.loadedNavpText = resource.displayName();
    return navp.loadNavpFromFile(nmshPath.string());
}

void Navp::showOpenNavpFromAbsolutionDialog() {
    if (hAbsolutionNavpDialog) {
        hAbsolutionNavpDialog->Raise();
        return;
    }
    const std::string& absolutionFolder = NavKitSettings::getInstance().absolutionFolder;
    if (absolutionFolder.empty()) {
        ErrorHandler::openErrorDialog("Set the Absolution Directory in NavKit Settings to open its navmeshes.");
        return;
    }
    try {
        absolutionNavMeshes = AbsolutionResources::findNavMeshes(std::filesystem::u8path(absolutionFolder));
    } catch (const std::exception& e) {
        ErrorHandler::openErrorDialog("Error finding Absolution navmeshes: " + std::string(e.what()));
        Logger::log(NK_ERROR, "Error finding Absolution navmeshes: %s", e.what());
        return;
    }
    Logger::log(NK_INFO, "Found %zu Absolution navmeshes.", absolutionNavMeshes.size());
    if (absolutionNavMeshes.empty()) {
        ErrorHandler::openErrorDialog("Found no navmeshes in the Absolution folder: " + absolutionFolder);
        return;
    }

    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load Navp from Hitman: Absolution", wxDefaultPosition,
        wxSize(600, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hAbsolutionNavpDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_ABSOLUTION_NMSH);
    std::vector<std::string> items;
    items.reserve(absolutionNavMeshes.size());
    for (const AbsolutionResources::LevelResource& resource : absolutionNavMeshes) {
        items.push_back(resource.displayName());
    }
    picker->setItems(std::move(items));
    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Open Navp");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(new wxStaticText(dialog, wxID_ANY, "Absolution level navmesh (Nmsh) to extract and load"), 0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);
    open->Bind(wxEVT_BUTTON, [dialog, picker](wxCommandEvent&) {
        const std::string selection = picker->getSelection();
        for (const AbsolutionResources::LevelResource& resource : absolutionNavMeshes) {
            if (resource.displayName() == selection) {
                extractNavpFromAbsolution(resource);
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
        if (hAbsolutionNavpDialog == dialog) {
            hAbsolutionNavpDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

void Navp::clear() {
    delete navMesh;
    navMesh = new NavPower::NavMesh();
    detourNavMeshCurrent = false;
    selectedNavpAreaIndex = -1;
    selectedLeafBBox.reset();
    selectedPfSeedPointIndex = -1;
    selectedExclusionBoxIndex = -1;
    state.reset();
    source = {};
    doNavpHitTest = false;
    doNavpExclusionBoxHitTest = false;
    doNavpPfSeedPointHitTest = false;
    binaryAreaToAreaMap.clear();
    posToAreaMap.clear();
    binaryAreaToAreaIndexMap.clear();
    kdTreeNodes.clear();
    cachedKdNodes.clear();
    loadedNavpText.clear();
    selectedRpkgNavp.clear();
    sourceFormat = NavMeshFormat::Navp;
    sourceGame = Scene::GAME_HM3;
    sourceNmsh.reset();
    navMeshTriCount = 0;
    navMeshLineCount = 0;
    hitTestTriCount = 0;
    navMeshDirty = true;
    hitTestDirty = true;
    lastSelectedArea = -2;
}
