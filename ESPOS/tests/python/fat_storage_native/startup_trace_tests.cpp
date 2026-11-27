#include "espos_fat_storage.h"
#include "esp_log.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#condition); std::abort(); } } while(false)
namespace storage = espos::fat::configured;
extern "C" void espos_fat_storage_startup() noexcept __attribute__((weak));
namespace { int applications = 0, traceStarts = 0; }
extern "C" void __real_app_main(void) {
    CHECK(storage::volume().mounted() && traceStarts == 1);
    ++applications;
}
// Mirrors the existing strong trace wrapper. ELF strong/weak resolution must
// choose this wrapper while retaining the generated filesystem startup hook.
extern "C" void __wrap_app_main(void) {
    if (espos_fat_storage_startup) espos_fat_storage_startup();
    CHECK(storage::volume().mounted());
    ++traceStarts;
    __real_app_main();
}
int main() {
    fake = {}; fakeLogs = {};
    __wrap_app_main();
    CHECK(applications == 1 && traceStarts == 1 && fake.mountCalls == 1 && !fake.format);
    CHECK(storage::unmount() == ESP_OK);
    std::puts("Generated FAT startup: strong trace wrapper overrides fallback and mounts before tracing/application.");
}
