#!/usr/bin/env python3
"""Stage the standalone Windows x64 ESP-OS Trace runtime for offline installers.

Only the viewer, its imported non-system DLLs and its documented resources are
included. Tests, build caches and user settings are never copied. The inventory
is published last; failed updates restore the previous runtime. No process is
terminated when a mapped Windows image must be retained under a previous name.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import tempfile
import time


TOOL_ROOT = Path(__file__).resolve().parents[1]
SYSTEM_DLLS = frozenset({
    "kernel32.dll", "kernelbase.dll", "user32.dll", "gdi32.dll", "gdi32full.dll",
    "shell32.dll", "comdlg32.dll", "advapi32.dll", "ws2_32.dll", "ntdll.dll",
    "ole32.dll", "oleaut32.dll", "combase.dll", "shlwapi.dll", "shcore.dll",
    "ucrtbase.dll", "version.dll", "winmm.dll", "bcrypt.dll", "crypt32.dll",
    "secur32.dll", "rpcrt4.dll", "imm32.dll", "setupapi.dll", "dwmapi.dll",
    "msimg32.dll", "uxtheme.dll", "psapi.dll", "wintrust.dll", "normaliz.dll",
})
MSVC_NOTICE = """Microsoft Visual C++ runtime

Unmodified Microsoft Visual C++ runtime DLLs are included from Microsoft's
redistributable files. Copyright Microsoft Corporation. These files retain
Microsoft's applicable redistributable software license terms; they are not
covered by the LVGL license. runtime-manifest.json identifies their exact files
and SHA-256 hashes. This inventory notice does not replace those vendor terms.
"""


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def pe_imports(path: Path) -> list[str]:
    """Read normal PE imports without loading a DLL or executing a build tool."""
    data = path.read_bytes()
    try:
        if data[:2] != b"MZ":
            raise ValueError
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise ValueError
        machine, count = struct.unpack_from("<HH", data, pe + 4)
        optional_size = struct.unpack_from("<H", data, pe + 20)[0]
        optional = pe + 24
        if machine != 0x8664 or struct.unpack_from("<H", data, optional)[0] != 0x20B:
            raise ValueError("Runtime binaries must target Windows x64: " + str(path))
        if not 1 <= count <= 96 or optional_size < 128:
            raise ValueError
        table = optional + optional_size
        sections = []
        for index in range(count):
            virtual_size, address, raw_size, raw_offset = struct.unpack_from("<IIII", data, table + index * 40 + 8)
            sections.append((address, max(virtual_size, raw_size), raw_offset, raw_size))

        def offset(rva):
            for address, length, raw_offset, raw_size in sections:
                if address <= rva < address + length:
                    delta = rva - address
                    if delta >= raw_size or raw_offset + delta >= len(data):
                        raise ValueError
                    return raw_offset + delta
            raise ValueError

        def name(rva):
            start = offset(rva)
            end = data.find(b"\0", start, min(start + 512, len(data)))
            if end < 0:
                raise ValueError
            value = data[start:end].decode("ascii")
            if not re.fullmatch(r"[A-Za-z0-9_.-]+\.dll", value, re.I):
                raise ValueError
            return value

        imports = []
        directory_count = struct.unpack_from("<I", data, optional + 108)[0]
        if directory_count > 1:
            rva, size = struct.unpack_from("<II", data, optional + 120)
            if rva:
                start = offset(rva)
                if size < 20 or size > 20 * 4096:
                    raise ValueError
                for index in range(size // 20):
                    descriptor = struct.unpack_from("<IIIII", data, start + index * 20)
                    if not any(descriptor):
                        break
                    imports.append(name(descriptor[3]))
                else:
                    raise ValueError
        return imports
    except (struct.error, UnicodeError, IndexError):
        raise ValueError("Invalid Windows x64 PE image: " + str(path)) from None
    except ValueError as error:
        if str(error):
            raise
        raise ValueError("Invalid Windows x64 PE image: " + str(path)) from None


def find_lvgl_license(build: Path) -> Path:
    candidates = []
    cache = build / "CMakeCache.txt"
    if cache.is_file():
        for row in cache.read_text(encoding="utf-8-sig").splitlines():
            if row.startswith("ESPOS_TRACE_LVGL_DIR:"):
                selected = row.partition("=")[2]
                if selected:
                    candidates.extend(Path(selected) / name for name in ("LICENCE.txt", "LICENSE.txt", "LICENSE"))
    candidates.extend(build / "_deps/lvgl-src" / name for name in ("LICENCE.txt", "LICENSE.txt", "LICENSE"))
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise ValueError("LVGL license was not found; provide --lvgl-license from the matching LVGL source")


def _temporary(parent: Path, prefix: str) -> Path:
    with tempfile.NamedTemporaryFile(dir=parent, prefix=prefix, delete=False) as stream:
        return Path(stream.name)


def _install(prepared: Path, destination: Path) -> Path | None:
    try:
        prepared.replace(destination)
        return None
    except PermissionError:
        if destination.suffix.lower() not in (".exe", ".dll") or not destination.is_file():
            raise
        retained = destination.with_name(destination.stem + ".previous-" + str(time.time_ns()) + destination.suffix)
        destination.rename(retained)
        try:
            prepared.replace(destination)
        except BaseException:
            retained.replace(destination)
            raise
        return retained


def stage(build, runtime, *, crt_dir=None, source_root=TOOL_ROOT, lvgl_license=None, crt_notice=None, protocol=None):
    build = Path(build).resolve(strict=True)
    runtime = Path(runtime).resolve()
    source = Path(source_root).resolve(strict=True)
    if runtime == build or runtime.is_relative_to(build) or build.is_relative_to(runtime):
        raise ValueError("Runtime must remain separate from the build directory")
    if runtime.exists() and not runtime.is_dir():
        raise ValueError("Runtime destination must be a directory")
    binary_dir = build / "bin"
    executable = binary_dir / "ESPOSTrace.exe"
    if not executable.is_file():
        raise ValueError("Build the Windows x64 ESPOSTrace.exe before staging")
    crt = Path(crt_dir).resolve(strict=True) if crt_dir else None
    if crt and not crt.is_dir():
        raise ValueError("CRT source must be a directory")
    if crt and (runtime == crt or crt.is_relative_to(runtime) or runtime.is_relative_to(crt)):
        raise ValueError("Runtime and CRT source must be separate directories")
    inputs = {}
    contents = {}

    def destination(relative):
        relative = Path(relative)
        if relative.is_absolute() or ".." in relative.parts:
            raise ValueError("Runtime paths must be relative and contained")
        target = runtime / relative
        if not target.resolve().is_relative_to(runtime):
            raise ValueError("Runtime paths cannot redirect outside the runtime: " + str(relative))
        if target.exists() and not target.is_file():
            raise ValueError("Runtime destination is not a file: " + str(relative))
        return relative.as_posix()

    def include(origin, relative):
        origin = Path(origin).resolve(strict=True)
        if not origin.is_file():
            raise ValueError("Missing runtime input: " + str(origin))
        key = destination(relative)
        inputs[key] = origin

    include(executable, "ESPOSTrace.exe")
    searched = {}
    for directory in (binary_dir, crt):
        if directory:
            for file in directory.glob("*.dll"):
                searched.setdefault(file.name.lower(), file)
    pending = [executable]
    inspected = set()
    while pending:
        image = pending.pop()
        if image in inspected:
            continue
        inspected.add(image)
        for dependency in pe_imports(image):
            key = dependency.lower()
            if key in SYSTEM_DLLS or key.startswith(("api-ms-win-", "ext-ms-win-")):
                continue
            candidate = searched.get(key)
            if not candidate:
                raise ValueError("Required viewer DLL is missing: " + dependency + "; supply matching --crt-dir or --crt-source")
            include(candidate, candidate.name)
            pending.append(candidate)
    include(source / "README.md", "README.md")
    include(Path(lvgl_license) if lvgl_license else find_lvgl_license(build), "licenses/LVGL-LICENSE.txt")
    if any(name.lower().startswith(("msvcp", "vcruntime", "concrt", "vccorlib")) for name in inputs):
        if crt_notice:
            include(crt_notice, "licenses/MSVC-runtime-NOTICE.txt")
        else:
            contents[destination("licenses/MSVC-runtime-NOTICE.txt")] = MSVC_NOTICE.encode("utf-8")
    if (source / "data/demo.etrace").is_file():
        include(source / "data/demo.etrace", "data/demo.etrace")
    protocol = Path(protocol) if protocol else source.parents[1] / "docs/tracing.md"
    if protocol.is_file():
        include(protocol, "docs/tracing.md")
    inventory = []
    for key in sorted(inputs.keys() | contents.keys()):
        if key in inputs:
            size, checksum = inputs[key].stat().st_size, digest(inputs[key])
        else:
            size, checksum = len(contents[key]), hashlib.sha256(contents[key]).hexdigest()
        inventory.append({"path": key, "bytes": size, "sha256": checksum})
    manifest = {"format": 1, "target": "win32-x64", "files": inventory}
    serialized = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    manifest_file = runtime / "runtime-manifest.json"
    destination("runtime-manifest.json")
    runtime.mkdir(parents=True, exist_ok=True)
    prepared, published = [], []
    manifest_temp = None
    try:
        for entry in inventory:
            target = runtime / entry["path"]
            if target.is_file() and target.stat().st_size == entry["bytes"] and digest(target) == entry["sha256"]:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            temporary = _temporary(target.parent, ".trace-stage-")
            backup = None
            try:
                if entry["path"] in inputs:
                    shutil.copy2(inputs[entry["path"]], temporary)
                else:
                    temporary.write_bytes(contents[entry["path"]])
                if temporary.stat().st_size != entry["bytes"] or digest(temporary) != entry["sha256"]:
                    raise ValueError("Runtime input changed during staging: " + entry["path"])
                if target.is_file():
                    backup = _temporary(target.parent, ".trace-rollback-")
                    shutil.copy2(target, backup)
                prepared.append((temporary, target, backup))
            except BaseException:
                temporary.unlink(missing_ok=True)
                if backup:
                    backup.unlink(missing_ok=True)
                raise
        for temporary, target, backup in prepared:
            retained = _install(temporary, target)
            published.append((target, backup, retained))
        if not manifest_file.is_file() or manifest_file.read_bytes() != serialized:
            manifest_temp = _temporary(runtime, ".trace-manifest-")
            manifest_temp.write_bytes(serialized)
            manifest_temp.replace(manifest_file)
    except BaseException:
        for target, backup, retained in reversed(published):
            if retained:
                retained.replace(target)
            elif backup:
                backup.replace(target)
            else:
                target.unlink(missing_ok=True)
        raise
    finally:
        for temporary, _, backup in prepared:
            temporary.unlink(missing_ok=True)
            if backup:
                backup.unlink(missing_ok=True)
        if manifest_temp:
            manifest_temp.unlink(missing_ok=True)
    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--runtime", type=Path, default=TOOL_ROOT / "runtime/windows-x64")
    crt = parser.add_mutually_exclusive_group()
    crt.add_argument("--crt-dir", type=Path)
    crt.add_argument("--crt-source", type=Path, help="Existing runtime containing matching MSVC redistributable DLLs")
    parser.add_argument("--lvgl-license", type=Path)
    parser.add_argument("--crt-notice", type=Path)
    args = parser.parse_args(argv)
    try:
        result = stage(args.build, args.runtime, crt_dir=args.crt_dir or args.crt_source,
                       lvgl_license=args.lvgl_license, crt_notice=args.crt_notice)
    except (OSError, ValueError) as error:
        parser.exit(1, "ESP-OS Trace staging: " + str(error) + "\n")
    print("Staged", len(result["files"]), "ESP-OS Trace runtime files at", args.runtime)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
