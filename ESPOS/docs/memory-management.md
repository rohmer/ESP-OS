# ESP-OS memory management with Grasp

Use **Grasp** for new ESP-OS C++ dynamic-memory ownership. Fixed-capacity,
permanent services can remain static; the built-in cron scheduler uses static
storage and requires no dynamic allocation. SDK objects and third-party
libraries keep their documented ownership/release functions.

The CrowPanel Advance 7 ESP32-S3 hardware framebuffer is Grasp-owned PSRAM with
explicit DMA capability and alignment. The RGB driver borrows it through
ESP-IDF's public caller-framebuffer API; the panel is deleted before Grasp frees
the storage. The SDK retains its internal DMA bounce buffers. The P4 MIPI-DPI
framebuffer uses the [ESP-OS caller-buffer extension](p4-framebuffer.md), with
the same Grasp allocation and delete-before-free contract. See
[LVGL setup](lvgl-setup.md).

The source is [components/grasp](../components/grasp/README.md). The library
is C++20 and builds locally for ESP-IDF and desktop. Its optional integrations
are included explicitly rather than pulled into the core umbrella header.

## Placement and capabilities

| Placement | ESP32 behavior |
| --- | --- |
| `Default` | SDK's default byte-addressable heap policy |
| `Internal` | Internal, byte-addressable RAM only |
| `PreferExternal` | Try byte-addressable PSRAM, then internal RAM |
| `RequireExternal` | Byte-addressable PSRAM only; fail when unavailable |

PSRAM must be enabled and initialized by the board's SDK configuration.
Grasp does not enable hardware, initialize PSRAM, or reserve a separate heap.
Its IDF component retains the SDK's PSRAM support in minimal dependency builds;
SDK configuration still controls whether PSRAM is enabled and initialized.
`Default` is not a promise of internal RAM. Select `Internal` for control
blocks and paths that must work while external caches are disabled.

`Capability::Dma` and `Capability::Executable` add hard constraints. A fallback
may change placement but never removes a capability. Some targets cannot
combine PSRAM with DMA or executable memory. Unsupported requests return
null; test the actual target rather than inferring support from another ESP32.
`supports` reports availability, not a guarantee that a particular-size
allocation will succeed.

```cpp
#include <Grasp.h>

void use_dma_buffer()
{
    void* buffer = grasp::allocate({
        .sizeBytes = 4096,
        .placement = grasp::Placement::Internal,
        .alignment = 64,
        .capabilities = grasp::Capability::Dma,
    });
    if (!buffer) return; // propagate/report insufficient compatible memory
    // Use buffer; wait for the peripheral to finish before releasing it.
    grasp::free(buffer);
}
```

Alignment must be a nonzero power of two. Request the peripheral's actual
alignment. Executable storage is not ordinary byte data on all targets;
follow that target's instruction-memory access rules.

## Fallible allocation and ownership

`allocate`, `calloc`, `reallocate`, `create` and `makeUnique` do not throw.
Invalid requests, overflow and allocation failure return null/empty ownership.
`calloc` zeroes the payload. A zero-size new allocation returns null.
`free(nullptr)` is safe. Pair Grasp allocations with `grasp::free`,
`grasp::destroy` or its RAII owner; do not mix allocator families.

```cpp
grasp::Buffer payload(16384, grasp::Placement::PreferExternal);
if (!payload.data()) return;
if (!payload.resize(32768)) {
    // The old pointer, size and contents remain valid.
}
const auto actual_region = payload.region();
// Moving payload transfers ownership. resize(0) and reset() release it.
```

`reallocate` accepts a pointer from a default-aligned Grasp allocation or
`calloc`. Passing null behaves like allocation; size zero frees and returns
null. A failed nonzero resize preserves the original block. Reallocation
uses the placement supplied on that call and may move the block. It does not
carry DMA/executable or over-alignment requirements: allocate another block
with the full `AllocationRequest`, copy the valid data and free the old block
when those requirements must be retained. `Buffer` is a default-aligned byte
buffer with a stored placement, not a DMA-specific owner.

The ESP backend implements resize with aligned allocation, copy and release
because the SDK's ordinary reallocator does not preserve the promised default
alignment. This temporarily needs both old and new blocks; budget that peak
when resizing large buffers. A failure retains the old allocation.

Typed allocation makes construction explicit:

```cpp
struct SensorState {
    explicit SensorState(unsigned value) noexcept : channel(value) {}
    unsigned channel;
};
auto state = grasp::makeUnique<SensorState>(grasp::Placement::Internal, 3u);
if (!state) return;
// state->channel is 3; the destructor and grasp free run automatically.

auto* samples = grasp::allocateArray<float>(256, grasp::Placement::PreferExternal);
if (!samples) return;
// allocateArray allocates raw storage; it does not construct objects.
grasp::free(samples);
```

`create`/`makeUnique` require nothrow constructors. `destroy` requires a
nothrow destructor. Raw pointers returned by `release()` transfer ownership
to the caller; the caller must eventually use the corresponding Grasp release.

## Containers and allocation failure

```cpp
auto samples = grasp::makeVector<float>(grasp::Placement::PreferExternal);
samples.reserve(512);
samples.push_back(21.5f);
auto title = grasp::makeString(grasp::Placement::Internal);
title = "Temperature";
auto lookup = grasp::makeMap<unsigned, float>(grasp::Placement::Internal);
lookup.emplace(3, 21.5f);
```

`grasp::Allocator<T>` can be passed to other standard containers.
`makeShared<T>(placement, args...)` uses it for the object/control allocation.
Placement governs that allocation, not nested objects: a vector of ordinary
`std::string` still uses each string's ordinary allocator. Choose Grasp-aware
nested types when all payloads must follow a placement policy. Small-string
optimization may store short strings directly inside their owning object.
Allocator placement does not propagate on container assignment or swap.
Follow the standard container contract: do not swap containers with unequal
Grasp allocators (for example, different placements).

STL and PMR allocators must not return null on failure. With exceptions
enabled they throw `std::bad_alloc`; with exceptions disabled they terminate
through `std::abort`. They are unsuitable for graceful OOM recovery on an
exceptions-disabled device. Use checked `Buffer`, `allocateArray` or
`makeUnique` for that path. Reserve known bounds early and avoid allocation in
latency-sensitive callbacks.

The optional `grasp/pmr/MemoryResource.h` provides
`grasp::MemoryResource`. Keep a
resource alive longer than every container using it.

## JSON with nlohmann/json

Include `grasp/json/Json.h` for JSON values with Grasp-backed storage. The
component bundles the unchanged nlohmann/json 3.12.0 header and its MIT license,
and exposes its include directory through both native and ESP-IDF CMake builds.
The core `Grasp.h` header does not include JSON.

```cpp
#include <grasp/json/Json.h>

using Json = grasp::json::Document<grasp::Placement::PreferExternal>;
auto document = Json::parse(R"({"device":"ESP-OS","channels":[1,2,3]})", nullptr, false);
if (document.is_discarded()) return; // Syntax error; no JSON exception requested.
document["enabled"] = true;
auto serialized = document.dump();
// serialized is grasp::json::String<grasp::Placement::PreferExternal>.
// Pass serialized.data()/size() or c_str() to the application's transport.
```

`grasp::json::Json` is the default-placement alias. Choose
`Document<Placement::Internal>`, `Document<Placement::PreferExternal>` or
`Document<Placement::RequireExternal>` as appropriate. The corresponding
`String<P>`, `Binary<P>` and `Allocator<T, P>` types share that policy. JSON
objects, arrays, object keys, string values, binary data and `dump()` output
allocate through Grasp, including nested values. Short strings may use inline
storage. The root value itself can live on the stack.

Placement is part of the JSON type because nlohmann/json default-constructs
allocators while creating and destroying its values. A caller-owned runtime
allocator cannot reliably carry document-wide placement. The adapter uses no
global or thread-local placement state and needs no allocator lifetime owner.
Conversions between `Document<P>` policies copy values into the destination
policy, including binary bytes and subtype metadata. The same binary-preserving
conversion works with ordinary `nlohmann::json` values in either direction.
Upstream parser/serializer work areas, exception text and other internal
temporary allocations retain nlohmann's native standard-allocator contracts.
Inputs, ordinary `std::string` conversions and plain `nlohmann::json` values do
not automatically become Grasp-backed types.

Allocation failure follows the STL contract above: `std::bad_alloc` when C++
exceptions are enabled, `std::abort` otherwise. `parse(input, nullptr, false)`
returns a discarded value for invalid syntax; it does not catch an allocator
failure. The default nlohmann parse API can throw for invalid input, or abort
when exceptions are disabled. Use `is_discarded()` or `accept()` for syntax
handling on an exceptions-disabled firmware build.

The old `grasp/arduinojson/Allocator.h` and `grasp::ArduinoJson::Allocator` adapter
have been removed. Replace its allocator-plus-`JsonDocument` pattern with a
`grasp::json::Document<P>` and the nlohmann parse/access/serialization API. There
is no ArduinoJson build dependency or compatibility namespace. Historical
Strata provenance remains unchanged; the bundled JSON source and license hashes
are in [NLOHMANN_UPSTREAM.json](../components/grasp/NLOHMANN_UPSTREAM.json).

### Keyboard definitions and generated UIs

ESP-OS UI serialization uses `lvjson::Json` from
`LVSerial/Serialization/Json.h`. On ESP-IDF this is
`grasp::json::Document<grasp::Placement::PreferExternal>`; `lvjson::String` and
`lvjson::Bytes` use the same placement. This includes keyboard settings,
legacy keyboard migration, widget properties, fonts, variables, embedded trie
records, and documents decoded from Protobuf or XML. Editing, copying and
serializing these documents retain that policy. Use `Json::string_t` when
borrowing a string from a document rather than `std::string`.

Generated Protobuf UI components publicly require `grasp` and C++20. The
desktop editor keeps ordinary nlohmann/json types behind the same aliases;
saved JSON, Protobuf and keyboard definition formats are unchanged. Compiled C
UIs and the keyboard's generated layout tables remain static data in flash and
do not create a JSON document at startup.

Enable and configure PSRAM for the actual board through ESP-IDF's `CONFIG_SPIRAM`
settings to place these bulk allocations there. The UI does not enable PSRAM or
change its pins automatically. Without usable PSRAM, `PreferExternal` falls
back to internal RAM; it does not increase the available internal heap. LVGL,
ESP-IDF and private upstream JSON scratch buffers keep their own allocator
contracts. See [the keyboard JSON allocation contracts](../tests/json_keyboard/README.md)
for allocation and round-trip checks with and without external memory.

## FreeRTOS wrappers

FreeRTOS adapters own heap-allocated storage passed to the kernel's static
creation APIs. This distinguishes them from ESP-OS's permanently static cron
service. All adapters are movable and noncopyable. `create` returns an invalid
object on failure; check the result before using it.

```cpp
#include <grasp/freertos/Queue.h>

struct Reading { unsigned channel; float value; };
auto queue = grasp::FreeRTOS::Queue<Reading>::create({
    .length = 8,
    .storagePlacement = grasp::Placement::Internal,
    .usage = grasp::FreeRTOS::QueueUsage::IsrAccessible,
});
if (!queue) return;
queue.send({3, 21.5f});
Reading reading{};
queue.receive(reading);
```

Queues copy trivially copyable values; they do not transfer pointer ownership.
ISR-accessible queues require internal storage. Their control block is always
internal. Task-only bulk queues can request PSRAM. ISR calls do not allocate;
use the matching `sendFromISR`/`receiveFromISR` methods and the normal SDK ISR
yield convention. The wrapper itself and the value/output buffers supplied by
the ISR must also be accessible under that ISR's IRAM/cache rules. Never destroy
a queue, mutex or semaphore while another task
or ISR might still use it or wait on it. Creation/destruction/allocation are
task-context operations, not ISR operations.

```cpp
#include <grasp/freertos/Mutex.h>
auto mutex = grasp::FreeRTOS::Mutex::create();
if (!mutex) return;
if (mutex.lock()) {
    // protect shared state
    mutex.unlock();
}
```

Task configuration uses **bytes** for stack size on every platform; the
adapter converts to kernel units. TCBs stay internal, stacks default to
internal, and priority/affinity/size/alignment are validated. Task creation
rejects stacks below `configMINIMAL_STACK_SIZE` before entering the kernel
(converted from words on generic FreeRTOS, already bytes on ESP-IDF).
External task stacks require the corresponding ESP-IDF support configuration and must obey
cache-access restrictions. Arithmetic validation cannot determine how much
stack your task's workload needs; size and measure it for the actual workload.

The owner of `grasp::FreeRTOS::Task` must outlive its running task. The task
entry must never return, call `vTaskDelete(nullptr)`, or destroy/reset its own
owner. Arrange cooperative shutdown from a different owner task, then reset
there. The wrapper suspends/deletes the target before releasing caller-owned
stack and TCB storage. Borrowed context pointers must remain valid until that
shutdown completes. Prefer the ESP-OS TaskScheduler when its cooperative job
model is a better match than owning a raw task.

## Diagnostics and integration

`regionOf(pointer)` distinguishes internal/external memory on ESP32.
`memoryStats(Region::Internal/External)` returns optionals for total, free,
minimum free and largest free block sizes. These are snapshots of the SDK
heap, including allocations made outside Grasp, not per-object ownership or
leak tracking. A desktop backend reports Unknown/empty statistics.

Optional advanced diagnostics count allocation attempts, successes, failures,
invalid requests and preferred-external fallbacks, globally and per placement.
They are cumulative traffic counters, not live bytes; reallocation requests
count again. Enable `CONFIG_GRASP_ENABLE_ADVANCED_DIAGNOSTICS` in menuconfig
or the same-named CMake option without the `CONFIG_` prefix on desktop.
Leave them disabled for the smallest normal build.

Counters use atomics for concurrent callers. A snapshot reads individual fields
and is not a transaction across all fields; sums can briefly differ while
allocations are in progress. Reset counters at a quiescent boundary when exact
before/after accounting is required. These APIs do not make buffer contents
safe for concurrent reads/writes without your own synchronization.

ESP-OS links Grasp into both minimal and full projects. Project Creator copies
its source, MIT license, provenance and examples when generating/regenerating
a project, omitting test build workspaces. Components using its API declare
`REQUIRES grasp` or `PRIV_REQUIRES grasp` and inherit C++20 support. Display
panel ownership and aligned LVGL draw buffers use Grasp; CrowPanel's rotation
buffer continues to require PSRAM. Flash-mapped tries stay in flash.

When PSRAM is available, LVGL software-renderer layer pixels also use Grasp
with `RequireExternal`. This lets scaled application screens render without
requesting large pixel blocks from the bounded widget/TLSF pools. Only pixel
allocation/free callbacks change; image/font cache handlers, alignment and cache
maintenance retain LVGL's contracts. Layer ownership lasts through `lv_deinit()`.
These temporary allocations are separate from the **Draw buffers in PSRAM**
setting and from the hardware framebuffer. See [display setup](lvgl-setup.md)
for the memory breakdown and native rendering measurements.

This is an allocation-policy layer over the platform heap. It does not replace
the kernel heap, globally intercept `malloc`/`new`, compact memory, synchronize
access to your buffer contents, or change managed C# allocation. Existing
driver-owned resources keep their driver release functions. The project
[AGENTS.md](../AGENTS.md) records Grasp for future ESP-OS firmware work.
