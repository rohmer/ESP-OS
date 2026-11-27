# Aspect testing suite

The suite checks dependency graphs, lifecycle ordering, controls, deadlines,
rollback, allocation behavior and task ownership. The [validation record](VALIDATION.md)
lists completed runs. Test workspaces are omitted from Project Creator exports;
run these commands from the complete ESP-OS source checkout.

## Run the native suite

On Windows, from the workspace root:

```powershell
./ESPOS/components/aspect/tests/run_native.ps1
```

Install Visual Studio C++ desktop tools, CMake, Ninja and Python. The wrapper
imports the compiler environment into its own process. Optional arguments
include `-VcVersion 14.44`, `-Jobs`, `-Repeat`, `-BuildDirectory`, and explicit
`-CMake`, `-CTest` and `-Python` executable paths.

On Linux/macOS, or an activated native development terminal:

```sh
python ESPOS/components/aspect/tests/run_native.py
```

The runner configures Release C++20 with assertions active, builds the suite,
and runs CTest. Outputs go to `ESPOS/build/aspect-native`, including
`results.xml` (JUnit) and CTest's detailed log. Configure, compile and test
failures propagate as nonzero exit codes. No dependencies are downloaded.

For AddressSanitizer/UndefinedBehaviorSanitizer with GCC/Clang, or repeated runs:

```sh
python ESPOS/components/aspect/tests/run_native.py --build-dir ESPOS/build/aspect-sanitized --sanitizers
python ESPOS/components/aspect/tests/run_native.py --repeat 10
ctest --test-dir ESPOS/build/aspect-native -R "graph|control|fault" --output-on-failure
```

Use separate build directories for different compilers/instrumentation. The
sanitizer option rejects unsupported MSVC builds.

## What is real in the native tests

The native library compiles the production Aspect source and links the real
Grasp allocator, containers, Task and RecursiveMutex adapters. A small FreeRTOS
test port implements the required kernel APIs with joinable host threads,
notifications, condition variables and mutexes. Every created task must be
joined, every model mutex released, and no notification may use a retired
handle. The model contains no detached worker threads or fake Grasp header.

The native port is explicitly enabled through
`ASPECT_TEST_PORT_INCLUDE_DIR`; it is not a replacement desktop production
scheduler. It uses a caught internal exception to retire its suspended host
thread. Real firmware uses actual FreeRTOS task deletion and has no such test
mechanism. The native model does not reproduce CPU pinning, interrupt priorities
or scheduler preemption.

The fault variants link the real Grasp ESP backend to Grasp's recorded test
heap and the same joined task port. They inject allocation failures without
exhausting the host. A separate exceptions-disabled Aspect build verifies
fail-fast container allocation through child-process death tests. The production
sources and allocator policy remain unchanged by those test variants.

## Coverage matrix

| Test | Checked behavior |
| --- | --- |
| `aspect_upstream` | Adapted upstream ordering, rollback, optional steps, groups, pause snapshots, callback `end()` rejection, restart and memory-policy contracts |
| `aspect_graph` | 48 seeded branched DAGs with shuffled registration, two full boots each, every dependency's init/start ordering, exact reverse stop/deinit order, immutable graph reuse and no new Grasp allocation attempts during execution |
| Graph invalid cases | Self-cycles and cycles of lengths 2, 32 and 256; missing dependencies; repair before the first successful start |
| `aspect_limits` | Zero/maximum/over-limit node and dependency capacities, stack bounds/alignment, all supported/invalid priority values, duplicate names/edges, empty callbacks, closed registration, all 256 enum-to-string values, maximum 256-node graph and failed-create retry |
| `aspect_lifecycle` | Required/optional init and start deadlines, cleanup of callbacks that succeeded after the deadline, reverse rollback, failed dependencies, group timeouts/skipped children and readiness gating |
| `aspect_control` | Nested controls from callbacks, worker `end()` returning Busy, bounded end timeout/retry, one shutdown joiner, observer replacement with retained callback lifetime, explicit unlimited group timeout, and 40 races involving four control threads |
| `aspect_self_destruct` | Worker-thread destruction must abort at the expected call site instead of freeing its own stack or leaking ownership |
| `aspect_fault` | All eight initial backing-allocation failure positions, checked pimpl/mutex failure, throwing container OOM, registration retry and preserving an existing observer after replacement allocation fails |
| `aspect_noexcept_oom_*` | Exceptions-disabled init/registration container failure must abort; expected marker and abort exit status distinguish it from an arbitrary crash |
| `aspect_namespace` | Namespace-only public API and `aspect/Aspect.h` include with global aliases disabled |
| `aspect_package_contract` | Original MIT license/hash, pinned upstream revision, production naming and local documentation links |

Normal lifecycle allocation checks compare Grasp's instrumented attempt counts
after registration and before shutdown. They measure Aspect-owned Grasp storage;
they do not claim control over arbitrary user callbacks, `std::function` capture
allocation, observer replacement or OS/runtime internals. Fault tests require
empty live-allocation maps after owner destruction.

Timeout tests use monotonic clocks and cooperative callbacks with scheduling
margin. They verify deadlines after a callback returns; no test assumes the
library can forcibly interrupt arbitrary user code. A timed-out `end()` leaves
the instance alive so the caller can release its callback and retry shutdown.

## Real ESP-IDF tests

The [firmware suite](firmware/README.md) runs the actual SDK scheduler, Grasp
allocator/FreeRTOS adapters and ESP timer:

```powershell
python ESPOS/components/aspect/tests/run_firmware.py
python ESPOS/components/aspect/tests/run_firmware.py --target esp32p4 --build-only
```

Its S3 QEMU test checks ordering, rollback, pause/resume, readiness gates,
timeouts, callback control requests, allocation-free execution, 20 complete
ownership cycles and heap integrity. The 100 Hz kernel tick exercises waits
shorter than one tick. The runner is bounded and stops only the emulator it
created. P4 build results are distinct from executed S3 results.

No finite suite proves every scheduling interleaving or user callback. Host
stress and QEMU execution do not establish physical-board timing, peripheral
behavior, PSRAM electrical characteristics or worst-case execution latency.
