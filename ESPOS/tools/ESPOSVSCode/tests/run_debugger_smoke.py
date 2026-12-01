"""Exercise the real Microsoft cppdbg adapter against a private ESP-OS QEMU.

This is an opt-in integration test, not a unit test: it needs the installed
Microsoft C/C++ extension, selected ESP-IDF GDB, and prebuilt ESP32-S3 images.
It builds nothing, opens no serial device, and never attaches to an existing
QEMU. All output and copied images stay beneath the repository's build tree.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import uuid

ROOT = Path(__file__).resolve().parents[4]
EXTENSION = ROOT / "ESPOS/tools/ESPOSVSCode"


def digest(filename):
    value = hashlib.sha256()
    with filename.open("rb") as stream:
        for data in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(data)
    return value.hexdigest()


def free_port():
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        return reservation.getsockname()[1]


def read_ready(filename, token):
    try:
        data = json.loads(filename.read_text())
        return data if isinstance(data, dict) and data.get("session") == token else None
    except (OSError, ValueError):
        return None  # Windows scanners can briefly hold a newly replaced file.


class OwnedJob:
    """Windows job contains only this test's adapter/GDB launcher children."""
    def __init__(self):
        self.handle = None
        if os.name != "nt":
            return
        class Basic(ctypes.Structure):
            _fields_ = [("process_time", ctypes.c_longlong), ("job_time", ctypes.c_longlong),
                        ("flags", ctypes.c_uint32), ("minimum", ctypes.c_size_t), ("maximum", ctypes.c_size_t),
                        ("active", ctypes.c_uint32), ("affinity", ctypes.c_size_t),
                        ("priority", ctypes.c_uint32), ("scheduling", ctypes.c_uint32)]
        class Counters(ctypes.Structure):
            _fields_ = [(name, ctypes.c_ulonglong) for name in ("ro", "wo", "oo", "rt", "wt", "ot")]
        class Extended(ctypes.Structure):
            _fields_ = [("basic", Basic), ("io", Counters), ("process_memory", ctypes.c_size_t),
                        ("job_memory", ctypes.c_size_t), ("peak_process", ctypes.c_size_t), ("peak_job", ctypes.c_size_t)]
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        self.kernel.CreateJobObjectW.restype = ctypes.c_void_p
        self.kernel.SetInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]
        self.kernel.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        self.kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        self.handle = self.kernel.CreateJobObjectW(None, None)
        limits = Extended(); limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE.
        if not self.handle or not self.kernel.SetInformationJobObject(self.handle, 9, ctypes.byref(limits), ctypes.sizeof(limits)):
            raise ctypes.WinError(ctypes.get_last_error())

    def add(self, process):
        if self.handle and not self.kernel.AssignProcessToJobObject(self.handle, ctypes.c_void_p(int(process._handle))):
            raise ctypes.WinError(ctypes.get_last_error())

    def close(self):
        if self.handle:
            self.kernel.CloseHandle(self.handle); self.handle = None


def close_owned_qemu(pid, expected):
    if os.name != "nt":
        os.kill(pid, 15)
        return
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [ctypes.c_uint, ctypes.c_int, ctypes.c_uint]
    kernel.OpenProcess.restype = ctypes.c_void_p
    kernel.QueryFullProcessImageNameW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_uint)]
    kernel.TerminateProcess.argtypes = [ctypes.c_void_p, ctypes.c_uint]
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel.OpenProcess(0x1000 | 0x1, False, pid)
    if not handle:
        return
    try:
        name = ctypes.create_unicode_buffer(32768); length = ctypes.c_uint(len(name))
        if not kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(length)):
            raise ctypes.WinError(ctypes.get_last_error())
        if Path(name.value).resolve() != expected.resolve():
            raise RuntimeError("Refusing to stop an unexpected QEMU process")
        if not kernel.TerminateProcess(handle, 0):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        kernel.CloseHandle(handle)


class Dap:
    def __init__(self, adapter, directory, job):
        self.directory = directory; self.job = job
        self.sequence = 0; self.messages = []; self.responses = {}; self.error = None
        self.condition = threading.Condition(); self.write_lock = threading.Lock()
        self.stderr = (directory / "adapter.stderr.log").open("wb")
        self.transcript = (directory / "dap-transcript.jsonl").open("w", encoding="utf-8")
        self.terminals = []
        self.process = subprocess.Popen([str(adapter)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=self.stderr, creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
        self.job.add(self.process)
        self.reader = threading.Thread(target=self.read, daemon=True); self.reader.start()

    def send(self, value):
        encoded = json.dumps(value, separators=(",", ":")).encode("utf-8")
        with self.write_lock:
            self.transcript.write(json.dumps({"direction": "client", "message": value}) + "\n"); self.transcript.flush()
            self.process.stdin.write(f"Content-Length: {len(encoded)}\r\n\r\n".encode() + encoded)
            self.process.stdin.flush()

    def read(self):
        try:
            while True:
                headers = {}
                while True:
                    line = self.process.stdout.readline()
                    if not line:
                        raise EOFError("Debug adapter closed its DAP output")
                    if line in (b"\r\n", b"\n"):
                        break
                    key, _, value = line.decode("ascii").partition(":")
                    headers[key.lower()] = value.strip()
                length = int(headers["content-length"])
                payload = self.process.stdout.read(length)
                if len(payload) != length:
                    raise EOFError("Truncated debug adapter message")
                message = json.loads(payload)
                with self.condition:
                    self.transcript.write(json.dumps({"direction": "adapter", "message": message}) + "\n"); self.transcript.flush()
                    self.messages.append(message)
                    if message.get("type") == "response":
                        self.responses[message["request_seq"]] = message
                    self.condition.notify_all()
                if message.get("type") == "request":
                    self.reverse(message)
        except BaseException as error:
            with self.condition:
                self.error = str(error); self.condition.notify_all()

    def reverse(self, message):
        response = {"seq": 0, "type": "response", "request_seq": message["seq"], "command": message["command"], "success": False}
        if message["command"] == "runInTerminal":
            arguments = message.get("arguments", {}); command = arguments.get("args", [])
            if not command or not isinstance(command, list) or not all(isinstance(item, str) for item in command):
                raise RuntimeError("Adapter requested an invalid terminal command")
            executable = Path(command[0]).resolve()
            # cppdbg's own launcher is the only reverse-request executable this
            # smoke permits. No arbitrary shell or project command is executed.
            if executable.name.lower() != "windowsdebuglauncher.exe":
                raise RuntimeError("Unexpected adapter terminal executable: " + str(executable))
            environment = dict(os.environ)
            for key, value in (arguments.get("env") or {}).items():
                if value is None:
                    environment.pop(key, None)
                else:
                    environment[key] = value
            stream = (self.directory / f"terminal-{len(self.terminals)}.log").open("wb")
            process = subprocess.Popen(command, cwd=arguments.get("cwd"), env=environment, stdin=subprocess.DEVNULL,
                stdout=stream, stderr=stream, creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
            self.job.add(process); self.terminals.append((process, stream))
            response.update(success=True, body={"processId": process.pid, "shellProcessId": process.pid})
        else:
            response["message"] = "This smoke does not support " + message["command"]
        self.send(response)

    def request(self, command, arguments=None, wait=True):
        self.sequence += 1; sequence = self.sequence
        self.send({"seq": sequence, "type": "request", "command": command, "arguments": arguments or {}})
        return self.response(sequence) if wait else sequence

    def response(self, sequence, timeout=30):
        deadline = time.monotonic() + timeout
        with self.condition:
            while sequence not in self.responses:
                if self.error:
                    raise RuntimeError(self.error)
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"DAP response {sequence} timed out")
                self.condition.wait(min(remaining, 0.1))
            response = self.responses[sequence]
        if not response.get("success"):
            raise RuntimeError(f"DAP {response.get('command')} failed: {json.dumps(response)}")
        return response.get("body", {})

    def event(self, name, after=0, timeout=40, launch=None):
        deadline = time.monotonic() + timeout
        with self.condition:
            while True:
                for index, message in enumerate(self.messages[after:], after):
                    if message.get("type") == "event" and message.get("event") == name:
                        return index + 1, message.get("body", {})
                if launch in self.responses and not self.responses[launch].get("success"):
                    raise RuntimeError("DAP launch failed: " + json.dumps(self.responses[launch]))
                if self.error:
                    raise RuntimeError(self.error)
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"DAP event {name} timed out")
                self.condition.wait(min(remaining, 0.1))

    def close(self):
        try:
            if self.process.poll() is None:
                self.request("disconnect", {"restart": False, "terminateDebuggee": False})
                self.process.wait(timeout=5)
        except (OSError, RuntimeError, TimeoutError, subprocess.TimeoutExpired):
            if self.process.poll() is None:
                self.process.kill(); self.process.wait(timeout=5)
        self.job.close()
        self.reader.join(timeout=2)
        for process, stream in self.terminals:
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait(timeout=3)
            stream.close()
        self.stderr.close(); self.transcript.close()


def configuration(project, build, elf, gdb, port, output):
    data = output / "debug-info.json"
    data.write_text(json.dumps({"project": str(project), "info": {"gdbPath": str(gdb), "elfPath": str(elf),
        "gdbPort": port, "buildDirectory": str(build)}}))
    code = ('const fs=require("node:fs");const{qemuDebugConfiguration}=require(process.argv[1]);'
            'const d=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));'
            'qemuDebugConfiguration(d.project,d.info).then(v=>process.stdout.write(JSON.stringify(v)))'
            '.catch(e=>{console.error(e);process.exitCode=1});')
    result = subprocess.run(["node", "-e", code, str(EXTENSION / "out/qemu.js"), str(data)],
                            capture_output=True, text=True, timeout=20, check=True)
    return json.loads(result.stdout)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "my_espos/.creator/qemu/build-native")
    parser.add_argument("--qemu", type=Path, default=EXTENSION / "runtime/qemu/windows-x64/qemu/bin/qemu-system-xtensa.exe")
    parser.add_argument("--gdb", type=Path, default=Path("C:/Espressif/tools/xtensa-esp-elf-gdb/17.1_20260402/xtensa-esp-elf-gdb/bin/xtensa-esp32s3-elf-gdb.exe"))
    parser.add_argument("--adapter", type=Path)
    parser.add_argument("--probe-many-breakpoints", action="store_true", help="Inspect three function breakpoints plus the existing source breakpoint")
    parser.add_argument("--remove-breakpoint-limit", action="store_true", help="Diagnostic-only: omit the helper's breakpoint limit in the private launch configuration")
    args = parser.parse_args()
    adapters = sorted((Path.home() / ".vscode/extensions").glob("ms-vscode.cpptools*/debugAdapters/bin/OpenDebugAD7.exe"))
    if not args.adapter and not adapters:
        raise RuntimeError('Install Microsoft C/C++ or pass --adapter pointing to its OpenDebugAD7 executable.')
    adapter = (args.adapter or adapters[-1]).resolve()
    source_build = args.build.resolve(); qemu = args.qemu.resolve(); gdb = args.gdb.resolve()
    parent = ROOT / "build/vscode-extension-tests/cppdbg-dap-smoke"; parent.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix="run-", dir=parent))
    project = output / "private project & images"; build = project / ".creator/qemu/build-native"; build.mkdir(parents=True)
    manifest = json.loads((source_build / "flasher_args.json").read_text())
    description_path = source_build / "project_description.json"
    elf_name = json.loads(description_path.read_text()).get("app_elf", "my_espos.elf") if description_path.is_file() else "my_espos.elf"
    source_elf = (source_build / elf_name).resolve()
    if not source_elf.is_relative_to(source_build):
        raise RuntimeError('The fixture ELF must be inside its build directory.')
    inputs = [source_build / "flasher_args.json", source_elf, source_build.parent / "sdkconfig-native"]
    inputs += [(source_build / value).resolve() for value in manifest["flash_files"].values()]
    before = {str(filename): digest(filename) for filename in inputs}
    for filename in inputs:
        relative = filename.relative_to(source_build) if filename.is_relative_to(source_build) else Path("../sdkconfig-native")
        destination = (build / relative).resolve()
        if not destination.is_relative_to(project.resolve()):
            raise RuntimeError("Private image copy escaped its project")
        destination.parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(filename, destination)
    private_elf = build / source_elf.relative_to(source_build)
    line_info = subprocess.run([str(gdb), "--nx", "--batch", "-q", str(private_elf),
        "-ex", "info line app_main"], capture_output=True, text=True, check=True, timeout=20)
    (output / "gdb-line-info.log").write_text(line_info.stdout + line_info.stderr)
    match = re.search(r'Line\s+(\d+)\s+of\s+"([^"]+)"', line_info.stdout)
    if not match:
        raise RuntimeError("No DWARF source location for app_main: " + line_info.stdout)
    source_file = Path(match.group(2)); entry_line = int(match.group(1))
    source_queries = [str(gdb), "--nx", "--batch", "-q", str(private_elf)]
    for candidate_line in range(entry_line + 1, entry_line + 17):
        source_queries += ["-ex", "info line " + str(source_file).replace("\\", "/") + ":" + str(candidate_line)]
    executable_line = subprocess.run(source_queries, capture_output=True, text=True, check=True, timeout=20)
    (output / "gdb-source-line.log").write_text(executable_line.stdout + executable_line.stderr)
    executable_locations = re.findall(r'Line\s+(\d+)\s+of\s+"([^"]+)"\s+starts at address', executable_line.stdout)
    source_line = next((int(line) for line, filename in executable_locations
                        if int(line) > entry_line and Path(filename).resolve() == source_file.resolve()), None)
    if source_line is None:
        raise RuntimeError("This prebuilt ELF has no resolvable source line following app_main; rebuild its debug symbols or select another fixture build.")
    if not source_file.is_file():
        raise RuntimeError("The DWARF source file is unavailable; restore the source checkout before this smoke.")
    source_code_digest = digest(source_file)
    gdb_port, trace_port = free_port(), free_port()
    while trace_port == gdb_port or trace_port in (3333, 45678) or gdb_port in (3333, 45678):
        gdb_port, trace_port = free_port(), free_port()
    token = uuid.uuid4().hex
    command = [sys.executable, "-B", str(ROOT / "ESPOS/tools/qemu/run.py"), "--project", str(project), "--build-dir", str(build),
        "--sdkconfig", str(build.parent / "sdkconfig-native"), "--qemu-executable", str(qemu), "--wait-gdb", "--gdb-port", str(gdb_port),
        "--debug-session", token, "--trace-port", str(trace_port), "--graphics", "--headless"]
    proof = {"status": "running", "adapter": str(adapter), "qemu": str(qemu), "gdb": str(gdb), "gdbPort": gdb_port,
        "tracePort": trace_port, "privateProject": str(project), "sourceFileFromDwarf": str(source_file), "sourceBreakpointLine": source_line,
        "exactConfigurationFromHelper": configuration(project, build, private_elf, gdb, gdb_port, output)}
    launch_config = json.loads(json.dumps(proof["exactConfigurationFromHelper"]))
    if args.remove_breakpoint_limit:
        launch_config.get("hardwareBreakpoints", {}).pop("limit", None)
    proof["launchedConfiguration"] = launch_config
    ready = None; client = None; job = OwnedJob(); emulator_job = OwnedJob()
    ready_path = project / ".creator/qemu/debug-ready.json"
    with (output / "qemu.log").open("wb") as log:
        emulator = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log, stderr=log,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
        try:
            emulator_job.add(emulator)
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                candidate = read_ready(ready_path, token)
                if candidate is not None:
                    ready = candidate; break
                if emulator.poll() is not None:
                    raise RuntimeError("Private QEMU exited: " + (output / "qemu.log").read_text(errors="replace"))
                time.sleep(0.05)
            if ready is None:
                raise TimeoutError("Private QEMU did not report readiness")
            client = Dap(adapter, output, job)
            proof["capabilities"] = client.request("initialize", {"adapterID": "cppdbg", "clientID": "vscode", "clientName": "Visual Studio Code",
                "linesStartAt1": True, "columnsStartAt1": True, "pathFormat": "path", "supportsRunInTerminalRequest": True,
                "supportsVariableType": True, "supportsMemoryReferences": True, "supportsProgressReporting": False, "locale": "en-US"})
            launch = client.request("launch", launch_config, wait=False)
            cursor, _ = client.event("initialized", launch=launch)
            proof["sourceBreakpointResponse"] = client.request("setBreakpoints", {"source": {"name": source_file.name, "path": str(source_file)},
                "breakpoints": [{"line": source_line}], "sourceModified": False})
            proof["functionBreakpointResponse"] = client.request("setFunctionBreakpoints", {"breakpoints": [{"name": "app_main"}]})
            client.request("configurationDone")
            client.response(launch)
            cursor, initial = client.event("stopped", after=cursor)
            proof["initialStop"] = initial
            thread = initial["threadId"]
            client.request("continue", {"threadId": thread})
            cursor, function_stop = client.event("stopped", after=cursor)
            proof["functionStop"] = function_stop
            proof["functionStack"] = client.request("stackTrace", {"threadId": function_stop["threadId"], "startFrame": 0, "levels": 8})
            if function_stop.get("reason") != "breakpoint" or not any("app_main" in frame["name"] for frame in proof["functionStack"]["stackFrames"]):
                raise RuntimeError("Function breakpoint did not stop in app_main")
            client.request("setFunctionBreakpoints", {"breakpoints": []})
            client.request("continue", {"threadId": function_stop["threadId"]})
            cursor, source_stop = client.event("stopped", after=cursor)
            proof["sourceStop"] = source_stop
            stack = client.request("stackTrace", {"threadId": source_stop["threadId"], "startFrame": 0, "levels": 8})
            proof["sourceStack"] = stack
            if source_stop.get("reason") != "breakpoint" or not any(frame.get("line") == source_line and frame.get("source", {}).get("path", "").lower() == str(source_file).lower() for frame in stack["stackFrames"]):
                raise RuntimeError("Source breakpoint did not stop at the requested DWARF source line")
            frame = stack["stackFrames"][0]
            scopes = client.request("scopes", {"frameId": frame["id"]})
            proof["scopes"] = scopes; proof["variables"] = []
            proof["pointerSizeEvaluation"] = client.request("evaluate", {"expression": "sizeof(void*)", "frameId": frame["id"], "context": "watch"})
            for scope in scopes.get("scopes", []):
                if scope.get("variablesReference"):
                    proof["variables"].append({"scope": scope["name"], "response": client.request("variables", {"variablesReference": scope["variablesReference"]})})
            if not any(item["response"].get("variables") for item in proof["variables"]):
                raise RuntimeError("No variables were available through DAP scopes")
            proof["steps"] = []
            for action in ("stepIn", "next"):
                client.request(action, {"threadId": source_stop["threadId"], "granularity": "statement"})
                cursor, stopped = client.event("stopped", after=cursor)
                proof["steps"].append({"command": action, "stopped": stopped,
                    "stack": client.request("stackTrace", {"threadId": stopped["threadId"], "startFrame": 0, "levels": 5})})
                if stopped.get("reason") != "step":
                    raise RuntimeError(action + " did not report a step stop")
                source_stop = stopped
            if args.probe_many_breakpoints:
                proof["multipleFunctionBreakpoints"] = client.request("setFunctionBreakpoints", {"breakpoints": [
                    {"name": "app_main"}, {"name": "espos::startup::start_boot"}, {"name": "__wrap_app_main"}]})
                proof["multipleBreakpointsInspection"] = client.request("evaluate", {"expression": "-exec info breakpoints", "context": "repl"})
                final_breakpoints = {item["id"]: item for item in proof["multipleFunctionBreakpoints"].get("breakpoints", [])}
                with client.condition:
                    for message in client.messages:
                        if message.get("event") == "breakpoint":
                            item = message.get("body", {}).get("breakpoint", {})
                            if item.get("id") in final_breakpoints:
                                final_breakpoints[item["id"]] = item
                proof["multipleBreakpointsFinal"] = list(final_breakpoints.values())
                proof["multipleBreakpointsAllVerified"] = bool(final_breakpoints) and all(item.get("verified") for item in final_breakpoints.values())
            proof["status"] = "passed"
        except BaseException as error:
            proof["status"] = "failed"; proof["error"] = str(error)
        finally:
            if client:
                client.close(); proof["adapterStopped"] = client.process.poll() is not None
            else:
                job.close()
            ready = ready or read_ready(ready_path, token)
            if ready:
                close_owned_qemu(ready["pid"], qemu)
            try:
                emulator.wait(timeout=10)
            except subprocess.TimeoutExpired:
                emulator.kill(); emulator.wait(timeout=3)
            emulator_job.close()
            proof["runnerStopped"] = emulator.poll() is not None
            proof["readyFileClearedByRunner"] = not ready_path.exists()
            if read_ready(ready_path, token) is not None:
                ready_path.unlink(missing_ok=True)
            proof["readyFileCleared"] = not ready_path.exists()
            proof["sourceImagesUnchanged"] = before == {str(filename): digest(filename) for filename in inputs}
            proof["sourceCodeUnchanged"] = source_code_digest == digest(source_file)
            (output / "verification.json").write_text(json.dumps(proof, indent=2))
    print(json.dumps({"verification": str(output / "verification.json"), "status": proof["status"], "error": proof.get("error")}, indent=2))
    return 0 if proof["status"] == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
