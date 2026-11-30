#pragma once
#include "lvgl.h"
#include <cstddef>

#if defined(LV_USE_STDLIB_MALLOC) && defined(LV_STDLIB_BUILTIN) && LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN && LV_USE_DRAW_SW
#define ESPOS_LVGL_GRASP_DRAW_MEMORY 1
#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 6
#error "ESP-OS draw memory requires the pinned LVGL 9.6 draw-buffer handler layout"
#endif
#include <src/draw/lv_draw_buf_private.h>
#include <grasp/Allocation.h>
#include <grasp/Diagnostics.h>
#include <array>
#include <cstdlib>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#else
#include <atomic>
#endif
#endif

namespace espos::keyboard::detail {

// LVGL's widget/TLSF pools stay unchanged. Only software-renderer pixel buffers
// use Grasp, so a clipped transform layer can exceed one TLSF pool's block size.
// Declare this owner before lv_init(), install after lv_init(), and keep it alive
// through lv_deinit(). LVGL buffers retain a POINTER to their handlers: restoring
// callbacks while their pixel allocations are alive would free them incorrectly.
class LvglDrawMemory final {
public:
    struct Statistics {
        std::size_t allocations = 0, frees = 0, live_allocations = 0;
        std::size_t live_bytes = 0, peak_bytes = 0, max_allocation_bytes = 0;
        std::size_t failures = 0, foreign_frees = 0, shutdown_reclaims = 0;
    };
    static constexpr std::size_t record_count = 64;
    LvglDrawMemory() noexcept = default;
    LvglDrawMemory(const LvglDrawMemory&) = delete;
    LvglDrawMemory& operator=(const LvglDrawMemory&) = delete;
    ~LvglDrawMemory() noexcept {
#ifdef ESPOS_LVGL_GRASP_DRAW_MEMORY
        if (!installed_) return;
        if (lv_is_initialized()) {
            // Optional early retirement is safe only after all draw pixels have
            // been destroyed. Normal run_ui teardown uses the deinitialized path.
            bool busy = false;
            {
                Guard guard;
                busy = callbacks_in_flight_ != 0;
                for (const auto& record : records_) if (record.state != State::Empty) busy = true;
                if (!busy) {
                    handlers_->buf_malloc_cb = previous_malloc_;
                    handlers_->buf_free_cb = previous_free_;
                    if (owner_ == this) owner_ = nullptr;
                    installed_ = false;
                }
            }
            if (busy) std::abort();
            return;
        } else {
            // Normally LVGL has freed every pixel. Reclaim any orphaned manual
            // draw buffer only after LVGL itself can no longer access it.
            for (auto& record : records_) if (record.state == State::Live) {
                auto* pointer = record.pointer;
                ++statistics_.shutdown_reclaims;
                free_owned(pointer);
            }
        }
        Guard guard;
        if (owner_ == this) owner_ = nullptr;
        installed_ = false;
        // Do not dereference handlers_ after lv_deinit(): its global storage may
        // already be gone. The next lv_init() initializes its own defaults.
#endif
    }

    [[nodiscard]] bool add_available_external_memory() noexcept {
#if defined(ESP_PLATFORM) && defined(ESPOS_LVGL_GRASP_DRAW_MEMORY)
        if (!grasp::supports(grasp::Placement::RequireExternal)) return true;
        return attach(grasp::Placement::RequireExternal);
#else
        return true;
#endif
    }
    [[nodiscard]] bool attached() const noexcept {
#ifdef ESPOS_LVGL_GRASP_DRAW_MEMORY
        return installed_;
#else
        return false;
#endif
    }
    [[nodiscard]] Statistics statistics() const noexcept {
#ifdef ESPOS_LVGL_GRASP_DRAW_MEMORY
        Guard guard;
        return statistics_;
#else
        return {};
#endif
    }

#ifdef ESPOS_LVGL_GRASP_DRAW_MEMORY
    // Explicit placement supports native tests with the real Grasp allocator.
    // Firmware startup above exclusively selects RequireExternal (8-bit PSRAM),
    // never an internal fallback. No large pixel allocation is made until LVGL
    // requests one, and there is no arbitrary per-buffer size cap.
    [[nodiscard]] bool attach(grasp::Placement placement) noexcept {
        if (installed_) return true;
        if (!lv_is_initialized() || !grasp::supports(placement)) return false;
        auto* handlers = lv_draw_buf_get_handlers();
        if (!handlers || !handlers->buf_malloc_cb || !handlers->buf_free_cb) return false;
        Guard guard;
        if (owner_) return false;
        previous_malloc_ = handlers->buf_malloc_cb;
        previous_free_ = handlers->buf_free_cb;
        handlers_ = handlers;
        placement_ = placement;
        owner_ = this;
        // Preserve alignment, stride, copy, clear and cache callbacks exactly.
        handlers->buf_malloc_cb = allocate_pixels;
        handlers->buf_free_cb = free_pixels;
        installed_ = true;
        return true;
    }

private:
    enum class State : unsigned char { Empty, Reserved, Live, Releasing };
    struct Record { void* pointer = nullptr; std::size_t bytes = 0; State state = State::Empty; };
    struct Guard {
        Guard() noexcept {
#ifdef ESP_PLATFORM
            portENTER_CRITICAL(&lock_);
#else
            while (lock_.test_and_set(std::memory_order_acquire)) {}
#endif
        }
        ~Guard() noexcept {
#ifdef ESP_PLATFORM
            portEXIT_CRITICAL(&lock_);
#else
            lock_.clear(std::memory_order_release);
#endif
        }
    };
    // Acquired together with owner_ under Guard, so early retirement also sees
    // callbacks between metadata operations (including a foreign-pointer free).
    struct CallbackLease {
        LvglDrawMemory& owner;
        ~CallbackLease() noexcept { Guard guard; --owner.callbacks_in_flight_; }
    };
    static constexpr std::size_t alignment = LV_DRAW_BUF_ALIGN > 64 ? LV_DRAW_BUF_ALIGN : 64;
    static_assert((alignment & (alignment - 1)) == 0, "LVGL draw alignment must be a power of two");

    static void* allocate_pixels(std::size_t bytes, lv_color_format_t) noexcept {
        LvglDrawMemory* owner = nullptr;
        Record* selected = nullptr;
        {
            Guard guard;
            owner = owner_;
            if (!owner) return nullptr;
            ++owner->callbacks_in_flight_;
            for (auto& record : owner->records_) if (record.state == State::Empty) {
                record.state = State::Reserved; record.bytes = bytes;
                selected = &record; break;
            }
            if (!selected) { ++owner->statistics_.failures; --owner->callbacks_in_flight_; return nullptr; }
        }
        CallbackLease lease{*owner};
        // Never invoke Grasp or another allocator while holding the metadata
        // lock; draw workers may also request/release pixel buffers.
        void* pointer = grasp::allocate({.sizeBytes=bytes, .placement=owner->placement_, .alignment=alignment});
        {
            Guard guard;
            if (!pointer) { *selected = {}; ++owner->statistics_.failures; return nullptr; }
            selected->pointer = pointer; selected->state = State::Live;
            auto& stats = owner->statistics_;
            ++stats.allocations; ++stats.live_allocations; stats.live_bytes += bytes;
            if (stats.live_bytes > stats.peak_bytes) stats.peak_bytes = stats.live_bytes;
            if (bytes > stats.max_allocation_bytes) stats.max_allocation_bytes = bytes;
        }
        return pointer;
    }
    bool free_owned(void* pointer) noexcept {
        Record* selected = nullptr;
        {
            Guard guard;
            for (auto& record : records_) if (record.pointer == pointer && record.state != State::Empty) {
                if (record.state == State::Releasing) return true;
                record.state = State::Releasing; selected = &record; break;
            }
        }
        if (!selected) return false;
        grasp::free(pointer);
        {
            Guard guard;
            ++statistics_.frees; --statistics_.live_allocations;
            statistics_.live_bytes -= selected->bytes;
            *selected = {};
        }
        return true;
    }
    static void free_pixels(void* pointer) noexcept {
        if (!pointer) return;
        LvglDrawMemory* owner = nullptr;
        lv_draw_buf_free_cb_t previous_free = nullptr;
        {
            Guard guard;
            owner = owner_;
            if (owner) { previous_free = owner->previous_free_; ++owner->callbacks_in_flight_; }
        }
        if (!owner) return;
        CallbackLease lease{*owner};
        if (owner->free_owned(pointer)) return;
        { Guard guard; ++owner->statistics_.foreign_frees; }
        // Existing buffers may predate installation. Their original allocator
        // retains ownership; never pass such a pointer to Grasp.
        if (previous_free) previous_free(pointer);
    }

    inline static LvglDrawMemory* owner_ = nullptr;
#ifdef ESP_PLATFORM
    inline static portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
#else
    inline static std::atomic_flag lock_ = ATOMIC_FLAG_INIT;
#endif
    std::array<Record, record_count> records_{};
    Statistics statistics_{};
    grasp::Placement placement_ = grasp::Placement::RequireExternal;
    lv_draw_buf_handlers_t* handlers_ = nullptr;
    lv_draw_buf_malloc_cb_t previous_malloc_ = nullptr;
    lv_draw_buf_free_cb_t previous_free_ = nullptr;
    bool installed_ = false;
    std::size_t callbacks_in_flight_ = 0;
#endif
};
} // namespace espos::keyboard::detail
