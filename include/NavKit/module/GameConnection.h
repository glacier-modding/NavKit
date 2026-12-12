#pragma once

#include <vector>
#include "../../easywsclient/easywsclient.hpp"
#ifdef _WIN32
#pragma comment(lib, "ws2_32")
#include <WinSock2.h>
#endif
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace NavPower {
    class Area;
    class NavMesh;
} // namespace NavPower

using easywsclient::WebSocket;

class GameConnection {
    explicit GameConnection();

public:
    /// The address of NavKitSDKMod's WebSocket server in the game.
    static const std::string NAVKIT_SDK_MOD_URL;

    static GameConnection& getInstance() {
        static GameConnection instance;
        return instance;
    }

    ~GameConnection();

    /// Opens the NavKitSDKMod connection. With @p logFailure false, a failed attempt is not logged.
    int connectToGame(bool logFailure = true);

    [[nodiscard]] int closeConnection() const;

    [[nodiscard]] int rebuildEntityTree() const;

    [[nodiscard]] int listNavKitSceneEntities() const;

    /// Sends @p message to NavKitSDKMod. Returns 1 if the NavKitSDKMod connection is not open.
    [[nodiscard]] int sendMessage(const std::string& message) const;

    /// Waits up to @p timeout for messages from NavKitSDKMod and passes each to @p onMessage. Returns 1 if the
    /// NavKitSDKMod connection is not open.
    [[nodiscard]] int pollMessages(
        std::chrono::milliseconds timeout, const std::function<void(const std::string&)>& onMessage) const;

    /// The NavKitSDKMod version in its welcome message, such as "v1.0.0". It is empty when the welcome message has no
    /// version, and nothing when @p message is not a welcome message.
    [[nodiscard]] static std::optional<std::string> welcomeVersion(const std::string& message);

    // The game NavKitSDKMod's welcome message names, such as "HM3", or "HM3" for a mod from before it named one.
    [[nodiscard]] static std::optional<std::string> welcomeGame(const std::string& message);

    /// Whether NavKit asks NavKitSDKMod in @p game for the meshes with collision only. HITMAN 3 and 007 First Light
    /// send every mesh, as the brick export and PRIM scene meshes show them all; an ALOC scene mesh leaves out the ones
    /// without an ALOC. Hitman: Absolution has no ALOCs, so only its mod knows which meshes have collision: from v1.7.0
    /// it sends every mesh and says which ones do, and before that it can only leave the others out.
    [[nodiscard]] static bool requestsOnlyCollidableMeshes(const std::string& game);

private:
    void sendHelloMessage() const;

    /// Passes the messages NavKitSDKMod has sent to @p onMessage, after checking its welcome message's version.
    void dispatchMessages(const std::function<void(const std::string&)>& onMessage) const;

    /// Tells the user to install the NavKitSDKMod version NavKit pins when the game runs another one. Shown once for
    /// each version the game runs.
    static void checkNavKitSDKModVersion(const std::string& runningVersion, const std::string& game);

#ifdef _WIN32
    WSADATA wsaData{};
    bool winsockInitialized = false;
#endif
    std::unique_ptr<WebSocket> ws;
    /// The game NavKitSDKMod's welcome message named on this connection, once it has come.
    mutable std::optional<std::string> connectedGame;
};
