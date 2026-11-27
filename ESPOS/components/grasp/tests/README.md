# Grasp testing suite

The suite exercises public contracts, malformed inputs, allocation failures,
ownership, concurrent use, fake ESP capability heaps and real ESP-IDF firmware.
It runs offline once the compiler/ESP-IDF/QEMU tools are installed. Tests use
bounded, reproducible workloads rather than an uncontrolled system-OOM test.
The [original validation record](VALIDATION.md) and
[nlohmann/json validation](JSON_VALIDATION.md) list completed runs and their scope.

## Run the native suite

Windows, from the workspace root:

```powershell
./ESPOS/components/grasp/tests/run_native.ps1
```

Install the Visual Studio C++ desktop workload, CMake, Ninja and Python first.
The wrapper imports an x64 compiler environment into its own process. Use
`-VcVersion 14.44` to select that installed toolset, or run in an existing
developer terminal. `-CMake`, `-CTest`, `-Python` and `-BuildDirectory` accept
explicit executable/build paths. No global environment is changed.

Linux/macOS or an already activated Windows development terminal:

```sh
python ESPOS/components/grasp/tests/run_native.py
```

The runner configures a Release C++20 build, builds all contract executables
and runs CTest with failure output. Assertions remain enabled in Release.
Outputs go to `ESPOS/build/grasp-native`; the source tree stays clean.
The runner writes a machine-readable JUnit report to `results.xml` there.
Nonzero configure/build/test exit codes propagate to the caller.

For a GCC/Clang build with address and undefined-behavior sanitizers:

```sh
python ESPOS/components/grasp/tests/run_native.py --build-dir ESPOS/build/grasp-sanitized --sanitizers
```

Sanitizers require a compiler/runtime that supports them; this option rejects
unsupported MSVC builds rather than pretending to run instrumentation. Use a
separate build directory when changing compiler or generator.

Repeat every test ten times:

```sh
python ESPOS/components/grasp/tests/run_native.py --repeat 10
```

To rerun only a particular area after building:

```sh
ctest --test-dir ESPOS/build/grasp-native -R "freertos|allocation_adversarial" --output-on-failure
ctest --test-dir ESPOS/build/grasp-native -R stress_thread --repeat until-fail:20 --output-on-failure
```

## Coverage

| Area | Checked behavior |
| --- | --- |
| Placement and capabilities | Valid/invalid enums and combinations; all 256 placement values crossed with all 256 capability values; strict PSRAM/DMA/executable constraints |
| Raw allocation | Zero sizes, multiplication/size overflow, alignment boundaries, aligned blocks, calloc zeroing and allocation/release pairing |
| Resize | Growth/shrink, byte-for-byte prefix preservation, default alignment, placement migration, null/zero handling and old-block preservation when allocation fails |
| ESP fallbacks | Internal/external availability, external-first order, strict-capability retention and no-executable-heap targets |
| Failure injection | Fail individual backing allocations and kernel-create calls; verify cleanup and empty live-allocation maps |
| Buffer | Empty state, resize, move construction/assignment, release, reset and repeated lifecycle cleanup |
| Typed ownership | Typed alignment, raw arrays, nothrow construction/destruction, unique ownership and unsupported type constraints |
| STL | Allocator propagation/equality, rebinding, vector/string/map/shared ownership and allocation failure |
| No exceptions | Fallible core behavior plus child-process death tests for STL/PMR unavailable storage and count overflow |
| PMR | Resource identity, placement, alignment, allocation failure and zero-byte requests |
| nlohmann/json | Real vendored parser/serializer, nested DOM/key/string/binary placement, UTF-8, std::string key lookup, copies/moves, cross-policy/native binary conversions and subtypes, failure-point cleanup, PSRAM fallback and no-exceptions syntax/OOM behavior |
| Diagnostics | Unsupported statistics, per-region heap snapshots, per-placement counters, disabled/enabled builds and concurrent accounting |
| Concurrency | Eight threads, fixed seeds, 20,000 buffer lifecycle steps, alignment up to 4096 and 60,000 exactly accounted allocation attempts |
| FreeRTOS tasks | Stack byte/depth conversion, alignment, internal TCBs, invalid configuration, pinned/unpinned affinity, external-stack settings, moves, retirement and self-reset rejection |
| FreeRTOS queues | Bounds, trivially-copyable type constraints, task/ISR placement, byte-copy send/receive, moves and staged cleanup failures |
| Synchronization | Mutex/recursive mutex, binary/counting semaphore behavior, bounds, moves and allocation/kernel-create failure cleanup |
| Lifecycle stress | 1,000 repeated adapter lifecycle/move cycles on generic and fake ESP backends |
| Package | Grasp-only production naming, pinned upstream/license hashes, preserved MIT attribution and working local documentation links |
| Export integration | Project Creator's separate tests retain Grasp API/license in minimal exports and omit test workspaces |

The fake ESP heaps record placement, capabilities, live allocations, sizes and
failure points. These tests check policy without requiring enough physical RAM
to trigger OOM. FreeRTOS fakes control kernel-create failure and task retirement;
they are not a replacement for executing actual kernel tasks.

## ESP32 firmware and QEMU

The [firmware suite](firmware/README.md) uses the real ESP-IDF allocator and
FreeRTOS APIs. Build/run instructions and PSRAM/no-PSRAM configurations are
documented there. It checks internal/external placement, capabilities,
alignment, resize content, ownership, actual task/queue/synchronization objects,
diagnostics, repeated allocation cleanup and heap integrity. The firmware emits
`GRASP_FIRMWARE_DONE` only after its checks finish.

For other processors, compile this same firmware with the matching ESP-IDF
target and board configuration. A successful P4 compile checks SDK/header
compatibility; it is not evidence of physical-board execution.

The native example is also a consumer build test:

```sh
cmake -S ESPOS/examples/grasp/native -B ESPOS/build/grasp-example
cmake --build ESPOS/build/grasp-example --config Release
ctest --test-dir ESPOS/build/grasp-example -C Release --output-on-failure
```

## Interpreting results

No finite suite proves every workload or hardware interaction. QEMU validates
real firmware execution and allocator/kernel contracts, while physical DMA,
cache-disabled access, radio activity, board PSRAM timing and peripheral
concurrency require a board-specific integration test. The JSON tests use the
actual pinned nlohmann/json header, not a parser fake. Its DOM and output
allocations are checked through Grasp; upstream parser scratch buffers keep
the vendor's standard allocation contract. Strict placement and allocation
failures are tested with controlled capability heaps, not physical PSRAM.

Concurrent diagnostic snapshots read atomic fields independently. The stress
test checks exact counter totals after joining writers and does not incorrectly
require transactional sums during active allocation. It deliberately avoids
resetting counters during exact accounting. Failing death tests must identify
the expected call site; an arbitrary crash is not treated as a successful test.
