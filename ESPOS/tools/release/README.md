# Installer-only releases

The repository's `VERSION` and ESP-IDF's `ESPOS/version.txt` identify the overall
release. Version 0.9.6.3 uses VS Code SemVer 0.9.6+3 internally; the VSIX filename
and `esposRelease` metadata retain the four-part release number.

Both primary Windows setup executables bundle and automatically run the same
Corpus Workbench installer. There is no separate download or manual installation
step. The ESP-OS setup also installs the bundled VSIX using an existing VS Code
CLI. It checks for VS Code before modifying the machine. A raw VSIX cannot run
an executable installation hook and is an internal setup payload.

Build in this order:

1. Build the pinned AdvancedKeyboard repository's self-contained Workbench setup
   using `tools/CorpusWorkbench/Packaging/build_installer.py`. Retain its producer
   manifest and SHA-256 sidecar outside the final distribution.
2. Build the latest Creator runtime and the VSIX with `npm run package` in
   `tools/ESPOSVSCode`.
3. Build the ESP-OS setup using [ESPOSSetup](ESPOSSetup/README.md), providing that
   exact VSIX and Workbench setup.
4. Build the native Creator setup with its `Packaging/BuildInstaller.ps1`, passing
   the same `-CorpusWorkbenchInstaller` path and verified application payload.

Parent builders record `installer` and `corpusWorkbench` identities in adjacent
producer manifests, including `automaticInstall: true`. The release collector
verifies both parent hashes and the exact bundled Workbench hash before copying
anything. A raw VSIX, missing producer evidence, mismatched child or disabled
automatic installation is rejected. Parent uninstallers leave shared Workbench,
VS Code extensions, corpora and preferences intact.

Collect the three actual installers (the following paths show a release layout):

```powershell
python ESPOS/tools/release/package_installers.py --version 0.9.6.3 `
  --installer build/releases/0.9.6.3/espos/ESP-OS-0.9.6.3-windows-x64-setup.exe `
  --installer build/releases/0.9.6.3/creator/LVGL-UI-Creator-0.9.6.3-windows-x64-setup.exe `
  --installer build/releases/0.9.6.3/workbench/CorpusWorkbench-0.9.6.3-windows-x64-setup.exe `
  --output build/releases/0.9.6.3/installers `
  --evidence build/releases/0.9.6.3/evidence `
  --archive build/releases/0.9.6.3/ESP-OS-and-LVGL-UI-Creator-0.9.6.3-installers.zip
```

The distribution directory and optional ZIP contain only the installers.
When including a Windows x86 Creator setup, also include the matching x86
Corpus Workbench setup. The collector verifies each parent's architecture and
requires its exact automatically installed child; x64 Workbench remains a
required release asset. Linux x64 and ARM64 Creator DEBs may be collected in the
same installer-only distribution.
Checksums, producer manifests, logs and test evidence remain in a separate
directory. Attach each primary setup and the same standalone Workbench setup to
its respective GitHub release page. Generated binaries are not source commits.
Previously published 0.9.6.1 installers remain unchanged.

Tests must use isolated prefixes and VS Code extension/user-data directories.
They never install into the user's production Workbench or modify its VS Code
installation. Run the collector checks with:

```powershell
python -m unittest discover -s ESPOS/tools/release -p test_*.py -v
```
