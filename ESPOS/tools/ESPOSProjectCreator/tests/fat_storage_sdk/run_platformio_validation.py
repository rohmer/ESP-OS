#!/usr/bin/env python3
"""Build an isolated Creator export twice and inspect actual FAT upload images.

No upload target or serial port is used. The second ordinary PlatformIO build
must repack edited host content even when the application is already built.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

FIXTURE = Path(__file__).resolve().parent
ESPOS = FIXTURE.parents[3]
FIRST = b"ESPOS_FAT_PIO_FIRST_PAYLOAD_FROM_HOST\n"
SECOND = b"ESPOS_FAT_PIO_SECOND_PAYLOAD_FROM_HOST\n"
OWNER = "ESP-OS FAT PlatformIO validation fixture\n"


def run(command, cwd, log, timeout=600):
    result = subprocess.run([str(value) for value in command], cwd=cwd,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        encoding="utf-8", errors="replace", timeout=timeout,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log.write_text(result.stdout, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"Command failed ({result.returncode}); see {log}\n" +
                           "\n".join(result.stdout.splitlines()[-25:]))
    return result.stdout


def image_proof(project, expected, absent):
    captured = json.loads((project / ".creator/fat-upload-proof.json").read_text(encoding="utf-8"))
    matches = [(offset, Path(filename)) for offset, filename in captured["flash_extra_images"]
               if Path(filename).name == "storage.bin"]
    if len(matches) != 1:
        raise RuntimeError("Actual SCons FLASH_EXTRA_IMAGES has no unique configured FAT image")
    offset, image = matches[0]
    binary = image.read_bytes()
    if len(binary) != 512 * 1024 or expected not in binary or absent in binary:
        raise RuntimeError("PlatformIO FAT image has incorrect size or stale host file contents")
    build = image.parent
    manifest = json.loads((build / "flasher_args.json").read_text(encoding="utf-8"))
    sdk_entries = [(int(address, 0), (build / filename).resolve())
                   for address, filename in manifest["flash_files"].items()]
    if (int(offset, 0), image.resolve()) not in sdk_entries:
        raise RuntimeError("SCons upload image differs from the native SDK FAT flash manifest")
    config = (project / "sdkconfig.espos").read_text(encoding="utf-8")
    if "CONFIG_FATFS_LFN_HEAP=y" not in config:
        raise RuntimeError("Creator's image-enabled export did not select long filename support")
    return {"offset": offset, "image": str(image), "image_bytes": len(binary),
            "sha256": hashlib.sha256(binary).hexdigest(),
            "actual_scons_upload_image": True, "native_sdk_manifest_matches": True,
            "expected_payload_present": True, "previous_payload_absent": True,
            "long_filenames_heap": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--creator", type=Path, default=ESPOS / "build/project-creator/bin/ESPOSProjectCreator.exe")
    parser.add_argument("--platformio", type=Path, default=Path.home() / ".platformio/penv/Scripts/platformio.exe")
    # Exports must be outside the ESPOS source tree to avoid copying themselves.
    parser.add_argument("--build-root", type=Path, default=ESPOS.parent / "build/fat-config-pio")
    args = parser.parse_args()
    root = args.build_root.resolve()
    if not root.is_relative_to((ESPOS.parent / "build").resolve()):
        parser.error("test outputs must stay under the workspace build directory")
    root.mkdir(parents=True, exist_ok=True)
    project = root / "fat-config-pio"
    owner = root / "fixture-owner.txt"
    if project.exists() and (not owner.is_file() or owner.read_text(encoding="utf-8") != OWNER):
        raise RuntimeError("Refusing to change a project not owned by this validation fixture")
    owner.write_text(OWNER, encoding="utf-8")
    content = root / "host content with spaces"
    (content / "nested").mkdir(parents=True, exist_ok=True)
    (content / "SEED.TXT").write_bytes(FIRST)
    (content / "nested/Long seed file.txt").write_text("Nested long filename in a host path with spaces.\n", encoding="utf-8")
    print("Exporting isolated PlatformIO project with the normal Creator executable...", flush=True)
    run([args.creator, "--regenerate" if project.exists() else "--generate", "--no-settings",
         "--source", ESPOS, "--output", root, "--name", project.name,
         "--target", "esp32s3", "--profile", "minimal", "--no-wifi", "--no-lvgl",
         "--platformio", "--fat-filesystem", "--fat-backend", "internal_flash",
         "--fat-partition-size-kib", "512", "--fat-content-directory", content],
        ESPOS, root / "creator-export.log", timeout=180)
    capture = project / ".creator/capture_fat_upload.py"
    capture.parent.mkdir(exist_ok=True)
    capture.write_text(
        "Import('env')\nfrom pathlib import Path\nimport json\n"
        "images = [[str(offset), env.subst(str(image))] for offset, image in env.get('FLASH_EXTRA_IMAGES', [])]\n"
        "path = Path(env.subst('$PROJECT_DIR')) / '.creator/fat-upload-proof.json'\n"
        "path.write_text(json.dumps({'flash_extra_images': images}, indent=2), encoding='utf-8')\n",
        encoding="utf-8")
    ini = project / "platformio.ini"
    lines = ini.read_text(encoding="utf-8").splitlines()
    index = next(index for index, line in enumerate(lines) if line.startswith("extra_scripts"))
    if "post:tools/platformio/fat_image.py" not in "\n".join(lines[index:index + 4]):
        raise RuntimeError("Creator did not export the PlatformIO FAT image bridge")
    lines.insert(index + 1, "    post:.creator/capture_fat_upload.py")
    ini.write_text("\n".join(lines) + "\n", encoding="utf-8")
    results = {"status": "failed", "physical_upload": False,
               "host_directory_contains_spaces": True, "nested_filename_contains_spaces": True}
    try:
        print("Building through real PlatformIO/SCons (no upload)...", flush=True)
        run([args.platformio, "run", "--environment", "espos", "--jobs", "4"], project, root / "first-build.log", timeout=900)
        results["first_build"] = image_proof(project, FIRST, SECOND)
        (content / "SEED.TXT").write_bytes(SECOND)
        print("Rebuilding after an ordinary host file edit...", flush=True)
        run([args.platformio, "run", "--environment", "espos", "--jobs", "4"], project, root / "changed-content-build.log", timeout=900)
        results["changed_content_build"] = image_proof(project, SECOND, FIRST)
        if results["first_build"]["sha256"] == results["changed_content_build"]["sha256"]:
            raise RuntimeError("Edited host content did not change the PlatformIO FAT image")
        results["status"] = "passed"
        print("PASS PlatformIO: real upload image list includes FAT; host file edit repacks current contents", flush=True)
    finally:
        (root / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("Evidence: " + str(root / "results.json"), flush=True)


if __name__ == "__main__":
    main()
