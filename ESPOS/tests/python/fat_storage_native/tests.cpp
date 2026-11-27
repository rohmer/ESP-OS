#include "espos_fat_storage.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#condition); std::abort(); } } while(false)
namespace storage = espos::fat::configured;
int main() {
    // A bus already owned by another driver is never mounted or freed.
    fake = {}; fake.initializeResult = ESP_ERR_INVALID_STATE;
    CHECK(storage::mount() == ESP_ERR_INVALID_STATE);
    CHECK(fake.initializeCalls == 1 && fake.mountCalls == 0 && fake.freeCalls == 0);
    CHECK(storage::unmount() == ESP_ERR_INVALID_STATE);

    // Failure after our bus initialization cleans it up and preserves cause.
    fake = {}; fake.mountResult = -600;
    CHECK(storage::mount() == -600);
    CHECK(fake.freeCalls == 1 && !storage::volume().mounted());
    CHECK(storage::unmount() == ESP_ERR_INVALID_STATE);

    // Failed cleanup retains just bus ownership; retry cannot mount over it.
    fake = {}; fake.mountResult = -600; fake.freeResult = -700;
    CHECK(storage::mount() == -600);
    CHECK(storage::mount() == ESP_ERR_INVALID_STATE);
    CHECK(fake.initializeCalls == 1 && fake.mountCalls == 1);
    fake.freeResult = ESP_OK;
    CHECK(storage::unmount() == ESP_OK);
    CHECK(fake.freeCalls == 2 && fake.unmountCalls == 0);

    // Normal lifecycle and logical SPI3 -> native SPI3_HOST mapping.
    fake = {};
    CHECK(storage::mount() == ESP_OK && storage::volume().mounted());
    CHECK(!fake.format && fake.host == SPI3_HOST && fake.deviceHost == SPI3_HOST && fake.deviceCs == 7);
    CHECK(fake.unusedPinsDisabled && fake.reservationMask == 0xf0);
    CHECK(storage::mount() == ESP_ERR_INVALID_STATE && fake.initializeCalls == 1);
    CHECK(storage::unmount() == ESP_OK && fake.freeCalls == 1 && fake.unmountCalls == 1);
    CHECK(!storage::volume().mounted());

    // Teardown consumes Volume even when the native SDK reports an error.
    fake = {};
    CHECK(storage::mount(true) == ESP_OK && fake.format);
    fake.unmountResult = -800; fake.freeResult = -700;
    CHECK(storage::unmount() == -800);
    CHECK(!storage::volume().mounted() && fake.freeCalls == 1);
    CHECK(storage::mount() == ESP_ERR_INVALID_STATE);
    fake.freeResult = ESP_OK;
    CHECK(storage::unmount() == ESP_OK && fake.unmountCalls == 1 && fake.freeCalls == 2);

    // Runtime board/PSRAM reservations fail before any peripheral changes.
    fake = {}; fake.reserved = true;
    CHECK(storage::mount() == ESP_ERR_INVALID_ARG);
    CHECK(fake.initializeCalls == 0 && fake.mountCalls == 0 && fake.freeCalls == 0);
    CHECK(storage::unmount() == ESP_ERR_INVALID_STATE);
    std::puts("Generated SDSPI: ownership, fault cleanup, format opt-in, pin mask and runtime reservations passed.");
}
