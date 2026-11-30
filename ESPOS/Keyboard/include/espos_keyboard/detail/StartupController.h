#pragma once
#include "espos_keyboard/Startup.h"
#include "espos/TaskScheduler.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstddef>
#include <cstring>

namespace espos::keyboard::detail {
struct BootProgress {
    unsigned percent = 0;
    bool failed = false;
    bool finished = false;
    std::uint32_t revision = 0;
    char text[160] = "Starting ESP-OS";
};

// Fixed internal control state. Only the display task touches LVGL. Public
// lifecycle operations are task-context, externally serialized operations;
// progress/status may be exchanged safely with the Aspect task.
class StartupController final {
public:
    esp_err_t begin(const TaskOptions& options, TaskFunction function, bool boot_only = false) {
        portENTER_CRITICAL(&lock_);
        if (boot_only && display_.state == StartupState::Ready &&
            (progress_.failed || progress_.finished || !show_boot_)) {
            const auto revision=progress_.revision+1;
            progress_={};progress_.revision=revision;show_boot_=true;
        }
        if (display_.state == StartupState::Stopping ||
            (task_id_ != invalid_task_id && display_.state != StartupState::Starting && display_.state != StartupState::Ready)) {
            portEXIT_CRITICAL(&lock_); return ESP_ERR_INVALID_STATE;
        }
        if (!boot_only) {
            if (application_.state == StartupState::Stopping || application_.state == StartupState::Failed) {
                portEXIT_CRITICAL(&lock_); return ESP_ERR_INVALID_STATE;
            }
            if (application_.state != StartupState::Ready) {
                application_ = {StartupState::Starting, ESP_ERR_NOT_FINISHED};
                application_requested_ = true;
            }
        }
        if (display_.state == StartupState::Starting || display_.state == StartupState::Ready) {
            portEXIT_CRITICAL(&lock_); return ESP_OK;
        }
        if (task_id_ != invalid_task_id) { portEXIT_CRITICAL(&lock_); return ESP_ERR_INVALID_STATE; }
        display_ = {StartupState::Starting, ESP_ERR_NOT_FINISHED};
        show_boot_ = boot_only;
        portEXIT_CRITICAL(&lock_);
        TaskId created = invalid_task_id;
        const auto result = TaskScheduler::instance().create(options, function, nullptr, created);
        portENTER_CRITICAL(&lock_);
        task_id_ = created;
        if (result != ESP_OK) {
            display_ = {StartupState::Failed, result};
            if (application_requested_) application_ = {StartupState::Failed, result};
        }
        portEXIT_CRITICAL(&lock_);
        return result;
    }
    StartupStatus status() { portENTER_CRITICAL(&lock_); const auto r=application_; portEXIT_CRITICAL(&lock_); return r; }
    StartupStatus display_status() { portENTER_CRITICAL(&lock_); const auto r=display_; portEXIT_CRITICAL(&lock_); return r; }
    bool showing_boot() { portENTER_CRITICAL(&lock_); const bool r=show_boot_; portEXIT_CRITICAL(&lock_); return r; }
    void boot_hidden() {portENTER_CRITICAL(&lock_);show_boot_=false;portEXIT_CRITICAL(&lock_);}
    bool display_ready() {
        portENTER_CRITICAL(&lock_);
        const bool accepted=display_.state==StartupState::Starting;
        if (accepted) display_={StartupState::Ready,ESP_OK};
        portEXIT_CRITICAL(&lock_); return accepted;
    }
    bool take_application_request() {
        portENTER_CRITICAL(&lock_);
        const bool request=application_requested_ && !application_stop_ && !application_live_;
        if (request) { application_requested_=false; application_live_=true; }
        portEXIT_CRITICAL(&lock_); return request;
    }
    bool application_ready() {
        portENTER_CRITICAL(&lock_);
        const bool accepted=application_.state==StartupState::Starting && !application_stop_;
        if (accepted) application_={StartupState::Ready,ESP_OK};
        portEXIT_CRITICAL(&lock_); return accepted;
    }
    bool application_stop_requested() { portENTER_CRITICAL(&lock_); const bool r=application_stop_; portEXIT_CRITICAL(&lock_); return r; }
    void application_finished(esp_err_t result) {
        portENTER_CRITICAL(&lock_);
        application_live_=false; application_requested_=false; application_stop_=false;
        application_={result==ESP_OK?StartupState::Stopped:StartupState::Failed,result};
        portEXIT_CRITICAL(&lock_);
    }
    void finished(esp_err_t result) {
        portENTER_CRITICAL(&lock_);
        display_={result==ESP_OK?StartupState::Stopped:StartupState::Failed,result};
        application_={result==ESP_OK?StartupState::Stopped:StartupState::Failed,result};
        application_live_=false; application_requested_=false; application_stop_=false;
        portEXIT_CRITICAL(&lock_);
    }
    void update(unsigned percent,const char* text,bool failed) {
        portENTER_CRITICAL(&lock_);
        const auto bounded=percent>100?100:percent;
        if (bounded>progress_.percent) progress_.percent=bounded;
        progress_.failed=progress_.failed||failed;
        if (text) {
            std::size_t length=0;
            while(length+1<sizeof(progress_.text)&&text[length]) ++length;
            // Do not split a UTF-8 status name at the fixed mailbox boundary.
            while(length && (static_cast<unsigned char>(text[length])&0xc0)==0x80) --length;
            std::memcpy(progress_.text,text,length);progress_.text[length]=0;
        }
        ++progress_.revision;
        portEXIT_CRITICAL(&lock_);
    }
    void complete() {
        portENTER_CRITICAL(&lock_);
        // Only the coordinator calls this after the entire graph is Ready.
        // An optional service may have reported a provisional failure earlier.
        progress_.failed=false;progress_.percent=100;progress_.finished=true;++progress_.revision;
        portEXIT_CRITICAL(&lock_);
    }
    BootProgress progress() {portENTER_CRITICAL(&lock_);const auto p=progress_;portEXIT_CRITICAL(&lock_);return p;}
    esp_err_t stop_application(std::uint32_t timeout_ms) {
        portENTER_CRITICAL(&lock_);
        application_requested_=false;
        application_stop_=application_live_;
        if(application_live_) application_={StartupState::Stopping,ESP_ERR_NOT_FINISHED};
        else application_={};
        portEXIT_CRITICAL(&lock_);
        const auto begin=xTaskGetTickCount();
        const auto ticks=timeout_ticks(timeout_ms);
        for(;;) {
            portENTER_CRITICAL(&lock_);const bool live=application_live_;portEXIT_CRITICAL(&lock_);
            if(!live) {portENTER_CRITICAL(&lock_);application_={};portEXIT_CRITICAL(&lock_);return ESP_OK;}
            if(static_cast<TickType_t>(xTaskGetTickCount()-begin)>=ticks) return ESP_ERR_TIMEOUT;
            vTaskDelay(1);
        }
    }
    esp_err_t stop(std::uint32_t timeout_ms) {
        portENTER_CRITICAL(&lock_);const auto id=task_id_;
        if(id==invalid_task_id) { reset_locked();portEXIT_CRITICAL(&lock_);return ESP_OK; }
        display_={StartupState::Stopping,ESP_ERR_NOT_FINISHED};
        application_={StartupState::Stopping,ESP_ERR_NOT_FINISHED};
        portEXIT_CRITICAL(&lock_);
        auto& scheduler=TaskScheduler::instance();auto result=scheduler.request_stop(id);
        if(result==ESP_OK) result=scheduler.join(id,timeout_ticks(timeout_ms));
        if(result==ESP_OK) result=scheduler.release(id);
        portENTER_CRITICAL(&lock_);
        if(result==ESP_OK) {task_id_=invalid_task_id;reset_locked();}
        else {display_={StartupState::Stopping,result};application_={StartupState::Stopping,result};}
        portEXIT_CRITICAL(&lock_);return result;
    }
private:
    static TickType_t timeout_ticks(std::uint32_t ms) {
        const auto ticks=(std::uint64_t{ms}*configTICK_RATE_HZ+999u)/1000u;
        const auto maximum=std::uint64_t{portMAX_DELAY}-1u;
        return static_cast<TickType_t>(ticks>maximum?maximum:ticks);
    }
    void reset_locked() {
        display_={};application_={};progress_={};
        show_boot_=application_requested_=application_stop_=application_live_=false;
    }
    portMUX_TYPE lock_=portMUX_INITIALIZER_UNLOCKED;
    StartupStatus display_{},application_{};
    TaskId task_id_=invalid_task_id;
    bool show_boot_=false,application_requested_=false,application_stop_=false,application_live_=false;
    BootProgress progress_{};
};
}
