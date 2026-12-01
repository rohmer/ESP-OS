"""Check the real viewer against an owned loopback relay, without QEMU/serial."""
import argparse
import os
from pathlib import Path
import socket
import subprocess
import threading
import time


def verify(executable: Path):
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    listener.settimeout(10)
    port = listener.getsockname()[1]
    failure = []
    wire = "ESP-OS loopback test; no device\n@ETR,1,H,91,1000000,1,128\n@ETR,1,E,91,0,0,0,1,2,0,3,776f726b6572\n"
    for sequence in range(1, 41):
        wire += f"@ETR,1,E,91,{sequence},{sequence * 100},0,{3 if sequence % 2 else 4},2,0,0,\n"
    wire += "@ETR,1,E,91,41,4200,0,9,2,0,7,6c697665\n"

    def server():
        try:
            with listener.accept()[0] as connection:
                encoded = wire.encode("ascii")
                for at in range(0, len(encoded), 9):
                    connection.sendall(encoded[at:at + 9])
                    time.sleep(0.001)
        except BaseException as error:
            failure.append(error)

    thread = threading.Thread(target=server, daemon=True)
    thread.start()
    try:
        environment = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
        result = subprocess.run([str(executable), "--headless", "--qemu-port", str(port),
                                 "--capture-seconds", "1", "--min-events", "40", "--smoke-test"],
                                cwd=executable.parent, env=environment, capture_output=True,
                                text=True, encoding="utf-8", errors="replace", timeout=20, shell=False)
        thread.join(timeout=12)
        if thread.is_alive():
            raise RuntimeError("Owned loopback relay did not finish")
        if failure:
            raise RuntimeError("Owned loopback relay failed") from failure[0]
        if result.returncode or "ESPOS_TRACE_VIEWER_READY: 41 events" not in result.stdout:
            raise RuntimeError("Live trace viewer check failed: " + result.stdout + result.stderr)
        print("Live viewer loopback protocol capture passed: 41 real TCP events; no QEMU or serial connection")
    finally:
        listener.close()
        thread.join(timeout=1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    arguments = parser.parse_args()
    verify(arguments.executable.resolve(strict=True))
