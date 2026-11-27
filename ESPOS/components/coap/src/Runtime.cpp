#include "coap/Runtime.h"
#if defined(ESP_PLATFORM)
#include <esp_random.h>
#include <esp_timer.h>
#else
#include <chrono>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__) || defined(__FreeBSD__)
#include <cstdlib>
#else
#include <sys/random.h>
#include <cerrno>
#endif
#endif
#include <algorithm>
#include <limits>

namespace coap {
namespace {
class SystemRuntime final : public Runtime {
public:
    std::uint64_t nowMs() noexcept override {
#if defined(ESP_PLATFORM)
        return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
#else
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
    }
    bool random(MutableBytes output) noexcept override {
#if defined(ESP_PLATFORM)
        if (!output.empty()) esp_fill_random(output.data(), output.size());
        return true;
#elif defined(_WIN32)
        while (!output.empty()) {
            const auto count = static_cast<ULONG>(std::min<std::size_t>(output.size(), std::numeric_limits<ULONG>::max()));
            if (BCryptGenRandom(nullptr, output.data(), count, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;
            output = output.subspan(count);
        }
        return true;
#elif defined(__APPLE__) || defined(__FreeBSD__)
        if (!output.empty()) arc4random_buf(output.data(), output.size());
        return true;
#else
        while (!output.empty()) {
            const auto count = getrandom(output.data(), output.size(), 0);
            if (count < 0) { if (errno == EINTR) continue; return false; }
            if (count == 0) return false;
            output = output.subspan(static_cast<std::size_t>(count));
        }
        return true;
#endif
    }
};
}
Runtime& systemRuntime() noexcept { static SystemRuntime runtime; return runtime; }
} // namespace coap
