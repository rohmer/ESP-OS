# ESPOS Wi-Fi baseline

The sibling components in `components/` are an editable, locally bundled
ESP-IDF v6.1 baseline, pinned to commit
`fff9895c82d744c7237be8847347bdd1b07c6643`. `UPSTREAM.json` records the exact
component trees, nested repository commits, source paths, Git blob IDs, and
SHA-256 hashes. Radio sources and binaries retain the pinned upstream bytes.

This includes the Wi-Fi API and adapters, WPA supplicant, lwIP TCP/IP stack,
network interfaces, event handling, HTTP server, NVS storage, PHY adapters,
coexistence support, and matching precompiled radio libraries for all upstream
targets. ESPOS uses these component overrides when `wifi.enabled` is enabled.
Other ESP-IDF support components and the existing FreeRTOS kernel remain build
dependencies; this directory does not introduce a second kernel.

The low-level radio implementation is provided upstream as `.a` libraries;
its C source is not available in this distribution. ESP32-P4 has no native
Wi-Fi radio. These sources retain the SDK's remote Wi-Fi interfaces, but an
external radio and its transport/backend must still be integrated for P4.

## SDK 6.1.x linker compatibility

ESP-IDF 6.1.1 owns the `esp_timer_wifi_pm` linker mapping in its `esp_timer`
component; the bundled 6.1 baseline originally owns it in `esp_wifi`.
The local `esp_wifi/CMakeLists.txt` integration removes that duplicate from a
generated build-directory fragment only when the SDK provides an identical
mapping. All other Wi-Fi placement rules stay
intact. SDK 6.1.0 keeps the original fragment. Different definitions stop the
build instead of silently changing placement. Neither SDK files nor the
bundled `linker.lf` are edited. The manifest retains the original upstream
CMake hash, so the baseline vendor check reports this intentional local build
integration as a source change.

Run the focused compatibility checks with:

```powershell
python tests/python/test_wifi_linker_compat.py
```

Run this command from the ESPOS firmware directory with CMake on `PATH`.

## Verify or reproduce

From this directory, run:

```powershell
python vendor.py --check
python vendor.py --from-sdk C:\esp\v6.1\esp-idf
```

Both commands run offline. Copying requires the exact pinned clean Git SDK
checkout with its Wi-Fi, lwIP, PHY, and coexistence submodules initialized at
the recorded commits. The helper exports original Git blob bytes, avoiding
checkout line-ending conversions, and validates every file before publishing.
It refuses to overwrite local changes or additional component files. Tests
and Git administration paths named `.git`, `test`, `tests`, and `test_apps`
are omitted. Source edits are allowed for development; verification then
reports them, and the helper leaves them intact.

## Licenses

ESP-IDF and its included Wi-Fi/PHY/coexistence packages use Apache-2.0;
see `LICENSE.IDF-APACHE-2.0.txt` and each nested library `LICENSE`. lwIP's
BSD license is in `components/lwip/lwip/COPYING`. WPA supplicant's license
and attribution are in `components/wpa_supplicant/COPYING` and `README`;
individual files retain their original notices. All upstream license files
and attribution notices are preserved.
