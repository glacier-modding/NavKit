#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

class UpdateChecker {
public:
    explicit UpdateChecker();

    ~UpdateChecker();

    UpdateChecker(const UpdateChecker&) = delete;

    UpdateChecker& operator=(const UpdateChecker&) = delete;

    static UpdateChecker& getInstance() {
        static UpdateChecker instance;
        return instance;
    }

    void openUpdateDialog(const std::string& message);

    static bool isVersionGreaterThan(const std::string& v1, const std::string& v2);

    void startUpdateCheck();

    void waitForUpdateCheck();

    void renderUpdatePopup();

private:
    static void performUpdateCheck();

    /// Reads the NavKitSDKMod version that a NavKit release pins. Returns an empty string if it pins none, or if
    /// GitHub cannot be reached.
    static std::string fetchPinnedNavKitSDKModVersion(const std::string& tag);

    /// Tells the user that the update needs a different NavKitSDKMod, and offers to open its release page.
    void showNavKitSDKModUpdateDialog();

    void performUpdate();

    std::thread updateThread;
    std::mutex mutex;
    std::string responseBody;
    bool updateCheckCompleted;
    bool isUpdateAvailable;
    std::string latestVersion;
    std::string latestNavKitSDKModVersion;
    std::string updateUrl;
    uint64_t updateSize = 0;
    std::string updateSha256;
};
