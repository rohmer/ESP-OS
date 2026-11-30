# DDNS native tests

No live DNS server, Internet connection, credentials or device is required. The
suite creates ephemeral IPv4 loopback sockets and closes every socket/thread.
It uses the actual component codec, client, entropy source and BSD transport.

From an x64 compiler developer shell (MSVC 14.44 or newer on Windows):

```powershell
cmake -S tests/ddns -B build/ddns-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/ddns-native
ctest --test-dir build/ddns-native --output-on-failure
```

GCC/Clang use the same commands. Warnings are treated as errors. Tests cover
RFC2136 header/zone fields and exact A/AAAA replacement/deletion records; label,
zone and packet boundaries; unsigned opt-in; family mismatch; compressed names,
cycles, truncations and section lengths; every RCODE; 20,000 deterministic parser
fuzz cases; malformed/oversized transport results; UDP truncation-to-TCP fallback;
real TCP framing/partial reads and UDP transaction filtering; bounded socket
timeouts and oversized TCP frames. The test count includes nested wire assertions.

An authoritative server integration test and on-device network/stack measurement
are separate checks. These tests do not update a real DNS zone.
