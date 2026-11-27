# ESP-OS JSON memory integration

Validated on 2026-11-26. Firmware uses the unchanged Grasp-pinned nlohmann/json
header through `tools/LVGL_UI_Creator/LVSerial/Serialization/Json.h`.

## Coverage

`lvjson::Json` selects `grasp::json::Document<Placement::PreferExternal>` under
`ESP_PLATFORM` for native ESP-IDF builds. Its strings, bytes and JSON working
containers share the same policy. The shared serializers, keyboard project records and migration, widget
properties, variables/history, font/image/trie records, Protobuf and XML decoders
and generated UI runtime keep this specialization. Desktop aliases retain the
standard nlohmann types. Arduino toolkits retain their native JSON types and
C++17 build contract, including Arduino-ESP32. There is no conversion to a second
ordinary JSON DOM inside ESP-OS firmware.

Generated Protobuf components require Grasp and C++20, including the standalone
ESP32 component generator. The ESP-OS export uses Grasp's JSON header instead of
shipping another active JSON provider. The LVGL selection already enables Grasp
in Project Creator and the YAML configuration generator. Compiled C UI exports
and the pinned keyboard's generated layout tables remain static flash data.

The firmware inventory found no other application JSON DOM consumers in
`main`, `components` or `Keyboard`. SDK/vendor internals and desktop Python/C#
tools retain their existing allocation contracts. Upstream JSON private work
areas, exception messages and vendor Base64 helpers are not covered by the DOM
allocator guarantee. Configure and initialize board PSRAM before loading a UI;
the fallback policy cannot make an oversized UI fit in internal RAM.

## Reproducible checks

- [Keyboard contracts](json_keyboard/README.md): all 14 keyboard definitions;
  Unicode edits, legacy generated UI migration, copying and text/binary
  serialization; desktop, PSRAM, absent PSRAM and exhausted PSRAM cases.
- [ESP32 firmware contracts](json-ui-firmware/README.md): actual shared
  serializers, LVGL runtime and SDK heap-region checks in the bundled QEMU;
  PSRAM enabled and disabled; repeated UI load/edit/destroy and heap integrity.
- The native wire reference helper under
  `tools/LVGL_UI_Creator/Tests/Integration/JsonWireReference` checks the desktop
  serializer and creates byte references used by the firmware contract.
- UI Creator serialization, runtime and ESP-OS export regressions verify that
  existing formats and native editor behavior remain compatible.

## Recorded results

- Keyboard allocation and round-trip contracts: **4/4**, all 14 layouts.
- YAML configuration tests: **34/34**.
- Project Creator: **15/15**, including generation/regeneration of Grasp's JSON
  dependency. Two QEMU helper tests initially could not launch the selected
  Windows Store Python; both passed after selecting the installed SDK Python.
- Standalone native JSON/Protobuf/XML reference contract: **1/1**.
- UI Creator serialization/runtime/export/profile regressions: **16/16** across
  the initial run and affected-test rerun. An existing runtime fixture lookup
  was corrected to select the caption variable's bound textarea rather than
  the last textarea after additional input-mode fields were added.
- The normal editor, code generator, compiler, viewer and conversion tools were
  rebuilt and staged. The staged editor smoke check and all **165** runtime
  manifest size/SHA checks passed. Five compatibility-embedding checks also
  preserve exact generated source content while fitting MSVC literal limits.
- Arduino-ESP32 macro compatibility in C++17 without Grasp: **1/1**, with
  byte-identical compact/legacy Protobuf, XML and JSON reference files. This is
  a host macro contract, not an Arduino SDK or board build.
- ESP32-S3 QEMU with PSRAM: **35,444 checks**, including **11,784** SDK
  pointer-region inspections. The original 88,706-byte dashboard loaded as one
  screen with 29 objects and was destroyed successfully. Three additional UI
  load/update/history/destroy cycles and heap-integrity checks passed.
- ESP32-S3 QEMU without PSRAM: **4,720 checks** and **1,545** SDK pointer-region
  inspections passed, including three UI cycles, byte parity and heap integrity.
  `PreferExternal` used internal memory; external free memory was zero.

The workspace retains the corresponding `build/json-consumers-*.log` reports,
`build/json-keyboard-contracts-release/results.xml`, and
`ESPOS/build/project-creator/json-consumers-{results,retry-results}.xml`.
The PSRAM firmware UART evidence is `build/json-ui-sdk-contract/qemu.log`.
The fallback evidence is `build/json-ui-sdk-contract-no-psram/qemu.log`.
Desktop evidence is `build/json-ui-desktop-validation-summary.json` and
`build/json-ui-staged-audit.json`.
These are emulator results; no physical board performance measurement is claimed.

The selectively refreshed `my_espos` export retains its original editable
`project.json` and linked `project.pb`. Runtime/library source updates have a
backup under `.creator/ui/backups`, with original hashes and the unchanged-file
audit in the workspace's `build/json-ui-project-refresh.json`.
