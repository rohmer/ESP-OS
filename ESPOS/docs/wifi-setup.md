# On-device Wi-Fi setup

ESP-OS automatically offers on-device provisioning when both Wi-Fi and LVGL are
enabled in a Full project. No additional project option is required.
The screen source and LVGL setup callbacks are excluded from the build if
either Wi-Fi or LVGL is disabled.

At startup, ESP-OS first tries its saved network. If no credentials are saved,
or that connection fails, the display shows **Connect to Wi-Fi**. Select an
available network, or choose **Other network** to enter a hidden network name.
Each network has a four-bar signal icon; more lit bars indicate stronger reception.
Enter the password with the shared AdvancedKeyboard, then select **Connect**.
The password is masked unless **Show** is selected; prediction and autocorrect
are disabled for both credential fields. Shift, symbols and Unicode variants
remain available through the existing keyboard.

The firmware verifies the station connection and obtains an IP before saving
credentials through ESP-IDF's Wi-Fi/NVS APIs. A successful save resumes startup
and displays the application without restarting the device. Wrong passwords,
connection timeouts, scan failures and save failures remain on the setup screen
for retry. Human input has no startup deadline; radio operations retain their
own deadlines. **Scan again** refreshes the bounded network list.

The network name and password are saved together in one versioned, 104-byte
NVS blob: namespace `espos_wifi`, key `credentials`. ESP-OS calls `nvs_commit()`
before reporting a successful save. Each boot restores that record into the
Wi-Fi driver's RAM configuration; reconnecting does not rewrite flash. Trial
passwords stay in RAM and are saved only after the requested network has an IP.
This applies to both the graphical setup screen and the browser portal.

If the record is absent, startup also accepts credentials previously saved by
ESP-IDF's Wi-Fi driver. A malformed record opens setup again; storage I/O failures
are reported. Startup and normal firmware uploads do not erase NVS. An explicit
flash/NVS erase removes saved credentials. Passwords are never logged, and
temporary application buffers are wiped after use. At-rest encryption follows
the project's ESP-IDF NVS encryption configuration.

The same overlay works with the built-in keyboard application and UIs sent by
UI Creator. A later connection failure can bring setup back over the running
application. UI Creator embeds the canonical ESP-OS startup adapter; no portable
keyboard implementation is copied or modified for provisioning.

Without LVGL, Wi-Fi retains the existing `ESPOS-Setup` access point and browser
portal. The graphical mode uses station mode and the display rather than
starting the setup access point. Project Creator's QEMU configuration disables
Wi-Fi, so ordinary QEMU builds do not require a network to start.

## Threading and memory

Only the owning LVGL task creates or changes screen objects. A process-owned
worker handles scan, association and credential persistence. UI callbacks copy
bounded requests and return promptly. Snapshots retain at most 20 networks,
including their original SSID bytes, signal strength and security status.
Failed credentials are not persisted and are never logged.

The worker uses fixed internal control/stack storage. LVGL and ESP-IDF retain
their own allocation contracts; no global allocation overrides are installed.
Setup widgets share the [LVGL object pool](lvgl-setup.md), which adds a bounded
512 KiB Grasp `RequireExternal` pool when initialized PSRAM is available and
LVGL uses its builtin allocator. This is separate from draw-buffer placement.
The networking backend is published through the bounded callback contract in
`Keyboard/include/espos_keyboard/WifiSetup.h`, avoiding a link dependency from
the Keyboard component back to the application `main` component.

## Validation

Startup graph contracts cover the interactive wait, readiness gating and
cancellation. Wi-Fi backend tests cover scanning, association, successful
persistence, retry and shutdown. Screen tests exercise the production LVGL
widgets and shared keyboard against a controlled backend. Build the startup
contract suite with:

```powershell
cmake -S ESPOS/tests/startup -B build/startup-tests -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/startup-tests
ctest --test-dir build/startup-tests --output-on-failure
```

Physical radio association and touch behavior require the target board; host
tests use controlled networking events and do not claim hardware coverage.
The credential tests discard all driver/RAM state and retain only committed NVS
data, covering GUI and browser provisioning, open networks, full 32-byte SSIDs,
64-hex PSKs, corrupt records, and open/write/commit failures.

Storage uses the native [ESP-IDF NVS APIs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/nvs_flash.html).
