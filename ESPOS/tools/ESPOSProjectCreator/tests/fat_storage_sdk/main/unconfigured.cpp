#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstdlib>

#ifdef FAT_STORAGE_LIBRARY_ONLY
#include <FatFilesystem.h>
#endif

extern "C" void app_main() {
#ifdef FAT_STORAGE_LIBRARY_ONLY
    // The optional library remains usable without a configured mount/backend.
    espos::fat::Volume manualVolume;
    if (manualVolume.mounted()) std::abort();
#endif
    std::puts("FAT_STORAGE_UNCONFIGURED_APPLICATION_PASS");
    std::fflush(stdout);
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
