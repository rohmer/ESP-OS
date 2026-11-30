# On-device Wi-Fi setup integration checks

This suite compiles `Keyboard/WifiSetupEsp.cpp` against the real LVGL 9.6 and
pinned AdvancedKeyboard libraries already built for UI Creator. It uses only a
small fake network backend: no radio, serial port, QEMU or user settings are
opened or changed. Windows/MSVC is currently required for these cached libraries.

First build `tools/LVGL_UI_Creator/ESPOSBundle/Build.ps1`, then configure this
directory with Ninja from a Visual Studio x64 development environment:

```powershell
cmake -S ESPOS/tests/startup/ui/wifi_screen -B build/wifi-screen-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/wifi-screen-native
ctest --test-dir build/wifi-screen-native --output-on-failure
```

The tests cover 800x480, 480x800, 1024x600 and 600x1024. They select a network,
type through an actual shared keyboard key, hold a key and select a Unicode
variant, verify popup stacking and password masking, submit/clear the password,
retry an error, enter a hidden SSID, preserve non-UTF-8 network identifier bytes,
and remove the modal UI when connected. Automatic prediction and autocorrect
must be disabled for the credential fields.

Signal-strength checks inspect the actual software-rendered icon pixels, rather
than testing a separate RSSI conversion helper. They cover all four bar levels,
the -75/-65/-55 dBm boundaries, and changed RSSI with the same network count and
snapshot revision. A 32-byte SSID must retain single-line ellipsis and stay clear of
its separate signal icon. An actual LVGL pointer press/release over the icon
must select the network row. Numeric dBm text is absent from the row labels.

The existing startup-controller fake tests stay independent of the graphical
library. Set `ESPOS_WIFI_SCREEN_ACTUAL_LVGL_TESTS=ON` when configuring
`tests/startup/ui` to include this suite with those lifecycle checks.

Create a bitmap preview without an interactive window:

```powershell
build/wifi-screen-native/wifi_setup_screen_tests.exe --screenshot build/wifi-networks.bmp
build/wifi-screen-native/wifi_setup_screen_tests.exe --password --screenshot build/wifi-password.bmp
build/wifi-screen-native/wifi_setup_screen_tests.exe --portrait --password --screenshot build/wifi-password-portrait.bmp
```

Use `--wide` for 1024x600 or `--portrait-wide` for 600x1024. Screenshots use fake
credentials and the real software renderer. They do not imply physical touch or
radio validation. `wifi_setup_status()` reports a latched widget-allocation
failure to the startup coordinator; low-memory LVGL fault injection is not part
of this cached-library test configuration.
