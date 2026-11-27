# Keyboard JSON allocation contracts

This native test uses the same `Serialization/Json.h` selection as exported UIs.
It reads all 14 pinned keyboard definitions, edits nested Unicode variant data,
copies, moves, serializes and reparses each definition, then migrates a legacy UI
keyboard and its bound editor variable. Desktop compatibility is tested too.

The device tests run Grasp's real ESP32 backend against its deterministic fake
capability heap. They inspect every JSON container and allocated string/binary
buffer with PSRAM available, absent and exhausted, and require zero live Grasp
allocations at the end. They do not emulate hardware or measure device RAM.

The keyboard runtime itself uses generated read-only C++ layout tables in flash;
the layout Python compiler therefore does not need a firmware JSON allocator.

From an x64 Visual Studio developer terminal (or with GCC/Clang):

```sh
cmake -S ESPOS/tests/json_keyboard -B build/json-keyboard-contracts -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release
cmake --build build/json-keyboard-contracts --parallel 2
ctest --test-dir build/json-keyboard-contracts --output-on-failure --output-junit results.xml
```
