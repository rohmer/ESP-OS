#include "lvgl.h"
#include <cstddef>
namespace {
lv_mem_pool_t checked_add_pool(void*, std::size_t);
void checked_remove_pool(lv_mem_pool_t);
}
// Inject only a registration failure while retaining the real LVGL allocator
// for every successful add/remove. This checks partial-registration rollback.
#define lv_mem_add_pool checked_add_pool
#define lv_mem_remove_pool checked_remove_pool
#include "espos_keyboard/detail/LvglMemory.h"
#undef lv_mem_add_pool
#undef lv_mem_remove_pool
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

using espos::keyboard::detail::LvglMemoryPool;

static_assert(LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN);
static_assert(LV_MEM_SIZE == 65536 && LV_MEM_POOL_EXPAND_SIZE == 0);
static_assert(LvglMemoryPool::slice_bytes == 65536 && LvglMemoryPool::slice_count == 8);
static_assert(!std::is_copy_constructible_v<LvglMemoryPool>);
static_assert(!std::is_move_constructible_v<LvglMemoryPool>);

namespace {
std::size_t add_count, remove_count, fail_after;
lv_mem_pool_t added[LvglMemoryPool::slice_count]{};
lv_mem_pool_t checked_add_pool(void* data, std::size_t size) {
    if (fail_after && add_count == fail_after) return nullptr;
    auto* pool = lv_mem_add_pool(data, size);
    if (pool) added[add_count++] = pool;
    return pool;
}
void checked_remove_pool(lv_mem_pool_t pool) {
    assert(remove_count < add_count);
    assert(pool == added[add_count - remove_count - 1]);
    ++remove_count;
    lv_mem_remove_pool(pool);
}

lv_mem_monitor_t monitor() {
    lv_mem_monitor_t memory{};
    lv_mem_monitor(&memory);
    return memory;
}

// Repeat complete LVGL lifetimes to detect stale pool registration. Grasp's
// generic host backend intentionally has no PSRAM; explicit Internal placement
// exercises the production owner with real Grasp and real LVGL, not API mocks.
void session(bool simulate_early_exit) {
    LvglMemoryPool pool; // Must outlive lv_deinit(), including early failures.
    lv_init();
    const auto initial = monitor();
    assert(initial.total_size <= 65536);
    assert(pool.add_available_external_pool()); // No-op on a native host.
    assert(!pool.attached());
    assert(monitor().total_size == initial.total_size);
    assert(!pool.attach(grasp::Placement::RequireExternal));
    assert(!pool.attached() && !pool.data() && pool.size() == 0);

    {
        grasp::Buffer unsliced(LvglMemoryPool::capacity_bytes, grasp::Placement::Internal);
        assert(!unsliced.empty());
        // Reproduce the device failure: TLSF built for 64 KiB rejects 512 KiB.
        assert(!lv_mem_add_pool(unsliced.data(), unsliced.size()));
    }
    add_count = remove_count = 0;
    fail_after = 3;
    assert(!pool.attach(grasp::Placement::Internal));
    assert(add_count == 3 && remove_count == 3);
    assert(!pool.attached() && !pool.data() && pool.size() == 0);
    assert(monitor().total_size == initial.total_size);
    assert(lv_mem_test() == LV_RESULT_OK);
    add_count = remove_count = fail_after = 0;

    // Leave less than 64 KiB in the original TLSF pool. Successful allocations
    // below must therefore come from the new Grasp-owned pool.
    void* occupied[512]{};
    std::size_t occupied_count = 0;
    while (occupied_count < 512) {
        auto* block = lv_malloc_core(4 * 1024);
        if (!block) break;
        occupied[occupied_count++] = block;
    }
    assert(occupied_count > 0 && occupied_count < 512);
    assert(monitor().free_biggest_size < 64 * 1024);
    assert(pool.attach(grasp::Placement::Internal));
    assert(add_count == LvglMemoryPool::slice_count);
    assert(pool.attached() && pool.data() && pool.size() == 512 * 1024);
    const auto expanded = monitor();
    assert(expanded.total_size > initial.total_size + 500 * 1024);
    const auto* backing = pool.data();
    assert(pool.attach(grasp::Placement::Internal));
    assert(pool.data() == backing && monitor().total_size == expanded.total_size);

    const auto begin = reinterpret_cast<std::uintptr_t>(pool.data());
    void* bulk[8]{};
    for (auto& block : bulk) {
        block = lv_malloc(16 * 1024);
        assert(block);
        const auto address = reinterpret_cast<std::uintptr_t>(block);
        assert(address >= begin && address + 16 * 1024 <= begin + pool.size());
        std::memset(block, 0x5a, 16 * 1024);
    }

    auto* display = lv_display_create(800, 480);
    assert(display);
    auto* root = lv_obj_create(lv_display_get_screen_active(display));
    assert(root);
    for (unsigned i = 0; i < 64; ++i) {
        auto* field = lv_textarea_create(root);
        assert(field);
        lv_textarea_set_text(field, "A real LVGL widget backed by the Grasp pool.");
    }
    assert(lv_mem_test() == LV_RESULT_OK);
    for (auto* block : bulk) lv_free(block);
    for (std::size_t i = 0; i < occupied_count; ++i) lv_free(occupied[i]);
    if (!simulate_early_exit) lv_obj_delete(root);
    // Both normal cleanup and an early exit rely on lv_deinit to release all
    // remaining LVGL objects and pool-list nodes before storage can be freed.
    lv_deinit();
    assert(pool.data() == backing && pool.size() == LvglMemoryPool::capacity_bytes);
}
}

int main() {
    session(false);
    session(true);
    session(false);
    std::puts("Real LVGL TLSF: bounded 512 KiB pool, external-only failure, idempotence, widget allocation and repeated deinit lifetimes passed.");
}
