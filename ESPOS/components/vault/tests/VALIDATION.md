# Validation record — 2026-11-25

Completed runs are recorded here; available test modes are not evidence that
they were executed. See [README.md](README.md) for reproducible commands.

| Run | Result |
| --- | --- |
| Windows x64 MSVC 14.44, Release, Windows CNG, assertions active, production library without exceptions | **12/12 CTest cases passed** |
| Ubuntu/WSL, GCC 15.2, OpenSSL 3.5.5, ASan + UBSan, production library without exceptions | **12/12 CTest cases passed**, no sanitizer findings after the boundary fix |
| Independent Python `hashlib`/`hmac` differential comparison | **232 vectors passed**, including 3 RFC 4231 cases and one 4,096,000-iteration PBKDF2 result |
| Native explicit checks | **121,457 checks passed**, excluding uncounted adapted upstream expectations and differential comparisons |
| Native concurrent use | **8 threads**, 1,600 synchronous comparisons and 800 independent cooperative operations |
| Fault/ownership stress | **1,000 lifecycles passed**, injected failures and copied-secret wipe observations, exact empty allocation maps |
| ESP32-S3, ESP-IDF 6.1, production PSA backend, QEMU | **395 checks passed** |
| Actual FreeRTOS/PSA concurrent verification | **2 tasks**, 16 synchronous and 16 cooperative checks passed |
| Warmed firmware lifecycle memory guard | **100 cycles; 393,456 free bytes before and after** in the recorded QEMU run |
| ESP32-P4 fixture | **Compiled and linked successfully** |
| Canonical native example | Quick-test CTest and default-cost-14 execution passed |
| Canonical ESP-IDF example | Full S3 and P4 consumer builds passed |
| Normal Project Creator export / generated minimal S3 application | Export checks, SDK build and owned QEMU consumer smoke passed |

The final S3 run printed `VAULT_QEMU_VERIFIED` and stopped its owned process.
Its six fixed records include empty, binary, UTF-8 and maximum-length passwords.
The deterministic entropy callback is test-only; absence of a configured ESP
callback was checked to fail closed. Production default cost remains 14 even
though most contract fixtures explicitly select cost 4.

The Linux sanitizer run found an overlap-preflight read that used the global
72-byte password maximum instead of a shorter configured limit. The fix uses
the configured bound. Regression tests now allocate exactly `limit+1`
unterminated bytes for every limit 1..72 and exercise all text hash, hashTo,
compare and beginCompare routes. Both complete native suites were rerun after
the fix; S3/P4 fixtures include the short-limit case as well.

Linux used workspace-cached development headers from the official Ubuntu
`libssl-dev_3.5.5-1ubuntu3.7_amd64.deb` package and the installed OpenSSL runtime;
no system packages were installed. Its report is
`ESPOS/build/vault-linux-asan/results.xml` and log is `runner-fixed.log` there.

Local native reports are under `ESPOS/build/vault-native`, including
`results.xml` and `Testing/Temporary/LastTest.log`. The full native runner log is
`ESPOS/build/vault-native-scan-fix.log`. S3 output is in
`ESPOS/build/vault-firmware-scan-fix.log` and `ESPOS/build/vault-qa-esp32s3/qemu.log`.
P4 build output is under `ESPOS/build/vault-qa-esp32p4`.

Physical-board entropy, timing, side channels and electrical behavior were not
validated by these runs. They do not constitute an independent security audit.
