#include "HostProcess.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace espos::creator {
namespace {
namespace fs = std::filesystem;

bool cancelled(const std::atomic_bool* flag) { return flag && flag->load(); }

void validate_text(const std::string& value, const char* name)
{
    if (value.find('\0') != std::string::npos)
        throw std::invalid_argument(std::string(name) + " contains a null character");
}

void validate_command(const Command& command)
{
    if (command.executable.empty()) throw std::invalid_argument("Select a build executable");
    validate_text(command.executable.u8string(), "Executable path");
    validate_text(command.working_directory.u8string(), "Working directory");
    for (const auto& argument : command.arguments) validate_text(argument, "Process argument");
    for (const auto& entry : command.environment) {
        validate_text(entry.first, "Environment variable name");
        validate_text(entry.second, "Environment variable value");
        if (entry.first.empty() || entry.first.find('=') != std::string::npos)
            throw std::invalid_argument("Invalid environment variable name");
    }
}

bool natural_less(const std::string& left, const std::string& right)
{
    std::size_t a = 0, b = 0;
    while (a < left.size() && b < right.size()) {
        const auto x = static_cast<unsigned char>(left[a]);
        const auto y = static_cast<unsigned char>(right[b]);
        if (std::isdigit(x) && std::isdigit(y)) {
            const auto start_a = a, start_b = b;
            while (a < left.size() && left[a] == '0') ++a;
            while (b < right.size() && right[b] == '0') ++b;
            const auto digits_a = a, digits_b = b;
            while (a < left.size() && std::isdigit(static_cast<unsigned char>(left[a]))) ++a;
            while (b < right.size() && std::isdigit(static_cast<unsigned char>(right[b]))) ++b;
            if (a - digits_a != b - digits_b) return a - digits_a < b - digits_b;
            const int order = left.compare(digits_a, a - digits_a, right, digits_b, b - digits_b);
            if (order) return order < 0;
            if (a - start_a != b - start_b) return a - start_a < b - start_b;
        } else {
            const auto folded_x = std::tolower(x), folded_y = std::tolower(y);
            if (folded_x != folded_y) return folded_x < folded_y;
            ++a; ++b;
        }
    }
    return a == left.size() && b != right.size();
}

#ifdef _WIN32
std::wstring wide(const std::string& value)
{
    if (value.empty()) return {};
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                          static_cast<int>(value.size()), nullptr, 0);
    if (!length) throw std::invalid_argument("Process text is not valid UTF-8");
    std::wstring result(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                        result.data(), length);
    return result;
}

std::string utf8(const std::wstring& value)
{
    if (value.empty()) return {};
    const auto length = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                          nullptr, 0, nullptr, nullptr);
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset(HANDLE handle = nullptr) {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = handle;
    }
};

[[noreturn]] void win_error(const char* operation, DWORD code = GetLastError())
{
    throw std::system_error(static_cast<int>(code), std::system_category(), operation);
}

struct Insensitive {
    bool operator()(const std::wstring& left, const std::wstring& right) const {
        return CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
                                    right.data(), static_cast<int>(right.size()), TRUE) == CSTR_LESS_THAN;
    }
};
using Environment = std::map<std::wstring, std::wstring, Insensitive>;

Environment make_environment(const Command& command)
{
    Environment result;
    auto inherited = GetEnvironmentStringsW();
    if (!inherited) win_error("Read inherited process environment");
    for (const wchar_t* item = inherited; *item; item += std::wcslen(item) + 1) {
        const std::wstring entry(item);
        const auto split = entry.find(L'=', entry.front() == L'=' ? 1 : 0);
        if (split != std::wstring::npos) result[entry.substr(0, split)] = entry.substr(split + 1);
    }
    FreeEnvironmentStringsW(inherited);
    for (const auto& entry : command.environment) result[wide(entry.first)] = wide(entry.second);
    return result;
}

std::vector<wchar_t> environment_block(const Environment& environment)
{
    std::vector<wchar_t> result;
    for (const auto& entry : environment) {
        result.insert(result.end(), entry.first.begin(), entry.first.end());
        result.push_back(L'=');
        result.insert(result.end(), entry.second.begin(), entry.second.end());
        result.push_back(L'\0');
    }
    result.push_back(L'\0');
    if (result.size() == 1) result.push_back(L'\0');
    return result;
}

std::wstring quote_argument(const std::wstring& value)
{
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (const auto character : value) {
        if (character == L'\\') { ++slashes; continue; }
        if (character == L'"') {
            result.append(slashes * 2 + 1, L'\\');
            result.push_back(L'"');
        } else {
            result.append(slashes, L'\\');
            result.push_back(character);
        }
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

fs::path executable_path(const Command& command, const Environment& environment, const fs::path& directory)
{
    if (command.executable.is_absolute()) return command.executable;
    if (command.executable.has_parent_path()) return fs::absolute(directory / command.executable);
    std::vector<fs::path> directories{directory};
    if (const auto found = environment.find(L"PATH"); found != environment.end()) {
        std::size_t start = 0;
        while (start <= found->second.size()) {
            const auto end = found->second.find(L';', start);
            auto item = found->second.substr(start, end == std::wstring::npos ? end : end - start);
            if (item.size() >= 2 && item.front() == L'"' && item.back() == L'"') item = item.substr(1, item.size() - 2);
            if (!item.empty()) directories.emplace_back(item);
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
    }
    auto filename = command.executable;
    if (!filename.has_extension()) filename += L".exe";
    for (auto parent : directories) {
        if (parent.is_relative()) parent = directory / parent;
        const auto candidate = fs::absolute(parent / filename);
        std::error_code ignored;
        if (fs::is_regular_file(candidate, ignored)) return candidate;
    }
    throw std::runtime_error("Executable was not found on PATH: " + command.executable.u8string());
}

struct Attributes {
    std::vector<unsigned char> memory;
    PPROC_THREAD_ATTRIBUTE_LIST value = nullptr;
    explicit Attributes(const std::array<HANDLE, 2>& inherited) {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        memory.resize(bytes);
        value = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        if (!InitializeProcThreadAttributeList(value, 1, 0, &bytes)) win_error("Initialize child process attributes");
        if (!UpdateProcThreadAttribute(value, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       const_cast<HANDLE*>(inherited.data()), sizeof inherited, nullptr, nullptr)) {
            const auto error = GetLastError();
            DeleteProcThreadAttributeList(value);
            value = nullptr;
            win_error("Restrict child process handles", error);
        }
    }
    ~Attributes() { if (value) DeleteProcThreadAttributeList(value); }
};

void drain(HANDLE pipe, const std::function<void(const std::string&)>& output)
{
    for (unsigned count = 0; count < 16; ++count) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) return;
            win_error("Read process output availability");
        }
        if (!available) return;
        std::array<char, 8192> buffer{};
        DWORD bytes = 0;
        if (!ReadFile(pipe, buffer.data(), std::min<DWORD>(available, static_cast<DWORD>(buffer.size())), &bytes, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) return;
            win_error("Read process output");
        }
        if (bytes && output) output(std::string(buffer.data(), bytes));
    }
}

#else
struct Descriptor {
    int value = -1;
    Descriptor() = default;
    explicit Descriptor(int descriptor) : value(descriptor) {}
    ~Descriptor() { reset(); }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    void reset(int descriptor = -1) { if (value >= 0) ::close(value); value = descriptor; }
};

[[noreturn]] void unix_error(const char* operation, int error = errno)
{
    throw std::system_error(error, std::generic_category(), operation);
}

void pipe_pair(Descriptor& read, Descriptor& write)
{
    int pair[2];
    if (::pipe(pair) != 0) unix_error("Create child output pipe");
    read.reset(pair[0]); write.reset(pair[1]);
    // Desktop launchers may start with stdin/stdout/stderr closed. Keep our
    // control descriptors above them so dup2/close cannot close a new stream.
    for (auto* descriptor : {&read, &write}) {
        if (descriptor->value <= STDERR_FILENO) {
            const int duplicate = ::fcntl(descriptor->value, F_DUPFD, STDERR_FILENO + 1);
            if (duplicate < 0) unix_error("Protect child control descriptor");
            descriptor->reset(duplicate);
        }
    }
    if (::fcntl(read.value, F_SETFD, FD_CLOEXEC) < 0 || ::fcntl(write.value, F_SETFD, FD_CLOEXEC) < 0)
        unix_error("Mark child pipe close-on-exec");
}

std::map<std::string, std::string> make_environment(const Command& command)
{
    std::map<std::string, std::string> result;
    for (auto current = environ; current && *current; ++current) {
        const std::string entry(*current);
        const auto split = entry.find('=');
        if (split != std::string::npos) result[entry.substr(0, split)] = entry.substr(split + 1);
    }
    for (const auto& entry : command.environment) result[entry.first] = entry.second;
    return result;
}

fs::path executable_path(const Command& command, const std::map<std::string, std::string>& environment,
                         const fs::path& directory)
{
    if (command.executable.is_absolute()) return command.executable;
    if (command.executable.has_parent_path()) return fs::absolute(directory / command.executable);
    const auto found = environment.find("PATH");
    const auto path = found == environment.end() ? std::string("/usr/bin:/bin") : found->second;
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto end = path.find(':', start);
        const auto component = path.substr(start, end == std::string::npos ? end : end - start);
        auto parent = component.empty() ? directory : fs::u8path(component);
        if (parent.is_relative()) parent = directory / parent;
        const auto candidate = parent / command.executable;
        if (::access(candidate.c_str(), X_OK) == 0 && !fs::is_directory(candidate)) return candidate;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    throw std::runtime_error("Executable was not found on PATH: " + command.executable.u8string());
}

void drain(int pipe, const std::function<void(const std::string&)>& output)
{
    for (unsigned count = 0; count < 16; ++count) {
        std::array<char, 8192> buffer{};
        const auto bytes = ::read(pipe, buffer.data(), buffer.size());
        if (bytes > 0) { if (output) output(std::string(buffer.data(), static_cast<std::size_t>(bytes))); }
        else if (bytes == 0 || errno == EAGAIN || errno == EWOULDBLOCK) return;
        else if (errno != EINTR) unix_error("Read process output");
    }
}
#endif
} // namespace

void launch_application(const Command& command)
{
    validate_command(command);
    const auto directory = command.working_directory.empty() ? fs::current_path() : fs::absolute(command.working_directory);
    const auto environment = make_environment(command);
    const auto executable = executable_path(command, environment, directory);
#ifdef _WIN32
    auto block = environment_block(environment);
    auto line = quote_argument(executable.wstring());
    for (const auto& argument : command.arguments) line += L" " + quote_argument(wide(argument));
    std::vector<wchar_t> writable(line.begin(), line.end()); writable.push_back(L'\0');
    STARTUPINFOW startup{}; startup.cb = sizeof startup;
    PROCESS_INFORMATION information{};
    if (!CreateProcessW(executable.c_str(), writable.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, block.data(), directory.c_str(),
                        &startup, &information)) win_error("Open application");
    CloseHandle(information.hThread);
    CloseHandle(information.hProcess);
#else
    std::vector<std::string> strings{executable.u8string()}, entries;
    strings.insert(strings.end(), command.arguments.begin(), command.arguments.end());
    for (const auto& entry : environment) entries.push_back(entry.first + "=" + entry.second);
    std::vector<char*> arguments, variables;
    for (auto& value : strings) arguments.push_back(value.data());
    for (auto& value : entries) variables.push_back(value.data());
    arguments.push_back(nullptr); variables.push_back(nullptr);
    Descriptor failure_read, failure_write;
    pipe_pair(failure_read, failure_write);
    const auto child = ::fork();
    if (child < 0) unix_error("Open application");
    if (child == 0) {
        failure_read.reset();
        int failure = 0;
        if (::setsid() < 0 || ::chdir(directory.c_str()) != 0) failure = errno;
        const int null = failure ? -1 : ::open("/dev/null", O_RDWR);
        if (!failure && null < 0) failure = errno;
        for (int descriptor = 0; !failure && descriptor < 3; ++descriptor)
            if (::dup2(null, descriptor) < 0) failure = errno;
        if (null > STDERR_FILENO) ::close(null);
        if (!failure) { ::execve(executable.c_str(), arguments.data(), variables.data()); failure = errno; }
        while (::write(failure_write.value, &failure, sizeof failure) < 0 && errno == EINTR) {}
        _exit(127);
    }
    failure_write.reset();
    int failure = 0;
    ssize_t count;
    do { count = ::read(failure_read.value, &failure, sizeof failure); } while (count < 0 && errno == EINTR);
    if (count != 0) {
        const auto error = count < 0 ? errno : failure;
        while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        unix_error("Open application", error);
    }
    std::thread([child] { while (::waitpid(child, nullptr, 0) < 0 && errno == EINTR) {} }).detach();
#endif
}

ProcessResult run_process(const Command& command, std::function<void(const std::string&)> output,
                          const std::atomic_bool* cancel)
{
    validate_command(command);
    if (cancelled(cancel)) return {-1, true};
    const auto directory = command.working_directory.empty() ? fs::current_path() : fs::absolute(command.working_directory);
    const auto environment = make_environment(command);
    const auto executable = executable_path(command, environment, directory);
#ifdef _WIN32
    auto block = environment_block(environment);
    auto line = quote_argument(executable.wstring());
    for (const auto& argument : command.arguments) line += L" " + quote_argument(wide(argument));
    std::vector<wchar_t> writable(line.begin(), line.end());
    writable.push_back(L'\0');
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle read, write;
    if (!CreatePipe(&read.value, &write.value, &security, 0)) win_error("Create process output pipe");
    if (!SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) win_error("Protect process output reader");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (input.value == INVALID_HANDLE_VALUE) win_error("Create closed process input");
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.value) win_error("Create process job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof limits))
        win_error("Configure process job");
    const std::array<HANDLE, 2> inherited{write.value, input.value};
    Attributes attributes(inherited);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = write.value;
    startup.lpAttributeList = attributes.value;
    PROCESS_INFORMATION information{};
    if (!CreateProcessW(executable.c_str(), writable.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                        block.data(), directory.c_str(), &startup.StartupInfo, &information))
        win_error("Launch process");
    Handle process(information.hProcess), thread(information.hThread);
    if (!AssignProcessToJobObject(job.value, process.value)) {
        const auto error = GetLastError();
        TerminateProcess(process.value, ERROR_CANCELLED);
        WaitForSingleObject(process.value, 5000);
        win_error("Assign child process job", error);
    }
    write.reset(); input.reset();
    if (ResumeThread(thread.value) == static_cast<DWORD>(-1)) win_error("Start child process");
    thread.reset();
    bool stopped = false;
    try {
        while (true) {
            drain(read.value, output);
            const auto state = WaitForSingleObject(process.value, 50);
            if (state == WAIT_OBJECT_0) break;
            if (state == WAIT_FAILED) win_error("Wait for child process");
            if (cancelled(cancel)) {
                stopped = true;
                TerminateJobObject(job.value, ERROR_CANCELLED);
                WaitForSingleObject(process.value, 5000);
                break;
            }
        }
        DWORD code = 0;
        if (!GetExitCodeProcess(process.value, &code)) win_error("Read child exit status");
        // Kill any tool-launched background descendants before draining the
        // final output. They must not keep the pipe or serial device open.
        job.reset();
        while (true) {
            DWORD available = 0;
            if (!PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr) || !available) break;
            drain(read.value, output);
        }
        return {stopped ? -1 : static_cast<int>(code), stopped};
    } catch (...) {
        TerminateJobObject(job.value, ERROR_CANCELLED);
        WaitForSingleObject(process.value, 5000);
        throw;
    }
#else
    std::vector<std::string> arguments{executable.u8string()};
    arguments.insert(arguments.end(), command.arguments.begin(), command.arguments.end());
    std::vector<char*> argv;
    for (auto& item : arguments) argv.push_back(item.data());
    argv.push_back(nullptr);
    std::vector<std::string> entries;
    for (const auto& item : environment) entries.push_back(item.first + "=" + item.second);
    std::vector<char*> envp;
    for (auto& item : entries) envp.push_back(item.data());
    envp.push_back(nullptr);
    Descriptor read, write, error_read, error_write;
    pipe_pair(read, write); pipe_pair(error_read, error_write);
    if (::fcntl(read.value, F_SETFL, O_NONBLOCK) < 0) unix_error("Make process output non-blocking");
    const auto pid = ::fork();
    if (pid < 0) unix_error("Create child process");
    if (pid == 0) {
        ::close(read.value); ::close(error_read.value);
        int error = 0;
        if (::setpgid(0, 0) != 0 || ::chdir(directory.c_str()) != 0) error = errno;
        const int input = error ? -1 : ::open("/dev/null", O_RDONLY);
        if (!error && input < 0) error = errno;
        if (!error && (::dup2(input, STDIN_FILENO) < 0 || ::dup2(write.value, STDOUT_FILENO) < 0
                       || ::dup2(write.value, STDERR_FILENO) < 0)) error = errno;
        if (input > STDERR_FILENO) ::close(input);
        ::close(write.value);
        if (!error) {
            ::execve(executable.c_str(), argv.data(), envp.data());
            error = errno;
        }
        const auto ignored = ::write(error_write.value, &error, sizeof error);
        (void)ignored;
        _exit(127);
    }
    write.reset(); error_write.reset();
    // The child also sets its group before exec, covering either scheduling order.
    ::setpgid(pid, pid);
    int exec_error = 0;
    ssize_t error_bytes;
    do { error_bytes = ::read(error_read.value, &exec_error, sizeof exec_error); } while (error_bytes < 0 && errno == EINTR);
    const auto read_error = errno;
    error_read.reset();
    if (error_bytes != 0) {
        if (error_bytes < 0) exec_error = read_error;
        ::kill(-pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        unix_error("Launch child process", exec_error);
    }
    bool stopped = false;
    auto stop_time = std::chrono::steady_clock::time_point{};
    try {
        siginfo_t status{};
        while (true) {
            drain(read.value, output);
            status = {};
            if (::waitid(P_PID, pid, &status, WEXITED | WNOHANG | WNOWAIT) != 0) {
                if (errno == EINTR) continue;
                unix_error("Read child process status");
            }
            if (!stopped && cancelled(cancel)) {
                stopped = true;
                stop_time = std::chrono::steady_clock::now();
                ::kill(-pid, SIGTERM);
            }
            if (stopped && std::chrono::steady_clock::now() - stop_time >= std::chrono::milliseconds(500)) {
                ::kill(-pid, SIGKILL);
                break;
            }
            if (status.si_pid && !stopped) break;
            pollfd descriptor{read.value, POLLIN, 0};
            if (::poll(&descriptor, 1, 50) < 0 && errno != EINTR) unix_error("Wait for process output");
            if (descriptor.revents & POLLHUP) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        // Keep the parent unreaped until its group is killed so its PID cannot
        // be reused for an unrelated process group during cleanup.
        ::kill(-pid, SIGKILL);
        int status_code = 0;
        while (::waitpid(pid, &status_code, 0) < 0) if (errno != EINTR) unix_error("Reap child process");
        drain(read.value, output);
        const int code = WIFEXITED(status_code) ? WEXITSTATUS(status_code)
            : (WIFSIGNALED(status_code) ? 128 + WTERMSIG(status_code) : -1);
        return {stopped ? -1 : code, stopped};
    } catch (...) {
        ::kill(-pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        throw;
    }
#endif
}

std::vector<SerialPort> enumerate_serial_ports()
{
    std::vector<SerialPort> result;
#ifdef _WIN32
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return result;
    DWORD name_capacity = 0, data_capacity = 0;
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         &name_capacity, &data_capacity, nullptr, nullptr) != ERROR_SUCCESS) {
        RegCloseKey(key);
        return result;
    }
    std::vector<wchar_t> name(name_capacity + 2), value(data_capacity / sizeof(wchar_t) + 2);
    for (DWORD index = 0;; ++index) {
        DWORD characters = static_cast<DWORD>(name.size()), bytes = static_cast<DWORD>(value.size() * sizeof(wchar_t)), type = 0;
        const auto status = RegEnumValueW(key, index, name.data(), &characters, nullptr, &type,
                                          reinterpret_cast<BYTE*>(value.data()), &bytes);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        value[std::min<std::size_t>(bytes / sizeof(wchar_t), value.size() - 1)] = L'\0';
        const auto device = utf8(std::wstring(value.data()));
        if (device.empty()) continue;
        const auto identifier = utf8(std::wstring(name.data(), characters));
        std::string description = "Serial port";
        if (identifier.find("USBSER") != std::string::npos || identifier.find("UsbSer") != std::string::npos)
            description = "USB serial port";
        else if (identifier.find("Bth") != std::string::npos) description = "Bluetooth serial port";
        if (std::none_of(result.begin(), result.end(), [&](const SerialPort& port) { return port.device == device; }))
            result.push_back({device, description});
    }
    RegCloseKey(key);
#else
    std::map<fs::path, SerialPort> ports;
#if defined(__linux__)
    std::error_code error;
    for (fs::directory_iterator it("/dev/serial/by-id", fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        std::error_code ignored;
        const auto actual = fs::canonical(it->path(), ignored);
        if (!ignored) ports[actual] = {it->path().u8string(), it->path().filename().u8string()};
    }
#endif
    std::error_code scan_error;
    for (fs::directory_iterator it("/dev", fs::directory_options::skip_permission_denied, scan_error), end;
         !scan_error && it != end; it.increment(scan_error)) {
        const auto name = it->path().filename().u8string();
#ifdef __APPLE__
        const bool serial = name.rfind("cu.", 0) == 0;
#else
        const bool serial = name.rfind("ttyUSB", 0) == 0 || name.rfind("ttyACM", 0) == 0
            || name.rfind("ttyS", 0) == 0 || name.rfind("ttyAMA", 0) == 0 || name.rfind("rfcomm", 0) == 0;
#endif
        if (!serial) continue;
        std::error_code ignored;
        const auto actual = fs::canonical(it->path(), ignored);
        if (!ignored && ports.find(actual) == ports.end()) ports.emplace(actual, SerialPort{it->path().u8string(), "Serial port"});
    }
    for (auto& port : ports) result.push_back(std::move(port.second));
#endif
    std::sort(result.begin(), result.end(), [](const SerialPort& left, const SerialPort& right) {
        return natural_less(left.device, right.device);
    });
    return result;
}

} // namespace espos::creator
