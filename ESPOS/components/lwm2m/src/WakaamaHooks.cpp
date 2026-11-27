#include "WakaamaHooks.h"
#include <grasp/Allocation.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>

#if defined(ESP_PLATFORM)
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <chrono>
#include <thread>
#else
#include <chrono>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace lwm2m::detail {
namespace {
std::atomic_flag gate = ATOMIC_FLAG_INIT;
AllocationBudget* activeBudget = nullptr;
struct alignas(std::max_align_t) Header {
    AllocationBudget* owner;
    std::size_t bytes;
};
static_assert(sizeof(Header) % alignof(std::max_align_t) == 0);
void yield() noexcept {
#if defined(ESP_PLATFORM)
    vTaskDelay(1);
#else
    std::this_thread::yield();
#endif
}
std::uint32_t seed() noexcept {
    std::uint32_t value = 0;
#if defined(ESP_PLATFORM)
    value = esp_random();
#elif defined(_WIN32)
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof(value), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        value = 0;
#else
    const int descriptor = open("/dev/urandom", O_RDONLY | O_NONBLOCK);
    if (descriptor >= 0) {
        if (read(descriptor, &value, sizeof(value)) != static_cast<ssize_t>(sizeof(value))) value = 0;
        (void)close(descriptor);
    }
#endif
    if (!value) value = static_cast<std::uint32_t>(monotonicMs()) ^ 0x6d2b79f5u;
    return value;
}
} // namespace

EngineScope::EngineScope(AllocationBudget& budget, bool wait) noexcept {
    do {
        if (!gate.test_and_set(std::memory_order_acquire)) {
            activeBudget = &budget;
            acquired_ = true;
            return;
        }
        if (!wait) return;
        yield();
    } while (true);
}
EngineScope::~EngineScope() noexcept {
    if (acquired_) {
        activeBudget = nullptr;
        gate.clear(std::memory_order_release);
    }
}
std::uint64_t monotonicMs() noexcept {
#if defined(ESP_PLATFORM)
    return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000u;
#else
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
} // namespace lwm2m::detail

extern "C" {
void* lwm2m_malloc(std::size_t bytes) {
    using namespace lwm2m::detail;
    auto* budget = activeBudget;
    if (!budget) return nullptr;
    if (!bytes || bytes > std::numeric_limits<std::size_t>::max() - sizeof(Header)) {
        ++budget->failures;
        return nullptr;
    }
    const auto total = bytes + sizeof(Header);
    if (budget->usedBytes > budget->limitBytes || total > budget->limitBytes - budget->usedBytes ||
        budget->usedBlocks >= budget->limitBlocks) {
        ++budget->failures;
        return nullptr;
    }
    auto* header = static_cast<Header*>(grasp::calloc(1, total, budget->placement));
    if (!header) {
        ++budget->failures;
        return nullptr;
    }
    header->owner = budget;
    header->bytes = total;
    budget->usedBytes += total;
    ++budget->usedBlocks;
    budget->peakBytes = std::max(budget->peakBytes, budget->usedBytes);
    budget->peakBlocks = std::max(budget->peakBlocks, budget->usedBlocks);
    return header + 1;
}
void lwm2m_free(void* value) {
    using namespace lwm2m::detail;
    if (!value) return;
    auto* header = static_cast<Header*>(value) - 1;
    auto* budget = header->owner;
    const auto allocated = header->bytes;
    budget->usedBytes -= allocated;
    --budget->usedBlocks;
    // Security-object and TLV temporaries can hold PSKs. Clear their complete
    // allocation body before returning storage, without changing provider APIs.
    volatile std::uint8_t* bytes = static_cast<std::uint8_t*>(value);
    for (std::size_t i = 0; i < allocated - sizeof(Header); ++i) bytes[i] = 0;
    grasp::free(header);
}
char* lwm2m_strdup(const char* text) {
    if (!text) return nullptr;
    const auto size = std::strlen(text);
    if (size == std::numeric_limits<std::size_t>::max()) return nullptr;
    auto* copy = static_cast<char*>(lwm2m_malloc(size + 1));
    if (copy) std::memcpy(copy, text, size + 1);
    return copy;
}
int lwm2m_strncmp(const char* left, const char* right, std::size_t count) {
    return std::strncmp(left, right, count);
}
int lwm2m_strcasecmp(const char* left, const char* right) {
    for (;;) {
        auto a = static_cast<unsigned char>(*left++);
        auto b = static_cast<unsigned char>(*right++);
        if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b + ('a' - 'A'));
        if (a != b || !a || !b) return static_cast<int>(a) - static_cast<int>(b);
    }
}
time_t lwm2m_gettime(void) {
    const auto seconds = lwm2m::detail::monotonicMs() / 1000u;
    if (seconds > static_cast<std::uint64_t>(std::numeric_limits<time_t>::max())) return static_cast<time_t>(-1);
    return static_cast<time_t>(seconds);
}
int lwm2m_seed(void) {
    return static_cast<int>(lwm2m::detail::seed() & static_cast<std::uint32_t>(INT_MAX));
}
void lwm2m_printf(const char*, ...) {}

// Only vendor C translation units remap rand/srand to these names. No libc
// state or application PRNG is changed by creating an LwM2M context. This is a
// per-client noncryptographic CoAP PRNG; transport security is a separate layer.
void espos_lwm2m_srand(unsigned value) {
    if (auto* budget = lwm2m::detail::activeBudget) budget->randomState = value ? value : 0x6d2b79f5u;
}
int espos_lwm2m_rand(void) {
    auto* budget = lwm2m::detail::activeBudget;
    if (!budget) return 0;
    auto value = budget->randomState ? budget->randomState : 0x6d2b79f5u;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    budget->randomState = value;
    return static_cast<int>(value % (static_cast<std::uint64_t>(RAND_MAX) + 1u));
}
} // extern "C"
