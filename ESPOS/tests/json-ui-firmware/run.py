"""Build the actual firmware UI JSON contracts and verify them in ESP32-S3 QEMU."""
import argparse
import importlib.util
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--no-psram", action="store_true")
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--compat-project", type=Path,
        help="Existing generated project.pb to read as an additional PSRAM-only compatibility fixture")
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    project = Path(__file__).resolve().parent
    espos = project.parents[1]
    suffix = "-no-psram" if args.no_psram else ""
    build = (args.build_dir or espos.parent / "build" / f"json-ui-sdk-contract{suffix}").resolve()
    build.mkdir(parents=True, exist_ok=True)
    if args.compat_project and (args.no_psram or not args.compat_project.is_file()):
        parser.error("--compat-project requires an existing project.pb and PSRAM enabled")
    if not args.no_build:
        defaults = str(project / "sdkconfig.defaults") + ";" + str(project / (
            "sdkconfig.no-psram" if args.no_psram else "sdkconfig.psram"))
        subprocess.run([sys.executable, str(Path(os.environ["IDF_PATH"]) / "tools/idf.py"),
            "-C", str(project), "-B", str(build), "-DIDF_TARGET=esp32s3",
            f"-DSDKCONFIG={build / 'sdkconfig'}", f"-DSDKCONFIG_DEFAULTS={defaults}",
            f"-DJSON_UI_COMPAT_PROJECT={args.compat_project.resolve() if args.compat_project else ''}", "build"], check=True)
    runner_path = espos / "tools/qemu/run.py"
    spec = importlib.util.spec_from_file_location("espos_json_ui_qemu", runner_path)
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    flash, efuse = runner.make_flash(build, build, False)
    runtime = runner_path.parent / "windows-x64/qemu"
    qemu = runtime / "bin/qemu-system-xtensa.exe"
    if not qemu.is_file():
        raise FileNotFoundError(f"Bundled QEMU not installed: {qemu}")
    command = [str(qemu), "-L", str(runtime / "share/qemu"), "-M", "esp32s3", "-m", "32M",
        "-drive", f"file={flash},if=mtd,format=raw",
        "-drive", f"file={efuse},if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio"]
    flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
    process = subprocess.Popen(command, cwd=project, stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, creationflags=flags)
    received = queue.Queue()
    lines = []

    def read_output():
        for line in iter(process.stdout.readline, b""):
            received.put(line)
        received.put(None)

    reader = threading.Thread(target=read_output, daemon=True)
    reader.start()
    completed = False
    deadline = time.monotonic() + args.timeout
    failed_markers = (b"JSON_UI_FIRMWARE_FAILED", b"assert failed", b"Guru Meditation", b"abort() was called")
    try:
        while time.monotonic() < deadline:
            try:
                line = received.get(timeout=0.2)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            if b"JSON_UI_FIRMWARE_DONE" in line:
                completed = True
                break
            if any(marker in line for marker in failed_markers):
                break
    finally:
        # Stop only this verifier's child; other QEMU sessions are untouched.
        runner.stop_process(process)
        reader.join(timeout=2)
        while not received.empty():
            line = received.get_nowait()
            if line is not None:
                lines.append(line)
        process.stdout.close()
    data = b"".join(lines)
    (build / "qemu.log").write_bytes(data)
    output = data.decode("utf-8", errors="replace")
    for line in output.splitlines():
        if "JSON_UI_" in line:
            print(line)
    expected_external = 0 if args.no_psram else 1
    if (not completed or f"JSON_UI_FIRMWARE_DONE external={expected_external}" not in output
            or any(marker.decode() in output for marker in failed_markers)):
        raise RuntimeError(output[-16000:])
    print(f"JSON_UI_QEMU_VERIFIED external={expected_external} owned_process_stopped={process.poll() is not None}")


if __name__ == "__main__":
    run()
