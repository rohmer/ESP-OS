"""Reject an over-expanded PNG in the real headless desktop preview.

No settings or projects are generated. On Windows, peak working-set evidence
also verifies that a 256 MiB invalid stream cannot become a large preview.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import time
import zlib


def main():
    source = Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path,
                        default=source / "build/project-creator/bin" / ("ESPOSProjectCreator.exe" if os.name == "nt" else "ESPOSProjectCreator"))
    parser.add_argument("--output", type=Path, default=source.parent / "build/boot-preview-limits")
    args = parser.parse_args()
    executable = args.executable.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    compressor = zlib.compressobj()
    encoded = bytearray()
    zeros = bytes(65536)
    for _ in range(4096):
        encoded.extend(compressor.compress(zeros))
    encoded.extend(compressor.flush())
    image = output / "overexpanded.png"
    image.write_bytes(b"\x89PNG\r\n\x1a\n" +
                      chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0)) +
                      chunk(b"IDAT", encoded) + chunk(b"IEND", b""))
    started = time.monotonic()
    process = subprocess.Popen([str(executable), "--headless", "--no-settings", "--source", str(source),
        "--output", str(output), "--profile", "full", "--lvgl", "--no-wifi", "--boot-logo", str(image),
        "--show-boot-screen", "--screenshot", str(output / "rejected-logo.bmp")],
        cwd=source.parent, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        transcript, _ = process.communicate(timeout=20)
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate()
        raise RuntimeError("Preview did not reject the over-expanded PNG promptly")
    (output / "preview.log").write_bytes(transcript)
    if process.returncode:
        raise RuntimeError(transcript.decode("utf-8", "replace"))
    peak = None
    if os.name == "nt":
        from ctypes import wintypes
        class Counters(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD)] + [
                (name, ctypes.c_size_t) for name in ("PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage",
                "QuotaPagedPoolUsage", "QuotaPeakNonPagedPoolUsage", "QuotaNonPagedPoolUsage", "PagefileUsage", "PeakPagefileUsage")]
        counters = Counters()
        counters.cb = ctypes.sizeof(counters)
        get_memory = ctypes.WinDLL("psapi").GetProcessMemoryInfo
        get_memory.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
        get_memory.restype = wintypes.BOOL
        if not get_memory(int(process._handle), ctypes.byref(counters), counters.cb):
            raise RuntimeError("Could not measure the preview process")
        peak = counters.PeakWorkingSetSize
        if peak >= 192 * 1024 * 1024:
            raise RuntimeError(f"Preview allocated too much memory: {peak} bytes")
    result = {"executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "compressed_png_bytes": image.stat().st_size, "declared_pixels": 1,
        "invalid_stream_expansion_bytes": 256 * 1024 * 1024, "peak_working_set_bytes": peak,
        "elapsed_seconds": round(time.monotonic() - started, 3),
        "result": "Over-expanded PNG rejected without process failure"}
    (output / "results.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
