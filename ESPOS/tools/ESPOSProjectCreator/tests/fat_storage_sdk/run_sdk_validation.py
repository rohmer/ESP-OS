#!/usr/bin/env python3
"""Finite native-SDK compile and QEMU checks for generated FAT storage helpers."""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import queue
import shlex
import shutil
import subprocess
import sys
import threading
import time

FIXTURE = Path(__file__).resolve().parent
ESPOS = FIXTURE.parents[3]
STORAGE_OFFSET = 0x180000
STORAGE_BYTES = 512 * 1024


def run(command, *, cwd, env, log, timeout=300):
    result = subprocess.run([str(arg) for arg in command], cwd=cwd, env=env,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        encoding="utf-8", errors="replace", timeout=timeout,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log.write_text(result.stdout, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"Command failed ({result.returncode}); see {log}\n" +
                           "\n".join(result.stdout.splitlines()[-20:]))


def configuration(backend, *, width=1):
    settings = {"backend": backend, "mount_path": "/fat", "partition_label": "storage",
                "partition_size_kib": 512}
    if backend == "sdmmc":
        settings["sdmmc"] = {"width": width, "slot": -1,
            "clk": 4, "cmd": 5, "d0": 6, "d1": 7, "d2": 8, "d3": 9}
    elif backend == "sdspi":
        settings["sdspi"] = {"host": 2, "clk": 4, "mosi": 5, "miso": 6, "cs": 7}
    return {"espos": {"name": "fat-sdk", "profile": "minimal"},
            "wifi": {"enabled": False}, "libraries": {"fat_filesystem": True},
            "fat_filesystem": settings}


def generate(directory, target, document, env, sdk_python):
    directory.mkdir(parents=True, exist_ok=True)
    config = directory / "config.yaml"
    # JSON is a YAML subset; storing the whole input makes each branch reproducible.
    config.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    generated = directory / "generated"
    run([sdk_python, ESPOS / "tools/python/espos_config.py", "generate", config,
         "--target", target, "--output-dir", generated], cwd=ESPOS, env=env,
        log=directory / "generation.log")
    return generated / "espos_fat_storage"


def compile_matrix(args, env, results):
    for target, baseline in (("esp32s3", args.s3_sdk_build), ("esp32p4", args.p4_sdk_build)):
        database = json.loads((baseline / "compile_commands.json").read_text(encoding="utf-8"))
        entry = next(item for item in database if item["file"].replace("\\", "/").endswith("/src/Volume.cpp"))
        if "arguments" in entry:
            original = entry["arguments"]
        elif os.name == "nt":
            # compile_commands uses Windows command-line quoting and literal backslashes.
            count = ctypes.c_int()
            split = ctypes.windll.shell32.CommandLineToArgvW
            split.argtypes = (ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_int))
            split.restype = ctypes.POINTER(ctypes.c_wchar_p)
            argv = split(entry["command"], ctypes.byref(count))
            try:
                original = [argv[index] for index in range(count.value)]
            finally:
                ctypes.windll.kernel32.LocalFree(argv)
        else:
            original = shlex.split(entry["command"], posix=True)
        for backend, width in (("sdmmc", 1), ("sdmmc", 4), ("sdspi", 1)):
            name = f"{target}-{backend}" + (f"-{width}bit" if backend == "sdmmc" else "")
            directory = args.build_root / name
            component = generate(directory, target, configuration(backend, width=width), env, args.sdk_python)
            objects = {}
            for source_name, stem in (("espos_fat_storage.cpp", "helper"), ("espos_fat_startup.cpp", "startup")):
                command = list(original)
                command[command.index("-o") + 1] = str(directory / (stem + ".obj"))
                command[command.index("-c") + 1] = str(component / source_name)
                command.insert(1, "-I" + str(component))
                # Reuse real SDK include paths, configuration and CPU ABI.
                (directory / (stem + "-compile-command.json")).write_text(json.dumps(command, indent=2), encoding="utf-8")
                run(command, cwd=entry["directory"], env=env, log=directory / (stem + "-compile.log"))
                objects[source_name] = (directory / (stem + ".obj")).stat().st_size
            results["native_compile"].append({"case": name, "status": "passed",
                "objects": objects,
                "sdk_build": str(baseline)})
            print("PASS native compile: " + name, flush=True)


def partition_csv(size):
    return ("# Name,Type,SubType,Offset,Size\n"
            "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\n"
            "factory,app,factory,0x10000,0x100000\n"
            f"storage,data,fat,0x{STORAGE_OFFSET:x},0x{size:x}\n")


def boot(command, env, log, marker, *, timeout):
    process = subprocess.Popen([str(arg) for arg in command], env=env,
        stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        text=True, encoding="utf-8", errors="replace",
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    messages = queue.Queue()
    def read():
        for line in process.stdout:
            messages.put(line)
        messages.put(None)
    reader = threading.Thread(target=read, daemon=True)
    reader.start()
    lines = []
    passed = False
    try:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                line = messages.get(timeout=.25)
            except queue.Empty:
                if process.poll() is not None:
                    break
                continue
            if line is None:
                break
            lines.append(line)
            if any(bad in line for bad in ("FAT_STORAGE_FAILED:", "Guru Meditation", "abort() was called")):
                break
            if marker in line:
                passed = True
                break
    finally:
        if process.poll() is None:
            process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
        reader.join(timeout=2)
        while not messages.empty():
            line = messages.get_nowait()
            if line is not None:
                lines.append(line)
        process.stdout.close()
        log.write_text("".join(lines), encoding="utf-8")
    if not passed:
        raise RuntimeError(f"QEMU failed to reach {marker}; see {log}\n" + "".join(lines[-20:]))
    return "".join(lines)


def qemu_command(args, flash, efuse):
    return [args.qemu, "-M", "esp32s3", "-m", "32M", "-drive",
        f"file={flash.as_posix()},if=mtd,format=raw", "-drive",
        f"file={efuse.as_posix()},if=none,format=raw,id=efuse", "-global",
        "driver=nvram.esp32s3.efuse,property=drive,value=efuse", "-global",
        "driver=timer.esp32s3.timg,property=wdt_disable,value=true", "-nic", "none",
        "-display", "none", "-monitor", "none", "-serial", "stdio"]


def elf_symbols(args, env, directory, build, name):
    nm = next((args.tools / "tools/xtensa-esp-elf").rglob("xtensa-esp32s3-elf-nm.exe"))
    log = directory / (name + "-symbols.log")
    run([nm, build / "fat_storage_sdk.elf"], cwd=directory, env=env, log=log)
    return {parts[-1]: parts[-2] for line in log.read_text(encoding="utf-8").splitlines()
            if len(parts := line.split()) >= 3}


def trace_configuration(path, enabled):
    if not path.is_file():
        return
    flags = {"CONFIG_ESPOS_TRACE_ENABLE": enabled, "CONFIG_ESPOS_TRACE_STREAM": False,
        "CONFIG_ESP_TRACE_ENABLE": enabled, "CONFIG_ESP_TRACE_LIB_EXTERNAL": enabled,
        "CONFIG_ESP_TRACE_TRANSPORT_NONE": enabled, "CONFIG_ESP_TRACE_TS_SOURCE_ESP_TIMER": enabled,
        "CONFIG_FREERTOS_USE_TRACE_FACILITY": enabled}
    lines = [line for line in path.read_text(encoding="utf-8").splitlines()
             if not any(line.startswith(key + "=") or line == "# " + key + " is not set" for key in flags)]
    lines += [key + "=y" if value else "# " + key + " is not set" for key, value in flags.items()]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def qemu_flash(args, env, results):
    directory = args.build_root / "flash"
    component = generate(directory, "esp32s3", configuration("internal_flash"), env, args.sdk_python)
    project = directory / "project"
    project.mkdir(exist_ok=True)
    shutil.copy2(FIXTURE / "CMakeLists.txt", project / "CMakeLists.txt")
    shutil.copytree(FIXTURE / "main", project / "main", dirs_exist_ok=True)
    (project / "partitions.csv").write_text(partition_csv(STORAGE_BYTES), encoding="utf-8")
    defaults = project / "sdkconfig.defaults"
    defaults.write_text("\n".join([
        "CONFIG_ESPTOOLPY_FLASHSIZE_2MB=y", "CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192",
        "CONFIG_PARTITION_TABLE_CUSTOM=y", 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"',
        "CONFIG_FATFS_SECTOR_4096=y", "CONFIG_WL_SECTOR_SIZE_4096=y", "CONFIG_FATFS_LFN_NONE=y", ""]), encoding="utf-8")
    build = directory / "build"
    for config_path in (defaults, build / "sdkconfig"):
        trace_configuration(config_path, False)
    print("Building generated flash helper with native ESP-IDF 6.1...", flush=True)
    run([args.cmake, "-S", project, "-B", build, "-G", "Ninja", "-DIDF_TARGET=esp32s3",
         "-DPYTHON=" + str(args.sdk_python), "-DESPOS_ROOT=" + ESPOS.as_posix(),
         "-DFAT_TEST_GENERATED=" + component.parent.as_posix(), "-DFAT_TEST_SEEDED=OFF", "-DCCACHE_ENABLE=0",
         "-DFAT_TEST_UNCONFIGURED=OFF", "-DFAT_TEST_LIBRARY_ONLY=OFF", "-DFAT_TEST_TRACE=OFF",
         "-DSDKCONFIG=" + (build / "sdkconfig").as_posix(), "-DSDKCONFIG_DEFAULTS=" + defaults.as_posix()],
        cwd=directory, env=env, log=directory / "configure.log")
    run([args.cmake, "--build", build, "--parallel", "6"], cwd=directory, env=env,
        log=directory / "build.log", timeout=600)
    manifest = json.loads((build / "flasher_args.json").read_text(encoding="utf-8"))
    if any(int(offset, 0) == STORAGE_OFFSET for offset in manifest["flash_files"]):
        raise RuntimeError("An unseeded configuration unexpectedly includes a FAT image in its flash manifest")
    flash = directory / "owned-qemu-flash.bin"
    run([args.sdk_python, "-m", "esptool", "--chip=esp32s3", "merge-bin",
         "--output=" + str(flash), "--pad-to-size=2MB", "@flash_args"],
        cwd=build, env=env, log=directory / "merge.log")
    efuse = directory / "owned-qemu-efuse.bin"
    run([args.sdk_python, "-c",
         "import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); "
         "from idf_py_actions.qemu_ext import QEMU_TARGETS; "
         "Path(sys.argv[2]).write_bytes(QEMU_TARGETS['esp32s3'].default_efuse)",
         args.sdk / "tools", efuse], cwd=directory, env=env, log=directory / "efuse-generation.log")
    symbols = elf_symbols(args, env, directory, build, "configured")
    if symbols.get("__wrap_app_main") != "W" or "espos_fat_storage_startup" not in symbols:
        raise RuntimeError("Configured SDK application did not retain the generated weak startup wrapper")
    command = qemu_command(args, flash, efuse)
    transcript = boot(command, env, directory / "lifecycle-qemu.log", "FAT_STORAGE_REBOOT_PASS", timeout=args.timeout)
    for marker in ("FAT_STORAGE_BLANK_REJECTED", "FAT_STORAGE_INITIAL_PASS", "FAT_STORAGE_REBOOT_PASS"):
        if marker not in transcript:
            raise RuntimeError(f"Missing flash lifecycle evidence: {marker}")
    if "formatting disabled" not in transcript or transcript.index("formatting disabled") > transcript.index("FAT_STORAGE_APPLICATION_ENTERED"):
        raise RuntimeError("Blank-media startup did not log its nonformatting failure before app_main")
    if "FAT_STORAGE_AUTOMOUNT_READY" not in transcript or transcript.count("FAT_STORAGE_APPLICATION_ENTERED") < 2:
        raise RuntimeError("Reboot did not automatically mount persistent files before application code")
    print("PASS QEMU: startup blank failure continues, explicit test format, stdio, automatic reboot mount", flush=True)
    digest = lambda: hashlib.sha256(flash.read_bytes()[STORAGE_OFFSET:STORAGE_OFFSET + STORAGE_BYTES]).hexdigest()
    before = digest()
    wrong_csv = directory / "mismatch.csv"
    wrong_bin = directory / "mismatch.bin"
    wrong_csv.write_text(partition_csv(STORAGE_BYTES // 2), encoding="utf-8")
    run([args.sdk_python, args.sdk / "components/partition_table/gen_esp32part.py", wrong_csv, wrong_bin],
        cwd=directory, env=env, log=directory / "mismatch-generation.log")
    with flash.open("r+b") as image:
        image.seek(0x8000)
        image.write(wrong_bin.read_bytes())
    mismatch_transcript = boot(command, env, directory / "mismatch-qemu.log", "FAT_STORAGE_MISMATCH_REJECTED", timeout=args.timeout)
    if "formatting disabled" not in mismatch_transcript or "ESP_ERR_INVALID_SIZE" not in mismatch_transcript:
        raise RuntimeError("Startup partition mismatch did not log the native error and continue to app_main")
    after = digest()
    if before != after:
        raise RuntimeError("Mismatched partition check modified the storage region")
    print("PASS QEMU: partition mismatch rejected before format; storage SHA-256 unchanged", flush=True)
    results["qemu"] = {"status": "passed", "blank_mount_rejected": True,
        "explicit_test_image_format": True, "stdio_remount_reboot_persistence": True,
        "mismatch_rejected_both_format_flags": True, "storage_sha256_before": before,
        "storage_sha256_after": after, "unseeded_flash_manifest_has_no_fat_image": True,
        "startup_failure_logs_before_application": True, "reboot_automatically_mounted": True,
        "generated_weak_wrapper_linked": True,
        "firmware_bytes": (build / "fat_storage_sdk.bin").stat().st_size}


def seeded_flash(args, env, results, *, trace=False):
    directory = args.build_root / "flash"
    project = directory / "project"
    build = directory / "build"
    if not (build / "build.ninja").is_file():
        raise RuntimeError("Run --mode qemu or --mode all before --mode seeded")
    content = directory / "seed content with spaces"
    (content / "CONFIG").mkdir(parents=True, exist_ok=True)
    (content / "SEED.TXT").write_text("This file was packed on the host, not created by firmware.\n", encoding="utf-8", newline="\n")
    (content / "CONFIG/Long file name.txt").write_text("Nested seed directory is present.\n", encoding="utf-8", newline="\n")
    document = configuration("internal_flash")
    document["fat_filesystem"]["content_directory"] = content.as_posix()
    component = generate(directory / "seeded", "esp32s3", document, env, args.sdk_python)
    hook = component.parent / "espos_fat_image.cmake"
    if not hook.is_file():
        raise RuntimeError("Generator did not create the configured FAT image CMake hook")
    shutil.copy2(FIXTURE / "CMakeLists.txt", project / "CMakeLists.txt")
    shutil.copytree(FIXTURE / "main", project / "main", dirs_exist_ok=True)
    # Match Project Creator's image-enabled defaults; reset the saved fixture
    # choice too, because SDKCONFIG takes precedence over sdkconfig.defaults.
    for config_path in (project / "sdkconfig.defaults", build / "sdkconfig"):
        lines = config_path.read_text(encoding="utf-8").splitlines()
        lines = [line for line in lines if not any("CONFIG_FATFS_LFN_" + choice in line
                 for choice in ("NONE", "HEAP", "STACK"))]
        config_path.write_text("\n".join(lines) + "\n# CONFIG_FATFS_LFN_NONE is not set\n"
            "CONFIG_FATFS_LFN_HEAP=y\n# CONFIG_FATFS_LFN_STACK is not set\n", encoding="utf-8")
    for path in (project / "sdkconfig.defaults", build / "sdkconfig"):
        trace_configuration(path, trace)
    prefix = "seeded-trace" if trace else "seeded"
    print("Building host-directory FAT image with generated native SDK hook" + (" and trace" if trace else "") + "...", flush=True)
    run([args.cmake, "-S", project, "-B", build,
         "-DFAT_TEST_GENERATED=" + component.parent.as_posix(), "-DFAT_TEST_SEEDED=ON",
         "-DFAT_TEST_UNCONFIGURED=OFF", "-DFAT_TEST_LIBRARY_ONLY=OFF",
         "-DFAT_TEST_TRACE=" + ("ON" if trace else "OFF")],
        cwd=directory, env=env, log=directory / (prefix + "-configure.log"))
    run([args.cmake, "--build", build, "--parallel", "6"], cwd=directory, env=env,
        log=directory / (prefix + "-build.log"), timeout=600)
    symbols = elf_symbols(args, env, directory, build, prefix)
    expected_type = "T" if trace else "W"
    if symbols.get("__wrap_app_main") != expected_type or "espos_fat_storage_startup" not in symbols:
        raise RuntimeError("FAT/trace SDK startup wrapper has incorrect strong/weak linkage")
    manifest = json.loads((build / "flasher_args.json").read_text(encoding="utf-8"))
    entries = [(offset, filename) for offset, filename in manifest["flash_files"].items()
               if int(offset, 0) == STORAGE_OFFSET]
    if len(entries) != 1:
        raise RuntimeError("Seeded FAT image is missing from the SDK flash manifest")
    offset, filename = entries[0]
    image = build / filename
    if image.stat().st_size != STORAGE_BYTES:
        raise RuntimeError("Seeded FAT image size differs from the exact configured partition")
    if f"{offset} {filename}" not in (build / "flash_args").read_text(encoding="utf-8"):
        raise RuntimeError("FAT image is absent from native SDK upload arguments")
    flash = directory / ("owned-qemu-" + prefix + "-flash.bin")
    run([args.sdk_python, "-m", "esptool", "--chip=esp32s3", "merge-bin",
         "--output=" + str(flash), "--pad-to-size=2MB", "@flash_args"],
        cwd=build, env=env, log=directory / (prefix + "-merge.log"))
    if flash.read_bytes()[STORAGE_OFFSET:STORAGE_OFFSET + STORAGE_BYTES] != image.read_bytes():
        raise RuntimeError("Merged upload image does not contain the generated FAT image at its partition offset")
    efuse = directory / "owned-qemu-efuse.bin"
    command = qemu_command(args, flash, efuse)
    transcript = boot(command, env, directory / (prefix + "-qemu.log"), "FAT_STORAGE_SEEDED_IMAGE_PASS", timeout=args.timeout)
    if "FAT_STORAGE_AUTOMOUNT_READY" not in transcript or "Mounted configured FAT filesystem" not in transcript:
        raise RuntimeError("SDK did not mount the uploaded image before application file access")
    if transcript.index("Mounted configured FAT filesystem") > transcript.index("FAT_STORAGE_APPLICATION_ENTERED"):
        raise RuntimeError("Application entered before configured FAT startup completed")
    # DEL is legal in a host filename, but invalid in the configured FAT source.
    # A file added after configure must fail before replacing the image.
    unsafe_name = content / ("BAD" + chr(127) + ".TXT")
    before_rejected_build = hashlib.sha256(image.read_bytes()).hexdigest()
    try:
        unsafe_name.write_text("This filename is invalid in the FAT content source.\n", encoding="utf-8")
        rejected = subprocess.run([str(args.cmake), "--build", str(build), "--parallel", "6"],
            cwd=directory, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, encoding="utf-8", errors="replace", timeout=120,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (directory / "seeded-invalid-new-file.log").write_text(rejected.stdout, encoding="utf-8")
        if rejected.returncode == 0 or "unsupported FAT filename" not in rejected.stdout:
            raise RuntimeError("New unsupported host filename was not rejected by the native build validation target")
        if hashlib.sha256(image.read_bytes()).hexdigest() != before_rejected_build:
            raise RuntimeError("Failed source validation replaced the previously generated FAT image")
    finally:
        unsafe_name.unlink(missing_ok=True)
    results["seeded_trace_image" if trace else "seeded_image"] = {"status": "passed", "image_bytes": image.stat().st_size,
        "image_sha256": hashlib.sha256(image.read_bytes()).hexdigest(), "manifest_offset": offset,
        "manifest_file": filename, "native_upload_manifest": True, "merged_flash_matches_image": True,
        "mount_without_format_reads_root_and_nested_seed_files": True,
        "source_directory_contains_spaces": True, "nested_filename_contains_spaces": True,
        "fatfs_long_filenames_heap": True,
        "mounted_before_app_main_without_application_mount": True,
        "trace_enabled": trace, "wrapper_symbol_type": expected_type,
        "new_unsupported_filename_blocks_build_before_replacing_image": True}
    print("PASS seeded QEMU: automatic pre-application mount, seed-file reads, source validation" + (", trace coexistence" if trace else ""), flush=True)


def unconfigured_flash(args, env, results):
    directory = args.build_root / "flash"
    project, build = directory / "project", directory / "build"
    if not (build / "build.ninja").is_file():
        raise RuntimeError("Run --mode qemu or --mode all before --mode unconfigured")
    shutil.copy2(FIXTURE / "CMakeLists.txt", project / "CMakeLists.txt")
    shutil.copytree(FIXTURE / "main", project / "main", dirs_exist_ok=True)
    for path in (project / "sdkconfig.defaults", build / "sdkconfig"):
        trace_configuration(path, False)
    results["unconfigured"] = []
    for enabled in (False, True):
        name = "library-only" if enabled else "disabled"
        run([args.cmake, "-S", project, "-B", build, "-DFAT_TEST_UNCONFIGURED=ON",
             "-DFAT_TEST_LIBRARY_ONLY=" + ("ON" if enabled else "OFF"), "-DFAT_TEST_TRACE=OFF"],
            cwd=directory, env=env, log=directory / (name + "-configure.log"))
        run([args.cmake, "--build", build, "--parallel", "6"], cwd=directory, env=env,
            log=directory / (name + "-build.log"), timeout=600)
        description = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
        components = set(description["build_components"])
        if "espos_fat_storage" in components or ("fat_filesystem" in components) != enabled:
            raise RuntimeError("Unconfigured FAT SDK graph enabled incorrect components")
        symbols = elf_symbols(args, env, directory, build, name)
        if "__wrap_app_main" in symbols or "espos_fat_storage_startup" in symbols:
            raise RuntimeError("Disabled or library-only SDK application retained an automatic FAT startup wrapper")
        flash = directory / ("owned-qemu-" + name + "-flash.bin")
        run([args.sdk_python, "-m", "esptool", "--chip=esp32s3", "merge-bin",
             "--output=" + str(flash), "--pad-to-size=2MB", "@flash_args"],
            cwd=build, env=env, log=directory / (name + "-merge.log"))
        transcript = boot(qemu_command(args, flash, directory / "owned-qemu-efuse.bin"), env,
            directory / (name + "-qemu.log"), "FAT_STORAGE_UNCONFIGURED_APPLICATION_PASS", timeout=args.timeout)
        if "configured FAT filesystem" in transcript:
            raise RuntimeError("Unconfigured SDK application attempted an automatic FAT mount")
        results["unconfigured"].append({"case": name, "status": "passed",
            "application_entered": True, "startup_wrapper_absent": True,
            "fat_library_selected": enabled})
        print("PASS QEMU: " + name + " keeps application entry and no automatic mount", flush=True)


def unconfigured_graph(args, env, results):
    """SDK graph proof without repeating a full firmware/boot build."""
    directory = args.build_root / "unconfigured-graph"
    project, build = directory / "project", directory / "build"
    project.mkdir(parents=True, exist_ok=True)
    shutil.copy2(FIXTURE / "CMakeLists.txt", project / "CMakeLists.txt")
    shutil.copytree(FIXTURE / "main", project / "main", dirs_exist_ok=True)
    defaults = project / "sdkconfig.defaults"
    defaults.write_text("CONFIG_ESPTOOLPY_FLASHSIZE_2MB=y\n", encoding="utf-8")
    results["unconfigured_graph"] = []
    for enabled in (False, True):
        name = "library-only" if enabled else "disabled"
        run([args.cmake, "-S", project, "-B", build, "-G", "Ninja", "-DIDF_TARGET=esp32s3",
             "-DPYTHON=" + str(args.sdk_python), "-DESPOS_ROOT=" + ESPOS.as_posix(),
             "-DFAT_TEST_UNCONFIGURED=ON", "-DFAT_TEST_LIBRARY_ONLY=" + ("ON" if enabled else "OFF"),
             "-DFAT_TEST_TRACE=OFF", "-DCCACHE_ENABLE=0",
             "-DSDKCONFIG=" + (build / "sdkconfig").as_posix(), "-DSDKCONFIG_DEFAULTS=" + defaults.as_posix()],
            cwd=directory, env=env, log=directory / (name + "-configure.log"))
        description = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
        components = set(description["build_components"])
        if "espos_fat_storage" in components or ("fat_filesystem" in components) != enabled:
            raise RuntimeError("Unconfigured SDK component graph selected incorrect FAT components")
        ninja = (build / "build.ninja").read_text(encoding="utf-8")
        if "--wrap=app_main" in ninja or "espos_fat_startup.cpp" in ninja:
            raise RuntimeError("Unconfigured SDK link plan retained FAT startup code")
        results["unconfigured_graph"].append({"case": name, "status": "passed",
            "configured_only": True, "fat_library_selected": enabled,
            "startup_component_absent": True, "app_main_wrap_link_flag_absent": True})
        print("PASS SDK graph: " + name + " has no startup component or app_main wrapper", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("all", "compile", "qemu", "seeded", "trace", "unconfigured", "unconfigured-graph"), default="all")
    parser.add_argument("--sdk", type=Path, default=Path("C:/esp/v6.1/esp-idf"))
    parser.add_argument("--tools", type=Path, default=Path("C:/Espressif"))
    parser.add_argument("--sdk-python", type=Path, default=Path("C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe"))
    parser.add_argument("--cmake", type=Path, default=Path("E:/Program Files/CMake/bin/cmake.exe"))
    parser.add_argument("--qemu", type=Path, default=ESPOS / "tools/qemu/windows-x64/qemu/bin/qemu-system-xtensa.exe")
    parser.add_argument("--s3-sdk-build", type=Path, default=ESPOS / "build/fat-filesystem-esp32s3")
    parser.add_argument("--p4-sdk-build", type=Path, default=ESPOS / "build/fat-filesystem-esp32p4")
    parser.add_argument("--build-root", type=Path, default=ESPOS / "build/fat-autostart-sdk")
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    args.build_root = args.build_root.resolve()
    if not args.build_root.is_relative_to((ESPOS / "build").resolve()):
        parser.error("test outputs must stay under ESPOS/build")
    args.build_root.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env.update(IDF_PATH=str(args.sdk), IDF_TOOLS_PATH=str(args.tools),
        IDF_PYTHON_ENV_PATH=str(args.sdk_python.parent.parent), PYTHONNOUSERSITE="1")
    tool_bins = [args.cmake.parent, args.sdk_python.parent]
    for tool in ("xtensa-esp-elf", "riscv32-esp-elf", "ninja"):
        tool_bins.extend(path.parent for path in (args.tools / "tools" / tool).rglob("*.exe")
                         if path.name in ("ninja.exe", "xtensa-esp32s3-elf-gcc.exe", "riscv32-esp-elf-gcc.exe"))
    env["PATH"] = os.pathsep.join(dict.fromkeys(map(str, tool_bins))) + os.pathsep + env.get("PATH", "")
    prior = args.build_root / "results.json"
    results = json.loads(prior.read_text(encoding="utf-8")) if args.mode != "all" and prior.is_file() else {}
    results.update(status="failed", sdk=str(args.sdk))
    if args.mode in ("all", "compile"):
        results["native_compile"] = []
    try:
        if args.mode in ("all", "compile"):
            compile_matrix(args, env, results)
        if args.mode in ("all", "qemu"):
            qemu_flash(args, env, results)
        if args.mode in ("all", "seeded"):
            seeded_flash(args, env, results)
        if args.mode in ("all", "unconfigured"):
            unconfigured_flash(args, env, results)
        if args.mode in ("all", "trace"):
            seeded_flash(args, env, results, trace=True)
        if args.mode == "unconfigured-graph":
            unconfigured_graph(args, env, results)
        results["status"] = "passed"
    finally:
        (args.build_root / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("Evidence: " + str(args.build_root / "results.json"), flush=True)


if __name__ == "__main__":
    main()
