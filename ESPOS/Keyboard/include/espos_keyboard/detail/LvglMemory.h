#pragma once

#include "lvgl.h"
#include <cstddef>

#if defined(LV_USE_STDLIB_MALLOC) && defined(LV_STDLIB_BUILTIN) && LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
#include <grasp/Buffer.h>
#endif

namespace espos::keyboard::detail {

// ESPOS_LVGL_PSRAM_POOL v1
// One owner on the LVGL task, declared before lv_init(). Keep it alive through
// lv_deinit(): LVGL owns objects and pool bookkeeping, Grasp owns these bytes.
// In particular, do not remove/free the pool while any LVGL objects are alive,
// or call lv_mem_remove_pool() after lv_deinit() has destroyed the allocator.
class LvglMemoryPool final {
public:
    static constexpr std::size_t capacity_bytes = 512 * 1024;

    LvglMemoryPool() noexcept = default;
    LvglMemoryPool(const LvglMemoryPool&) = delete;
    LvglMemoryPool& operator=(const LvglMemoryPool&) = delete;

    // Call once after lv_init(), before creating displays/widgets. Targets with
    // no initialized PSRAM, and non-builtin LVGL allocators, retain their normal
    // allocation policy. A PSRAM allocation failure is reported to the caller;
    // the 512 KiB request must never consume scarce internal RAM as fallback.
    [[nodiscard]] bool add_available_external_pool() noexcept {
#if defined(ESP_PLATFORM) && defined(LV_USE_STDLIB_MALLOC) && defined(LV_STDLIB_BUILTIN) && LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
        if (!grasp::supports(grasp::Placement::RequireExternal)) return true;
        return attach(grasp::Placement::RequireExternal);
#else
        return true;
#endif
    }

#if defined(LV_USE_STDLIB_MALLOC) && defined(LV_STDLIB_BUILTIN) && LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    // TLSF derives its maximum accepted pool/block size from LV_MEM_SIZE.
    // Use power-of-two slices no larger than that base arena (or 64 KiB),
    // rather than requiring an SDK-wide allocator configuration change. Each
    // slice's TLSF overhead makes its usable block strictly smaller than the
    // limit. Power-of-two slicing also preserves alignment without a tail.
    static constexpr std::size_t slice_bytes = []() constexpr {
        std::size_t bytes = capacity_bytes;
        while (bytes > LV_MEM_SIZE || bytes > 64 * 1024) bytes /= 2;
        return bytes;
    }();
    static_assert(slice_bytes >= 2048, "LVGL builtin allocator requires at least 2 KiB");
    static constexpr std::size_t slice_count = capacity_bytes / slice_bytes;

    // Explicit placement also permits a native test with the real LVGL TLSF
    // allocator. Firmware startup exclusively uses RequireExternal above.
    // Repeated calls on an attached owner are idempotent, with no extra pool.
    [[nodiscard]] bool attach(grasp::Placement placement) noexcept {
        if (attached()) return true;
        grasp::Buffer candidate(capacity_bytes, placement);
        if (candidate.empty()) return false;
        auto* bytes = static_cast<unsigned char*>(candidate.data());
        for (std::size_t i = 0; i < slice_count; ++i) {
            pools_[i] = lv_mem_add_pool(bytes + i * slice_bytes, slice_bytes);
            if (!pools_[i]) {
                // Later pool-list nodes may live in earlier slices. Remove in
                // reverse registration order before candidate releases bytes.
                while (i != 0) lv_mem_remove_pool(pools_[--i]);
                return false;
            }
        }
        storage_ = std::move(candidate);
        return true;
    }

    [[nodiscard]] bool attached() const noexcept { return !storage_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return storage_.size(); }
    [[nodiscard]] const void* data() const noexcept { return storage_.data(); }

private:
    grasp::Buffer storage_;
    lv_mem_pool_t pools_[slice_count]{};
#else
    [[nodiscard]] bool attached() const noexcept { return false; }
    [[nodiscard]] std::size_t size() const noexcept { return 0; }
    [[nodiscard]] const void* data() const noexcept { return nullptr; }
#endif
};

} // namespace espos::keyboard::detail
