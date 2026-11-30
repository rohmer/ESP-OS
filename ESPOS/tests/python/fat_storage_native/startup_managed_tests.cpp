#include "espos_fat_storage.h"
#include "esp_log.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(value) do { if (!(value)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #value); std::abort(); } } while (false)
namespace storage = espos::fat::configured;
extern "C" void __wrap_app_main(void);
namespace { unsigned applications = 0; }
extern "C" bool espos_startup_uses_aspect() noexcept { return true; }
extern "C" void __real_app_main(void)
{
    ++applications;
    CHECK(!storage::volume().mounted());
    CHECK(fake.mountCalls == 0 && fakeLogs.successes == 0 && fakeLogs.errors == 0);
}

int main()
{
    fake = {}; fakeLogs = {};
    __wrap_app_main();
    CHECK(applications == 1 && !espos_fat_storage_ready());
    CHECK(espos_fat_storage_stop() == ESP_OK && fake.freeCalls == 0);

    // The graph explicitly starts configured storage only after prerequisites.
    // Propagate the real mount error, keep readiness false, never format media.
    fake.mountResult = -600;
    CHECK(espos_fat_storage_start() == -600);
    CHECK(!espos_fat_storage_ready() && fake.mountCalls == 1 && !fake.format);
    fake.mountResult = ESP_OK;
    CHECK(espos_fat_storage_start() == ESP_OK && espos_fat_storage_ready());
    CHECK(fake.mountCalls == 2 && !fake.format);
    CHECK(espos_fat_storage_start() == ESP_OK && fake.mountCalls == 2);
    fake.unmountResult = -800;
    CHECK(espos_fat_storage_stop() == -800 && !espos_fat_storage_ready());
    CHECK(espos_fat_storage_stop() == ESP_OK);

    // Partial failed mount may still own the SPI bus if releasing it failed.
    fake = {}; fakeLogs = {};
    fake.mountResult = -600; fake.freeResult = -700;
    CHECK(espos_fat_storage_start() == -600 && !espos_fat_storage_ready());
    CHECK(espos_fat_storage_stop() == -700 && fake.freeCalls == 2);
    fake.freeResult = ESP_OK;
    CHECK(espos_fat_storage_stop() == ESP_OK && fake.freeCalls == 3);
    CHECK(espos_fat_storage_stop() == ESP_OK && fake.freeCalls == 3);

    fake = {}; fakeLogs = {};
    fake.initializeResult = ESP_ERR_INVALID_STATE;
    CHECK(espos_fat_storage_start() == ESP_ERR_INVALID_STATE);
    CHECK(espos_fat_storage_stop() == ESP_OK && fake.freeCalls == 0);
    std::puts("Aspect-managed FAT: deferred mount, real readiness, error propagation and retry passed");
}
