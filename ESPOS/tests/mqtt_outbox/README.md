# Native persistent outbox fixtures

```powershell
cmake -S tests/mqtt_outbox -B build/outbox-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/outbox-tests
ctest --test-dir build/outbox-tests --output-on-failure
```

Run from an x64 C++ development terminal. Each controlled scenario creates a
uniquely named flat directory beneath the test build directory, removes its two
known journal files after use, and does not format/mount any volume.

Fixtures exercise interrupted first initialization, persisted restart, torn header and payload tails, interrupted
uncommitted generation, checksum corruption, hostile record length, refusal to
fall back from a corrupted newer committed journal, quota, ordered QoS1 drain,
lost broker acknowledgements, observer overflow, and 100 rounds of compaction.
The drain/ACK cases use the actual MQTT core and Agent with the existing
scripted broker. Deliberately shortening a file models a write interrupted
before durable completion, rather than a device that falsely acknowledges fsync.
