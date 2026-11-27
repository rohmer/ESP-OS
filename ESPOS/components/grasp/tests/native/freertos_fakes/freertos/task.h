#pragma once

#include "FreeRTOS.h"

#include <cassert>
#include <cstdint>

using TaskHandle_t = void *;
using TaskFunction_t = void (*)(void *);

inline std::uint32_t fake_task_last_stack_depth = 0;
inline BaseType_t fake_task_last_affinity = -99;
inline UBaseType_t fake_task_high_water_mark = 64;
inline unsigned fake_task_create_calls = 0;
inline unsigned fake_task_delete_calls = 0;
inline unsigned fake_task_suspend_calls = 0;
inline unsigned fake_task_yield_calls = 0;
inline unsigned fake_task_running_yields = 0;
inline BaseType_t fake_task_running_core = -1;
inline bool fake_task_deleted_while_running = false;
inline TaskHandle_t fake_task_last_handle = nullptr;
inline TaskHandle_t fake_task_current_handle = nullptr;
inline bool fake_task_create_fail = false;
inline TaskHandle_t fake_task_live_handles[16]{};
inline std::size_t fake_task_live_count = 0;
inline StackType_t *fake_task_last_stack = nullptr;
inline UBaseType_t fake_task_last_priority = 0;

inline bool fake_task_is_live(TaskHandle_t handle) {
    for (const auto value : fake_task_live_handles) if (value == handle) return handle != nullptr;
    return false;
}

inline TaskHandle_t fake_task_record_created(StaticTask_t *controlBlock) {
    if (fake_task_create_fail) return nullptr;
    for (auto &value : fake_task_live_handles) {
        if (value == nullptr) {
            value = controlBlock;
            ++fake_task_live_count;
            return value;
        }
    }
    assert(false && "fake task registry exhausted");
    return nullptr;
}

inline void fake_task_reset() {
    assert(fake_task_live_count == 0);
    fake_task_last_stack_depth = 0;
    fake_task_last_affinity = -99;
    fake_task_high_water_mark = 64;
    fake_task_create_calls = 0;
    fake_task_delete_calls = 0;
    fake_task_suspend_calls = 0;
    fake_task_yield_calls = 0;
    fake_task_running_yields = 0;
    fake_task_running_core = -1;
    fake_task_deleted_while_running = false;
    fake_task_last_handle = nullptr;
    fake_task_current_handle = nullptr;
    fake_task_create_fail = false;
    fake_task_last_stack = nullptr;
    fake_task_last_priority = 0;
}

inline void fake_task_yield() {
    ++fake_task_yield_calls;
    if (fake_task_running_yields > 0 && --fake_task_running_yields == 0) {
        fake_task_running_core = -1;
    }
}

#define taskYIELD() fake_task_yield()

inline TaskHandle_t xTaskCreateStaticPinnedToCore(
    TaskFunction_t,
    const char *,
    std::uint32_t stackDepth,
    void *,
    UBaseType_t priority,
    StackType_t *stack,
    StaticTask_t *controlBlock,
    BaseType_t affinity) {
    ++fake_task_create_calls;
    assert(affinity == tskNO_AFFINITY || (affinity >= 0 && affinity < configNUMBER_OF_CORES));
    assert(priority < configMAX_PRIORITIES);
    assert(reinterpret_cast<std::uintptr_t>(stack) % portBYTE_ALIGNMENT == 0);
    fake_task_last_stack_depth = stackDepth;
    fake_task_last_affinity = affinity;
    fake_task_last_stack = stack;
    fake_task_last_priority = priority;
    fake_task_last_handle = fake_task_record_created(controlBlock);
    return fake_task_last_handle;
}

inline TaskHandle_t xTaskCreateStatic(
    TaskFunction_t,
    const char *,
    std::uint32_t stackDepth,
    void *,
    UBaseType_t priority,
    StackType_t *stack,
    StaticTask_t *controlBlock) {
    ++fake_task_create_calls;
    assert(priority < configMAX_PRIORITIES);
    assert(reinterpret_cast<std::uintptr_t>(stack) % portBYTE_ALIGNMENT == 0);
    fake_task_last_stack_depth = stackDepth;
    fake_task_last_stack = stack;
    fake_task_last_priority = priority;
    fake_task_last_handle = fake_task_record_created(controlBlock);
    return fake_task_last_handle;
}

inline void vTaskSuspend(TaskHandle_t handle) {
    assert(fake_task_is_live(handle));
    ++fake_task_suspend_calls;
}

inline void vTaskDelete(TaskHandle_t handle) {
    assert(fake_task_is_live(handle));
    fake_task_deleted_while_running = handle == fake_task_last_handle && fake_task_running_core >= 0;
    for (auto &value : fake_task_live_handles) {
        if (value == handle) { value = nullptr; --fake_task_live_count; break; }
    }
    ++fake_task_delete_calls;
}

inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) {
    return fake_task_high_water_mark;
}

inline TaskHandle_t xTaskGetCurrentTaskHandle() {
    return fake_task_current_handle;
}
