#pragma once
#include "BootScreen.h"
#include "LvglMemory.h"
#include "LvglDrawMemory.h"
#include "espos_keyboard/DisplayPort.h"
#ifdef ESPOS_WIFI_SETUP_UI
#include "espos_keyboard/WifiSetup.h"
#endif
#include "esp_log.h"
#include <algorithm>
#if __has_include("espos_lvgl_config.h")
#include "espos_lvgl_config.h"
#endif

namespace espos::keyboard::detail {
// One task owns LVGL throughout boot, app initialization and handover. Callbacks
// have lexical/task lifetime; no std::function or wrapper heap allocation.
template<class Init,class Cleanup,class Sync,class Ready>
void run_ui(TaskContext& task,StartupController& controller,int width,int height,
            std::uint32_t (*tick)(),const char* tag,Init initialize,Cleanup cleanup,Sync sync,Ready announced) {
    if(task.stop_requested()) {controller.finished(ESP_OK);return;}
    LvglMemoryPool lvgl_memory;
    LvglDrawMemory draw_memory;
    lv_init();lv_tick_set_cb(tick);
    auto result=lvgl_memory.add_available_external_pool()?ESP_OK:ESP_ERR_NO_MEM;
    if(result==ESP_OK && !draw_memory.add_available_external_memory())result=ESP_ERR_NO_MEM;
    if(draw_memory.attached())ESP_LOGI(tag,"LVGL draw pixels: Grasp PSRAM (on demand)");
    auto deinitialize_lvgl=[&] {
        lv_deinit();
        if(draw_memory.attached()) {
            const auto stats=draw_memory.statistics();
            ESP_LOGI(tag,"LVGL draw pixels: max=%u peak=%u live=%u bytes, %u allocations, %u failures",
                static_cast<unsigned>(stats.max_allocation_bytes),static_cast<unsigned>(stats.peak_bytes),
                static_cast<unsigned>(stats.live_bytes),static_cast<unsigned>(stats.allocations),static_cast<unsigned>(stats.failures));
        }
    };
    if(lvgl_memory.attached()) ESP_LOGI(tag,"LVGL object pool: %u bytes in PSRAM",static_cast<unsigned>(lvgl_memory.size()));
    else if(result!=ESP_OK) ESP_LOGE(tag,"Could not allocate LVGL object pool: %u PSRAM bytes required",static_cast<unsigned>(LvglMemoryPool::capacity_bytes));
    auto* display=result==ESP_OK?lv_display_create(width,height):nullptr;
    if(result==ESP_OK) result=display?configure_boot_display(display):ESP_ERR_NO_MEM;
#ifdef ESPOS_LVGL_ROTATION
    if(result==ESP_OK) lv_display_set_rotation(display,static_cast<lv_display_rotation_t>(ESPOS_LVGL_ROTATION/90));
#endif
    if(result==ESP_OK&&task.stop_requested()) {
#ifdef ESPOS_WIFI_SETUP_UI
        close_wifi_setup();
#endif
        deinitialize_lvgl();controller.finished(ESP_OK);return;
    }
    BootScreen boot;
    bool app_live=false,display_announced=false,boot_announced=false,error_announced=false,completion_painted=false;
    if(result==ESP_OK&&controller.showing_boot()) {
        if(!boot.create(display)) result=ESP_ERR_NO_MEM;
        else {
            boot.apply(controller.progress());
            lv_refr_now(display);(void)lv_timer_handler();
            if(controller.display_ready()) {
                display_announced=boot_announced=true;
                ESP_LOGI(tag,"ESP_OS_BOOT_SCREEN_READY: %dx%d",width,height);
            }
        }
    }
    if(result!=ESP_OK) {
        ESP_LOGE(tag,"Could not initialize display: %s",esp_err_to_name(result));
#ifdef ESPOS_WIFI_SETUP_UI
        close_wifi_setup();
#endif
        deinitialize_lvgl();controller.finished(result);return;
    }
    while(!task.stop_requested()) {
        if(controller.showing_boot()&&!boot.visible()) {
            if(!boot.create(display)) {result=ESP_ERR_NO_MEM;break;}
            boot_announced=false;
        }
        if(controller.take_application_request()) {
            result=configure_display_input(display);
            if(result==ESP_OK) {app_live=true;result=initialize(display);}
            if(result==ESP_OK&&!task.stop_requested()&&controller.application_ready()) announced();
            else {
                if(app_live) {cleanup();app_live=false;}
                const auto failure=result==ESP_OK?ESP_OK:result;
                controller.application_finished(failure);
                if(failure!=ESP_OK) {
                    ESP_LOGE(tag,"Could not initialize application UI: %s",esp_err_to_name(failure));
                    if(controller.showing_boot()) controller.update(controller.progress().percent,"Application UI initialization failed",true);
                    else {
#ifdef ESPOS_WIFI_SETUP_UI
                        close_wifi_setup();
#endif
                        deinitialize_lvgl();controller.finished(failure);return;
                    }
                }
            }
        }
        if(controller.application_stop_requested()) {
            if(app_live) {cleanup();app_live=false;}
            controller.application_finished(ESP_OK);
        }
        if(app_live) sync();
        const auto progress=controller.progress();
#ifdef ESPOS_WIFI_SETUP_UI
        const bool setup_visible = poll_wifi_setup(display);
#else
        constexpr bool setup_visible = false;
#endif
        // Setup owns the top layer while entering credentials. Reordering the
        // boot overlay here would cover the keyboard's Unicode variant popup.
        if(boot.visible() && !setup_visible) boot.apply(progress);
        bool handover=false;
        if(boot.visible()&&progress.finished&&!progress.failed&&completion_painted&&controller.status().state==StartupState::Ready) {
            boot.hide();controller.boot_hidden();handover=true;
        }
        const auto delay_ms=std::min<std::uint32_t>(lv_timer_handler(),20);
        if(boot.visible()&&progress.finished&&!progress.failed&&controller.status().state==StartupState::Ready) {
            lv_refr_now(display);completion_painted=true;
        }
        if(!progress.finished) completion_painted=false;
        if(!display_announced&&controller.display_ready()) display_announced=true;
        if(boot.visible()&&!boot_announced) {lv_refr_now(display);boot_announced=true;ESP_LOGI(tag,"ESP_OS_BOOT_SCREEN_READY: %dx%d",width,height);}
        if(handover) {
            lv_refr_now(display);ESP_LOGI(tag,"ESP_OS_BOOT_SCREEN_DONE: application visible");
            if(draw_memory.attached()) {
                const auto stats=draw_memory.statistics();
                ESP_LOGI(tag,"LVGL draw pixels ready: max=%u peak=%u live=%u bytes, %u failures",
                    static_cast<unsigned>(stats.max_allocation_bytes),static_cast<unsigned>(stats.peak_bytes),
                    static_cast<unsigned>(stats.live_bytes),static_cast<unsigned>(stats.failures));
            }
        }
        if(boot.visible()&&progress.failed&&!error_announced) {lv_refr_now(display);error_announced=true;ESP_LOGE(tag,"ESP_OS_BOOT_ERROR: %s",progress.text);}
        if(!progress.failed) error_announced=false;
        if(!task.delay(std::max<TickType_t>(1,pdMS_TO_TICKS(delay_ms)))) break;
    }
    if(app_live) cleanup();
#ifdef ESPOS_WIFI_SETUP_UI
    close_wifi_setup();
#endif
    controller.application_finished(ESP_OK);
    deinitialize_lvgl();controller.finished(result==ESP_ERR_NO_MEM?result:ESP_OK);
}
}
