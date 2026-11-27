# Firmware JSON and generated UI contracts

This isolated ESP-IDF project builds the actual shared UI serializers, Protobuf
and XML codecs, LVGL 9.6 runtime, AdvancedKeyboard and Grasp components. It never
changes a generated application or the user's UI definitions.
The recorded integration results are in [VALIDATION.md](VALIDATION.md).

After exporting an ESP-IDF environment, run:

```console
python ESPOS/tests/json-ui-firmware/run.py
python ESPOS/tests/json-ui-firmware/run.py --no-psram
python ESPOS/tests/json-ui-firmware/run.py --compat-project my_espos/components/GeneratedUI/project.pb
```

The runner uses the bundled ESP32-S3 QEMU executable on Windows. Use
`--build-dir PATH` for a separate build directory, or `--no-build` to verify an
already built image. Each invocation creates and stops only its own emulator.
The complete UART transcript is stored as `qemu.log` under the build directory.

The optional `--compat-project` reads an existing generated Protobuf UI payload
without changing its application, editable UI or settings. The additional
PSRAM-only check inspects the decoded document, loads the full UI using borrowed
flash assets, and destroys it again. The regular small fixture exercises the
same runtime with PSRAM disabled.

The contracts inspect real SDK memory addresses for JSON object/array storage,
object nodes and keys, Unicode strings, binary values and `dump()` output.
With PSRAM enabled these allocations must be external; without it, the same
PreferExternal types must use internal RAM. Checks cover parsing, editing,
deep copies, serialized text, Protobuf/XML decode and re-encode, keyboard records
in five languages, and repeated generated UI load/update/destroy cycles with
string variable history. Heap integrity is checked after all cycles.

The four files in `fixtures/` are normative output from the ordinary desktop
nlohmann/json specialization. The firmware must decode them into Grasp storage
and reproduce identical compact/legacy Protobuf, XML and JSON bytes. Regenerate
them with the `UICreatorJsonWireReference` native test utility, whose fixture
source is `tools/LVGL_UI_Creator/Tests/Integration/JsonWireReference/Main.cpp`.

The thin test LVGL CMake wrapper builds the unchanged bundled vendor sources.
It avoids the upstream ESP-IDF wrapper's unconditional include paths to example
and demo directories, which are absent from this source bundle.
The test-only partition table reserves 3 MiB for the application because this
contract deliberately links all serializers, XML support and wire fixtures.

Grasp manages the JSON DOM, keys, text, binary containers and serialized JSON
strings. nlohmann/json's private parser/serializer work areas and exception
messages retain upstream allocation behavior. This test does not claim that
all LVGL, vendor or unrelated runtime allocation is PSRAM-backed.
