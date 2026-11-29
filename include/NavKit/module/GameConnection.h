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
#include <string>

namespace NavPower {
    class Area;
    class NavMesh;
} // namespace NavPower

using easywsclient::WebSocket;

class GameConnection {
    explicit GameConnection();

public:
    static GameConnection& getInstance() {
        static GameConnection instance;
        return instance;
    }

    ~GameConnection();

    /// Opens the editor connection. With @p logFailure false, a failed attempt is not logged.
    int connectToGame(bool logFailure = true);

    [[nodiscard]] int closeConnection() const;

    [[nodiscard]] int rebuildEntityTree() const;

    [[nodiscard]] int listNavKitSceneEntities() const;

    /// Sends @p message to the editor. Returns 1 if the editor connection is not open.
    [[nodiscard]] int sendMessage(const std::string& message) const;

    /// Waits up to @p timeout for messages from the editor and passes each to @p onMessage. Returns 1 if the editor
    /// connection is not open.
    [[nodiscard]] int pollMessages(
        std::chrono::milliseconds timeout, const std::function<void(const std::string&)>& onMessage) const;

private:
    void sendHelloMessage() const;

#ifdef _WIN32
    WSADATA wsaData{};
    bool winsockInitialized = false;
#endif
    std::unique_ptr<WebSocket> ws;
};
