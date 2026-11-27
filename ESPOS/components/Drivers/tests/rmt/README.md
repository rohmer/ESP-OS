# RMT native contract tests

These tests compile the production `RmtDriver.cpp` against narrow fake ESP-IDF
interfaces. They execute on the host and require no board or network. Build this
directory independently or use the parent `Drivers/tests` suite:

```powershell
cmake -S ESPOS/components/Drivers/tests/rmt -B build/rmt-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/rmt-tests --config Release
ctest --test-dir build/rmt-tests -C Release --output-on-failure
```

C++20 and CMake 3.22+ are required. Python 3 enables seven subprocess destruction
tests. The 15 CTest cases cover:

- Config mapping, supported/stub behavior, invalid GPIO/timing/memory/priority,
  external-RAM rejection, idempotent teardown and address stability.
- Caller-input copying, one outstanding TX, timeout preservation, abort/re-enable
  retirement, failed submissions and end-level/nonblocking transaction settings.
- RX arm/copy/consume ordering, timeout tick rounding and large-timeout overflow,
  bounded output retry, partial callbacks, malformed pointers/counts, cancellation,
  callbacks during SDK deletion, and absence of stale completions after reopening.
- Setup failure cleanup, failed native transitions, retryable disable failure,
  optional DMA, non-DMA chip stubs and static-allocation-disabled RX.
- Channel and encoder deletion failures after native storage release: the fake
  poisons freed handles and aborts on reuse. Repeated `close()` must quarantine
  them, and destruction must abort. Both generic errors and nested
  `ESP_ERR_INVALID_STATE` (PM-lock deletion after interrupt release) are covered.
  Separate death tests cover failed TX/RX stop.

The unsupported target links no SDK fake implementation, proving its stubs do not
retain native driver dependencies. Fakes deliberately do not simulate concurrent
interrupt execution or electrical behavior. Real SDK compile/link checks and
physical loopback/logic-analyzer tests are complementary validation.
