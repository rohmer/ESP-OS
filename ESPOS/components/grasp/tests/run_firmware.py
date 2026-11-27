"""Build isolated Grasp SDK contracts and optionally verify them in bundled QEMU."""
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
    parser.add_argument("--target", choices=("esp32s3", "esp32p4"), default="esp32s3")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--no-psram", action="store_true")
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    project = tests / "firmware"
    espos = tests.parents[2]
    suffix = "-no-psram" if args.no_psram else ""
    build = (args.build_dir or espos / "build" / f"grasp-qa-{args.target}{suffix}").resolve()
    build.mkdir(parents=True, exist_ok=True)
    idf = Path(os.environ["IDF_PATH"]) / "tools/idf.py"
    defaults = str(project / "sdkconfig.defaults")
    target_defaults = project / f"sdkconfig.defaults.{args.target}"
    if target_defaults.is_file():
        defaults += ";" + str(target_defaults)
    # The negative case must override the positive test-board settings last.
    if args.no_psram:
        defaults += ";" + str(project / "sdkconfig.no-psram")
    command = [sys.executable, str(idf), "-C", str(project), "-B", str(build),
        f"-DIDF_TARGET={args.target}", f"-DSDKCONFIG={build / 'sdkconfig'}",
        f"-DSDKCONFIG_DEFAULTS={defaults}", "build"]
    subprocess.run(command, check=True)
    if args.build_only:
        print(f"GRASP_BUILD_VERIFIED target={args.target} build={build}")
        return
    if args.target != "esp32s3":
        parser.error("Bundled firmware runtime verification currently supports esp32s3; use --build-only for P4")
    runner_path = espos / "tools/qemu/run.py"
    spec = importlib.util.spec_from_file_location("espos_qemu", runner_path)
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    # Treat this isolated build tree as the emulator image workspace so the
    # normal runner's containment check also permits out-of-source builds.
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
    try:
        while time.monotonic() < deadline:
            try:
                line = received.get(timeout=0.2)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            if b"GRASP_FIRMWARE_DONE" in line:
                completed = True
                break
            if any(marker in line for marker in (b"GRASP_FIRMWARE_FAILED", b"assert failed", b"Guru Meditation")):
                break
    finally:
        # Only this owned child is stopped; other running emulator sessions are untouched.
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
        if "GRASP_" in line:
            print(line)
    expected_external = 0 if args.no_psram else 1
    if not completed or f"GRASP_MEMORY_OK external={expected_external}" not in output:
        raise RuntimeError(output[-12000:])
    if any(marker in output for marker in ("GRASP_FIRMWARE_FAILED", "assert failed", "Guru Meditation")):
        raise RuntimeError(output[-12000:])
    print(f"GRASP_QEMU_VERIFIED target={args.target} external={expected_external} owned_process_stopped={process.poll() is not None}")


if __name__ == "__main__":
    run()
