#pragma once

#include "../Allocation.h"
#include "../Diagnostics.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>

extern "C" {
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if defined(ESP32) || defined(ESP_PLATFORM)
#include <freertos/idf_additions.h>
#endif
}

#if configSUPPORT_STATIC_ALLOCATION != 1
#error "grasp FreeRTOS task integration requires configSUPPORT_STATIC_ALLOCATION == 1"
#endif

#if !defined(INCLUDE_vTaskDelete) || INCLUDE_vTaskDelete != 1
#error "grasp FreeRTOS task integration requires INCLUDE_vTaskDelete == 1"
#endif

#if !defined(INCLUDE_uxTaskGetStackHighWaterMark) || INCLUDE_uxTaskGetStackHighWaterMark != 1
#error "grasp FreeRTOS task integration requires INCLUDE_uxTaskGetStackHighWaterMark == 1"
#endif

#if (defined(ESP32) || defined(ESP_PLATFORM)) && (!defined(INCLUDE_vTaskSuspend) || INCLUDE_vTaskSuspend != 1)
#error "grasp FreeRTOS task integration on ESP32 requires INCLUDE_vTaskSuspend == 1"
#endif

namespace grasp::FreeRTOS {

using TaskFunction = TaskFunction_t;
using TaskHandle = TaskHandle_t;

inline constexpr std::int32_t NoAffinity = -1;

struct TaskConfig {
    const char *name{"grasp"};
    // Always bytes. Task creation requires at least configMINIMAL_STACK_SIZE
    // bytes on ESP-IDF, or that many StackType_t words on vanilla FreeRTOS.
    // This is a lower bound; budget additional stack for the task's own work.
    std::size_t stackBytes{0};
    // External stacks also require ESP-IDF's external-task-stack option. Even
    // when enabled, task code must not touch that stack while the cache is off.
    Placement stackPlacement{Placement::Internal};
    UBaseType_t priority{tskIDLE_PRIORITY + 1};
    std::int32_t affinity{NoAffinity};
};

namespace Detail {

[[nodiscard]] constexpr bool roundStackBytes(
    std::size_t requestedBytes,
    std::size_t &roundedBytes,
    configSTACK_DEPTH_TYPE &depth) noexcept {
    if (requestedBytes == 0) {
        return false;
    }

    constexpr auto unit = sizeof(StackType_t);
    if (requestedBytes > std::numeric_limits<std::size_t>::max() - (unit - 1)) {
        return false;
    }

    roundedBytes = ((requestedBytes + unit - 1) / unit) * unit;
    const auto units = roundedBytes / unit;
#if defined(ESP32) || defined(ESP_PLATFORM)
    // ESP-IDF's task-creation API uses bytes, not StackType_t words.
    if (roundedBytes > static_cast<std::size_t>(std::numeric_limits<configSTACK_DEPTH_TYPE>::max())) {
#else
    if (units > static_cast<std::size_t>(std::numeric_limits<configSTACK_DEPTH_TYPE>::max())) {
#endif
        return false;
    }

#if defined(ESP32) || defined(ESP_PLATFORM)
    (void)units;
    depth = static_cast<configSTACK_DEPTH_TYPE>(roundedBytes);
#else
    depth = static_cast<configSTACK_DEPTH_TYPE>(units);
#endif
    return true;
}

[[nodiscard]] constexpr std::size_t highWaterMarkBytes(UBaseType_t value) noexcept {
#if defined(ESP32) || defined(ESP_PLATFORM)
    return static_cast<std::size_t>(value);
#else
    return static_cast<std::size_t>(value) * sizeof(StackType_t);
#endif
}

} // namespace Detail

// Raw stack storage can be smaller than the kernel's task-creation minimum.
// Task::create validates that minimum before allocating or entering the port.
class TaskStack {
public:
    TaskStack() noexcept = default;

    explicit TaskStack(std::size_t sizeBytes, Placement placement = Placement::Internal) noexcept {
        (void)allocate(sizeBytes, placement);
    }

    ~TaskStack() noexcept {
        reset();
    }

    TaskStack(const TaskStack &) = delete;
    TaskStack &operator=(const TaskStack &) = delete;

    TaskStack(TaskStack &&other) noexcept {
        moveFrom(other);
    }

    TaskStack &operator=(TaskStack &&other) noexcept {
        if (this != &other) {
            reset();
            moveFrom(other);
        }
        return *this;
    }

    [[nodiscard]] bool allocate(std::size_t sizeBytes, Placement placement = Placement::Internal) noexcept {
        reset();
        if (!validPlacement(placement)) return false;

        std::size_t roundedBytes = 0;
        configSTACK_DEPTH_TYPE depth = 0;
        if (!Detail::roundStackBytes(sizeBytes, roundedBytes, depth)) {
            return false;
        }

        auto allocationPlacement = placement;
#if (defined(ESP32) || defined(ESP_PLATFORM)) && \
    !(defined(CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM) && CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM) && \
    !(defined(CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY) && CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY)
        // Avoid an ESP-IDF portVALID_STACK_MEM assertion when external task
        // stacks are disabled. A preference may fall back; a requirement may not.
        if (placement == Placement::RequireExternal) return false;
        allocationPlacement = Placement::Internal;
#endif
#if defined(portBYTE_ALIGNMENT)
        constexpr auto stackAlignment = alignof(StackType_t) > portBYTE_ALIGNMENT
            ? alignof(StackType_t) : portBYTE_ALIGNMENT;
#else
        constexpr auto stackAlignment = alignof(StackType_t);
#endif
        auto *storage = grasp::allocate(AllocationRequest{
            .sizeBytes = roundedBytes,
            .placement = allocationPlacement,
            .alignment = stackAlignment,
        });
        if (storage == nullptr) {
            return false;
        }

        data_ = static_cast<StackType_t *>(storage);
        requestedBytes_ = sizeBytes;
        allocatedBytes_ = roundedBytes;
        depth_ = depth;
        placement_ = placement;
        return true;
    }

    void reset() noexcept {
        grasp::free(data_);
        data_ = nullptr;
        requestedBytes_ = 0;
        allocatedBytes_ = 0;
        depth_ = 0;
    }

    [[nodiscard]] StackType_t *data() noexcept { return data_; }
    [[nodiscard]] const StackType_t *data() const noexcept { return data_; }
    [[nodiscard]] std::size_t sizeBytes() const noexcept { return requestedBytes_; }
    [[nodiscard]] std::size_t allocatedBytes() const noexcept { return allocatedBytes_; }
    [[nodiscard]] configSTACK_DEPTH_TYPE depth() const noexcept { return depth_; }
    [[nodiscard]] Placement placement() const noexcept { return placement_; }
    [[nodiscard]] Region region() const noexcept { return grasp::regionOf(data_); }
    [[nodiscard]] explicit operator bool() const noexcept { return data_ != nullptr; }

private:
    void moveFrom(TaskStack &other) noexcept {
        data_ = std::exchange(other.data_, nullptr);
        requestedBytes_ = std::exchange(other.requestedBytes_, 0);
        allocatedBytes_ = std::exchange(other.allocatedBytes_, 0);
        depth_ = std::exchange(other.depth_, 0);
        placement_ = other.placement_;
    }

    StackType_t *data_{nullptr};
    std::size_t requestedBytes_{0};
    std::size_t allocatedBytes_{0};
    configSTACK_DEPTH_TYPE depth_{0};
    Placement placement_{Placement::Internal};
};

class Task {
public:
    Task() noexcept = default;

    ~Task() noexcept {
        reset();
    }

    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;

    Task(Task &&other) noexcept {
        moveFrom(other);
    }

    Task &operator=(Task &&other) noexcept {
        if (this != &other) {
            reset();
            moveFrom(other);
        }
        return *this;
    }

    [[nodiscard]] static Task create(
        TaskFunction function,
        void *context,
        const TaskConfig &config) noexcept {
        Task task;
        if (!task.start(function, context, config)) {
            task.reset();
        }
        return task;
    }

    // The owning task must be reset or destroyed from a different task context.
    // Self-deletion cannot return to this function to release the caller-owned
    // static stack and control-block storage safely. The function passed to
    // create() follows the native FreeRTOS contract: it must not return or delete
    // itself. Do not externally delete/resume a task concurrently with reset().
    void reset() noexcept {
        if (handle_ != nullptr) {
#if defined(INCLUDE_xTaskGetCurrentTaskHandle) && INCLUDE_xTaskGetCurrentTaskHandle == 1
            // Suspending/deleting ourselves cannot return to free this storage.
            // Reject the ownership error before vTaskSuspend() could hang it.
            if (xTaskGetCurrentTaskHandle() == handle_) std::abort();
#endif
#if defined(ESP32) || defined(ESP_PLATFORM)
            // ESP-IDF defers deletion of a task still running on either core.
            // Keep its caller-owned stack and TCB alive until deletion is synchronous.
            vTaskSuspend(handle_);
            for (;;) {
                bool running = false;
                for (BaseType_t core = 0; core < configNUMBER_OF_CORES; ++core) {
                    if (xTaskGetCurrentTaskHandleForCore(core) == handle_) {
                        running = true;
                        break;
                    }
                }
                if (!running) {
                    break;
                }
                taskYIELD();
            }
#endif
            vTaskDelete(handle_);
            handle_ = nullptr;
        }
        stack_.reset();
        grasp::free(controlBlock_);
        controlBlock_ = nullptr;
    }

    [[nodiscard]] TaskHandle handle() const noexcept { return handle_; }
    [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
    [[nodiscard]] std::size_t stackSizeBytes() const noexcept { return stack_.sizeBytes(); }
    [[nodiscard]] std::size_t allocatedStackBytes() const noexcept { return stack_.allocatedBytes(); }
    [[nodiscard]] Placement stackPlacement() const noexcept { return stack_.placement(); }
    [[nodiscard]] Region stackRegion() const noexcept { return stack_.region(); }

    [[nodiscard]] std::size_t stackHighWaterMarkBytes() const noexcept {
        if (handle_ == nullptr) {
            return 0;
        }
        return Detail::highWaterMarkBytes(uxTaskGetStackHighWaterMark(handle_));
    }

private:
    [[nodiscard]] bool start(TaskFunction function, void *context, const TaskConfig &config) noexcept {
        if (function == nullptr || config.name == nullptr || config.stackBytes == 0) {
            return false;
        }
#if defined(ESP32) || defined(ESP_PLATFORM)
        // The port writes its initial register frame/TLS into this allocation
        // during creation, before the task has a chance to check its stack.
        if (config.stackBytes < static_cast<std::size_t>(configMINIMAL_STACK_SIZE)) return false;
#else
        // Vanilla configMINIMAL_STACK_SIZE is in words. Divide the requested
        // bytes instead of multiplying the minimum, which could overflow.
        if (config.stackBytes / sizeof(StackType_t) <
            static_cast<std::size_t>(configMINIMAL_STACK_SIZE)) return false;
#endif
#if defined(configMAX_PRIORITIES)
        if (config.priority >= configMAX_PRIORITIES) return false;
#endif
#if defined(ESP32) || defined(ESP_PLATFORM)
        if (config.affinity != NoAffinity &&
            (config.affinity < 0 || config.affinity >= configNUMBER_OF_CORES)) return false;
#else
        if (config.affinity != NoAffinity) return false;
#endif
        if (!stack_.allocate(config.stackBytes, config.stackPlacement)) {
            return false;
        }

        controlBlock_ = static_cast<StaticTask_t *>(grasp::allocate(AllocationRequest{
            .sizeBytes = sizeof(StaticTask_t),
            .placement = Placement::Internal,
            .alignment = alignof(StaticTask_t),
        }));
        if (controlBlock_ == nullptr) {
            stack_.reset();
            return false;
        }

#if defined(ESP32) || defined(ESP_PLATFORM)
        handle_ = xTaskCreateStaticPinnedToCore(
            function,
            config.name,
            stack_.depth(),
            context,
            config.priority,
            stack_.data(),
            controlBlock_,
            config.affinity == NoAffinity ? static_cast<BaseType_t>(tskNO_AFFINITY)
                                          : static_cast<BaseType_t>(config.affinity));
#else
        handle_ = xTaskCreateStatic(
            function,
            config.name,
            stack_.depth(),
            context,
            config.priority,
            stack_.data(),
            controlBlock_);
#endif

        return handle_ != nullptr;
    }

    void moveFrom(Task &other) noexcept {
        handle_ = std::exchange(other.handle_, nullptr);
        controlBlock_ = std::exchange(other.controlBlock_, nullptr);
        stack_ = std::move(other.stack_);
    }

    TaskHandle handle_{nullptr};
    StaticTask_t *controlBlock_{nullptr};
    TaskStack stack_{};
};

} // namespace grasp::FreeRTOS
