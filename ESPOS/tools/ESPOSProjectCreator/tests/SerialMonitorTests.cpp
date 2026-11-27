#include "SerialMonitor.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

#ifndef _WIN32
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#endif

#ifndef ESPOS_SERIAL_MONITOR_TESTING
#error Compile SerialMonitorTests with ESPOS_SERIAL_MONITOR_TESTING defined
#endif

using namespace espos::creator;
using namespace std::chrono_literals;

namespace {
void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

template<class Operation> void fails(Operation operation, const char* message)
{
    bool failed = false;
    try { operation(); } catch (const std::exception&) { failed = true; }
    check(failed, message);
}

template<class Predicate> bool await(Predicate predicate, std::chrono::milliseconds timeout = 1500ms)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!predicate() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(5ms);
    return predicate();
}

void test_validation_and_pre_cancel()
{
    const auto& rates = serial_baud_rates();
    check(std::is_sorted(rates.begin(), rates.end()), "Baud choices should be sorted");
    check(std::adjacent_find(rates.begin(), rates.end()) == rates.end(), "Baud choices contain duplicates");
    check(std::find(rates.begin(), rates.end(), 115200u) != rates.end(), "Default baud rate is unavailable");
    std::atomic_bool stop{true};
#ifdef _WIN32
    const std::string device = "COM9876";
#else
    const std::string device = "/dev/ESPOS_SERIAL_MONITOR_TEST_MUST_NOT_OPEN";
#endif
    int callbacks = 0;
    monitor_serial({device, 115200}, [&](const std::string&) { ++callbacks; }, [&] { ++callbacks; }, stop);
    check(callbacks == 0, "A pre-cancelled monitor opened or signaled a connection");
    for (const auto& invalid : {std::string{}, std::string("bad\nport"), std::string("bad\0port", 8)})
        fails([&] { monitor_serial({invalid, 115200}, {}, {}, stop); }, "Invalid serial device was accepted");
    for (unsigned invalid : {0u, 1u, 9601u})
        fails([&] { monitor_serial({device, invalid}, {}, {}, stop); }, "Unsupported baud rate was accepted");
#ifdef _WIN32
    for (const auto* invalid : {"COM0", "COM+1", "COM1/file", "COM999999999999999999999", "arbitrary-file"})
        fails([&] { monitor_serial({invalid, 115200}, {}, {}, stop); }, "Invalid Windows COM name was accepted");
    monitor_serial({"\\\\.\\com9876", 9600}, {}, {}, stop);
#endif
}

void test_bytes_and_callback_contract()
{
    std::atomic_bool stop{false};
    const std::vector<std::string> input{
        "ESP-OS ready\r\n", std::string("a\0b", 3), std::string("\xc3", 1), std::string("\xa9\n", 2)
    };
    std::size_t next = 0;
    int connections = 0;
    std::string received;
    detail::receive_serial([&](char* bytes, std::size_t capacity) -> std::ptrdiff_t {
        check(connections == 1, "Bytes arrived before connection notification");
        if (next == input.size()) { stop = true; return 0; }
        const auto& chunk = input[next++];
        check(chunk.size() <= capacity, "Fake input is too large");
        std::memcpy(bytes, chunk.data(), chunk.size());
        return static_cast<std::ptrdiff_t>(chunk.size());
    }, [&](const std::string& chunk) { received += chunk; }, [&] { ++connections; }, stop);
    std::string expected;
    for (const auto& chunk : input) expected += chunk;
    check(received == expected, "Raw serial bytes were lost, transformed, or truncated");
    check(connections == 1, "Connection callback was not sent exactly once");

    stop = false;
    fails([&] { detail::receive_serial([](char*, std::size_t) { return -1; }, {}, {}, stop); },
          "Device EOF did not report disconnection");
    fails([&] { detail::receive_serial([](char*, std::size_t size) { return static_cast<std::ptrdiff_t>(size + 1); }, {}, {}, stop); },
          "A corrupt receive count was accepted");
    int reads = 0;
    fails([&] { detail::receive_serial([&](char*, std::size_t) { ++reads; return 0; }, {}, [] {
        throw std::runtime_error("connected handler failed");
    }, stop); }, "Connection handler failure was hidden");
    check(reads == 0, "Read loop continued after its connected handler failed");
    fails([&] { detail::receive_serial([](char* bytes, std::size_t) { bytes[0] = 'x'; return 1; }, [](const std::string&) {
        throw std::runtime_error("receive handler failed");
    }, {}, stop); }, "Receive handler failure was hidden");
}

void test_idle_disconnect_latency()
{
    std::atomic_bool stop{false}, connected{false}, done{false};
    std::exception_ptr error;
    std::thread reader([&] {
        try {
            detail::receive_serial([](char*, std::size_t) { return 0; }, {}, [&] { connected = true; }, stop);
        } catch (...) { error = std::current_exception(); }
        done = true;
    });
    const bool opened = await([&] { return connected.load(); });
    const auto requested = std::chrono::steady_clock::now();
    stop = true;
    reader.join();
    check(opened && done, "Idle fake monitor did not connect and stop");
    if (error) std::rethrow_exception(error);
    check(std::chrono::steady_clock::now() - requested < 500ms, "Idle Disconnect was not prompt");
}

#ifndef _WIN32
struct PseudoTerminal {
    int master = -1, observer = -1;
    std::string slave;
    termios original{};
    PseudoTerminal()
    {
        master = ::posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (master < 0) throw std::runtime_error("Cannot allocate test pseudo-terminal");
        if (::grantpt(master) || ::unlockpt(master)) {
            ::close(master);
            throw std::runtime_error("Cannot configure test pseudo-terminal");
        }
        const auto name = ::ptsname(master);
        if (!name) { ::close(master); throw std::runtime_error("Cannot name test pseudo-terminal"); }
        slave = name;
        observer = ::open(slave.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (observer < 0 || ::tcgetattr(observer, &original)) {
            if (observer >= 0) ::close(observer);
            ::close(master);
            throw std::runtime_error("Cannot inspect test pseudo-terminal");
        }
    }
    ~PseudoTerminal() { if (observer >= 0) ::close(observer); if (master >= 0) ::close(master); }
    PseudoTerminal(const PseudoTerminal&) = delete;
    PseudoTerminal& operator=(const PseudoTerminal&) = delete;
};

void test_native_pseudo_terminal()
{
    PseudoTerminal terminal;
    std::atomic_bool stop{false}, connected{false}, done{false};
    std::mutex mutex;
    std::string received;
    std::exception_ptr error;
    std::thread reader([&] {
        try {
            monitor_serial({terminal.slave, 115200}, [&](const std::string& bytes) {
                std::lock_guard<std::mutex> lock(mutex);
                received += bytes;
            }, [&] { connected = true; }, stop);
        } catch (...) { error = std::current_exception(); }
        done = true;
    });
    const bool opened = await([&] { return connected.load() || done.load(); });
    const std::string payload("ESP-OS\r\n\0\xc3\xa9\n", 12);
    termios configured{};
    const bool inspected = connected && ::tcgetattr(terminal.observer, &configured) == 0;
    bool close_on_exec = false;
    struct stat observed{};
    if (connected && ::fstat(terminal.observer, &observed) == 0) {
        for (int descriptor = 3; descriptor < 256; ++descriptor) {
            if (descriptor == terminal.observer || descriptor == terminal.master) continue;
            struct stat candidate{};
            if (::fstat(descriptor, &candidate) == 0 && S_ISCHR(candidate.st_mode)
                && candidate.st_rdev == observed.st_rdev && candidate.st_dev == observed.st_dev) {
                const auto flags = ::fcntl(descriptor, F_GETFD);
                close_on_exec = flags >= 0 && (flags & FD_CLOEXEC) != 0;
            }
        }
    }
    const bool wrote = connected && ::write(terminal.master, payload.data(), payload.size()) == static_cast<ssize_t>(payload.size());
    const bool read_all = await([&] { std::lock_guard<std::mutex> lock(mutex); return received.size() >= payload.size() || done.load(); });
    const auto requested = std::chrono::steady_clock::now();
    stop = true;
    reader.join();
    check(opened && connected, "Native monitor did not connect to a pseudo-terminal");
    if (error) std::rethrow_exception(error);
    check(inspected && (configured.c_cflag & CSIZE) == CS8 && !(configured.c_cflag & (PARENB | CSTOPB)), "Native monitor did not configure 8N1");
    check(close_on_exec, "Build/upload child processes could inherit the native serial descriptor");
    check(!(configured.c_lflag & (ICANON | ECHO)) && !(configured.c_iflag & (IXON | IXOFF)), "Native monitor did not configure raw input/no flow control");
    check(wrote && read_all && received == payload, "Native monitor changed or lost pseudo-terminal bytes");
    check(std::chrono::steady_clock::now() - requested < 500ms, "Native Disconnect was not prompt");
    termios restored{};
    check(::tcgetattr(terminal.observer, &restored) == 0 && restored.c_lflag == terminal.original.c_lflag,
          "Native monitor did not restore previous terminal input settings");
    const auto reopened = ::open(terminal.slave.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    check(reopened >= 0, "Disconnect did not release serial exclusivity");
    ::close(reopened);
}

void test_native_removal_and_callback_cleanup()
{
    PseudoTerminal terminal;
    std::atomic_bool stop{false}, connected{false}, done{false};
    std::exception_ptr error;
    std::thread reader([&] {
        try { monitor_serial({terminal.slave, 9600}, {}, [&] { connected = true; }, stop); }
        catch (...) { error = std::current_exception(); }
        done = true;
    });
    const bool opened = await([&] { return connected.load() || done.load(); });
    if (connected) { ::close(terminal.master); terminal.master = -1; }
    const bool removal = await([&] { return done.load(); });
    stop = true;
    reader.join();
    check(opened && connected && removal && error, "Removed pseudo-terminal did not report an error and release its worker");
    PseudoTerminal callback_port;
    stop = false;
    fails([&] { monitor_serial({callback_port.slave, 115200}, {}, [] {
        throw std::runtime_error("handler failed");
    }, stop); }, "Native callback exception was hidden");
    const auto reopened = ::open(callback_port.slave.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    check(reopened >= 0, "A callback exception leaked serial exclusivity");
    ::close(reopened);
}
#endif
} // namespace

int main()
{
    try {
        test_validation_and_pre_cancel();
        test_bytes_and_callback_contract();
        test_idle_disconnect_latency();
#ifndef _WIN32
        test_native_pseudo_terminal();
        test_native_removal_and_callback_cleanup();
#endif
        std::cout << "Serial monitor validation, raw receive, callbacks and disconnect tests passed; no physical ports opened.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Serial monitor test failed: " << error.what() << '\n';
        return 1;
    }
}
