#pragma once

#include <Aspect.h>
#include <array>
#include <cstddef>
#include <cstdint>

namespace espos::startup {
struct BootProgress {
    unsigned percent = 0;
    bool failed = false;
    std::array<char, 160> text{};
    std::uint32_t revision = 0;
};

/** Fixed progress state for the serialized Aspect observer. It stores no
 * borrowed event pointers and calls no LVGL APIs. Copy a snapshot to the
 * thread-safe display mailbox; callers serialize reset/observe/snapshot.
 * Percentage uses actual graph ready counts, is monotonic during a run, and
 * stays below100 until Aspect reports whole-graph readiness.
 */
class StartupProgress final {
public:
    void reset(std::size_t node_count) noexcept;
    void observe(const aspect::AspectChange&, std::size_t ready_count) noexcept;
    void fail(const char* message) noexcept;
    void complete() noexcept;
    BootProgress snapshot() const noexcept { return progress_; }
private:
    void set(unsigned percent, bool failed, const char* text) noexcept;
    std::size_t total_ = 0;
    BootProgress progress_{};
};
} // namespace espos::startup
