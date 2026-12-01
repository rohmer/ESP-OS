# Native root service integration fixtures

These tests include the actual `main/OptionalServices.cpp` in one translation
unit and link all seven real native optional-service libraries. Thin fakes
provide SDK task notifications/time, reboot, queued Wi-Fi credentials and the
MQTT lifecycle hooks. They do not start an RTOS worker or open radio sockets.

Run from an x64 C++ development terminal:

```powershell
cmake -S tests/optional_services -B build/optional-services-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/optional-services-tests
ctest --test-dir build/optional-services-tests --output-on-failure
```

Nine controlled scenarios verify:

- Settings create/read/update/remove through the real versioned MemoryBackend,
  invalid JSON rejection, secret-read denial and storage-failure HTTP mapping.
- Query decoding, absolute/parent/backslash traversal rejection, missing files,
  bounded downloads and real file streaming.
- Runtime MQTT override staging, credential policy, corrupt records and schema
  failures, with generated fields retained on invalid input.
- Wi-Fi secret-only writes produce 202 and copied queued credentials without an
  immediate reboot; reboot itself is deferred through the root deadline.
- Diagnostics/crash output and OTA progress/result/pending-validation fields,
  including rejection before application health confirmation.
- State commands copy bounded payloads and leave the real journal unchanged
  until the worker's send routine runs; queue overflow is rejected. A held
  outbox borrow prevents close on timeout, rejects new borrows, and permits a
  later safe close after release.
- Binary file create/replace/download/delete, the inclusive 64 KiB limit,
  unchanged originals after oversized uploads, directory listing, rejection of
  traversal and host symbolic links, and removal of successful staging files.
- Managed task/cron snapshot formatting, bounded record counts, lossless
  unsigned 64-bit IDs and counters, command validation and scheduler errors.
  Thin scheduler fakes record calls; scheduling semantics remain covered by
  the real scheduler's separate native/RTOS suites.
- Every management method rejects missing/incorrect bearer credentials before
  reading the body; oversized authenticated uploads are rejected before reads.

Each file scenario owns a flat directory beneath its build directory and removes
only its named fixture files. Settings use the real in-memory backend; durable
NVS/radio behavior remains covered by SDK/component integration tests.
