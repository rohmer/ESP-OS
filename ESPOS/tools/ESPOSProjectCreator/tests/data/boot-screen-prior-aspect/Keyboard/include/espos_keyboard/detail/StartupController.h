#pragma once

#include "espos_keyboard/Startup.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"

namespace espos::keyboard::detail {

// Fixed control state shared by the mutually exclusive hardware/QEMU/generated
// UI startup implementations. Lifecycle calls are externally serialized; the
// LVGL worker and readiness readers synchronize through this short spinlock.
class StartupController final {
public:
    esp_err_t begin(const TaskOptions& options, TaskFunction function)
    {
        portENTER_CRITICAL(&lock_);
        if (status_.state == StartupState::Starting || status_.state == StartupState::Ready) {
            portEXIT_CRITICAL(&lock_);
            return ESP_OK;
        }
        if (status_.state == StartupState::Stopping || task_id_ != invalid_task_id) {
            portEXIT_CRITICAL(&lock_);
            return ESP_ERR_INVALID_STATE;
        }
        status_ = {StartupState::Starting, ESP_ERR_NOT_FINISHED};
        portEXIT_CRITICAL(&lock_);

        TaskId created = invalid_task_id;
        const auto result = TaskScheduler::instance().create(options, function, nullptr, created);
        portENTER_CRITICAL(&lock_);
        task_id_ = created;
        // The worker may already have published Ready/Failed. Never overwrite
        // it with Starting when create() returns on the other core.
        if (result != ESP_OK) status_ = {StartupState::Failed, result};
        portEXIT_CRITICAL(&lock_);
        return result;
    }

    StartupStatus status()
    {
        portENTER_CRITICAL(&lock_);
        const auto result = status_;
        portEXIT_CRITICAL(&lock_);
        return result;
    }

    bool ready()
    {
        portENTER_CRITICAL(&lock_);
        const bool accepted = status_.state == StartupState::Starting;
        if (accepted) status_ = {StartupState::Ready, ESP_OK};
        portEXIT_CRITICAL(&lock_);
        return accepted;
    }

    void finished(esp_err_t result)
    {
        portENTER_CRITICAL(&lock_);
        status_ = {result == ESP_OK ? StartupState::Stopped : StartupState::Failed, result};
        portEXIT_CRITICAL(&lock_);
    }

    esp_err_t stop(std::uint32_t timeout_ms)
    {
        portENTER_CRITICAL(&lock_);
        const auto id = task_id_;
        if (id == invalid_task_id) {
            status_ = {};
            portEXIT_CRITICAL(&lock_);
            return ESP_OK;
        }
        status_ = {StartupState::Stopping, ESP_ERR_NOT_FINISHED};
        portEXIT_CRITICAL(&lock_);

        auto& scheduler = TaskScheduler::instance();
        auto result = scheduler.request_stop(id);
        if (result == ESP_OK) {
            const auto ticks = (std::uint64_t{timeout_ms} * configTICK_RATE_HZ + 999u) / 1000u;
            const auto maximum = std::uint64_t{portMAX_DELAY} - 1u;
            result = scheduler.join(id, static_cast<TickType_t>(ticks > maximum ? maximum : ticks));
        }
        if (result == ESP_OK) result = scheduler.release(id);
        portENTER_CRITICAL(&lock_);
        if (result == ESP_OK) {
            task_id_ = invalid_task_id;
            status_ = {};
        } else {
            status_ = {StartupState::Stopping, result};
        }
        portEXIT_CRITICAL(&lock_);
        return result;
    }

private:
    portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    StartupStatus status_{};
    TaskId task_id_ = invalid_task_id;
};

} // namespace espos::keyboard::detail
