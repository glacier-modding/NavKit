#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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

    /// The Hitman, Blender and output paths from the repository's NavKit.ini, overridden by a NavKit.ini beside the
    /// executable when there is one.
    struct ConfiguredPaths {
        std::string hitman;
        std::string blender;
        std::string output;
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

    /// Follows NavKitSDKMod's messages while HITMAN launches with auto_load_scene set to a scene, to tell when that
    /// mission is running and that it is the scene HITMAN loaded.
    class MissionLaunchTracker {
    public:
        explicit MissionLaunchTracker(std::string scenePath);

        /// Takes a message from NavKitSDKMod: a sceneLoading event, or the reply to getHitmanEntity.
        void onNavKitSDKModMessage(const std::string& message);

        /// Whether the mission is running. Throws when HITMAN loaded another scene, or a mission is running but the
        /// editor never reported loading it.
        [[nodiscard]] bool launched() const;

    private:
        std::string scenePath;
        std::string wanted;
        bool loadConfirmed = false;
        bool playerExists = false;
        std::string otherScene;
    };

    /// On the open NavKitSDKMod connection, waits until a mission is running, checking every second, and requires the
    /// scene HITMAN loaded to be @p scenePath. Logs every 5 seconds while it waits.
    void waitForMissionToLoad(const std::string& scenePath, Deadline deadline);

    /// Requests a normal shutdown of every HITMAN3.exe from @p hitmanDirectory and waits for each to exit.
    void closeHitmanGame(const std::filesystem::path& hitmanDirectory);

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

    /// Draws the map layers (output_background.svg and output_NN.svg) in outputDirectory from the scene, GLB and NAVP
    /// JSON there, and what Gfxf::extractMapResources extracted, with GfxMap.py. It does not touch the loaded scene or
    /// NAVP, so on Windows it can run beside buildAirg. Returns Blender's log, outputDirectory/blender_map.log.
    std::filesystem::path renderMapLayers(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Writes outputDirectory/output.blend from the scene and ALOCs already there. This is a separate Blender run
    /// because a .blend build adds the scene's volumes, which must stay out of the geometry the NAVP is built from.
    std::filesystem::path buildBlendFile(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory);

    /// Builds, saves and reloads outputDirectory/output.navp; the reloaded NAVP stays loaded.
    std::filesystem::path buildNavp(const std::filesystem::path& outputDirectory);

    /// Builds, saves and validates outputDirectory/output.airg from the loaded NAVP.
    std::filesystem::path buildAirg(const std::filesystem::path& outputDirectory);
} // namespace NavKit::LivePipeline
