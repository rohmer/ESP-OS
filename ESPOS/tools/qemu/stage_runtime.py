#!/usr/bin/env python3
"""Stage the checksum-pinned Windows QEMU package for offline ESP-OS installers.

The complete official package is retained, including its ROMs and windowed
executable. Every payload is checked against the installed FILES.json before
any destination is changed. Optional framebuffer-viewer files are separate
from the unmodified upstream package. No emulator or viewer is started here.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import tempfile
import time


TOOL_ROOT = Path(__file__).resolve().parent
EXECUTABLE = "qemu/bin/qemu-system-xtensa.exe"
SYSTEM_DLLS = frozenset({
    "kernel32.dll", "kernelbase.dll", "user32.dll", "gdi32.dll", "gdi32full.dll",
    "shell32.dll", "comdlg32.dll", "advapi32.dll", "ws2_32.dll", "ntdll.dll",
    "ole32.dll", "oleaut32.dll", "combase.dll", "shlwapi.dll", "shcore.dll",
    "ucrtbase.dll", "version.dll", "winmm.dll", "bcrypt.dll", "crypt32.dll",
    "secur32.dll", "rpcrt4.dll", "imm32.dll", "setupapi.dll", "dwmapi.dll",
    "msimg32.dll", "uxtheme.dll", "psapi.dll", "wintrust.dll", "normaliz.dll",
})


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def relative_path(value: str) -> str:
    """Validate POSIX inventory paths with the same rules on every host."""
    if not isinstance(value, str) or not value or "\\" in value or ":" in value:
        raise ValueError("Unsafe runtime path: " + str(value))
    path = PurePosixPath(value)
    if path.is_absolute() or any(p in ("", ".", "..") for p in value.split("/")):
        raise ValueError("Unsafe runtime path: " + value)
    for part in path.parts:
        if part.endswith((" ", ".")) or re.search(r'[<>"|?*\x00-\x1f]', part):
            raise ValueError("Unsafe runtime path: " + value)
        if re.fullmatch(r"(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\..*)?", part, re.I):
            raise ValueError("Unsafe runtime path: " + value)
    return path.as_posix()


def contained_file(root: Path, key: str) -> Path:
    path = root / relative_path(key)
    if not path.resolve().is_relative_to(root) or path.is_symlink() or not path.is_file():
        raise ValueError("Missing or redirected runtime input: " + str(path))
    # Reject symlinked directory components even when they point inside root.
    for parent in path.parents:
        if parent == root:
            break
        if parent.is_symlink():
            raise ValueError("Redirected runtime input: " + str(path))
    return path


def pe_imports(path: Path) -> list[str]:
    """Read x64 PE imports without loading or executing an input binary."""
    data = path.read_bytes()
    try:
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise ValueError
        machine, count = struct.unpack_from("<HH", data, pe + 4)
        size = struct.unpack_from("<H", data, pe + 20)[0]
        optional = pe + 24
        if machine != 0x8664 or not 1 <= count <= 96 or size < 128:
            raise ValueError
        if struct.unpack_from("<H", data, optional)[0] != 0x20B:
            raise ValueError
        sections = [struct.unpack_from("<IIII", data, optional + size + i * 40 + 8) for i in range(count)]

        def offset(rva):
            for virtual, address, raw, start in sections:
                if address <= rva < address + max(virtual, raw):
                    delta = rva - address
                    if delta < raw and start + delta < len(data):
                        return start + delta
            raise ValueError

        imports = []
        if struct.unpack_from("<I", data, optional + 108)[0] > 1:
            rva, length = struct.unpack_from("<II", data, optional + 120)
            if rva:
                if not 20 <= length <= 20 * 4096:
                    raise ValueError
                start = offset(rva)
                for index in range(length // 20):
                    item = struct.unpack_from("<IIIII", data, start + index * 20)
                    if not any(item):
                        break
                    begin = offset(item[3])
                    end = data.find(b"\0", begin, min(begin + 512, len(data)))
                    if end < 0:
                        raise ValueError
                    name = data[begin:end].decode("ascii")
                    if not re.fullmatch(r"[A-Za-z0-9_.-]+\.dll", name, re.I):
                        raise ValueError
                    imports.append(name)
                else:
                    raise ValueError
        return imports
    except (ValueError, struct.error, IndexError, UnicodeError):
        raise ValueError("Invalid Windows x64 PE image: " + str(path)) from None


def _temporary(parent: Path, prefix: str) -> Path:
    with tempfile.NamedTemporaryFile(dir=parent, prefix=prefix, delete=False) as output:
        return Path(output.name)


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


def stage(package, runtime, *, source_root=TOOL_ROOT, viewer_build=None, crt_source=None):
    """Validate all inputs, stage files transactionally, then publish inventory.

    ``package`` is the installed ``windows-x64`` folder containing FILES.json
    and qemu/. Existing unlisted destination state is preserved but excluded
    from the published manifest, so installers must copy only listed files.
    """
    package = Path(package).resolve(strict=True)
    runtime_input = Path(runtime).absolute()
    if runtime_input.is_symlink():
        raise ValueError("Runtime destination must not be a symbolic link")
    runtime = runtime_input.resolve()
    source = Path(source_root).resolve(strict=True)
    if runtime == package or runtime.is_relative_to(package) or package.is_relative_to(runtime):
        raise ValueError("Runtime and upstream package must be separate directories")
    if runtime.exists() and not runtime.is_dir():
        raise ValueError("Runtime destination must be a directory")
    upstream = json.loads(contained_file(source, "UPSTREAM.json").read_text(encoding="utf-8"))
    upstream_host = upstream["hosts"]["windows-x64"]
    inventory = json.loads(contained_file(package, "FILES.json").read_text(encoding="utf-8"))
    if not isinstance(inventory.get("files"), list) or not inventory["files"]:
        raise ValueError("Upstream FILES.json must contain a nonempty file inventory")
    inputs, contents, seen = {}, {}, set()

    def destination(key):
        key = relative_path(key)
        path = runtime / key
        if path.is_symlink() or not path.resolve().is_relative_to(runtime):
            raise ValueError("Redirected runtime destination: " + key)
        if path.exists() and not path.is_file():
            raise ValueError("Runtime destination is not a file: " + key)
        for parent in path.parents:
            if parent == runtime:
                break
            if parent.is_symlink():
                raise ValueError("Redirected runtime destination: " + key)
        return key

    def include(origin, key):
        origin = Path(origin).resolve(strict=True)
        if not origin.is_file():
            raise ValueError("Missing runtime input: " + str(origin))
        inputs[destination(key)] = origin

    for item in inventory["files"]:
        key = relative_path(item["path"])
        if not key.startswith("qemu/") or key.casefold() in seen:
            raise ValueError("Duplicate or non-QEMU inventory path: " + key)
        seen.add(key.casefold())
        path = contained_file(package, key)
        if (type(item.get("size")) is not int or item["size"] < 0 or
                not re.fullmatch(r"[a-f0-9]{64}", str(item.get("sha256", ""))) or
                path.stat().st_size != item["size"] or digest(path) != item["sha256"]):
            raise ValueError("Upstream QEMU checksum mismatch: " + key)
        include(path, key)
    actual = {path.relative_to(package).as_posix() for path in (package / "qemu").rglob("*") if path.is_file()}
    if actual != set(inputs):
        raise ValueError("Installed QEMU files differ from the complete FILES.json inventory")
    for required in (EXECUTABLE, "qemu/bin/qemu-system-xtensaw.exe", "qemu/share/qemu/esp32s3_rev0_rom.bin"):
        if required not in inputs:
            raise ValueError("Required upstream QEMU file is missing: " + required)
    # Reject a mislabeled host package even if its local inventory was replaced.
    pe_imports(inputs[EXECUTABLE])
    include(contained_file(source, "README.md"), "README.md")
    include(contained_file(source, "UPSTREAM.json"), "UPSTREAM.json")
    for notice in ("COPYING", "COPYING.LIB"):
        include(contained_file(source, notice), "licenses/" + notice)
    inventory["source"] = "UPSTREAM.json"
    contents[destination("FILES.json")] = (json.dumps(inventory, indent=2) + "\n").encode("utf-8")
    contents[destination("licenses/SOURCE.txt")] = (
        "Espressif QEMU: " + upstream["version"] + "\n\n"
        "Unmodified official Windows x64 package. QEMU is GPL-2.0 licensed;\n"
        "component-specific licenses also apply. See COPYING, COPYING.LIB and\n"
        "the corresponding source tree for copyright and component notices.\n\n"
        "Repository: " + upstream["repository"] + "\n"
        "Corresponding source: " + upstream["source_url"] + "\n"
        "Official package: " + upstream_host["url"] + "\n"
        "Official archive SHA-256: " + upstream_host["sha256"] + "\n"
        "Official archive bytes: " + str(upstream_host["size"]) + "\n\n"
        "FILES.json pins the extracted package. runtime-manifest.json hashes\n"
        "all installer payloads, including the separate ESP-OS viewer when used.\n"
        "The ESP-OS viewer is not part of the upstream QEMU package.\n"
    ).encode("utf-8")
    if viewer_build:
        build = Path(viewer_build).resolve(strict=True)
        if runtime == build or runtime.is_relative_to(build) or build.is_relative_to(runtime):
            raise ValueError("Runtime and viewer build must be separate directories")
        binary = contained_file(build, "bin/ESPOSProjectCreator.exe")
        if not crt_source:
            raise ValueError("The framebuffer viewer requires --crt-source with its matching CRT and notices")
        crt = Path(crt_source).resolve(strict=True)
        if runtime == crt or runtime.is_relative_to(crt) or crt.is_relative_to(runtime):
            raise ValueError("Runtime and CRT source must be separate directories")
        include(binary, "viewer/ESPOSProjectCreator.exe")
        searched = {file.name.lower(): file for file in crt.glob("*.dll")}
        inspected, pending = set(), [binary]
        while pending:
            image = pending.pop()
            if image in inspected:
                continue
            inspected.add(image)
            for dependency in pe_imports(image):
                if dependency.lower() in SYSTEM_DLLS or dependency.lower().startswith(("api-ms-win-", "ext-ms-win-")):
                    continue
                library = searched.get(dependency.lower())
                if not library:
                    raise ValueError("Missing framebuffer viewer DLL: " + dependency)
                include(contained_file(crt, library.name), "viewer/" + library.name)
                pending.append(library)
        for name in ("LVGL-LICENSE.txt", "MSVC-runtime-NOTICE.txt"):
            include(contained_file(crt, "licenses/" + name), "viewer/licenses/" + name)
    elif crt_source:
        raise ValueError("--crt-source requires --viewer-build")

    files = []
    for key in sorted(inputs.keys() | contents.keys()):
        data = contents.get(key)
        size = inputs[key].stat().st_size if data is None else len(data)
        checksum = digest(inputs[key]) if data is None else hashlib.sha256(data).hexdigest()
        files.append({"path": key, "bytes": size, "sha256": checksum})
    manifest = {"format": 1, "target": "win32-x64", "executable": EXECUTABLE,
                "upstream": {"version": upstream["version"], "source_url": upstream["source_url"], **upstream_host},
                "files": files}
    if viewer_build:
        manifest["viewer"] = "viewer/ESPOSProjectCreator.exe"
    serialized = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    manifest_file = runtime / destination("runtime-manifest.json")
    runtime.mkdir(parents=True, exist_ok=True)
    prepared, published = [], []
    manifest_temp = None
    try:
        for entry in files:
            target = runtime / entry["path"]
            if target.is_file() and target.stat().st_size == entry["bytes"] and digest(target) == entry["sha256"]:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            temporary = _temporary(target.parent, ".qemu-stage-")
            backup = None
            try:
                if entry["path"] in inputs:
                    shutil.copy2(inputs[entry["path"]], temporary)
                else:
                    temporary.write_bytes(contents[entry["path"]])
                if temporary.stat().st_size != entry["bytes"] or digest(temporary) != entry["sha256"]:
                    raise ValueError("Runtime input changed during staging: " + entry["path"])
                if target.is_file():
                    backup = _temporary(target.parent, ".qemu-rollback-")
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
            manifest_temp = _temporary(runtime, ".qemu-manifest-")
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
    parser.add_argument("--package", type=Path, default=TOOL_ROOT / "windows-x64")
    parser.add_argument("--runtime", type=Path, default=TOOL_ROOT / "runtime/windows-x64")
    parser.add_argument("--viewer-build", type=Path, help="Native Project Creator build containing bin/ESPOSProjectCreator.exe")
    parser.add_argument("--crt-source", type=Path, help="Matching Trace runtime containing CRT DLLs and licenses/")
    args = parser.parse_args(argv)
    try:
        result = stage(args.package, args.runtime, viewer_build=args.viewer_build, crt_source=args.crt_source)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, "ESP-OS QEMU staging: " + str(error) + "\n")
    print("Staged", len(result["files"]), "QEMU runtime files at", args.runtime)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
