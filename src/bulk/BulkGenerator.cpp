#include "../../include/NavKit/bulk/BulkGenerator.h"

#include "../../include/NavKit/bulk/LivePipeline.h"
#include "../../include/NavKit/model/Json.h"
#include "../../include/NavKit/model/VoxelSpace.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/BrickExport.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/ProjectSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/QuickDigest/quickdigest5.hpp"
#include "../../include/navkit-rpkg-lib/navkit-rpkg-lib.h"
#include "../../include/NavKit/util/NavMeshTriangles.h"
#include "../../include/NavKit/util/ScatterData.h"
#include "../../include/NavWeakness/NavWeakness.h"
#include "../../include/NavKit/model/GlbMesh.h"

#include <cstdint>
#include <cstring>
#include <algorithm>
#include <array>
#include <deque>
#include <cctype>
#include <fstream>
#include <future>
#include <iterator>
#include <iomanip>
#include <map>
#include <ranges>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <glm/glm.hpp>
#include <simdjson.h>

namespace NavKit::Bulk {
    using namespace NavKit::LivePipeline;

    namespace {
        /// Collects one message with << and logs it when it goes out of scope.
        class LogStream {
        public:
            explicit LogStream(const LogLevel level) : level(level) {}
            LogStream(const LogStream&) = delete;
            LogStream& operator=(const LogStream&) = delete;

            ~LogStream() {
                if (const std::string message = stream.str(); !message.empty()) {
                    log(level, message);
                }
            }

            template <typename T> LogStream& operator<<(const T& value) {
                stream << value;
                return *this;
            }

        private:
            LogLevel level;
            std::ostringstream stream;
        };

        LogStream info() {
            return LogStream(LogLevel::Info);
        }

        LogStream detail() {
            return LogStream(LogLevel::Detail);
        }

        constexpr const char* smfV3ExecutableName = "Simple Mod Framework.exe";

        /// "chunk19patch3.rpkg" -> "chunk19".
        std::string baseChunk(const std::string& partition) {
            static const std::regex chunkPattern(R"(^(chunk\d+))", std::regex::icase);
            std::smatch match;
            const std::string fileName = std::filesystem::path(partition).filename().string();
            require(std::regex_search(fileName, match, chunkPattern),
                "Could not determine the chunk of RPKG partition '" + partition + "'.");
            return toLower(match[1].str());
        }

        /// The runtime resource ID of an IOI path: the low 56 bits of the first 8 bytes of its lower-case MD5.
        std::string ioiPathHash(const std::string& ioiPath) {
            const std::vector<uint8_t> digest = QuickDigest5::digestString(toLower(ioiPath));
            std::ostringstream hash;
            hash << "00" << std::hex << std::uppercase << std::setfill('0');
            for (size_t i = 1; i < 8; ++i) {
                hash << std::setw(2) << static_cast<int>(digest[i]);
            }
            return hash.str();
        }

        /// "<hash>.<TYPE>" -> IOI path, for the resources in NavKit's hash list.
        const std::map<std::string, std::string>& hashListNames() {
            static const std::map<std::string, std::string> names = [] {
                std::map<std::string, std::string> result;
                const std::filesystem::path hashListPath = resourceFile("hash_list_filtered.txt");
                std::ifstream hashList(hashListPath);
                require(hashList.is_open(), "Could not read " + hashListPath.string() + ".");
                for (std::string line; std::getline(hashList, line);) {
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    if (const size_t comma = line.find(','); comma != std::string::npos) {
                        result[toUpper(line.substr(0, comma))] = line.substr(comma + 1);
                    }
                }
                return result;
            }();
            return names;
        }

        struct VanillaCrmd {
            const SceneResource* resource;
            Crmd::Summary summary;
        };

        /// Picks the official CRMD a generated crowd map replaces. Candidates are the CRMDs referenced by the template
        /// that holds the crowd; among them the one with the same grid size, then the nearest grid origin, wins. When
        /// the crowd's template is unknown, a CRMD only matches with the same grid size and an origin within a metre.
        const SceneResource* matchCrmd(const Json::Crowd& crowd, const Crmd::Summary& generated,
            const std::vector<VanillaCrmd>& vanillaCrmds, const std::set<std::string>& usedHashes) {
            const std::string crowdTblu = crowd.tblu.empty() ? std::string{} : normalizeHash(crowd.tblu);
            const auto sameGrid = [&generated](const VanillaCrmd& candidate) {
                return candidate.summary.cellsX == generated.cellsX && candidate.summary.cellsY == generated.cellsY;
            };
            const auto distance = [&generated](const VanillaCrmd& candidate) {
                return glm::distance(candidate.summary.origin, generated.origin);
            };
            const VanillaCrmd* best = nullptr;
            for (const VanillaCrmd& candidate : vanillaCrmds) {
                if (usedHashes.contains(candidate.resource->hash) || crowdTblu.empty() ||
                    !candidate.resource->ownerTblus.contains(crowdTblu)) {
                    continue;
                }
                if (best == nullptr || (sameGrid(candidate) && !sameGrid(*best)) ||
                    (sameGrid(candidate) == sameGrid(*best) && distance(candidate) < distance(*best))) {
                    best = &candidate;
                }
            }
            if (best != nullptr) {
                return best->resource;
            }
            for (const VanillaCrmd& candidate : vanillaCrmds) {
                if (!usedHashes.contains(candidate.resource->hash) && sameGrid(candidate) &&
                    distance(candidate) < 1.0f && (best == nullptr || distance(candidate) < distance(*best))) {
                    best = &candidate;
                }
            }
            return best == nullptr ? nullptr : best->resource;
        }

        void writeMissionFile(const GenerationOptions& options, const Mission& mission, const SceneResource& resource,
            const std::filesystem::path& source, MissionResult& result, const std::string& crowd = {}) {
            const std::filesystem::path destination = options.contentDirectory /
                contentChunkFolder(options, resource.chunk) / slugify(mission.name) /
                (resource.hash + "." + resource.type);
            std::filesystem::create_directories(destination.parent_path());
            std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing);
            const std::filesystem::path relativePath =
                destination.lexically_relative(options.contentDirectory.parent_path());
            result.files.push_back({resource.hash, resource.type, relativePath, crowd});
            info() << "Wrote " << relativePath.generic_string();
        }

        /// Writes the Simple Mod Framework metadata of a generated resource the game does not have, which SMF needs to
        /// add it: its .meta.json, or its .metadata.json for SMF v3, beside the file in the mission's folder.
        void writeNewResourceMetadata(const GenerationOptions& options, const Mission& mission,
            const SceneResource& resource, const std::string& ioiPath, const std::filesystem::path& source) {
            const std::filesystem::path folder =
                options.contentDirectory / contentChunkFolder(options, resource.chunk) / slugify(mission.name);
            const std::string name = resource.hash + "." + resource.type;
            const bool v3 = !options.smfV3Directory.empty();
            const std::filesystem::path file = folder / (name + (v3 ? ".metadata.json" : ".meta.json"));
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << (v3 ? GlacierBrick::metadataJson(ioiPath, resource.type)
                       : GlacierBrick::metaJson(
                             ioiPath, resource.type, static_cast<size_t>(std::filesystem::file_size(source))));
            out.close();
            require(static_cast<bool>(out), "Could not write " + file.string() + ".");
        }

        void generateCrmds(const GenerationOptions& options, const Mission& mission,
            const std::vector<SceneResource>& resources, const std::map<std::string, std::string>& crmdOwners,
            const std::filesystem::path& workDirectory, MissionResult& result, const PhaseCallback& onPhase) {
            const std::vector<Json::Crowd> crowds = Scene::getInstance().crowds;
            std::vector<const SceneResource*> crmdResources;
            for (const SceneResource& resource : resources) {
                if (resource.type == "CRMD") {
                    crmdResources.push_back(&resource);
                }
            }
            if (crowds.empty() && crmdResources.empty()) {
                info() << "The scene has no crowds.";
                return;
            }
            if (crmdResources.empty()) {
                result.warnings.push_back("The scene has " + std::to_string(crowds.size()) +
                    " crowds but references no CRMD; skipped CRMDs.");
                return;
            }

            Crmd& crmd = Crmd::getInstance();
            std::vector<VanillaCrmd> vanillaCrmds;
            for (const SceneResource* resource : crmdResources) {
                const std::filesystem::path vanillaFile =
                    extractResource(options.hitmanDirectory, resource->hash, "CRMD", workDirectory / "vanilla");
                crmd.clear();
                crmd.loadCrowdMapData(vanillaFile.string(), resource->hash);
                const std::optional<Crmd::Summary> summary = crmd.summary();
                require(summary.has_value(), "Could not load the official CRMD " + resource->hash + ".");
                vanillaCrmds.push_back({resource, *summary});
            }

            std::set<std::string> usedHashes;
            for (size_t index = 0; index < crowds.size(); ++index) {
                const Json::Crowd& crowd = crowds[index];
                if (onPhase) {
                    onPhase(Phase::BuildingCrmd, "Building the CRMD for crowd " + crowd.name);
                }
                crmd.clear();
                const CrowdMapBuilder::Report report = crmd.buildCrmdForCrowd(crowd);
                const std::filesystem::path crmdFile = workDirectory / ("crowd_" + std::to_string(index) + ".crmd");
                crmd.saveCrmd(crmdFile.string(), 0);
                requireNonEmptyFile(crmdFile, "Serialized CRMD");

                crmd.clear();
                crmd.loadCrowdMapData(crmdFile.string(), crowd.name);
                const std::optional<Crmd::Summary> generated = crmd.summary();
                // A bad crowd map keeps the crowd's official CRMD rather than dropping the mission's NAVP and AIRG.
                if (!generated.has_value()) {
                    result.warnings.push_back("The CRMD built for crowd " + crowd.name +
                        " could not be reloaded; the crowd keeps its official CRMD.");
                    continue;
                }
                if (generated->walkableCells == 0) {
                    result.warnings.push_back("The CRMD built for crowd " + crowd.name +
                        " has no walkable cells; the crowd keeps its official CRMD.");
                    continue;
                }
                if (report.walkableCells != generated->walkableCells) {
                    result.warnings.push_back("The reloaded CRMD for crowd " + crowd.name + " has " +
                        std::to_string(generated->walkableCells) + " walkable cells but the built crowd map had " +
                        std::to_string(report.walkableCells) + "; the crowd keeps its official CRMD.");
                    continue;
                }

                const SceneResource* target = matchCrmd(crowd, *generated, vanillaCrmds, usedHashes);
                if (target == nullptr) {
                    result.warnings.push_back(
                        "Could not match crowd " + crowd.name + " to an official CRMD; it was not written.");
                    continue;
                }
                usedHashes.insert(target->hash);
                if (const auto owner = crmdOwners.find(target->hash); owner != crmdOwners.end()) {
                    result.warnings.push_back("CRMD " + target->hash + " for crowd " + crowd.name + " belongs to " +
                        owner->second + "; this mission uses that mission's generated file.");
                    continue;
                }
                const auto vanilla = std::ranges::find_if(
                    vanillaCrmds, [target](const VanillaCrmd& candidate) { return candidate.resource == target; });
                info() << "Crowd " << crowd.name << ": generated " << generated->cellsX << "x" << generated->cellsY
                       << " cells, " << generated->walkableCells << " walkable; official " << target->hash << " has "
                       << vanilla->summary.cellsX << "x" << vanilla->summary.cellsY << " cells, "
                       << vanilla->summary.walkableCells << " walkable.";
                writeMissionFile(options, mission, *target, crmdFile, result, crowd.name);
            }
            for (const SceneResource* resource : crmdResources) {
                if (!usedHashes.contains(resource->hash) && !crmdOwners.contains(resource->hash)) {
                    result.warnings.push_back("No crowd in the scene matched the official CRMD " + resource->hash +
                        "; it keeps the official file.");
                }
            }
        }

        struct BuiltVoxl {
            SceneResource resource; // with no chunk for a new VOXL, which goes in the scene's
            std::filesystem::path file;
            // For a new VOXL, which Simple Mod Framework needs them for; empty for one replacing the game's.
            std::filesystem::path metaFile;
            std::filesystem::path metadataFile;
            // The ZVoxelSpaceEntity it was built for.
            std::string entityId;
        };

        /// Builds the VOXL of each of the scene's voxel spaces from the scene's GLB, and checks that it reads back the
        /// same. One the game has a VOXL for replaces it, and one that a mod adds gets a new VOXL, named after the
        /// scene and the entity as the game names its own. A voxel space whose VOXL can't be built keeps the official
        /// one.
        std::vector<BuiltVoxl> buildVoxls(const GenerationOptions& options, const Mission& mission,
            const std::filesystem::path& workDirectory, MissionResult& result) {
            std::vector<BuiltVoxl> built;
            const std::vector<Json::VoxelSpace> voxelSpaces = Scene::getInstance().voxelSpaces;
            if (voxelSpaces.empty()) {
                info() << "The scene has no voxel spaces.";
                return built;
            }
            GlbMesh mesh;
            require(mesh.load((workDirectory / "output.glb").string()), "Could not read the GLB.");
            const std::vector<std::array<glm::vec3, 3>> triangles = Voxl::glbTriangles(mesh);
            const std::filesystem::path folder = workDirectory / "voxl";
            std::filesystem::create_directories(folder);
            for (const Json::VoxelSpace& voxelSpace : voxelSpaces) {
                throwIfCancelled();
                const std::string name = voxelSpace.name.empty() ? voxelSpace.id : voxelSpace.name;
                const std::string newPath = VoxelSpace::voxlPath(mission.scene, voxelSpace.name);
                const std::string newHash = newPath.empty() ? std::string() : ScatterData::pathHash(newPath);
                const std::string linkedHash =
                    voxelSpace.voxelData.empty() ? std::string() : normalizeHash(voxelSpace.voxelData);
                const std::optional<ResourceInfo> resource =
                    linkedHash.empty() ? std::nullopt : getResourceInfo(linkedHash);
                // A voxel space with no VOXL in the game is one that a mod adds.
                const bool isNew = !resource.has_value();
                if (isNew && newPath.empty()) {
                    result.warnings.push_back("Voxel space " + name +
                        " has no VOXL in the game, and no name to name a "
                        "new one by; none was generated.");
                    continue;
                }
                if (isNew && !linkedHash.empty() && linkedHash != newHash) {
                    result.warnings.push_back("Voxel space " + name + " uses VOXL " + linkedHash +
                        ", which is not in the RPKG files and is not the one NavKit names it by, " + newPath + " (" +
                        newHash + "); none was generated.");
                    continue;
                }
                const std::string hash = isNew ? newHash : linkedHash;
                try {
                    const VoxelSpace::Placement placement = Voxl::placementOf(voxelSpace);
                    const glm::uvec3 size = placement.gridSize();
                    require(static_cast<size_t>(size.x) * size.y * size.z <= VoxelSpace::maximumGridVoxels,
                        "Its box has too many voxels to build.");
                    VoxelSpace::Grid grid(size);
                    VoxelSpace::voxelize(grid, VoxelSpace::trianglesInVoxels(triangles, placement));
                    const VoxelSpace::Data data = VoxelSpace::build(grid);
                    const std::filesystem::path file = folder / (hash + ".VOXL");
                    VoxelSpace::writeFile(data, file);
                    require(VoxelSpace::readFile(file) == data, "The written VOXL reads back differently.");
                    const VoxelSpace::Summary summary = VoxelSpace::summarize(data);
                    info() << "Built " << (isNew ? "new " : "") << "VOXL " << hash << " of voxel space " << name << ": "
                           << size.x << "x" << size.y << "x" << size.z << " voxels of " << placement.voxelSize << " m, "
                           << summary.nodes << " nodes, " << summary.leaves << " leaves, " << summary.neighbours
                           << " neighbours";
                    if (isNew) {
                        const std::filesystem::path metaFile = folder / (hash + ".VOXL.meta.json");
                        const std::filesystem::path metadataFile = folder / (hash + ".VOXL.metadata.json");
                        const uintmax_t fileSize = std::filesystem::file_size(file);
                        std::ofstream(metaFile, std::ios::binary)
                            << VoxelSpace::metaJson(newPath, hash, static_cast<size_t>(fileSize));
                        std::ofstream(metadataFile, std::ios::binary) << VoxelSpace::metadataJson(newPath);
                        info() << "  It is a new VOXL, " << newPath << ".";
                        if (linkedHash.empty()) {
                            result.warnings.push_back("Set m_pVoxelDataResource of voxel space " + name + " to " +
                                newPath + " (" + hash + ").");
                        }
                        built.push_back({{hash, "VOXL", {}, {}}, file, metaFile, metadataFile, voxelSpace.id});
                        continue;
                    }
                    try {
                        const VoxelSpace::Data official = VoxelSpace::readFile(
                            extractResource(options.hitmanDirectory, hash, "VOXL", workDirectory / "vanilla"));
                        const VoxelSpace::Summary officialSummary = VoxelSpace::summarize(official);
                        const VoxelSpace::GridComparison comparison = VoxelSpace::compare(
                            VoxelSpace::gridFromData(official, size), VoxelSpace::gridFromData(data, size));
                        info() << "  Compared with the official VOXL (" << officialSummary.nodes << " nodes, "
                               << officialSummary.leaves << " leaves, " << officialSummary.neighbours
                               << " neighbours): " << std::fixed << std::setprecision(1)
                               << comparison.agreement() * 100.0 << "% of the voxels agree, and "
                               << comparison.freeOverlap() * 100.0 << "% of the free air is free in both.";
                    } catch (const std::exception& error) {
                        detail() << "  Could not read the official VOXL to compare: " << error.what();
                    }
                    built.push_back({{hash, "VOXL", baseChunk(resource->partition), {}}, file, {}, {}, voxelSpace.id});
                } catch (const std::exception& error) {
                    result.warnings.push_back("Could not build the VOXL of voxel space " + name + ": " + error.what() +
                        (isNew ? " It gets no VOXL." : " It keeps the official VOXL."));
                }
            }
            return built;
        }

        const std::map<std::string, std::string> locationNames = {{"ancestral", "Dartmoor"}, {"bangkok", "Bangkok"},
            {"caged", "Siberia (sniper)"}, {"coastaltown", "Sapienza"}, {"colombia", "Santa Fortuna"},
            {"colorado", "Colorado"}, {"colorado_2", "Colorado"}, {"edgy", "Berlin"}, {"elegant", "Mendoza"},
            {"golden", "Dubai"}, {"greedy", "New York"}, {"hawk", "Himmelstein (sniper)"}, {"hokkaido", "Hokkaido"},
            {"marrakesh", "Marrakesh"}, {"miami", "Miami"}, {"mumbai", "Mumbai"}, {"opulent", "Haven Island"},
            {"paris", "Paris"}, {"rocky", "Ambrose Island"}, {"salty", "Hantu Port (sniper)"}, {"sheep", "Hawke's Bay"},
            {"skunk", "Whittleton Creek"}, {"snug", "Safehouse"}, {"theark", "Isle of Sgail"},
            {"thefacility", "ICA Facility"}, {"trapped", "Carpathian Mountains"}, {"wet", "Chongqing"}};

        /// Story missions, by scene, with the names the NavKit Demo Mod uses.
        const std::map<std::string, std::string> storyMissionNames = {
            {"thefacility/_scene_mission_polarbear_intro_firsttime", "Arrival"},
            {"thefacility/_scene_mission_polarbear_module_002", "Guided Training"},
            {"thefacility/_scene_mission_polarbear_module_002_b", "Freeform Training"},
            {"thefacility/_scene_mission_polarbear_module_005", "The Final Test"},
            {"paris/_scene_fashionshowhit_01", "The Showstopper"}, {"coastaltown/mission01", "World of Tomorrow"},
            {"marrakesh/_scene_mission_spider", "A Gilded Cage"}, {"bangkok/_scene_mission_tiger", "Club 27"},
            {"colorado_2/_scene_mission_bull", "Freedom Fighters"},
            {"hokkaido/_scene_mission_snowcrane", "Situs Inversus"}, {"sheep/scene_sheep", "Nightcall"},
            {"miami/scene_flamingo", "The Finish Line"}, {"colombia/scene_hippo", "Three-Headed Serpent"},
            {"mumbai/scene_mongoose", "Chasing a Ghost"}, {"skunk/scene_skunk", "Another Life"},
            {"theark/scene_magpie", "The Ark Society"},
            {"greedy/mission_raccoon/scene_raccoon_basic", "Golden Handshake"},
            {"opulent/mission_stingray/scene_stingray_basic", "The Last Resort"},
            {"golden/mission_gecko/scene_gecko_basic", "On Top of the World"},
            {"ancestral/scene_bulldog", "Death in the Family"}, {"edgy/mission_fox/scene_fox_basic", "Apex Predator"},
            {"elegant/scene_llama", "The Farewell"}};

        /// Scenes whose NAVP and AIRG are named after another scene, so they cannot be found from the hash list.
        const std::array extraMissionScenes{
            "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_intro_firsttime.entity"};
    } // namespace

    std::string toLower(std::string value) {
        std::ranges::transform(value, value.begin(), [](const unsigned char c) { return std::tolower(c); });
        return value;
    }

    std::filesystem::path withoutTrailingSeparator(const std::filesystem::path& path) {
        std::filesystem::path normal = path.lexically_normal();
        // "C:/Mods/content/" has an empty file name; its folder is its parent. A root such as "C:/" stays.
        if (!normal.has_filename() && normal.has_relative_path()) {
            normal = normal.parent_path();
        }
        return normal;
    }

    std::string toUpper(std::string value) {
        std::ranges::transform(value, value.begin(), [](const unsigned char c) { return std::toupper(c); });
        return value;
    }

    std::string slugify(const std::string& value) {
        std::string slug;
        for (const unsigned char c : value) {
            if (std::isalnum(c)) {
                slug += static_cast<char>(std::tolower(c));
            } else if (!slug.empty() && slug.back() != '-') {
                slug += '-';
            }
        }
        while (!slug.empty() && slug.back() == '-') {
            slug.pop_back();
        }
        return slug.empty() ? "mission" : slug;
    }

    std::string normalizeHash(std::string hash) {
        hash = toUpper(std::move(hash));
        if (hash.size() < 16) {
            hash.insert(0, 16 - hash.size(), '0');
        }
        return hash;
    }

    std::string sceneTempHash(const std::string& scenePath) {
        return ioiPathHash("[" + scenePath + "].pc_entitytemplate");
    }

    std::vector<char> readBinaryFile(const std::filesystem::path& path) {
        std::ifstream stream(path, std::ios::binary);
        require(stream.is_open(), "Could not open " + path.string() + ".");
        return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    }

    std::optional<ResourceInfo> getResourceInfo(const std::string& hash) {
        char* jsonText = get_resource_info_json(hash.c_str(), Rpkg::partitionManager, Logger::rustLogCallback);
        if (jsonText == nullptr) {
            return std::nullopt;
        }
        const simdjson::padded_string json(std::string_view{jsonText});
        free_string(jsonText);
        simdjson::ondemand::parser parser;
        simdjson::ondemand::document document = parser.iterate(json);
        ResourceInfo info;
        info.hash = std::string(std::string_view(document["hash"].get_string()));
        info.type = std::string(std::string_view(document["type"].get_string()));
        info.partition = std::string(std::string_view(document["partition"].get_string()));
        for (simdjson::ondemand::object reference : document["references"].get_array()) {
            info.references.push_back({std::string(std::string_view(reference["hash"].get_string())),
                std::string(std::string_view(reference["type"].get_string()))});
        }
        return info;
    }

    std::vector<SceneResource> findSceneResources(const std::string& sceneHash) {
        std::map<std::string, SceneResource> resources;
        std::set<std::string> visited{sceneHash};
        std::deque<std::string> pending{sceneHash};
        size_t templateCount = 0;
        while (!pending.empty()) {
            const std::string hash = pending.front();
            pending.pop_front();
            const std::optional<ResourceInfo> info = getResourceInfo(hash);
            if (!info) {
                require(hash != sceneHash,
                    "The scene's entity template " + hash +
                        " is not in the game's RPKGs. For a brand-new mission, deploy the mod that adds it first.");
                continue;
            }
            ++templateCount;
            std::set<std::string> templateTblus;
            for (const ResourceReference& reference : info->references) {
                if (reference.type == "TBLU") {
                    templateTblus.insert(normalizeHash(reference.hash));
                }
            }
            for (const ResourceReference& reference : info->references) {
                if (reference.type == "TEMP") {
                    if (visited.insert(reference.hash).second) {
                        pending.push_back(reference.hash);
                    }
                } else if (reference.type == "NAVP" || reference.type == "AIRG" || reference.type == "CRMD" ||
                    reference.type == "GFXF") {
                    const std::string resourceHash = normalizeHash(reference.hash);
                    auto [it, inserted] = resources.try_emplace(resourceHash);
                    SceneResource& resource = it->second;
                    if (inserted) {
                        resource.hash = resourceHash;
                        resource.type = reference.type;
                        // A brand-new mission may reference resources that no mod has added yet.
                        if (const std::optional<ResourceInfo> resourceInfo = getResourceInfo(reference.hash)) {
                            resource.chunk = baseChunk(resourceInfo->partition);
                        } else {
                            resource.inGame = false;
                            detail() << "  " << reference.type << " " << resourceHash << ", referenced by template "
                                     << hash << ", is not in the game's RPKGs.";
                        }
                    }
                    if (reference.type == "CRMD") {
                        resource.ownerTblus.insert(templateTblus.begin(), templateTblus.end());
                    }
                }
            }
        }
        detail() << "Walked " << templateCount << " entity templates of the scene.";
        std::vector<SceneResource> result;
        for (auto& resource : resources | std::views::values) {
            result.push_back(std::move(resource));
        }
        return result;
    }

    std::string namedScene(const SceneResource& resource) {
        std::string path;
        if (const auto it = hashListNames().find(resource.hash + "." + resource.type); it != hashListNames().end()) {
            path = it->second;
        }
        const size_t end = path.find(']');
        if (path.empty() || path.front() != '[' || end == std::string::npos) {
            return {};
        }
        std::string scene = path.substr(1, end - 1);
        if (const size_t extension = scene.rfind('.'); extension != std::string::npos) {
            scene.resize(extension);
        }
        if (resource.type == "AIRG" && scene.ends_with("_scene")) {
            scene.resize(scene.size() - std::string_view("_scene").size());
        }
        if (resource.type == "GFXF") {
            // A scene's map is <location>/maps/<scene>/<scene>.swf; other maps, such as a location's, name no scene.
            static const std::regex mapPath(R"(^(.*)/maps/([^/]+)/\2$)", std::regex::icase);
            std::smatch match;
            if (!std::regex_match(scene, match, mapPath)) {
                return {};
            }
            scene = match[1].str() + "/" + match[2].str();
        }
        return toLower(scene + ".entity");
    }

    std::vector<DiscoveredMission> discoverMissions(
        std::set<std::string>* claimed, const std::function<void(size_t done, size_t total)>& progress) {
        static const std::regex resourcePath(
            R"(^\[(assembly:/_pro/scenes/missions/.+)\.(navp|airg)\]\.pc_(navp|airg)$)", std::regex::icase);
        std::set<std::string> candidates(extraMissionScenes.begin(), extraMissionScenes.end());
        for (const auto& [key, path] : hashListNames()) {
            const bool airg = key.ends_with(".AIRG");
            if (!airg && !key.ends_with(".NAVP")) {
                continue;
            }
            std::smatch match;
            if (!std::regex_match(path, match, resourcePath)) {
                continue;
            }
            std::string scene = match[1].str();
            if (airg && scene.ends_with("_scene")) {
                scene.resize(scene.size() - std::string_view("_scene").size());
            }
            candidates.insert(scene + ".entity");
        }

        std::vector<DiscoveredMission> missions;
        size_t done = 0;
        for (const std::string& scene : candidates) {
            throwIfCancelled();
            if (progress) {
                progress(done++, candidates.size());
            }
            if (!getResourceInfo(sceneTempHash(scene)).has_value()) {
                continue;
            }
            std::vector<SceneResource> resources = findSceneResources(sceneTempHash(scene));
            const bool hasNavigation = std::ranges::any_of(resources,
                [](const SceneResource& resource) { return resource.type == "NAVP" || resource.type == "AIRG"; });
            if (!hasNavigation) {
                continue;
            }
            if (claimed != nullptr) {
                for (const SceneResource& resource : resources) {
                    if (resource.type == "NAVP" || resource.type == "AIRG") {
                        claimed->insert(resource.hash);
                    }
                }
            }
            missions.push_back({{missionDisplayName(scene), scene}, std::move(resources)});
        }
        if (progress) {
            progress(candidates.size(), candidates.size());
        }
        return missions;
    }

    std::string newSceneResourcePath(const std::string& scenePath, const std::string& type) {
        std::string scene = toLower(scenePath);
        if (scene.ends_with(".entity")) {
            scene.resize(scene.size() - std::string_view(".entity").size());
        }
        require(type == "NAVP" || type == "AIRG", "NavKit names no new " + type + " after a scene.");
        return type == "NAVP" ? "[" + scene + ".navp].pc_navp" : "[" + scene + "_scene.airg].pc_airg";
    }

    std::string missionDisplayName(const std::string& scenePath) {
        static const std::string prefix = "assembly:/_pro/scenes/missions/";
        std::string relative = toLower(scenePath);
        if (relative.starts_with(prefix)) {
            relative.erase(0, prefix.size());
        }
        if (relative.ends_with(".entity")) {
            relative.resize(relative.size() - std::string_view(".entity").size());
        }
        if (const auto it = storyMissionNames.find(relative); it != storyMissionNames.end()) {
            return it->second;
        }
        const std::string folder = relative.substr(0, relative.find('/'));
        const std::string scene = relative.substr(relative.rfind('/') + 1);
        const auto location = locationNames.find(folder);
        return (location != locationNames.end() ? location->second : folder) + ": " + scene;
    }

    namespace {
        /// The parts of JSON5 that Simple Mod Framework's config.json and manifests use: objects, arrays, single- or
        /// double-quoted strings, unquoted keys, numbers, true, false, null, comments and trailing commas. Each value
        /// keeps where it ends in the text (an array's or object's closing bracket), so an edit can insert text there.
        struct Json5Value {
            enum class Type { Null, Boolean, Number, String, Array, Object } type = Type::Null;
            bool boolean = false;
            std::string text;
            std::vector<Json5Value> items;
            std::vector<std::pair<std::string, Json5Value>> members;
            size_t end = 0;
            /// Whether the last item of an array or object is followed by a comma.
            bool trailingComma = false;

            const Json5Value* member(const std::string& name) const {
                const auto it =
                    std::ranges::find_if(members, [&name](const auto& entry) { return entry.first == name; });
                return it == members.end() ? nullptr : &it->second;
            }
        };

        class Json5Parser {
        public:
            explicit Json5Parser(const std::string& source, std::string description) :
                source(source), description(std::move(description)) {}

            Json5Value parseDocument() {
                Json5Value value = parseValue();
                skipSpace();
                if (position != source.size()) {
                    fail("unexpected text after the value");
                }
                return value;
            }

        private:
            const std::string& source;
            std::string description;
            size_t position = 0;

            [[noreturn]] void fail(const std::string& problem) const {
                throw std::runtime_error("Could not read " + description + ": " + problem + " at character " +
                    std::to_string(position) + ".");
            }

            void skipSpace() {
                while (position < source.size()) {
                    const char character = source[position];
                    if (std::isspace(static_cast<unsigned char>(character)) || character == '\xEF' ||
                        character == '\xBB' || character == '\xBF') {
                        ++position;
                    } else if (source.compare(position, 2, "//") == 0) {
                        position = std::min(source.find('\n', position), source.size());
                    } else if (source.compare(position, 2, "/*") == 0) {
                        const size_t close = source.find("*/", position + 2);
                        if (close == std::string::npos) {
                            fail("an unclosed comment");
                        }
                        position = close + 2;
                    } else {
                        return;
                    }
                }
            }

            std::string parseString() {
                const char quote = source[position++];
                std::string value;
                while (position < source.size() && source[position] != quote) {
                    char character = source[position++];
                    if (character == '\\' && position < source.size()) {
                        character = source[position++];
                        switch (character) {
                        case 'n':
                            character = '\n';
                            break;
                        case 't':
                            character = '\t';
                            break;
                        case 'r':
                            character = '\r';
                            break;
                        case 'b':
                            character = '\b';
                            break;
                        case 'f':
                            character = '\f';
                            break;
                        case 'u': {
                            if (position + 4 > source.size()) {
                                fail("a short \\u escape");
                            }
                            const unsigned long code = std::stoul(source.substr(position, 4), nullptr, 16);
                            position += 4;
                            // Mod IDs and paths are ASCII; other characters are kept as UTF-8.
                            if (code < 0x80) {
                                value += static_cast<char>(code);
                            } else if (code < 0x800) {
                                value += static_cast<char>(0xC0 | (code >> 6));
                                value += static_cast<char>(0x80 | (code & 0x3F));
                            } else {
                                value += static_cast<char>(0xE0 | (code >> 12));
                                value += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                                value += static_cast<char>(0x80 | (code & 0x3F));
                            }
                            continue;
                        }
                        case '\n':
                            continue;
                        default:
                            break;
                        }
                    }
                    value += character;
                }
                if (position >= source.size()) {
                    fail("an unclosed string");
                }
                ++position;
                return value;
            }

            std::string parseKey() {
                if (source[position] == '"' || source[position] == '\'') {
                    return parseString();
                }
                const size_t start = position;
                while (position < source.size() &&
                    (std::isalnum(static_cast<unsigned char>(source[position])) || source[position] == '_' ||
                        source[position] == '$')) {
                    ++position;
                }
                if (position == start) {
                    fail("a missing key");
                }
                return source.substr(start, position - start);
            }

            Json5Value parseValue() {
                skipSpace();
                if (position >= source.size()) {
                    fail("a missing value");
                }
                Json5Value value;
                const char character = source[position];
                if (character == '{') {
                    value.type = Json5Value::Type::Object;
                    ++position;
                    while (true) {
                        skipSpace();
                        if (position < source.size() && source[position] == '}') {
                            break;
                        }
                        std::string key = parseKey();
                        skipSpace();
                        if (position >= source.size() || source[position] != ':') {
                            fail("a missing ':'");
                        }
                        ++position;
                        value.members.emplace_back(std::move(key), parseValue());
                        skipSpace();
                        value.trailingComma = position < source.size() && source[position] == ',';
                        if (value.trailingComma) {
                            ++position;
                        } else if (position >= source.size() || source[position] != '}') {
                            fail("a missing ',' or '}'");
                        }
                    }
                    value.end = position++;
                } else if (character == '[') {
                    value.type = Json5Value::Type::Array;
                    ++position;
                    while (true) {
                        skipSpace();
                        if (position < source.size() && source[position] == ']') {
                            break;
                        }
                        value.items.push_back(parseValue());
                        skipSpace();
                        value.trailingComma = position < source.size() && source[position] == ',';
                        if (value.trailingComma) {
                            ++position;
                        } else if (position >= source.size() || source[position] != ']') {
                            fail("a missing ',' or ']'");
                        }
                    }
                    value.end = position++;
                } else if (character == '"' || character == '\'') {
                    value.type = Json5Value::Type::String;
                    value.text = parseString();
                    value.end = position;
                } else {
                    const size_t start = position;
                    while (position < source.size() && !std::isspace(static_cast<unsigned char>(source[position])) &&
                        std::string_view(",]}/").find(source[position]) == std::string_view::npos) {
                        ++position;
                    }
                    value.text = source.substr(start, position - start);
                    if (value.text == "true" || value.text == "false") {
                        value.type = Json5Value::Type::Boolean;
                        value.boolean = value.text == "true";
                    } else if (value.text == "null") {
                        value.type = Json5Value::Type::Null;
                    } else if (!value.text.empty()) {
                        value.type = Json5Value::Type::Number;
                    } else {
                        fail("an unexpected character");
                    }
                    value.end = position;
                }
                return value;
            }
        };

        Json5Value readJson5File(const std::filesystem::path& file) {
            std::ifstream stream(file, std::ios::binary);
            require(stream.good(), "Could not open " + file.string() + ".");
            const std::string source((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            return Json5Parser(source, file.string()).parseDocument();
        }

        /// A single-quoted JSON5 string, as SMF writes config.json.
        std::string json5String(const std::string& text) {
            std::string quoted = "'";
            for (const char character : text) {
                if (character == '\'' || character == '\\') {
                    quoted += '\\';
                }
                quoted += character;
            }
            return quoted + "'";
        }

        /// @p item to insert before @p container's closing bracket, with the comma it needs.
        std::string containerInsertion(const Json5Value& container, const std::string& item) {
            const bool hasItems =
                container.type == Json5Value::Type::Array ? !container.items.empty() : !container.members.empty();
            return hasItems && !container.trailingComma ? "," + item : item;
        }
    } // namespace

    SmfMod smfModForContent(const std::filesystem::path& contentDirectory) {
        const std::filesystem::path modFolder = withoutTrailingSeparator(contentDirectory).parent_path();
        SmfMod mod{modFolder.filename().string(), modFolder.filename().string()};
        const std::filesystem::path manifestFile = modFolder / "manifest.json";
        if (!std::filesystem::is_regular_file(manifestFile)) {
            // SMF lists a mod without a manifest by its folder name.
            return mod;
        }
        const Json5Value manifest = readJson5File(manifestFile);
        if (const Json5Value* id = manifest.member("id"); id && id->type == Json5Value::Type::String) {
            mod.id = id->text;
        }
        if (const Json5Value* name = manifest.member("name"); name && name->type == Json5Value::Type::String) {
            mod.name = name->text;
        }
        if (const Json5Value* options = manifest.member("options");
            options && options->type == Json5Value::Type::Array) {
            mod.hasOptions = true;
            for (const Json5Value& option : options->items) {
                const Json5Value* type = option.member("type");
                const Json5Value* name = option.member("name");
                const Json5Value* enabled = option.member("enabledByDefault");
                if (!type || !name || !enabled || !enabled->boolean ||
                    (type->text != "checkbox" && type->text != "select")) {
                    continue;
                }
                const Json5Value* group = option.member("group");
                mod.defaultOptions.push_back(
                    type->text == "select" && group ? group->text + ":" + name->text : name->text);
            }
        }
        return mod;
    }

    namespace {
        /// A JSON string.
        std::string jsonString(const std::string& text) {
            std::string quoted = "\"";
            for (const char character : text) {
                if (character == '"' || character == '\\') {
                    quoted += '\\';
                }
                quoted += character;
            }
            return quoted + "\"";
        }

        /// Adds @p mod last in @p orderKey of config.json, and with @p setOptions its default options.
        bool enableInConfig(const std::filesystem::path& smfDirectory, const SmfMod& mod, const std::string& orderKey,
            const bool setOptions, const std::function<std::string(const std::string&)>& quoted) {
            const std::filesystem::path configFile = smfDirectory / "config.json";
            std::string source;
            {
                std::ifstream stream(configFile, std::ios::binary);
                require(stream.good(), "Could not open Simple Mod Framework's " + configFile.string() + ".");
                source.assign((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            }
            const Json5Value config = Json5Parser(source, configFile.string()).parseDocument();
            const Json5Value* loadOrder = config.member(orderKey);
            require(loadOrder && loadOrder->type == Json5Value::Type::Array,
                "Simple Mod Framework's config.json has no " + orderKey + " list.");
            if (std::ranges::any_of(loadOrder->items, [&mod](const Json5Value& item) { return item.text == mod.id; })) {
                return false;
            }
            // The edits are made from the end of the file backwards, so each insertion point is still where it was.
            std::vector<std::pair<size_t, std::string>> insertions;
            // Like enabling the mod in SMF's Mod Manager: it is added last, so it wins over the others, with the
            // options that are on by default.
            insertions.emplace_back(loadOrder->end, containerInsertion(*loadOrder, quoted(mod.id)));
            const Json5Value* modOptions = config.member("modOptions");
            if (setOptions && mod.hasOptions && modOptions && modOptions->type == Json5Value::Type::Object &&
                !modOptions->member(mod.id)) {
                std::string options = json5String(mod.id) + ":[";
                for (size_t index = 0; index < mod.defaultOptions.size(); ++index) {
                    options += (index == 0 ? "" : ",") + json5String(mod.defaultOptions[index]);
                }
                insertions.emplace_back(modOptions->end, containerInsertion(*modOptions, options + "]"));
            }
            std::ranges::sort(insertions, std::greater{});
            for (const auto& [offset, text] : insertions) {
                source.insert(offset, text);
            }
            // Check the edited file still reads and now lists the mod before replacing the original.
            const Json5Value edited = Json5Parser(source, "the edited config.json").parseDocument();
            const Json5Value* editedOrder = edited.member(orderKey);
            require(editedOrder &&
                    std::ranges::any_of(
                        editedOrder->items, [&mod](const Json5Value& item) { return item.text == mod.id; }),
                "Could not add " + mod.id + " to Simple Mod Framework's " + orderKey + ".");
            const std::filesystem::path temporary = configFile.string() + ".navkit-tmp";
            {
                std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
                stream << source;
                require(stream.good(), "Could not write " + temporary.string() + ".");
            }
            std::filesystem::rename(temporary, configFile);
            return true;
        }
    } // namespace

    bool enableSmfMod(const std::filesystem::path& smfDirectory, const SmfMod& mod) {
        return enableInConfig(smfDirectory, mod, "loadOrder", true, json5String);
    }

    bool enableSmfV3Mod(const std::filesystem::path& smfV3Directory, const SmfMod& mod) {
        return enableInConfig(smfV3Directory, mod, "deployOrder", false, jsonString);
    }

    std::string smfV3Problem(
        const std::filesystem::path& smfV3Directory, const std::filesystem::path& contentDirectory) {
        if (smfV3Directory.empty() || !std::filesystem::is_regular_file(smfV3Directory / smfV3ExecutableName) ||
            !std::filesystem::is_regular_file(smfV3Directory / "config.json")) {
            return "The SMF v3 folder must hold \"" + std::string(smfV3ExecutableName) +
                "\" and its config.json. Run SMF v3 once if it has no config.json.";
        }
        const std::filesystem::path relative =
            withoutTrailingSeparator(std::filesystem::absolute(contentDirectory))
                .lexically_relative(withoutTrailingSeparator(std::filesystem::absolute(smfV3Directory / "Mods")));
        const std::vector<std::filesystem::path> parts(relative.begin(), relative.end());
        if (parts.size() < 2 || parts.front() == "..") {
            return "The game files output directory must be a content folder of a mod in the SMF v3 folder: "
                   "<SMF v3>\\Mods\\<mod>\\content.";
        }
        const std::filesystem::path modFolder = smfV3Directory / "Mods" / parts.front();
        const std::filesystem::path manifestFile = modFolder / "manifest.json";
        if (!std::filesystem::is_regular_file(manifestFile)) {
            return "The SMF v3 mod " + modFolder.string() + " has no manifest.json.";
        }
        const Json5Value manifest = readJson5File(manifestFile);
        const Json5Value* version = manifest.member("frameworkVersion");
        if (!version || !version->text.starts_with("3.")) {
            return "The mod " + modFolder.string() + " is not an SMF v3 mod. Upgrade it with SMF v3 first.";
        }
        const std::filesystem::path folder = relative.lexically_relative(parts.front());
        const Json5Value* data = manifest.member("data");
        const Json5Value* folders = data ? data->member("contentFolders") : nullptr;
        if (!folders || std::ranges::none_of(folders->items, [&folder](const Json5Value& item) {
                return toLower(withoutTrailingSeparator(std::filesystem::path(item.text)).generic_string()) ==
                    toLower(folder.generic_string());
            })) {
            return "The manifest.json of " + modFolder.string() + " does not list \"" + folder.generic_string() +
                "\" in its data.contentFolders.";
        }
        return {};
    }

    SmfMod smfV3ModForContent(
        const std::filesystem::path& smfV3Directory, const std::filesystem::path& contentDirectory) {
        const std::filesystem::path mods = withoutTrailingSeparator(std::filesystem::absolute(smfV3Directory / "Mods"));
        const std::filesystem::path relative =
            withoutTrailingSeparator(std::filesystem::absolute(contentDirectory)).lexically_relative(mods);
        const std::string folder = relative.begin()->string();
        SmfMod mod{folder, folder};
        const Json5Value manifest = readJson5File(mods / folder / "manifest.json");
        if (const Json5Value* id = manifest.member("id"); id && id->type == Json5Value::Type::String) {
            mod.id = id->text;
        }
        // A name may also be given per language.
        if (const Json5Value* name = manifest.member("name"); name && name->type == Json5Value::Type::String) {
            mod.name = name->text;
        }
        return mod;
    }

    std::vector<std::string> partitionNamesIn(const std::string& packageDefinition) {
        static const std::regex pattern(R"(@partition name=(\S+))");
        std::vector<std::string> names;
        for (std::sregex_iterator match(packageDefinition.begin(), packageDefinition.end(), pattern), end; match != end;
            ++match) {
            names.push_back((*match)[1].str());
        }
        return names;
    }

    std::string decryptPackageDefinition(const std::vector<char>& encrypted) {
        // A 16-byte signature and a checksum, then XTEA blocks of 8 bytes.
        constexpr std::array<unsigned char, 16> signature{
            0x22, 0x3d, 0x6f, 0x9a, 0xb3, 0xf8, 0xfe, 0xb6, 0x61, 0xd9, 0xcc, 0x1c, 0x62, 0xde, 0x83, 0x41};
        constexpr std::array<uint32_t, 4> key{0x30F95282, 0x1F48C419, 0x295F8548, 0x2A78366D};
        constexpr size_t headerSize = signature.size() + 4;
        require(encrypted.size() > headerSize && std::memcmp(encrypted.data(), signature.data(), signature.size()) == 0,
            "packagedefinition.txt is not encrypted as expected.");
        std::string text;
        for (size_t offset = headerSize; offset + 8 <= encrypted.size(); offset += 8) {
            std::array<uint32_t, 2> block;
            std::memcpy(block.data(), encrypted.data() + offset, sizeof(block));
            uint32_t sum = 0xC6EF3720;
            for (int round = 0; round < 32; ++round) {
                block[1] -= ((block[0] << 4 ^ block[0] >> 5) + block[0]) ^ (sum + key[sum >> 11 & 3]);
                sum += 0x61C88647;
                block[0] -= ((block[1] << 4 ^ block[1] >> 5) + block[1]) ^ (sum + key[sum & 3]);
            }
            text.append(reinterpret_cast<const char*>(block.data()), sizeof(block));
        }
        return text.substr(0, text.find('\0'));
    }

    std::vector<std::string> readPartitionNames(const std::filesystem::path& hitmanDirectory) {
        const std::filesystem::path file = hitmanDirectory / "Runtime" / "packagedefinition.txt";
        std::vector<std::string> names = partitionNamesIn(decryptPackageDefinition(readBinaryFile(file)));
        require(!names.empty(), file.string() + " names no partitions.");
        return names;
    }

    std::string contentChunkFolder(const GenerationOptions& options, const std::string& chunk) {
        if (options.smfV3Directory.empty()) {
            return chunk;
        }
        const size_t number = std::stoul(chunk.substr(std::string("chunk").size()));
        require(number < options.partitionNames.size(), "The game has no partition for " + chunk + ".");
        return options.partitionNames[number];
    }

    void resetNavKitState() {
        // Otherwise loading the next scene sizes its bounds from the previous mission's geometry, which is still in
        // Recast until the next GLB is loaded.
        SceneMesh::getInstance().state.loaded = false;
        Scene::getInstance().clear();
        Airg::getInstance().clear();
        Crmd::getInstance().clear();
    }

    void ensureHitmanClosed(const std::filesystem::path& hitmanDirectory) {
        if (isHitmanRunning(hitmanDirectory)) {
            closeHitmanGame(hitmanDirectory);
            // Give Steam a moment to register the exit before the next -applaunch. There is none after a cancel.
            sleepUnlessCancelled(std::chrono::seconds(5));
        }
    }

    std::string extractedFileName(const std::string& hash, const std::string& type) {
        // navkit-rpkg-lib unpacks a GFXF to the GFX it holds, and has no SCDA type: it writes a CRMD's bytes as they
        // are.
        return hash + "." + (type == "GFXF" ? "GFX" : type == "SCDA" ? "CRMD" : type);
    }

    std::filesystem::path extractResource(const std::filesystem::path& hitmanDirectory, const std::string& hash,
        const std::string& type, const std::filesystem::path& folder) {
        std::filesystem::create_directories(folder);
        const char* hashes[] = {hash.c_str()};
        extract_resources_from_rpkg((hitmanDirectory / "Runtime").string().c_str(), hashes, 1, Rpkg::partitionManager,
            folder.string().c_str(), type == "SCDA" ? "CRMD" : type.c_str(), Logger::rustLogCallback);
        const std::filesystem::path extracted = folder / extractedFileName(hash, type);
        requireNonEmptyFile(extracted, "Extracted " + type + " " + hash);
        return extracted;
    }

    void runMissionInGame(const GenerationOptions& options, const Mission& mission,
        const std::filesystem::path& directory, const bool smokeTest) {
        const std::array settleTimes{options.sceneSettleTime, std::chrono::seconds(120)};
        for (size_t attempt = 0; attempt < settleTimes.size(); ++attempt) {
            ensureHitmanClosed(options.hitmanDirectory);
            resetNavKitState();
            ScopedAutoLoadScene autoLoadScene(options.hitmanDirectory / "Retail" / "mods.ini", mission.scene);
            const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::minutes(4) + settleTimes[attempt];
            try {
                launchHitmanAndWaitForNavKitSDKMod(options.hitmanDirectory, options.gameVersion, deadline);
                waitForMissionToLoad(mission.scene, deadline);
                extractSceneFromRunningGame(directory, deadline, settleTimes[attempt]);
                if (smokeTest) {
                    if (!sleepUnlessCancelled(std::chrono::seconds(20))) {
                        throw Cancelled();
                    }
                    require(isHitmanRunning(options.hitmanDirectory),
                        "HITMAN exited while running the mission with the generated files.");
                }
                closeHitmanGame(options.hitmanDirectory);
                autoLoadScene.restore();
                return;
            } catch (const std::exception& error) {
                ensureHitmanClosed(options.hitmanDirectory);
                if (attempt + 1 == settleTimes.size() || cancelRequested()) {
                    throw;
                }
                log(LogLevel::Warning,
                    mission.scene + ": " + error.what() + " Retrying in a new game, waiting " +
                        std::to_string(settleTimes[attempt + 1].count()) + " seconds before requesting the scene.");
            }
        }
    }

    std::filesystem::path defaultSourceDirectory(const std::filesystem::path& contentDirectory) {
        return withoutTrailingSeparator(contentDirectory).parent_path() / "navkit-source";
    }

    std::filesystem::path sceneFilesDirectory(const std::filesystem::path& sourceDirectory, const Mission& mission) {
        return sourceDirectory / slugify(mission.name);
    }

    void clearMissionFolders(const std::filesystem::path& contentDirectory, const Mission& mission) {
        if (!std::filesystem::is_directory(contentDirectory)) {
            return;
        }
        for (const auto& chunk : std::filesystem::directory_iterator(contentDirectory)) {
            if (const std::filesystem::path missionFolder = chunk.path() / slugify(mission.name);
                chunk.is_directory() && std::filesystem::is_directory(missionFolder)) {
                std::filesystem::remove_all(missionFolder);
            }
        }
    }

    void generateMission(const GenerationOptions& options, const Mission& mission,
        const std::set<std::string>& listedScenes, const std::filesystem::path& workDirectory, MissionResult& result,
        const PhaseCallback& onPhase) {
        const auto phase = [&onPhase](const Phase value, const std::string& description) {
            // Each phase is where a cancel stops the mission.
            throwIfCancelled();
            if (onPhase) {
                onPhase(value, description);
            }
        };
        require(options.types.navp || options.types.airg || options.types.crmd || options.types.gfxf ||
                options.types.scda || options.types.voxl || options.types.brick,
            "No file type is selected.");
        std::filesystem::create_directories(workDirectory);
        NavKitSettings::getInstance().outputFolder = workDirectory.string();
        resetNavKitState();

        result.mission = mission;
        result.sceneHash = sceneTempHash(mission.scene);
        phase(Phase::FindingResources,
            "Finding the official NAVP, AIRG and CRMD resources (scene template " + result.sceneHash + ")");
        std::vector<SceneResource> resources = findSceneResources(result.sceneHash);
        // A CRMD or GFXF the game does not have has no official file to match or to take the map's resources from.
        std::erase_if(resources, [&result](const SceneResource& resource) {
            if (resource.inGame || resource.type == "NAVP" || resource.type == "AIRG") {
                return false;
            }
            result.warnings.push_back("The scene references " + resource.type + " " + resource.hash +
                ", which is not in the game's RPKGs; none was generated for it.");
            return true;
        });
        const std::optional<ResourceInfo> sceneInfo = getResourceInfo(result.sceneHash);
        require(sceneInfo.has_value(), "Could not find the scene's entity template in the game's RPKGs.");
        const std::string sceneChunk = baseChunk(sceneInfo->partition);
        std::vector<const SceneResource*> navps;
        std::vector<const SceneResource*> airgs;
        std::vector<const SceneResource*> gfxfs;
        for (const SceneResource& resource : resources) {
            detail() << "  " << resource.type << " " << resource.hash << " in " << resource.chunk;
            if (resource.type == "NAVP") {
                navps.push_back(&resource);
            } else if (resource.type == "AIRG") {
                airgs.push_back(&resource);
            } else if (resource.type == "GFXF") {
                gfxfs.push_back(&resource);
            }
        }
        // A brand-new mission, one that a mod adds, may reference no NAVP or AIRG, or reference the ones NavKit names
        // after its scene before they are in the game. NavKit makes those, in the scene's chunk, with the metadata SMF
        // needs to add them.
        std::deque<SceneResource> newResources;
        std::map<std::string, std::string> newResourcePaths;
        const auto useNewResources = [&](std::vector<const SceneResource*>& candidates, const std::string& type,
                                         const bool selected, const std::string& property) {
            const std::string path = newSceneResourcePath(mission.scene, type);
            const std::string hash = GlacierBrick::pathHash(path, GlacierBrick::GAME_HM3);
            const bool referencesNone = candidates.empty();
            std::vector<const SceneResource*> kept;
            for (const SceneResource* resource : candidates) {
                if (resource->inGame) {
                    kept.push_back(resource);
                } else if (resource->hash != hash) {
                    result.warnings.push_back("The scene uses " + type + " " + resource->hash +
                        ", which is not in the game's RPKGs and is not the one NavKit names it by, " + path + " (" +
                        hash + "); none was generated for it.");
                } else if (selected) {
                    newResources.push_back({hash, type, sceneChunk, {}, false});
                    kept.push_back(&newResources.back());
                    newResourcePaths[hash] = path;
                    info() << "The scene's " << type << " " << path << " (" << hash
                           << ") is not in the game yet; NavKit makes it.";
                }
            }
            if (referencesNone && selected) {
                newResources.push_back({hash, type, sceneChunk, {}, false});
                kept.push_back(&newResources.back());
                newResourcePaths[hash] = path;
                result.warnings.push_back("The scene references no " + type + ", so NavKit made a new one, " + path +
                    " (" + hash + "). Set " + property + " to it.");
            }
            candidates = std::move(kept);
        };
        useNewResources(navps, "NAVP", options.types.navp || options.types.brick,
            "m_NavpowerResourceID of the scene's ZPathfinderConfiguration");
        useNewResources(airgs, "AIRG", options.types.airg || options.types.brick,
            "m_pGrid of the scene's ZReasoningGridConfigEntity");
        for (const SceneResource& resource : newResources) {
            resources.push_back(resource);
        }
        // A variant scene also references its base mission's NAVP or AIRG; that one is left to the base mission.
        std::set<std::string> baseScenes;
        const auto keepOwn = [&](std::vector<const SceneResource*>& candidates) {
            std::erase_if(candidates, [&](const SceneResource* resource) {
                const std::string owner = namedScene(*resource);
                if (owner.empty() || owner == toLower(mission.scene) || !listedScenes.contains(owner)) {
                    return false;
                }
                baseScenes.insert(owner);
                result.warnings.push_back(resource->type + " " + resource->hash + " belongs to " + owner +
                    "; this mission uses that mission's generated file.");
                return true;
            });
        };
        keepOwn(navps);
        keepOwn(airgs);
        // A scene also references the UI's GFXFs (hud.swf, menu3.swf and others); only a map named after a scene is
        // a candidate, and only the one named after this mission is written.
        std::erase_if(gfxfs, [](const SceneResource* resource) { return namedScene(*resource).empty(); });
        keepOwn(gfxfs);
        std::erase_if(gfxfs, [&](const SceneResource* resource) {
            if (namedScene(*resource) == toLower(mission.scene)) {
                return false;
            }
            detail() << "  Leaving GFXF " << resource->hash << ", the map of " << namedScene(*resource) << ".";
            return true;
        });
        // So are the base mission's crowd maps, which the variant's crowds share.
        std::map<std::string, std::string> crmdOwners;
        if (options.types.crmd) {
            for (const std::string& baseScene : baseScenes) {
                try {
                    for (const SceneResource& baseResource : findSceneResources(sceneTempHash(baseScene))) {
                        if (baseResource.type == "CRMD") {
                            crmdOwners.emplace(baseResource.hash, baseScene);
                        }
                    }
                } catch (const std::exception& error) {
                    log(LogLevel::Warning, "Could not read the resources of " + baseScene + ": " + error.what());
                }
            }
        }
        // A new NAVP or AIRG that the brick uses is written when only the brick is selected.
        const auto isNew = [&newResourcePaths](
                               const SceneResource* resource) { return newResourcePaths.contains(resource->hash); };
        if (!options.types.navp) {
            std::erase_if(
                navps, [&](const SceneResource* resource) { return !options.types.brick || !isNew(resource); });
        }
        if (!options.types.airg) {
            std::erase_if(
                airgs, [&](const SceneResource* resource) { return !options.types.brick || !isNew(resource); });
        }
        if (!options.types.gfxf) {
            gfxfs.clear();
        } else if (gfxfs.empty()) {
            result.warnings.push_back("The scene references no GFXF of its own; no map was generated.");
        }
        require(!navps.empty() || !airgs.empty() || !gfxfs.empty() || options.types.crmd || options.types.scda ||
                options.types.voxl || options.types.brick,
            "Every selected file the scene uses belongs to another mission.");
        if (gfxfs.size() > 1) {
            result.warnings.push_back("The scene references " + std::to_string(gfxfs.size()) +
                " GFXFs of its own; all of them are replaced with the generated map.");
        }
        if (navps.size() > 1 || airgs.size() > 1) {
            result.warnings.push_back("The scene references " + std::to_string(navps.size()) + " NAVPs and " +
                std::to_string(airgs.size()) + " AIRGs of its own; all of them are replaced with the generated files.");
        }

        phase(Phase::LoadingScene, "Loading the scene in HITMAN and extracting it");
        runMissionInGame(options, mission, workDirectory, false);
        // A project opens the kept scene and geometry.
        const bool keepSceneFiles = options.keepSceneFiles || options.saveProjects;
        {
            // The game's scatter containers that link to an SCDA become NavKit scatter data in the saved scene, so
            // that their SCDAs can be rebuilt.
            const ScatterData::Conversion conversion =
                Scene::getInstance().convertGameScatters(Scene::getInstance().loadedSceneFile);
            for (const std::string& name : conversion.converted) {
                info() << "Converted scatter container " << name << " to NavKit scatter data.";
            }
            for (const std::string& name : conversion.withoutMaterials) {
                result.warnings.push_back("Scatter container " + name +
                    " has an SCDA but no materials to rebuild it from, so it keeps the official SCDA.");
            }
        }
        phase(Phase::BuildingGlb,
            "Extracted " + std::to_string(Scene::getInstance().meshes.size()) + " meshes and " +
                std::to_string(Scene::getInstance().crowds.size()) + " crowds; building the GLB with Blender");
        extractAssetsAndBuildGlb(options.hitmanDirectory, options.blenderExecutable, workDirectory, keepSceneFiles);
        // Before the map, which shows tall grass.
        std::vector<Scda::Built> scdas;
        if (options.types.scda) {
            phase(Phase::BuildingScda, "Building the SCDAs of the scatter boxes");
            const std::vector<Json::Scatter>& scatters = Scene::getInstance().scatters;
            if (std::ranges::any_of(scatters, ScatterData::isBuiltByNavKit)) {
                try {
                    GlbMesh mesh;
                    require(mesh.load((workDirectory / "output.glb").string()), "Could not read the GLB.");
                    // The converted containers of the game's only get plants where their official SCDAs have them.
                    const Scda::OfficialScdas officials = Scda::readOfficialScdas(
                        scatters,
                        [&options, &workDirectory](const std::string& hash) {
                            return extractResource(options.hitmanDirectory, hash, "SCDA", workDirectory / "vanilla");
                        },
                        result.warnings);
                    Scda::Result built = Scda::getInstance().build(scatters, Scda::getInstance().groundTriangles(mesh),
                        workDirectory / Scda::FOLDER_NAME, officials);
                    for (const Scda::Built& one : built.built) {
                        info() << "Built SCDA " << one.hash << " of scatter box " << one.name << ": "
                               << one.instanceCount << " instances";
                        if (const auto official = officials.find(one.hash); official != officials.end()) {
                            size_t officialCount = 0;
                            for (const ScatterData::Kind& kind : official->second) {
                                officialCount += kind.instances.size();
                            }
                            info() << "  It replaces the official SCDA, which has " << officialCount << " instances.";
                        }
                    }
                    result.warnings.insert(result.warnings.end(), built.warnings.begin(), built.warnings.end());
                    Scda::useBuilt(built.built);
                    scdas = std::move(built.built);
                } catch (const std::exception& error) {
                    result.warnings.push_back(std::string("Could not build the SCDAs: ") + error.what());
                }
            } else {
                result.warnings.push_back("The scene has no scatter boxes to build; no SCDA was generated.");
            }
        }
        std::vector<BuiltVoxl> voxls;
        if (options.types.voxl) {
            phase(Phase::BuildingVoxl, "Building the VOXLs of the voxel spaces");
            voxls = buildVoxls(options, mission, workDirectory, result);
        }
        // AIRG, CRMD and GFXF generation all read the NAVP, so it is built even when it is not written.
        std::filesystem::path navpFile;
        if (!navps.empty() || !airgs.empty() || !gfxfs.empty() || options.types.crmd) {
            phase(Phase::BuildingNavp, "Building the NAVP");
            navpFile = buildNavp(workDirectory);
        }
        // The map layers are drawn by a process of their own while the AIRG, which takes far longer, is built. A
        // problem with the map costs only the GFXF. Elsewhere than on Windows, wxWidgets runs processes from the main
        // thread only, so they are drawn afterwards.
        std::future<GfxMapSvg::Map> mapLayers;
        if (!gfxfs.empty()) {
            // In the style of the mission's official map, when that is known.
            const GfxMapStyle::Preset* preset = GfxMapStyle::findPreset(Gfxf::stylePresets(), mission.scene);
            Gfxf::getInstance().mapStyle = preset == nullptr ? GfxMapStyle::Style{} : preset->style;
            detail() << "Map style: " << (preset == nullptr ? "NavKit's defaults" : preset->name);
            Gfxf::extractMapResources(options.hitmanDirectory, workDirectory);
            // GfxMap.py reads the NAVP's triangles. They are written here, as the AIRG build below runs alongside the
            // map.
            NavMeshTriangles::write(*Navp::getInstance().navMesh, workDirectory / "output.navtris");
#ifdef _WIN32
            constexpr std::launch launch = std::launch::async;
#else
            constexpr std::launch launch = std::launch::deferred;
#endif
            mapLayers = std::async(launch, [blender = options.blenderExecutable, workDirectory] {
                return renderMapLayers(blender, workDirectory);
            });
        }
        std::filesystem::path airgFile;
        if (!airgs.empty()) {
            phase(Phase::BuildingAirg, "Building the AIRG");
            airgFile = buildAirg(workDirectory);
        }
        std::filesystem::path gfxfFile;
        if (mapLayers.valid()) {
            phase(Phase::BuildingGfxf, "Building the GFXF");
            try {
                gfxfFile = Gfxf::getInstance().buildGfxfFiles(workDirectory, mapLayers.get());
            } catch (const std::exception& error) {
                result.warnings.push_back(
                    std::string("Could not build the GFXF: ") + error.what() + " The mission keeps its official GFXF.");
            }
        }

        phase(Phase::Saving, "Saving the generated files");
        for (const auto& [written, file] : {std::pair{&navps, &navpFile}, std::pair{&airgs, &airgFile}}) {
            for (const SceneResource* resource : *written) {
                writeMissionFile(options, mission, *resource, *file, result);
                if (const auto path = newResourcePaths.find(resource->hash); path != newResourcePaths.end()) {
                    writeNewResourceMetadata(options, mission, *resource, path->second, *file);
                }
            }
        }
        if (!gfxfFile.empty()) {
            for (const SceneResource* gfxf : gfxfs) {
                writeMissionFile(options, mission, *gfxf, gfxfFile, result);
            }
        }
        for (BuiltVoxl voxl : voxls) {
            if (voxl.resource.chunk.empty()) {
                voxl.resource.chunk = sceneChunk;
            }
            writeMissionFile(options, mission, voxl.resource, voxl.file, result);
            if (!voxl.metaFile.empty()) {
                const std::filesystem::path& metadata =
                    options.smfV3Directory.empty() ? voxl.metaFile : voxl.metadataFile;
                std::filesystem::copy_file(metadata,
                    options.contentDirectory / contentChunkFolder(options, voxl.resource.chunk) /
                        slugify(mission.name) / metadata.filename(),
                    std::filesystem::copy_options::overwrite_existing);
            }
        }
        if (!scdas.empty()) {
            writeScatterData(options, mission, sceneChunk, scdas, result);
        }
        if (options.types.crmd) {
            generateCrmds(options, mission, resources, crmdOwners, workDirectory, result, onPhase);
        }
        if (options.types.brick) {
            phase(Phase::Saving, "Writing the Glacier brick");
            try {
                const std::filesystem::path brickDirectory = sceneFilesDirectory(options.sourceDirectory.empty()
                        ? defaultSourceDirectory(options.contentDirectory)
                        : options.sourceDirectory,
                    mission);
                std::map<std::string, std::string> builtVoxls;
                for (const BuiltVoxl& voxl : voxls) {
                    builtVoxls[voxl.entityId] = voxl.resource.hash;
                }
                GlacierBrick::Scene brickScene = BrickExport::brickScene(Scene::getInstance());
                const std::string brickName = slugify(mission.name);
                BrickExport::Outfits outfits = BrickExport::dressNpcs(brickScene.npcs, workDirectory / "outfit-bricks");
                result.warnings.insert(result.warnings.end(), outfits.warnings.begin(), outfits.warnings.end());
                GlacierBrick::Resources brickResources =
                    missionBrickResources(brickScene, resources, result.files, builtVoxls);
                brickResources.outfitBricks = std::move(outfits.bricks);
                const GlacierBrick::Result brick = GlacierBrick::build(brickScene, brickResources, brickName);
                std::filesystem::create_directories(brickDirectory);
                const std::filesystem::path brickFile =
                    brickDirectory / (GlacierBrick::fileName(brickName) + ".entity.json");
                std::ofstream out(brickFile, std::ios::binary | std::ios::trunc);
                out << brick.json;
                out.close();
                require(static_cast<bool>(out), "Could not write " + brickFile.string() + ".");
                if (!brick.sceneJson.empty()) {
                    const std::filesystem::path sceneFile =
                        brickDirectory / ("scene_" + GlacierBrick::fileName(brickName) + ".entity.json");
                    std::ofstream sceneOut(sceneFile, std::ios::binary | std::ios::trunc);
                    sceneOut << brick.sceneJson;
                    sceneOut.close();
                    require(static_cast<bool>(sceneOut), "Could not write " + sceneFile.string() + ".");
                }
                if (!brickScene.npcs.empty()) {
                    const std::filesystem::path repositoryFile =
                        brickDirectory / (GlacierBrick::fileName(brickName) + ".repository.json");
                    std::ofstream repositoryOut(repositoryFile, std::ios::binary | std::ios::trunc);
                    repositoryOut << "{" << GlacierBrick::repositoryEntries(brickScene.npcs) << "}";
                    repositoryOut.close();
                    require(static_cast<bool>(repositoryOut), "Could not write " + repositoryFile.string() + ".");
                }
                result.warnings.insert(result.warnings.end(), brick.warnings.begin(), brick.warnings.end());
                info() << "Wrote the brick " << brickFile.string() << " with " << brick.entityCount << " entities, "
                       << brick.meshCount << " of them meshes and " << brick.npcCount << " NPCs.";
            } catch (const std::exception& error) {
                result.warnings.push_back(std::string("Could not write the brick: ") + error.what());
            }
        }
        if (keepSceneFiles) {
            // The generated game files are already saved, so a problem here only costs the kept copies.
            const std::filesystem::path keptDirectory =
                sceneFilesDirectory(options.sourceDirectory.empty() ? defaultSourceDirectory(options.contentDirectory)
                                                                    : options.sourceDirectory,
                    mission);
            const std::string keptName = slugify(mission.name);
            std::vector<std::string> kept;
            try {
                // The GFX is there when the map was built.
                kept = keepSourceFiles(workDirectory, keptDirectory, keptName, {".nav.json", ".glb", ".gfx"});
            } catch (const std::exception& error) {
                result.warnings.push_back(std::string("Could not keep the source files: ") + error.what());
            }
            try {
                phase(Phase::Saving, "Building the .blend");
                buildBlendFile(options.blenderExecutable, workDirectory);
                const std::vector<std::string> blend =
                    keepSourceFiles(workDirectory, keptDirectory, keptName, {".blend"});
                kept.insert(kept.end(), blend.begin(), blend.end());
            } catch (const std::exception& error) {
                std::error_code ignored;
                std::filesystem::copy_file(workDirectory / "blender.log", keptDirectory / (keptName + ".blender.log"),
                    std::filesystem::copy_options::overwrite_existing, ignored);
                result.warnings.push_back(std::string("Could not build the .blend: ") + error.what() +
                    (ignored ? "" : " Blender's log is kept beside the .nav.json."));
            }
            if (!kept.empty()) {
                info() << "Kept the " << listOfFiles(kept) << " in " << keptDirectory.string();
            }
            if (options.saveProjects) {
                // A project opens the kept scene and geometry, so it needs both.
                if (std::ranges::find(kept, ".nav.json") == kept.end() ||
                    std::ranges::find(kept, ".glb") == kept.end()) {
                    result.warnings.push_back("The .nav.json and .glb were not kept, so no project was saved.");
                } else {
                    std::map<std::string, std::string> voxlEntities;
                    for (const BuiltVoxl& voxl : voxls) {
                        voxlEntities[voxl.resource.hash] = voxl.entityId;
                    }
                    const std::filesystem::path projectFile = keptDirectory / (keptName + Project::FILE_EXTENSION);
                    const std::string json = Project::toJson(
                        missionProject(result, options.contentDirectory, keptDirectory, keptName, voxlEntities),
                        keptDirectory);
                    std::ofstream out(projectFile, std::ios::binary | std::ios::trunc);
                    out << json;
                    out.close();
                    if (out) {
                        info() << "Saved the project " << projectFile.string();
                    } else {
                        result.warnings.push_back("Could not write the project " + projectFile.string() + ".");
                    }
                }
            }
        }
    }

    GlacierBrick::Resources missionBrickResources(const GlacierBrick::Scene& scene,
        const std::vector<SceneResource>& resources, const std::vector<GeneratedFile>& files,
        const std::map<std::string, std::string>& builtVoxls) {
        GlacierBrick::Resources brick;
        for (const SceneResource& resource : resources) {
            if (resource.type == "NAVP" && brick.navp.empty()) {
                brick.navp = resource.hash;
            } else if (resource.type == "AIRG" && brick.airg.empty()) {
                brick.airg = resource.hash;
            }
        }
        for (const Json::Crowd& crowd : scene.crowds) {
            const auto file = std::ranges::find_if(
                files, [&crowd](const GeneratedFile& one) { return one.type == "CRMD" && one.crowd == crowd.name; });
            brick.crowdMaps.push_back(file != files.end() ? file->hash : std::string());
        }
        for (const Json::VoxelSpace& voxelSpace : scene.voxelSpaces) {
            const auto built = builtVoxls.find(voxelSpace.id);
            brick.voxelData.push_back(built != builtVoxls.end() ? built->second
                    : voxelSpace.voxelData.empty()              ? std::string()
                                                                : normalizeHash(voxelSpace.voxelData));
        }
        for (const Json::Scatter& scatter : scene.scatters) {
            brick.scatterData.push_back(
                scatter.scatterData.empty() ? std::string() : normalizeHash(scatter.scatterData));
        }
        return brick;
    }

    ProjectFile missionProject(const MissionResult& result, const std::filesystem::path& contentDirectory,
        const std::filesystem::path& keptDirectory, const std::string& keptName,
        const std::map<std::string, std::string>& voxlEntities) {
        const auto disk = [](const std::filesystem::path& path) {
            return FileSource::disk(std::filesystem::absolute(path).lexically_normal().string());
        };
        ProjectFile project;
        project.scene = disk(keptDirectory / (keptName + ".nav.json"));
        project.sceneMesh = disk(keptDirectory / (keptName + ".glb"));
        for (const GeneratedFile& file : result.files) {
            const FileSource source = disk(contentDirectory.parent_path() / file.relativePath);
            // A scene with more than one NAVP, AIRG or GFXF gets the same file for each; the project opens the first.
            if (file.type == "NAVP" && project.navp.kind == FileSource::Kind::None) {
                project.navp = source;
            } else if (file.type == "AIRG" && project.airg.kind == FileSource::Kind::None) {
                project.airg = source;
            } else if (file.type == "GFXF" && project.gfxf.kind == FileSource::Kind::None) {
                project.gfxf = source;
            } else if (file.type == "CRMD") {
                project.crmds.push_back({source, file.crowd});
            } else if (file.type == "VOXL") {
                const auto entity = voxlEntities.find(file.hash);
                project.voxls.push_back(
                    {source, file.hash, entity == voxlEntities.end() ? std::string() : entity->second});
            }
        }
        project.settings = ProjectSettings::getInstance().getValues();
        return project;
    }

    std::vector<std::string> keepSourceFiles(const std::filesystem::path& workDirectory,
        const std::filesystem::path& keptDirectory, const std::string& keptName,
        const std::vector<std::string>& extensions) {
        std::filesystem::create_directories(keptDirectory);
        std::vector<std::string> kept;
        for (const std::string& extension : extensions) {
            const std::filesystem::path source = workDirectory / ("output" + extension);
            if (!std::filesystem::is_regular_file(source)) {
                continue;
            }
            std::filesystem::copy_file(
                source, keptDirectory / (keptName + extension), std::filesystem::copy_options::overwrite_existing);
            kept.push_back(extension);
        }
        return kept;
    }

    std::string listOfFiles(const std::vector<std::string>& names) {
        std::string list;
        for (size_t index = 0; index < names.size(); ++index) {
            list += (index == 0 ? "" : index + 1 == names.size() ? " and " : ", ") + names[index];
        }
        return list;
    }

    std::optional<std::filesystem::path> smfDirectoryForContent(const std::filesystem::path& contentDirectory) {
        const std::filesystem::path content = withoutTrailingSeparator(contentDirectory);
        const std::filesystem::path mods = content.parent_path().parent_path();
        if (toLower(content.filename().string()) != "content" || toLower(mods.filename().string()) != "mods") {
            return std::nullopt;
        }
        const std::filesystem::path smfDirectory = mods.parent_path();
        if (!std::filesystem::is_regular_file(smfDirectory / "Deploy.exe")) {
            return std::nullopt;
        }
        return smfDirectory;
    }

    namespace {
        /// Runs @p executable in @p directory, after closing HITMAN and releasing the scanned RPKGs.
        unsigned long runSmf(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& executable,
            const std::vector<std::wstring>& arguments, const std::filesystem::path& logFile) {
            const std::string name = executable.filename().string();
            require(std::filesystem::is_regular_file(executable),
                "Could not find Simple Mod Framework's " + name + " at " + executable.string() + ".");
            ensureHitmanClosed(hitmanDirectory);
            // The scanned packages keep the RPKGs open, which stops SMF from writing its patch RPKGs.
            // 007 First Light's packages are not HITMAN's, so they can stay open.
            if (Rpkg::partitionManager != nullptr && Rpkg::gameVersion != Rpkg::GAME_KNT) {
                free_partition_manager(Rpkg::partitionManager);
                Rpkg::partitionManager = nullptr;
                Rpkg::extractionDataInitComplete = false;
            }
#ifdef _WIN32
            std::filesystem::create_directories(logFile.parent_path());
            constexpr int attempts = 2;
            // A mod of a big 007 First Light level has thousands of textures, which take SMF over 15 minutes.
            constexpr std::chrono::minutes timeout(60);
            for (int attempt = 1; attempt <= attempts; ++attempt) {
                info() << "Deploying mods with Simple Mod Framework (log: " << logFile.string() << ")";
                unsigned long exitCode = 0;
                if (runLoggedCommand(executable, arguments, executable.parent_path(), logFile, timeout, exitCode) ==
                    CommandResult::Finished) {
                    return exitCode;
                }
                log(LogLevel::Warning,
                    name + " did not finish within " + std::to_string(timeout.count()) + " minutes and was stopped.");
            }
            throw std::runtime_error(
                "Simple Mod Framework's " + name + " did not finish; see " + logFile.string() + ".");
#else
            (void)arguments;
            (void)logFile;
            throw std::runtime_error("Deploying with Simple Mod Framework is only supported on Windows.");
#endif
        }
    } // namespace

    void deployWithSmf(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& smfDirectory,
        const std::filesystem::path& logFile) {
        const unsigned long exitCode = runSmf(hitmanDirectory, smfDirectory / "Deploy.exe", {}, logFile);
        require(exitCode == 0,
            "Simple Mod Framework's Deploy.exe failed with exit code " + std::to_string(exitCode) + "; see " +
                logFile.string() + ".");
        info() << "Deploy finished.";
    }

    std::string smfV3DeployError(const std::string& deployLog) {
        // "<time>\t<level>\t<module>\t<place>\t<message>"; a message may go on over more lines.
        std::istringstream lines(deployLog);
        for (std::string line; std::getline(lines, line);) {
            std::istringstream fields(line);
            std::string time, level, module, place, message;
            if (std::getline(fields, time, '\t') && std::getline(fields, level, '\t') && level == "ERROR" &&
                std::getline(fields, module, '\t') && std::getline(fields, place, '\t')) {
                std::getline(fields, message);
                if (!message.empty() && message.back() == '\r') {
                    message.pop_back();
                }
                return message.empty() ? "an error without a message" : message;
            }
        }
        return {};
    }

    void deployWithSmfV3(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& smfV3Directory,
        const std::filesystem::path& logFile) {
        const Json5Value config = readJson5File(smfV3Directory / "config.json");
        const Json5Value* alternative = config.member("useAlternativeOutputDirectory");
        require(!alternative || alternative->type == Json5Value::Type::Null ||
                (alternative->type == Json5Value::Type::Boolean && !alternative->boolean),
            "SMF v3 is set to an alternative output directory, where the deployed files can't be checked. Turn that "
            "off "
            "in SMF v3's settings.");
        if (const Json5Value* game = config.member("gamePath"); game && !game->text.empty()) {
            std::error_code error;
            require(std::filesystem::equivalent(std::filesystem::u8path(game->text), hitmanDirectory / "Retail", error),
                "SMF v3 deploys to " + game->text + ", not to the HITMAN in " + hitmanDirectory.string() + ".");
        }
        const std::filesystem::path deployLog = smfV3Directory / "Deploy.log";
        std::error_code ignored;
        const auto logTimeBefore = std::filesystem::last_write_time(deployLog, ignored);
        const bool hadLog = !ignored;
        const unsigned long exitCode =
            runSmf(hitmanDirectory, smfV3Directory / smfV3ExecutableName, {L"deploy", L"--non-interactive"}, logFile);
        // SMF v3 can finish with exit code 0 after an error, so its own log decides.
        const auto logTime = std::filesystem::last_write_time(deployLog, ignored);
        require(!ignored && (!hadLog || logTime > logTimeBefore),
            "SMF v3 did not write its Deploy.log (exit code " + std::to_string(exitCode) + "); see " +
                logFile.string() + ".");
        const std::vector<char> contents = readBinaryFile(deployLog);
        const std::string error = smfV3DeployError({contents.begin(), contents.end()});
        require(error.empty(), "SMF v3 could not deploy: " + error + " See " + deployLog.string() + ".");
        // What is wrong with a mod is only in its error report.
        const std::filesystem::path report = smfV3Directory / "debug" / "error.txt";
        require(exitCode == 0,
            "SMF v3's deployment failed with exit code " + std::to_string(exitCode) + "; see " +
                (std::filesystem::is_regular_file(report, ignored) ? report : logFile).string() + ".");
        info() << "Deploy finished.";
    }

    void writeScatterData(const GenerationOptions& options, const Mission& mission, const std::string& chunk,
        const std::vector<Scda::Built>& built, MissionResult& result) {
        for (const Scda::Built& one : built) {
            // A converted container's SCDA replaces the official one, in its own chunk.
            std::string oneChunk = chunk;
            if (one.path.empty()) {
                if (const std::optional<ResourceInfo> resource = getResourceInfo(one.hash)) {
                    oneChunk = baseChunk(resource->partition);
                }
            }
            writeMissionFile(options, mission, {one.hash, "SCDA", oneChunk, {}}, one.file, result);
            const std::filesystem::path& metadata = options.smfV3Directory.empty() ? one.metaFile : one.metadataFile;
            std::filesystem::copy_file(metadata,
                options.contentDirectory / contentChunkFolder(options, oneChunk) / slugify(mission.name) /
                    metadata.filename(),
                std::filesystem::copy_options::overwrite_existing);
        }
    }

    std::vector<char> deployedContents(const std::string& type, const std::filesystem::path& file) {
        if (type != "GFXF") {
            return readBinaryFile(file);
        }
        // The game reads a GFXF with or without the element count the official files have, so a GFXF matches when it
        // holds the same GFX; the extracted resource is that GFX already.
        const std::vector<unsigned char> gfx = Gfxf::loadGfxFromFile(file.string());
        return {gfx.begin(), gfx.end()};
    }

    void verifyDeployedFiles(const GenerationOptions& options, std::vector<MissionResult>& results,
        const std::filesystem::path& workDirectory) {
        initRpkg(options.hitmanDirectory, options.blenderExecutable, workDirectory);
        const std::filesystem::path root = options.contentDirectory.parent_path();
        const std::filesystem::path verifyDirectory = workDirectory / "deployed";
        std::map<std::string, std::vector<std::pair<std::string, std::filesystem::path>>> filesByHash;
        for (const MissionResult& result : results) {
            if (result.error.empty()) {
                for (const GeneratedFile& file : result.files) {
                    filesByHash[file.hash].emplace_back(result.mission.scene, root / file.relativePath);
                }
            }
        }
        size_t verified = 0;
        for (MissionResult& result : results) {
            if (!result.error.empty()) {
                continue;
            }
            for (const GeneratedFile& file : result.files) {
                const std::optional<ResourceInfo> resourceInfo = getResourceInfo(file.hash);
                if (!resourceInfo.has_value()) {
                    result.error = "The deployed RPKGs do not contain " + file.type + " " + file.hash + ".";
                    break;
                }
                std::filesystem::path deployedFile;
                std::vector<char> deployed;
                try {
                    deployedFile = extractResource(options.hitmanDirectory, file.hash, file.type, verifyDirectory);
                    deployed = deployedContents(file.type, deployedFile);
                } catch (const std::exception& error) {
                    result.error = "Could not check the deployed " + file.type + " " + file.hash + ": " + error.what();
                    log(LogLevel::Error, result.mission.scene + ": " + result.error);
                    break;
                }
                const auto contents = [&file](const std::filesystem::path& path) {
                    return deployedContents(file.type, path);
                };
                if (deployed == contents(root / file.relativePath)) {
                    detail() << "Deployed " << file.type << " " << file.hash << " matches (" << resourceInfo->partition
                             << ").";
                    ++verified;
                    continue;
                }
                const auto& owners = filesByHash[file.hash];
                const auto deployedOwner =
                    std::ranges::find_if(owners, [&](const auto& owner) { return contents(owner.second) == deployed; });
                if (deployedOwner != owners.end()) {
                    result.warnings.push_back(file.type + " " + file.hash + " is shared with " + deployedOwner->first +
                        ", whose generated file is the one deployed.");
                    ++verified;
                    continue;
                }
                result.error = "The deployed " + file.type + " " + file.hash + " (from " + resourceInfo->partition +
                    ") is not the generated file.";
                log(LogLevel::Error, result.mission.scene + ": " + result.error);
                break;
            }
        }
        info() << "Verified " << verified << " deployed resources.";
    }
} // namespace NavKit::Bulk
