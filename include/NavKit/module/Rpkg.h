#pragma once
#include <atomic>
#include <filesystem>
#include <mutex>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

struct PartitionManager;

enum ResourceType { NAVP, AIRG, TEXT, CRMD, GFXF, PRIM_RESOURCE, VOXL, SCDA_RESOURCE };

class Rpkg {
public:
    static void initExtractionData();

    static void checkHitmanVersion();

    /// Whether @p folder is a 007 First Light install: its Retail folder has 007FirstLight.exe.
    static bool isFirstLightFolder(const std::filesystem::path& folder);

    /// The install whose packages are scanned: the First Light Directory setting while gameVersion is GAME_KNT,
    /// otherwise the Hitman Directory.
    static std::filesystem::path gameFolder();

    /// Scans the packages of the game a loaded scene is from, GAME_HM3 or GAME_KNT, when they are not the ones
    /// scanned. Any other game, such as Hitman: Absolution, which has no RPKG files, changes nothing.
    static void useGame(const std::string& game);

    /// Scans the packages of gameFolder() again, in the background.
    static void rescan();

    static inline const std::string GAME_HM3 = "HM3";
    static inline const std::string GAME_KNT = "KNT";

    static bool canExtract();

    /// Extracts resources to the output folder's folder for @p type. Returns 0 on success.
    static int extractResourcesFromRpkgs(const std::vector<std::string>& hashes, ResourceType type);

    /// Extracts resources of the RPKG type @p rpkgType, such as "SCDA", to @p folder as <hash>.<rpkgType> (TEXT as
    /// .TGA and GFXF as .GFX). navkit-rpkg-lib writes every type that it does not convert as it is, so a new type needs
    /// nothing more. Returns 0 on success.
    static int extractResourcesFromRpkgs(
        const std::vector<std::string>& hashes, const std::string& rpkgType, const std::filesystem::path& folder);

    /// The hashes of all resources of the RPKG type @p rpkgType in the scanned RPKG files.
    static std::set<std::string> resourceHashesInRpkgs(const std::string& rpkgType);

    /// The hashes of the resources that @p hash references, in order.
    static std::vector<std::string> references(const std::string& hash);

    static std::string displayName(const std::string& hash, const std::string& ioiString);

    static std::string displayNameForHash(
        const std::map<std::string, std::string>& hashToIoiString, std::mutex& mutex, const std::string& hash);

    static bool extractionDataInitComplete;
    static std::atomic_bool extractionDataInitInProgress;
    static std::string gameVersion;
    static PartitionManager* partitionManager;

    static std::optional<std::jthread> backgroundWorker;
    static bool unknownGameVersion;
};
