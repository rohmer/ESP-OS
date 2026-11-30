#!/usr/bin/env python3
"""Build a Creator export twice with native ESP-IDF and inspect its FAT images.

Run in an activated ESP-IDF 6.1 environment or provide --sdk, --sdk-python,
--tools and --cmake explicitly. No upload or serial-port command is executed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

FIXTURE = Path(__file__).resolve().parent
ESPOS = FIXTURE.parents[3]
FIRST = b"ESPOS_FAT_NATIVE_FIRST_PAYLOAD_FROM_HOST\n"
SECOND = b"ESPOS_FAT_NATIVE_SECOND_PAYLOAD_FROM_HOST\n"
OWNER = "ESP-OS FAT native export validation fixture\n"


def run(command, cwd, log, environment, timeout=600):
    result = subprocess.run([str(value) for value in command], cwd=cwd, env=environment,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        encoding="utf-8", errors="replace", timeout=timeout,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log.write_text(result.stdout, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"Command failed ({result.returncode}); see {log}\n" +
                           "\n".join(result.stdout.splitlines()[-25:]))
    return result.stdout


def image_proof(project, expected, absent):
    build = project / "build"
    manifest = json.loads((build / "flasher_args.json").read_text(encoding="utf-8"))
    matches = [(int(offset, 0), (build / filename).resolve())
               for offset, filename in manifest["flash_files"].items()
               if Path(filename).name == "storage.bin"]
    if len(matches) != 1:
        raise RuntimeError("The native SDK flash manifest has no unique configured FAT image")
    offset, image = matches[0]
    if not image.is_relative_to(build.resolve()):
        raise RuntimeError("The FAT image must remain within the fixture's native build directory")
    binary = image.read_bytes()
    if len(binary) != 512 * 1024 or expected not in binary or absent in binary:
        raise RuntimeError("The native FAT image has incorrect size or stale host file contents")
    arguments = shlex.split((build / "flash_args").read_text(encoding="utf-8"), posix=os.name != "nt")
    sdk_entries = [(int(argument, 0), (build / arguments[index + 1].strip('"')).resolve())
                   for index, argument in enumerate(arguments[:-1]) if argument.lower().startswith("0x")]
    if (offset, image) not in sdk_entries:
        raise RuntimeError("The FAT image is missing from the native SDK upload arguments")
    config = (project / "sdkconfig").read_text(encoding="utf-8")
    if "CONFIG_FATFS_LFN_HEAP=y" not in config:
        raise RuntimeError("Creator's image-enabled export did not select long filename support")
    return {"offset": hex(offset), "image": str(image), "image_bytes": len(binary),
            "sha256": hashlib.sha256(binary).hexdigest(), "native_sdk_manifest_matches": True,
            "native_upload_arguments_match": True, "expected_payload_present": True,
            "previous_payload_absent": True, "long_filenames_heap": True}


def native_environment(args):
    environment = os.environ.copy()
    environment.update(IDF_PATH=str(args.sdk), PYTHONUTF8="1", PYTHONNOUSERSITE="1",
                       IDF_PYTHON_ENV_PATH=str(args.sdk_python.parent.parent))
    directories = [args.cmake.parent, args.sdk_python.parent]
    if args.tools is not None:
        environment["IDF_TOOLS_PATH"] = str(args.tools)
        suffix = ".exe" if os.name == "nt" else ""
        for tool, program in (("xtensa-esp-elf", "xtensa-esp32s3-elf-gcc"), ("ninja", "ninja")):
            directories.extend(path.parent for path in (args.tools / "tools" / tool).rglob(program + suffix))
    environment["PATH"] = os.pathsep.join(dict.fromkeys(map(str, directories))) + os.pathsep + environment.get("PATH", "")
    return environment


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--creator", type=Path, default=ESPOS / "build/project-creator/bin/ESPOSProjectCreator.exe")
    parser.add_argument("--sdk", type=Path, default=os.environ.get("IDF_PATH"), help="ESP-IDF 6.1 source directory")
    parser.add_argument("--sdk-python", type=Path, default=Path(sys.executable))
    parser.add_argument("--tools", type=Path, default=os.environ.get("IDF_TOOLS_PATH"), help="ESP-IDF tools root, if not already activated")
    parser.add_argument("--cmake", type=Path, default=shutil.which("cmake") or "cmake")
    parser.add_argument("--build-root", type=Path, default=ESPOS.parent / "build/fat-config-native")
    args = parser.parse_args()
    args.creator = args.creator.resolve(strict=True)
    if args.sdk is None:
        parser.error("activate an ESP-IDF 6.1 terminal or provide --sdk")
    args.sdk = args.sdk.resolve(strict=True)
    args.sdk_python = args.sdk_python.resolve(strict=True)
    args.cmake = args.cmake.resolve(strict=True)
    if args.tools is not None:
        args.tools = args.tools.resolve(strict=True)
    version = (args.sdk / "tools/cmake/version.cmake").read_text(encoding="utf-8")
    if not all(re.search(r"set\(IDF_VERSION_" + key + r"\s+" + value + r"\)", version)
               for key, value in (("MAJOR", "6"), ("MINOR", "1"))):
        parser.error("this fixture requires the ESP-OS ESP-IDF 6.1 baseline")
    root = args.build_root.resolve()
    if not root.is_relative_to((ESPOS.parent / "build").resolve()):
        parser.error("test outputs must stay under the workspace build directory")
    project = root / "fat-config-native"
    owner = root / "fixture-owner.txt"
    if root.exists() and any(root.iterdir()) and (not owner.is_file() or owner.read_text(encoding="utf-8") != OWNER):
        raise RuntimeError("Refusing to change a directory not owned by this validation fixture")
    root.mkdir(parents=True, exist_ok=True)
    owner.write_text(OWNER, encoding="utf-8")
    content = root / "host content with spaces"
    (content / "nested").mkdir(parents=True, exist_ok=True)
    (content / "SEED.TXT").write_bytes(FIRST)
    (content / "nested/Long seed file.txt").write_text("Nested long filename in a host path with spaces.\n", encoding="utf-8")
    environment = native_environment(args)
    print("Exporting an isolated native ESP-IDF project with the normal Creator executable...", flush=True)
    run([args.creator, "--regenerate" if project.exists() else "--generate", "--no-settings",
         "--source", ESPOS, "--output", root, "--name", project.name,
         "--target", "esp32s3", "--profile", "minimal", "--no-wifi", "--no-lvgl",
         "--fat-filesystem", "--fat-backend", "internal_flash",
         "--fat-partition-size-kib", "512", "--fat-content-directory", content],
        ESPOS, root / "creator-export.log", environment, timeout=180)
    results = {"status": "failed", "physical_upload": False, "sdk": str(args.sdk),
               "host_directory_contains_spaces": True, "nested_filename_contains_spaces": True}
    try:
        print("Configuring native ESP-IDF...", flush=True)
        run([args.cmake, "--preset", "espos", "-DPYTHON=" + args.sdk_python.as_posix()],
            project, root / "configure.log", environment)
        print("Building native firmware and its configured FAT image...", flush=True)
        run([args.cmake, "--build", "--preset", "espos", "--parallel", "4"],
            project, root / "first-build.log", environment, timeout=900)
        results["first_build"] = image_proof(project, FIRST, SECOND)
        (content / "SEED.TXT").write_bytes(SECOND)
        print("Rebuilding after an ordinary host file edit...", flush=True)
        run([args.cmake, "--build", "--preset", "espos", "--parallel", "4"],
            project, root / "changed-content-build.log", environment, timeout=900)
        results["changed_content_build"] = image_proof(project, SECOND, FIRST)
        if results["first_build"]["sha256"] == results["changed_content_build"]["sha256"]:
            raise RuntimeError("Edited host content did not change the native FAT image")
        results["status"] = "passed"
        print("PASS native SDK: upload manifest includes FAT; ordinary builds repack current host contents", flush=True)
    finally:
        (root / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("Evidence: " + str(root / "results.json"), flush=True)


if __name__ == "__main__":
    main()
