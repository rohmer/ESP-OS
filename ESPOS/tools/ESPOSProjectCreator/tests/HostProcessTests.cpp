#include "HostProcess.h"
#include <algorithm>
#include <iterator>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace espos::creator;
namespace fs = std::filesystem;

namespace {
void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

#ifdef _WIN32
std::string utf8(const wchar_t* value)
{
    const int count = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), count, nullptr, nullptr);
    result.resize(count - 1);
    return result;
}
std::string env_value(const char* name)
{
    const auto key = fs::path(name).wstring();
    const auto count = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (!count) return {};
    std::wstring value(count, L'\0');
    GetEnvironmentVariableW(key.c_str(), value.data(), count);
    return utf8(value.c_str());
}
#else
std::string env_value(const char* name)
{
    const auto value = std::getenv(name);
    return value ? value : "";
}
#endif

std::string hex(const std::string& value)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (const unsigned char byte : value) { result += digits[byte >> 4]; result += digits[byte & 15]; }
    return result;
}

#ifndef _WIN32
volatile std::sig_atomic_t stop_tree = 0;
void tree_stop(int) { stop_tree = 1; }
#endif

int child(const std::vector<std::string>& args)
{
    if (args[2] == "application") {
        std::ofstream output(fs::u8path(args.at(3)), std::ios::binary);
        output << hex(args.at(4)) << '\n' << hex(env_value("HOSTPROCESS_TEST_VALUE")) << '\n'
               << hex(fs::current_path().u8string()) << '\n';
        return output.good() ? 0 : 1;
    }
    if (args[2] == "echo") {
        std::cout << "stdout-first\n" << std::flush;
        std::cerr << "stderr-second\n" << std::flush;
        for (std::size_t index = 3; index < args.size(); ++index)
            std::cout << "ARG=" << hex(args[index]) << '\n';
        std::cout << "CWD=" << hex(fs::current_path().u8string()) << '\n';
        std::cout << "ENV=" << hex(env_value("HOSTPROCESS_TEST_VALUE")) << '\n';
        std::cout << "KEEP=" << hex(env_value("HOSTPROCESS_TEST_KEEP")) << '\n';
        std::cout << "INPUT_EOF=" << (std::cin.get() == std::char_traits<char>::eof() ? "yes" : "no") << '\n';
        return 0;
    }
    if (args[2] == "exit") { std::cerr << "expected failure\n"; return 37; }
    if (args[2] == "flood") {
        for (int count = 0; count < 512; ++count) std::cout << std::string(1024, 'x');
        std::cout << "END\n";
        return 0;
    }
    if (args[2] == "hold") {
#ifndef _WIN32
        std::signal(SIGTERM, SIG_DFL);
#endif
        std::cout << "HOLD\n" << std::flush;
        std::this_thread::sleep_for(std::chrono::seconds(30));
        return 0;
    }
    if (args[2] == "tree" || args[2] == "detach") {
        unsigned long descendant = 0;
#ifdef _WIN32
        auto line = L"\"" + fs::u8path(args.front()).wstring() + L"\" --child hold";
        std::vector<wchar_t> writable(line.begin(), line.end()); writable.push_back(L'\0');
        STARTUPINFOW startup{}; startup.cb = sizeof startup;
        PROCESS_INFORMATION process{};
        check(CreateProcessW(nullptr, writable.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                             nullptr, nullptr, &startup, &process) != FALSE, "Could not start tree fixture descendant");
        descendant = process.dwProcessId;
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
#else
        std::signal(SIGTERM, tree_stop);
        const auto process = ::fork();
        check(process >= 0, "Could not start tree fixture descendant");
        if (process == 0) {
            std::signal(SIGTERM, SIG_DFL);
            std::this_thread::sleep_for(std::chrono::seconds(30));
            _exit(0);
        }
        descendant = static_cast<unsigned long>(process);
#endif
        std::cout << "DESCENDANT=" << descendant << '\n' << std::flush;
        if (args[2] == "detach") return 0;
#ifdef _WIN32
        std::this_thread::sleep_for(std::chrono::seconds(30));
#else
        while (!stop_tree) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        while (::waitpid(static_cast<pid_t>(descendant), nullptr, 0) < 0 && errno == EINTR) {}
#endif
        return 0;
    }
    throw std::runtime_error("Unknown child fixture mode");
}

struct Fixture {
    fs::path parent = fs::canonical(fs::temp_directory_path());
    fs::path directory;
    fs::path executable;
    explicit Fixture(const fs::path& current)
    {
        directory = parent / (".espos-process-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        check(fs::create_directory(directory), "Fixture directory was not unique");
        executable = directory / fs::u8path("fixture app \xc3\xa9"
#ifdef _WIN32
            ".exe"
#endif
        );
        fs::copy_file(current, executable);
        fs::permissions(executable, fs::status(current).permissions());
    }
    ~Fixture()
    {
        try {
            if (fs::weakly_canonical(directory).parent_path() == parent
                && directory.filename().u8string().rfind(".espos-process-tests-", 0) == 0)
                fs::remove_all(directory);
        } catch (...) {}
    }
    Command command(const std::string& mode) const {
        return {executable, {"--child", mode}, directory, {}};
    }
};

struct ParentEnvironment {
    std::string previous = env_value("HOSTPROCESS_TEST_KEEP");
    ParentEnvironment() {
#ifdef _WIN32
        SetEnvironmentVariableW(L"HOSTPROCESS_TEST_KEEP", L"inherited sentinel");
#else
        ::setenv("HOSTPROCESS_TEST_KEEP", "inherited sentinel", 1);
#endif
    }
    ~ParentEnvironment() {
#ifdef _WIN32
        SetEnvironmentVariableW(L"HOSTPROCESS_TEST_KEEP", previous.empty() ? nullptr : fs::u8path(previous).wstring().c_str());
#else
        if (previous.empty()) ::unsetenv("HOSTPROCESS_TEST_KEEP");
        else ::setenv("HOSTPROCESS_TEST_KEEP", previous.c_str(), 1);
#endif
    }
};

void test_arguments_environment_and_streams(const Fixture& fixture)
{
    ParentEnvironment inherited;
    const auto previous_value = env_value("HOSTPROCESS_TEST_VALUE");
    auto command = fixture.command("echo");
    const std::vector<std::string> values{"", "space here", "quote\"here", "\\", "trailing\\\\",
        "backslash\\\"quote", "&|;$()`<>%", "\xc3\xa9 \xce\xb6"};
    command.arguments.insert(command.arguments.end(), values.begin(), values.end());
    command.environment["HOSTPROCESS_TEST_VALUE"] = "unicode \xc3\xa9 \xce\xb6 &|;$()`";
    std::string output;
    const auto result = run_process(command, [&](const std::string& chunk) { output += chunk; });
    check(result.exit_code == 0 && !result.cancelled, "Echo child did not succeed");
    for (const auto& value : values) {
        if (output.find("ARG=" + hex(value) + "\n") == std::string::npos)
            throw std::runtime_error("An argument was changed by shell/quoting; expected hex=" + hex(value) + " captured=" + output);
    }
    check(output.find("stdout-first") != std::string::npos && output.find("stderr-second") != std::string::npos,
          "Both output streams were not captured");
    check(output.find("CWD=" + hex(fs::canonical(fixture.directory).u8string())) != std::string::npos, "Child working directory is incorrect");
    check(output.find("ENV=" + hex(command.environment.at("HOSTPROCESS_TEST_VALUE"))) != std::string::npos, "UTF-8 environment override was changed");
    check(output.find("KEEP=" + hex("inherited sentinel")) != std::string::npos, "The inherited environment was replaced");
    check(output.find("INPUT_EOF=yes") != std::string::npos, "Child input can block for an interactive prompt");
    check(env_value("HOSTPROCESS_TEST_VALUE") == previous_value, "Process overlay changed the caller environment");
}

void test_path_and_failures(const Fixture& fixture)
{
    auto command = fixture.command("echo");
    command.executable = fixture.executable.filename();
    command.working_directory = fixture.parent;
    command.environment["PATH"] = fixture.directory.u8string();
    check(run_process(command, {}).exit_code == 0, "Executable was not found through the overlaid PATH");
    check(run_process(fixture.command("exit"), {}).exit_code == 37, "Nonzero exit code was lost");
    command = fixture.command("exit");
    command.executable = fixture.directory / "missing executable";
    bool failed = false;
    try { run_process(command, {}); } catch (const std::exception&) { failed = true; }
    check(failed, "A missing executable did not report launch failure");
    std::atomic_bool cancel{true};
    check(run_process(fixture.command("hold"), {}, &cancel).cancelled, "Pre-cancelled command was started");
}

void test_output_volume(const Fixture& fixture)
{
    std::string output;
    std::size_t largest = 0;
    check(run_process(fixture.command("flood"), [&](const std::string& chunk) {
        largest = std::max(largest, chunk.size()); output += chunk;
    }).exit_code == 0, "Large-output child failed");
    check(output == std::string(512 * 1024, 'x') + "END\n", "Process output was truncated");
    check(largest <= 8192, "Output callback chunks were not bounded");
}

void test_independent_application(const Fixture& fixture)
{
    const auto file = fixture.directory / "application result.txt";
    auto command = fixture.command("application");
    const std::string value = "space \"quotes\" unicode \xc3\xa9 &|;$()`";
    command.arguments.insert(command.arguments.end(), {file.u8string(), value});
    command.environment["HOSTPROCESS_TEST_VALUE"] = "independent editor";
    launch_application(command);
    std::string content;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        std::ifstream input(file, std::ios::binary);
        content.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        if (std::count(content.begin(), content.end(), '\n') == 3) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    check(content == hex(value) + "\n" + hex("independent editor") + "\n" +
          hex(fs::canonical(fixture.directory).u8string()) + "\n", "Independent application arguments/environment/directory were changed");
}

bool process_alive(unsigned long id)
{
#ifdef _WIN32
    const auto process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    if (!process) return false;
    const auto state = WaitForSingleObject(process, 0);
    CloseHandle(process);
    return state != WAIT_OBJECT_0;
#else
    if (::kill(static_cast<pid_t>(id), 0) != 0) return false;
#ifdef __linux__
    // An adopted, unreaped zombie has released all process resources and cannot
    // retain an upload port, even when a container's PID 1 delays reaping it.
    std::ifstream status("/proc/" + std::to_string(id) + "/status");
    std::string line;
    while (std::getline(status, line)) if (line.rfind("State:", 0) == 0 && line.find('Z') != std::string::npos) return false;
#endif
    return true;
#endif
}

void check_stopped(unsigned long id)
{
    check(id != 0, "The descendant fixture did not launch");
    for (unsigned attempt = 0; attempt < 100 && process_alive(id); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(!process_alive(id), "An owned descendant remained alive after process cleanup");
}

void test_cancellation_and_descendants(const Fixture& fixture)
{
    std::atomic_bool cancel{false};
    std::string output;
    unsigned long descendant = 0;
    const auto started = std::chrono::steady_clock::now();
    const auto result = run_process(fixture.command("tree"), [&](const std::string& chunk) {
        output += chunk;
        const auto position = output.find("DESCENDANT=");
        if (position != std::string::npos && output.find('\n', position) != std::string::npos) {
            descendant = std::stoul(output.substr(position + 11)); cancel = true;
        }
    }, &cancel);
    check(result.cancelled, "Streaming output did not permit cancellation of a running process");
    check(std::chrono::steady_clock::now() - started < std::chrono::seconds(8), "Cancellation blocked too long");
    check_stopped(descendant);

    output.clear(); descendant = 0;
    check(run_process(fixture.command("detach"), [&](const std::string& chunk) { output += chunk; }).exit_code == 0,
          "Normal parent exit failed");
    const auto position = output.find("DESCENDANT=");
    check(position != std::string::npos, "Normal-exit descendant fixture did not report its process");
    descendant = std::stoul(output.substr(position + 11));
    check_stopped(descendant);

    output.clear(); descendant = 0;
    bool failed = false;
    try {
        run_process(fixture.command("tree"), [&](const std::string& chunk) {
            output += chunk;
            const auto found = output.find("DESCENDANT=");
            if (found != std::string::npos && output.find('\n', found) != std::string::npos) {
                descendant = std::stoul(output.substr(found + 11));
                throw std::runtime_error("fixture output consumer failure");
            }
        });
    } catch (const std::exception&) { failed = true; }
    check(failed, "Output consumer errors were swallowed");
    check_stopped(descendant);
}

int run(const std::vector<std::string>& args)
{
    try {
        if (args.size() >= 3 && args[1] == "--child") return child(args);
        Fixture fixture(fs::absolute(fs::u8path(args.front())));
        test_arguments_environment_and_streams(fixture);
        test_path_and_failures(fixture);
        test_output_volume(fixture);
        test_independent_application(fixture);
        test_cancellation_and_descendants(fixture);
        std::set<std::string> devices;
        for (const auto& port : enumerate_serial_ports())
            check(!port.device.empty() && devices.insert(port.device).second, "Serial enumeration contains an empty or duplicate port");
        std::cout << "Host process quoting, output streaming, environment, cancellation, descendant cleanup and serial discovery tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Host process test failed: " << error.what() << '\n';
        return 1;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    std::vector<std::string> args;
    for (int index = 0; index < argc; ++index) args.push_back(utf8(argv[index]));
    return run(args);
}
#else
int main(int argc, char** argv) { return run(std::vector<std::string>(argv, argv + argc)); }
#endif
