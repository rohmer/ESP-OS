// ESPOS_ASPECT_STARTUP v1
#include "Startup.h"
#include "esp_log.h"

extern "C" bool espos_startup_uses_aspect() noexcept { return true; }
extern "C" void app_main() {
    const auto result = espos::startup::start_boot(espos::startup::Profile::Minimal);
    if (!result) ESP_LOGE("startup", "Could not request startup: %s", result.message);
}
