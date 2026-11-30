# Grasp examples

These examples demonstrate checked buffer/object ownership and placement-aware
containers. Read the [memory guide](../../docs/memory-management.md) for failure
and lifetime contracts. The source is compiled as C++20.

## Desktop

From the ESPOS firmware directory:

```sh
cmake -S examples/grasp/native -B build/grasp-example
cmake --build build/grasp-example --config Release
ctest --test-dir build/grasp-example -C Release --output-on-failure
```

Run `build/grasp-example/grasp_example` on single-configuration generators, or
`build/grasp-example/Release/grasp_example.exe` with Visual Studio. The program
checks a fallible buffer resize, typed unique owner, STL container placement,
optional PMR resource, real JSON parse/serialize round trip and capability
failure on a non-ESP host. It prints
`GRASP_EXAMPLE_OK` and returns zero on success. PSRAM requests use fallback on
desktop; this does not simulate physical PSRAM.

## JSON

The optional adapter uses the pinned nlohmann/json header shipped with Grasp;
no ArduinoJson installation or network download is needed. Include it directly:

```cpp
#include <grasp/json/Json.h>

using Json = grasp::json::Document<grasp::Placement::PreferExternal>;
auto settings = Json::parse(R"({"name":"keyboard","enabled":true})", nullptr, false);
if (settings.is_discarded()) return; // Invalid JSON syntax.
settings["count"] = 3;
auto serialized = settings.dump(); // Grasp-allocated string of the same policy.
```

Use `Internal` or `RequireExternal` to select a strict policy. The policy is
part of the type, including nested strings, keys, arrays and binary storage.
`parse(..., nullptr, false)` handles syntax errors; it does not make allocation
failure recoverable in an exceptions-disabled build. See the memory guide for
the allocator failure contract and the upstream parser scratch-buffer boundary.
The runnable desktop example checks this API using only the public
`grasp::grasp` CMake dependency.

## ESP-IDF

Activate an ESP-IDF 6.1 development terminal, then:

```sh
cd examples/grasp/firmware
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

Choose another supported target with `set-target`, and enable matching PSRAM
hardware settings in menuconfig when applicable. The example works without
PSRAM because its bulk buffer permits internal fallback. It demonstrates an
internal ISR-capable queue, an owned mutex, explicit 64-byte aligned DMA memory,
a uniquely owned object and a heap-statistics snapshot. All are released before
`app_main` returns. Look for `GRASP_FIRMWARE_EXAMPLE_OK`.

To use these APIs inside an existing ESP-OS application instead, include the
headers and add `grasp` to that component's `REQUIRES`/`PRIV_REQUIRES` list.
Both ESP-OS profiles already include the library in the build.

For raw tasks, keep an owner outside the target task:

```cpp
#include <grasp/freertos/Task.h>

// Function never returns; context points to owner-managed state.
void worker(void* context) {
    for (;;) {
        // Process bounded work, observe a cooperative shutdown request.
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// A long-lived owner task creates and retains this object:
auto task = grasp::FreeRTOS::Task::create(worker, nullptr, {
    .name = "grasp_worker",
    .stackBytes = 4096,
    .stackPlacement = grasp::Placement::Internal,
    .priority = 2,
    .affinity = grasp::FreeRTOS::NoAffinity,
});
if (!task) { /* handle failure */ }
// During shutdown, coordinate shared-resource cleanup first, then task.reset()
// from the owner task. Never reset/destroy this owner from worker itself.
```

Tasks require static-allocation support, task deletion/suspension and stack
high-water-mark APIs. The default ESP-OS kernel supports these. Task owners are
intentionally not created as temporary local variables in the firmware demo.
