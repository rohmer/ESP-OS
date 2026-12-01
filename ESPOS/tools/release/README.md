# Installer-only releases

The repository's `VERSION` and ESP-IDF's `ESPOS/version.txt` identify the overall
release. Version 0.9.6.1 uses VS Code SemVer 0.9.6+1 internally; the VSIX filename
and `esposRelease` metadata retain the four-part release number.

Build the VS Code installer with `npm run package` in `tools/ESPOSVSCode`. Build
the native LVGL UI Creator setup with its `Packaging/BuildInstaller.ps1` from a
verified, matching-architecture payload. These are actual installers; a portable
application archive is not a substitute for a setup executable.

Collect only the selected, versioned installers:

```powershell
python ESPOS/tools/release/package_installers.py --version 0.9.6.1 `
  --installer ESPOS/tools/ESPOSVSCode/dist/esp-os-tools-0.9.6.1-win32-x64.vsix `
  --installer build/releases/0.9.6.1/creator/LVGL-UI-Creator-0.9.6.1-windows-x64-setup.exe `
  --output build/releases/0.9.6.1/installers `
  --evidence build/releases/0.9.6.1/evidence `
  --archive build/releases/0.9.6.1/ESP-OS-and-LVGL-UI-Creator-0.9.6.1-installers.zip
```

The distribution directory and optional ZIP contain only the installers. SHA-256
checksums, manifests, build logs and test evidence stay in a separate directory.
The collector validates installer formats and versions, rejects extra/stale
files, and preserves existing files when validation fails. Publish the actual
installers as GitHub release assets; retain evidence separately. Build products
are excluded from source commits.

Run package checks with:

```powershell
python -m unittest discover -s ESPOS/tools/release -p test_*.py -v
```
