# ESP-OS Windows setup

The Windows x64 setup installs **Corpus Workbench automatically**, then installs
the bundled ESP-OS VS Code extension. It runs per user and requires an existing
Microsoft Visual Studio Code installation. It does not reload or open VS Code,
start Workbench, restart QEMU, or interrupt a serial monitor.

Corpus Workbench is the same self-contained installer supplied separately in
the ESP-OS and LVGL UI Creator releases. The Python builder verifies its filename,
version, NSIS header, SHA-256 sidecar and producer manifest before packaging it.
It also checks the VSIX package, extension identity, architecture and release
version. Its installed file inventory and producer manifest record both exact
input hashes. Release automation can therefore compare the child hash with the
standalone Workbench asset, rather than trusting a dependency directory name.

## Installation

Run `ESP-OS-0.9.6.2-windows-x64-setup.exe`. The defaults are:

| Component | Per-user location |
| --- | --- |
| ESP-OS setup files and cached packages | `%LOCALAPPDATA%\Programs\ESP-OS Tools` |
| Corpus Workbench application | `%LOCALAPPDATA%\Programs\CorpusWorkbench` |
| ESP-OS extension | The normal VS Code extensions directory |

Setup finds `code.cmd` in the normal user or system Microsoft VS Code install.
A nonstandard install can supply `/CODECLI="C:\path\to\Code\bin\code.cmd"`.
Quote only the option's value, rather than the entire `/CODECLI=value` token.
Percent characters are rejected in setup and CLI paths because Windows command
processing expands them even within quotes; spaces and ampersands are supported.
Missing VS Code fails before any component is installed. The Workbench installer
runs silently; after it succeeds, setup checks its ownership marker and version
before invoking `code.cmd --install-extension ... --force --do-not-sync`.
VS Code may download its extension-pack dependencies. A failed child or CLI
operation causes the parent setup to return a failure; fix the reported problem
and rerun the same setup. Workbench may already be installed after a CLI failure.

The applications are shared components. Uninstalling **ESP-OS Tools** removes
only its setup files, package cache, shortcuts and registration. Corpus Workbench
has its own Apps & Features entry and uninstaller. The VS Code extension is
removed through VS Code. User settings, corpora and unrelated files survive.

## Build a release

Use Python 3.11+ on Windows with NSIS 3.11. Pass the verified NSIS compiler path:

```powershell
python tools/release/ESPOSSetup/build_installer.py `
  --version 0.9.6.2 `
  --vsix tools/ESPOSVSCode/dist/esp-os-tools-0.9.6.2-win32-x64.vsix `
  --corpus-workbench-installer third_party/AdvancedKeyboard/build/release-0.9.6.2/packages/CorpusWorkbench-0.9.6.2-windows-x64-setup.exe `
  --nsis C:\tools\nsis-3.11\makensis.exe
```

Run this from the ESPOS source directory, or pass absolute input paths. Packaging
source must be committed for a release build. `--development-fixture` permits
local work but marks both manifests as development artifacts, which release
automation must reject. It does not permit a mismatched dependency version.
The default output is the repository's `build/release-work/<version>/espos/packages`.
The setup EXE has `.sha256` and `.manifest.json` sidecars. The producer manifest
contains `installer`, `vsix` and `corpusWorkbench` entries with file, size and
hash; `corpusWorkbench.automaticInstall` is always true.

Already compressed packages are stored without recompression. The native NSIS
wrapper remains a real executable installer; it is not a renamed archive.

## Verification

```powershell
python -m unittest discover -s tools/release/ESPOSSetup -p test_*.py
python tools/release/ESPOSSetup/TestInstaller.py `
  --installer C:\absolute\path\ESP-OS-0.9.6.2-windows-x64-setup.exe `
  --code-cli "$env:LOCALAPPDATA\Programs\Microsoft VS Code\bin\code.cmd"
```

The integration test executes the real setup and child installer. It verifies
the complete Workbench file inventory, opens its isolated UI smoke test, tests
upgrades, verifies missing-CLI preflight, makes the real child refuse a foreign
ownership marker, checks CLI failure propagation, and checks that parent
uninstall preserves Workbench and independent extensions. The optional real
Code CLI check installs the VSIX in separate extension and user-data directories;
the preceding failure cases use an explicit test-only CLI fixture. Production
Workbench registration, application preferences, wrapper registration, shortcuts
and VS Code settings/extension registration are snapshotted and must be unchanged.

`/ISOLATED` is reserved for these tests. Supply a new `/D=prefix` as the final
argument; the normal ESP-OS prefix is rejected. Child Workbench and Code data
then go under `prefix\components`, with no production shortcuts or registration.
This mode still runs the real Workbench installer; there is no production flag
that omits it. Test directories stay under the repository's `build` directory
for inspection. The parent uninstaller intentionally leaves their independent
components in place as evidence.

Stable setup exit codes are 0 success, 2 invalid runtime/test environment,
10 missing VS Code CLI, 11 foreign destination or mode mismatch, 12 previous
wrapper uninstall failed, 20 setup I/O failure, 30 Workbench failure and
31 extension CLI failure. The `install-mode.ini` marker records child exit
codes and `Complete=1` only after both installations succeed.
