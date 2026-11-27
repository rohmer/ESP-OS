# ESPOS Wi-Fi baseline

The sibling components in `components/` are an editable, locally bundled
ESP-IDF v6.1 baseline, pinned to commit
`fff9895c82d744c7237be8847347bdd1b07c6643`. `UPSTREAM.json` records the exact
component trees, nested repository commits, source paths, Git blob IDs, and
SHA-256 hashes. No upstream source files have been changed.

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
