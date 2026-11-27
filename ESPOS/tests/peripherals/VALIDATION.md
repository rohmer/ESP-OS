# Native peripheral validation

Observed on Windows on 2026-11-26 using ESP-IDF 6.1.0, Espressif GCC 15.2.0,
MSVC 14.44 and the bundled ESP32-S3 QEMU. The installed SDK was reused from
`.platformio/packages/framework-espidf`.

## Results

| Check | Result |
| --- | --- |
| Native ADC/DAC contracts | 17/17 pass, including calibration, cleanup, unsupported targets and wide ADC bit widths |
| Native GPTimer contracts | 5/5 pass, including lifecycle and destructor failure children |
| Native TWAI contracts | 7/7 pass, including asynchronous TX storage and teardown |
| Native GPIO/LEDC contracts | 44/44 pass across low-speed, classic high-speed and unsupported LEDC builds |
| Native RMT contracts | 15/15 pass, including DMA/static-allocation capability branches and deletion quarantine |
| Native PCNT contracts | 11/11 pass, including quadrature, accumulation, callback freezing and filter bounds |
| Combined native suite | **99/99 pass**, with warnings treated as errors |
| Actual Drivers SDK compile/link | **ESP32, ESP32-S3, ESP32-P4 and ESP32-C2 pass** |
| Digital example source compilations | **12/12 pass**: GPIO/LEDC, RMT and PCNT across all four targets |
| Project Creator regression | **2/2 pass**: native driver export/regeneration and project builds |
| ESP32-S3 QEMU smoke | **30 checks pass**, including actual GPTimer interrupt, digital validation and heap integrity |

The four SDK builds compile the real `Drivers` component, public dependencies and
aggregate `Peripherals.h`. They cover ESP32's native DAC, absent DAC on S3/P4,
and absent TWAI/RMT/PCNT on C2. All images pass the standard 1 MiB application
partition size check. No user application project or its pin settings was changed.

## Digital driver coverage and review

GPIO tests verify input/output masks, initial output ordering, interrupt-service
ownership, concurrent callback draining and cleanup failures. LEDC tests exercise
pin/timer/channel/clock conflicts, duty limits, inversion, stop/resume, frequency
and staged cleanup. RMT tests retain asynchronous input storage across timeouts,
protect unread RX captures, validate malformed callbacks, cancel safely and
quarantine failed native deletion, including nested `ESP_ERR_INVALID_STATE`.
PCNT tests cover edge/level actions, quadrature, limit watchpoints, accumulation,
rollback, callback registration and large filter widths.

Independent reviews checked ISR/context lifetime, partial SDK state changes,
source-clock ownership and asynchronous buffers. Review fixes freeze PCNT
callback registration before the first enable attempt (close/reopen is required
to change it afterward), reject filter values that could overflow SDK arithmetic,
and prevent retries of opaque partially released RMT/PCNT handles. Fatal native
teardown errors remain explicit; see individual driver guides for their policies.

The native fakes model API/state failures; they do not model physical circuitry.
Project Creator tests verify fresh source/example exports, owned upgrades,
pristine legacy CMake upgrades in LF/CRLF, backups, custom-code rejection and
application preservation. Host test fakes are excluded from application exports.
The normal Project Creator executable was rebuilt. There are no digital-driver
GUI controls, YAML configuration or automatic boot instances.

## Runtime and example limits

The QEMU image uses the test-only `PERIPHERALS_QEMU_TIMER_ONLY` setting to avoid
linking ADC startup calibration that waits for unimplemented analog hardware.
The final run logs `PERIPHERAL_GPTIMER_OK irq=1`,
`PERIPHERAL_DIGITAL_VALIDATION_OK`, and `PERIPHERAL_DONE checks=30`. SDK heap
integrity passes, with 380,776 bytes of free internal heap afterward. The runner
stops its own QEMU child. These are emulator observations, not physical-board
RAM or latency benchmarks.

The new digital smoke checks validate bad configuration before hardware access.
GPIO electrical levels/interrupts, LEDC waveforms, RMT timing/DMA loopback, PCNT
pulse counting, analog accuracy and CAN bus behavior require a suitably wired
board. The standalone examples document pin selection and wiring. Their actual
translation units were compiled using cached SDK flags for all four targets;
this is not a claim that each standalone example was configured, linked or run.

## Retained evidence

Paths below are relative to the workspace root:

- `build/digital-validation.json` (counts, target binary hashes and driver hashes)
- `build/peripherals-native/results.xml` and `build/digital-native.log`
- `build/digital-sdk-esp32.log`, `build/digital-sdk-esp32s3.log`,
  `build/digital-sdk-esp32p4.log`, `build/digital-sdk-esp32c2.log`
- `build/peripherals-sdk-esp32s3/qemu.log` and `build/digital-qemu.log`
- `build/digital-examples-compile/results.json` and `build/digital-examples.log`
- `build/digital-creator-tests.log`
- `ESPOS/build/project-creator/digital-results.xml`

[README.md](README.md) describes reproduction and test scope. The code-only
[driver index](../../docs/peripheral-drivers.md) links all APIs and examples.
