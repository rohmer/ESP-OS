"""Check a built minimal profile and optionally boot its real kernel in QEMU."""
from __future__ import annotations

import argparse
import importlib
import json
import os
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]


def verify(build: Path) -> dict:
    description = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
    components = set(description["build_components"])
    selections = (build / "generated/espos_components.cmake").read_text(encoding="utf-8")
    wifi = re.search(r"set\(ESPOS_USE_WIFI\s+(ON|OFF)\)", selections)
    wifi_enabled = bool(wifi and wifi.group(1) == "ON")
    network = {"esp_wifi", "esp_http_server", "esp_netif", "nvs_flash"}
    forbidden = {"lvgl", "Keyboard", "AdvancedKeyboard", "ngram_trie", "task_scheduler", "Configuration", "Drivers"}
    if wifi_enabled:
        if missing := network - components:
            raise RuntimeError(f"Selected Wi-Fi dependencies are missing: {sorted(missing)}")
    else:
        forbidden |= network
    if included := forbidden & components:
        raise RuntimeError(f"Optional services are in the minimal build: {sorted(included)}")
    if not {"main", "freertos"} <= components:
        raise RuntimeError("The application or kernel component is missing")
    vendor = (ROOT / "third_party/freertos").resolve()
    files = [Path(entry["file"]).resolve() for entry in json.loads(
        (build / "compile_commands.json").read_text(encoding="utf-8"))]
    for source in ("tasks.c", "queue.c", "list.c"):
        matches = [file for file in files if file.name == source and "freertos" in file.parts]
        if matches != [vendor / "FreeRTOS-Kernel" / source]:
            raise RuntimeError(f"Expected one bundled {source}, got {matches}")
    if not any(file == ROOT / "main/minimal.cpp" for file in files):
        raise RuntimeError("The minimal entry point was not compiled")
    if (ROOT / "main/OOBE_AP.cpp" in files) != wifi_enabled:
        raise RuntimeError("Wi-Fi provisioning source does not match wifi.enabled")
    config = Path(description["config_file"]).read_text(encoding="utf-8")
    for flag in ("FREERTOS_USE_TIMERS", "FREERTOS_USE_TRACE_FACILITY", "FREERTOS_GENERATE_RUN_TIME_STATS", "SPIRAM"):
        if f"CONFIG_{flag}=y" in config.splitlines():
            raise RuntimeError(f"Unexpected optional feature enabled: {flag}")
    if "CONFIG_FREERTOS_UNICORE=y" not in config.splitlines():
        raise RuntimeError("Expected the minimal single-core configuration")
    return {"status": "verified", "target": description["target"], "wifi_enabled": wifi_enabled,
            "component_count": len(components), "kernel_source": str(vendor),
            "firmware_bytes": (build / description["app_bin"]).stat().st_size}


def boot(build: Path, executable: Path, timeout: float) -> None:
    idf = Path(os.environ["IDF_PATH"])
    sys.path.insert(0, str(idf / "tools"))
    target = importlib.import_module("idf_py_actions.qemu_ext").QEMU_TARGETS["esp32s3"]
    flash = build / "qemu_flash.bin"
    subprocess.run([sys.executable, "-m", "esptool", "--chip=esp32s3", "merge-bin",
                    f"--output={flash}", "--pad-to-size=4MB", "@flash_args"], cwd=build, check=True)
    efuse = build / "qemu_efuse.bin"
    efuse.write_bytes(target.default_efuse)
    command = [str(executable), "-M", "esp32s3", "-m", "32M", "-drive",
               f"file={flash.as_posix()},if=mtd,format=raw", "-drive",
               f"file={efuse.as_posix()},if=none,format=raw,id=efuse", "-global",
               "driver=nvram.esp32s3.efuse,property=drive,value=efuse", "-global",
               "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
               "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio"]
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, encoding="utf-8", errors="replace",
                               creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    messages: queue.Queue[str] = queue.Queue()
    output = []
    def read():
        for line in process.stdout:
            messages.put(line)
    threading.Thread(target=read, daemon=True).start()
    passed = False
    deadline = time.monotonic() + timeout
    try:
        while time.monotonic() < deadline:
            try:
                line = messages.get(timeout=0.25)
            except queue.Empty:
                if process.poll() is not None:
                    break
                continue
            output.append(line)
            if any(marker in line for marker in ("Guru Meditation Error", "abort() was called", "Stack canary watchpoint")):
                break
            if "ESP_OS_READY" in line:
                passed = True
                break
    finally:
        if process.poll() is None:
            process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        while not messages.empty():
            output.append(messages.get_nowait())
        (build / "freertos-qemu.log").write_text("".join(output), encoding="utf-8")
    print("".join(output[-25:]))
    if not passed:
        raise RuntimeError("The ESP-OS application task did not wake successfully")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--qemu", type=Path)
    parser.add_argument("--timeout", type=float, default=30)
    args = parser.parse_args()
    build = args.build_dir.resolve()
    result = verify(build)
    if args.qemu:
        if result["wifi_enabled"]:
            parser.error("The no-network QEMU fixture verifies Wi-Fi-disabled builds; test the radio on hardware")
        if result["target"] != "esp32s3":
            parser.error("The supplied QEMU fixture supports ESP32-S3; verify ESP32-P4 without --qemu")
        boot(build, args.qemu.resolve(), args.timeout)
        result["qemu"] = "passed"
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
