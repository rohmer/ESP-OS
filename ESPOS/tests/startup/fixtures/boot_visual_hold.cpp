// Test fixture only. Added to the isolated main target by run_firmware.py when
// --capture-boot is requested; production startup has no artificial delay.
#include "Startup.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Force this isolated archive member into the final image, so its strong
// configure hook replaces the normal weak default even with static archives.
extern "C" void espos_boot_visual_fixture() {}

namespace espos::startup {
aspect::AspectResult configure_application_startup(aspect::Aspect& boot) {
    auto gate = boot.addGroup("visual.checks.ready").depends("application.ready")
        .condition([] {
            static TickType_t started = 0;
            static bool waiting = false;
            const auto now = xTaskGetTickCount();
            if (!waiting) {
                started = now;
                waiting = true;
                ESP_LOGI("boot_validation", "BOOT_VISUAL_HOLD: retaining boot progress for screenshot");
            }
            return static_cast<TickType_t>(now - started) >= pdMS_TO_TICKS(3000);
        }, 10000);
    return gate.result();
}
}
