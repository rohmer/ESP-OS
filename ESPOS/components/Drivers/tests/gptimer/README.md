# GPTimer native contracts

These tests compile the real ESP-OS wrapper against a fixed-storage fake SDK.
The unsupported target links no fake SDK implementations, checking that no
GPTimer calls escape its capability guard.

```sh
cmake -S ESPOS/components/Drivers/tests/gptimer -B build/gptimer-contracts -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/gptimer-contracts --parallel 2
ctest --test-dir build/gptimer-contracts --output-on-failure
```

Use a Visual Studio x64 developer terminal on Windows, or GCC/Clang on Linux.
The tests also work as a subdirectory of the aggregate driver test project.

Coverage includes invalid state/configuration rejection without SDK calls,
resource exhaustion, exact SDK configuration, counter and resolution reads,
one-shot/periodic alarms, callback context and wake-result forwarding, ordered
shutdown, and state-transition failures both before and after SDK state changes.
SDK errors during close retain ownership and can be retried; a delete
`ESP_ERR_INVALID_STATE` is never reported as success. Destructor success and
failure are checked: three subprocess death tests verify that failed stop,
disable or delete cannot return with a live SDK handle and borrowed callback
context. Python 3 is used for those subprocess checks when available. The fake models logical operations, not
clock accuracy, hardware interrupts or physical board execution.
