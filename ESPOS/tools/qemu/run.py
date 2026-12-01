#!/usr/bin/env python3
"""Load a built ESPOS ESP32-S3 project into the bundled Espressif QEMU."""
import argparse
from collections import deque
from contextlib import ExitStack
import json
import os
from pathlib import Path
import platform
import re
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time

DEFAULT_TRACE_PORT = 45678


class TraceRelay:
    """Bounded, read-only loopback fan-out of the guest's existing UART0.

    The producer never sends on a client socket. A slow or abandoned reader is
    disconnected instead of delaying the guest or accumulating unbounded RAM.
    Replay begins at a complete line when history has wrapped; firmware repeats
    its header/dictionary so a late attachment can recover even after a wrap.
    """
    def __init__(self, port=0, replay_limit=1024 * 1024,
                 client_limit=2 * 1024 * 1024, max_clients=4):
        self.replay_limit = replay_limit
        self.client_limit = client_limit
        self.max_clients = max_clients
        self.replay = bytearray()
        self.clients = []
        self.lock = threading.Lock()
        self.stopping = threading.Event()
        self.dropped_clients = 0
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            self.listener.bind(("127.0.0.1", port))
            self.listener.listen(max_clients)
            self.listener.setblocking(False)
        except OSError as error:
            self.listener.close()
            raise OSError(f"Cannot listen for live trace on 127.0.0.1:{port}: {error}. "
                          "Choose another QEMU trace port if this port is already in use.") from error
        except BaseException:
            self.listener.close()
            raise
        self.port = self.listener.getsockname()[1]
        self.thread = threading.Thread(target=self._serve, name="espos-trace-relay", daemon=True)
        self.thread.start()

    def publish(self, data):
        if not data or self.stopping.is_set():
            return
        data = bytes(data)
        with self.lock:
            self.replay.extend(data)
            if len(self.replay) > self.replay_limit:
                del self.replay[:-self.replay_limit]
                newline = self.replay.find(b"\n")
                if newline >= 0:
                    del self.replay[:newline + 1]
                else:
                    self.replay.clear()
            for client in self.clients:
                if client["dropped"]:
                    continue
                if len(data) > self.client_limit - client["queued"]:
                    client["dropped"] = True
                    self.dropped_clients += 1
                else:
                    client["pending"].append(data)
                    client["queued"] += len(data)

    def _discard(self, client):
        with self.lock:
            if client in self.clients:
                self.clients.remove(client)
        client["socket"].close()

    def _serve(self):
        try:
            while not self.stopping.is_set():
                with self.lock:
                    clients = list(self.clients)
                    write = [c["socket"] for c in clients if c["queued"] and not c["dropped"]]
                for client in clients:
                    if client["dropped"]:
                        self._discard(client)
                        print("ESP-OS QEMU trace: disconnected a slow reader; reconnect to resume.", file=sys.stderr, flush=True)
                clients = [c for c in clients if not c["dropped"]]
                read = [self.listener] + [c["socket"] for c in clients]
                try:
                    ready, writable, _ = select.select(read, write, [], 0.05)
                except (OSError, ValueError):
                    if self.stopping.is_set():
                        break
                    raise
                if self.stopping.is_set():
                    break
                if self.listener in ready:
                    try:
                        connection, _ = self.listener.accept()
                        connection.setblocking(False)
                        with self.lock:
                            if len(self.clients) >= self.max_clients:
                                connection.close()
                            else:
                                replay = bytes(self.replay)
                                self.clients.append({"socket": connection,
                                    "pending": deque([replay]) if replay else deque(),
                                    "queued": len(replay), "offset": 0, "dropped": False})
                    except BlockingIOError:
                        pass
                    except OSError:
                        if self.stopping.is_set():
                            break
                        raise
                for client in clients:
                    connection = client["socket"]
                    try:
                        if connection in ready and not connection.recv(4096):
                            self._discard(client)
                            continue
                        if connection in writable:
                            with self.lock:
                                chunk = client["pending"][0]
                                offset = client["offset"]
                            sent = connection.send(memoryview(chunk)[offset:])
                            if not sent:
                                self._discard(client)
                                continue
                            with self.lock:
                                client["queued"] -= sent
                                client["offset"] += sent
                                if client["offset"] == len(chunk):
                                    client["pending"].popleft()
                                    client["offset"] = 0
                    except BlockingIOError:
                        pass
                    except OSError:
                        self._discard(client)
        finally:
            with self.lock:
                clients, self.clients = self.clients, []
            for client in clients:
                client["socket"].close()

    def close(self):
        self.stopping.set()
        self.listener.close()
        self.thread.join(timeout=1)


class LiveTrace:
    """Owns the optional relay and desktop trace child, independently of UI touch."""
    def __init__(self, args):
        self.args = args
        port = DEFAULT_TRACE_PORT if args.trace_port is None else args.trace_port
        self.relay = TraceRelay(port)
        self.viewer = None
        self.pumps = []
        print(f"ESPOS_QEMU_TRACE_PORT={self.relay.port}", flush=True)
        print(f"Live trace: 127.0.0.1:{self.relay.port}", flush=True)

    def launch_viewer(self):
        if self.args.trace_viewer is None:
            return
        command = [str(self.args.trace_viewer), "--qemu-port", str(self.relay.port)]
        if self.args.trace_viewer_headless:
            command += ["--headless", "--capture-seconds", str(self.args.trace_capture_seconds)]
        if self.args.trace_viewer_screenshot:
            command += ["--screenshot", str(self.args.trace_viewer_screenshot)]
        if self.args.trace_min_events:
            command += ["--min-events", str(self.args.trace_min_events)]
        child_options = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
        self.viewer = subprocess.Popen(command, stdin=subprocess.DEVNULL,
                                       stdout=sys.stdout, stderr=sys.stderr, cwd=self.args.trace_viewer.parent, **child_options)

    def pump(self, source):
        def forward():
            try:
                while True:
                    data = source.read1(65536)
                    if not data:
                        break
                    self.relay.publish(data)
                    if hasattr(sys.stdout, "buffer"):
                        sys.stdout.buffer.write(data)
                        sys.stdout.buffer.flush()
                    else:
                        sys.stdout.write(data.decode("utf-8", errors="replace"))
                        sys.stdout.flush()
            finally:
                source.close()
        thread = threading.Thread(target=forward, name="espos-qemu-uart", daemon=True)
        self.pumps.append(thread)
        thread.start()

    def close(self):
        for thread in self.pumps:
            thread.join(timeout=1)
        self.relay.close()
        stop_process(self.viewer)


def host_folder():
    arm = platform.machine().lower() in ("arm64", "aarch64")
    if sys.platform == "win32":
        return "windows-x64"
    if sys.platform == "darwin":
        return "macos-arm64" if arm else "macos-x64"
    if sys.platform.startswith("linux"):
        return "linux-arm64" if arm else "linux-x64"
    raise ValueError("This host has no pinned QEMU runtime")


def inside(path, root):
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


class QmpClient:
    """One synchronous QMP connection; asynchronous events are ignored."""
    def __init__(self, connection):
        self.connection = connection
        self.stream = connection.makefile("rwb", buffering=0)
        self.sequence = 0
        try:
            greeting = self._read()
            if "QMP" not in greeting:
                raise ValueError("QEMU did not send a QMP greeting")
            self.execute("qmp_capabilities")
        except Exception:
            self.close()
            raise

    def _read(self):
        line = self.stream.readline()
        if not line:
            raise OSError("QEMU's display control connection closed")
        return json.loads(line)

    def execute(self, name, arguments=None):
        self.sequence += 1
        request = {"execute": name, "id": self.sequence}
        if arguments is not None:
            request["arguments"] = arguments
        self.stream.write(json.dumps(request).encode("utf-8") + b"\r\n")
        while True:
            reply = self._read()
            if reply.get("id") != self.sequence:
                continue
            if "error" in reply:
                raise ValueError("QEMU display: " + reply["error"].get("desc", str(reply["error"])))
            return reply.get("return")

    def close(self):
        self.stream.close()
        self.connection.close()


def connect_local(port, process, timeout=15):
    deadline = time.monotonic() + timeout
    while process.poll() is None and time.monotonic() < deadline:
        try:
            connection = socket.create_connection(("127.0.0.1", port), timeout=0.2)
            connection.settimeout(5)
            return connection
        except OSError:
            time.sleep(0.02)
    raise OSError("QEMU did not open its local display/touch connection")


def stop_process(process):
    if process is None or process.poll() is not None:
        return
    try:
        process.terminate()
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=3)
    except OSError:
        if process.poll() is None:
            raise


def publish_frame(qmp, temporary, frame):
    # The standard QEMU binary has PPM screenshots but no PNG/VNC support.
    qmp.execute("screendump", {"filename": str(temporary), "format": "ppm"})
    for attempt in range(5):
        try:
            temporary.replace(frame)
            return True
        except PermissionError:
            # Windows readers may briefly hold the old frame without delete
            # sharing. Keep that complete frame visible and retry on next tick.
            if attempt == 4:
                return False
            time.sleep(0.005)


def forward_viewer_output(viewer, touch, errors):
    try:
        for line in viewer.stdout:
            match = re.fullmatch(r"T ([0-9]{1,5}) ([0-9]{1,5}) ([01])\s*", line)
            if match:
                x, y, down = map(int, match.groups())
                if x < 800 and y < 600:
                    touch.sendall(f"T {x} {y} {down}\n".encode("ascii"))
            else:
                print(line, end="", flush=True)
    except (OSError, ValueError) as error:
        errors.append(str(error))


def run_graphics(command, args, live_trace=None):
    # Reserve both loopback endpoints together, then let QEMU bind them. No
    # listener is exposed on a network interface.
    with socket.socket() as qmp_reservation, socket.socket() as touch_reservation:
        qmp_reservation.bind(("127.0.0.1", 0))
        touch_reservation.bind(("127.0.0.1", 0))
        qmp_port = qmp_reservation.getsockname()[1]
        touch_port = touch_reservation.getsockname()[1]
    command += ["-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off",
                "-serial", f"tcp:127.0.0.1:{touch_port},server=on,wait=off"]
    process = viewer = qmp = touch = None
    output_thread = None
    child_options = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
    try:
        # CREATE_NO_WINDOW does not preserve console standard handles on
        # Windows unless they are passed explicitly. Keep guest UART0 in the
        # creator's log while UART1 carries pointer input separately.
        process = subprocess.Popen(command, cwd=args.project, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE if live_trace else sys.stdout,
                                   stderr=sys.stderr, **child_options)
        if live_trace:
            live_trace.pump(process.stdout)
        qmp = QmpClient(connect_local(qmp_port, process))
        touch = connect_local(touch_port, process)
        publish_debug_ready(args, process, qmp)
        with ExitStack() as cleanup:
            directory = cleanup.enter_context(tempfile.TemporaryDirectory(prefix="espos-qemu-display-"))
            cleanup.callback(stop_process, process)
            frame = Path(directory) / "frame.ppm"
            temporary = Path(directory) / "frame.next.ppm"
            if getattr(args, "wait_gdb", False):
                # The CPU is paused at reset: firmware has not configured the
                # RGB panel yet. Let the debugger connect before requiring a
                # first framebuffer; stepping early startup remains possible.
                while process.poll() is None:
                    try:
                        publish_frame(qmp, temporary, frame)
                        break
                    except ValueError:
                        time.sleep(0.05)
                else:
                    return process.returncode
            else:
                publish_frame(qmp, temporary, frame)
            errors = []
            if not args.headless:
                viewer_command = [str(args.viewer_executable), "--qemu-viewer", str(frame)]
                if args.viewer_headless:
                    viewer_command += ["--headless"]
                if args.viewer_input_script:
                    viewer_command += ["--viewer-input-script", str(args.viewer_input_script)]
                if args.viewer_screenshot:
                    viewer_command += ["--screenshot", str(args.viewer_screenshot)]
                viewer = subprocess.Popen(viewer_command, stdout=subprocess.PIPE, text=True,
                    encoding="utf-8", errors="replace", cwd=args.viewer_executable.parent, **child_options)
                cleanup.callback(stop_process, viewer)
                output_thread = threading.Thread(target=forward_viewer_output, args=(viewer, touch, errors), daemon=True)
                output_thread.start()
            print("QEMU display connected. Mouse presses, drags and releases simulate guest touch.", flush=True)
            while process.poll() is None:
                if viewer is not None and viewer.poll() is not None:
                    if viewer.returncode:
                        raise ValueError("QEMU keyboard window exited with code " + str(viewer.returncode))
                    print("QEMU keyboard window closed.", flush=True)
                    return 0
                if errors:
                    raise OSError("QEMU touch connection: " + errors[0])
                started = time.monotonic()
                publish_frame(qmp, temporary, frame)
                time.sleep(max(0.001, 0.05 - (time.monotonic() - started)))
            return process.returncode
    finally:
        # Also runs after a viewer/startup failure or Ctrl+C. Only these owned
        # children are stopped; Project Creator's cancellation kills its job.
        stop_process(viewer)
        stop_process(process)
        clear_debug_ready(args, process)
        if output_thread is not None:
            output_thread.join(timeout=1)
        if touch is not None:
            touch.close()
        if qmp is not None:
            qmp.close()


def check_debug_port(port):
    with socket.socket() as reservation:
        try:
            reservation.bind(("127.0.0.1", port))
        except OSError as error:
            raise ValueError(f"QEMU GDB port 127.0.0.1:{port} is already in use; select another debug port") from error


def debug_ready_path(project):
    destination = project / ".creator/qemu/debug-ready.json"
    if destination.is_symlink() or not inside(destination.resolve(), project) or not inside(destination.parent.resolve(), project):
        raise ValueError("QEMU debug readiness path redirects outside the project")
    if destination.exists() and not destination.is_file():
        raise ValueError("QEMU debug readiness path must be a regular file")
    return destination


def publish_debug_ready(args, process, qmp):
    if not getattr(args, "wait_gdb", False):
        return
    # QMP is this child's private, reserved endpoint. A command response proves
    # startup has reached the main loop, after -gdb has successfully bound. Do
    # not connect to GDB merely to probe it: that would steal the debugger slot.
    status = qmp.execute("query-status")
    if not isinstance(status, dict) or "running" not in status or process.poll() is not None:
        raise ValueError("The owned QEMU debug process did not finish initializing")
    token = getattr(args, "debug_session", None)
    if token:
        destination = debug_ready_path(args.project)
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=destination.parent,
                                             prefix=".debug-ready-", delete=False) as stream:
                temporary = Path(stream.name)
                json.dump({"session": token, "port": args.gdb_port, "pid": process.pid}, stream)
                stream.write("\n")
            temporary.replace(destination)
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
    print(f"ESPOS_QEMU_GDB_READY={args.gdb_port}", flush=True)


def clear_debug_ready(args, process):
    token = getattr(args, "debug_session", None)
    if not token or process is None:
        return
    try:
        destination = debug_ready_path(args.project)
        data = json.loads(destination.read_text(encoding="utf-8"))
        if isinstance(data, dict) and data.get("session") == token and data.get("pid") == process.pid:
            destination.unlink()
    except (OSError, ValueError):
        pass  # Never delete a redirected, invalid or another session's record.


def run_debug_console(command, args, live_trace=None):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        qmp_port = reservation.getsockname()[1]
    command += ["-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off"]
    process = qmp = None
    try:
        child_options = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
        process = subprocess.Popen(command, cwd=args.project, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE if live_trace else sys.stdout,
                                   stderr=sys.stderr, **child_options)
        if live_trace:
            live_trace.pump(process.stdout)
        qmp = QmpClient(connect_local(qmp_port, process))
        publish_debug_ready(args, process, qmp)
        return process.wait()
    finally:
        stop_process(process)
        clear_debug_ready(args, process)
        if qmp is not None:
            qmp.close()


def make_flash(project, build):
    manifest = build / "flasher_args.json"
    if not manifest.is_file():
        raise ValueError("Build the project first; no flasher_args.json in " + str(build))
    data = json.loads(manifest.read_text(encoding="utf-8"))
    if data.get("extra_esptool_args", {}).get("chip") != "esp32s3":
        raise ValueError("Built flash image is not ESP32-S3; regenerate and rebuild for ESP32-S3")
    flash_size = data.get("flash_settings", {}).get("flash_size", "")
    match = re.fullmatch(r"(2|4|8|16|32|64|128)MB", flash_size)
    if not match:
        raise ValueError("Unsupported or missing flash size: " + str(flash_size))
    size = int(match.group(1)) * 1024 * 1024
    files = data.get("flash_files")
    if not isinstance(files, dict) or not files:
        raise ValueError("Flash manifest has no images")
    pieces = []
    for offset_text, filename in files.items():
        offset = int(offset_text, 0)
        path = (build / filename).resolve()
        if not inside(path, project) or not path.is_file():
            raise ValueError("Flash image must be a file within the project: " + str(path))
        length = path.stat().st_size
        if offset < 0 or offset + length > size:
            raise ValueError("Flash image exceeds configured flash size: " + str(path))
        pieces.append((offset, length, path))
    pieces.sort()
    for previous, current in zip(pieces, pieces[1:]):
        if previous[0] + previous[1] > current[0]:
            raise ValueError("Flash images overlap")
    output = project / ".creator/qemu"
    if not inside(output.resolve(), project):
        raise ValueError("QEMU output directory redirects outside the project")
    output.mkdir(parents=True, exist_ok=True)
    if not inside(output.resolve(), project):
        raise ValueError("QEMU output directory redirects outside the project")
    flash = output / "flash.bin"
    temporary = output / "flash.bin.tmp"
    if temporary.is_symlink() or flash.is_symlink():
        raise ValueError("QEMU flash output cannot be a symbolic link")
    with temporary.open("wb") as destination:
        block = b"\xff" * (1024 * 1024)
        for _ in range(size // len(block)):
            destination.write(block)
        for offset, length, path in pieces:
            destination.seek(offset)
            with path.open("rb") as source:
                while True:
                    data = source.read(1024 * 1024)
                    if not data:
                        break
                    destination.write(data)
    temporary.replace(flash)
    # Same ESP32-S3 revision 0.3 eFuse defaults as ESP-IDF 6.1 qemu_ext.py.
    efuse = output / "efuse.bin"
    if efuse.is_symlink():
        raise ValueError("QEMU eFuse output cannot be a symbolic link")
    initial_efuse = bytearray(1024)
    initial_efuse[38] = 0x0c
    efuse.write_bytes(initial_efuse)
    return flash, efuse


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--target", choices=("esp32s3",), default="esp32s3")
    parser.add_argument("--build-dir", type=Path, help="Read a separate QEMU build directory within this project")
    parser.add_argument("--sdkconfig", type=Path, help="SDK configuration for the separate QEMU build")
    parser.add_argument("--qemu-executable", type=Path, help="Explicit QEMU executable; data comes from ../share/qemu")
    parser.add_argument("--gdb-port", type=int, default=3333, help="Loopback GDB port when --wait-gdb is selected (default: 3333)")
    parser.add_argument("--wait-gdb", action="store_true", help="Start paused at reset with a loopback-only GDB server")
    parser.add_argument("--debug-session", help="Token for this owned debug-ready.json session")
    parser.add_argument("--prepare-only", action="store_true", help="Create images without starting QEMU")
    parser.add_argument("--graphics", action="store_true", help="Display the guest-rendered LVGL keyboard with mouse touch")
    parser.add_argument("--viewer-executable", type=Path, help="ESPOS Project Creator executable containing the framebuffer viewer")
    parser.add_argument("--headless", action="store_true", help="Pump the guest framebuffer without opening a viewer window")
    parser.add_argument("--viewer-headless", action="store_true", help="Run the viewer using a memory display for automated checks")
    parser.add_argument("--viewer-input-script", type=Path)
    parser.add_argument("--viewer-screenshot", type=Path)
    parser.add_argument("--trace-port", type=int, help="Publish live UART trace on this loopback TCP port (default with viewer: 45678; 0 selects a free port)")
    parser.add_argument("--trace-viewer", type=Path, help="Open ESP-OS Trace and connect it to this running QEMU instance")
    parser.add_argument("--trace-viewer-headless", action="store_true", help="Use the trace viewer's memory display for checks")
    parser.add_argument("--trace-capture-seconds", type=float, default=10, help="Duration of a headless trace viewer capture")
    parser.add_argument("--trace-viewer-screenshot", type=Path)
    parser.add_argument("--trace-min-events", type=int, default=0, help="Require this many events in a headless trace check")
    args = parser.parse_args(argv)
    if args.trace_port is not None and not 0 <= args.trace_port <= 65535:
        raise ValueError("Trace port must be between 0 and 65535")
    if not 1 <= args.gdb_port <= 65535:
        raise ValueError("GDB port must be between 1 and 65535")
    if args.debug_session is not None and (not args.wait_gdb or not re.fullmatch(r"[A-Za-z0-9_-]{1,96}", args.debug_session)):
        raise ValueError("Debug session requires --wait-gdb and 1..96 letters, digits, underscores or hyphens")
    if args.wait_gdb and args.trace_port == args.gdb_port:
        raise ValueError("GDB and trace ports must be different")
    if not 0 < args.trace_capture_seconds <= 3600 or args.trace_min_events < 0:
        raise ValueError("Trace capture duration must be 0–3600 seconds and minimum event count must be nonnegative")
    if (args.trace_viewer_headless or args.trace_viewer_screenshot or args.trace_min_events) and args.trace_viewer is None:
        raise ValueError("Trace viewer options require --trace-viewer")
    if args.trace_viewer is not None and not args.prepare_only:
        args.trace_viewer = args.trace_viewer.resolve(strict=True)
        if not args.trace_viewer.is_file():
            raise ValueError("--trace-viewer must point to the ESP-OS Trace executable")
    project = args.project.resolve(strict=True)
    args.project = project
    if args.wait_gdb:
        debug_ready_path(project)
        check_debug_port(args.gdb_port)
    if args.qemu_executable is not None:
        args.qemu_executable = args.qemu_executable.resolve(strict=True)
        if not args.qemu_executable.is_file():
            raise ValueError("--qemu-executable must point to a QEMU executable")
        if not (args.qemu_executable.parent.parent / "share/qemu").is_dir():
            raise ValueError("The selected QEMU executable is missing its ../share/qemu runtime data")
    if args.graphics and not args.headless and not args.prepare_only:
        if args.viewer_executable is None or not args.viewer_executable.is_file():
            raise ValueError("Graphical QEMU requires --viewer-executable pointing to ESPOS Project Creator")
        args.viewer_executable = args.viewer_executable.resolve()
    if args.build_dir:
        build = args.build_dir if args.build_dir.is_absolute() else project / args.build_dir
    else:
        build = project / "build"
    build = build.resolve(strict=True)
    if not inside(build, project):
        raise ValueError("QEMU build directory must be within the selected project")
    flash, efuse = make_flash(project, build)
    print("Uploaded ESP32-S3 firmware to emulated flash: " + str(flash), flush=True)
    if args.prepare_only:
        return 0
    bundle = Path(__file__).resolve().parent
    runtime = args.qemu_executable.parent.parent if args.qemu_executable else bundle / host_folder() / "qemu"
    exe = args.qemu_executable or runtime / "bin" / ("qemu-system-xtensa.exe" if sys.platform == "win32" else "qemu-system-xtensa")
    if not exe.is_file():
        raise ValueError("Install the pinned host runtime with tools/qemu/install.py")
    def drive_path(path):
        # QEMU's comma-separated -drive syntax escapes a literal comma by doubling it.
        return str(path).replace(",", ",,")
    config_path = args.sdkconfig if args.sdkconfig else project / "sdkconfig"
    if not config_path.is_absolute():
        config_path = project / config_path
    config_path = config_path.resolve()
    if not inside(config_path, project):
        raise ValueError("QEMU SDK configuration must be within the selected project")
    settings = set(config_path.read_text(encoding="utf-8").splitlines()) if config_path.is_file() else set()
    # Mapping 32 MiB of PSRAM occupies all S3 data MMU addresses, leaving none
    # for partition reads/mmap. Keep half of that address space for flash.
    memory_size = "16M" if "CONFIG_SPIRAM=y" in settings else "32M"
    command = [str(exe), "-L", str(runtime / "share/qemu"), "-M", "esp32s3", "-m", memory_size,
        "-drive", "file=" + drive_path(flash) + ",if=mtd,format=raw",
        "-drive", "file=" + drive_path(efuse) + ",if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio"]
    if "CONFIG_SPIRAM_MODE_OCT=y" in settings:
        command += ["-global", "driver=ssi_psram,property=is_octal,value=true"]
    if args.wait_gdb:
        command += ["-S", "-gdb", f"tcp:127.0.0.1:{args.gdb_port}"]
    print("ESP-OS virtual UART output follows. Use Cancel in Project Creator to stop QEMU.", flush=True)
    if args.trace_port is None and args.trace_viewer is None:
        if args.graphics:
            return run_graphics(command, args)
        if args.wait_gdb:
            return run_debug_console(command, args)
        return subprocess.call(command, cwd=project)
    live_trace = LiveTrace(args)
    process = None
    try:
        live_trace.launch_viewer()
        if args.graphics:
            return run_graphics(command, args, live_trace)
        if args.wait_gdb:
            return run_debug_console(command, args, live_trace)
        child_options = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
        process = subprocess.Popen(command, cwd=project, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE, stderr=sys.stderr, **child_options)
        live_trace.pump(process.stdout)
        return process.wait()
    finally:
        stop_process(process)
        live_trace.close()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print("QEMU: " + str(error), file=sys.stderr)
        raise SystemExit(1)
    except KeyboardInterrupt:
        raise SystemExit(130)
