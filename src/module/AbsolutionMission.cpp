#include "../../include/NavKit/module/AbsolutionMission.h"

#include "../../extern/simdjson/simdjson.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/module/GameConnection.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Scene.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace {
    using simdjson::SUCCESS;

    std::string readText(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            throw std::runtime_error("could not read '" + file.string() + "'");
        }
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    void writeText(const std::filesystem::path& file, const std::string& text) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            throw std::runtime_error("could not write '" + file.string() + "'");
        }
    }

    std::array<double, 4> readNumbers(simdjson::dom::element object) {
        std::array<double, 4> numbers{};
        constexpr std::array<const char*, 4> names{"x", "y", "z", "w"};
        for (size_t i = 0; i < names.size(); ++i) {
            (void)object[names[i]].get(numbers[i]);
        }
        return numbers;
    }

    struct Placement {
        std::array<double, 4> position{};
        std::array<double, 4> rotation{};
        std::array<double, 4> scale{};

        /// Whether the same mesh is in the same place in both, within a centimetre and about half a degree.
        [[nodiscard]] bool matches(const Placement& other) const {
            double turn = 0.0;
            for (size_t i = 0; i < 4; ++i) {
                if (std::abs(position[i] - other.position[i]) > 0.01 || std::abs(scale[i] - other.scale[i]) > 0.001) {
                    return false;
                }
                turn += rotation[i] * other.rotation[i];
            }
            return std::abs(turn) > 0.99999;
        }
    };

    struct MergedMesh {
        std::string json;
        bool collides = true;
        bool visible = true;
    };

    /// Turns the mesh's own flag @p name, which is false, to true. A string can't hold this text unescaped.
    void setFlag(std::string& json, const std::string& name) {
        const std::string unset = "\"" + name + "\":false";
        if (const size_t at = json.find(unset); at != std::string::npos) {
            json.replace(at, unset.size(), "\"" + name + "\":true");
        }
    }

    class SceneMerger {
    public:
        void add(const std::string& scene) {
            simdjson::dom::parser parser;
            simdjson::dom::object fields;
            if (parser.parse(scene).get(fields) != SUCCESS) {
                throw std::runtime_error("the scene of a part of the mission is not complete");
            }
            // A crowd names the boxes and spheres of its scene by their index, which is another one in the mission.
            std::optional<simdjson::dom::array> crowds;
            std::vector<size_t> boxes;
            std::vector<size_t> spheres;
            for (const auto [key, value] : fields) {
                const std::string name(key);
                if (!lists.contains(name) && !values.contains(name)) {
                    order.push_back(name);
                }
                simdjson::dom::array elements;
                if (value.get(elements) != SUCCESS) {
                    values.try_emplace(name, simdjson::minify(value));
                } else if (name == "meshes") {
                    lists[name];
                    addMeshes(elements);
                } else if (name == "volumeBoxes") {
                    boxes = addElements(name, elements);
                } else if (name == "volumeSpheres") {
                    spheres = addElements(name, elements);
                } else if (name == "crowds") {
                    crowds = elements;
                } else {
                    addElements(name, elements);
                }
            }
            if (crowds) {
                addElements("crowds", *crowds, [&](const simdjson::dom::element crowd) {
                    return withVolumes(simdjson::minify(crowd), boxes, spheres);
                });
            }
        }

        AbsolutionMission::Merged finish(const std::vector<std::string>& seedPoints) {
            if (!lists.contains("pfSeedPoints") && !seedPoints.empty()) {
                order.emplace_back("pfSeedPoints");
            }
            auto& seeds = lists["pfSeedPoints"];
            seeds.insert(seeds.end(), seedPoints.begin(), seedPoints.end());
            auto& meshList = lists["meshes"];
            for (MergedMesh& mesh : meshes) {
                meshList.push_back(std::move(mesh.json));
            }
            AbsolutionMission::Merged merged;
            merged.meshes = meshes.size();
            merged.duplicates = duplicates;
            for (const std::string& name : order) {
                merged.json += (merged.json.empty() ? "{\"" : ",\"") + name + "\":";
                if (const auto value = values.find(name); value != values.end()) {
                    merged.json += value->second;
                    continue;
                }
                merged.json += '[';
                for (size_t i = 0; i < lists[name].size(); ++i) {
                    merged.json += (i == 0 ? "" : ",") + lists[name][i];
                }
                merged.json += ']';
            }
            merged.json += '}';
            return merged;
        }

    private:
        void addMeshes(const simdjson::dom::array elements) {
            for (const simdjson::dom::element element : elements) {
                std::string_view prim;
                std::string_view id;
                (void)element["primHash"].get(prim);
                (void)element["entity"]["id"].get(id);
                bool collides = true;
                bool visible = true;
                (void)element["hasCollision"].get(collides);
                (void)element["visible"].get(visible);
                Placement placement;
                if (simdjson::dom::element entity; element["entity"].get(entity) == SUCCESS) {
                    simdjson::dom::element part;
                    if (entity["position"].get(part) == SUCCESS) {
                        placement.position = readNumbers(part);
                    }
                    if (entity["rotation"].get(part) == SUCCESS) {
                        placement.rotation = readNumbers(part);
                    }
                    if (entity["scale"]["data"].get(part) == SUCCESS) {
                        placement.scale = readNumbers(part);
                    }
                }

                // An entity has the same place in the entity tree in each part, also when it has moved.
                std::optional<std::string> entityKey;
                if (uint64_t treeIndex = 0; element["treeIndex"].get(treeIndex) == SUCCESS) {
                    entityKey = std::to_string(treeIndex) + " " + std::string(id);
                }
                auto& placed = meshesByPrim[std::string(prim)];
                std::optional<size_t> existing;
                if (entityKey) {
                    if (const auto found = meshesByEntity.find(*entityKey); found != meshesByEntity.end()) {
                        existing = found->second;
                    }
                }
                for (size_t i = 0; !existing && i < placed.size(); ++i) {
                    if (placed[i].first.matches(placement)) {
                        existing = placed[i].second;
                    }
                }
                if (existing) {
                    ++duplicates;
                    MergedMesh& mesh = meshes[*existing];
                    if (collides && !mesh.collides) {
                        setFlag(mesh.json, "hasCollision");
                        mesh.collides = true;
                    }
                    if (visible && !mesh.visible) {
                        setFlag(mesh.json, "visible");
                        mesh.visible = true;
                    }
                } else {
                    existing = meshes.size();
                    meshes.push_back({simdjson::minify(element), collides, visible});
                    placed.emplace_back(placement, *existing);
                }
                if (entityKey) {
                    meshesByEntity.try_emplace(*entityKey, *existing);
                }
            }
        }

        /// @p crowd, whose boxes and spheres are now at the indices that @p boxes and @p spheres have for them.
        static std::string withVolumes(
            const std::string& crowdJson, const std::vector<size_t>& boxes, const std::vector<size_t>& spheres) {
            simdjson::ondemand::parser parser;
            const simdjson::padded_string json(crowdJson);
            simdjson::ondemand::document document = parser.iterate(json);
            Json::Crowd crowd;
            crowd.readJson(document.get_object().value());
            const auto move = [](std::vector<size_t>& indices, const std::vector<size_t>& moved) {
                std::erase_if(indices, [&](const size_t index) { return index >= moved.size(); });
                for (size_t& index : indices) {
                    index = moved[index];
                }
            };
            for (std::vector<size_t>* indices : {&crowd.exclusionBoxIndices, &crowd.inclusionBoxIndices,
                     &crowd.panicOnlyBoxIndices, &crowd.flowBoxIndices, &crowd.flowBoxTwoWayIndices}) {
                move(*indices, boxes);
            }
            move(crowd.exclusionSphereIndices, spheres);
            std::ostringstream out;
            crowd.writeJson(out);
            return out.str();
        }

        static std::string minified(const simdjson::dom::element element) {
            return simdjson::minify(element);
        }

        /// Adds the elements that no scene before had, by their IDs, which a scene can have more than once, as
        /// @p toJson writes them. Returns where each of them is in the mission's list.
        std::vector<size_t> addElements(const std::string& name, const simdjson::dom::array elements,
            const std::function<std::string(simdjson::dom::element)>& toJson = minified) {
            auto& list = lists[name];
            std::vector<size_t> indices;
            std::map<std::string, size_t> seen;
            for (const simdjson::dom::element element : elements) {
                std::string_view id;
                std::string_view elementName;
                (void)element["id"].get(id);
                (void)element["name"].get(elementName);
                std::string key = name + " " + std::string(id) + " " + std::string(elementName);
                key += " " + std::to_string(seen[key]++);
                bool visible = true;
                (void)element["properties"]["m_bVisible"]["data"].get(visible);
                const auto [found, added] = elementsByKey.try_emplace(key, list.size(), visible);
                indices.push_back(found->second.first);
                if (added) {
                    list.push_back(toJson(element));
                } else if (visible && !found->second.second) {
                    // A light that only a later part turns on.
                    list[found->second.first] = toJson(element);
                    found->second.second = true;
                }
            }
            return indices;
        }

        std::vector<std::string> order;
        std::map<std::string, std::string> values;
        std::map<std::string, std::vector<std::string>> lists;
        std::map<std::string, std::pair<size_t, bool>> elementsByKey;
        std::vector<MergedMesh> meshes;
        std::unordered_map<std::string, size_t> meshesByEntity;
        std::unordered_map<std::string, std::vector<std::pair<Placement, size_t>>> meshesByPrim;
        size_t duplicates = 0;
    };

    size_t countMeshes(const std::string& scene) {
        simdjson::dom::parser parser;
        simdjson::dom::array meshes;
        if (parser.parse(scene)["meshes"].get(meshes) != SUCCESS) {
            throw std::runtime_error("the scene that the game sent is not complete");
        }
        return static_cast<size_t>(std::distance(meshes.begin(), meshes.end()));
    }

    class MissionExtractor {
    public:
        MissionExtractor(const GameConnection& game, const std::function<void()>& throwIfCancelled) :
            game(game), throwIfCancelled(throwIfCancelled) {}

        AbsolutionMission::Merged run() {
            const AbsolutionMission::Status status = waitForPart(std::nullopt);
            if (status.parts.empty()) {
                throw std::runtime_error("the game has no checkpoints in " + status.scene);
            }
            const std::vector<AbsolutionMission::Part> parts = AbsolutionMission::partsToExtract(status.parts);
            Logger::log(NK_INFO, "Extracting %zu of the %zu parts of %s.", parts.size(), status.parts.size(),
                status.scene.c_str());
            std::vector<std::string> scenes;
            std::vector<std::string> seedPoints;
            int current = status.currentPart;
            for (const AbsolutionMission::Part& part : parts) {
                Logger::log(NK_INFO, "Part %zu of %zu: %s.", scenes.size() + 1, parts.size(), part.name.c_str());
                if (part.index != current) {
                    send(R"({"type":"startMissionPart","part":)" + std::to_string(part.index) + "}");
                    if (waitForPart(part.index).scene != status.scene) {
                        throw std::runtime_error("the game left the mission");
                    }
                    current = part.index;
                }
                scenes.push_back(extractPart());
                seedPoints.insert(seedPoints.end(), part.seedPoints.begin(), part.seedPoints.end());
            }
            AbsolutionMission::Merged merged = AbsolutionMission::mergeScenes(scenes, seedPoints);
            writeText(sceneFile(), merged.json);
            Logger::log(NK_INFO, "The mission has %zu meshes; left out %zu that more than one entity or part has.",
                merged.meshes, merged.duplicates);
            return merged;
        }

    private:
        static std::filesystem::path sceneFile() {
            return std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / Scene::OUTPUT_SCENE_FILE_NAME;
        }

        void send(const std::string& message) const {
            if (game.sendMessage(message) != 0) {
                throw std::runtime_error("the game closed, or its NavKitSDKMod connection did");
            }
        }

        /// Passes on NavKitSDKMod's messages for @p duration, or until @p onMessage returns true.
        void listen(
            const std::chrono::milliseconds duration, const std::function<bool(const std::string&)>& onMessage) const {
            const auto end = std::chrono::steady_clock::now() + duration;
            bool done = false;
            while (!done && std::chrono::steady_clock::now() < end) {
                if (throwIfCancelled) {
                    throwIfCancelled();
                }
                if (game.pollMessages(std::chrono::milliseconds(100),
                        [&](const std::string& message) { done = onMessage(message) || done; }) != 0) {
                    throw std::runtime_error("the game closed, or its NavKitSDKMod connection did");
                }
            }
        }

        /// Waits until part @p part of the mission has started, or whichever is loading.
        AbsolutionMission::Status waitForPart(const std::optional<int> part) const {
            static std::atomic<int> nextMessageId = 1;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
            std::string problem = "the game did not answer";
            while (std::chrono::steady_clock::now() < deadline) {
                const std::string id = "\"msgId\":" + std::to_string(nextMessageId++) + ",";
                send("{" + id + R"("type":"getMissionParts"})");
                std::optional<AbsolutionMission::Status> status;
                listen(std::chrono::seconds(20), [&](const std::string& message) {
                    if (message.find("Unknown NavKitSDKMod message type") != std::string::npos) {
                        throw std::runtime_error("the game's NavKitSDKMod is too old to start a mission's parts");
                    }
                    if (message.starts_with("{" + id + R"("type":"error")")) {
                        problem = message;
                        return true;
                    }
                    status = AbsolutionMission::readStatus(message);
                    return status.has_value();
                });
                if (status && status->started && (!part || status->currentPart == *part)) {
                    return *status;
                }
                if (status) {
                    problem = part ? "the part did not start" : "no mission has started in the game";
                }
                listen(std::chrono::seconds(1), [](const std::string&) { return false; });
            }
            throw std::runtime_error(problem);
        }

        /// Extracts what is loaded, again until it stays the same, as meshes still come in when 47 can already move.
        std::string extractPart() const {
            size_t previous = 0;
            for (int attempt = 0; attempt < 20; ++attempt) {
                listen(std::chrono::seconds(2), [](const std::string&) { return false; });
                writeText(sceneFile(), {});
                if (game.listNavKitSceneEntities() != 0) {
                    throw std::runtime_error("the game did not send the scene");
                }
                std::string scene = readText(sceneFile());
                const size_t meshes = countMeshes(scene);
                if (meshes > 0 && std::max(meshes, previous) - std::min(meshes, previous) <= meshes / 200) {
                    Logger::log(NK_INFO, "The part has %zu meshes.", meshes);
                    return scene;
                }
                previous = meshes;
            }
            throw std::runtime_error("the meshes of the part did not stop loading");
        }

        const GameConnection& game;
        const std::function<void()>& throwIfCancelled;
    };
} // namespace

std::optional<AbsolutionMission::Status> AbsolutionMission::readStatus(const std::string& message) {
    simdjson::dom::parser parser;
    simdjson::dom::element document;
    if (message.find(R"("type":"missionParts")") == std::string::npos ||
        parser.parse(message).get(document) != SUCCESS) {
        return std::nullopt;
    }
    Status status;
    std::string_view text;
    if (document["scene"].get(text) == SUCCESS) {
        status.scene = text;
    }
    int64_t number = 0;
    if (document["currentPart"].get(number) == SUCCESS) {
        status.currentPart = static_cast<int>(number);
    }
    (void)document["started"].get(status.started);
    simdjson::dom::array parts;
    (void)document["parts"].get(parts);
    for (const simdjson::dom::element element : parts) {
        Part part;
        if (element["part"].get(number) == SUCCESS) {
            part.index = static_cast<int>(number);
        }
        if (element["name"].get(text) == SUCCESS) {
            part.name = text;
        }
        simdjson::dom::array list;
        if (element["sections"].get(list) == SUCCESS) {
            for (const simdjson::dom::element section : list) {
                if (section.get(text) == SUCCESS) {
                    part.sections.emplace_back(text);
                }
            }
        }
        if (element["seedPoints"].get(list) == SUCCESS) {
            for (const simdjson::dom::element seedPoint : list) {
                part.seedPoints.push_back(simdjson::minify(seedPoint));
            }
        }
        status.parts.push_back(std::move(part));
    }
    return status;
}

std::vector<AbsolutionMission::Part> AbsolutionMission::partsToExtract(const std::vector<Part>& parts) {
    // A section that two parts share can hold meshes that only one of them loads, so a part is only left out when one
    // other part has everything it has.
    std::vector<std::set<std::string>> sections;
    for (const Part& part : parts) {
        sections.emplace_back(part.sections.begin(), part.sections.end());
    }
    const bool anyPlaces = std::ranges::any_of(parts, [](const Part& part) { return !part.seedPoints.empty(); });
    const auto canStart = [&](const Part& part) { return !anyPlaces || !part.seedPoints.empty(); };
    std::vector<Part> wanted;
    for (size_t i = 0; i < parts.size(); ++i) {
        bool covered = !canStart(parts[i]);
        for (size_t other = 0; other < parts.size() && !covered; ++other) {
            covered = other != i && canStart(parts[other]) && std::ranges::includes(sections[other], sections[i]) &&
                (sections[other].size() > sections[i].size() || other < i);
        }
        if (!covered) {
            wanted.push_back(parts[i]);
        }
    }
    return wanted;
}

AbsolutionMission::Merged AbsolutionMission::mergeScenes(
    const std::vector<std::string>& scenes, const std::vector<std::string>& seedPoints) {
    SceneMerger merger;
    for (const std::string& scene : scenes) {
        merger.add(scene);
    }
    return merger.finish(seedPoints);
}

AbsolutionMission::Merged AbsolutionMission::extract(
    const GameConnection& game, const std::function<void()>& throwIfCancelled) {
    return MissionExtractor(game, throwIfCancelled).run();
}
