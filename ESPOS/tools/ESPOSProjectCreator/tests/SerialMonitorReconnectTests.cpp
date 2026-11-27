#include "SerialMonitorReconnect.h"

#include <iostream>
#include <stdexcept>
#include <vector>

#ifndef ESPOS_SERIAL_RECONNECT_TESTING
#error Compile SerialMonitorReconnectTests with ESPOS_SERIAL_RECONNECT_TESTING defined
#endif

using namespace espos::creator;
using namespace std::chrono_literals;

namespace {
void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

struct FakeClock {
    std::chrono::steady_clock::time_point time{};
    std::vector<std::chrono::milliseconds> waits;
    auto now() const { return time; }
    void wait(std::chrono::milliseconds duration) {
        check(duration > 0ms && duration <= 20ms, "Waits must remain promptly cancellable");
        waits.push_back(duration);
        time += duration;
    }
};

void test_immediate_connection_and_stream()
{
    std::atomic_bool stop{false};
    FakeClock clock;
    int attempts = 0, notices = 0;
    detail::reconnect_serial([&](const auto& connected) {
        ++attempts;
        check(clock.time.time_since_epoch() == 0ms, "First attempt was delayed");
        connected();
    }, [&](const auto&) { ++notices; }, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    check(attempts == 1 && notices == 0 && clock.waits.empty(), "Immediate connection must not retry");
}

void test_usb_return_and_bounded_timeout()
{
    std::atomic_bool stop{false};
    FakeClock clock;
    int attempts = 0, notices = 0;
    detail::reconnect_serial([&](const auto& connected) {
        ++attempts;
        if (attempts < 4) throw std::runtime_error("USB device not present");
        connected();
    }, [&](const std::string& error) {
        check(error == "USB device not present", "Retry status lost last failure");
        ++notices;
    }, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    check(attempts == 4 && notices == 3 && clock.time.time_since_epoch() == 750ms,
          "USB return must retry every 250ms until connected");

    clock = {};
    attempts = notices = 0;
    std::string failure;
    try {
        detail::reconnect_serial([&](const auto&) {
            ++attempts;
            throw std::runtime_error("Port busy");
        }, [&](const auto&) { ++notices; }, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    } catch (const std::exception& error) { failure = error.what(); }
    check(attempts == 60 && notices == 60 && clock.time.time_since_epoch() == 15s,
          "Reconnect must stop retrying at the 15 second deadline");
    check(failure.find("15 seconds") != std::string::npos && failure.find("Port busy") != std::string::npos,
          "Timeout must include the last device error");
}

void test_cancellation()
{
    std::atomic_bool stop{true};
    FakeClock clock;
    int attempts = 0;
    detail::reconnect_serial([&](const auto&) { ++attempts; }, {}, stop,
        [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    check(attempts == 0 && clock.waits.empty(), "Pre-cancelled reconnect attempted to open a port");
    stop = false;
    detail::reconnect_serial([&](const auto&) {
        ++attempts;
        throw std::runtime_error("Port resetting");
    }, {}, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); stop = true; });
    check(attempts == 1 && clock.time.time_since_epoch() == 20ms,
          "Disconnect must cancel the retry wait promptly without reopening");

    stop = false;
    attempts = 0;
    detail::reconnect_serial([&](const auto&) {
        ++attempts;
        stop = true;
        throw std::runtime_error("Open cancelled");
    }, {}, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    check(attempts == 1, "Cancellation during an attempt started a retry");
}

void test_established_failures_and_invalid_settings()
{
    std::atomic_bool stop{false};
    for (bool invalid_settings : {false, true}) {
        FakeClock clock;
        int attempts = 0;
        std::string failure;
        try {
            detail::reconnect_serial([&](const auto& connected) {
                ++attempts;
                if (invalid_settings) throw std::invalid_argument("Invalid baud");
                connected();
                throw std::runtime_error("Stream unplugged");
            }, {}, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
        } catch (const std::exception& error) { failure = error.what(); }
        check(attempts == 1 && clock.waits.empty(), "Established failure or invalid settings must not retry");
        check(failure == (invalid_settings ? "Invalid baud" : "Stream unplugged"), "Original failure was hidden");
    }

    FakeClock clock;
    std::string failure;
    try {
        detail::reconnect_serial([&](const auto&) {
            clock.time += 16s;
            throw std::runtime_error("Slow open failure");
        }, {}, stop, [&] { return clock.now(); }, [&](auto delay) { clock.wait(delay); });
    } catch (const std::exception& error) { failure = error.what(); }
    check(clock.waits.empty() && failure.find("Slow open failure") != std::string::npos,
          "An attempt consuming the deadline must not start another wait");
}
}

int main()
{
    try {
        test_immediate_connection_and_stream();
        test_usb_return_and_bounded_timeout();
        test_cancellation();
        test_established_failures_and_invalid_settings();
        std::cout << "Serial reconnect tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
