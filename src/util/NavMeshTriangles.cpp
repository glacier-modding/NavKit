#include "../../include/NavKit/util/NavMeshTriangles.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

#include "../../include/NavWeakness/NavPower.h"

std::vector<NavMeshTriangles::Triangle> NavMeshTriangles::of(NavPower::NavMesh& navMesh) {
    std::vector<Triangle> triangles;
    for (NavPower::Section& section : navMesh.m_aSections) {
        for (NavPower::NavGraph& graph : section.m_aNavGraphs) {
            for (NavPower::Area& area : graph.m_areas) {
                const bool isStairs = area.m_area->m_usageFlags == NavPower::AreaUsageFlags::AREA_STEPS;
                const Vec3& first = area.m_edges.empty() ? Vec3{} : area.m_edges[0]->m_pos;
                for (size_t corner = 1; corner + 1 < area.m_edges.size(); ++corner) {
                    const Vec3& second = area.m_edges[corner]->m_pos;
                    const Vec3& third = area.m_edges[corner + 1]->m_pos;
                    triangles.push_back({{glm::vec3(first.X, first.Y, first.Z), glm::vec3(second.X, second.Y, second.Z),
                                             glm::vec3(third.X, third.Y, third.Z)},
                        isStairs});
                }
            }
        }
    }

    return triangles;
}

void NavMeshTriangles::write(NavPower::NavMesh& navMesh, const std::filesystem::path& path) {
    std::vector<std::array<glm::vec3, 3>> triangles;
    std::vector<uint8_t> stairs;
    for (const Triangle& triangle : of(navMesh)) {
        triangles.push_back(triangle.corners);
        stairs.push_back(triangle.isStairs ? 1 : 0);
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    const auto triangleCount = static_cast<uint32_t>(triangles.size());
    file.write(magic, sizeof(magic));
    file.write(reinterpret_cast<const char*>(&version), sizeof(version));
    file.write(reinterpret_cast<const char*>(&triangleCount), sizeof(triangleCount));
    file.write(reinterpret_cast<const char*>(triangles.data()),
        static_cast<std::streamsize>(triangles.size() * sizeof(triangles[0])));
    file.write(reinterpret_cast<const char*>(stairs.data()), static_cast<std::streamsize>(stairs.size()));
    if (!file) {
        throw std::runtime_error("Could not write the Navp triangles to " + path.string());
    }
}
