# PCNT native contract tests

These tests compile the production `PcntDriver.cpp` against a small independent
SDK fake on a desktop. They cover wrapper behavior and resource ownership; they
do not emulate electrical timing, real interrupt load, pin routing or silicon.
There is no firmware download, GUI setup or YAML configuration.

From the outer repository directory, with a C++20 compiler and CMake available:

```sh
cmake -S ESPOS/components/Drivers/tests/pcnt -B build/pcnt -DCMAKE_BUILD_TYPE=Release
cmake --build build/pcnt --config Release
ctest --test-dir build/pcnt -C Release --output-on-failure
```

The same directory is a subproject of `components/Drivers/tests` for the
combined native peripheral suite. Ninja or another native generator can be
selected with the usual CMake `-G` option. MSVC uses `/W4 /WX`; GCC/Clang use
`-Wall -Wextra -Wpedantic -Werror`. The tests do not depend on ESP-IDF being
installed. Python 3 is optional; when found, five destructor failure subprocess
tests are included in addition to the six ordinary contract tests.

The supported fake models a bounded SDK resource pool, real rising/falling
count actions, control-level inversion, high/low limit resets, interrupt-driven
overflow accumulation, watchpoint events and failure injection at each SDK
operation. Tests assert observable count results, stable handles/ownership,
guarded lifecycles, unchanged outputs on failure and complete teardown, rather
than only checking that SDK functions were called.

| Case | Coverage |
| --- | --- |
| `Pcnt_unsupported` | Every operation on a target without PCNT; successful no-op close; unchanged outputs; no SDK function implementation is linked |
| `Pcnt_validation` | Closed-state guards; invalid limits/priorities/group; SDK argument checks; allocation errors; forwarding of non-default clock/limits; independent-owner exhaustion |
| `Pcnt_channels` | Invalid actions/pins; virtual inputs and inversion; channel configuration failure rollback; resource exhaustion; bounded slots, removal/reuse, output-ID preservation |
| `Pcnt_counting` | Only configured rising edges count; start/stop/disable behavior; failed read output preservation; clear/filter errors and overflow-prone huge widths; both quadrature directions; ordered teardown |
| `Pcnt_watches` | Reserved accumulator limit points; duplicate/out-of-range points; hardware/software bounds; ISR callback data; callback/context freeze after enable, reset by close/reopen; positive and negative accumulated overflows after removing the user callback before enable |
| `Pcnt_recovery` | Pre/late enable/start/stop/disable failure; retryable teardown failures; retained resources when rollback fails; accumulated-unit setup rollback; poisoned-state rejection |
| `Pcnt_destructor_*_failure` | An unreleased stop/disable/channel/watch/unit resource cannot silently outlive its owner; unit-delete quarantine forbids a second SDK delete |

Destructor tests start a child process, arm a specific cleanup failure, and
expect process abort. A sentinel proves the child reached the relevant scenario;
ordinary success, a test assertion exit or another error does not count as the
expected result. On Windows the child suppresses interactive CRT crash dialogs.

For real SDK compilation and board use, see the
[driver guide](../../PCNT/README.md) and
[pulse/quadrature example](../../../../examples/pcnt/README.md). External signal
wiring and on-board measurements remain separate hardware validation.
