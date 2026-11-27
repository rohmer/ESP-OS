#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace espos::creator {

struct SerialMonitorOptions {
    std::string device;
    unsigned baud = 115200;
};

// Rates represented by the native serial API on this platform. A particular
// USB/serial adapter may still reject a rate it does not support.
const std::vector<unsigned>& serial_baud_rates();

// Runs on the caller's worker thread until stop is set or a device error occurs.
// Opens one serial port exclusively, configures 8N1 without flow control, and
// never writes serial data or deliberately pulses DTR/RTS. received gets raw
// byte chunks, including incomplete UTF-8 sequences and embedded NUL bytes.
// connected is invoked after the port has been successfully configured.
void monitor_serial(const SerialMonitorOptions& options,
                    std::function<void(const std::string&)> received,
                    std::function<void()> connected,
                    const std::atomic_bool& stop);

#ifdef ESPOS_SERIAL_MONITOR_TESTING
namespace detail {
// Internal receive-loop seam for tests without physical serial hardware.
// Reader results: positive = received byte count, zero = idle, negative = EOF.
void receive_serial(std::function<std::ptrdiff_t(char*, std::size_t)> reader,
                    std::function<void(const std::string&)> received,
                    std::function<void()> connected,
                    const std::atomic_bool& stop);
}
#endif

} // namespace espos::creator
