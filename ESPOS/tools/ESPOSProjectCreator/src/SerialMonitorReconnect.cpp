#include "SerialMonitorReconnect.h"

#include <algorithm>
#include <stdexcept>
#include <thread>
#include <utility>

namespace espos::creator {
namespace detail {

void reconnect_serial(std::function<void(std::function<void()>)> attempt,
                      std::function<void(const std::string&)> retrying,
                      const std::atomic_bool& stop,
                      std::function<std::chrono::steady_clock::time_point()> now,
                      std::function<void(std::chrono::milliseconds)> wait)
{
    using namespace std::chrono;
    const auto deadline = now() + seconds(15);
    while (!stop.load()) {
        bool connected = false;
        try {
            // Mark the session before forwarding its connection notification so
            // callback exceptions cannot reopen an already established session.
            attempt([&] { connected = true; });
            return;
        } catch (const std::invalid_argument&) {
            // Invalid settings cannot recover when the USB device returns.
            throw;
        } catch (const std::exception& error) {
            if (connected) throw;
            if (stop.load()) return;
            if (now() >= deadline)
                throw std::runtime_error("Could not reconnect serial monitor within 15 seconds: " + std::string(error.what()));
            if (retrying) retrying(error.what());
            const auto next = std::min(now() + milliseconds(250), deadline);
            while (!stop.load() && now() < next) {
                const auto remaining = duration_cast<milliseconds>(next - now());
                wait(std::min(milliseconds(20), std::max(milliseconds(1), remaining)));
            }
            if (!stop.load() && now() >= deadline)
                throw std::runtime_error("Could not reconnect serial monitor within 15 seconds: " + std::string(error.what()));
        }
    }
}

} // namespace detail

void monitor_serial_after_upload(const SerialMonitorOptions& options,
                                 std::function<void(const std::string&)> received,
                                 std::function<void()> connected,
                                 std::function<void(const std::string&)> retrying,
                                 const std::atomic_bool& stop)
{
    detail::reconnect_serial([&](std::function<void()> mark_connected) {
        monitor_serial(options, received, [&] {
            mark_connected();
            if (connected) connected();
        }, stop);
    }, std::move(retrying), stop,
    [] { return std::chrono::steady_clock::now(); },
    [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); });
}

} // namespace espos::creator
