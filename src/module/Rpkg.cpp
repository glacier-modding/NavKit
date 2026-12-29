#include "../../include/NavKit/module/Rpkg.h"
#include <mutex>
#include <future>
#include "../../include/NavKit/util/Threading.h"
#include <fstream>
#include <regex>
#include <stdexcept>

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

namespace {
    // The packages that something was read from, by file name, while partitionManager is of the same scan.
    std::mutex packagesMutex;
    std::map<std::string, std::shared_ptr<const RpkgFile>> packages;
} // namespace
std::optional<std::jthread> Rpkg::backgroundWorker{};

void Rpkg::initExtractionData() {
    extractionDataInitInProgress = true;
    extractionDataInitComplete = false;
    const std::filesystem::path hitmanPath = gameFolder();
    if (hitmanPath.empty() || !exists(hitmanPath)) {
        Logger::log(NK_ERROR, gameVersion == GAME_KNT ? "Invalid First Light path." : "Invalid hitman path.");
        extractionDataInitInProgress = false;
        return;
    }
    const std::string scanFolder = (gameVersion == GAME_HM2016_ALPHA ? hitmanPath : hitmanPath / "Retail").string();
    Logger::log(NK_INFO, "Checking Hitman Platform.");
    // This runs on the background worker, where an exception would end NavKit.
    try {
        checkHitmanVersion();
    } catch (const std::exception& e) {
        Logger::log(NK_ERROR, "Could not check the game version: %s", e.what());
        unknownGameVersion = true;
    }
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

        partitionManager = scan_packages(scanFolder.c_str(), gameVersion.c_str(), Logger::rustLogCallback);
        {
            std::lock_guard lock(packagesMutex);
            packages.clear();
        }
        if (partitionManager == nullptr) {
            throw std::runtime_error("The packages could not be scanned. The log has the reason.");
        }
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

        airgThread.get();
        crmdThread.get();
        gfxfThread.get();
        voxlThread.get();
        scdaThread.get();
        navpThread.get();
        Menu::updateMenuState();
        Logger::log(NK_INFO, "Done initializing.");
    }
    CPPTRACE_CATCH(const std::exception& e) {
        ErrorHandler::openErrorDialog(
            "Could not read the game's resource packages. Ensure the Hitman Directory or First Light Directory setting "
            "points to a valid installation directory.\n\nError message: " +
            std::string(e.what()) + "\n\nStack Trace:\n" + cpptrace::from_current_exception().to_string());
    }
    catch (...) {
        ErrorHandler::openErrorDialog(
            "Could not read the game's resource packages. Ensure the Hitman Directory or First Light Directory setting "
            "points to a valid installation directory.\n\nStack Trace: \n" +
            cpptrace::from_current_exception().to_string());
    }
    extractionDataInitInProgress = false;
}
/**

 *
 */
bool Rpkg::isFirstLightFolder(const std::filesystem::path& folder) {
    std::error_code error;
    return std::filesystem::is_regular_file(folder / "Retail" / "007FirstLight.exe", error);
}

bool Rpkg::isHitman2016AlphaFolder(const std::filesystem::path& folder) {
    std::error_code error;
    return std::filesystem::is_regular_file(folder / "hitman5.dll", error) &&
        std::filesystem::is_regular_file(folder / "Runtime" / "chunk0.rpkg", error);
}

std::filesystem::path Rpkg::gameFolder() {
    const NavKitSettings& settings = NavKitSettings::getInstance();
    return std::filesystem::u8path(gameVersion == GAME_KNT ? settings.firstLightFolder : settings.hitmanFolder);
}

void Rpkg::useGame(const std::string& game) {
    if ((game != GAME_HM3 && game != GAME_KNT) || game == gameVersion) {
        return;
    }
    if (game == GAME_HM3 && gameVersion == GAME_HM2016_ALPHA) {
        // The Hitman Directory has the Alpha, so there are no HITMAN 3 packages to switch to.
        return;
    }
    if (game == GAME_KNT && !NavKitSettings::getInstance().hasFirstLightFolder()) {
        Logger::log(NK_WARN, "Set the First Light Directory in NavKit Settings to read 007 First Light's resources.");
        return;
    }
    // Wait for a scan in progress, which reads gameVersion, before changing it.
    backgroundWorker.reset();
    gameVersion = game;
    Logger::log(
        NK_INFO, "Switching to the resource packages of %s.", game == GAME_KNT ? "007 First Light" : "HITMAN 3");
    rescan();
}

void Rpkg::rescan() {
    // Wait for a scan in progress, which reads gameVersion, before changing it.
    backgroundWorker.reset();
    if (gameVersion != GAME_KNT) {
        gameVersion = isHitman2016AlphaFolder(gameFolder()) ? GAME_HM2016_ALPHA : GAME_HM3;
    }
    extractionDataInitComplete = false;
    extractionDataInitInProgress = true;
    backgroundWorker.emplace(&Rpkg::initExtractionData);
}

void Rpkg::checkHitmanVersion() {
    unknownGameVersion = false;
    if (gameVersion == GAME_KNT) {
        // NavKit has no list of First Light's builds, so any is accepted.
        if (!isFirstLightFolder(gameFolder())) {
            Logger::log(
                NK_ERROR, "007FirstLight.exe couldn't be located in the First Light Directory's Retail folder.");
            unknownGameVersion = true;
        } else {
            Logger::log(NK_INFO, "Detected game: 007 First Light.");
        }
        return;
    }
    if (gameVersion == GAME_HM2016_ALPHA) {
        Logger::log(NK_INFO, "Detected game: Hitman (2016) Alpha.");
        return;
    }
    const NavKitSettings& navKitSettings = NavKitSettings::getInstance();
    const std::string hitmanFolder = navKitSettings.hitmanFolder;
    static constexpr const char* GAME_VERSION = "3.300.1";
    static std::map<std::string, std::string> gameHashes(
        {std::pair("023b684ad9e0270bed4a0a82d685a4bc", "epic"), // base game
            std::pair("feab6885268f174e57688f86f6fb9ac6", "epic"), // ansel unlock
            std::pair("440c835b019ab026dbb0aee48aa9552a", "steam"), // base game
            std::pair("fe1867aa38e373ef0592611416129c67", "steam"), // ansel unlock
            std::pair("52bce2e92012649190be408d51380492", "microsoft")});
    const std::filesystem::path hitmanPath = std::filesystem::u8path(hitmanFolder);
    const std::filesystem::path retailPath = hitmanPath / "Retail";
    const std::filesystem::path exePath = retailPath / "HITMAN3.exe";
    const std::filesystem::path runtimePackagePath = retailPath / "Runtime" / "chunk0.rpkg";
    const std::filesystem::path microsoftGameConfigPath = hitmanPath / "MicrosoftGame.Config";

    std::error_code error;
    const bool hasRuntimePackage = std::filesystem::is_regular_file(runtimePackagePath, error);
    // A Microsoft Store install has Retail\Runtime and MicrosoftGame.Config, a Steam or Epic one Retail\HITMAN3.exe.
    // Any other folder, such as a macOS install, has neither file to identify it by, so is not read.
    if (!hasRuntimePackage && !std::filesystem::is_regular_file(exePath, error)) {
        Logger::log(NK_ERROR,
            "HITMAN3.exe couldn't be located in the Hitman Directory's Retail folder. NavKit reads the resource "
            "packages of the Windows version of HITMAN World of Assassination (Steam, Epic or Microsoft Store).");
        unknownGameVersion = true;
        return;
    }
    if (hasRuntimePackage && !std::filesystem::is_regular_file(microsoftGameConfigPath, error)) {
        Logger::log(NK_ERROR, "The game config couldn't be located.");
        unknownGameVersion = true;
        return;
    }
    std::string platform;
    if (hasRuntimePackage) {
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
        const std::string runtimeFolder = (gameFolder() / "Runtime").string();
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

std::shared_ptr<const RpkgFile> Rpkg::packageOf(const std::string& hash) {
    // navkit-rpkg-lib knows which package wins; reading its answer is quicker than ordering the packages again.
    char* info = get_resource_info_json(hash.c_str(), partitionManager, Logger::rustLogCallback);
    const std::string json = info == nullptr ? "" : info;
    free_string(info);
    std::smatch match;
    static const std::regex partition(R"re("partition"\s*:\s*"([^"]+)")re");
    if (!std::regex_search(json, match, partition)) {
        throw std::runtime_error("it is not in the game's files");
    }
    const std::string name = match[1];
    std::lock_guard lock(packagesMutex);
    std::shared_ptr<const RpkgFile>& package = packages[name];
    if (!package) {
        package = std::make_shared<const RpkgFile>(gameFolder() / "Runtime" / name);
    }
    return package;
}

RpkgFile::Resource Rpkg::read(const std::string& hash, const bool withData) {
    if (hash.size() != 16 || hash.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos) {
        throw std::runtime_error("it is no resource hash");
    }
    return packageOf(hash)->read(std::stoull(hash, nullptr, 16), withData);
}

std::string Rpkg::hashName(const uint64_t id) {
    char name[17];
    std::snprintf(name, sizeof(name), "%016llX", static_cast<unsigned long long>(id));
    return name;
}

std::vector<std::string> Rpkg::references(const std::string& hash) {
    // navkit-rpkg-lib goes through every resource of the game for each call, which takes tens of milliseconds.
    std::vector<std::string> hashes;
    try {
        for (const uint64_t reference : read(hash, false).references) {
            hashes.push_back(hashName(reference));
        }
    } catch (const std::exception& error) {
        Logger::log(NK_DEBUG, "Could not read the references of %s: %s.", hash.c_str(), error.what());
    }
    return hashes;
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
