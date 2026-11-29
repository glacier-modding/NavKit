#include "../../include/NavKit/bulk/MissionList.h"

#include <algorithm>
#include <cstdio>
#include <simdjson.h>
#include <system_error>

namespace NavKit::Bulk {
    namespace {
        std::string jsonString(const std::string& text) {
            std::string quoted = "\"";
            for (const char character : text) {
                switch (character) {
                case '"':
                    quoted += "\\\"";
                    break;
                case '\\':
                    quoted += "\\\\";
                    break;
                case '\n':
                    quoted += "\\n";
                    break;
                case '\r':
                    quoted += "\\r";
                    break;
                case '\t':
                    quoted += "\\t";
                    break;
                default:
                    if (static_cast<unsigned char>(character) < 0x20) {
                        char escaped[8];
                        std::snprintf(escaped, sizeof(escaped), "\\u%04x", character);
                        quoted += escaped;
                    } else {
                        quoted += character;
                    }
                }
            }
            return quoted + "\"";
        }
    } // namespace

    void sortMissionsByScene(std::vector<Mission>& missions) {
        std::ranges::sort(missions,
            [](const Mission& left, const Mission& right) { return toLower(left.scene) < toLower(right.scene); });
    }

    size_t appendToQueue(std::vector<Mission>& queue, const std::vector<Mission>& toAdd) {
        size_t added = 0;
        for (const Mission& mission : toAdd) {
            if (std::ranges::none_of(
                    queue, [&mission](const Mission& queued) { return queued.scene == mission.scene; })) {
                queue.push_back(mission);
                ++added;
            }
        }
        return added;
    }

    void moveQueued(std::vector<Mission>& queue, const std::set<std::string>& selectedScenes, const bool up) {
        const auto selected = [&](const size_t index) { return selectedScenes.contains(queue[index].scene); };
        if (up) {
            for (size_t index = 1; index < queue.size(); ++index) {
                if (selected(index) && !selected(index - 1)) {
                    std::swap(queue[index], queue[index - 1]);
                }
            }
        } else {
            for (size_t index = queue.size(); index-- > 1;) {
                if (selected(index - 1) && !selected(index)) {
                    std::swap(queue[index], queue[index - 1]);
                }
            }
        }
    }

    std::vector<Mission> missionsForQueueArguments(const std::vector<Mission>& missions,
        const std::vector<std::string>& arguments, std::vector<std::string>& unmatched) {
        std::vector<Mission> named;
        for (const std::string& argument : arguments) {
            const std::string filter = toLower(argument);
            std::vector<Mission> matches;
            for (const Mission& mission : missions) {
                const std::string scene = toLower(mission.scene);
                if (scene == filter) {
                    matches = {mission};
                    break;
                }
                if (!filter.empty() && scene.find(filter) != std::string::npos) {
                    matches.push_back(mission);
                }
            }
            if (matches.empty()) {
                unmatched.push_back(argument);
            }
            named.insert(named.end(), matches.begin(), matches.end());
        }
        return named;
    }

    bool isInsideDirectory(const std::filesystem::path& path, const std::filesystem::path& directory) {
        std::error_code error;
        const std::filesystem::path fullPath = std::filesystem::weakly_canonical(path, error);
        const std::filesystem::path fullDirectory = std::filesystem::weakly_canonical(directory, error);
        const std::filesystem::path relative = fullPath.lexically_relative(fullDirectory);
        return !error && !relative.empty() && *relative.begin() != "..";
    }

    std::string writeMissionScanJson(const MissionScan& scan) {
        std::string json = "{\n";
        json += "  \"version\": " + std::to_string(missionScanVersion) + ",\n";
        json += "  \"hitman\": " + jsonString(scan.hitmanDirectory) + ",\n";
        json += "  \"scanned\": " + jsonString(scan.scanned) + ",\n";
        json += "  \"missions\": [";
        for (size_t index = 0; index < scan.scenes.size(); ++index) {
            json += (index == 0 ? "\n    " : ",\n    ") + jsonString(scan.scenes[index]);
        }
        json += scan.scenes.empty() ? "]\n" : "\n  ]\n";
        return json + "}\n";
    }

    std::optional<MissionScan> readMissionScanJson(const std::string& json) {
        const simdjson::padded_string padded(json);
        simdjson::ondemand::parser parser;
        simdjson::ondemand::document document;
        simdjson::ondemand::object root;
        int64_t version = 0;
        std::string_view hitman;
        std::string_view scanned;
        simdjson::ondemand::array scenes;
        if (parser.iterate(padded).get(document) != simdjson::SUCCESS ||
            document.get_object().get(root) != simdjson::SUCCESS ||
            root["version"].get_int64().get(version) != simdjson::SUCCESS || version != missionScanVersion ||
            root["hitman"].get_string().get(hitman) != simdjson::SUCCESS ||
            root["scanned"].get_string().get(scanned) != simdjson::SUCCESS ||
            root["missions"].get_array().get(scenes) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        MissionScan scan{std::string(hitman), std::string(scanned), {}};
        for (auto element : scenes) {
            std::string_view scene;
            if (element.get_string().get(scene) != simdjson::SUCCESS) {
                return std::nullopt;
            }
            if (!scene.empty()) {
                scan.scenes.emplace_back(scene);
            }
        }
        if (scan.scenes.empty()) {
            return std::nullopt;
        }
        return scan;
    }
} // namespace NavKit::Bulk
