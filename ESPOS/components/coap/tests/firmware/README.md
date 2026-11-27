# CoAP SDK contracts

This isolated ESP-IDF application compiles the production codec, client,
server, UDP adapter and Grasp backend. It checks binary framing, bounded
encoding, URI options, owned client replies, move lifetimes, CON/NON server
responses, duplicate suppression, full-cache behavior, expiry and fail-closed
required-PSRAM allocations. Twenty ownership cycles check exact internal free
heap and SDK heap integrity. Stack margin is printed with the completion line.

The scripted datagram peer and clock are deterministic. Physical networking is
not initialized: UDP closed/invalid-argument guards and platform compilation
are exercised, while actual IPv4/IPv6 datagram behavior is covered by the native
`udp_test.cpp`. This fixture does not measure board radio, network latency,
cryptographic entropy quality or PSRAM electrical behavior.

From an ESP-IDF 6.1 environment:

```sh
python ESPOS/components/coap/tests/run_firmware.py --target esp32s3
python ESPOS/components/coap/tests/run_firmware.py --target esp32p4 --build-only
```

The runner creates a separate build tree, runs an owned finite ESP32-S3 QEMU
child and stops that child after `COAP_FIRMWARE_DONE`. Other emulator sessions
and user projects are untouched. P4 is a compile/link check only.
