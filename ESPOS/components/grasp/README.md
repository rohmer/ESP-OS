# grasp

**grasp** is ESP-OS's C++20 memory-management library. Choose internal RAM,
PSRAM with fallback, or PSRAM without fallback; own the result with a buffer,
unique pointer, STL allocator, or an optional FreeRTOS wrapper.

```cpp
#include <Grasp.h>

grasp::Buffer text(8192, grasp::Placement::PreferExternal);
if (!text.data()) {
    // Handle insufficient memory; no exception is thrown by Buffer.
    return;
}
auto* bytes = text.data<unsigned char>();
bytes[0] = 'A';
// text frees its storage when it leaves scope.
```

The [memory guide](../../docs/memory-management.md) documents allocation
contracts, failures, alignment, diagnostics, containers, FreeRTOS lifetimes and
migration. [Runnable examples](../../examples/grasp/README.md) cover native
desktop and ESP-IDF applications.

| Header | Purpose |
| --- | --- |
| `Grasp.h` or `grasp/grasp.h` | Core API, buffers, typed ownership and STL helpers |
| `grasp/Allocation.h` | Fallible allocate, calloc, reallocate and free |
| `grasp/Buffer.h` | Movable byte-buffer owner with fallible resize |
| `grasp/Typed.h` | Raw arrays, nothrow object construction, unique ownership |
| `grasp/STL.h` | Vector, String, maps and shared ownership using grasp |
| `grasp/Diagnostics.h` | Placement support, memory region, heap statistics and counters |
| `grasp/pmr/MemoryResource.h` | Optional standard polymorphic memory resource |
| `grasp/freertos/Task.h` | Optional owned task, internal TCB and configurable stack |
| `grasp/freertos/Queue.h` | Optional typed byte-copy queue; explicit ISR usage |
| `grasp/freertos/Mutex.h` | Optional mutex and recursive mutex |
| `grasp/freertos/BinarySemaphore.h` | Optional binary semaphore |
| `grasp/freertos/CountingSemaphore.h` | Optional counting semaphore |
| `grasp/json/Json.h` | Optional nlohmann/json types with Grasp allocation and placement |

## Build

Project Creator includes grasp when selected (enabled by default). An ESP-IDF component that
uses it declares `REQUIRES grasp`, or `PRIV_REQUIRES grasp` if its public
headers do not expose grasp. C++20 is propagated to C++ consumers. No Wi-Fi,
LVGL or Arduino package is required by the core. The optional JSON adapter uses
the locally bundled nlohmann/json 3.12.0 header and MIT license; no download or
additional SDK component is needed. JSON is not included by `Grasp.h`.

For a desktop CMake application:

```cmake
add_subdirectory(path/to/ESPOS/components/grasp grasp-build)
target_link_libraries(my_app PRIVATE grasp::grasp)
```

Windows/MSVC and generic C++ hosts use a native heap backend. They cannot
emulate PSRAM or DMA/executable capabilities: `RequireExternal` and nonempty
capability requests fail, `PreferExternal` falls back, `regionOf` is Unknown
and unavailable heap statistics are empty optionals.

Advanced allocation-attempt counters are off by default. Enable
`CONFIG_GRASP_ENABLE_ADVANCED_DIAGNOSTICS` in ESP-IDF menuconfig, or the
matching CMake option `GRASP_ENABLE_ADVANCED_DIAGNOSTICS` on desktop. Keep this
definition consistent across the library and all consumers.

## JSON

```cpp
#include <grasp/json/Json.h>

using Json = grasp::json::Document<grasp::Placement::PreferExternal>;
auto document = Json::parse(R"({"name":"ESP-OS","samples":[1,2,3]})", nullptr, false);
if (document.is_discarded()) return; // Invalid JSON syntax.
document["ready"] = true;
auto encoded = document.dump(); // Grasp-allocated string, using the same placement.
// Send encoded.data(), encoded.size() through the application's transport.
```

`grasp::json::Json` uses default placement. `Document<P>`, `String<P>` and
`Binary<P>` select a placement at compile time; `Allocator<T, P>` is available
for compatible container use. Objects, arrays, keys, string values, binary data
and serialized strings use Grasp. Upstream internal temporary allocations keep
nlohmann's standard allocation behavior. No global allocation override or
caller-owned allocator object is required.

Allocation failure throws `std::bad_alloc` with exceptions enabled and aborts
with exceptions disabled, as other Grasp STL allocators do. Returning discarded
on invalid syntax does not make allocation failure recoverable. See the
[memory guide](../../docs/memory-management.md) for details and migration from
the removed ArduinoJson adapter. Vendor attribution and hashes are recorded in
[NLOHMANN_UPSTREAM.json](NLOHMANN_UPSTREAM.json).

## Testing

In the ESP-OS source checkout, `components/grasp/tests/README.md` describes the
native contract, failure, stress and ESP32 firmware suites, including a
one-command native runner. Application exports omit the test workspace.

## Source and license

This is a renamed and adapted derivative of
[ZekStack/strata](https://github.com/ZekStack/strata), version 0.1.4, revision
`c42e5b11a5e71ca3c1c15b129744a330aeaaedf1`. The public API uses the `grasp`
namespace, `GRASP_` configuration names and the `grasp/` include directory.
There is no old-name compatibility namespace.

The original [MIT license](LICENSE.md) and ZekStack copyright are preserved.
[UPSTREAM.json](UPSTREAM.json) records the exact baseline and original source
hashes. Local changes include ESP-IDF/CMake integration, Windows support,
allocator-failure corrections, task validation and alignment fixes, tests and
ESP-OS examples. Source is included locally; builds do not fetch this library.
