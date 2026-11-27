# LwM2M security validation record

Recorded on **2026-11-26**. See [test commands](README.md) and the
[supported DTLS/bootstrap profile](../../../docs/lwm2m-security.md).

## Final host results

| Configuration | Result |
| --- | --- |
| Windows, MSVC 14.44, Release | 11/11 CTests passed |
| Linux, GCC 15.2, AddressSanitizer and UndefinedBehaviorSanitizer | 13/13 CTests passed, including both independent Leshan suites; no sanitizer findings |

Production C++ compiles with exceptions disabled. Linux builds use warnings as
errors, and Release assertions stay enabled. The final suite reports:

| Area | Checks |
| --- | --- |
| Bootstrap facade | 709: complete staging/Finish/handoff, exact-once commit, duplicate/new-MID Finish, replay grace, immutable factory account, secure-root downgrade rejection, field rollback, storage errors, authenticated restore and empty-store-only fallback |
| Existing client | 2,566 checks and 64 ownership cycles |
| Actual DTLS | 293 checks, 128 ownership cycles, six real sessions across IPv4/IPv6 and 16/32/64-byte PSKs; binary identity, wrong key/identity, tampering/replay, binding, caller-copy ownership and atomic truncation |
| Provisioning codec/native file adapter | 676: limits, URI/security consistency, version/CRC/exact-length rejection, zeroing, atomic replacement, closed/missing-parent provider errors |
| NVS adapter with injected SDK | 161 checks across 22 prepare/publish failure scenarios, previous-record retention, uncertainty and corruption |
| Wakaama hooks/TLV | 20,850 checks, including 20,000 malformed TLV inputs and 256 ownership contexts |
| Focused TLV faults | 169 checks, including one 500-container nested input, allocation sweeps, declared-length limits, rollback and 512 siblings |
| Actual UDP | 70 checks |
| Actual Grasp backend with injected SDK heap | 3,021 checks, all nine configure ownership stages, 256 pending-registration resets and URI-parse allocation failures before application callbacks |
| Independent literal Python wire peer | 12 groups, including registration, all value types, discovery, Observe, duplicate Execute without repeated effects, peer rejection and acknowledged deregistration |
| Package contract | 148 original Wakaama files and 2,050 original Mbed TLS files match their SHA-256 inventories; licenses, public entry points and local documentation links verified |

Windows evidence: `ESPOS/build/lwm2m-security-windows-final.log` and
`ESPOS/build/lwm2m-dtls-native/security-final.xml`.
Linux evidence: `ESPOS/build/lwm2m-dtls-linux-asan/security-final.log`,
`security-results.xml` and `Testing/Temporary/LastTest.log`.

## Independent Leshan interoperability

The final Linux suite runs unchanged **Eclipse Leshan 2.0.0-M18** management and
bootstrap server JARs with a cached Temurin 21 JRE. All listeners are on IPv4
loopback. Test dependencies are explicit and are not firmware dependencies or
system services. Download locations and SHA-256 hashes are in
`.cache/lwm2m-interop/provenance.json` and `bootstrap-provenance.json`.

The existing NoSec interoperability suite passed nine checks. The secure suite
passed eight groups:

1. Authenticated DTLS registration and TLV read.
2. Encrypted write/execute with expected readback.
3. Plain UDP injection cannot execute an application command.
4. Wrong PSK cannot register or fall back to plaintext.
5. Unknown identity cannot register or fall back to plaintext.
6. DTLS Bootstrap Delete, Security/Server TLV writes, durable Finish and secure
   handoff to a **different management PSK**, with management Security reads denied.
7. Saved-profile restore and registration **after the bootstrap server stops**.
8. Corrupted saved-profile rejection without bootstrap or plaintext fallback.

Both runners start and stop only their owned children. The secure runner omits
credential request bodies from its HTTP transcript and checks client logs for
accidental test-key output. Test keys are deterministic public fixtures, not
user credentials. The server demo's unrelated TCP/TLS listener uses a second
loopback alias to avoid its M18 port-selection bug; neither JAR is modified.

Final transcripts/results are under
`ESPOS/build/lwm2m-dtls-linux-asan/leshan-interop` and
`ESPOS/build/lwm2m-dtls-linux-asan/secure-leshan/latest-results.json`.
They confirm all owned clients and servers stopped.

## Actual SDK and emulator

| Configuration | Final result |
| --- | --- |
| ESP32-S3, ESP-IDF 6.1, QEMU, actual FreeRTOS/Grasp/NVS/Mbed TLS | 780 checks passed; 440,064-byte image |
| ESP32-P4, ESP-IDF 6.1 | Full security fixture compiled/linked; 510,944-byte image |
| Secure S3 example, bootstrap choice | Compiled/linked; 935,136 bytes |
| Secure S3 example, direct PSK choice | Compiled/linked; 934,912 bytes |
| Existing S3 NoSec network example | Compatibility build passed; 866,128 bytes |

Both secure example choices fit the default 1 MiB application partition with
11% free. The NoSec example has 17% free. Their disposable build configurations
use localhost; no factory account was seeded and no physical network was run.
Source/symbol/image hashes prove the expected code was linked in each choice.

The S3 fixture uses an actual **Mbed TLS 4.1.0** cookie-enabled server over fixed
in-memory datagram queues. It completes DTLS handshakes with 16- and 64-byte
PSKs and exercises encrypted registration, read/write/execute and deregistration.
It also commits, closes, reopens and restores records through real NVS in its
owned emulator flash image. No NVS erase fallback is used.

Three successful secure restore cycles plus three wrong-key failure cycles
left internal free heap unchanged at **328,720 bytes**. Twenty NoSec ownership
cycles left it unchanged at **328,768 bytes**. Minimum remaining stack was
**12,728 bytes** from a 20 KiB fixture task. These are fixture heap/stack
measurements, not physical-board latency or whole-system peak-RAM benchmarks.

The selected SDK provider contains the EMS error-propagation issue identified
as CVE-2026-50581. A guarded build-local source copy supplies the upstream early
return without modifying the installed SDK. A functional shim compiles the
same selected production TLS source and invokes its master-secret routine with
three injected transcript-hash errors: each exact error is returned and the
master-secret output stays untouched. The fixture reports
`LWM2M_DTLS_EMS_GUARD_OK`.

`ESPOS/build/lwm2m-security-firmware-validation.json` records source hashes,
compiled Wakaama hardening copies, SDK TLS input/output hashes, selected provider
object evidence, unchanged external SDK source, target images and QEMU results.
Example records are `ESPOS/build/lwm2m-secure-example-s3/validation.json` and
`ESPOS/build/lwm2m-security-example-s3/validation.json`.
All owned emulator children stopped.

## Project Creator and packaging

The rebuilt normal Project Creator passed 12/12 CTests, including selected TLS
provider inventory export and safe component, guide and example upgrades.
Regression fixtures cover pristine legacy LF/CRLF files and customized
documentation/examples across repeated regeneration. LwM2M enables Grasp and
adds the SDK's TLS 1.2/DTLS/PSK/CCM defaults. Regeneration retains application
code and backs up old SDK/build state. Untouched library files are upgraded;
customized component code is rejected before project mutation so security
headers and implementation cannot be mixed accidentally. Customized guides
and examples are preserved rather than overwritten.

An actual UI export passed interaction checks with LwM2M and automatic Grasp
selected. It preserves all 2,198 original vendor files, including 225 explicitly
pinned public PEM fixtures; unlisted credential files remain excluded. Component
test workspaces are excluded, and vendor test sources/licenses are retained.
The source inventory, UI logs and screenshot are under
`ESPOS/build/lwm2m-security-creator-qa`.

Actual regeneration through the rebuilt normal executable also passed: owned
component documentation and pristine legacy guides/examples were upgraded with
exact previous-byte backups, and application files stayed unchanged. All 22
eligible guide/example files are source-exact and ownership-tracked. An
intermediate QA security guide without ownership metadata was correctly
preserved; a subsequent explicit doc-only refresh in that disposable project
is recorded separately. See `regeneration-verification-final.json` and
`export-verification-final.json` in the same evidence directory.

The Visual Studio solution includes the library, examples, docs and tests as
browsing items. Existing project integration keeps backups under
`my_espos/.creator/upgrades/lwm2m-dtls-bootstrap` and preserves the original
135 baseline application/settings files. Final SHA-256 verification matched all
2,254 integrated files and all 2,198 pinned vendor originals; evidence is
`ESPOS/build/lwm2m-security-existing-project-proof.json`. The solution parser
also accepts the added security sources, helper and regression browsing items.

## Scope

No physical board was flashed. Physical networking, external PSRAM and deployment
latency remain unmeasured. This profile supports DTLS 1.2 PSK and client-initiated
bootstrap for one management account; certificate/RPK modes, DTLS 1.3, multiple
management servers and full LwM2M certification are outside its scope.
Persistent records contain credentials: at-rest protection is application policy
and is not automatically enabled or enforced by the store adapters. The original
vendor snapshots stay unchanged; recorded build-local overlays supply the
integration's tested portability and hardening.
