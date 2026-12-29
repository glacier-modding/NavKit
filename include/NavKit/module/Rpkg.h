#pragma once
#include <atomic>
#include <filesystem>
#include <mutex>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../util/RpkgFile.h"

struct PartitionManager;

enum ResourceType { NAVP, AIRG, TEXT, CRMD, GFXF, PRIM_RESOURCE, VOXL, SCDA_RESOURCE };

class Rpkg {
public:
    static void initExtractionData();

    static void checkHitmanVersion();

    /// Whether @p folder is a 007 First Light install: its Retail folder has 007FirstLight.exe.
    static bool isFirstLightFolder(const std::filesystem::path& folder);

    /// Whether @p folder is an install of the Hitman (2016) Alpha, which has no Retail folder: hitman5.dll is beside
    /// its Runtime folder.
    static bool isHitman2016AlphaFolder(const std::filesystem::path& folder);

    /// The install whose packages are scanned: the First Light Directory setting while gameVersion is GAME_KNT,
    /// otherwise the Hitman Directory, which can be an install of HITMAN 3 or of the Hitman (2016) Alpha.
    static std::filesystem::path gameFolder();

    /// Scans the packages of the game a loaded scene is from, GAME_HM3 or GAME_KNT, when they are not the ones
    /// scanned. Any other game, such as Hitman: Absolution, which has no RPKG files, changes nothing.
    static void useGame(const std::string& game);

    /// Scans the packages of gameFolder() again, in the background. Unless gameVersion is GAME_KNT, sets it to the game
    /// that the Hitman Directory has: GAME_HM3 or GAME_HM2016_ALPHA.
    static void rescan();

    static inline const std::string GAME_HM3 = "HM3";
    static inline const std::string GAME_KNT = "KNT";
    static inline const std::string GAME_HM2016_ALPHA = "HM2016ALPHA";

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

    /// Reads the version of a resource that the game uses into memory, from any thread. Throws std::runtime_error when
    /// it can't. Without @p withData, only its type and references, which takes no reading once its package is open.
    static RpkgFile::Resource read(const std::string& hash, bool withData = true);

    /// The name of a resource by its ID: 16 hexadecimal digits.
    static std::string hashName(uint64_t id);

    /// The hashes of the resources that @p hash references, in order.
    static std::vector<std::string> references(const std::string& hash);

    static std::string displayName(const std::string& hash, const std::string& ioiString);

    static std::string displayNameForHash(
        const std::map<std::string, std::string>& hashToIoiString, std::mutex& mutex, const std::string& hash);

    static bool extractionDataInitComplete;
    static std::atomic_bool extractionDataInitInProgress;
    static std::string gameVersion;
    static PartitionManager* partitionManager;

    /// Which of the packages has the version of @p hash that the game uses.
    static std::shared_ptr<const RpkgFile> packageOf(const std::string& hash);

    static std::optional<std::jthread> backgroundWorker;
    static bool unknownGameVersion;
};
