#pragma once

#include "../module/Project.h"
#include "../module/Scda.h"
#include "../util/GlacierBrick.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

/// Generates NavKit files for vanilla missions and writes them under the official resource hashes, in the layout
/// Simple Mod Framework expects: <content folder>/<chunk>/<mission>/<hash>.<type>. Shared by the NavKit Bulk Generation
/// Tool and the NavKit Demo Mod generator.
namespace NavKit::Bulk {
    struct Mission {
        std::string name;
        std::string scene;
    };

    /// A NAVP, AIRG or CRMD a scene uses, and the base chunk SMF must patch to replace it.
    struct SceneResource {
        std::string hash;
        std::string type;
        std::string chunk;
        std::set<std::string> ownerTblus;
        /// False for a resource the scene references that is not in the game's RPKGs, as a brand-new mission that a
        /// mod adds may reference the NAVP and AIRG that NavKit is to make for it. It has no chunk.
        bool inGame = true;
    };

    struct GeneratedFile {
        std::string hash;
        std::string type;
        /// Relative to the content folder's parent, for example content/chunk0/arrival/00F1BA373CABEEE1.NAVP.
        std::filesystem::path relativePath;
        std::string crowd;
    };

    struct MissionResult {
        Mission mission;
        std::string sceneHash;
        std::vector<GeneratedFile> files;
        std::vector<std::string> warnings;
        std::string error;
        bool smokeTested = false;
    };

    struct FileTypes {
        bool navp = true;
        bool airg = true;
        bool crmd = true;
        /// Needs Java for FFDec.
        bool gfxf = false;
        /// For the scene's NavKit scatter boxes, which mods add.
        bool scda = false;
        /// For the scene's voxel spaces, which flying agents such as drones find their way through.
        bool voxl = true;
        /// The scene as a Glacier brick, written with the kept source files, whose entities use the mission's files.
        bool brick = false;
    };

    struct GenerationOptions {
        std::filesystem::path hitmanDirectory;
        std::filesystem::path blenderExecutable;
        /// The folder files are written under, as <chunk>/<mission>/<hash>.<type>.
        std::filesystem::path contentDirectory;
        std::string gameVersion = "steam";
        FileTypes types;
        /// Also saves each mission's .nav.json, .glb, .gfx (when its map is built) and .blend under sourceDirectory.
        bool keepSceneFiles = false;
        /// Also saves a NavKit project, <mission>.nvproj.json, beside each mission's kept source files, which opens its
        /// scene, geometry and generated files. Keeps the source files even when keepSceneFiles is off.
        bool saveProjects = false;
        /// The folder kept source files are written under, as <mission>/<mission>.<extension>. Empty means
        /// defaultSourceDirectory(contentDirectory).
        std::filesystem::path sourceDirectory;
        /// Simple Mod Framework v3's folder when the files are for a v3 mod, else empty.
        std::filesystem::path smfV3Directory;
        /// The game's partitions by chunk number ("super" is chunk0), which v3 names a mod's chunk folders by.
        std::vector<std::string> partitionNames;
        /// Waited after the mission has launched, before the first scene request.
        std::chrono::seconds sceneSettleTime{0};
    };

    enum class Phase {
        FindingResources,
        LoadingScene,
        BuildingGlb,
        BuildingNavp,
        BuildingAirg,
        BuildingGfxf,
        BuildingScda,
        BuildingVoxl,
        BuildingCrmd,
        Saving
    };

    /// Called when generating a mission moves to another phase, with a description of it.
    using PhaseCallback = std::function<void(Phase phase, const std::string& description)>;

    std::string toLower(std::string value);
    std::string toUpper(std::string value);
    /// @p path normalized, without a trailing separator, so its parent is the folder above it.
    std::filesystem::path withoutTrailingSeparator(const std::filesystem::path& path);
    std::string slugify(const std::string& value);
    std::string normalizeHash(std::string hash);
    /// The runtime resource ID of a scene's entity template.
    std::string sceneTempHash(const std::string& scenePath);
    std::vector<char> readBinaryFile(const std::filesystem::path& path);

    struct ResourceReference {
        std::string hash;
        std::string type;
    };

    struct ResourceInfo {
        std::string hash;
        std::string type;
        std::string partition;
        std::vector<ResourceReference> references;
    };

    /// The latest version of a resource in the scanned RPKGs; needs LivePipeline::initRpkg first.
    std::optional<ResourceInfo> getResourceInfo(const std::string& hash);

    /// Walks the scene's entity templates and returns the NAVPs, AIRGs, CRMDs and GFXFs they reference, with the TBLUs
    /// of the templates that reference each CRMD (a crowd's TBLU, as the scene JSON gives it). One that is not in the
    /// game's RPKGs is returned with inGame false.
    std::vector<SceneResource> findSceneResources(const std::string& sceneHash);

    /// The mission scene NavKit's hash list names a NAVP, AIRG or GFXF after ("<scene>.navp", "<scene>_scene.airg" or
    /// "<location>/maps/<scene>/<scene>.swf"), in lower case, or empty when it has no name.
    std::string namedScene(const SceneResource& resource);

    struct DiscoveredMission {
        Mission mission;
        std::vector<SceneResource> resources;
    };

    /// Every mission scene that uses a NAVP or AIRG, from the names in NavKit's hash list, checked against the scanned
    /// RPKGs. Fills @p claimed, when given, with the hashes of the NAVPs and AIRGs these scenes use.
    std::vector<DiscoveredMission> discoverMissions(
        std::set<std::string>* claimed = nullptr, const std::function<void(size_t done, size_t total)>& progress = {});

    /// The IOI path NavKit names a new NAVP or AIRG of a scene by, as the game names its own:
    /// [<scene>.navp].pc_navp and [<scene>_scene.airg].pc_airg, in lower case, for scene <scene>.entity.
    std::string newSceneResourcePath(const std::string& scenePath, const std::string& type);

    /// "The Showstopper" for a story mission, otherwise "<location>: <scene>", as the demo mod names missions.
    std::string missionDisplayName(const std::string& scenePath);

    void resetNavKitState();
    void ensureHitmanClosed(const std::filesystem::path& hitmanDirectory);

    std::filesystem::path extractResource(const std::filesystem::path& hitmanDirectory, const std::string& hash,
        const std::string& type, const std::filesystem::path& folder);

    /// Launches HITMAN on the mission and extracts its scene into @p directory, then, for a smoke test, checks the
    /// game is still running 20 seconds later. A failed attempt is retried once in a fresh game with a longer wait.
    void runMissionInGame(const GenerationOptions& options, const Mission& mission,
        const std::filesystem::path& directory, bool smokeTest);

    /// <content folder's parent>/navkit-source. Source files stay out of the content folder because SMF would pack some
    /// of these file types into the RPKGs.
    std::filesystem::path defaultSourceDirectory(const std::filesystem::path& contentDirectory);

    /// The resources that a mission's brick uses: the scene's NAVP and AIRG, the CRMD written for each crowd in
    /// @p files, the VOXL of each voxel space (@p builtVoxls has those built for voxel spaces with none in the game,
    /// by entity ID), and each scatter's SCDA. Each generated file replaces the game's under its hash.
    GlacierBrick::Resources missionBrickResources(const GlacierBrick::Scene& scene,
        const std::vector<SceneResource>& resources, const std::vector<GeneratedFile>& files,
        const std::map<std::string, std::string>& builtVoxls);

    /// Where a mission's kept .nav.json, .glb, .gfx and .blend go: <source directory>/<mission>.
    std::filesystem::path sceneFilesDirectory(const std::filesystem::path& sourceDirectory, const Mission& mission);

    /// Deletes <content folder>/<any chunk>/<mission folder>, so a regenerated mission keeps no stale files.
    void clearMissionFolders(const std::filesystem::path& contentDirectory, const Mission& mission);

    /// Generates the selected file types for one mission into the content folder. A NAVP or AIRG named after another
    /// scene in @p listedScenes is left to that mission. A brand-new mission, one that a deployed mod adds, gets a new
    /// NAVP and AIRG, named by newSceneResourcePath and written with their SMF metadata, when its scene references
    /// none or references those names before they are in the game. Throws when the mission cannot be generated.
    void generateMission(const GenerationOptions& options, const Mission& mission,
        const std::set<std::string>& listedScenes, const std::filesystem::path& workDirectory, MissionResult& result,
        const PhaseCallback& onPhase = {});

    /// Copies each workDirectory/output<extension> there is, for @p extensions such as ".nav.json", to
    /// keptDirectory/<keptName><extension>, creating keptDirectory. Returns the extensions it kept, in order.
    std::vector<std::string> keepSourceFiles(const std::filesystem::path& workDirectory,
        const std::filesystem::path& keptDirectory, const std::string& keptName,
        const std::vector<std::string>& extensions);

    /// The NavKit project of a mission whose .nav.json and .glb were kept in keptDirectory as <keptName>.nav.json and
    /// .glb: those, and the NAVP, AIRG, GFXF, CRMDs and VOXLs in @p result's files, which are under contentDirectory's
    /// parent. @p voxlEntities gives the voxel space entity each built VOXL hash belongs to.
    ProjectFile missionProject(const MissionResult& result, const std::filesystem::path& contentDirectory,
        const std::filesystem::path& keptDirectory, const std::string& keptName,
        const std::map<std::string, std::string>& voxlEntities);

    /// @p names as a list for the log: "a", "a and b", "a, b and c".
    std::string listOfFiles(const std::vector<std::string>& names);

    /// Simple Mod Framework's folder when @p contentDirectory is <SMF>/Mods/<mod>/content.
    std::optional<std::filesystem::path> smfDirectoryForContent(const std::filesystem::path& contentDirectory);

    /// The Simple Mod Framework mod a content folder belongs to, from its manifest.json.
    struct SmfMod {
        std::string id;
        std::string name;
        bool hasOptions = false;
        /// The options SMF turns on when the mod is enabled, as SMF writes them in config.json's modOptions.
        std::vector<std::string> defaultOptions;
    };

    /// The mod <SMF>/Mods/<mod> that @p contentDirectory (<SMF>/Mods/<mod>/content) belongs to. A mod without a
    /// manifest is known by its folder name.
    SmfMod smfModForContent(const std::filesystem::path& contentDirectory);

    /// Enables @p mod in SMF's config.json as SMF's Mod Manager does, adding it last in the load order with its default
    /// options. Returns false when it was already enabled.
    bool enableSmfMod(const std::filesystem::path& smfDirectory, const SmfMod& mod);

    /// Enables @p mod in SMF v3's config.json, adding it last in the deploy order. Its options keep their defaults.
    /// Returns false when it was already enabled.
    bool enableSmfV3Mod(const std::filesystem::path& smfV3Directory, const SmfMod& mod);

    /// Why files can't be generated for an SMF v3 mod: SMF v3 is not in @p smfV3Directory, or @p contentDirectory is
    /// not a content folder of one of its mods. Empty when they can.
    std::string smfV3Problem(
        const std::filesystem::path& smfV3Directory, const std::filesystem::path& contentDirectory);

    /// The mod <SMF v3>/Mods/<mod> that @p contentDirectory is in.
    SmfMod smfV3ModForContent(
        const std::filesystem::path& smfV3Directory, const std::filesystem::path& contentDirectory);

    /// The names of the game's partitions in @p packageDefinition (the text of packagedefinition.txt), in chunk order.
    std::vector<std::string> partitionNamesIn(const std::string& packageDefinition);

    /// The text of an encrypted packagedefinition.txt. Throws when it isn't one.
    std::string decryptPackageDefinition(const std::vector<char>& encrypted);

    std::vector<std::string> readPartitionNames(const std::filesystem::path& hitmanDirectory);

    /// The folder in the content folder for a chunk's files: the chunk's name, or for an SMF v3 mod the partition's.
    std::string contentChunkFolder(const GenerationOptions& options, const std::string& chunk);

    /// What went wrong in an SMF v3 deployment, from its Deploy.log: the first error it logged, or empty.
    std::string smfV3DeployError(const std::string& deployLog);

    /// Runs SMF v3's deployment, logging to @p logFile, after closing HITMAN and releasing the scanned RPKGs.
    void deployWithSmfV3(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& smfV3Directory,
        const std::filesystem::path& logFile);

    /// Runs SMF's Deploy.exe, logging to @p logFile, after closing HITMAN and releasing the scanned RPKGs.
    void deployWithSmf(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& smfDirectory,
        const std::filesystem::path& logFile);

    /// Rescans the RPKGs and checks the latest version of every generated resource is the generated file. A resource
    /// two missions share deploys one of their files; the other mission gets a warning. Any other mismatch fails that
    /// mission.
    /// The name navkit-rpkg-lib gives an extracted resource: <hash>.<type>, except a GFXF, which it unpacks to
    /// <hash>.GFX.
    std::string extractedFileName(const std::string& hash, const std::string& type);

    /// Writes the SCDAs that were built for a mission to <chunk>/<mission> in the content folder, with their metadata
    /// (.meta.json, or .metadata.json for SMF v3), which SMF needs as the game has no such resources of its own.
    void writeScatterData(const GenerationOptions& options, const Mission& mission, const std::string& chunk,
        const std::vector<Scda::Built>& built, MissionResult& result);

    /// What verifyDeployedFiles compares for a resource of @p type in @p file: its bytes, or for a GFXF the GFX it
    /// holds, read from either a GFXF or a GFX file.
    std::vector<char> deployedContents(const std::string& type, const std::filesystem::path& file);

    void verifyDeployedFiles(const GenerationOptions& options, std::vector<MissionResult>& results,
        const std::filesystem::path& workDirectory);
} // namespace NavKit::Bulk
