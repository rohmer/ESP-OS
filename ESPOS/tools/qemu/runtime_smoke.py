#!/usr/bin/env python3
"""Verify an offline Windows QEMU runtime without starting a virtual machine.

The optional framebuffer viewer uses a synthetic frame and scripted touch in
headless mode. No existing emulator, serial device or project is contacted.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from stage_runtime import EXECUTABLE, contained_file, digest


def verify(runtime):
    runtime = Path(runtime).resolve(strict=True)
    manifest = json.loads((runtime / "runtime-manifest.json").read_text(encoding="utf-8"))
    if manifest.get("format") != 1 or manifest.get("target") != "win32-x64":
        raise ValueError("Expected a format-1 Windows x64 QEMU manifest")
    for entry in manifest["files"]:
        path = contained_file(runtime, entry["path"])
        if path.stat().st_size != entry["bytes"] or digest(path) != entry["sha256"]:
            raise ValueError("Runtime payload checksum mismatch: " + entry["path"])
    executable = contained_file(runtime, EXECUTABLE)

    def invoke(program, arguments):
        result = subprocess.run([str(program), *arguments], cwd=program.parent,
                                capture_output=True, text=True, timeout=20, check=True)
        return result.stdout + result.stderr

    version = invoke(executable, ["--version"])
    if manifest["upstream"]["version"] not in version:
        raise ValueError("Staged QEMU executable differs from the pinned release")
    machines = invoke(executable, ["-machine", "help"])
    if not any(line.split()[:1] == ["esp32s3"] for line in machines.splitlines()):
        raise ValueError("Staged QEMU does not provide the esp32s3 machine")
    if "-gdb" not in invoke(executable, ["--help"]):
        raise ValueError("Staged QEMU does not advertise its GDB debugging stub")
    viewer = manifest.get("viewer")
    if viewer:
        with tempfile.TemporaryDirectory(prefix="espos-qemu-runtime-smoke-") as temporary:
            location = Path(temporary).resolve()
            frame, script = location / "frame.ppm", location / "touch.txt"
            frame.write_bytes(b"P6\n800 480\n255\n" + bytes((23, 40, 62)) * (800 * 480))
            script.write_text("0 512 300 1\n50 512 300 0\n", encoding="utf-8")
            output = invoke(contained_file(runtime, viewer), ["--qemu-viewer", str(frame),
                            "--headless", "--viewer-input-script", str(script)])
            required = ("QEMU_VIEWER_READY", "T 400 240 1", "T 400 240 0", "QEMU_VIEWER_CLOSED")
            if not all(item in output for item in required):
                raise ValueError("Bundled framebuffer viewer did not render and map scripted touch: " + output)
    return {"version": version.strip(), "machine": "esp32s3", "gdb": True,
            "viewer": bool(viewer), "files": len(manifest["files"]),
            "bytes": sum(entry["bytes"] for entry in manifest["files"])}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, default=Path(__file__).resolve().parent / "runtime/windows-x64")
    args = parser.parse_args(argv)
    try:
        result = verify(args.runtime)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(1, "QEMU runtime smoke: " + str(error) + "\n")
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
