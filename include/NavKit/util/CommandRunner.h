#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <string>

class CommandRunner {
public:
    CommandRunner();

    ~CommandRunner();

    static CommandRunner& getInstance() {
        static CommandRunner instance;
        return instance;
    }

    void runCommand(const std::string& command, const std::string& logFileName, const std::function<void()>& callback,
        const std::function<void()>& errorCallback);

    // Runs the command like runCommand, but gives @p lineHandler each line it prints first: the line is logged unless
    // the handler returns true, for a line it took.
    void runCommandReadingLines(const std::string& command, const std::function<void()>& callback,
        const std::function<void()>& errorCallback, const std::function<bool(const std::string& line)>& lineHandler);

    std::atomic_bool closing;
    int commandsRun;

private:
    std::map<int, long> childPids;
};
