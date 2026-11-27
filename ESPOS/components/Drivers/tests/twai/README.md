# TWAI host contracts

The tests compile the actual `TwaiController.cpp` against deterministic SDK and
FreeRTOS fakes. They check invalid settings, internal-memory placement, queue and
SDK creation failure rollback, retained handles after disable/delete errors,
bus-off shutdown/recovery, copied asynchronous TX lifetime, timeout/restart
safety, success/failure counters, FIFO order/overflow, RX errors and unsupported
FD, tick conversion, filter forwarding and the unchanged borrowed `TwaiDriver`.

Separate builds cover a chip without TWAI and static allocation disabled. The
destructor death contract verifies that failed interrupt/resource teardown
cannot silently return with a callback referring to expired object storage.
The fakes exercise logic, not physical CAN signaling or real ISR scheduling.

```sh
cmake -S ESPOS/components/Drivers/tests/twai -B build/drivers-twai-contracts -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/drivers-twai-contracts --parallel 3
ctest --test-dir build/drivers-twai-contracts --output-on-failure --output-junit results.xml
```

Use a compiler developer terminal on Windows. Set `Python3_EXECUTABLE` to a
working Python if CMake discovers a Windows Store alias; Python runs the child
process used to verify destructor abort behavior. The top-level driver contract
project also includes this directory.
