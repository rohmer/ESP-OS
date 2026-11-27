# CoAP validation record

Recorded on **2026-11-26**. These are observed results, not a claim of protocol
certification or physical-board performance. See [commands](README.md) and
[API limits](../../../docs/coap.md).

| Environment | Observed result | Evidence beneath `ESPOS/build` |
| --- | --- | --- |
| Windows x64, MSVC 14.44, Release, production exceptions disabled | **8/8 CTests passed**, including independent peer/oracle | `coap-native-runner-final.log`, `coap-native/results.xml` |
| Ubuntu/WSL, GCC 15.2, ASan + UBSan, warnings as errors | **8/8 CTests passed**, no sanitizer findings | `coap-linux-asan/runner-final.log`, `coap-linux-asan/results.xml` |
| Independent aiocoap 0.4.17 | **16 duplex UDP checks** and **26 exact wire vectors**, also compared with an independent Python `struct` encoder | Native/Linux `Testing/Temporary/LastTest.log` |
| Actual ESP-IDF 6.1, ESP32-S3 QEMU | **1,119 firmware checks passed**, 20 ownership cycles, owned emulator stopped | `coap-firmware-s3-runner.log`, `coap-qa-esp32s3/qemu.log` |
| ESP-IDF 6.1, ESP32-P4 | Full build/link passed, including all five production units | `coap-firmware-p4-runner.log` |
| Source-root firmware selection | **3/3 configurations**: CoAP-off/Grasp-off, CoAP-on/Grasp-requested-off, Full + Wi-Fi + CoAP | `coap-selection-qa/results.json` |
| Python firmware configuration | **33/33 tests passed** | `coap-creator-python.log` |
| Normal Project Creator | **12/12 CTests passed**, including 96 settings combinations; repeated settings save test passed five times | `project-creator/coap-creator-results.xml`, `project-creator/coap-settings-results.xml` |
| Actual headless LVGL UI | Checkbox dependency interactions and selected-project generation/regeneration passed; selected CoAP includes Grasp | Workspace `build/coap-creator-qa`, screenshot `coap-creator-qa/libraries-final.bmp` |
| Canonical ESP-IDF client example | Full configured network image linked: **813088 bytes**, 22% free in the default app partition | `coap-example-s3/build-client.log`, `client-symbols.txt` there |
| Canonical ESP-IDF server example | Full network image linked: **798592 bytes**, 24% free | `coap-example-s3/build-server.log`, `server-symbols.txt` there |

Native suite counts include **20,616 codec checks**, **100,000 fixed-seed random
datagrams**, **12,032 structured mutations**, **158 session checks**, **70 UDP
checks**, and **2,910 allocation/lifetime checks** with 256 ownership cycles.
Counts are assertions/cases, not independent protocol requirements. The fault
target uses actual Grasp ESP allocation code with fake SDK heap functions;
fixture allocations remain independent.

The S3 fixture reported internal free heap **381,228 bytes before and after**
its ownership cycles and minimum free stack **8,696 bytes** from a 16 KiB main
stack. PSRAM was disabled. These measurements belong to the instrumented
fixture and are not general library RAM requirements. Its datagram peer is
scripted; board Wi-Fi/Ethernet and DTLS are not simulated. The source selection
checks also verify the bundled kernel, retained cron boot service and exact
selected component paths/dependency closure.

The client example's build-only configuration uses a dummy local peer to keep
the full request path linked. Server mode was compiled separately, with its
poll path verified in the link map/symbol output. Neither example was flashed
or connected to a board network. All network interoperability peers ran on
owned loopback sockets and all owned server/client processes were stopped.

The test-only aiocoap wheel was `aiocoap-0.4.17-py3-none-any.whl`, SHA-256
`9f8f5f09e8f2666b635d7f9c45db5d1d0e38d41479b2d83878678a9cdb5a8f3c`.
Production has no aiocoap dependency. Local Markdown package checks resolved
18 links across 6 documents.

Initial rapid settings-save verification encountered a transient Windows
atomic-file replacement lock. The UI now retries only sharing/access/lock
errors with a bounded delay, preserving the previous file if replacement
fails. Five repeated settings tests and the final full Creator suite passed.
Windows symlink-privilege-only fixtures may report their explicit skips; no
protocol/UDP/fault tests are skipped in the recorded native runs.

Remaining deployment validation includes physical Wi-Fi/Ethernet networking,
SDK entropy prerequisites, PSRAM placement, board latency, and long-duration
resource/duplicate-cache policies. The library's unicast UDP profile omits
DTLS/OSCORE, Observe subscriptions, block-wise sessions and deferred server
responses; these are scope limits, not tested security features.
