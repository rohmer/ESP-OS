# Aspect

Aspect is a C++20 application-lifecycle library for ESP-OS/ESP-IDF. It runs
initialization, startup, readiness checks and reverse shutdown in its own
FreeRTOS task, with dependencies, optional modules, progress notifications,
pause/resume and rollback. Grasp owns graph and task storage.

```cpp
#include <Aspect.h>

// Keep the owner alive until end() has retired its worker.
static Aspect lifecycle;
if (!lifecycle.init()) return;
auto storage = lifecycle.add("storage", initialize_storage, deinitialize_storage);
auto network = lifecycle.add("network", initialize_network, deinitialize_network)
    .depends("storage").start(start_network, stop_network);
if (!storage || !network) return;
lifecycle.onReady([] { application_ready(); });
auto requested = lifecycle.start(); // Requests work; does not wait for readiness.
if (!requested) return;
```

The functions above are application callbacks. The
[runnable ESP-IDF example](../../examples/aspect/README.md) supplies complete
implementations and demonstrates pause, startup, stop, restart and `end()`.
The [Aspect guide](../../docs/aspect.md) explains dependency semantics, all
configuration/control APIs, timeouts, ownership, errors and memory policy.

## Build

Add the local component dependency:

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "."
                       PRIV_REQUIRES aspect)
```

Include `Aspect.h` or `aspect/Aspect.h`. Types live in namespace `aspect`;
global aliases such as `Aspect`, `AspectConfig` and `AspectResult` are available
unless `ASPECT_DISABLE_GLOBAL_ALIASES` is defined. C++20 and the local Grasp
dependency propagate to consumers. Arduino is not required.

Aspect creates its worker only when the application calls `init()` and begins
lifecycle work only after `start()`. It is an optional library and does not
replace ESP-OS boot or cron scheduling. Project Creator includes its source,
license, provenance and example in generated projects. Native builds are for
the explicitly supplied test FreeRTOS port; this is a firmware library.

## Contracts

- Initialization is one wave; readiness/start is the next. Step dependencies
  order initialization. Group dependencies gate start/readiness, not init.
- Callbacks are cooperative and must return. Timeouts cannot interrupt a
  running callback; they are checked after return. Group waits remain
  interruptible between condition polls.
- Registration closes after the first accepted `start()`. A stopped graph can
  be started again; `end()` permanently retires that instance.
- Keep callbacks and captured resources alive through shutdown. Lifecycle and
  observer callbacks must not throw. Destroying an owner from its own callback
  is rejected by aborting; call `end()` from another task.
- Graph storage is pre-reserved. Grasp STL/string/shared-callback allocations
  can throw with exceptions enabled or abort without exceptions. Result-based
  memory errors cover checked controller/mutex/task creation, not all STL OOM.
- User `std::function` capture storage follows the callable/standard-library
  allocator contract; small captures avoid additional dynamic storage.

In the source checkout, `components/aspect/tests/README.md` documents the native
state-machine, graph, failure, concurrency and actual ESP32 firmware suites.
Application exports omit test workspaces.

## Provenance

Aspect is a renamed and adapted derivative of
[ZekStack/phase](https://github.com/ZekStack/phase), version **0.3.0**, revision
`d6530d6038daad6ed7590382ae68fa7f75ae330b`. Its
[original MIT license and copyright](LICENSE.md) are preserved.
[UPSTREAM.json](UPSTREAM.json) records the pinned baseline and source hashes.

Local changes include ESP-IDF integration without Arduino, Grasp-compatible
task affinity/stack handling, monotonic timing, bounded graph validation,
shutdown/notification synchronization, late-success cleanup, empty-callback
validation, examples and expanded tests.
