# Changelog

## 0.9.6.2

- Add a Windows ESP-OS setup that automatically installs Corpus Workbench and the VS Code extension.
- Bundle Corpus Workbench into the LVGL UI Creator setup and check child-installer failures.
- Keep the shared Workbench and VS Code extension installed when removing a parent setup.

## 0.9.6.1

- Package ESP-OS release 0.9.6.1 with the updated LVGL UI Creator and canonical AdvancedKeyboard dependency.
- Include maintained offensive-word lists in clean builds, with the default-enabled filter in all generation screens.
- Keep release distributions limited to installable packages. The extension uses SemVer 0.9.6+1 internally for the four-part ESP-OS release number.
- Include the standalone Corpus Workbench setup in both release pages and discover its per-user installation from Open Corpus Tools.

## 0.7.1

- Add a checked-by-default, remembered Remove offensive words option to trie generation.
- Bundle the updated LVGL UI Creator and native generator with the same option, selected-language lists and attribution notes.
- Exclude matched words/phrases before all n-gram counting and invalidate cached counts when filtering settings or list contents change.

## 0.7.0

- Add Test Explorer integration, local library documentation/examples, corpus/keyboard tool launchers, trie inspection/generation and GBU scoring.
- Add authenticated Device Workbench with live memory charts, DNS-SD discovery, runtime settings, credential prompts, OTA, scheduler, FAT/SD and crash downloads.
- Add build-size/baseline comparison, local core-dump decoding with source links, and host FAT asset previews.
- Keep device credentials in SecretStorage and preserve verified TLS, bounded requests, explicit operations and owned-process cancellation.
- Extend ESP-OS firmware administration with bounded file listing/uploads/deletion, managed task/cron snapshots and cooperative cron controls.

## 0.6.0

- Add a QEMU GDB debugger panel with source/function breakpoints, conditions, verification status and execution controls.
- Share native VS Code breakpoints with the editor gutter and Run and Debug view, including persisted enable/disable settings.
- Add project-specific F5 launch profiles that preserve existing launch.json comments/configurations and resolve the selected toolchain at startup.
- Preserve running sessions across extension reloads and clean up failed or cancelled debugger startup tasks.

## 0.5.0

- Install the complete pinned Espressif QEMU runtime, ROMs, framebuffer viewer, required DLLs and original notices with the Windows VSIX.
- Use the bundled emulator/viewer automatically; add an executable override and Verify QEMU Installation command.
- Add Build and Debug in QEMU with the selected ESP-IDF GDB, VS Code C/C++ debugging, configurable loopback port and cleanup limited to the launched session.
- Support isolated QEMU preparation for the ESP-OS source project without generated-project metadata.

## 0.4.0

- Bundle ESP-OS Trace Tools and its Windows runtime dependencies/notices in the VSIX.
- Launch Trace Tools directly for source/generated projects or standalone use, without SDK or Project Creator requirements.
- Prefill the selected serial port, baud rate and shared QEMU trace port; add an explicit Connect Trace to QEMU command.
- Use the bundled viewer automatically for QEMU when recorder and console streaming are enabled.
- Keep native desktop tool windows visible when launched from VS Code on Windows.

## 0.3.0

- Include the complete Windows x64 UI Creator runtime in the VSIX: editor, helper executables, DLLs, fonts, models, project assets and original notices.
- Prefer the installed runtime for source and generated projects, without requiring a separate UI Creator build, SDK or ESP-OS checkout to open the designer.
- Add an optional `espos.uiDesignerPath` override for development builds.
- Verify runtime inventory sizes/hashes while packaging and exclude unlisted logs, sessions and retained old binaries.

## 0.2.3

- Open the bundled LVGL UI Creator directly for ESP-OS source projects, without requiring generated-project metadata or a configured SDK.
- Bind the designer and its isolated session to the selected source directory, and reopen existing exported designs with their saved C/protobuf format.
- Retain the existing native Project Creator integration for generated projects.

## 0.2.2

- Match ESP-IDF installations to their EIM-managed Python environment and tools, preserving explicit ESP-OS selections.
- Save SDK, Python and tools together in the toolchain selector, and report missing SDK/Python paths before starting a build task.
- Honor matching project Python settings even when the exported compiler PATH has not been saved.

## 0.2.1

- Exclude Creator regeneration backups/staging, backup folders and test fixtures from automatic project discovery, including mixed-case directory names.
- Apply the same filtering to remembered selections and file watchers, and deduplicate projects by their directory path.
- Preserve separate live projects that happen to share a project name.

## 0.2.0

- Add an embedded Project Creator settings editor for source and generated projects, including Libraries and LVGL pages.
- Back the form with the real YAML text document for save, undo, side-by-side YAML editing and unsaved-file prompts.
- Preserve comments, unknown fields and secret-file references; show applicable defaults without writing them on open.
- Validate typed field changes and JSON lists against the bundled schema before applying edits.
- Apply saved YAML feature choices during generated-project regeneration while retaining ownership checks and backups.
- Display hardware target information read-only and keep native Project Creator available through an explicit desktop command.
- Add configuration-model tests and extension-host checks that render the webview and edit/save a fixture source project.

## 0.1.0

- Add the ESP-OS Activity Bar sidebar with project discovery and workspace project selection.
- Add native ESP-IDF configure, build, flash, monitor and menuconfig tasks.
- Integrate Project Creator configuration/regeneration, Libraries, LVGL Setup, UI Designer and Trace Viewer launchers.
- Add ESP32-S3 QEMU integration using a separate simulation configuration/build.
- Add SDK/Python/tools and serial port/baud settings.
- Bundle ESP-OS YAML completion and native configuration validation.
- Package as a local VSIX with Workspace Trust restrictions and no automatic build or device operations on activation.
