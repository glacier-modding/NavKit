#include "../../include/NavKit/module/GameConnection.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include "../../extern/simdjson/simdjson.h"
#include <wx/app.h>
#include <wx/msgdlg.h>
#include <wx/utils.h>
#include "../../include/ConcurrentQueue/ConcurrentQueue.h"
#include "../../include/NavKit/NavKitConfig.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneExtract.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/UpdaterUtils.h"
#include "../../include/NavWeakness/NavPower.h"

// NavKitSDKMod's WebSocket server. 62858 is a phoneword for NAVKT.
const std::string GameConnection::NAVKIT_SDK_MOD_URL = "ws://localhost:62858/socket";

using easywsclient::WebSocket;

GameConnection::GameConnection() = default;

GameConnection::~GameConnection() {
#ifdef _WIN32
    if (winsockInitialized) {
        WSACleanup();
    }
#endif
}

int GameConnection::connectToGame(const bool logFailure) {
#ifdef _WIN32
    if (!winsockInitialized) {
        if (WSAStartup(MAKEWORD(2, 2), &wsaData)) {
            Logger::log(NK_ERROR, "GameConnection: WSAStartup Failed.");
            return 1;
        }
        winsockInitialized = true;
    }
#endif
    connectedGame.reset();
    ws.reset(WebSocket::from_url(NAVKIT_SDK_MOD_URL));
    if (!ws) {
        if (logFailure) {
            Logger::log(
                NK_ERROR, "GameConnection: Could not connect to game. Is the game running with NavKitSDKMod enabled?");
        }
        return 1;
    }
    sendHelloMessage();

    return 0;
}

int GameConnection::closeConnection() const {
    if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
        Logger::log(
            NK_ERROR, "GameConnection: closeConnection failed because the NavKitSDKMod connection is not open.");
        return 1;
    }
    const WebSocket::pointer wsp = &*ws;
    wsp->close();

    using clock = std::chrono::steady_clock;
    const auto start_time = clock::now();
    const auto timeout = std::chrono::seconds(2);

    while (ws && ws->getReadyState() != WebSocket::CLOSED) {
        if (clock::now() - start_time > timeout) {
            Logger::log(NK_WARN, "GameConnection: Timeout waiting for socket to close.");
            break;
        }

        ws->poll(10);
        ws->dispatch([&](const std::string& message) {
            Logger::log(NK_INFO, ("GameConnection: Received message during close attempt: " + message).c_str());
        });
    }

    if (ws && ws->getReadyState() == WebSocket::CLOSED) {
        Logger::log(NK_INFO, "GameConnection: NavKitSDKMod connection closed.");
    } else if (!ws) {
        Logger::log(NK_WARN, "GameConnection: NavKitSDKMod connection became invalid during close polling.");
    } else {
        Logger::log(NK_WARN, "GameConnection: Socket state is still '%d' after close attempt.",
            static_cast<int>(ws->getReadyState()));
    }

    return 0;
}

int GameConnection::rebuildEntityTree() const {
    std::stringstream m;
    m << R"({"type":"rebuildEntityTree"})";
    const std::string msg = m.str();
    ws->send(msg);
    if (!ws) {
        Logger::log(NK_ERROR, "GameConnection: rebuildEntityTree failed because the socket is not open.");
        return 1;
    }
    bool done = false;
    while (!done) {
        ws->poll();
        dispatchMessages([&](const std::string& message) {
            Logger::log(NK_INFO, ("Received message: " + message).c_str());
            if (message == R"({"type":"entityTreeRebuilt"})") {
                done = true;
            }
        });
    }
    return 0;
}

bool GameConnection::requestsOnlyCollidableMeshes(const std::string& game) {
    return game == Scene::GAME_HMA;
}

int GameConnection::listNavKitSceneEntities() const {
    std::stringstream m;
    // Which meshes to ask for depends on the game, which NavKitSDKMod's welcome message, the answer to NavKit's hello,
    // names. A mod too old to send one is in HITMAN 3.
    const auto welcomeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!connectedGame && std::chrono::steady_clock::now() < welcomeDeadline) {
        if (pollMessages(std::chrono::milliseconds(100), [](const std::string&) {})) {
            break;
        }
    }
    const std::string game = connectedGame.value_or(Scene::GAME_HM3);
    std::string onlyCollidableStr = requestsOnlyCollidableMeshes(game) ? "true" : "false";
    // The message ID tells NavKitSDKMod's reply to this request apart from replies to earlier ones.
    static std::atomic<int64_t> nextMessageId = 1;
    const int64_t messageId = nextMessageId++;
    const std::string errorReplyStart = R"({"msgId":)" + std::to_string(messageId) + R"(,"type":"error")";
    // A mod that knows markCollision sends every mesh after all, and says of each whether it has collision.
    m << R"({"type":"sendNavKitScene","msgId":)" << messageId << R"(,"onlyCollidable":)" << onlyCollidableStr
      << R"(,"markCollision":true})";
    const std::string msg = m.str();
    ws->send(msg);
    if (!ws) {
        Logger::log(NK_ERROR, "GameConnection: sendNavKitScene failed because the socket is not open.");
        return 1;
    }
    const auto file_write_queue = std::make_unique<rsj::ConcurrentQueue<std::string>>();
    const std::string SENTINEL_MESSAGE = "::DONE_WRITING::";
    std::atomic<bool> writeFailed = false;
    std::jthread writer_thread([&](std::stop_token stoken) {
        Logger::log(NK_INFO, "Writer thread started. Opening file...");
        const std::string outputFolder = NavKitSettings::getInstance().outputFolder;
        const std::filesystem::path outputFile = std::filesystem::u8path(outputFolder) / Scene::OUTPUT_SCENE_FILE_NAME;
        constexpr auto openMode = std::ios::binary | std::ios::app;
        std::ofstream f(outputFile, openMode);
        if (!f.is_open()) {
            Logger::log(NK_ERROR, "Writer thread failed to open output file: %s", outputFile.string().c_str());
            writeFailed = true;
            return;
        }

        std::error_code sizeError;
        std::uintmax_t bytesWritten = std::filesystem::file_size(outputFile, sizeError);
        if (sizeError) {
            bytesWritten = 0;
        }

        // A failed write puts the stream into a bad state where every later write is silently dropped,
        // so check each message, and on failure roll the file back to the last good size and retry.
        auto writeMessage = [&](const std::string& message) -> bool {
            constexpr int maxAttempts = 5;
            for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
                f.write(message.data(), static_cast<std::streamsize>(message.size()));
                f.flush();
                if (f) {
                    bytesWritten += message.size();
                    return true;
                }
                const int err = errno;
                Logger::log(NK_WARN, "Writer thread: write to '%s' failed (attempt %d of %d): %s",
                    outputFile.string().c_str(), attempt, maxAttempts, std::strerror(err));
                f.close();
                f.clear();
                std::this_thread::sleep_for(std::chrono::milliseconds(100 * attempt));
                std::error_code resizeError;
                std::filesystem::resize_file(outputFile, bytesWritten, resizeError);
                if (resizeError) {
                    Logger::log(
                        NK_WARN, "Writer thread: could not roll back output file: %s", resizeError.message().c_str());
                }
                f.open(outputFile, openMode);
            }
            return false;
        };

        while (!stoken.stop_requested()) {
            if (auto message_to_write = file_write_queue->try_pop(); message_to_write.has_value()) {
                if (message_to_write.value() == SENTINEL_MESSAGE) {
                    break;
                }
                if (!writeFailed && !writeMessage(message_to_write.value())) {
                    Logger::log(NK_ERROR, "Writer thread: giving up writing '%s'. The scene file is incomplete.",
                        outputFile.string().c_str());
                    writeFailed = true;
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        f.close();
        if (!f) {
            Logger::log(NK_ERROR, "Writer thread: failed to close '%s'.", outputFile.string().c_str());
            writeFailed = true;
        }
        Logger::log(NK_INFO, "Writer thread finished writing.");
    });

    bool done = false;
    bool requestFailed = false;
    int messagesReceived = 0;
    // A game that stops answering would otherwise leave this waiting forever.
    constexpr auto idleTimeout = std::chrono::minutes(5);
    auto lastMessageTime = std::chrono::steady_clock::now();
    while (!done) {
        if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
            Logger::log(NK_ERROR, "GameConnection: NavKitSDKMod connection closed unexpectedly.");
            file_write_queue->push(SENTINEL_MESSAGE);
            if (writer_thread.joinable()) {
                writer_thread.join();
            }
            return 1;
        }
        if (std::chrono::steady_clock::now() - lastMessageTime > idleTimeout) {
            Logger::log(NK_ERROR, "GameConnection: The game sent nothing for 5 minutes after %d entities; giving up.",
                messagesReceived);
            file_write_queue->push(SENTINEL_MESSAGE);
            if (writer_thread.joinable()) {
                writer_thread.join();
            }
            return 1;
        }

        ws->poll(10);
        if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
            continue;
        }

        dispatchMessages([&](const std::string& message) {
            messagesReceived++;
            lastMessageTime = std::chrono::steady_clock::now();
            if (message == "Done sending entities.") {
                done = true;
                return;
            }
            if (message == R"({"type":"entityTreeRebuilt"})") {
                Logger::log(NK_INFO, "Received entityTreeRebuilt message");
                return;
            }
            if (message == "Rebuilding tree.") {
                Logger::log(NK_INFO, "Rebuilding Entity Tree...");
                return;
            }
            if (message.find("Unknown NavKitSDKMod message type: sendNavKitScene") != std::string::npos) {
                Logger::log(NK_ERROR, "Failed to get entities from game. Is NavKitSDKMod up to date?");
                requestFailed = true;
                done = true;
                return;
            }
            if (message.starts_with(errorReplyStart)) {
                Logger::log(NK_ERROR, "Failed to get entities from game: %s", message.c_str());
                requestFailed = true;
                done = true;
                return;
            }
            // NavKitSDKMod events, such as sceneLoading, and replies to other requests are not part of the scene.
            if (message.starts_with(R"({"type":")") || message.starts_with(R"({"msgId":)")) {
                return;
            }

            file_write_queue->push(message);

            if (messagesReceived % 1000 == 0) {
                Logger::log(NK_INFO, "Entities received: %d", messagesReceived);
            }
        });
    }

    if (!requestFailed) {
        Logger::log(NK_INFO, "Received all entities (%d). Signaling writer thread to finish.", messagesReceived);
    }
    file_write_queue->push(SENTINEL_MESSAGE);

    writer_thread.join();

    if (requestFailed) {
        return 1;
    }
    if (writeFailed) {
        Logger::log(NK_ERROR, "Failed to save entities to file.");
        return 1;
    }
    Logger::log(NK_INFO, "Saved entities to file.");
    return 0;
}

int GameConnection::sendMessage(const std::string& message) const {
    if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
        return 1;
    }
    ws->send(message);
    return 0;
}

int GameConnection::pollMessages(
    const std::chrono::milliseconds timeout, const std::function<void(const std::string&)>& onMessage) const {
    if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
        return 1;
    }
    ws->poll(static_cast<int>(timeout.count()));
    if (!ws || ws->getReadyState() == WebSocket::CLOSED) {
        return 1;
    }
    dispatchMessages(onMessage);
    return 0;
}

void GameConnection::sendHelloMessage() const {
    ws->send(R"({"type":"hello","identifier":"NavKit"})");
}

std::optional<std::string> GameConnection::welcomeVersion(const std::string& message) {
    simdjson::ondemand::parser parser;
    const simdjson::padded_string json(message);
    simdjson::ondemand::document document;
    if (parser.iterate(json).get(document) != simdjson::SUCCESS) {
        return std::nullopt;
    }
    if (std::string_view type; document["type"].get_string().get(type) != simdjson::SUCCESS || type != "welcome") {
        return std::nullopt;
    }
    std::string_view version;
    if (document["version"].get_string().get(version) != simdjson::SUCCESS) {
        return std::string();
    }
    return std::string(version);
}

std::optional<std::string> GameConnection::welcomeGame(const std::string& message) {
    simdjson::ondemand::parser parser;
    const simdjson::padded_string json(message);
    simdjson::ondemand::document document;
    if (parser.iterate(json).get(document) != simdjson::SUCCESS) {
        return std::nullopt;
    }
    if (std::string_view type; document["type"].get_string().get(type) != simdjson::SUCCESS || type != "welcome") {
        return std::nullopt;
    }
    std::string_view game;
    if (document["game"].get_string().get(game) != simdjson::SUCCESS || game.empty()) {
        return Scene::GAME_HM3;
    }
    return std::string(game);
}

void GameConnection::dispatchMessages(const std::function<void(const std::string&)>& onMessage) const {
    ws->dispatch([this, &onMessage](const std::string& message) {
        if (message.starts_with(R"({"type":"welcome")")) {
            if (const std::optional<std::string> version = welcomeVersion(message)) {
                checkNavKitSDKModVersion(*version, welcomeGame(message).value_or(Scene::GAME_HM3));
            }
            connectedGame = welcomeGame(message).value_or(Scene::GAME_HM3);
        }
        onMessage(message);
    });
}

void GameConnection::checkNavKitSDKModVersion(const std::string& runningVersion, const std::string& game) {
    const std::string pinnedVersion = NavKitSDKMod_VERSION;
    if (!NavKit::Updater::needsNavKitSDKModUpdate(runningVersion, pinnedVersion)) {
        Logger::log(
            NK_INFO, "Connected to NavKitSDKMod %s in %s.", runningVersion.c_str(), Scene::gameName(game).c_str());
        if (!Scene::canExtractMeshesFromGameFiles(game)) {
            Logger::log(NK_INFO,
                "NavKit can extract the scene from %s, but it can only build a GLB of the scene for HITMAN 3, 007 "
                "First Light and Hitman: Absolution.",
                Scene::gameName(game).c_str());
        }
        return;
    }
    static std::mutex warnedMutex;
    static std::set<std::string> warnedVersions;
    {
        std::lock_guard lock(warnedMutex);
        if (!warnedVersions.insert(runningVersion).second) {
            return;
        }
    }

    const std::string running = runningVersion.empty() ? "an older NavKitSDKMod" : "NavKitSDKMod " + runningVersion;
    const std::string releaseUrl = NavKit::Updater::navKitSDKModReleaseUrl(pinnedVersion);
    Logger::log(NK_WARN, "The game is running %s, but NavKit needs NavKitSDKMod %s: %s", running.c_str(),
        pinnedVersion.c_str(), releaseUrl.c_str());
    // Messages are read on worker threads, and an unattended run must not wait on a dialog, so show it on the UI
    // thread without waiting for it.
    if (wxTheApp == nullptr) {
        return;
    }
    wxTheApp->CallAfter([running, pinnedVersion, releaseUrl] {
        const std::string message = "The game is running " + running + ", but NavKit needs NavKitSDKMod " +
            pinnedVersion + ". Extracting scenes from the game may not work until you download NavKitSDKMod.dll " +
            "from its release page, copy it to the mods folder of the game's mod SDK and restart the game." +
            "\n\nOpen the NavKitSDKMod " + pinnedVersion + " release page?";
        if (wxMessageBox(wxString::FromUTF8(message), "NavKitSDKMod update needed", wxYES_NO | wxICON_WARNING,
                getMainFrame()) == wxYES) {
            wxLaunchDefaultBrowser(wxString::FromUTF8(releaseUrl));
        }
    });
}
