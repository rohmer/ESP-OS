#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace espos::trace {
// Receives QEMU's read-only UART relay on loopback. The callbacks run on the
// calling worker thread; stop is checked at least every 100 ms. EOF is normal.
void monitor_qemu(std::uint16_t port,
                  const std::function<void(const std::string&)>& received,
                  const std::function<void()>& connected,
                  const std::atomic_bool& stop);
}
