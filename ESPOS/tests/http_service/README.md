# Native HTTP fixtures

```powershell
cmake -S tests/http_service -B build/http-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/http-tests
ctest --test-dir build/http-tests --output-on-failure
```

Run from an x64 C++ development terminal. `Main.cpp` uses the production
authentication/router/responder core. `IdfClient.cpp` compiles the production
ESP-IDF client branch against narrowly controlled SDK stream/time functions to
verify chunking, trust and hostname settings, response bounds, request-body
streaming, cancellation, deadlines and cleanup. These fakes are tests only;
firmware CMake links the actual ESP-IDF client/server/TLS components.

`firmware/` is pinned to ESP-IDF 6.1.1 and references all three network
components (including vendored mDNS) from an inert volatile gate. Build with an
absolute build directory from an activated SDK terminal:

```powershell
idf.py -C tests/http_service/firmware -B "$PWD/build/network-services-idf" -D IDF_TARGET=esp32s3 build
```

This compile/link fixture does not start services at boot and does not flash
hardware. It also retains the repository's bundled FreeRTOS component.
