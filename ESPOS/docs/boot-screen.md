# Boot screen appearance

In Project Creator, select **Full**, enable **LVGL**, then choose
**Customize boot screen...** or open the **Boot** tab. Automatic early display
currently uses the CrowPanel P4 or ESP32-S3 QEMU display port.

Set a title, choose an optional PNG logo, and enter colors as `#RRGGBB` values.
The preview updates as you edit and includes a failure-color preview. Its sample
percentage and message illustrate the layout: the device continues to show actual
Aspect startup progress and the service currently starting. Appearance settings
do not replace or disable those live messages.

**Restore defaults** restores the standard ESP-OS appearance and removes the logo
selection. **Load project settings** restores branding from the selected
project's metadata, resolving its own bundled logo. Project Creator also remembers
your current selections between launches.

Generate or regenerate after changes, then build/upload. Changing branding or
logo contents makes the existing build settings stale; Creator requires
regeneration before building, uploading or launching QEMU.

## Logo import and portability

Choose a non-interlaced, 8-bit PNG. RGB, RGBA, indexed palette, grayscale and
grayscale-alpha are supported, including transparency. Limits are:

- At most 2 MiB for the input PNG.
- At most 512 pixels on each side.
- At most 65,536 pixels in total, for example 256x256 or 512x128.

The logo fits proportionally above the title. Long titles use a single ellipsized
line; status and progress retain their reserved space. Titles accept 1-96 UTF-8
bytes without control characters; glyphs come from the compiled boot font.

Creator copies the PNG to `assets/boot/logo.png` in the generated project. YAML
and project metadata record that relative path, so the project can be moved or
built without the original host file. The host original is untouched. Clearing
the selection removes an owned bundled logo on regeneration. Replaced/removed
owned assets are backed up with the other generated settings; customized or
unowned files are preserved and conflicting replacement is rejected before
project mutation.

The build validates and converts PNG data on the host into constant ARGB8888
pixels in mapped flash. The early screen needs neither a mounted filesystem nor
a firmware PNG decoder. Raw pixels use up to 256 KiB of application flash,
depending on dimensions. The chosen PNG and conversion helper are CMake inputs,
so changes regenerate the compiled asset. Headless firmware does not compile a
boot image; an explicitly selected input logo is still validated and bundled.

## YAML configuration

The entire `boot_screen` section is optional; omitted fields keep their defaults.
Colors must be quoted so YAML does not treat `#` as a comment. An empty `logo`
selects the text-only appearance. Relative logo paths resolve beside the YAML
file, including when `ESPOS_CONFIG` points outside the firmware source tree.

```yaml
lvgl:
  enabled: true

boot_screen:
  title: "ESP-OS"
  logo: "assets/boot/logo.png"  # Or "" for no logo.
  colors:
    background: "#091722"
    title: "#F1F7FB"
    text: "#D4E0E8"
    muted: "#7E9AA9"
    bar_background: "#203542"
    bar: "#45CDB1"
    error: "#F17979"
```

| YAML color | Used for |
| --- | --- |
| `background` | Full boot-screen background |
| `title` | Configured title |
| `text` | Live startup status |
| `muted` | Startup/failure caption |
| `bar_background` | Progress track |
| `bar` | Progress fill and percentage |
| `error` | Failure fill and percentage |

CLI generation accepts `--boot-title "My Device"`, `--boot-logo logo.png`,
`--boot-background "#182C48"` and `--boot-bar-color "#48D890"`.
Use `--no-boot-logo` to clear a saved logo selection or `--show-boot-screen` to
open the appearance controls. `--help` lists all seven color options.

The [startup guide](startup.md) describes readiness, handover and errors.
[Validation](../tests/startup/BOOT_SCREEN_CONFIGURATION_VALIDATION.md) records
configuration, export, native lifecycle and real SDK/QEMU checks.
