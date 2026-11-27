#include <Grasp.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>

namespace {
constexpr unsigned thread_count = 8;
constexpr unsigned iterations = 2500;

// Fixed seeds make a failure reproducible; no unbounded corpus or heap growth.
std::uint32_t next(std::uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

bool bytes_equal(const grasp::Buffer& buffer, unsigned char value)
{
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        if (buffer.data<unsigned char>()[i] != value) return false;
    }
    return true;
}

bool lifecycle_worker(unsigned id)
{
    std::uint32_t seed = 0xA17E2B3Du ^ (id + 1) * 2654435761u;
    std::array<grasp::Buffer, 16> blocks;
    std::array<unsigned char, 16> patterns{};
    for (unsigned turn = 0; turn < iterations; ++turn) {
        const auto slot = next(seed) % blocks.size();
        auto& block = blocks[slot];
        if (!bytes_equal(block, patterns[slot])) return false;
        switch (next(seed) % 5) {
        case 0: {
            // Resize preserves the entire valid prefix, not just a sentinel.
            const auto size = next(seed) % 4097;
            const auto preserved = size < block.size() ? size : block.size();
            if (!block.resize(size)) return false;
            for (std::size_t i = 0; i < preserved; ++i) {
                if (block.data<unsigned char>()[i] != patterns[slot]) return false;
            }
            break;
        }
        case 1: {
            grasp::Buffer moved(std::move(block));
            if (block.data() || block.size() != 0 || !bytes_equal(moved, patterns[slot])) return false;
            block = std::move(moved);
            if (moved.data() || moved.size() != 0) return false;
            break;
        }
        case 2: {
            void* previous = block.data();
            const auto previous_size = block.size();
            // Release must not free the block, and it empties the owner.
            void* released = block.release();
            if (released != previous || block.size() != 0 || block.data()) return false;
            if (previous_size && static_cast<unsigned char*>(released)[0] != patterns[slot]) return false;
            grasp::free(released);
            block = grasp::Buffer(next(seed) % 2048 + 1, grasp::Placement::PreferExternal);
            if (!block.data()) return false;
            break;
        }
        case 3:
            block.reset();
            block.reset(); // Repeated reset must be harmless.
            break;
        default: {
            // Allocate/free every power-of-two alignment from 1 through 4096.
            const std::size_t alignment = std::size_t{1} << (next(seed) % 13);
            auto* aligned = grasp::allocate({
                .sizeBytes = next(seed) % 1024 + 1,
                .placement = grasp::Placement::Internal,
                .alignment = alignment,
            });
            if (!aligned || reinterpret_cast<std::uintptr_t>(aligned) % alignment) return false;
            grasp::free(aligned);
            break;
        }
        }
        patterns[slot] = static_cast<unsigned char>(next(seed));
        if (block.size()) std::memset(block.data(), patterns[slot], block.size());
    }
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (!bytes_equal(blocks[i], patterns[i])) return false;
    }
    return true;
}

bool concurrent_counters()
{
    grasp::resetAllocationDiagnostics();
    std::atomic<bool> valid{true};
    std::array<std::thread, thread_count> workers;
    std::atomic<unsigned> completed{0};
    for (auto& worker : workers) worker = std::thread([&] {
        for (unsigned i = 0; i < iterations; ++i) {
            void* storage = grasp::allocate(64, grasp::Placement::Internal);
            if (!storage) valid = false;
            grasp::free(storage);
            // This is the generic backend: required PSRAM is unavailable.
            void* unsupported = grasp::allocate(32, grasp::Placement::RequireExternal);
            if (unsupported) valid = false;
            grasp::free(unsupported);
            void* invalid = grasp::allocate({.sizeBytes = 16, .alignment = 3});
            if (invalid) valid = false;
            grasp::free(invalid);
        }
        ++completed;
    });
    // Concurrent snapshots are safe but deliberately not transactional across
    // fields. Exact accounting is checked only after every writer has joined.
    while (completed.load() != thread_count) {
        const auto snapshot = grasp::allocationDiagnostics();
        if (snapshot.attempts > thread_count * iterations * 3) valid = false;
        std::this_thread::yield();
    }
    for (auto& worker : workers) worker.join();
    const auto stats = grasp::allocationDiagnostics();
    const auto internal = grasp::allocationDiagnostics(grasp::Placement::Internal);
    const auto external = grasp::allocationDiagnostics(grasp::Placement::RequireExternal);
    const auto default_placement = grasp::allocationDiagnostics(grasp::Placement::Default);
    const auto count = thread_count * iterations;
    return valid && stats.attempts == count * 3 && stats.successes == count &&
        stats.failures == count * 2 && stats.invalidRequests == count &&
        stats.requestedBytes == count * (64 + 32 + 16) &&
        stats.successfulBytes == count * 64 && stats.failedBytes == count * 48 &&
        internal.attempts == count && internal.successes == count &&
        external.attempts == count && external.failures == count &&
        default_placement.invalidRequests == count;
}
} // namespace

int main()
{
    static_assert(grasp::AdvancedDiagnosticsEnabled);
    std::atomic<bool> valid{true};
    std::array<std::thread, thread_count> workers;
    for (unsigned i = 0; i < thread_count; ++i) {
        workers[i] = std::thread([&, i] { if (!lifecycle_worker(i)) valid = false; });
    }
    for (auto& worker : workers) worker.join();
    if (!valid || !concurrent_counters()) {
        std::fputs("GRASP_STRESS_FAILED\n", stderr);
        return 1;
    }
    std::printf("GRASP_STRESS_OK threads=%u lifecycle_steps=%u counter_attempts=%u\n",
        thread_count, thread_count * iterations, thread_count * iterations * 3);
}
