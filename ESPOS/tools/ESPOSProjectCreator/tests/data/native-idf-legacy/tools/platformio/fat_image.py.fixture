"""Include ESP-IDF's configured FAT image in PlatformIO builds and uploads.

PlatformIO builds the IDF component graph with SCons, so IDF custom ALL targets
and their extra flash images need this bridge. Run as a post extra_script.
The actual image generator and content validation remain ESP-IDF/ESP-OS CMake
targets, shared with native IDF builds. No serial port is opened here.
"""
from pathlib import Path
import json
import os
import re
import subprocess


def prepare_image_python(build, process_env, run):
    # PlatformIO's lightweight IDF environment omits construct even though it is
    # in IDF's core requirements. Use the exact Python selected by CMake rather
    # than SCons' interpreter, which belongs to a different virtual environment.
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    selected = re.search(r"^PYTHON:[^=\r\n]+=([^\r\n]+)$", cache, re.MULTILINE)
    if not selected:
        raise RuntimeError("The SDK Python interpreter is missing from CMakeCache.txt; regenerate the project.")
    python = selected.group(1)
    probe = run([python, "-c", "import construct"], env=process_env,
                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=False)
    if probe.returncode == 0:
        return
    print("ESP-OS: installing the SDK FAT image dependency construct 2.10.70...", flush=True)
    # Matches ESP-IDF 6.1's <=2.10.70 constraint; do not upgrade unrelated packages.
    run([python, "-m", "pip", "install", "--no-input", "--disable-pip-version-check",
         "construct==2.10.70"], env=process_env, check=True)
    run([python, "-c", "import construct"], env=process_env, check=True)


def configure_fat_image(environment, run=subprocess.run):
    if environment.GetOption("clean"):
        return
    build = Path(environment.subst("$BUILD_DIR")).resolve()
    descriptor = build / "generated" / "espos_fat_image.json"
    if not descriptor.is_file():
        return  # Library-only, SD, or internal flash without host content.
    settings = json.loads(descriptor.read_text(encoding="utf-8"))
    label = settings["partition_label"]
    if not isinstance(label, str) or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_-]{0,15}", label):
        raise RuntimeError("Invalid generated FAT partition label; regenerate the project.")
    size = settings["partition_size_bytes"]
    if type(size) is not int or size < 65536:
        raise RuntimeError("Invalid generated FAT partition size; regenerate the project.")
    content = Path(settings["content_directory"])
    if not content.is_dir():
        raise RuntimeError("FAT host content directory is unavailable: " + str(content))

    image = build / (label + ".bin")
    manifest = json.loads((build / "flasher_args.json").read_text(encoding="utf-8"))
    matches = []
    for offset_text, name in manifest["flash_files"].items():
        if (build / name).resolve() == image:
            matches.append(int(offset_text, 0))
    if len(matches) != 1 or matches[0] < 0x9000 or matches[0] % 4096:
        raise RuntimeError("The configured FAT image has no unique aligned flash offset; regenerate the project.")
    offset = matches[0]

    platform = environment.PioPlatform()
    cmake_root = platform.get_package_dir("tool-cmake")
    if not cmake_root:
        raise RuntimeError("PlatformIO's CMake package is unavailable.")
    cmake = Path(cmake_root) / "bin" / ("cmake.exe" if os.name == "nt" else "cmake")
    process_env = dict(os.environ)
    process_env.update({str(key): str(value) for key, value in environment.get("ENV", {}).items()})
    framework = platform.get_package_dir("framework-espidf")
    if framework:
        process_env["IDF_PATH"] = framework
    # Match the SDK environment used by the pinned PlatformIO framework.
    process_env.pop("IDF_TOOLS_PATH", None)
    directories = [str(cmake.parent)]
    for package in ("tool-ninja", "toolchain-xtensa-esp-elf", "toolchain-riscv32-esp"):
        path = platform.get_package_dir(package)
        if path:
            directories.append(str(Path(path) if package == "tool-ninja" else Path(path) / "bin"))
    process_env["PATH"] = os.pathsep.join(directories + [process_env.get("PATH", "")])

    prepare_image_python(build, process_env, run)
    print("ESP-OS: building FAT image from " + str(content), flush=True)
    # IDF's target always runs, so file edits, additions and removals are included
    # even when the application binary is already up to date. Its validation
    # dependency checks the current tree before writing the image.
    run([str(cmake), "--build", str(build), "--target", "fatfs_" + label + "_bin"],
        env=process_env, check=True)
    if not image.is_file() or image.stat().st_size != size:
        raise RuntimeError("FAT image generation did not produce the configured partition size.")

    images = list(environment.get("FLASH_EXTRA_IMAGES", []))
    for previous_offset, previous_image in images:
        parsed = int(previous_offset, 0) if isinstance(previous_offset, str) else int(previous_offset)
        if parsed == offset:
            if Path(environment.subst(str(previous_image))).resolve() != image:
                raise RuntimeError("Another upload image already uses the FAT partition offset.")
            return
    environment.Append(FLASH_EXTRA_IMAGES=[(hex(offset), str(image))])
    print("ESP-OS: upload includes " + image.name + " at " + hex(offset) +
          "; this replaces that FAT partition's contents.", flush=True)


try:  # SCons supplies Import; normal imports support tests.
    Import("env")
except NameError:
    pass
else:
    configure_fat_image(env)
