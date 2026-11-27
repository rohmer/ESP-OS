#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace espos::creator {

struct Command {
    std::filesystem::path executable;
    std::vector<std::string> arguments;
    std::filesystem::path working_directory;
    std::map<std::string, std::string> environment;
};

struct ProcessResult {
    int exit_code = -1;
    bool cancelled = false;
};

// Launches the executable directly, without a command shell. Both output
// streams are delivered as chunks; a chunk may contain a partial text line.
// Cancellation and cleanup affect only this invocation's process tree.
ProcessResult run_process(const Command& command,
                          std::function<void(const std::string&)> output,
                          const std::atomic_bool* cancel = nullptr);

// Opens an independent GUI tool. Closing Project Creator does not terminate it
// or discard its unsaved document. Arguments are passed directly without a shell.
void launch_application(const Command& command);

struct SerialPort {
    std::string device;
    std::string description;
};

// Discovers device names without opening ports or changing device state.
std::vector<SerialPort> enumerate_serial_ports();

} // namespace espos::creator
