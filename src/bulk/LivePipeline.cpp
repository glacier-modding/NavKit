#include "../../include/NavKit/bulk/LivePipeline.h"

#include "../../extern/simdjson/simdjson.h"
#include "../../include/NavKit/adapter/RecastAdapter.h"
#include "../../include/NavKit/bulk/BulkGenerator.h"
#include "../../include/NavKit/module/Airg.h"
#include "../../include/NavKit/module/GameConnection.h"
#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/ProcessFlow.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/model/Nmsh.h"
#include "../../include/NavKit/util/AbsolutionCollision.h"
#include "../../include/NavKit/util/AbsolutionPrim.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/GridGenerator.h"
#include "../../include/NavKit/util/TerrainData.h"
#include "../../include/navkit-rpkg-lib/navkit-rpkg-lib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <ranges>
#include <set>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <tlhelp32.h>
#include <windows.h>
#endif
#include <wx/utils.h>
#include <SimpleIni.h>

namespace NavKit::LivePipeline {
    namespace {
        std::mutex logMutex;
        LogSink logSink;
        std::atomic<bool> cancelFlag = false;
        std::filesystem::path resourceDirectory;

        /// Collects one message with << and passes it to the log sink when it goes out of scope.
        class LogStream {
        public:
            explicit LogStream(const LogLevel level) : level(level) {}
            LogStream(const LogStream&) = delete;
            LogStream& operator=(const LogStream&) = delete;

            ~LogStream() {
                std::string message = stream.str();
                while (!message.empty() && (message.back() == '\n' || message.back() == '\r')) {
                    message.pop_back();
                }
                if (!message.empty()) {
                    log(level, message);
                }
            }

            template <typename T> LogStream& operator<<(const T& value) {
                stream << value;
                return *this;
            }

            LogStream& operator<<(std::ostream& (*)(std::ostream&)) {
                return *this;
            }

        private:
            LogLevel level;
            std::ostringstream stream;
        };
        wxString pathToWxString(const std::filesystem::path& path) {
            return wxString(path.wstring());
        }

#ifdef _WIN32
        constexpr SHORT pipelineConsoleWidth = 240;

        std::wstring normalizedPath(const std::filesystem::path& path) {
            std::error_code error;
            std::filesystem::path normalized = std::filesystem::weakly_canonical(path, error);
            if (error) {
                normalized = std::filesystem::absolute(path, error);
            }
            require(!error, "Could not resolve the HITMAN executable path.");
            return normalized.lexically_normal().wstring();
        }

        std::vector<DWORD> findHitmanProcesses(const std::filesystem::path& hitmanExecutable) {
            const std::wstring expectedPath = normalizedPath(hitmanExecutable);
            const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            require(snapshot != INVALID_HANDLE_VALUE, "Could not enumerate running processes to close HITMAN.");

            std::vector<DWORD> processIds;
            PROCESSENTRY32W processEntry{};
            processEntry.dwSize = sizeof(processEntry);
            if (Process32FirstW(snapshot, &processEntry)) {
                do {
                    const HANDLE process =
                        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processEntry.th32ProcessID);
                    if (process == nullptr) {
                        continue;
                    }
                    std::vector<wchar_t> executablePath(32768);
                    DWORD pathLength = static_cast<DWORD>(executablePath.size());
                    const BOOL pathFound = QueryFullProcessImageNameW(process, 0, executablePath.data(), &pathLength);
                    CloseHandle(process);
                    if (pathFound &&
                        CompareStringOrdinal(expectedPath.c_str(), -1, executablePath.data(),
                            static_cast<int>(pathLength), TRUE) == CSTR_EQUAL) {
                        processIds.push_back(processEntry.th32ProcessID);
                    }
                } while (Process32NextW(snapshot, &processEntry));
            }
            CloseHandle(snapshot);
            return processIds;
        }

        struct CloseWindowContext {
            DWORD processId;
            bool closeRequested = false;
        };

        BOOL CALLBACK requestWindowClose(const HWND window, const LPARAM parameter) {
            auto& context = *reinterpret_cast<CloseWindowContext*>(parameter);
            DWORD windowProcessId = 0;
            GetWindowThreadProcessId(window, &windowProcessId);
            if (windowProcessId == context.processId && IsWindowVisible(window)) {
                context.closeRequested = PostMessageW(window, WM_CLOSE, 0, 0) != FALSE || context.closeRequested;
            }
            return TRUE;
        }
#endif

        std::string trim(std::string value) {
            const auto isNotSpace = [](const unsigned char character) { return !std::isspace(character); };
            const auto first = std::ranges::find_if(value, isNotSpace);
            const auto last = std::ranges::find_if(value | std::views::reverse, isNotSpace).base();
            return first < last ? std::string(first, last) : std::string{};
        }

        std::vector<std::string> updateAutoLoadScene(
            const std::filesystem::path& modsIni, const std::vector<std::string>& replacementSettings) {
            require(std::filesystem::is_regular_file(modsIni), "Could not find Retail\\mods.ini.");
            std::ifstream input(modsIni);
            require(input.is_open(), "Could not read Retail\\mods.ini.");
            std::vector<std::string> lines;
            for (std::string line; std::getline(input, line);) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                lines.push_back(std::move(line));
            }
            require(input.eof(), "Could not finish reading Retail\\mods.ini.");

            std::vector<std::string> originalSettings;
            bool inSdkSection = false;
            bool sdkSectionFound = false;
            bool settingWritten = false;
            std::vector<std::string> updatedLines;
            updatedLines.reserve(lines.size() + 2);
            for (size_t index = 0; index < lines.size(); ++index) {
                const std::string& line = lines[index];
                std::string content = trim(line);
                if (index == 0 && content.starts_with("\xef\xbb\xbf")) {
                    content.erase(0, 3);
                    content = trim(std::move(content));
                }
                if (content.size() >= 2 && content.front() == '[' && content.back() == ']') {
                    if (inSdkSection && !settingWritten) {
                        updatedLines.insert(updatedLines.end(), replacementSettings.begin(), replacementSettings.end());
                        settingWritten = true;
                    }
                    inSdkSection = trim(content.substr(1, content.size() - 2)) == "sdk";
                    sdkSectionFound = sdkSectionFound || inSdkSection;
                    updatedLines.push_back(line);
                    continue;
                }

                if (inSdkSection) {
                    const size_t equals = content.find('=');
                    if (equals != std::string::npos && trim(content.substr(0, equals)) == "auto_load_scene") {
                        originalSettings.push_back(line);
                        if (!settingWritten) {
                            updatedLines.insert(
                                updatedLines.end(), replacementSettings.begin(), replacementSettings.end());
                            settingWritten = true;
                        }
                        continue;
                    }
                }
                updatedLines.push_back(line);
            }

            if (inSdkSection && !settingWritten) {
                updatedLines.insert(updatedLines.end(), replacementSettings.begin(), replacementSettings.end());
                settingWritten = true;
            }
            if (!sdkSectionFound && !replacementSettings.empty()) {
                if (!updatedLines.empty() && !updatedLines.back().empty()) {
                    updatedLines.emplace_back();
                }
                updatedLines.emplace_back("[sdk]");
                updatedLines.insert(updatedLines.end(), replacementSettings.begin(), replacementSettings.end());
            }

            std::ofstream output(modsIni, std::ios::binary | std::ios::trunc);
            require(output.is_open(), "Could not update Retail\\mods.ini.");
            for (size_t index = 0; index < updatedLines.size(); ++index) {
                if (index != 0) {
                    output << "\r\n";
                }
                output << updatedLines[index];
            }
            output << "\r\n";
            output.flush();
            require(output.good(), "Could not save the auto_load_scene setting to Retail\\mods.ini.");
            return originalSettings;
        }

        std::filesystem::path findSteamExecutable(const std::filesystem::path& hitmanDirectory) {
#ifdef _WIN32
            HKEY steamKey = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_QUERY_VALUE, &steamKey) ==
                ERROR_SUCCESS) {
                wchar_t steamPath[MAX_PATH]{};
                DWORD valueSize = sizeof(steamPath);
                DWORD valueType = 0;
                const LONG queryResult = RegQueryValueExW(
                    steamKey, L"SteamPath", nullptr, &valueType, reinterpret_cast<BYTE*>(steamPath), &valueSize);
                RegCloseKey(steamKey);
                if (queryResult == ERROR_SUCCESS && (valueType == REG_SZ || valueType == REG_EXPAND_SZ)) {
                    const std::filesystem::path steamExecutable = std::filesystem::path(steamPath) / "steam.exe";
                    if (std::filesystem::is_regular_file(steamExecutable)) {
                        return steamExecutable;
                    }
                }
            }
#endif
            const std::filesystem::path inferredRoot = hitmanDirectory.parent_path().parent_path().parent_path();
            const std::filesystem::path inferredSteamExecutable = inferredRoot / "steam.exe";
            require(std::filesystem::is_regular_file(inferredSteamExecutable),
                "Could not locate Steam.exe from the Steam registry setting or HITMAN installation path.");
            return inferredSteamExecutable;
        }

#ifndef _WIN32
        wxExecuteEnv inheritedLaunchEnvironment(
            const std::filesystem::path& steamExecutable, const std::string_view steamAppId) {
            wxExecuteEnv environment;
            environment.cwd = wxString(steamExecutable.parent_path().wstring());
#ifdef _WIN32
            LPWCH environmentBlock = GetEnvironmentStringsW();
            require(environmentBlock != nullptr, "Could not read the current process environment.");
            for (const wchar_t* entry = environmentBlock; *entry != L'\0';) {
                const std::wstring variable(entry);
                entry += variable.size() + 1;
                const size_t equals = variable.find(L'=');
                if (equals != std::wstring::npos && equals != 0) {
                    environment.env[wxString(variable.substr(0, equals))] = wxString(variable.substr(equals + 1));
                }
            }
            FreeEnvironmentStringsW(environmentBlock);
#endif
            const wxString appId = wxString::FromUTF8(std::string(steamAppId));
            environment.env["SteamGameId"] = appId;
            environment.env["SteamAppId"] = appId;
            environment.env["SteamOverlayGameId"] = appId;
            return environment;
        }
#else
        /// The current environment with Steam's game variables for the game @p steamAppId set, as a CreateProcess
        /// block.
        std::wstring steamLaunchEnvironment(const std::string_view steamAppId) {
            std::map<std::wstring, std::wstring> variables;
            LPWCH environmentBlock = GetEnvironmentStringsW();
            require(environmentBlock != nullptr, "Could not read the current process environment.");
            for (const wchar_t* entry = environmentBlock; *entry != L'\0';) {
                const std::wstring variable(entry);
                entry += variable.size() + 1;
                const size_t equals = variable.find(L'=', 1);
                if (equals != std::wstring::npos) {
                    variables[variable.substr(0, equals)] = variable.substr(equals + 1);
                }
            }
            FreeEnvironmentStringsW(environmentBlock);
            for (const wchar_t* name : {L"SteamGameId", L"SteamAppId", L"SteamOverlayGameId"}) {
                variables[name] = std::wstring(steamAppId.begin(), steamAppId.end());
            }
            std::wstring block;
            for (const auto& [name, value] : variables) {
                block += name + L"=" + value;
                block.push_back(L'\0');
            }
            block.push_back(L'\0');
            return block;
        }
#endif

        bool waitForNextAttempt(const Deadline deadline, const std::chrono::seconds delay = std::chrono::seconds(5)) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                return false;
            }
            if (!sleepUnlessCancelled(
                    std::min(std::chrono::duration_cast<std::chrono::steady_clock::duration>(delay), deadline - now))) {
                throw Cancelled();
            }
            return std::chrono::steady_clock::now() < deadline;
        }

        /// Reports how long a wait has taken every 5 seconds.
        class WaitReporter {
        public:
            explicit WaitReporter(std::string waitingFor) : waitingFor(std::move(waitingFor)) {}

            void report() {
                const auto now = std::chrono::steady_clock::now();
                if (now < nextReport) {
                    return;
                }
                nextReport += std::chrono::seconds(5);
                const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now - start).count();
                log(LogLevel::Info,
                    "Still waiting for " + waitingFor + " to launch (" + std::to_string(seconds) + " seconds).");
            }

        private:
            std::string waitingFor;
            std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            std::chrono::steady_clock::time_point nextReport = start + std::chrono::seconds(5);
        };

        /// The "type" of a NavKitSDKMod message and, for a sceneLoading event, its "scene". A message that is not a
        /// JSON object with a type gives an empty type.
        std::pair<std::string, std::string> navKitSDKModEvent(const std::string& message) {
            simdjson::ondemand::parser parser;
            const simdjson::padded_string json(message);
            simdjson::ondemand::document document;
            if (parser.iterate(json).get(document) != simdjson::SUCCESS) {
                return {};
            }
            simdjson::ondemand::object object;
            if (document.get_object().get(object) != simdjson::SUCCESS) {
                return {};
            }
            std::string_view type;
            if (object["type"].get_string().get(type) != simdjson::SUCCESS) {
                return {};
            }
            std::string_view scene;
            if (type == "sceneLoading" && object["scene"].get_string().get(scene) != simdjson::SUCCESS) {
                scene = {};
            }
            return {std::string(type), std::string(scene)};
        }

        std::string lowerCase(std::string text) {
            std::ranges::transform(text, text.begin(),
                [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
            return text;
        }

        /// Starts the game @p steamAppId through Steam, then connects to NavKitSDKMod, trying every second.
        void launchThroughSteamAndWaitForNavKitSDKMod(const std::filesystem::path& steamExecutable,
            const std::string_view steamAppId, const std::string& gameName, const Deadline deadline) {
            throwIfCancelled();
            const std::string launchFailed =
                "Could not start " + gameName + " through Steam.exe -applaunch " + std::string(steamAppId) + ".";
#ifdef _WIN32
            std::wstring environment = steamLaunchEnvironment(steamAppId);
            std::wstring commandLine = L"\"" + steamExecutable.wstring() + L"\" -applaunch " +
                std::wstring(steamAppId.begin(), steamAppId.end());
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            PROCESS_INFORMATION process{};
            require(CreateProcessW(steamExecutable.wstring().c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                        CREATE_UNICODE_ENVIRONMENT, environment.data(), steamExecutable.parent_path().wstring().c_str(),
                        &startup, &process) != FALSE,
                launchFailed);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
#else
            const wxExecuteEnv environment = inheritedLaunchEnvironment(steamExecutable, steamAppId);
            const wxString command =
                "\"" + wxString(steamExecutable.wstring()) + "\" -applaunch " + wxString(std::string(steamAppId));
            const long processId = wxExecute(command, wxEXEC_ASYNC, nullptr, &environment);
            require(processId > 0, launchFailed);
#endif
            LogStream(LogLevel::Detail) << "Requested " << gameName
                                        << " launch through Steam; trying the NavKitSDKMod connection every "
                                           "second...\n"
                                        << std::flush;

            GameConnection& gameConnection = GameConnection::getInstance();
            WaitReporter reporter(gameName);
            while (std::chrono::steady_clock::now() < deadline) {
                throwIfCancelled();
                const auto attemptStart = std::chrono::steady_clock::now();
                if (gameConnection.connectToGame(false) == 0) {
                    LogStream(LogLevel::Detail)
                        << "Connected to NavKitSDKMod (" << GameConnection::NAVKIT_SDK_MOD_URL << ").\n";
                    return;
                }
                std::this_thread::sleep_until(std::min(attemptStart + std::chrono::seconds(1), deadline));
                reporter.report();
            }

            throw std::runtime_error("Could not connect to NavKitSDKMod in " + gameName + " before the timeout.");
        }

        /// Requests a normal shutdown of every process running @p executable and waits for each to exit. With
        /// @p endAfter, a process still running that long after the request is ended instead.
        void closeGame(const std::filesystem::path& executable, const std::string& gameName,
            const std::optional<std::chrono::seconds> endAfter = std::nullopt) {
#ifdef _WIN32
            const std::vector<DWORD> processIds = findHitmanProcesses(executable);
            for (const DWORD processId : processIds) {
                HANDLE process =
                    OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | (endAfter ? PROCESS_TERMINATE : 0),
                        FALSE, processId);
                require(
                    process != nullptr, "Could not open the " + gameName + " process to request a normal shutdown.");

                CloseWindowContext context{processId};
                EnumWindows(requestWindowClose, reinterpret_cast<LPARAM>(&context));
                if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
                    CloseHandle(process);
                    continue;
                }
                require(context.closeRequested, "Could not find a visible " + gameName + " window to close.");
                LogStream(LogLevel::Detail) << "Requested " << gameName << " to close; waiting for it to exit...\n"
                                            << std::flush;
                DWORD waitResult =
                    WaitForSingleObject(process, endAfter ? static_cast<DWORD>(endAfter->count() * 1000) : 30000);
                if (waitResult != WAIT_OBJECT_0 && endAfter) {
                    LogStream(LogLevel::Detail) << gameName << " is still running; ending it.\n" << std::flush;
                    TerminateProcess(process, 0);
                    waitResult = WaitForSingleObject(process, 30000);
                }
                CloseHandle(process);
                require(waitResult == WAIT_OBJECT_0,
                    gameName + " did not close within 30 seconds after the close request.");
            }
#else
            (void)executable;
            throw std::runtime_error("Closing " + gameName + " is only supported on Windows.");
#endif
        }

        std::optional<std::string> readWholeFile(const std::filesystem::path& path) {
            if (!std::filesystem::is_regular_file(path)) {
                return std::nullopt;
            }
            std::ifstream input(path, std::ios::binary);
            require(input.is_open(), "Could not read " + path.string() + ".");
            return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        }

        void writeWholeFile(const std::filesystem::path& path, const std::string& contents) {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            require(output.is_open(), "Could not write " + path.string() + ".");
            output << contents;
            output.flush();
            require(output.good(), "Could not write " + path.string() + ".");
        }

        /// @p contents, an INI file, with each key of @p values set in @p section: replaced where the section has the
        /// key, otherwise added at the end of the section, which is added when the file has none. Keys and section
        /// names match case-insensitively; other lines are kept as they are.
        std::string withIniValues(const std::string& contents, const std::string& section,
            const std::vector<std::pair<std::string, std::string>>& values) {
            std::vector<std::string> lines;
            std::istringstream input(contents);
            for (std::string line; std::getline(input, line);) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                lines.push_back(std::move(line));
            }
            const std::string wantedSection = lowerCase(section);
            std::vector<bool> written(values.size(), false);
            std::vector<std::string> output;
            bool inSection = false;
            bool sectionFound = false;
            const auto writeRemaining = [&] {
                for (size_t index = 0; index < values.size(); ++index) {
                    if (!written[index]) {
                        output.push_back(values[index].first + "=" + values[index].second);
                        written[index] = true;
                    }
                }
            };
            for (const std::string& line : lines) {
                std::string content = trim(line);
                if (content.starts_with("\xef\xbb\xbf")) {
                    content = trim(content.substr(3));
                }
                if (content.size() >= 2 && content.front() == '[' && content.back() == ']') {
                    if (inSection) {
                        writeRemaining();
                    }
                    inSection = lowerCase(trim(content.substr(1, content.size() - 2))) == wantedSection;
                    sectionFound = sectionFound || inSection;
                    output.push_back(line);
                    continue;
                }
                if (inSection) {
                    const size_t equals = content.find('=');
                    const std::string key =
                        equals == std::string::npos ? "" : lowerCase(trim(content.substr(0, equals)));
                    bool replaced = false;
                    for (size_t index = 0; index < values.size() && !key.empty(); ++index) {
                        if (key == lowerCase(values[index].first)) {
                            if (!written[index]) {
                                output.push_back(values[index].first + "=" + values[index].second);
                                written[index] = true;
                            }
                            replaced = true;
                        }
                    }
                    if (replaced) {
                        continue;
                    }
                }
                output.push_back(line);
            }
            if (inSection) {
                writeRemaining();
            }
            if (!sectionFound) {
                if (!output.empty() && !output.back().empty()) {
                    output.emplace_back();
                }
                output.push_back("[" + section + "]");
                writeRemaining();
            }
            std::string result;
            for (const std::string& line : output) {
                result += line + "\r\n";
            }
            return result;
        }

        /// Whether @p contents, an INI file, has a section named @p section, ignoring case.
        bool hasIniSection(const std::string& contents, const std::string& section) {
            std::istringstream input(contents);
            for (std::string line; std::getline(input, line);) {
                const std::string content = trim(line);
                if (content.size() >= 2 && content.front() == '[' && content.back() == ']' &&
                    lowerCase(trim(content.substr(1, content.size() - 2))) == lowerCase(section)) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    void setLogSink(LogSink sink) {
        std::lock_guard lock(logMutex);
        logSink = std::move(sink);
    }

    void log(const LogLevel level, const std::string& message) {
        std::lock_guard lock(logMutex);
        if (logSink) {
            logSink(level, message);
            return;
        }
        switch (level) {
        case LogLevel::Detail:
        case LogLevel::Info:
            std::cout << message << '\n' << std::flush;
            break;
        case LogLevel::Warning:
            std::cerr << "[warn] " << message << '\n' << std::flush;
            break;
        case LogLevel::Error:
            std::cerr << "[fail] " << message << '\n' << std::flush;
            break;
        }
    }

    void setResourceDirectory(const std::filesystem::path& directory) {
        resourceDirectory = directory;
    }

    std::filesystem::path resourceFile(const std::string& name) {
        return resourceDirectory.empty() ? FileUtil::getApplicationResourcePath(name) : resourceDirectory / name;
    }

    void require(const bool condition, const std::string_view message) {
        if (!condition) {
            throw std::runtime_error(std::string(message));
        }
    }

    void cancel() {
        cancelFlag = true;
    }

    void resetCancel() {
        cancelFlag = false;
    }

    bool cancelRequested() {
        return cancelFlag;
    }

    void throwIfCancelled() {
        if (cancelFlag) {
            throw Cancelled();
        }
    }

    bool sleepUnlessCancelled(const std::chrono::steady_clock::duration duration) {
        const auto end = std::chrono::steady_clock::now() + duration;
        for (auto now = std::chrono::steady_clock::now(); now < end; now = std::chrono::steady_clock::now()) {
            if (cancelFlag) {
                return false;
            }
            std::this_thread::sleep_for(
                std::min<std::chrono::steady_clock::duration>(end - now, std::chrono::milliseconds(100)));
        }
        return !cancelFlag;
    }

    void configureConsoleWidth() {
#ifdef _WIN32
        const HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
        CONSOLE_SCREEN_BUFFER_INFO bufferInfo{};
        if (console == INVALID_HANDLE_VALUE || !GetConsoleScreenBufferInfo(console, &bufferInfo)) {
            return;
        }

        const COORD largestWindow = GetLargestConsoleWindowSize(console);
        const SHORT targetWidth = std::min(pipelineConsoleWidth, largestWindow.X);
        if (targetWidth <= bufferInfo.srWindow.Right - bufferInfo.srWindow.Left + 1) {
            return;
        }

        SMALL_RECT window = bufferInfo.srWindow;
        window.Right = static_cast<SHORT>(window.Left + targetWidth - 1);
        const SHORT targetBufferWidth = std::max(targetWidth, bufferInfo.dwSize.X);
        if (targetBufferWidth > bufferInfo.dwSize.X) {
            SetConsoleScreenBufferSize(console, {targetBufferWidth, bufferInfo.dwSize.Y});
        }
        SetConsoleWindowInfo(console, TRUE, &window);
#endif
    }

    void requireNonEmptyFile(const std::filesystem::path& path, const std::string_view description) {
        require(std::filesystem::is_regular_file(path), std::string(description) + " was not created.");
        require(std::filesystem::file_size(path) > 0, std::string(description) + " is empty.");
    }

    ConfiguredPaths readConfiguredPaths(
        const std::filesystem::path& executablePath, const std::filesystem::path& defaultIniPath) {
        CSimpleIniA defaultIni;
        defaultIni.SetUnicode();
        require(defaultIni.LoadFile(defaultIniPath.string().c_str()) >= 0,
            "Could not load the default NavKit.ini at " + defaultIniPath.string() + ".");

        ConfiguredPaths paths{defaultIni.GetValue("NavKit", "hitman", ""), defaultIni.GetValue("NavKit", "blender", ""),
            defaultIni.GetValue("NavKit", "output", ""), defaultIni.GetValue("NavKit", "absolution", ""),
            defaultIni.GetValue("NavKit", "firstLight", "")};

        const std::filesystem::path localIniPath = executablePath.parent_path() / "NavKit.ini";
        if (std::filesystem::exists(localIniPath)) {
            CSimpleIniA localIni;
            localIni.SetUnicode();
            require(localIni.LoadFile(localIniPath.string().c_str()) >= 0,
                "Could not load the executable's NavKit.ini at " + localIniPath.string() + ".");
            paths.hitman = localIni.GetValue("NavKit", "hitman", paths.hitman.c_str());
            paths.blender = localIni.GetValue("NavKit", "blender", paths.blender.c_str());
            paths.output = localIni.GetValue("NavKit", "output", paths.output.c_str());
            paths.absolution = localIni.GetValue("NavKit", "absolution", paths.absolution.c_str());
            paths.firstLight = localIni.GetValue("NavKit", "firstLight", paths.firstLight.c_str());
        }
        return paths;
    }

    void deploySmfModAndStartScene(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& smfDirectory, const std::string& modId, const std::string& modName,
        const std::string& sceneLoadPath, const std::filesystem::path& deployLog,
        const std::chrono::minutes startTimeout) {
        require(!smfDirectory.empty(),
            "Simple Mod Framework v3 is not in " + hitmanDirectory.string() +
                ". Set its folder in NavKit Settings, SMF v3 Directory.");
        if (Bulk::enableSmfV3Mod(smfDirectory, Bulk::SmfMod{modId, modName})) {
            Logger::log(NK_INFO, "Enabled %s in Simple Mod Framework.", modId.c_str());
        }
        Bulk::deployWithSmfV3(hitmanDirectory, smfDirectory, deployLog);
        const Deadline deadline = std::chrono::steady_clock::now() + startTimeout;
        ScopedAutoLoadScene autoLoadScene(hitmanDirectory / "Retail" / "mods.ini", sceneLoadPath);
        (void)GameConnection::getInstance().closeConnection();
        Logger::log(NK_INFO, "Starting HITMAN 3 in %s...", sceneLoadPath.c_str());
        launchHitmanAndWaitForNavKitSDKMod(hitmanDirectory, "steam", deadline);
        waitForMissionToLoad(sceneLoadPath, deadline);
        autoLoadScene.restore();
        Logger::log(NK_INFO, "HITMAN 3 is running %s.", sceneLoadPath.c_str());
    }

    void deployExportedModAndStartScene(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& smfDirectory, BrickModExport::Exported& exported,
        const std::filesystem::path& deployLog, const std::chrono::minutes startTimeout) {
        const auto deployAndStart = [&] {
            deploySmfModAndStartScene(hitmanDirectory, smfDirectory, exported.modId, exported.modName,
                exported.sceneLoadPath, deployLog, startTimeout);
        };
        deployAndStart();
        if (!exported.views) {
            return;
        }
#ifdef _WIN32
        try {
            Logger::log(NK_INFO, "Taking the pictures of the mod's campaign in HITMAN 3...");
            const size_t pictures = takeCampaignPictures(hitmanDirectory, exported);
            Logger::log(NK_INFO, "Took %zu pictures. Deploying the mod again, with them...", pictures);
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& error) {
            Logger::log(NK_WARN,
                "The pictures of the mod's campaign could not be taken: %s It shows one of the game's instead.",
                error.what());
            return;
        }
        deployAndStart();
#endif
    }

    ScopedAutoLoadScene::ScopedAutoLoadScene(const std::filesystem::path& modsIni, const std::string& scenePath) :
        modsIni(modsIni) {
        originalSettings = updateAutoLoadScene(modsIni, {"auto_load_scene = " + scenePath});
    }

    ScopedAutoLoadScene::~ScopedAutoLoadScene() {
        if (!restored) {
            try {
                restore();
            } catch (const std::exception& error) {
                LogStream(LogLevel::Error) << "Could not restore auto_load_scene: " << error.what() << '\n';
            }
        }
    }

    void ScopedAutoLoadScene::restore() {
        updateAutoLoadScene(modsIni, originalSettings);
        restored = true;
    }

    void initRpkg(const std::filesystem::path& hitmanDirectory, const std::filesystem::path& blenderExecutable,
        const std::filesystem::path& outputDirectory) {
        require(std::filesystem::is_directory(hitmanDirectory), "The supplied Hitman directory does not exist.");
        require(std::filesystem::is_regular_file(blenderExecutable), "The supplied Blender executable does not exist.");
        require(std::filesystem::is_directory(hitmanDirectory / "Runtime"),
            "The supplied Hitman directory has no Runtime folder.");
        require(std::filesystem::is_directory(hitmanDirectory / "Retail"),
            "The supplied Hitman directory has no Retail folder.");
        std::filesystem::create_directories(outputDirectory);

        NavKitSettings& settings = NavKitSettings::getInstance();
        settings.hitmanFolder = hitmanDirectory.string();
        settings.outputFolder = outputDirectory.string();
        settings.blenderPath = blenderExecutable.string();

        if (Rpkg::partitionManager != nullptr) {
            free_partition_manager(Rpkg::partitionManager);
            Rpkg::partitionManager = nullptr;
            Rpkg::extractionDataInitComplete = false;
        }
        LogStream(LogLevel::Detail) << "Scanning the Hitman installation's RPKG files...\n" << std::flush;
        Rpkg::gameVersion = Rpkg::GAME_HM3;
        Rpkg::initExtractionData();
        require(Rpkg::canExtract() && Rpkg::partitionManager != nullptr,
            "RPKG initialization failed; ensure this is a supported Hitman installation.");
    }

    void launchHitmanAndWaitForNavKitSDKMod(
        const std::filesystem::path& hitmanDirectory, const std::string_view gameVersion, const Deadline deadline) {
        const std::filesystem::path hitmanExecutable = hitmanDirectory / "Retail" / "HITMAN3.exe";
        require(std::filesystem::is_regular_file(hitmanExecutable), "Could not find Retail\\HITMAN3.exe.");
        if (gameVersion != "steam") {
            throw std::runtime_error("Unsupported game version '" + std::string(gameVersion) + "'.");
        }
        launchThroughSteamAndWaitForNavKitSDKMod(findSteamExecutable(hitmanDirectory), "1659040", "HITMAN 3", deadline);
    }

    void initFirstLightRpkg(const std::filesystem::path& firstLightDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
        require(Rpkg::isFirstLightFolder(firstLightDirectory),
            "The supplied 007 First Light directory has no Retail\\007FirstLight.exe.");
        require(std::filesystem::is_regular_file(blenderExecutable), "The supplied Blender executable does not exist.");
        std::filesystem::create_directories(outputDirectory);

        NavKitSettings& settings = NavKitSettings::getInstance();
        settings.firstLightFolder = firstLightDirectory.string();
        settings.outputFolder = outputDirectory.string();
        settings.blenderPath = blenderExecutable.string();

        if (Rpkg::partitionManager != nullptr) {
            free_partition_manager(Rpkg::partitionManager);
            Rpkg::partitionManager = nullptr;
            Rpkg::extractionDataInitComplete = false;
        }
        LogStream(LogLevel::Detail) << "Scanning the 007 First Light installation's RPKG files...\n" << std::flush;
        Rpkg::gameVersion = Rpkg::GAME_KNT;
        Rpkg::initExtractionData();
        require(Rpkg::canExtract() && Rpkg::partitionManager != nullptr,
            "RPKG initialization failed; ensure this is a 007 First Light installation.");
    }

    void launchFirstLightAndWaitForNavKitSDKMod(
        const std::filesystem::path& firstLightDirectory, const Deadline deadline) {
        launchThroughSteamAndWaitForNavKitSDKMod(
            findSteamExecutable(firstLightDirectory), "3768760", "007 First Light", deadline);
    }

    void waitForPlayer(const std::string& gameName, const Deadline deadline) {
        GameConnection& gameConnection = GameConnection::getInstance();
        const std::string connectionLost =
            "The NavKitSDKMod connection closed while waiting for a player; " + gameName + " may have crashed.";
        WaitReporter reporter("a player in " + gameName);
        bool playerExists = false;
        while (std::chrono::steady_clock::now() < deadline) {
            throwIfCancelled();
            require(gameConnection.sendMessage(R"({"type":"getHitmanEntity"})") == 0, connectionLost);
            const auto checkEnd = std::min(std::chrono::steady_clock::now() + std::chrono::seconds(1), deadline);
            for (auto now = std::chrono::steady_clock::now(); now < checkEnd; now = std::chrono::steady_clock::now()) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(checkEnd - now);
                const int pollResult = gameConnection.pollMessages(
                    std::max(remaining, std::chrono::milliseconds(1)), [&playerExists](const std::string& message) {
                        playerExists = playerExists || navKitSDKModEvent(message).first == "hitmanEntity";
                    });
                require(pollResult == 0, connectionLost);
            }
            if (playerExists) {
                LogStream(LogLevel::Detail) << gameName << " has a player.\n";
                return;
            }
            reporter.report();
        }
        throw std::runtime_error(gameName + " had no player before the timeout.");
    }

    std::optional<std::array<float, 3>> playerPositionIn(const std::string& message) {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string json(message);
        simdjson::ondemand::document document;
        if (parser.iterate(json).get(document) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        std::string_view type;
        if (document["type"].get_string().get(type) != simdjson::SUCCESS || type != "hitmanEntity") {
            return std::nullopt;
        }
        simdjson::ondemand::object position;
        if (document["entity"]["transform"]["position"].get_object().get(position) != simdjson::SUCCESS) {
            return std::nullopt;
        }
        std::array<float, 3> result{};
        constexpr const char* axes[] = {"x", "y", "z"};
        for (size_t axis = 0; axis < 3; ++axis) {
            double value = 0.0;
            if (position[axes[axis]].get_double().get(value) != simdjson::SUCCESS) {
                return std::nullopt;
            }
            result[axis] = static_cast<float>(value);
        }
        return result;
    }

    std::array<float, 3> playerPosition(const std::string& gameName, const Deadline deadline) {
        GameConnection& gameConnection = GameConnection::getInstance();
        const std::string connectionLost =
            "The NavKitSDKMod connection closed while asking where the player is; " + gameName + " may have crashed.";
        std::optional<std::array<float, 3>> position;
        while (std::chrono::steady_clock::now() < deadline) {
            throwIfCancelled();
            require(gameConnection.sendMessage(R"({"type":"getHitmanEntity"})") == 0, connectionLost);
            const auto checkEnd = std::min(std::chrono::steady_clock::now() + std::chrono::seconds(1), deadline);
            for (auto now = std::chrono::steady_clock::now(); now < checkEnd && !position;
                now = std::chrono::steady_clock::now()) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(checkEnd - now);
                const int pollResult = gameConnection.pollMessages(
                    std::max(remaining, std::chrono::milliseconds(1)), [&position](const std::string& message) {
                        if (!position) {
                            position = playerPositionIn(message);
                        }
                    });
                require(pollResult == 0, connectionLost);
            }
            if (position) {
                return *position;
            }
        }
        throw std::runtime_error(gameName + " did not say where the player is before the timeout.");
    }

#ifdef _WIN32
    namespace {
        struct GameWindowSearch {
            std::vector<DWORD> processIds;
            HWND window = nullptr;
        };

        BOOL CALLBACK findGameWindow(const HWND window, const LPARAM parameter) {
            auto& search = *reinterpret_cast<GameWindowSearch*>(parameter);
            DWORD windowProcessId = 0;
            GetWindowThreadProcessId(window, &windowProcessId);
            if (IsWindowVisible(window) && GetWindow(window, GW_OWNER) == nullptr &&
                std::ranges::find(search.processIds, windowProcessId) != search.processIds.end()) {
                search.window = window;
                return FALSE;
            }
            return TRUE;
        }

        void sendKey(const WORD virtualKey, const bool down) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(virtualKey, MAPVK_VK_TO_VSC));
            input.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
            SendInput(1, &input, sizeof(input));
        }
    } // namespace

    namespace {
        HWND hitmanWindow(const std::filesystem::path& hitmanDirectory) {
            GameWindowSearch search{findHitmanProcesses(hitmanDirectory / "Retail" / "HITMAN3.exe")};
            require(!search.processIds.empty(), "HITMAN is not running.");
            EnumWindows(findGameWindow, reinterpret_cast<LPARAM>(&search));
            require(search.window != nullptr, "Could not find HITMAN's window.");
            return search.window;
        }

        void bringToFront(const HWND window) {
            // Windows only lets the process that last had input bring a window to the front, and a key press counts.
            if (GetForegroundWindow() != window) {
                sendKey(VK_MENU, true);
                sendKey(VK_MENU, false);
                SetForegroundWindow(window);
                sleepUnlessCancelled(std::chrono::milliseconds(500));
            }
        }

        // What @p window draws, also where another one covers it.
        CampaignPictures::Screenshot screenshotOf(const HWND window) {
            RECT area{};
            require(!IsIconic(window) && GetClientRect(window, &area) && area.right > 0 && area.bottom > 0,
                "HITMAN's window is minimised.");
            CampaignPictures::Screenshot screenshot{area.right, area.bottom, {}};
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = screenshot.width;
            info.bmiHeader.biHeight = -screenshot.height; // from the top row
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            const HDC screen = GetDC(nullptr);
            const HDC context = CreateCompatibleDC(screen);
            void* bits = nullptr;
            const HBITMAP bitmap = CreateDIBSection(context, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            const HGDIOBJ previous = bitmap != nullptr ? SelectObject(context, bitmap) : nullptr;
            constexpr UINT renderFullContent = 2; // PW_RENDERFULLCONTENT, for what Direct3D draws
            const bool taken =
                bitmap != nullptr && PrintWindow(window, context, PW_CLIENTONLY | renderFullContent) != FALSE;
            if (taken) {
                GdiFlush();
                const auto* source = static_cast<const uint8_t*>(bits);
                const size_t count = static_cast<size_t>(screenshot.width) * screenshot.height;
                screenshot.pixels.resize(count * 3);
                for (size_t pixel = 0; pixel < count; ++pixel) {
                    for (size_t channel = 0; channel < 3; ++channel) {
                        screenshot.pixels[pixel * 3 + channel] = source[pixel * 4 + 2 - channel];
                    }
                }
            }
            if (bitmap != nullptr) {
                SelectObject(context, previous);
                DeleteObject(bitmap);
            }
            DeleteDC(context);
            ReleaseDC(nullptr, screen);
            require(taken, "Windows could not take a picture of HITMAN's window.");
            require(std::ranges::any_of(screenshot.pixels, [](const uint8_t value) { return value > 8; }),
                "HITMAN's window is black.");
            return screenshot;
        }

        // Sends @p request, about the camera, and waits until the game has done it.
        void requestCameraView(const std::string& request) {
            const GameConnection& gameConnection = GameConnection::getInstance();
            const std::string connectionLost = "The NavKitSDKMod connection closed; HITMAN may have crashed.";
            require(gameConnection.sendMessage(request) == 0, connectionLost);
            const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            std::string problem;
            bool done = false;
            while (!done && std::chrono::steady_clock::now() < deadline) {
                throwIfCancelled();
                const int pollResult =
                    gameConnection.pollMessages(std::chrono::milliseconds(200), [&](const std::string& message) {
                        simdjson::ondemand::parser parser;
                        const simdjson::padded_string json(message);
                        simdjson::ondemand::document document;
                        std::string_view type;
                        if (parser.iterate(json).get(document) != simdjson::SUCCESS ||
                            document["type"].get_string().get(type) != simdjson::SUCCESS) {
                            return;
                        }
                        done = done || type == "cameraView" || type == "error";
                        if (std::string_view text;
                            type == "error" && document["message"].get_string().get(text) == simdjson::SUCCESS) {
                            problem = text;
                        }
                    });
                require(pollResult == 0, connectionLost);
            }
            require(problem.empty(),
                "NavKitSDKMod could not show a view: " + problem + " It needs a version later than v1.11.1.");
            require(done, "NavKitSDKMod did not show a view in time.");
        }
    } // namespace

    size_t takeCampaignPictures(const std::filesystem::path& hitmanDirectory, BrickModExport::Exported& exported) {
        const HWND window = hitmanWindow(hitmanDirectory);
        bringToFront(window);
        // The scene fades in.
        sleepUnlessCancelled(std::chrono::seconds(8));
        const auto point = [](const Json::Vec3& at) {
            return R"({"x":)" + std::to_string(at.x) + R"(,"y":)" + std::to_string(at.y) + R"(,"z":)" +
                std::to_string(at.z) + "}";
        };
        const size_t taken = BrickModExport::addPictures(exported, [&](const CampaignPictures::View& view) {
            std::ostringstream actor;
            actor << '"' << Json::escaped(view.actor) << '"';
            requestCameraView(R"({"type":"showCameraView","eye":)" + point(view.eye) + R"(,"target":)" +
                point(view.target) + R"(,"fov":)" + std::to_string(CampaignPictures::FIELD_OF_VIEW) + R"(,"actor":)" +
                actor.str() + "}");
            // The game loads the textures of what comes into view, and its exposure adapts.
            sleepUnlessCancelled(std::chrono::milliseconds(2500));
            return screenshotOf(window);
        });
        requestCameraView(R"({"type":"resetCameraView"})");
        return taken;
    }

    void holdKeyInHitman(const std::filesystem::path& hitmanDirectory, const unsigned short virtualKey,
        const std::chrono::milliseconds duration) {
        const HWND window = hitmanWindow(hitmanDirectory);
        bringToFront(window);
        require(GetForegroundWindow() == window, "Could not bring HITMAN's window to the front.");
        sendKey(virtualKey, true);
        sleepUnlessCancelled(duration);
        sendKey(virtualKey, false);
    }
#endif

    MissionLaunchTracker::MissionLaunchTracker(std::string scenePath, std::string menuScenePrefix) :
        scenePath(std::move(scenePath)), wanted(lowerCase(this->scenePath)),
        menuScenePrefix(lowerCase(std::move(menuScenePrefix))) {}

    void MissionLaunchTracker::onNavKitSDKModMessage(const std::string& message) {
        const auto [type, scene] = navKitSDKModEvent(message);
        if (type == "sceneLoading") {
            const std::string loading = lowerCase(scene);
            if (!menuScenePrefix.empty() && loading.starts_with(menuScenePrefix)) {
                LogStream(LogLevel::Detail) << "The game is loading its menu, " << scene << ".\n";
                return;
            }
            // ZHMModSDK swaps the game's first front-end load (Boot or MainMenu) for auto_load_scene after
            // NavKitSDKMod has reported it, so that load is the mission. Any other scene the game loads is reported as
            // itself.
            if (!loadConfirmed && otherScene.empty() && loading.starts_with("assembly:/_pro/scenes/frontend/")) {
                loadConfirmed = true;
                LogStream(LogLevel::Detail) << "HITMAN is loading " << scenePath << " in place of " << scene << ".\n";
            } else if (loading == wanted) {
                loadConfirmed = true;
                LogStream(LogLevel::Detail) << "HITMAN is loading " << scene << ".\n";
            } else {
                otherScene = scene;
            }
        } else if (type == "hitmanEntity" && (menuScenePrefix.empty() || loadConfirmed)) {
            // The local player only exists once a mission is running.
            playerExists = true;
        }
    }

    bool MissionLaunchTracker::launched() const {
        if (!otherScene.empty()) {
            throw std::runtime_error("HITMAN loaded " + otherScene + " instead of " + scenePath + ".");
        }
        if (!playerExists) {
            return false;
        }
        require(loadConfirmed,
            "HITMAN started a mission before the NavKitSDKMod connection could confirm it is " + scenePath + ".");
        return true;
    }

    void waitForMissionToLoad(
        const std::string& scenePath, const Deadline deadline, const std::string& menuScenePrefix) {
        GameConnection& gameConnection = GameConnection::getInstance();
        const std::string connectionLost = "The NavKitSDKMod connection closed while waiting for " + scenePath +
            " to launch; HITMAN may have crashed.";
        MissionLaunchTracker tracker(scenePath, menuScenePrefix);
        WaitReporter reporter(scenePath);
        while (std::chrono::steady_clock::now() < deadline) {
            throwIfCancelled();
            require(gameConnection.sendMessage(R"({"type":"getHitmanEntity"})") == 0, connectionLost);
            const auto checkEnd = std::min(std::chrono::steady_clock::now() + std::chrono::seconds(1), deadline);
            for (auto now = std::chrono::steady_clock::now(); now < checkEnd; now = std::chrono::steady_clock::now()) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(checkEnd - now);
                const int pollResult = gameConnection.pollMessages(std::max(remaining, std::chrono::milliseconds(1)),
                    [&tracker](const std::string& message) { tracker.onNavKitSDKModMessage(message); });
                require(pollResult == 0, connectionLost);
            }
            if (tracker.launched()) {
                LogStream(LogLevel::Detail) << "HITMAN launched " << scenePath << ".\n";
                return;
            }
            reporter.report();
        }
        throw std::runtime_error(scenePath + " did not launch before the timeout.");
    }

    bool isHitmanRunning(const std::filesystem::path& hitmanDirectory) {
#ifdef _WIN32
        return !findHitmanProcesses(hitmanDirectory / "Retail" / "HITMAN3.exe").empty();
#else
        (void)hitmanDirectory;
        return false;
#endif
    }

    void closeHitmanGame(const std::filesystem::path& hitmanDirectory) {
        closeGame(hitmanDirectory / "Retail" / "HITMAN3.exe", "HITMAN");
    }

#ifdef _WIN32
    void terminateProcessTree(const unsigned long processId) {
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W entry{};
            entry.dwSize = sizeof(entry);
            std::vector<DWORD> children;
            if (Process32FirstW(snapshot, &entry)) {
                do {
                    if (entry.th32ParentProcessID == processId) {
                        children.push_back(entry.th32ProcessID);
                    }
                } while (Process32NextW(snapshot, &entry));
            }
            CloseHandle(snapshot);
            for (const DWORD child : children) {
                terminateProcessTree(child);
            }
        }
        if (const HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, processId); process != nullptr) {
            TerminateProcess(process, 1);
            CloseHandle(process);
        }
    }

    void terminateChildProcesses() {
        const DWORD self = GetCurrentProcessId();
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return;
        }
        std::vector<DWORD> children;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                // Steam.exe -applaunch becomes the Steam client when Steam was not running, and HITMAN its child.
                if (entry.th32ParentProcessID == self && entry.th32ProcessID != self &&
                    CompareStringOrdinal(entry.szExeFile, -1, L"steam.exe", -1, TRUE) != CSTR_EQUAL) {
                    children.push_back(entry.th32ProcessID);
                }
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
        for (const DWORD child : children) {
            terminateProcessTree(child);
        }
    }

    CommandResult runLoggedCommand(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
        const std::filesystem::path& workingDirectory, const std::filesystem::path& logFile,
        const std::chrono::minutes timeout, unsigned long& exitCode) {
        wchar_t systemDirectory[MAX_PATH]{};
        require(GetSystemDirectoryW(systemDirectory, MAX_PATH) != 0, "Could not find the Windows system folder.");
        const std::filesystem::path cmd = std::filesystem::path(systemDirectory) / "cmd.exe";
        throwIfCancelled();
        // cmd /s /c strips the outer quotes and runs the rest as written.
        std::wstring command = L"\"" + executable.wstring() + L"\"";
        for (const std::wstring& argument : arguments) {
            command += L" \"" + argument + L"\"";
        }
        std::wstring commandLine =
            L"\"" + cmd.wstring() + L"\" /d /s /c \"" + command + L" >> \"" + logFile.wstring() + L"\" 2>&1 < NUL\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const BOOL started = CreateProcessW(cmd.wstring().c_str(), commandLine.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, workingDirectory.wstring().c_str(), &startup, &process);
        require(started != FALSE, "Could not start " + executable.string() + ".");
        CloseHandle(process.hThread);
        // Waits in short steps, so a cancel stops the process.
        const auto end = std::chrono::steady_clock::now() + timeout;
        DWORD waitResult = WAIT_TIMEOUT;
        while (!cancelFlag && std::chrono::steady_clock::now() < end) {
            waitResult = WaitForSingleObject(process.hProcess, 250);
            if (waitResult != WAIT_TIMEOUT) {
                break;
            }
        }
        if (waitResult == WAIT_TIMEOUT && cancelFlag) {
            terminateProcessTree(process.dwProcessId);
            WaitForSingleObject(process.hProcess, 30000);
            CloseHandle(process.hProcess);
            throw Cancelled();
        }
        if (waitResult == WAIT_TIMEOUT) {
            terminateProcessTree(process.dwProcessId);
            WaitForSingleObject(process.hProcess, 30000);
            CloseHandle(process.hProcess);
            return CommandResult::TimedOut;
        }
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        exitCode = code;
        CloseHandle(process.hProcess);
        return CommandResult::Finished;
    }
#endif

    void extractSceneFromRunningGame(
        const std::filesystem::path& outputDirectory, const Deadline deadline, const std::chrono::seconds settleTime) {
        const std::filesystem::path sceneFile = outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME;
        const std::filesystem::path previousSceneFile = outputDirectory / "output.previous.nav.json";
        std::filesystem::remove(previousSceneFile);
        // NavKit writes the scene NavKitSDKMod sends to its output folder.
        NavKitSettings::getInstance().outputFolder = outputDirectory.string();
        GameConnection& gameConnection = GameConnection::getInstance();
        Scene& scene = Scene::getInstance();
        bool useExistingConnection = true;
        size_t extractionAttempt = 0;
        size_t previousMeshCount = 0;
        bool waitLonger = false;
        if (settleTime.count() > 0) {
            LogStream(LogLevel::Detail) << "Waiting " << settleTime.count()
                                        << " seconds before requesting the scene...\n"
                                        << std::flush;
            waitForNextAttempt(deadline, settleTime);
        }
        while (std::chrono::steady_clock::now() < deadline) {
            throwIfCancelled();
            ++extractionAttempt;
            const bool extracted = NavKit::ProcessFlow::extractScene(
                sceneFile,
                [&gameConnection, &useExistingConnection, &extractionAttempt] {
                    if (useExistingConnection) {
                        useExistingConnection = false;
                        LogStream(LogLevel::Detail) << "Socket call: reuse open NavKitSDKMod connection (scene attempt "
                                                    << extractionAttempt << ").\n"
                                                    << std::flush;
                        return 0;
                    }
                    LogStream(LogLevel::Detail)
                        << "Socket call: open NavKitSDKMod connection (scene attempt " << extractionAttempt << ")...\n"
                        << std::flush;
                    const int result = gameConnection.connectToGame();
                    if (result == 0) {
                        LogStream(LogLevel::Detail) << "Socket opened: " << GameConnection::NAVKIT_SDK_MOD_URL << "\n"
                                                    << std::flush;
                    } else {
                        LogStream(LogLevel::Detail) << "Socket open failed.\n" << std::flush;
                    }
                    return result;
                },
                [&gameConnection, &extractionAttempt] {
                    LogStream(LogLevel::Detail)
                        << "Socket call: request scene entities (scene attempt " << extractionAttempt << ").\n"
                        << std::flush;
                    const int result = gameConnection.listNavKitSceneEntities();
                    LogStream(LogLevel::Detail) << "Socket call complete: scene entity request "
                                                << (result == 0 ? "succeeded" : "failed") << ".\n"
                                                << std::flush;
                    return result;
                },
                [&gameConnection] {
                    LogStream(LogLevel::Detail) << "Socket call: close NavKitSDKMod connection...\n" << std::flush;
                    const int result = gameConnection.closeConnection();
                    LogStream(LogLevel::Detail) << "Socket " << (result == 0 ? "closed" : "close failed") << ".\n"
                                                << std::flush;
                    return result;
                });

            if (extracted && std::filesystem::is_regular_file(sceneFile) && std::filesystem::file_size(sceneFile) > 0) {
                scene.loadedSceneFile = sceneFile.string();
                scene.loadScene(
                    scene.loadedSceneFile, [] {},
                    [] {
                        throw std::runtime_error("Could not parse the scene JSON extracted from the running game.");
                    });
                scene.state.loaded = true;
                // Meshes stream in while the mission loads, so only accept a scene once two extractions agree.
                // Dynamic entities make the count drift slightly in a loaded mission, so allow 0.5%.
                const size_t meshCount = scene.meshes.size();
                const size_t difference =
                    meshCount > previousMeshCount ? meshCount - previousMeshCount : previousMeshCount - meshCount;
                if (meshCount != 0 && previousMeshCount != 0 && difference * 200 <= meshCount) {
                    return;
                }
                if (scene.meshes.empty()) {
                    LogStream(LogLevel::Detail)
                        << "No mesh entities yet; the mission may still be loading. Retrying...\n"
                        << std::flush;
                    waitLonger = true;
                } else {
                    LogStream(LogLevel::Detail)
                        << "The scene has " << scene.meshes.size()
                        << " meshes; extracting again to check the mission has finished loading...\n"
                        << std::flush;
                    std::error_code copyError;
                    std::filesystem::copy_file(
                        sceneFile, previousSceneFile, std::filesystem::copy_options::overwrite_existing, copyError);
                }
                previousMeshCount = scene.meshes.size();
            } else {
                LogStream(LogLevel::Detail) << "Scene extraction did not complete; retrying...\n" << std::flush;
            }

            const std::chrono::seconds delay =
                waitLonger && settleTime.count() > 0 ? settleTime : std::chrono::seconds(1);
            waitLonger = false;
            if (!waitForNextAttempt(deadline, delay)) {
                break;
            }
        }

        // Some missions (the Himmelstein sniper map) crash after answering one scene request; use that answer.
        if (previousMeshCount > 0 && std::filesystem::is_regular_file(previousSceneFile)) {
            std::filesystem::copy_file(previousSceneFile, sceneFile, std::filesystem::copy_options::overwrite_existing);
            scene.loadedSceneFile = sceneFile.string();
            scene.loadScene(
                scene.loadedSceneFile, [] {},
                [] { throw std::runtime_error("Could not parse the scene JSON extracted from the running game."); });
            scene.state.loaded = true;
            if (!scene.meshes.empty()) {
                LogStream(LogLevel::Warning)
                    << "The game stopped answering before a second extraction could confirm the mission had "
                       "finished loading; using the first extraction ("
                    << scene.meshes.size() << " meshes).";
                return;
            }
        }
        throw std::runtime_error(
            "The active mission returned no mesh entities, or scene extraction failed, before the timeout.");
    }

    namespace {
        /// The last Python error in a Blender log, or an empty string.
        std::string lastBlenderError(const std::filesystem::path& blenderLog) {
            std::ifstream file(blenderLog);
            std::string line;
            std::string error;
            while (std::getline(file, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                const size_t colon = line.find(": ");
                if (colon != std::string::npos && colon >= 5 && line.compare(colon - 5, 5, "Error") == 0 &&
                    line.find(' ') >= colon) {
                    error = line;
                }
            }
            return error;
        }

        /// Runs one of NavKit's Blender scripts, with its output going to @p blenderLog.
        void runBlenderScript(const std::filesystem::path& blenderExecutable,
            const std::filesystem::path& outputDirectory, const std::string& scriptName,
            const std::vector<std::filesystem::path>& paths, const std::vector<std::string>& options,
            const std::filesystem::path& blenderLog) {
            const std::filesystem::path scriptFile = resourceFile(scriptName);
            require(std::filesystem::is_regular_file(scriptFile), "Could not find " + scriptFile.string() + ".");
#ifdef _WIN32
            // --python-exit-code makes a Python error in the script fail Blender instead of exiting with 0.
            std::vector<std::wstring> arguments{
                L"-b", L"--factory-startup", L"--python-exit-code", L"1", L"-P", scriptFile.wstring(), L"--"};
            for (const std::filesystem::path& path : paths) {
                arguments.push_back(path.wstring());
            }
            for (const std::string& option : options) {
                arguments.emplace_back(option.begin(), option.end());
            }
            unsigned long exitCode = 0;
            const CommandResult blenderResult = runLoggedCommand(
                blenderExecutable, arguments, outputDirectory, blenderLog, std::chrono::minutes(90), exitCode);
            require(blenderResult == CommandResult::Finished,
                "Blender did not finish within 90 minutes; see " + blenderLog.string() + ".");
            if (exitCode != 0) {
                const std::string error = lastBlenderError(blenderLog);
                throw std::runtime_error("Blender failed while running " + scriptName + " (exit code " +
                    std::to_string(exitCode) + ")" + (error.empty() ? "" : ": " + error) + "; see " +
                    blenderLog.string() + ".");
            }
#else
            std::vector<wxString> blenderArguments{pathToWxString(blenderExecutable), "-b", "--factory-startup",
                "--python-exit-code", "1", "-P", pathToWxString(scriptFile), "--"};
            for (const std::filesystem::path& path : paths) {
                blenderArguments.push_back(pathToWxString(path));
            }
            for (const std::string& option : options) {
                blenderArguments.emplace_back(option);
            }
            std::vector<const wxChar*> blenderArgumentPointers;
            blenderArgumentPointers.reserve(blenderArguments.size() + 1);
            for (const wxString& argument : blenderArguments) {
                blenderArgumentPointers.push_back(argument.c_str());
            }
            blenderArgumentPointers.push_back(nullptr);
            (void)outputDirectory;
            (void)blenderLog;
            require(wxExecute(blenderArgumentPointers.data(), wxEXEC_SYNC) == 0,
                "Blender failed while running " + scriptName + ".");
#endif
        }

        /// Runs Glacier2Glb.py on the scene in @p outputDirectory; @p outputFile's extension selects what it writes.
        void runGlacier2Glb(const std::filesystem::path& blenderExecutable,
            const std::filesystem::path& outputDirectory, const std::filesystem::path& outputFile) {
            runBlenderScript(blenderExecutable, outputDirectory, "Glacier2Glb.py",
                {outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME, outputFile},
                {"ALOC", "11111111", "copy", "true", "false"}, outputDirectory / "blender.log");
        }

        /// Runs Glacier2Glb.py on the Hitman: Absolution scene in @p outputDirectory, whose geometry is the PRIM or
        /// ALOC GLBs in outputDirectory/prim or aloc, whichever SceneMesh builds from.
        void runAbsolutionGlacier2Glb(const std::filesystem::path& blenderExecutable,
            const std::filesystem::path& outputDirectory, const std::filesystem::path& outputFile) {
            const std::filesystem::path blenderLog =
                outputDirectory / (outputFile.extension() == ".blend" ? "blender_blend.log" : "blender.log");
            runBlenderScript(blenderExecutable, outputDirectory, "Glacier2Glb.py",
                {outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME, outputFile},
                {SceneMesh::getInstance().meshTypeForBuild == ALOC ? "ALOC" : "PRIM",
                    SceneMesh::getInstance().buildPrimLodsString(), "copy", "false", "false"},
                blenderLog);
        }

        /// Writes outputDirectory/output.glb from the Hitman: Absolution scene and loads it into Recast.
        void buildAndLoadAbsolutionGlb(
            const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
            const std::filesystem::path generatedGlb = outputDirectory / "output.glb";
            runAbsolutionGlacier2Glb(blenderExecutable, outputDirectory, generatedGlb);
            requireNonEmptyFile(generatedGlb, "Blender-generated GLB");

            RecastAdapter& adapter = RecastAdapter::getInstance();
            adapter.resetSettings();
            require(adapter.loadInputGeom(generatedGlb.string()), "Recast could not load the Blender-generated GLB.");
            adapter.handleMeshChanged();
            SceneMesh::getInstance().state.loaded = true;
            SceneMesh::getInstance().loadedGlbFile = generatedGlb.string();
        }
    } // namespace

    GfxMapSvg::Map renderMapLayers(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
        const std::filesystem::path blenderLog = outputDirectory / "blender_map.log";
        runBlenderScript(blenderExecutable, outputDirectory, "GfxMap.py",
            {outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME, outputDirectory / "output.navtris",
                outputDirectory / "output.glb", outputDirectory / Gfxf::MAP_RESOURCES_FOLDER_NAME,
                outputDirectory / Gfxf::MAP_RESOURCES_FOLDER_NAME / Gfxf::MAP_STYLE_FILE_NAME},
            {}, blenderLog);
        // GfxMap.py prints the layers among its log lines; the log keeps the rest.
        GfxMapSvg::Reader reader;
        std::string log;
        {
            std::ifstream input(blenderLog, std::ios::binary);
            require(static_cast<bool>(input), "Could not read " + blenderLog.string() + ".");
            for (std::string line; std::getline(input, line);) {
                const std::string text = !line.empty() && line.back() == '\r' ? line.substr(0, line.size() - 1) : line;
                if (!reader.read(text)) {
                    log += line + '\n';
                }
            }
        }
        std::ofstream(blenderLog, std::ios::binary | std::ios::trunc) << log;
        GfxMapSvg::Map map = reader.finish();
        require(!map.layers.empty(), "The scene has no map-space configurations for map layers.");
        return map;
    }

    std::filesystem::path buildBlendFile(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
        const std::filesystem::path blendFile = outputDirectory / "output.blend";
        runGlacier2Glb(blenderExecutable, outputDirectory, blendFile);
        requireNonEmptyFile(blendFile, "Blender-generated .blend");
        return blendFile;
    }

    void extractAssetsAndBuildGlb(const std::filesystem::path& hitmanDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory,
        const bool alsoWriteGlb) {
        const std::filesystem::path sceneFile = outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME;
        const std::filesystem::path runtimeDirectory = hitmanDirectory / "Runtime";
        const std::filesystem::path alocDirectory = outputDirectory / "aloc";
        const std::filesystem::path generatedGlb = outputDirectory / "output.glb";
        std::filesystem::create_directories(alocDirectory);

        require(Rpkg::extractionDataInitComplete && Rpkg::partitionManager != nullptr,
            "RPKG extraction data was not initialized from the Hitman installation.");
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        sceneMesh.meshTypeForBuild = ALOC;
        sceneMesh.sceneMeshBuildType = COPY;
        const std::filesystem::path alocScene = outputDirectory / "aloc-extraction.nav.json";
        require(SceneMesh::writeAlocExtractionScene(Scene::getInstance().meshes, alocScene),
            "Could not write the scene to extract ALOCs from.");
        const int extractionResult =
            extract_scene_mesh_resources(alocScene.string().c_str(), runtimeDirectory.string().c_str(),
                Rpkg::partitionManager, alocDirectory.string().c_str(), "ALOC", Logger::rustLogCallback);
        require(extractionResult == 0, "navkit-rpkg-lib failed to extract scene ALOC resources.");
        require(std::filesystem::directory_iterator(alocDirectory) != std::filesystem::directory_iterator{},
            "RPKG extraction produced no ALOC files.");

        // Water surfaces seldom have collision, so the ALOC build takes their shape from their PRIMs, which
        // Glacier2Glb.py reads from the "prim" folder beside the ALOCs. Without them the map has no water.
        std::set<std::string> waterPrimHashes;
        for (const auto& mesh : Scene::getInstance().meshes) {
            if (mesh.isWater && SceneMesh::hasPrim(mesh)) {
                waterPrimHashes.insert(mesh.primHash);
            }
        }
        if (!waterPrimHashes.empty()) {
            const std::filesystem::path primDirectory = outputDirectory / "prim";
            std::filesystem::create_directories(primDirectory);
            std::vector<const char*> hashes;
            for (const std::string& hash : waterPrimHashes) {
                hashes.push_back(hash.c_str());
            }
            Logger::log(NK_INFO, "Extracting %zu water PRIMs from RPKG files.", hashes.size());
            extract_resources_from_rpkg(runtimeDirectory.string().c_str(), hashes.data(), hashes.size(),
                Rpkg::partitionManager, primDirectory.string().c_str(), "PRIM", Logger::rustLogCallback);
        }

        require(TerrainData::extract(Scene::getInstance().terrains, true, outputDirectory / TerrainData::FOLDER_NAME),
            "Could not extract the scene's terrain.");

        // Recast reads the GLB itself, so it is always written; alsoWriteGlb only says the caller keeps it.
        (void)alsoWriteGlb;
        runGlacier2Glb(blenderExecutable, outputDirectory, generatedGlb);
        requireNonEmptyFile(generatedGlb, "Blender-generated GLB");

        RecastAdapter& adapter = RecastAdapter::getInstance();
        adapter.resetSettings();
        require(adapter.loadInputGeom(generatedGlb.string()), "Recast could not load the Blender-generated GLB.");
        adapter.handleMeshChanged();
        sceneMesh.state.loaded = true;
    }

    void buildNavMesh() {
        RecastAdapter& adapter = RecastAdapter::getInstance();
        const Scene& scene = Scene::getInstance();
        const float bboxMin[3] = {scene.bBoxPos[0] - scene.bBoxScale[0] / 2, scene.bBoxPos[1] - scene.bBoxScale[1] / 2,
            scene.bBoxPos[2] - scene.bBoxScale[2] / 2};
        const float bboxMax[3] = {scene.bBoxPos[0] + scene.bBoxScale[0] / 2, scene.bBoxPos[1] + scene.bBoxScale[1] / 2,
            scene.bBoxPos[2] + scene.bBoxScale[2] / 2};
        adapter.setMeshBBox(bboxMin, bboxMax);
        Navp::updateExclusionBoxConvexVolumes();
        require(adapter.handleBuild(), "Recast failed to build a NAVP from the generated GLB.");
        adapter.findPfSeedPointAreas();
        adapter.excludeNonReachableAreas();

        Navp& navp = Navp::getInstance();
        navp.state.loaded = false;
        navp.loadBuiltNavMesh(adapter);
        require(navp.state.loaded && Navp::getTotalAreaCount(navp.navMesh) > 0,
            "NavKit could not convert the Recast navmesh to a NAVP.");
    }

    std::filesystem::path buildNavp(const std::filesystem::path& outputDirectory) {
        buildNavMesh();
        Navp& navp = Navp::getInstance();
        const std::filesystem::path navpBinary = outputDirectory / "output.navp";
        navp.saveNavMesh(navpBinary.string(), "NAVP");
        requireNonEmptyFile(navpBinary, "Serialized NAVP");

        navp.loadNavMesh(navpBinary.string(), false);
        require(navp.state.loaded && Navp::getTotalAreaCount(navp.navMesh) > 0,
            "Serialized NAVP could not be loaded or contained no navigation areas.");
        return navpBinary;
    }

    std::filesystem::path buildAirg(const std::filesystem::path& outputDirectory) {
        Airg::resetDefaults();
        require(GridGenerator::getInstance().build(), "GridGenerator failed to build an AIRG from the NAVP.");

        const std::filesystem::path airgFile = outputDirectory / "output.airg";
        Airg& airg = Airg::getInstance();
        airg.reasoningGrid->writeAirg(airgFile);
        requireNonEmptyFile(airgFile, "Serialized AIRG");

        ReasoningGrid loadedGrid;
        loadedGrid.readAirg(airgFile);
        require(!loadedGrid.m_WaypointList.empty(), "Serialized AIRG contained no waypoints.");
        require(loadedGrid.m_nNodeCount == loadedGrid.m_WaypointList.size(),
            "Serialized AIRG node count did not match its waypoint count.");
        return airgFile;
    }

    ScopedAbsolutionStartScene::ScopedAbsolutionStartScene(
        const std::filesystem::path& absolutionDirectory, const std::string& scenePath) {
        require(std::filesystem::is_regular_file(absolutionDirectory / "HMA.exe"),
            "The supplied Hitman: Absolution directory has no HMA.exe.");
        require(std::filesystem::is_regular_file(absolutionDirectory / "HitmanAbsolutionSDK.dll"),
            "HitmanAbsolutionSDK is not installed in the Hitman: Absolution directory.");
        require(std::filesystem::is_regular_file(absolutionDirectory / "mods" / "NavKitSDKMod.dll"),
            "NavKitSDKMod is not installed in the Hitman: Absolution directory's mods folder.");
        const std::filesystem::path sdkIni = absolutionDirectory / "sdk.ini";
        const std::filesystem::path modsIni = absolutionDirectory / "mods.ini";
        const std::filesystem::path navKitSdkModIni = absolutionDirectory / "mods" / "NavKitSDKMod.ini";
        const std::filesystem::path gameIni = absolutionDirectory / "HMA.ini";
        for (const std::filesystem::path& file : {sdkIni, modsIni, navKitSdkModIni, gameIni}) {
            originals.emplace_back(file, readWholeFile(file));
        }

        writeWholeFile(navKitSdkModIni,
            withIniValues(readWholeFile(navKitSdkModIni).value_or(""), "general", {{"auto_load_scene", scenePath}}));
        writeWholeFile(
            sdkIni, withIniValues(readWholeFile(sdkIni).value_or(""), "general", {{"disable_update_check", "true"}}));
        // Without its splash screen the game has no launcher either, which waits for someone to press Play, and crashes
        // the game when it closes while it is in front and another program gets there.
        writeWholeFile(
            gameIni, withIniValues(readWholeFile(gameIni).value_or(""), "application", {{"EnableSplashScreen", "0"}}));
        std::string mods = readWholeFile(modsIni).value_or("");
        for (const std::string mod : {"NavKitSDKMod", "SkipIntro"}) {
            if (!hasIniSection(mods, mod)) {
                mods = withIniValues(mods, mod, {});
            }
        }
        writeWholeFile(modsIni, mods);
        LogStream(LogLevel::Detail) << "Set Hitman: Absolution to start " << scenePath << ".\n";
    }

    ScopedAbsolutionStartScene::~ScopedAbsolutionStartScene() {
        if (!restored) {
            try {
                restore();
            } catch (const std::exception& error) {
                LogStream(LogLevel::Error)
                    << "Could not restore the Hitman: Absolution settings: " << error.what() << '\n';
            }
        }
    }

    void ScopedAbsolutionStartScene::restore() {
        for (const auto& [file, contents] : originals) {
            if (contents) {
                writeWholeFile(file, *contents);
            } else {
                std::filesystem::remove(file);
            }
        }
        restored = true;
    }

    void launchAbsolutionAndWaitForNavKitSDKMod(
        const std::filesystem::path& absolutionDirectory, const Deadline deadline) {
        require(std::filesystem::is_regular_file(absolutionDirectory / "HMA.exe"),
            "The supplied Hitman: Absolution directory has no HMA.exe.");
        launchThroughSteamAndWaitForNavKitSDKMod(
            findSteamExecutable(absolutionDirectory), ABSOLUTION_STEAM_APP_ID, "Hitman: Absolution", deadline);
    }

    void closeAbsolution(const std::filesystem::path& absolutionDirectory) {
        // In a mission the game asks to confirm quitting instead of closing, so it is ended. Its scene has been
        // extracted by then.
        closeGame(absolutionDirectory / "HMA.exe", "Hitman: Absolution", std::chrono::seconds(10));
    }

    bool isAbsolutionRunning(const std::filesystem::path& absolutionDirectory) {
#ifdef _WIN32
        return !findHitmanProcesses(absolutionDirectory / "HMA.exe").empty();
#else
        (void)absolutionDirectory;
        return false;
#endif
    }

    std::vector<std::string> extractAbsolutionPrimsAndBuildGlb(const std::filesystem::path& absolutionDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory,
        const bool withTextures, const std::string& lodMask) {
        Scene& scene = Scene::getInstance();
        require(scene.game == Scene::GAME_HMA, "The extracted scene is not a Hitman: Absolution scene.");
        require(lodMask.size() == 8 && lodMask.find_first_not_of("01") == std::string::npos &&
                lodMask.find('1') != std::string::npos,
            "The level of detail mask needs 8 digits of 0 or 1, at least one of them 1.");
        const std::set<std::string> primHashes = SceneMesh::collidablePrims(scene.meshes);
        require(!primHashes.empty(), "The extracted scene has no PRIMs.");
        LogStream(LogLevel::Detail) << "Extracting " << primHashes.size()
                                    << " PRIMs from the Hitman: Absolution install...\n"
                                    << std::flush;
        NavKitSettings::getInstance().absolutionFolder = absolutionDirectory.string();
        const AbsolutionPrim::ExtractResult extracted =
            AbsolutionPrim::extract(absolutionDirectory, primHashes, outputDirectory / "prim", withTextures);
        require(extracted.written > 0, "No PRIMs could be extracted from the Hitman: Absolution install.");
        LogStream(LogLevel::Info) << "Extracted " << extracted.written << " of " << primHashes.size() << " PRIMs.\n";
        if (withTextures) {
            require(
                extracted.texturesWritten > 0, "No textures could be extracted from the Hitman: Absolution install.");
            LogStream(LogLevel::Info) << "Extracted " << extracted.texturesWritten << " textures; "
                                      << extracted.missingTextures.size()
                                      << " materials or textures could not be extracted.\n";
            for (const std::string& missing : extracted.missingTextures) {
                LogStream(LogLevel::Detail) << "Could not extract the " << missing << ".\n";
            }
        }

        SceneMesh& sceneMesh = SceneMesh::getInstance();
        sceneMesh.meshTypeForBuild = PRIM;
        sceneMesh.sceneMeshBuildType = COPY;
        sceneMesh.applyTextures = withTextures;
        for (size_t lod = 0; lod < 8; ++lod) {
            sceneMesh.primLods[lod] = lodMask[lod] == '1';
        }
        buildAndLoadAbsolutionGlb(blenderExecutable, outputDirectory);
        return extracted.missing;
    }

    std::vector<std::string> extractAbsolutionAlocsAndBuildGlb(const std::filesystem::path& absolutionDirectory,
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
        const Scene& scene = Scene::getInstance();
        require(scene.game == Scene::GAME_HMA, "The extracted scene is not a Hitman: Absolution scene.");
        const std::set<std::string> alocHashes = SceneMesh::collidableAlocs(scene.meshes);
        require(!alocHashes.empty(), "The extracted scene has no ALOCs.");
        // NavKit added the ALOCs to the scene when it loaded it, and Glacier2Glb.py reads them from its file.
        require(scene.saveScene((outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME).string()),
            "Could not save the extracted scene with its ALOCs.");
        const AbsolutionCollision::ExtractResult extracted =
            AbsolutionCollision::extract(absolutionDirectory, alocHashes, outputDirectory / "aloc");
        require(extracted.written > 0, "No ALOCs could be extracted from the Hitman: Absolution install.");
        LogStream(LogLevel::Info) << "Extracted " << extracted.written << " of " << alocHashes.size() << " ALOCs.\n";
        SceneMesh& sceneMesh = SceneMesh::getInstance();
        sceneMesh.meshTypeForBuild = ALOC;
        sceneMesh.sceneMeshBuildType = COPY;
        sceneMesh.applyTextures = false;
        buildAndLoadAbsolutionGlb(blenderExecutable, outputDirectory);
        return extracted.missing;
    }

    void loadExtractedScene(const std::filesystem::path& outputDirectory) {
        const std::filesystem::path sceneFile = outputDirectory / Scene::OUTPUT_SCENE_FILE_NAME;
        requireNonEmptyFile(sceneFile, "Extracted scene");
        NavKitSettings::getInstance().outputFolder = outputDirectory.string();
        Scene& scene = Scene::getInstance();
        scene.loadedSceneFile = sceneFile.string();
        scene.loadScene(
            scene.loadedSceneFile, [] {},
            [] { throw std::runtime_error("Could not parse the extracted scene JSON."); });
        scene.state.loaded = true;
        require(!scene.meshes.empty(), "The extracted scene has no meshes.");
    }

    std::filesystem::path buildAbsolutionBlendFile(
        const std::filesystem::path& blenderExecutable, const std::filesystem::path& outputDirectory) {
        const std::filesystem::path blendFile = outputDirectory / "output.blend";
        runAbsolutionGlacier2Glb(blenderExecutable, outputDirectory, blendFile);
        requireNonEmptyFile(blendFile, "Blender-generated .blend");
        return blendFile;
    }

    std::filesystem::path buildNmsh(const std::filesystem::path& outputDirectory) {
        // Not read back from a Navp, which has no region masks.
        buildNavMesh();
        const Navp& navp = Navp::getInstance();
        const RecastNavKitTileMesh& tileMesh = *RecastAdapter::getInstance().tileMesh;
        LogStream(LogLevel::Info) << "Built " << Navp::getTotalAreaCount(navp.navMesh) << " areas with a cell size of "
                                  << tileMesh.cellSize << " and up to " << tileMesh.vertsPerPoly
                                  << " vertices per polygon.\n";
        const Nmsh nmsh = Nmsh::fromNavMesh(*navp.navMesh);
        const std::filesystem::path nmshFile = outputDirectory / "output.NMSH";
        nmsh.save(nmshFile);
        requireNonEmptyFile(nmshFile, "Serialized NMSH");

        const Nmsh loaded = Nmsh::load(nmshFile);
        require(!loaded.polygons.empty(), "Serialized NMSH contained no polygons.");
        require(loaded.polygons.size() == Navp::getTotalAreaCount(navp.navMesh),
            "Serialized NMSH polygon count did not match the navmesh's area count.");
        require(loaded.serialize() == nmsh.serialize(), "Serialized NMSH did not read back to the same mesh.");
        return nmshFile;
    }
} // namespace NavKit::LivePipeline
