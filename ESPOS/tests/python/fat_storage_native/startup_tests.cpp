#include "espos_fat_storage.h"
#include "esp_log.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#condition); std::abort(); } } while(false)
namespace storage = espos::fat::configured;
extern "C" void __wrap_app_main(void);
extern "C" void espos_fat_storage_startup() noexcept;
namespace {
int applications = 0;
bool expectedMounted = false;
}
extern "C" void __real_app_main(void) {
    ++applications;
    CHECK(storage::volume().mounted() == expectedMounted);
    // A result was logged before entering application code.
    CHECK(fakeLogs.successes + fakeLogs.errors > 0);
}

int main() {
    // Startup mounts without formatting before invoking the application.
    fake = {}; fakeLogs = {}; applications = 0; expectedMounted = true;
    __wrap_app_main();
    CHECK(applications == 1 && fake.mountCalls == 1 && !fake.format);
    CHECK(fakeLogs.successes == 1 && fakeLogs.errors == 0);
    CHECK(std::strstr(fakeLogs.last, storage::mountPath) != nullptr);
    espos_fat_storage_startup();
    CHECK(fake.mountCalls == 1 && fakeLogs.successes == 1);
    CHECK(storage::unmount() == ESP_OK);

    // A missing/bad medium is reported, never formatted, and does not prevent
    // the application from starting or explicitly retrying after recovery.
    fake = {}; fakeLogs = {}; applications = 0; expectedMounted = false;
    fake.mountResult = -600;
    __wrap_app_main();
    CHECK(applications == 1 && fake.mountCalls == 1 && !fake.format);
    CHECK(fake.freeCalls == 1 && fakeLogs.errors == 1 && fakeLogs.successes == 0);
    CHECK(std::strstr(fakeLogs.last, "formatting disabled") != nullptr);
    CHECK(std::strstr(fakeLogs.last, "FAKE_ESP_ERROR") != nullptr);
    fake.mountResult = ESP_OK;
    CHECK(storage::mount() == ESP_OK && !fake.format);
    CHECK(storage::unmount() == ESP_OK);

    // The startup hook leaves an already-owned early mount intact.
    fake = {}; fakeLogs = {};
    CHECK(storage::mount() == ESP_OK);
    espos_fat_storage_startup();
    CHECK(fake.mountCalls == 1 && fakeLogs.successes == 0 && fakeLogs.errors == 0);
    CHECK(storage::unmount() == ESP_OK);

    // Bus initialization failure also continues to application code.
    fake = {}; fakeLogs = {}; applications = 0; expectedMounted = false;
    fake.initializeResult = ESP_ERR_INVALID_STATE;
    __wrap_app_main();
    CHECK(applications == 1 && fake.mountCalls == 0 && fake.freeCalls == 0 && fakeLogs.errors == 1);
    std::puts("Generated FAT startup: pre-application mount, no formatting, error continuation and retry passed.");
}
