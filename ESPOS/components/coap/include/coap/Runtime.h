#pragma once
#include "Types.h"

namespace coap {
// Inject a monotonic clock and random source for deterministic protocol tests.
// random must fill every byte or return false. Keep a supplied runtime alive
// and its clock monotonic for the complete client/server lifetime.
class Runtime {
public:
    virtual ~Runtime() = default;
    [[nodiscard]] virtual std::uint64_t nowMs() noexcept = 0;
    [[nodiscard]] virtual bool random(MutableBytes output) noexcept = 0;
};
// Windows CNG / POSIX OS randomness / ESP-IDF esp_fill_random. On ESP-IDF the
// application owns the SDK's physical entropy prerequisites.
[[nodiscard]] Runtime& systemRuntime() noexcept;
} // namespace coap
