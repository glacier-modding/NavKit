#include "../../include/NavKit/module/Rpkg.h"
#include <mutex>
#include <future>
#include "../../include/NavKit/util/Threading.h"
#include <fstream>

#include <cpptrace/from_current.hpp>

#include <navkit-rpkg-lib.h>
#include "../../include/QuickDigest/quickdigest5.hpp"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/Crmd.h"
#include "../../include/NavKit/module/Voxl.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/util/ErrorHandler.h"
#include "../../include/NavKit/util/FileUtil.h"
class NavKitSettings;

std::string Rpkg::gameVersion = "HM3";
bool Rpkg::extractionDataInitComplete = false;
std::atomic_bool Rpkg::extractionDataInitInProgress = false;
bool Rpkg::unknownGameVersion = false;
PartitionManager* Rpkg::partitionManager = nullptr;
HashList* Rpkg::hashList = nullptr;
std::map<std::string, HashListEntry> Rpkg::hashToHashListEntryMap{};
std::map<std::string, HashListEntry> Rpkg::ioiStringToHashListEntryMap{};
std::mutex Rpkg::hashMapsMutex;
std::optional<std::jthread> Rpkg::backgroundWorker{};

void Rpkg::initExtractionData() {
    extractionDataInitInProgress = true;
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::filesystem::path hitmanPath = std::filesystem::u8path(navKitSettings.hitmanFolder);
    if (!exists(hitmanPath)) {
        Logger::log(NK_ERROR, "Invalid hitman path.");
        extractionDataInitInProgress = false;
        return;
    }
    const std::string retailFolder = (hitmanPath / "Retail").string();
    Logger::log(NK_INFO, "Checking Hitman Platform.");
    checkHitmanVersion();
    if (unknownGameVersion) {
        extractionDataInitInProgress = false;
        return;
    }
    CPPTRACE_TRY {
        Logger::log(NK_INFO, "Scanning resource packages.");

        const unsigned int threadLimit = Threading::getMaxThreads();
        auto filteredHashListThread = std::async(threadLimit > 1 ? std::launch::async : std::launch::deferred, []() {
            Logger::log(NK_INFO, "Reading filtered hash list.");
            const std::filesystem::path hashListPath = FileUtil::getApplicationResourcePath("hash_list_filtered.txt");
            if (std::ifstream file(hashListPath); file.is_open()) {
                std::string line;
                while (std::getline(file, line)) {
                    if (line.find(".NAVP") != std::string::npos) {
                        if (const size_t commaPos = line.find(','); commaPos != std::string::npos) {
                            std::string hashPart = line.substr(0, commaPos);
                            std::string ioiString = line.substr(commaPos + 1);
                            if (!ioiString.empty() && ioiString.back() == '\r') {
                                ioiString.pop_back();
                            }
                            const size_t dotPos = hashPart.find('.');
                            const std::string navpHash =
                                dotPos != std::string::npos ? hashPart.substr(0, dotPos) : hashPart;
                            std::lock_guard lock(Navp::navpHashIoiStringMapMutex);
                            Navp::navpHashIoiStringMap[navpHash] = ioiString;
                        }
                    }
                    if (line.find(".AIRG") != std::string::npos) {
                        if (const size_t commaPos = line.find(','); commaPos != std::string::npos) {
                            std::string hashPart = line.substr(0, commaPos);
                            std::string ioiString = line.substr(commaPos + 1);
                            if (!ioiString.empty() && ioiString.back() == '\r') {
                                ioiString.pop_back();
                            }
                            const size_t dotPos = hashPart.find('.');
                            const std::string airgHash =
                                dotPos != std::string::npos ? hashPart.substr(0, dotPos) : hashPart;
                            std::lock_guard lock(Airg::airgHashIoiStringMapMutex);
                            Airg::airgHashIoiStringMap[airgHash] = ioiString;
                        }
                    }
                    if (line.find(".VOXL") != std::string::npos) {
                        if (const size_t commaPos = line.find(','); commaPos != std::string::npos) {
                            const std::string hashPart = line.substr(0, commaPos);
                            std::string ioiString = line.substr(commaPos + 1);
                            if (!ioiString.empty() && ioiString.back() == '\r') {
                                ioiString.pop_back();
                            }
                            std::lock_guard lock(Voxl::voxlHashIoiStringMapMutex);
                            Voxl::voxlHashIoiStringMap[hashPart.substr(0, hashPart.find('.'))] = ioiString;
                        }
                    }
                    if (line.find(".CRMD") != std::string::npos) {
                        if (const size_t commaPos = line.find(','); commaPos != std::string::npos) {
                            std::string hashPart = line.substr(0, commaPos);
                            std::string ioiString = line.substr(commaPos + 1);
                            if (!ioiString.empty() && ioiString.back() == '\r') {
                                ioiString.pop_back();
                            }
                            const size_t dotPos = hashPart.find('.');
                            const std::string crmdHash =
                                dotPos != std::string::npos ? hashPart.substr(0, dotPos) : hashPart;
                            std::lock_guard lock(Crmd::crmdHashIoiStringMapMutex);
                            Crmd::crmdHashIoiStringMap[crmdHash] = ioiString;
                        }
                    }
                    if (line.find(".GFXF") != std::string::npos) {
                        if (const size_t commaPos = line.find(','); commaPos != std::string::npos) {
                            std::string hashPart = line.substr(0, commaPos);
                            std::string ioiString = line.substr(commaPos + 1);
                            if (!ioiString.empty() && ioiString.back() == '\r') {
                                ioiString.pop_back();
                            }
                            const size_t dotPos = hashPart.find('.');
                            const std::string gfxfHash =
                                dotPos != std::string::npos ? hashPart.substr(0, dotPos) : hashPart;
                            std::lock_guard lock(Gfxf::gfxfHashIoiStringMapMutex);
                            Gfxf::gfxfHashIoiStringMap[gfxfHash] = ioiString;
                        }
                    }
                }
            }
            Logger::log(NK_INFO, "Done reading filtered hash list.");
        });

        partitionManager = scan_packages(retailFolder.c_str(), gameVersion.c_str(), Logger::rustLogCallback);
        extractionDataInitComplete = true;
        Logger::log(NK_INFO, "Done scanning resource packages.");

        filteredHashListThread.get();
        auto navpThread = std::async(threadLimit > 1 ? std::launch::async : std::launch::deferred, []() {
            const auto navpFilesInRpkgsRustStringList =
                get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, "NAVP", Logger::rustLogCallback);
            std::lock_guard lock(Navp::navpHashIoiStringMapMutex);
            std::set<std::string> navpFilesInRpkgs;

            for (int i = 0; i < navpFilesInRpkgsRustStringList->length; i++) {
                navpFilesInRpkgs.insert(std::string(get_string_from_list(navpFilesInRpkgsRustStringList, i)));
            }
            // Insert Navp files from RPKG into map
            for (const auto& navpHash : navpFilesInRpkgs) {
                if (!Navp::navpHashIoiStringMap.contains(navpHash)) {
                    Navp::navpHashIoiStringMap[navpHash] = navpHash;
                }
            }
            std::set<std::string> toErase;
            // Remove Navp files not in RPKG from map
            for (const auto& navpHash : Navp::navpHashIoiStringMap | std::views::keys) {
                if (!navpFilesInRpkgs.contains(navpHash)) {
                    toErase.insert(navpHash);
                }
            }
            for (const auto& navpHash : toErase) {
                Navp::navpHashIoiStringMap.erase(navpHash);
            }
        });

        auto airgThread = std::async(std::launch::deferred, []() {
            const auto airgFilesInRpkgsRustStringList =
                get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, "AIRG", Logger::rustLogCallback);
            std::lock_guard lock(Airg::airgHashIoiStringMapMutex);
            std::set<std::string> airgFilesInRpkgs;

            for (int i = 0; i < airgFilesInRpkgsRustStringList->length; i++) {
                airgFilesInRpkgs.insert(std::string(get_string_from_list(airgFilesInRpkgsRustStringList, i)));
            }
            // Insert Airg files from RPKG into map
            for (const auto& airgHash : airgFilesInRpkgs) {
                if (!Airg::airgHashIoiStringMap.contains(airgHash)) {
                    Airg::airgHashIoiStringMap[airgHash] = airgHash;
                }
            }
            std::set<std::string> toErase;
            // Remove Airg files not in RPKG from map
            for (const auto& airgHash : Airg::airgHashIoiStringMap | std::views::keys) {
                if (!airgFilesInRpkgs.contains(airgHash)) {
                    toErase.insert(airgHash);
                }
            }
            for (const auto& airgHash : toErase) {
                Airg::airgHashIoiStringMap.erase(airgHash);
            }
        });

        auto crmdThread = std::async(std::launch::deferred, []() {
            const auto crmdFilesInRpkgsRustStringList =
                get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, "CRMD", Logger::rustLogCallback);
            std::lock_guard lock(Crmd::crmdHashIoiStringMapMutex);
            std::set<std::string> crmdFilesInRpkgs;

            for (int i = 0; i < crmdFilesInRpkgsRustStringList->length; i++) {
                crmdFilesInRpkgs.insert(std::string(get_string_from_list(crmdFilesInRpkgsRustStringList, i)));
            }
            // Insert Crmd files from RPKG into map
            for (const auto& crmdHash : crmdFilesInRpkgs) {
                if (!Crmd::crmdHashIoiStringMap.contains(crmdHash)) {
                    Crmd::crmdHashIoiStringMap[crmdHash] = crmdHash;
                }
            }
            std::set<std::string> toErase;
            // Remove Crmd files not in RPKG from map
            for (const auto& crmdHash : Crmd::crmdHashIoiStringMap | std::views::keys) {
                if (!crmdFilesInRpkgs.contains(crmdHash)) {
                    toErase.insert(crmdHash);
                }
            }
            for (const auto& crmdHash : toErase) {
                Crmd::crmdHashIoiStringMap.erase(crmdHash);
            }
        });
        auto gfxfThread = std::async(std::launch::deferred, []() {
            RustStringList* gfxfFilesInRpkgsRustStringList =
                get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, "GFXF", Logger::rustLogCallback);
            if (gfxfFilesInRpkgsRustStringList == nullptr) {
                Logger::log(NK_ERROR, "Failed to list GFXF resources in RPKG files.");
                return;
            }
            std::set<std::string> gfxfFilesInRpkgs;
            for (uintptr_t i = 0; i < gfxfFilesInRpkgsRustStringList->length; ++i) {
                if (const char* hash = get_string_from_list(gfxfFilesInRpkgsRustStringList, i); hash != nullptr) {
                    gfxfFilesInRpkgs.insert(hash);
                }
            }
            free_rust_string_list(gfxfFilesInRpkgsRustStringList);
            std::lock_guard lock(Gfxf::gfxfHashIoiStringMapMutex);
            for (const auto& gfxfHash : gfxfFilesInRpkgs) {
                if (!Gfxf::gfxfHashIoiStringMap.contains(gfxfHash)) {
                    Gfxf::gfxfHashIoiStringMap[gfxfHash] = gfxfHash;
                }
            }
            std::set<std::string> toErase;
            for (const auto& gfxfHash : Gfxf::gfxfHashIoiStringMap | std::views::keys) {
                if (!gfxfFilesInRpkgs.contains(gfxfHash)) {
                    toErase.insert(gfxfHash);
                }
            }
            for (const auto& gfxfHash : toErase) {
                Gfxf::gfxfHashIoiStringMap.erase(gfxfHash);
            }
        });

        auto scdaThread = std::async(std::launch::deferred, []() {
            std::set<std::string> hashes = resourceHashesInRpkgs("SCDA");
            std::lock_guard lock(Scda::rpkgHashesMutex);
            Scda::rpkgHashes = std::move(hashes);
        });

        auto voxlThread = std::async(std::launch::deferred, []() {
            RustStringList* voxlFilesInRpkgsRustStringList =
                get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, "VOXL", Logger::rustLogCallback);
            if (voxlFilesInRpkgsRustStringList == nullptr) {
                Logger::log(NK_ERROR, "Failed to list VOXL resources in RPKG files.");
                return;
            }
            std::set<std::string> voxlFilesInRpkgs;
            for (uintptr_t i = 0; i < voxlFilesInRpkgsRustStringList->length; ++i) {
                if (const char* hash = get_string_from_list(voxlFilesInRpkgsRustStringList, i); hash != nullptr) {
                    voxlFilesInRpkgs.insert(hash);
                }
            }
            free_rust_string_list(voxlFilesInRpkgsRustStringList);
            std::lock_guard lock(Voxl::voxlHashIoiStringMapMutex);
            for (const auto& voxlHash : voxlFilesInRpkgs) {
                if (!Voxl::voxlHashIoiStringMap.contains(voxlHash)) {
                    Voxl::voxlHashIoiStringMap[voxlHash] = voxlHash;
                }
            }
            std::erase_if(Voxl::voxlHashIoiStringMap,
                [&voxlFilesInRpkgs](const auto& entry) { return !voxlFilesInRpkgs.contains(entry.first); });
        });

        // Disabling for now since it's not actually used yet
        // std::jthread hashListThread([]() {
        //     Logger::log(NK_INFO, "Getting full hash list.");
        //     getHashList();
        // });

        airgThread.get();
        crmdThread.get();
        gfxfThread.get();
        voxlThread.get();
        scdaThread.get();
        navpThread.get();
        // hashListThread.join();

        // Logger::log(NK_INFO, "Loading hash list into memory.");
        // RustStringList* hashListRustStringList = hash_list_get_all_hashes(hashList);
        // Logger::log(NK_INFO, "Total hash list entries: %d, adding entries...", hashListRustStringList->length);
        //
        // const int numThreads = std::thread::hardware_concurrency();
        // const int entriesPerThread = (hashListRustStringList->length + numThreads - 1) / numThreads;
        // std::vector<std::jthread> workers;
        //
        // for (int t = 0; t < numThreads; ++t) {
        //     workers.emplace_back([t, entriesPerThread, hashListRustStringList]() {
        //         const int start = t * entriesPerThread;
        //         const int end = std::min(start + entriesPerThread, static_cast<int>(hashListRustStringList->length));
        //         for (int i = start; i < end; i++) {
        //             std::string hash = hashListRustStringList->entries[i];
        //             const char* pathCStr = hash_list_get_path_by_hash(hashList, hash.c_str());
        //             std::string path = pathCStr ? pathCStr : "";
        //             const char* hintCStr = hash_list_get_hint_by_hash(hashList, hash.c_str());
        //             std::string ioiString = hintCStr ? hintCStr : "";
        //             auto typeInt = hash_list_get_resource_type_by_hash(hashList, hash.c_str());
        //             char typeChars[4];
        //             std::memcpy(typeChars, &typeInt, sizeof(typeInt));
        //             std::string type(typeChars, sizeof(typeChars));
        //
        //             std::lock_guard lock(hashMapsMutex);
        //             hashToHashListEntryMap.insert({hash, {hash, ioiString, type}});
        //             ioiStringToHashListEntryMap.insert({ioiString, {hash, ioiString, type}});
        //         }
        //     });
        // }
        // workers.clear();
        // Logger::log(NK_INFO, "Done getting full hash list.");
        Menu::updateMenuState();
        Logger::log(NK_INFO, "Done initializing.");
    }
    CPPTRACE_CATCH(const std::exception& e) {
        ErrorHandler::openErrorDialog(
            "Could not update NavKit settings. Ensure the Hitman Directory setting points to a valid Hitman World of "
            "Assassination installation directory.\n\nError message: " +
            std::string(e.what()) + "\n\nStack Trace:\n" + cpptrace::from_current_exception().to_string());
    }
    catch (...) {
        ErrorHandler::openErrorDialog(
            "Could not update NavKit settings. Ensure the Hitman Directory setting points to a valid Hitman World of "
            "Assassination installation directory.\n\nStack Trace: \n" +
            cpptrace::from_current_exception().to_string());
    }
    extractionDataInitInProgress = false;
}
/**

 *
 */
void Rpkg::checkHitmanVersion() {
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::string hitmanFolder = navKitSettings.hitmanFolder;
    static constexpr const char* GAME_VERSION = "3.290.1 hotfix 1";
    static std::map<std::string, std::string> gameHashes(
        {std::pair("031999023e2d4d350316f083bc166dfa", "epic"), // base game
            std::pair("9f824d724165b2541b866c4abe6791b1", "epic"), // ansel unlock
            std::pair("93f969b75ed8406fc219a294ea21d0ac", "steam"), // base game
            std::pair("e703184c1d35c23cdde965c34fe42752", "steam"), // ansel unlock
            std::pair("f746ca34f200d67711aac6530c43b4ff", "microsoft")});
    const std::filesystem::path hitmanPath = std::filesystem::u8path(hitmanFolder);
    const std::filesystem::path retailPath = hitmanPath / "Retail";
    const std::filesystem::path exePath = retailPath / "HITMAN3.exe";
    const std::filesystem::path runtimePackagePath = retailPath / "Runtime" / "chunk0.rpkg";
    const std::filesystem::path microsoftGameConfigPath = hitmanPath / "MicrosoftGame.Config";

    if (!(std::filesystem::exists(runtimePackagePath) || std::filesystem::exists(exePath))) {
        Logger::log(NK_ERROR, "HITMAN3.exe couldn't be located.");
    }

    if (std::filesystem::exists(runtimePackagePath) && !std::filesystem::exists(microsoftGameConfigPath)) {
        Logger::log(NK_ERROR, "The game config couldn't be located.");
    }
    std::string platform;
    if (std::filesystem::exists(runtimePackagePath)) {
        const std::string hash = QuickDigest5::fileToHash(microsoftGameConfigPath.string());
        platform = gameHashes.contains(hash) ? gameHashes[hash] : "undefined";
    } else {
        const std::string hash = QuickDigest5::fileToHash(exePath.string());
        platform = gameHashes.contains(hash) ? gameHashes[hash] : "undefined";
    }
    if (platform == "undefined") {
        Logger::log(NK_ERROR,
            "Unknown game version. If the game has recently updated, wait for a NavKit update to be released; the "
            "developers are already aware. If you're using a cracked version of the game, that's the problem.");
        unknownGameVersion = true;
    } else {
        Logger::log(
            NK_INFO, "Detected game platform: %s. Currently supported version: %s", platform.c_str(), GAME_VERSION);
    }
}

std::string Rpkg::displayName(const std::string& hash, const std::string& ioiString) {
    return ioiString.empty() ? hash : ioiString;
}

std::string Rpkg::displayNameForHash(
    const std::map<std::string, std::string>& hashToIoiString, std::mutex& mutex, const std::string& hash) {
    std::lock_guard lock(mutex);
    const auto entry = hashToIoiString.find(hash);
    return displayName(hash, entry == hashToIoiString.end() ? std::string{} : entry->second);
}

bool Rpkg::canExtract() {
    return extractionDataInitComplete && !unknownGameVersion;
}

int Rpkg::extractResourcesFromRpkgs(const std::vector<std::string>& hashes, const ResourceType type) {
    struct TypeInfo {
        const char* rpkgType;
        std::filesystem::path folder; // in the output folder
    };
    const TypeInfo info = type == NAVP ? TypeInfo{"NAVP", "navp"}
        : type == AIRG                 ? TypeInfo{"AIRG", "airg"}
        : type == CRMD                 ? TypeInfo{"CRMD", "crmd"}
        : type == GFXF                 ? TypeInfo{"GFXF", "gfxf"}
        : type == VOXL                 ? TypeInfo{"VOXL", "voxl"}
        : type == PRIM_RESOURCE        ? TypeInfo{"PRIM", "prim"}
        : type == SCDA_RESOURCE        ? TypeInfo{"SCDA", std::filesystem::path(Scda::FOLDER_NAME) / "rpkg"}
                                       : TypeInfo{"TEXT", "tga"};
    return extractResourcesFromRpkgs(
        hashes, info.rpkgType, std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / info.folder);
}

int Rpkg::extractResourcesFromRpkgs(
    const std::vector<std::string>& hashes, const std::string& rpkgType, const std::filesystem::path& folder) {
    CPPTRACE_TRY {
        const std::filesystem::path hitmanPath = std::filesystem::u8path(NavKitSettings::getInstance().hitmanFolder);
        const std::string runtimeFolder = (hitmanPath / "Runtime").string();
        const std::string resourceFolder = folder.string();
        std::vector<const char*> hashPtrs(hashes.size());
        for (size_t i = 0; i < hashes.size(); ++i) {
            hashPtrs[i] = hashes[i].c_str();
        }
        extract_resources_from_rpkg(runtimeFolder.c_str(), hashPtrs.data(), hashes.size(), partitionManager,
            resourceFolder.c_str(), rpkgType.c_str(), Logger::rustLogCallback);
    }
    CPPTRACE_CATCH(const std::exception& e) {
        std::string msg = "Error extracting Resources.";
        msg += e.what();
        msg += " Stack trace: ";
        msg += cpptrace::from_current_exception().to_string();
        Logger::log(NK_ERROR, msg.c_str());
        return -1;
    }
    catch (...) {
        Logger::log(NK_ERROR, "Error extracting Resource.");
        return -1;
    }
    return 0;
}

std::set<std::string> Rpkg::resourceHashesInRpkgs(const std::string& rpkgType) {
    std::set<std::string> hashes;
    RustStringList* list =
        get_all_resources_hashes_by_type_from_rpkg_files(partitionManager, rpkgType.c_str(), Logger::rustLogCallback);
    if (list == nullptr) {
        Logger::log(NK_ERROR, "Failed to list %s resources in RPKG files.", rpkgType.c_str());
        return hashes;
    }
    for (uintptr_t i = 0; i < list->length; ++i) {
        if (const char* hash = get_string_from_list(list, i); hash != nullptr) {
            hashes.insert(hash);
        }
    }
    free_rust_string_list(list);
    return hashes;
}

int Rpkg::getHashList() {
    const auto ret =
        get_hash_list_from_file_or_repo(NavKitSettings::getInstance().outputFolder.c_str(), Logger::rustLogCallback);
    if (ret == nullptr) {
        return -1;
    }
    hashList = ret;
    return 0;
}
