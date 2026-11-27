#pragma once

#include "SerialMonitor.h"
#include <chrono>

namespace espos::creator {

// Reopens the upload port immediately, then retries transient open/configuration
// failures for up to 15 seconds while USB serial returns after the board resets.
// Once connected, behaves like monitor_serial: stream failures are reported to
// the caller rather than silently starting a new session. Never resets the board.
void monitor_serial_after_upload(const SerialMonitorOptions& options,
                                 std::function<void(const std::string&)> received,
                                 std::function<void()> connected,
                                 std::function<void(const std::string&)> retrying,
                                 const std::atomic_bool& stop);

#ifdef ESPOS_SERIAL_RECONNECT_TESTING
namespace detail {
// Fake attempt/clock/wait seam; tests never open a serial device or sleep.
void reconnect_serial(std::function<void(std::function<void()>)> attempt,
                      std::function<void(const std::string&)> retrying,
                      const std::atomic_bool& stop,
                      std::function<std::chrono::steady_clock::time_point()> now,
                      std::function<void(std::chrono::milliseconds)> wait);
}
#endif

} // namespace espos::creator
