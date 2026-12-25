#pragma once

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../module/BrickModExport.h"
#include "../util/GfxMapSvg.h"

/// The live-game steps shared by the end-to-end integration test and the demo mod generator: launching HITMAN on a
/// scene, extracting the scene through the NavKitSDKMod connection, and building the GLB, NAVP and AIRG from it.
namespace NavKit::LivePipeline {
    using Deadline = std::chrono::steady_clock::time_point;

    /// Detail is step-by-step progress (socket calls, scan details); Info is the operations and their results.
    enum class LogLevel { Detail, Info, Warning, Error };
    using LogSink = std::function<void(LogLevel level, const std::string& message)>;

    /// Sends this library's messages to @p sink instead of stdout and stderr. The sink may be called from any thread.
    void setLogSink(LogSink sink);
    void log(LogLevel level, const std::string& message);

    /// Where Glacier2Glb.py, hash_list_filtered.txt and the other NavKit resources are read from; by default the
    /// executable's folder, as in an installed NavKit.
    void setResourceDirectory(const std::filesystem::path& directory);
    std::filesystem::path resourceFile(const std::string& name);

    void require(bool condition, std::string_view message);

    /// Thrown from a step that stopped because cancel() was called.
    class Cancelled : public std::runtime_error {
    public:
        Cancelled() : std::runtime_error("Stopped because the tool is closing.") {}
    };

    /// Asks the steps running on any thread to stop: waits for the game and polling loops end at their next check,
    /// and a process started with runLoggedCommand is stopped. Work done inside NavKit itself, such as building a
    /// NAVP or AIRG, finishes its step first.
    void cancel();
    void resetCancel();
    [[nodiscard]] bool cancelRequested();
    /// Throws Cancelled when cancel() was called.
    void throwIfCancelled();
    /// Waits @p duration, or less when cancel() is called; false when it was.
    bool sleepUnlessCancelled(std::chrono::steady_clock::duration duration);

    void configureConsoleWidth();

    void requireNonEmptyFile(const std::filesystem::path& path, std::string_view description);

    /// The Hitman, Hitman: Absolution, Blender and output paths from the repository's NavKit.ini, overridden by a
    /// NavKit.ini beside the executable when there is one.
    struct ConfiguredPaths {
        std::string hitman;
        std::string blender;
        std::string output;
        std::string absolution;
        std::string firstLight;
    };

    ConfiguredPaths readConfiguredPaths(
        const std::filesystem::path& executablePath, const std::filesystem::path& defaultIniPath);

    /// Points the SDK's [sdk] auto_load_scene at @p scenePath until restore() or destruction.
    class ScopedAutoLoadScene {
    public:
        ScopedAutoLoadScene(const std::filesystem::path& modsIni, const std::string& scenePath);
        ~ScopedAutoLoadScene();
        ScopedAutoLoadScene(const ScopedAutoLoadScene&) = delete;
        ScopedAutoLoadScene& operator=(const ScopedAutoLoadScene&) = delete;

        void restore();

    private:
        std::filesystem::path modsIni;
        std::vector<std::string> originalSettings;
        bool restored = false;
    };

    /// Initializes the RPKG extraction data from the Hitman installation in NavKitSettings.
    void initRpkg(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& blenderExecutable,
        const std::filesystem::path& outputDirectory);

    /// Launches HITMAN through Steam and connects to NavKitSDKMod, trying every second.
    void launchHitmanAndWaitForNavKitSDKMod(
        const std::filesystem::path& hitmanDirectory, std::string_view gameVersion, Deadline deadline);

    /// Initializes the RPKG extraction data from the 007 First Light installation @p firstLightDirectory, the folder
    /// holding Retail\007FirstLight.exe, as a First Light scene uses it.
    void initFirstLightRpkg(const std::filesystem::path& firstLightDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Launches 007 First Light through Steam, or finds it running, and connects to NavKitSDKMod, trying every second.
    void launchFirstLightAndWaitForNavKitSDKMod(const std::filesystem::path& firstLightDirectory, Deadline deadline);

    /// On the open NavKitSDKMod connection, waits until the game has a player, in whatever scene, checking every
    /// second.
    void waitForPlayer(const std::string& gameName, Deadline deadline);

    /// The player's position in a NavKitSDKMod hitmanEntity message, or nothing for any other message.
    std::optional<std::array<float, 3>> playerPositionIn(const std::string& message);

    /// On the open NavKitSDKMod connection, where the player is, asking every second until @p deadline.
    std::array<float, 3> playerPosition(const std::string& gameName, Deadline deadline);

#ifdef _WIN32
    /// Brings HITMAN's window to the front and holds @p virtualKey down in it for @p duration.
    void holdKeyInHitman(
        const std::filesystem::path& hitmanDirectory, unsigned short virtualKey, std::chrono::milliseconds duration);

    /// Takes the pictures of the campaign of the mod @p exported in HITMAN, which runs its scene with a NavKitSDKMod
    /// connection, and adds them to the mod. Returns how many. Throws when there are none.
    size_t takeCampaignPictures(const std::filesystem::path& hitmanDirectory, BrickModExport::Exported& exported);
#endif

    /// Follows NavKitSDKMod's messages while HITMAN launches with auto_load_scene set to a scene, to tell when that
    /// mission is running and that it is the scene HITMAN loaded.
    class MissionLaunchTracker {
    public:
        /// Scenes starting with @p menuScenePrefix, such as Hitman: Absolution's main menu, which loads before the
        /// mission, are passed over.
        explicit MissionLaunchTracker(std::string scenePath, std::string menuScenePrefix = {});

        /// Takes a message from NavKitSDKMod: a sceneLoading event, or the reply to getHitmanEntity.
        void onNavKitSDKModMessage(const std::string& message);

        /// Whether the mission is running. Throws when HITMAN loaded another scene, or a mission is running but the
        /// editor never reported loading it.
        [[nodiscard]] bool launched() const;

    private:
        std::string scenePath;
        std::string wanted;
        std::string menuScenePrefix;
        bool loadConfirmed = false;
        bool playerExists = false;
        std::string otherScene;
    };

    /// On the open NavKitSDKMod connection, waits until a mission is running, checking every second, and requires the
    /// scene HITMAN loaded to be @p scenePath. Logs every 5 seconds while it waits. Scenes starting with
    /// @p menuScenePrefix are passed over, as MissionLaunchTracker does.
    void waitForMissionToLoad(const std::string& scenePath, Deadline deadline, const std::string& menuScenePrefix = {});

    /// The scenes of Hitman: Absolution's main menu, which loads before a mission auto_load_scene starts.
    inline constexpr std::string_view ABSOLUTION_MENU_SCENE_PREFIX = "assembly:/scenes/menu/";

    /// Requests a normal shutdown of every HITMAN3.exe from @p hitmanDirectory and waits for each to exit.
    void closeHitmanGame(const std::filesystem::path& hitmanDirectory);

    /// Enables the mod @p modId, @p modName, of the Simple Mod Framework v3 in @p smfDirectory, deploys every enabled
    /// mod, logging to @p deployLog, and starts HITMAN 3 (Steam) in the mod's scene @p sceneLoadPath with
    /// NavKitSDKMod's auto_load_scene, waiting up to @p startTimeout after the deployment until the mission is running.
    /// auto_load_scene is restored then, and HITMAN is left running.
    void deploySmfModAndStartScene(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& smfDirectory, const std::string& modId, const std::string& modName,
        const std::string& sceneLoadPath, const std::filesystem::path& deployLog, std::chrono::minutes startTimeout);

    /// Does so for the mod @p exported, takes the pictures of its campaign in its scene, and does so again, with them
    /// in the mod. When they can't be taken, HITMAN is left running and the campaign shows one of the game's.
    void deployExportedModAndStartScene(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& smfDirectory, BrickModExport::Exported& exported,
        const std::filesystem::path& deployLog, std::chrono::minutes startTimeout);

    bool isHitmanRunning(const std::filesystem::path& hitmanDirectory);

#ifdef _WIN32
    void terminateProcessTree(unsigned long processId);

    /// Stops every process this process started, and the processes they started. HITMAN, which Steam starts, is not
    /// one of them.
    void terminateChildProcesses();

    enum class CommandResult { Finished, TimedOut };

    /// Runs @p executable with @p arguments through cmd.exe without a console or any of this process's handles, with
    /// stdin from NUL and its output appended to @p logFile, and stops it after @p timeout. Started as a child that
    /// inherited the caller's handles, SMF's Deploy.exe waited forever on a child process that had already exited.
    /// Throws Cancelled, after stopping the process, when cancel() is called while it runs.
    CommandResult runLoggedCommand(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
        const std::filesystem::path& workingDirectory, const std::filesystem::path& logFile,
        std::chrono::minutes timeout, unsigned long& exitCode);
#endif

    /// Extracts the active scene into outputDirectory/output.nav.json and loads it, retrying until it has meshes.
    /// @p settleTime is waited before the first request and after a request that found no meshes; otherwise it
    /// retries every second. Call waitForMissionToLoad first: on some missions (Mendoza) asking for the scene while it
    /// is still loading crashes the game.
    void extractSceneFromRunningGame(const std::filesystem::path& outputDirectory, Deadline deadline,
        std::chrono::seconds settleTime = std::chrono::seconds(0));

    /// Extracts the scene's ALOCs, runs Glacier2Glb.py (output in outputDirectory/blender.log) and loads the glTF
    /// into Recast.
    /// With @p alsoWriteGlb, Blender also writes the same geometry to outputDirectory/output.glb.
    void extractAssetsAndBuildGlb(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory,
        bool alsoWriteGlb = false);

    /// Draws the map layers in memory from the scene, GLB and NAVP triangles in outputDirectory, and what
    /// Gfxf::extractMapResources extracted, with GfxMap.py. It does not touch the loaded scene or NAVP, so on Windows
    /// it can run beside buildAirg. Blender's log is outputDirectory/blender_map.log.
    GfxMapSvg::Map renderMapLayers(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Writes outputDirectory/output.blend from the scene and ALOCs already there. This is a separate Blender run
    /// because a .blend build adds the scene's volumes, which must stay out of the geometry the NAVP is built from.
    std::filesystem::path buildBlendFile(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Builds, saves and reloads outputDirectory/output.navp; the reloaded NAVP stays loaded.
    std::filesystem::path buildNavp(const std::filesystem::path& outputDirectory);

    /// Builds, saves and validates outputDirectory/output.airg from the loaded NAVP.
    std::filesystem::path buildAirg(const std::filesystem::path& outputDirectory);

    /// Hitman: Absolution's Steam app ID.
    inline constexpr std::string_view ABSOLUTION_STEAM_APP_ID = "203140";

    /// Sets up a Hitman: Absolution install so the next launch starts the story mission @p scenePath with NavKitSDKMod
    /// loaded, until restore() or destruction, which put back HMA.ini, sdk.ini, mods.ini and mods/NavKitSDKMod.ini
    /// as they were. NavKitSDKMod's [general] auto_load_scene starts the mission once the main menu is up; the game
    /// cannot boot straight into a mission. Also enables the SDK's SkipIntro mod and turns off the game's launcher and
    /// the SDK's update check, whose dialog would stop the launch.
    class ScopedAbsolutionStartScene {
    public:
        ScopedAbsolutionStartScene(const std::filesystem::path& absolutionDirectory, const std::string& scenePath);
        ~ScopedAbsolutionStartScene();
        ScopedAbsolutionStartScene(const ScopedAbsolutionStartScene&) = delete;
        ScopedAbsolutionStartScene& operator=(const ScopedAbsolutionStartScene&) = delete;

        void restore();

    private:
        /// Each file and its contents before, or nullopt when it did not exist.
        std::vector<std::pair<std::filesystem::path, std::optional<std::string>>> originals;
        bool restored = false;
    };

    /// Launches Hitman: Absolution through Steam and connects to NavKitSDKMod, trying every second. The game has a
    /// launcher that waits for Play unless ScopedAbsolutionStartScene set it up.
    void launchAbsolutionAndWaitForNavKitSDKMod(const std::filesystem::path& absolutionDirectory, Deadline deadline);

    /// Requests a normal shutdown of every HMA.exe from @p absolutionDirectory, and ends any still running 10 seconds
    /// later: in a mission the game asks to confirm quitting instead of closing.
    void closeAbsolution(const std::filesystem::path& absolutionDirectory);

    bool isAbsolutionRunning(const std::filesystem::path& absolutionDirectory);

    /// Extracts the scene's PRIMs from the Absolution install into outputDirectory/prim, with their diffuse textures
    /// when @p withTextures, runs Glacier2Glb.py on them (output in outputDirectory/blender.log) to write
    /// outputDirectory/output.glb from the levels of detail in @p lodMask, such as "10000000" for the most detailed
    /// only, and loads it into Recast. buildAbsolutionBlendFile uses the same levels of detail. Returns the PRIMs that
    /// could not be extracted.
    std::vector<std::string> extractAbsolutionPrimsAndBuildGlb(const std::filesystem::path& absolutionDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory,
        bool withTextures = false, const std::string& lodMask = "11111111");

    /// Extracts the scene's ALOCs from the Absolution install into outputDirectory/aloc, runs Glacier2Glb.py on them
    /// (output in outputDirectory/blender.log) to write outputDirectory/output.glb, and loads it into Recast.
    /// buildAbsolutionBlendFile then uses them too. Returns the ALOCs that could not be extracted.
    std::vector<std::string> extractAbsolutionAlocsAndBuildGlb(const std::filesystem::path& absolutionDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Loads the scene extracted earlier into outputDirectory/output.nav.json.
    void loadExtractedScene(const std::filesystem::path& outputDirectory);

    /// Writes outputDirectory/output.blend from the Absolution scene and PRIM or ALOC GLBs already there.
    std::filesystem::path buildAbsolutionBlendFile(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Builds a navmesh from the loaded GLB, with the scene's exclusion and region boxes, and makes it NavKit's loaded
    /// one.
    void buildNavMesh();

    /// Builds a navmesh from the loaded GLB as buildNavp does, then saves it, with its region masks, as
    /// outputDirectory/output.NMSH and checks it reads back with the same polygons.
    std::filesystem::path buildNmsh(const std::filesystem::path& outputDirectory);
} // namespace NavKit::LivePipeline
