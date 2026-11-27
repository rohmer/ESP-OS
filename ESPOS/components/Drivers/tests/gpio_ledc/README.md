# GPIO/LEDC contract tests

These native tests compile the real wrapper sources against a small fake
ESP-IDF backend. No board, SDK installation, GUI, project YAML or host serial
port is needed. Use a C++20 toolchain, CMake 3.22+ and optionally Python 3 for
destructor subprocess tests.

```sh
cmake -S ESPOS/components/Drivers/tests/gpio_ledc -B build/gpio-ledc-native -DCMAKE_BUILD_TYPE=Release
cmake --build build/gpio-ledc-native --parallel
ctest --test-dir build/gpio-ledc-native --output-on-failure
```

On Windows, run from a Visual Studio native-tools environment (or use CMake's
Visual Studio generator and add `--config Release`/`-C Release` to build/test).
The directory also works as an aggregate driver-suite `add_subdirectory`.

The suite builds three independent executables: low-speed/14-bit LEDC,
classic ESP32 high-/low-speed/20-bit LEDC, and a target without LEDC. GPIO works
in each. Unsupported LEDC tests link no fake LEDC function implementations,
which catches accidental native calls in the unsupported branch. With Python
available, 44 named CTest cases cover:

- GPIO mode/pull/drive/initial-level mapping and latch-before-output ordering;
  valid pin capability masks, classic input-only restrictions and S3 GPIO46.
- Direction and lifecycle errors, duplicate pin ownership, rollback failures,
  retained reservations and explicit close retries.
- GPIO ISR service reuse, handler context delivery, unregister/remove failure,
  and preservation of the globally installed service.
- Cross-core callback teardown using two host threads: close waits until an
  active callback finishes; a stale trampoline cannot invoke released context.
- LEDC timer-before-channel setup, absolute duty and `hpoint`, inversion,
  stopping/resuming, independent frequency changes and read-error sentinels.
- Duty/precision boundaries including maximum hardware resolution, invalid
  source/speed/index parameters, pin/channel/timer/shared-clock conflicts.
- SDK allocation/configuration failures before and after resource creation,
  channel and timer deconfiguration, stop/pad-reset/pause failures, and retries
  that do not repeat successful teardown stages.
- Mutating operation failures entering recovery, unsupported operation results,
  noncopyable/nonmovable ownership and deliberate fail-fast destruction.

Compile uses `/W4 /WX` on MSVC or `-Wall -Wextra -Wpedantic -Werror` elsewhere.
The fake model checks API contracts and resource behavior, not hardware timing
or SDK register implementations. Build against the real target SDK and test
GPIO/PWM/interrupt waveforms on the actual board separately.
