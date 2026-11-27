# Native JSON wire reference

This standalone fixture compiles the real Protobuf, font, trie and XML serializers
with the ordinary desktop nlohmann type. It writes version 1 and compact version
2 Protobuf, XML and JSON reference files. Its data covers Unicode keyboard
variants, nested records, escaped paths, binary bytes, default omission and
64-bit signed/unsigned limits. Each codec must round trip without changing data.

From an appropriate native compiler environment:

```powershell
cmake -S Tests/Integration/JsonWireReference -B <build-directory> -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build <build-directory>
ctest --test-dir <build-directory> --output-on-failure
```

Configure a second build with `-DJSON_WIRE_REFERENCE_ARDUINO=ON` to compile the
same real serializers in C++17 with both `ESP_PLATFORM` and `ARDUINO` defined,
without adding any Grasp headers or library. This guards the Arduino toolkit's
native allocator contract; it must produce the same reference bytes.
This is a native macro contract check, not an Arduino SDK or board build. LVGL's
Kconfig include uses an empty host stub while its explicit `lv_conf` remains
active; no ESP SDK headers are needed to test the JSON specialization.

The output is under `<build-directory>/reference`. The ESP-OS
`tests/json-ui-firmware` fixture consumes these native artifacts to check that
the Grasp document produces identical Protobuf and XML on ESP32, in addition to
checking actual allocation regions with PSRAM enabled and disabled.
