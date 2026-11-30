"""Build the real ESP-OS startup graph and optionally verify it in owned S3 QEMU.

Each build uses a small wrapper that includes the current production root
CMakeLists.txt and actual components/main sources, never a copied application or
fake service implementation. Per-case wrapper, sdkconfig and dependency lock
stay in the build directory. The SDK retains its ordinary ignored managed-
component download cache; no application configuration or source is rewritten.
"""
import argparse
from contextlib import contextmanager
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import queue
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib

CASES = {
    "minimal": ("minimal.yaml", "esp32s3", False),
    "full": ("full.yaml", "esp32s3", False),
    "full-ui": ("full-ui.yaml", "esp32s3", True),
    "p4-ui": ("full-ui.yaml", "esp32p4", False),
    "wifi": ("wifi.yaml", "esp32s3", False),
    "trace": ("trace.yaml", "esp32s3", False),
    "fat": ("fat.yaml", "esp32s3", False),
    "fat-empty": ("fat-empty.yaml", "esp32s3", False),
    "full-ui-fat-empty": ("full-ui-fat-empty.yaml", "esp32s3", True),
    "full-ui-branded": ("full-ui-branded.yaml", "esp32s3", True),
    "full-ui-branded-fat-empty": ("full-ui-branded-fat-empty.yaml", "esp32s3", True),
    "p4-ui-branded": ("full-ui-branded.yaml", "esp32p4", False),
}
BUILD_ONLY_CASES = ("p4-ui", "p4-ui-branded", "wifi")
EXPECTED_FAILURE_CASES = ("fat-empty", "full-ui-fat-empty", "full-ui-branded-fat-empty")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def positive_integer(value):
    try:
        result = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("must be a positive integer") from error
    if result <= 0:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return result


@contextmanager
def sdk_build_lock(path):
    """Serialize SDK cache pruning and builds that still consume that cache."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a+b") as stream:
        stream.seek(0, 2)
        if not stream.tell():
            stream.write(b"\0")
            stream.flush()
        waiting = False
        deadline = time.monotonic() + 1800
        while True:
            stream.seek(0)
            try:
                if os.name == "nt":
                    import msvcrt
                    msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise RuntimeError("Timed out waiting for the checkout's SDK component cache")
                if not waiting:
                    print("Waiting for the checkout's shared SDK component cache...", flush=True)
                    waiting = True
                time.sleep(0.2)
        try:
            yield
        finally:
            stream.seek(0)
            if os.name == "nt":
                msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                fcntl.flock(stream.fileno(), fcntl.LOCK_UN)


def local_lvgl(espos):
    source = espos / "tools/LVGL_UI_Creator/3rdParty/LVGL/lvgl"
    if all((source / part).is_dir() for part in ("examples", "demos")):
        return source
    # The editor's vendor snapshot keeps the real LVGL sources but omits demos.
    # Its IDF component still unconditionally lists these two include dirs.
    # Preserve source bytes in a build-only copy and supply empty directory
    # scaffolding with examples/demos disabled; never modify vendor sources.
    # IDF derives the component name from the directory's final segment.
    destination = espos.parent / "build/startup-lvgl-source/lvgl"
    if not destination.exists():
        shutil.copytree(source, destination, ignore=shutil.ignore_patterns(".git", "build", "__pycache__"))
    for part in ("examples", "demos"):
        (destination / part).mkdir(exist_ok=True)
    return destination


def png_from_ppm(source, destination):
    """Losslessly package QEMU's RGB PPM screenshot as PNG using the stdlib."""
    data = source.read_bytes()
    header = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    if not header:
        raise ValueError("QEMU did not produce an 8-bit RGB PPM screenshot")
    width, height = map(int, header.groups())
    pixels = data[header.end():]
    if len(pixels) != width * height * 3:
        raise ValueError("QEMU screenshot has incomplete RGB pixels")
    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))
    rows = b"".join(b"\0" + pixels[offset:offset + width * 3]
                    for offset in range(0, len(pixels), width * 3))
    destination.write_bytes(b"\x89PNG\r\n\x1a\n" +
        chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
        chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    colors = len(set(pixels[offset:offset + 3] for offset in range(0, len(pixels), 3)))
    return {"width": width, "height": height, "distinct_colors": colors,
            "png": str(destination), "png_sha256": sha(destination)}


def qemu_contract(espos, build, case, timeout, explicit_qemu, capture_boot=False):
    if case in BUILD_ONLY_CASES:
        raise ValueError("This case is build-only; its hardware is not emulated")
    specification = importlib.util.spec_from_file_location("espos_startup_qemu", espos / "tools/qemu/run.py")
    runner = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(runner)
    flash, efuse = runner.make_flash(build, build, False)
    bundled = espos / "tools/qemu/windows-x64/qemu"
    executable = explicit_qemu or (bundled / "bin/qemu-system-xtensa.exe" if os.name == "nt"
                                   else Path(shutil.which("qemu-system-xtensa") or "qemu-system-xtensa"))
    command = [str(executable)]
    if os.name == "nt" and executable.resolve() == (bundled / "bin/qemu-system-xtensa.exe").resolve():
        command += ["-L", str(bundled / "share/qemu")]
    settings = (build / "sdkconfig").read_text(encoding="utf-8")
    command += ["-M", "esp32s3", "-m", "16M" if "CONFIG_SPIRAM=y" in settings else "32M",
        "-drive", "file=" + str(flash).replace(",", ",,") + ",if=mtd,format=raw",
        "-drive", "file=" + str(efuse).replace(",", ",,") + ",if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio"]
    ui_case = CASES[case][2]
    qmp_port = None
    if capture_boot:
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0))
            qmp_port = reservation.getsockname()[1]
        command += ["-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off"]
    if "CONFIG_SPIRAM_MODE_OCT=y" in settings:
        command += ["-global", "driver=ssi_psram,property=is_octal,value=true"]
    child = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
    pending = queue.Queue()
    lines = []
    def receive():
        for line in iter(child.stdout.readline, b""):
            pending.put(line)
        pending.put(None)
    reader = threading.Thread(target=receive, daemon=True)
    reader.start()
    terminal = None
    boot_ready = False
    boot_done = False
    boot_error = False
    screenshots = []
    qmp = None
    next_frame = 0.0
    scheduled_capture = None
    terminal_since = None
    capture_directory = build / "boot-screenshots"
    if capture_boot:
        capture_directory.mkdir(exist_ok=True)
    def capture(label):
        ppm = capture_directory / (label + ".ppm")
        qmp.execute("screendump", {"filename": str(ppm), "format": "ppm"})
        result = png_from_ppm(ppm, capture_directory / (label + ".png"))
        result["label"] = label
        result["serial_lines"] = len(lines)
        screenshots.append(result)
        if result["width"] != 800 or result["height"] != 480 or result["distinct_colors"] < 5:
            raise RuntimeError("Expected a rendered 800x480 graphical boot frame")
    deadline = time.monotonic() + timeout
    try:
        if capture_boot:
            qmp = runner.QmpClient(runner.connect_local(qmp_port, child))
        while time.monotonic() < deadline:
            now = time.monotonic()
            if capture_boot and now >= next_frame:
                # Publishing/reading QEMU's surface also acknowledges the
                # virtual RGB panel's frame handshake without a visible window.
                try:
                    qmp.execute("screendump", {"filename": str(capture_directory / "current.ppm"), "format": "ppm"})
                except ValueError:
                    if boot_ready:
                        raise
                next_frame = now + 0.05
            if scheduled_capture and now >= scheduled_capture[0]:
                capture(scheduled_capture[1])
                scheduled_capture = None
            if terminal == "failed" and (not ui_case or (terminal_since and now - terminal_since > 0.3)):
                if capture_boot:
                    capture("failed")
                break
            if terminal == "ready" and (not ui_case or boot_done):
                if capture_boot:
                    capture("application")
                break
            try:
                line = pending.get(timeout=0.02 if capture_boot else 0.2)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            if b"ESP_OS_BOOT_SCREEN_READY" in line:
                boot_ready = True
                if capture_boot:
                    capture("boot")
            if b"BOOT_VISUAL_HOLD" in line and capture_boot:
                scheduled_capture = (time.monotonic() + 0.3, "progress")
            if b"ESP_OS_BOOT_SCREEN_DONE" in line:
                boot_done = True
            if b"ESP_OS_BOOT_ERROR" in line:
                boot_error = True
            if b"ESP_OS_READY:" in line:
                terminal = "ready"
            if b"ESP_OS_STARTUP_FAILED:" in line:
                terminal = "failed"
                terminal_since = time.monotonic()
            if any(x in line for x in (b"assert failed", b"Guru Meditation", b"stack overflow")):
                terminal = "panic"
                break
    finally:
        if qmp:
            qmp.close()
        runner.stop_process(child)
        reader.join(timeout=2)
        while not pending.empty():
            line = pending.get_nowait()
            if line is not None:
                lines.append(line)
        child.stdout.close()
        # Preserve the transcript even when frame validation itself raises.
        (build / "qemu.log").write_bytes(b"".join(lines))
    output = b"".join(lines)
    text = output.decode("utf-8", errors="replace")
    for line in text.splitlines():
        if any(marker in line for marker in ("ESP_OS_", "ESPOS_CRON_", "ESP_QEMU_", "fat_storage")):
            print(line, flush=True)
    expected = "failed" if case in EXPECTED_FAILURE_CASES else "ready"
    if terminal != expected:
        raise RuntimeError(f"Expected {expected}, observed {terminal}:\n{text[-15000:]}")
    nodes = [n.removesuffix(".ready") for n in re.findall(r"ESP_OS_SERVICE_READY: ([A-Za-z0-9_.]+)", text)]
    requirements = ["sdk", "cron", "application"]
    if case in ("full", "full-ui", "full-ui-branded"):
        requirements += ["drivers", "trie"]
    if ui_case:
        requirements += ["display"]
        if expected == "ready":
            requirements += ["ui"]
    if case == "trace":
        requirements += ["trace.capture", "trace.stream"]
    if case == "fat":
        requirements += ["storage"]
    if case in EXPECTED_FAILURE_CASES:
        if "application" in nodes or "ESP_OS_READY:" in text:
            raise RuntimeError("Failed storage incorrectly released application readiness")
        requirements = ["sdk", "cron"]
        if ui_case:
            requirements += ["display"]
    if not all(node in nodes for node in requirements):
        raise RuntimeError(f"Missing real startup readiness events; nodes={nodes}")
    def before(a, b):
        if a in nodes and b in nodes and nodes.index(a) >= nodes.index(b):
            raise RuntimeError(f"Dependency order violated: {a} must precede {b}; nodes={nodes}")
    for node in requirements:
        if node != "sdk":
            before("sdk", node)
        if node != "application":
            before(node, "application")
    for a, b in [("sdk", "cron"), ("cron", "storage"), ("storage", "application"),
                 ("drivers", "trie"), ("trie", "ui"), ("ui", "application"),
                 ("trace.capture", "trace.stream"), ("trace.stream", "application")]:
        before(a, b)
    if ui_case:
        for node in nodes:
            if node not in ("sdk", "display"):
                before("display", node)
        if not boot_ready:
            raise RuntimeError("The graphical boot screen never reached its first rendered frame")
        if expected == "ready" and not boot_done:
            raise RuntimeError("The graphical boot screen never handed over to the application")
        if expected == "failed" and boot_done:
            raise RuntimeError("A failed startup incorrectly dismissed its boot error screen")
        progress = [(int(percent), message) for percent, message in
                    re.findall(r"ESP_OS_BOOT_PROGRESS: (\d+) ([^\r\n]+)", text)]
        if not progress or any(percent > 100 for percent, _ in progress):
            raise RuntimeError("Missing or invalid graphical boot progress")
        if any(current[0] < previous[0] for previous, current in zip(progress, progress[1:])):
            raise RuntimeError("Graphical boot progress moved backwards")
        if expected == "ready" and progress[-1] != (100, "Startup complete"):
            raise RuntimeError("Successful startup did not finish at 100 percent")
        if expected == "failed" and any(percent == 100 for percent, _ in progress):
            raise RuntimeError("Failed startup incorrectly reached 100 percent")
        if capture_boot and expected == "ready" and not any(frame["label"] == "progress" for frame in screenshots):
            raise RuntimeError("The isolated visual hold did not produce an intermediate progress frame")
        first_frame = text.index("ESP_OS_BOOT_SCREEN_READY")
        for node in nodes:
            if node not in ("sdk", "display") and first_frame > text.index("ESP_OS_SERVICE_READY: " + node + ".ready"):
                raise RuntimeError("A service became ready before the first graphical boot frame")
    if ui_case and expected == "ready" and "ESP_QEMU_KEYBOARD_READY:" not in text:
        raise RuntimeError("LVGL keyboard task never reached real UI readiness")
    result = {"terminal": terminal, "services_ready": nodes, "owned_process_stopped": child.poll() is not None,
              "log": str(build / "qemu.log"), "log_sha256": sha(build / "qemu.log")}
    if ui_case:
        result.update(boot_screen_ready=boot_ready, boot_screen_done=boot_done,
                      boot_error_rendered=boot_error, progress=progress, screenshots=screenshots,
                      test_only_visual_hold=capture_boot)
    print("STARTUP_QEMU_VERIFIED", case, json.dumps(result), flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=CASES, default="minimal")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--qemu", action="store_true")
    parser.add_argument("--qemu-executable", type=Path)
    parser.add_argument("--timeout", type=float, default=45)
    parser.add_argument("--capture-boot", action="store_true",
                        help="Capture real QEMU boot/progress/handover PNGs; adds only a test readiness hold")
    parser.add_argument("--main-stack-bytes", type=positive_integer, default=0,
                        help="Override the SDK main-task stack; omitted uses the SDK's real default")
    args = parser.parse_args()
    if args.jobs < 1 or args.timeout <= 0:
        parser.error("jobs/timeout must be positive")
    if args.qemu and args.case in BUILD_ONLY_CASES:
        parser.error("P4 and Wi-Fi cases are compile/link checks, not QEMU hardware tests")
    if args.capture_boot and (not args.qemu or not CASES[args.case][2]):
        parser.error("--capture-boot requires a graphical QEMU case")
    tests = Path(__file__).resolve().parent
    espos = tests.parents[1]
    filename, target, qemu_ui = CASES[args.case]
    build = (args.build_dir or espos.parent / "build" / ("startup-sdk-" + args.case)).resolve()
    project = build / "project"
    project.mkdir(parents=True, exist_ok=True)
    fixture = tests / "fixtures" / filename
    sdkconfig = build / "sdkconfig"
    defaults = project / "sdkconfig.defaults"
    if not args.no_build:
        cmake = ("cmake_minimum_required(VERSION 3.22)\n"
                 "# Prevent CMake from inserting an implicit host project before the included SDK project.\n"
                 "if(FALSE)\n  project(ESPOS)\nendif()\n"
                 f'list(APPEND EXTRA_COMPONENT_DIRS "{espos.as_posix()}/components" "{espos.as_posix()}/main")\n'
                 f'include("{espos.as_posix()}/CMakeLists.txt")\n')
        (project / "CMakeLists.txt").write_bytes(cmake.encode())
        # The SDK project macro binds PROJECT_DIR to the included production
        # CMake file. Redirect its supported lock property before dependency
        # solving, so different targets never rewrite the source lockfile.
        hook = project / "sdk-test-project.cmake"
        hook_text = ('if(COMMAND idf_build_set_property)\n'
                          f'  idf_build_set_property(DEPENDENCIES_LOCK "{build.as_posix()}/dependencies.lock")\n'
                          'endif()\n')
        if args.capture_boot:
            hook_text += ('function(espos_add_boot_visual_hold)\n'
                          '  idf_component_get_property(boot_main main COMPONENT_LIB)\n'
                          f'  target_sources(${{boot_main}} PRIVATE "{(tests / "fixtures/boot_visual_hold.cpp").as_posix()}")\n'
                          '  target_link_options(${boot_main} INTERFACE "-Wl,-u,espos_boot_visual_fixture")\n'
                          'endfunction()\n'
                          'cmake_language(DEFER CALL espos_add_boot_visual_hold)\n')
        hook.write_bytes(hook_text.encode())
        settings = ["CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y",
            "CONFIG_PARTITION_TABLE_CUSTOM=y", f'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="{(tests / "fixtures/partitions.csv").as_posix()}"',
            "CONFIG_COMPILER_OPTIMIZATION_SIZE=y", "CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION=y",
            "# CONFIG_ESP_INT_WDT is not set", "# CONFIG_ESP_TASK_WDT_EN is not set"]
        if args.main_stack_bytes:
            settings.append(f"CONFIG_ESP_MAIN_TASK_STACK_SIZE={args.main_stack_bytes}")
        if qemu_ui:
            settings += ["CONFIG_SPIRAM=y", "CONFIG_SPIRAM_MODE_QUAD=y", "CONFIG_SPIRAM_SPEED_80M=y",
                         "CONFIG_SPIRAM_USE_MALLOC=y", "# CONFIG_SPIRAM_MEMTEST is not set",
                         "CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=32768", "CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384"]
        if qemu_ui or target == "esp32p4":
            settings += ["# CONFIG_LV_BUILD_EXAMPLES is not set", "# CONFIG_LV_BUILD_DEMOS is not set"]
        if args.case == "fat" or args.case in EXPECTED_FAILURE_CASES:
            settings += ["CONFIG_FATFS_SECTOR_4096=y", "CONFIG_WL_SECTOR_SIZE_4096=y"]
        if target == "esp32p4":
            settings += ["CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y", "CONFIG_ESP32P4_REV_MIN_100=y",
                         "CONFIG_SPIRAM=y", "CONFIG_SPIRAM_MODE_HEX=y", "CONFIG_SPIRAM_SPEED_80M=y", "CONFIG_SPIRAM_USE_MALLOC=y"]
        defaults.write_bytes(("\n".join(settings) + "\n").encode())
        idf = Path(os.environ["IDF_PATH"]) / "tools/idf.py"
        with sdk_build_lock(espos.parent / "build/.startup-sdk.lock"):
            subprocess.run([sys.executable, str(idf), "-C", str(project), "-B", str(build),
                "-DIDF_TARGET=" + target, "-DSDKCONFIG=" + str(sdkconfig), "-DSDKCONFIG_DEFAULTS=" + str(defaults),
                "-DESPOS_CONFIG=" + str(fixture), "-DFETCHCONTENT_SOURCE_DIR_LVGL=" + str(local_lvgl(espos) if qemu_ui or target == "esp32p4" else espos / "tools/LVGL_UI_Creator/3rdParty/LVGL/lvgl"),
                "-DCMAKE_PROJECT_ESPOS_INCLUDE=" + str(hook),
                "-DESPOS_QEMU_DISPLAY=" + ("ON" if qemu_ui else "OFF"), "reconfigure"], check=True)
            subprocess.run(["cmake", "--build", str(build), "--parallel", str(args.jobs)], check=True)
    executable = build / "ESPOS.elf"
    binary = build / "ESPOS.bin"
    report = {"case": args.case, "target": target, "actual_root_cmake": str(espos / "CMakeLists.txt"),
              "fixture": str(fixture), "fixture_sha256": sha(fixture), "sdkconfig_sha256": sha(sdkconfig),
              "binary_bytes": binary.stat().st_size, "binary_sha256": sha(binary), "elf_sha256": sha(executable)}
    main_stack = re.search(r"^CONFIG_ESP_MAIN_TASK_STACK_SIZE=(\d+)$", sdkconfig.read_text(encoding="utf-8"), re.MULTILINE)
    if not main_stack:
        raise RuntimeError("The built SDK configuration has no main-task stack size")
    report["main_stack_bytes"] = int(main_stack.group(1))
    report["requested_main_stack_bytes"] = args.main_stack_bytes or None
    sources = [espos / path for path in ("CMakeLists.txt", "main/CMakeLists.txt", "Keyboard/CMakeLists.txt",
               "tools/python/espos_config.py", "tools/python/boot_screen_assets.py")]
    sources += list((espos / "main").glob("*.cpp")) + list((espos / "main").glob("*.h"))
    sources += [espos / path for path in (
        "components/aspect/src/Aspect.cpp", "components/aspect/include/Aspect.h",
        "components/cron_scheduler/src/CronStartup.cpp", "components/espos_trace/src/trace_capture.c",
        "components/Configuration/ConfiguredDrivers.cpp", "components/Configuration/ConfigurationRuntime.h",
        "Keyboard/QemuStartupEsp.cpp", "Keyboard/StartupEsp.cpp", "Keyboard/GeneratedUIStartup.cpp",
        "Keyboard/CrowPanelDisplayEsp.cpp", "Keyboard/QemuDisplayEsp.cpp",
        "Keyboard/include/espos_keyboard/DisplayPort.h", "Keyboard/include/espos_keyboard/Startup.h")]
    sources += list((espos / "Keyboard/include/espos_keyboard/detail").glob("*.h"))
    sources += [tests / "run_firmware.py"]
    if args.capture_boot:
        sources += [tests / "fixtures/boot_visual_hold.cpp"]
    report["source_snapshot_at_verification"] = {p.relative_to(espos).as_posix(): sha(p) for p in sources if p.is_file()}
    boot_header = build / "generated/espos_boot_screen.h"
    if boot_header.is_file():
        report["generated_boot_header"] = {"path": str(boot_header), "sha256": sha(boot_header),
                                           "bytes": boot_header.stat().st_size}
    if "branded" in args.case:
        logo = tests / "fixtures/branding-logo.png"
        report["test_logo"] = {"path": str(logo), "sha256": sha(logo), "bytes": logo.stat().st_size}
    if args.qemu:
        report["qemu"] = qemu_contract(espos, build, args.case, args.timeout, args.qemu_executable, args.capture_boot)
    (build / "startup-results.json").write_bytes((json.dumps(report, indent=2) + "\n").encode())
    print("STARTUP_BUILD_VERIFIED", args.case, target, "bytes=" + str(report["binary_bytes"]), flush=True)

if __name__ == "__main__":
    main()
