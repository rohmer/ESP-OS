#!/usr/bin/env python3
"""Boot the isolated core-library test image and stop its own QEMU on success."""
import argparse
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--timeout", type=float, default=120)
    args = parser.parse_args()
    project = args.project.resolve(strict=True)
    sys.path.insert(0, str(args.source.resolve(strict=True) / "tools/qemu"))
    import run as runner
    log_path = project / ".creator/core-library-smoke.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)

    def supervised(command, cwd):
        lines = queue.Queue()
        process = subprocess.Popen(command, cwd=cwd, stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            encoding="utf-8", errors="replace",
            creationflags=subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0)
        def read():
            for line in process.stdout:
                lines.put(line)
            lines.put(None)
        reader = threading.Thread(target=read, daemon=True)
        reader.start()
        deadline = time.monotonic() + args.timeout
        passed = False
        try:
            with log_path.open("w", encoding="utf-8") as output:
                while time.monotonic() < deadline:
                    try:
                        line = lines.get(timeout=0.25)
                    except queue.Empty:
                        continue
                    if line is None:
                        break
                    output.write(line); output.flush()
                    if "ESPOS_CORE_LIBRARIES_READY:" in line:
                        print(line.strip(), flush=True)
                        passed = True
                        break
                    if any(marker in line for marker in ("abort()", "Guru Meditation", "core_smoke: ", "PKCS11 smoke failed")):
                        print(line.strip(), flush=True)
                        break
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill(); process.wait()
            process.stdout.close()
            reader.join(timeout=2)
        print("QEMU smoke log: " + str(log_path), flush=True)
        return 0 if passed else 1

    original_call = runner.subprocess.call
    runner.subprocess.call = supervised
    try:
        return runner.main(["--project", str(project), "--backend", "native", "--headless"])
    finally:
        runner.subprocess.call = original_call


if __name__ == "__main__":
    raise SystemExit(main())
