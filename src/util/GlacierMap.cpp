#include "../../include/NavKit/util/GlacierMap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "../../include/NavKit/util/GlacierBrick.h"

namespace {
    // Heights are counted in steps of this many metres.
    constexpr float STEP = 0.25f;
    // Floors are at least this far apart: what is closer, such as a stage, is on the same one.
    constexpr float FLOOR_HEIGHT = 2.5f;
    // What 47 can stand on that is part of the floor below, such as a crate, and how deep he is in one, such as a pool.
    constexpr float ABOVE_FLOOR = 1.5f;
    constexpr float BELOW_FLOOR = 0.5f;
    // The least of the navmesh that is a floor, in square metres and as a part of it.
    constexpr float LEAST_AREA = 25.0f;
    constexpr float LEAST_PART = 0.03f;
    constexpr size_t MOST_FLOORS = 10;
    // The land around the navmesh that is on the map.
    constexpr float MARGIN = 20.0f;

    // The heights of the floors of @p areas, the walkable area at each step from @p lowest up, and between each two of
    // them the height where the upper one starts.
    struct Heights {
        std::vector<float> floors;
        std::vector<float> starts;
    };

    Heights heightsOf(const std::vector<float>& areas, const float lowest) {
        const auto count = static_cast<std::ptrdiff_t>(areas.size());
        std::vector<float> nearby(areas.size()); // the area within half a metre
        float total = 0.0f;
        for (std::ptrdiff_t step = 0; step < count; ++step) {
            total += areas[step];
            for (std::ptrdiff_t other = std::max<std::ptrdiff_t>(0, step - 2); other <= std::min(count - 1, step + 2);
                ++other) {
                nearby[step] += areas[other];
            }
        }
        std::vector<std::ptrdiff_t> byArea(areas.size());
        for (std::ptrdiff_t step = 0; step < count; ++step) {
            byArea[step] = step;
        }
        std::ranges::stable_sort(byArea, std::greater{}, [&](const std::ptrdiff_t step) { return nearby[step]; });
        std::vector<std::ptrdiff_t> floors;
        const auto apart = static_cast<std::ptrdiff_t>(FLOOR_HEIGHT / STEP);
        for (const std::ptrdiff_t step : byArea) {
            if (floors.size() == MOST_FLOORS ||
                (!floors.empty() && nearby[step] < std::max(LEAST_AREA, total * LEAST_PART))) {
                break;
            }
            if (std::ranges::all_of(
                    floors, [&](const std::ptrdiff_t floor) { return std::abs(floor - step) >= apart; })) {
                floors.push_back(step);
            }
        }
        std::ranges::sort(floors);
        Heights heights;
        const auto height = [lowest](const std::ptrdiff_t step) { return lowest + static_cast<float>(step) * STEP; };
        for (size_t index = 0; index < floors.size(); ++index) {
            heights.floors.push_back(height(floors[index]));
            if (index == 0) {
                continue;
            }
            // A floor starts where there is the least between it and the one below, as near to it as that is.
            std::ptrdiff_t start = floors[index] - static_cast<std::ptrdiff_t>(BELOW_FLOOR / STEP);
            for (std::ptrdiff_t step = start;
                step >= floors[index - 1] + static_cast<std::ptrdiff_t>(ABOVE_FLOOR / STEP); --step) {
                if (areas[step] < areas[start]) {
                    start = step;
                }
            }
            heights.starts.push_back(height(start));
        }
        return heights;
    }

    // The UICB of a control without pins of its own, as those of HITMAN 3's maps are.
    std::vector<unsigned char> controlBlueprint() {
        std::vector<unsigned char> data{'B', 'I', 'N', '1', 0, 8, 1, 0, 0, 0, 0, 0x3e, 0, 0, 0, 0};
        const auto number = [&data](const uint32_t value) {
            for (int byte = 0; byte < 4; ++byte) {
                data.push_back(static_cast<unsigned char>(value >> (8 * byte)));
            }
        };
        for (int index = 0; index < 6; ++index) {
            number(0xffffffff);
        }
        for (const uint32_t value : {0x34u, 0u, 0x3eu, 0u, 0x3eu, 0u, 0x0au, 0u, 0x100u, 0xa5ed0000u, 0x1c12ebu,
                 0x60000u, 0u, 0x80000u, 0x100000u, 0x180000u, 0x200000u, 0x280000u}) {
            number(value);
        }
        data.insert(data.end(), {0, 0});
        return data;
    }

    Json::Entity volumeOf(const std::string& id, const std::string& name, const GlacierMap::Box& box) {
        const glm::vec3 centre = (box.low + box.high) * 0.5f;
        const glm::vec3 size = box.high - box.low;
        Json::Entity volume;
        volume.id = id;
        volume.name = name;
        volume.position = {centre.x, centre.y, centre.z};
        volume.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        volume.scale = {"SVector3", {size.x, size.y, size.z}};
        return volume;
    }
} // namespace

namespace GlacierMap {
    std::optional<Map> mapOf(const std::string& brickName, const std::vector<NavMeshTriangles::Triangle>& triangles) {
        glm::vec3 low(std::numeric_limits<float>::max());
        glm::vec3 high(std::numeric_limits<float>::lowest());
        for (const NavMeshTriangles::Triangle& triangle : triangles) {
            for (const glm::vec3& corner : triangle.corners) {
                low = glm::min(low, corner);
                high = glm::max(high, corner);
            }
        }
        if (triangles.empty() || !std::isfinite(low.z) || !std::isfinite(high.z)) {
            return std::nullopt;
        }
        std::vector<float> areas(static_cast<size_t>((high.z - low.z) / STEP) + 1);
        for (const NavMeshTriangles::Triangle& triangle : triangles) {
            if (triangle.isStairs) {
                continue;
            }
            const auto& [a, b, c] = triangle.corners;
            const float area = std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5f;
            const float height = (a.z + b.z + c.z) / 3.0f;
            areas[std::min(areas.size() - 1, static_cast<size_t>((height - low.z) / STEP))] += area;
        }
        const Heights heights = heightsOf(areas, low.z);

        Map map;
        const std::string file = GlacierBrick::fileName(brickName);
        const std::string folder = "[assembly:/_pro/scenes/navkit/" + file + "/maps/";
        map.package = "navkit_" + file;
        const std::string movie = folder + map.package + ".swf";
        map.gfxf = movie + "].pc_swf";
        const glm::vec2 corner = glm::vec2(low) - MARGIN;
        const glm::vec2 otherCorner = glm::vec2(high) + MARGIN;
        map.background = {glm::vec3(corner, low.z - 30.0f), glm::vec3(otherCorner, low.z - 28.0f)};
        for (size_t index = 0; index < heights.floors.size(); ++index) {
            const float bottom = index == 0 ? low.z - 2.0f : heights.starts[index - 1];
            const float top = index + 1 == heights.floors.size() ? high.z + 4.0f : heights.starts[index];
            char number[8];
            std::snprintf(number, sizeof(number), "%02zu", index % 100);
            map.floors.push_back(
                {{glm::vec3(corner, bottom), glm::vec3(otherCorner, top)}, std::string("SLICE_") + number,
                    map.package + ".SLICE_" + number, movie + "?/" + map.package + ".slice_" + number + ".uic]"});
        }
        return map;
    }

    Spaces spacesOf(const Map& map) {
        Spaces spaces;
        const auto add = [&spaces](const std::string& name, const Box& box) {
            const std::string volume = "volume_" + name;
            spaces.volumeBoxes.push_back(volumeOf(volume, "VolumeBox_" + name, box));
            spaces.configs.emplace_back("space_" + name, "MapSpaceConfig_" + name,
                Json::Inclusions{"TArray<SEntityTemplateReference>", {volume}});
        };
        add("Background", map.background);
        for (const Floor& floor : map.floors) {
            add(floor.layer, floor.box);
            spaces.controls.emplace_back("control_" + floor.layer, floor.layer, floor.className);
        }
        return spaces;
    }

    std::string controlFactory(const Floor& floor) {
        return "[assembly:/templates/aspectdummy.aspect](" + floor.controlPath +
            ".entitytype,[modules:/zuicontrollayoutlegacyaspect.class].entitytype)";
    }

    std::vector<Resource> resourcesOf(const Map& map) {
        std::vector<Resource> resources;
        for (const Floor& floor : map.floors) {
            const std::string type = floor.controlPath + ".pc_entitytype";
            const std::string blueprint = floor.controlPath + ".pc_entityblueprint";
            const std::string aspect = controlFactory(floor);
            resources.push_back({type, "UICT", {}, {{"002C4526CC9753E6", "1F"}, {blueprint, "1F"}}});
            resources.push_back({blueprint, "UICB", controlBlueprint(), {{"00578D925459143F", "1F"}}});
            // The indices of the aspects among the references, and of the blueprint after them.
            resources.push_back({aspect + ".pc_entitytype", "ASET", {0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0},
                {{type, "1F"}, {"002F0C25E6E34D14", "1F"}, {aspect + ".pc_entityblueprint", "1F"}}});
            resources.push_back({aspect + ".pc_entityblueprint", "ASEB", {0, 0, 0, 0, 1, 0, 0, 0},
                {{blueprint, "1F"}, {"00B388AB33E1DAC0", "1F"}}});
        }
        return resources;
    }
} // namespace GlacierMap
