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
struct HashList;

enum ResourceType { NAVP, AIRG, TEXT, CRMD, GFXF, PRIM_RESOURCE, VOXL, SCDA_RESOURCE };

class HashListEntry {
public:
    HashListEntry(const std::string& hash, const std::string& ioiString, const std::string& type) :
        hash(hash), ioiString(ioiString), type(type) {}

    std::string hash;
    std::string ioiString;
    std::string type;
};

class Rpkg {
public:
    static void initExtractionData();

    static void checkHitmanVersion();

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

    static int getHashList();

    static std::string displayName(const std::string& hash, const std::string& ioiString);

    static std::string displayNameForHash(
        const std::map<std::string, std::string>& hashToIoiString, std::mutex& mutex, const std::string& hash);

    static bool extractionDataInitComplete;
    static std::atomic_bool extractionDataInitInProgress;
    static std::string gameVersion;
    static PartitionManager* partitionManager;
    static HashList* hashList;
    static std::map<std::string, HashListEntry> hashToHashListEntryMap;
    static std::map<std::string, HashListEntry> ioiStringToHashListEntryMap;
    static std::mutex hashMapsMutex;

    static std::optional<std::jthread> backgroundWorker;
    static bool unknownGameVersion;
};
