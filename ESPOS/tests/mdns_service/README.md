# Native mDNS lifecycle fixture

From the ESP-OS root in an x64 C++ development terminal:

```powershell
cmake -S tests/mdns_service -B build/mdns-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/mdns-tests
ctest --test-dir build/mdns-tests --output-on-failure
```

Uses the real wrapper with an injected bounded responder seam. Tests configuration
ownership, offline start, IP replacement, disconnect, failure, stop and restart.
The vendored responder itself is compiled by the actual ESP-IDF integration build.
