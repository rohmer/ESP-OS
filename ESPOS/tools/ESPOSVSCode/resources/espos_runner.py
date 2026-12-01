#!/usr/bin/env python3
"""Run native ESP-IDF tasks for the ESP-OS VS Code extension.

This host-side helper needs only Python's standard library. Firmware configuration
validation uses the project's existing validator and its documented dependencies.
No shell evaluates project settings, SDK exports, file names, or serial ports.
"""
from __future__ import annotations

import argparse
from contextlib import contextmanager
from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import re
import socket
import signal
import shutil
import subprocess
import sys
from typing import Mapping


class RunnerError(ValueError):
    """An actionable configuration problem, without a Python traceback."""


class TaskCancelled(Exception):
    def __init__(self, signum):
        self.signum = signum
        super().__init__("Task cancelled")


@contextmanager
def cancellation_signals():
    """Turn terminal stop signals into cleanup of this invocation's children."""
    previous = {}

    def cancel(signum, frame):
        raise TaskCancelled(signum)

    try:
        for name in ("SIGINT", "SIGTERM", "SIGBREAK"):
            signum = getattr(signal, name, None)
            if signum is not None:
                previous[signum] = signal.signal(signum, cancel)
        yield
    finally:
        for signum, handler in previous.items():
            signal.signal(signum, handler)


def stop_owned_process(child, *, windows=None):
    """Stop only the tree/session created for a retained Popen child handle.

    No process search, executable-name matching, or arbitrary PID input is used.
    POSIX children have their own session; Windows children have their own process
    group and taskkill targets only the PID obtained from that Popen instance.
    """
    windows = os.name == "nt" if windows is None else windows
    if windows:
        try:
            result = subprocess.run(["taskkill", "/PID", str(child.pid), "/T", "/F"],
                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                shell=False, timeout=5)
            if result.returncode and child.poll() is None:
                child.kill()
        except (OSError, subprocess.TimeoutExpired):
            if child.poll() is None:
                child.kill()
    else:
        try:
            os.killpg(child.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
        try:
            child.wait(timeout=1)
        except subprocess.TimeoutExpired:
            pass
        # The parent may already have exited while a viewer or monitor in the
        # same owned session remains alive. Terminate that session as well.
        try:
            os.killpg(child.pid, getattr(signal, "SIGKILL", 9))
        except ProcessLookupError:
            pass
    try:
        child.wait(timeout=2)
    except subprocess.TimeoutExpired:
        child.kill()
        child.wait(timeout=2)


def run_owned(argv, *, cwd, env, capture_output=False, text=False,
              encoding=None, errors=None, shell=False, timeout=None):
    """Run one tracked command with cancellation isolated from existing sessions."""
    if shell:
        raise RunnerError("ESP-OS commands must run without a shell")
    options = {"cwd": cwd, "env": env, "shell": False}
    if os.name == "nt":
        options["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
    else:
        options["start_new_session"] = True
    if capture_output:
        options.update(stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       text=text, encoding=encoding, errors=errors)
    child = subprocess.Popen(argv, **options)
    try:
        try:
            if capture_output:
                stdout, stderr = child.communicate(timeout=timeout) if timeout is not None else child.communicate()
            else:
                child.wait(timeout=timeout) if timeout is not None else child.wait()
                stdout = stderr = None
        except BaseException:
            stop_owned_process(child)
            raise
        return subprocess.CompletedProcess(argv, child.returncode, stdout, stderr)
    finally:
        if child.stdout is not None:
            child.stdout.close()
        if child.stderr is not None:
            child.stderr.close()


SAFE_CACHE = frozenset({
    "IDF_TARGET", "SDKCONFIG", "SDKCONFIG_DEFAULTS", "ESPOS_CONFIG", "PYTHON",
    "CMAKE_MAKE_PROGRAM", "CMAKE_EXPORT_COMPILE_COMMANDS", "ESPOS_QEMU_DISPLAY",
    "CMAKE_BUILD_TYPE", "CMAKE_GENERATOR", "IDF_COMPONENT_MANAGER",
})
SAFE_ENV = frozenset({"IDF_PATH", "IDF_TOOLS_PATH", "IDF_PYTHON_ENV_PATH", "IDF_TARGET"})
ENV_NAME = re.compile(r"[A-Za-z_][A-Za-z_0-9]*\Z")


def read_jsonc(path: Path) -> dict:
    """Read VS Code JSONC without mistaking comment markers inside strings."""
    source = path.read_text(encoding="utf-8-sig")
    result, index, quoted, escaped = [], 0, False, False
    while index < len(source):
        char = source[index]
        if quoted:
            result.append(char)
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                quoted = False
            index += 1
        elif char == '"':
            quoted = True
            result.append(char)
            index += 1
        elif source.startswith("//", index):
            end = source.find("\n", index)
            index = len(source) if end < 0 else end
        elif source.startswith("/*", index):
            end = source.find("*/", index + 2)
            if end < 0:
                raise RunnerError(f"Unterminated comment in {path}")
            result.append(" ")
            index = end + 2
        else:
            result.append(char)
            index += 1
    # Remove trailing commas in a separate string-aware pass.
    source, result, quoted, escaped = "".join(result), [], False, False
    for index, char in enumerate(source):
        if not quoted and char == ",":
            following = source[index + 1:].lstrip()
            if following.startswith(("}", "]")):
                continue
        result.append(char)
        if quoted:
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                quoted = False
        elif char == '"':
            quoted = True
    try:
        value = json.loads("".join(result))
    except json.JSONDecodeError as error:
        raise RunnerError(f"Invalid JSON in {path}: line {error.lineno}, {error.msg}") from None
    if not isinstance(value, dict):
        raise RunnerError(f"Expected a JSON object in {path}")
    return value


def expand(value: str, project: Path, env: Mapping[str, str], *, inherited=None,
           preset="espos", strict=False) -> str:
    """Expand CMake/VS Code data macros; never invoke a shell."""
    inherited = env if inherited is None else inherited
    replacements = {
        "sourceDir": project.as_posix(), "workspaceFolder": project.as_posix(),
        "sourceParentDir": project.parent.as_posix(), "sourceDirName": project.name,
        "presetName": preset, "hostSystemName": {
            "win32": "Windows", "darwin": "Darwin"}.get(sys.platform, "Linux"),
        "dollar": "$", "pathListSep": os.pathsep,
    }
    for key, replacement in replacements.items():
        value = value.replace("${" + key + "}", replacement)
    value = re.sub(r"\$penv\{([^}]+)\}", lambda match: inherited.get(match[1], ""), value)
    value = re.sub(r"\$env\{([^}]+)\}", lambda match: env.get(match[1], ""), value)
    value = re.sub(r"\$\{env:([^}]+)\}", lambda match: inherited.get(match[1], ""), value)
    if strict and re.search(r"\$\{[^}]+\}|\$(?:p?env)\{[^}]+\}", value):
        raise RunnerError("Unsupported macro in an ESP-OS CMake preset; use sourceDir or environment macros")
    return value


def path_value(value: str, project: Path, env: Mapping[str, str]) -> Path:
    path = Path(expand(str(value), project, env)).expanduser()
    return (path if path.is_absolute() else project / path).resolve()


def same_path(first, second) -> bool:
    return bool(first and second) and os.path.normcase(str(Path(first).resolve())) == os.path.normcase(str(Path(second).resolve()))


def python_at(root: str) -> str:
    if not root:
        return ""
    root = Path(root)
    for relative in (("Scripts/python.exe", "bin/python", "python.exe") if os.name == "nt"
                     else ("bin/python", "Scripts/python.exe", "python")):
        path = root / relative
        if path.is_file():
            return str(path)
    return ""


def executable(value: str, project: Path, env: Mapping[str, str]) -> str:
    if not isinstance(value, str):
        raise RunnerError("The selected Python executable must be a path string")
    value = expand(value, project, env)
    path = Path(value).expanduser()
    if path.is_absolute() or path.parent != Path("."):
        path = path if path.is_absolute() else project / path
        if not path.is_file():
            raise RunnerError(f"Python executable does not exist: {path}")
        # Preserve the executable symlink: resolving a POSIX venv's bin/python
        # would switch to the system interpreter and lose its installed modules.
        return str(path.absolute())
    found = shutil.which(value, path=env.get("PATH", ""))
    if not found:
        raise RunnerError(f"Python executable was not found: {value}")
    return str(Path(found).absolute())


def sdk_version(root: Path) -> str:
    version_file = root / "tools/cmake/version.cmake"
    if not (root / "tools/idf.py").is_file() or not version_file.is_file():
        raise RunnerError(f"Select an ESP-IDF installation containing tools/idf.py: {root}")
    text = version_file.read_text(encoding="utf-8-sig")
    parts = []
    for component in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(r"set\s*\(\s*IDF_VERSION_" + component + r"\s+[\"']?(\d+)", text)
        if not match:
            raise RunnerError(f"Cannot read the ESP-IDF version from {version_file}")
        parts.append(int(match[1]))
    if parts[:2] != [6, 1]:
        raise RunnerError(f"ESP-OS requires ESP-IDF 6.1.x; selected {'.'.join(map(str, parts))} at {root}")
    return ".".join(map(str, parts))


def load_preset(project: Path, env: Mapping[str, str]) -> dict:
    """Resolve includes and inheritance for the named espos configure preset."""
    presets, visited = {}, set()

    def visit(path):
        path = path.resolve()
        if path in visited:
            return
        visited.add(path)
        if not path.is_file():
            raise RunnerError(f"Missing CMake preset file: {path}")
        document = read_jsonc(path)
        includes = document.get("include", [])
        if isinstance(includes, str):
            includes = [includes]
        if not isinstance(includes, list) or any(not isinstance(item, str) for item in includes):
            raise RunnerError(f"Invalid CMake preset include list in {path}")
        for item in includes:
            include = Path(expand(item, project, env, strict=True))
            visit(include if include.is_absolute() else path.parent / include)
        for preset in document.get("configurePresets", []):
            if not isinstance(preset, dict) or not isinstance(preset.get("name"), str):
                raise RunnerError(f"Invalid configure preset in {path}")
            name = preset["name"]
            if name in presets:
                raise RunnerError(f"Duplicate CMake configure preset: {name}")
            presets[name] = preset

    if (project / "CMakePresets.json").is_file():
        visit(project / "CMakePresets.json")
    if (project / "CMakeUserPresets.json").is_file():
        visit(project / "CMakeUserPresets.json")
    if "espos" not in presets:
        return {}

    def inherit(name, stack):
        if name in stack:
            raise RunnerError("Cyclic CMake preset inheritance")
        if name not in presets:
            raise RunnerError(f"Unknown inherited CMake preset: {name}")
        preset, merged = presets[name], {}
        parents = preset.get("inherits", [])
        if isinstance(parents, str):
            parents = [parents]
        if not isinstance(parents, list) or any(not isinstance(item, str) for item in parents):
            raise RunnerError("CMake preset inherits must be a name or an array of names")
        for parent in reversed(parents):
            base = inherit(parent, stack + [name])
            for key, value in base.items():
                if key in ("cacheVariables", "environment"):
                    merged.setdefault(key, {}).update(value)
                else:
                    merged[key] = value
        for key, value in preset.items():
            if key in ("cacheVariables", "environment"):
                if not isinstance(value, dict):
                    raise RunnerError(f"CMake preset {key} must be an object")
                merged.setdefault(key, {}).update(value)
            else:
                merged[key] = value
        return merged

    return inherit("espos", [])


def find_source(project: Path, explicit: str, env: Mapping[str, str]) -> Path | None:
    candidates = [path_value(explicit, project, env)] if explicit else []
    if not explicit:
        for start in (project, Path(__file__).resolve()):
            for root in (start, *start.parents):
                candidates.extend((root, root / "ESPOS"))
    for root in candidates:
        if (root / "tools/qemu/prepare.py").is_file() and (root / "Keyboard/QemuDisplayEsp.cpp").is_file():
            return root.resolve()
    if explicit:
        raise RunnerError("ESP-OS source root must contain tools/qemu/prepare.py and Keyboard/QemuDisplayEsp.cpp")
    return None


def cache_text(value) -> str:
    if isinstance(value, dict):
        value = value.get("value")
    if isinstance(value, bool):
        return "ON" if value else "OFF"
    if isinstance(value, (str, int, float)):
        return str(value)
    raise RunnerError("CMake cache values must be strings, numbers, booleans or typed values")


@dataclass
class Command:
    label: str
    argv: list[str]


@dataclass
class Plan:
    project: Path
    action: str
    python: str
    environment: dict[str, str] = field(repr=False)
    commands: list[Command] = field(default_factory=list)
    sdk: Path | None = None
    sdk_version: str = ""
    target: str = "esp32s3"
    generated_environment: bool = False
    export_command: list[str] | None = None
    debug: dict | None = None

    def safe_dict(self) -> dict:
        """Do not serialize inherited environment, PATH contents, or custom -D values."""
        def sanitized(argv):
            result = []
            for argument in argv:
                if argument.startswith("-D") and "=" in argument:
                    key = argument[2:].split("=", 1)[0].split(":", 1)[0]
                    if key not in SAFE_CACHE:
                        argument = argument.split("=", 1)[0] + "=<redacted>"
                result.append(argument)
            return result
        commands = ([{"label": "Export selected SDK tools", "argv": self.export_command}]
                    if self.export_command else [])
        commands.extend({"label": command.label, "argv": sanitized(command.argv)} for command in self.commands)
        result = {
            "project": str(self.project), "action": self.action, "python": self.python,
            "sdk": str(self.sdk) if self.sdk else None, "sdkVersion": self.sdk_version,
            "target": self.target, "usesProjectEnvironment": self.generated_environment,
            "environment": {key: self.environment[key] for key in sorted(SAFE_ENV)
                            if key in self.environment},
            "pathEntryCount": len(self.environment.get("PATH", "").split(os.pathsep)),
            "commands": commands,
        }
        if self.debug is not None:
            result["debug"] = self.debug
        return result


def debug_metadata(build: Path, sdk: Path, tools: Path | None, python: str, port: int, env: dict) -> dict:
    """Read exact selected-SDK tool pins and the built application's ELF name.

    No activation/GDB program is executed, and no arbitrary PATH debugger is
    selected. Missing first-build outputs remain empty until a post-build plan.
    """
    gdb = ""
    tool_manifest = sdk / "tools/tools.json"
    if tools and tool_manifest.is_file():
        manifest = read_jsonc(tool_manifest)
        for tool in manifest.get("tools", []):
            if not isinstance(tool, dict) or tool.get("name") not in ("xtensa-esp-elf-gdb", "xtensa-esp32s3-elf-gdb"):
                continue
            for version in tool.get("versions", []):
                if not isinstance(version, dict) or version.get("status") != "recommended" or not isinstance(version.get("name"), str):
                    continue
                package = tools / "tools" / tool["name"] / version["name"]
                for parts in tool.get("export_paths", []):
                    if not isinstance(parts, list) or any(not isinstance(part, str) or part in ("", ".", "..") or "/" in part or "\\" in part for part in parts):
                        continue
                    for name in ("xtensa-esp32s3-elf-gdb", "xtensa-esp-elf-gdb"):
                        candidate = package.joinpath(*parts) / (name + (".exe" if os.name == "nt" else ""))
                        if candidate.is_file() and candidate.resolve().is_relative_to(tools.resolve()):
                            gdb = str(candidate.resolve())
                            break
                    if gdb:
                        break
                if gdb:
                    break
    elf = ""
    description = build / "project_description.json"
    if description.is_file():
        if not description.resolve().is_relative_to(build):
            raise RunnerError("QEMU debug project description redirects outside its build directory")
        document = read_jsonc(description)
        name = document.get("app_elf")
        if isinstance(name, str) and name:
            candidate = (build / name).resolve()
            if not candidate.is_relative_to(build):
                raise RunnerError("QEMU debug ELF must stay inside its isolated build directory")
            if candidate.is_file():
                elf = str(candidate)
    debugger_environment = {key: env[key] for key in SAFE_ENV if key in env}
    debugger_environment.update(PYTHONNOUSERSITE="1", PYTHONUTF8="1")
    if gdb:
        debugger_environment["PATH"] = os.pathsep.join(dict.fromkeys((str(Path(gdb).parent), str(Path(python).parent))))
    return {"gdbPath": gdb, "elfPath": elf, "gdbPort": port, "buildDirectory": str(build),
            "debuggerEnvironment": debugger_environment}


def check_debug_port(port: int):
    with socket.socket() as reservation:
        try:
            reservation.bind(("127.0.0.1", port))
        except OSError as error:
            raise RunnerError(f"QEMU GDB port 127.0.0.1:{port} is already in use; select another debug port") from error


def build_plan(args, environ: Mapping[str, str] | None = None) -> Plan:
    inherited = dict(os.environ if environ is None else environ)
    # Windows environment variables are case insensitive; normalize just PATH.
    if "PATH" not in inherited:
        inherited["PATH"] = inherited.get("Path", "")
    project = Path(args.project).expanduser().resolve()
    if not project.is_dir() or not (project / "espos.yaml").is_file():
        raise RunnerError("Select an ESP-OS project directory containing espos.yaml")
    if args.action == "flash" and not (args.port and args.port.strip()):
        raise RunnerError("Flashing requires an explicit serial port (--port), for example COM3 or /dev/ttyUSB0")
    if not 1 <= args.baud <= 4_000_000:
        raise RunnerError("Baud rate must be between 1 and 4000000")
    if not 1 <= args.trace_port <= 65535:
        raise RunnerError("QEMU trace port must be between 1 and 65535")
    if not 1 <= args.gdb_port <= 65535:
        raise RunnerError("QEMU GDB port must be between 1 and 65535")
    if args.action == "qemu-debug" and args.gdb_port == args.trace_port:
        raise RunnerError("QEMU GDB and trace ports must be different")
    if args.debug_session is not None and not re.fullmatch(r"[A-Za-z0-9_-]{1,96}", args.debug_session):
        raise RunnerError("Debug session token must contain 1..96 letters, digits, underscores or hyphens")
    settings_path = project / ".vscode/settings.json"
    settings = read_jsonc(settings_path) if settings_path.is_file() else {}
    cmake_env = settings.get("cmake.environment", {})
    if not isinstance(cmake_env, dict) or any(not isinstance(key, str) or not isinstance(value, str)
                                              for key, value in cmake_env.items()):
        raise RunnerError("cmake.environment must be an object containing string values")
    configured_env = {key: expand(value, project, inherited, inherited=inherited)
                      for key, value in cmake_env.items()}
    setup = settings.get("idf.currentSetup", "")
    if isinstance(setup, dict):
        setup = setup.get("espIdfPath", "") or setup.get("idfPath", "")
    sdk_selected = (args.idf_path or setup or settings.get("idf.espIdfPathWin", "")
                    or settings.get("idf.espIdfPath", "") or configured_env.get("IDF_PATH", "")
                    or inherited.get("IDF_PATH", ""))
    sdk = path_value(sdk_selected, project, inherited) if sdk_selected else None
    if args.action != "validate" and sdk is None:
        raise RunnerError("Select ESP-IDF 6.1.x in ESP-OS settings, the project's IDF settings, or IDF_PATH")
    version = sdk_version(sdk) if sdk and args.action != "validate" else ""
    tools_selected = (args.tools_path or settings.get("idf.toolsPathWin", "")
                      or settings.get("idf.toolsPath", "") or configured_env.get("IDF_TOOLS_PATH", "")
                      or inherited.get("IDF_TOOLS_PATH", ""))
    tools = path_value(tools_selected, project, inherited) if tools_selected else None
    # Python selection and PATH completeness are separate. A project can select
    # a valid SDK/Python without persisting the exported compiler PATH. In that
    # case retain its Python and ask idf_tools to construct the missing PATH.
    project_toolchain_matches = bool(sdk and same_path(sdk, configured_env.get("IDF_PATH"))
        and (not tools or not configured_env.get("IDF_TOOLS_PATH")
             or same_path(tools, configured_env.get("IDF_TOOLS_PATH"))))
    use_generated = bool(project_toolchain_matches and configured_env.get("PATH"))
    env = dict(inherited)
    if use_generated or args.action == "validate":
        env.update(configured_env)
    if sdk:
        env["IDF_PATH"] = str(sdk)
    if tools:
        env["IDF_TOOLS_PATH"] = str(tools)
    # Explicit SDK switches must not keep the old selected virtual environment.
    project_python_env = configured_env.get("IDF_PYTHON_ENV_PATH", "") if project_toolchain_matches or args.action == "validate" else ""
    configure_args = settings.get("cmake.configureArgs", [])
    if not isinstance(configure_args, list) or any(not isinstance(item, str) for item in configure_args):
        raise RunnerError("cmake.configureArgs must be an array of strings")
    configured_python = next((item.split("=", 1)[1] for item in configure_args
                              if item.startswith(("-DPYTHON=", "-DPYTHON:FILEPATH="))), "")
    python_selected = (args.python or settings.get("idf.pythonBinPathWin", "")
                       or settings.get("idf.pythonBinPath", "")
                       or (configured_python if project_toolchain_matches or args.action == "validate" else "")
                       or python_at(project_python_env)
                       or python_at(inherited.get("IDF_PYTHON_ENV_PATH", "")) or sys.executable)
    python = executable(python_selected, project, env)
    python_root = Path(python).parent
    if python_root.name.lower() in ("scripts", "bin"):
        python_root = python_root.parent
    env["IDF_PYTHON_ENV_PATH"] = str(python_root)
    env.update(PYTHONUTF8="1", PYTHONNOUSERSITE="1", PYTHONDONTWRITEBYTECODE="1")
    # A PATH key can be spelled differently on Windows, but cannot occur twice.
    env.pop("Path", None)
    prefix = [str(Path(python).parent)]
    cmake_path = settings.get("cmake.cmakePath", "")
    if cmake_path and use_generated:
        prefix.append(str(path_value(cmake_path, project, env).parent))
    env["PATH"] = os.pathsep.join(prefix + [env.get("PATH", "")])
    preset = load_preset(project, env)
    preset_env = preset.get("environment", {})
    for key, value in preset_env.items():
        if value is None:
            env.pop(key, None)
        elif isinstance(value, str):
            env[key] = expand(value, project, env, inherited=inherited, strict=True)
        else:
            raise RunnerError("CMake preset environment entries must be strings or null")
    cache = {}
    for key, value in preset.get("cacheVariables", {}).items():
        if value is not None:
            cache[key] = expand(cache_text(value), project, env, inherited=inherited, strict=True)
    for item in configure_args:
        if item.startswith("-D") and "=" in item:
            key, value = item[2:].split("=", 1)
            # Only tool selection belongs here; board/project settings come from the preset.
            if key.split(":", 1)[0] == "CMAKE_MAKE_PROGRAM" and use_generated:
                cache[key] = expand(value, project, env, inherited=inherited, strict=True)
    metadata = read_jsonc(project / "project.json") if (project / "project.json").is_file() else {}
    target = cache.get("IDF_TARGET") or env.get("IDF_TARGET") or metadata.get("target", "esp32s3")
    if not isinstance(target, str) or not re.fullmatch(r"esp32[a-z0-9]*", target):
        raise RunnerError("Invalid ESP-IDF target in project settings")
    env["IDF_TARGET"] = cache["IDF_TARGET"] = target
    env["IDF_COMPONENT_MANAGER"] = env.get("IDF_COMPONENT_MANAGER", "1")
    env["IDF_PYTHON_CHECK_CONSTRAINTS"] = "1"
    # Explicit selections always win over preset environment/cache tool paths.
    if sdk:
        env["IDF_PATH"] = str(sdk)
    if tools:
        env["IDF_TOOLS_PATH"] = str(tools)
    env["IDF_PYTHON_ENV_PATH"] = str(python_root)
    cache["PYTHON"] = python
    config = path_value(cache.get("ESPOS_CONFIG", "espos.yaml"), project, env)
    build = path_value(args.build_dir or preset.get("binaryDir", "build"), project, env)
    source = find_source(project, args.source_root or "", env)
    plan = Plan(project, args.action, python, env, sdk=sdk, sdk_version=version,
                target=target, generated_environment=use_generated)
    if args.action != "validate" and not use_generated:
        exporter = sdk / "tools/idf_tools.py"
        if not exporter.is_file():
            raise RunnerError(f"SDK tool environment exporter is missing: {exporter}")
        plan.export_command = [python, "-B", str(exporter), "export", "--format", "key-value"]

    def add(label, argv):
        plan.commands.append(Command(label, list(map(str, argv))))

    def prepare(configuration):
        # Invoke this module in the selected Python so the host extension's own
        # Python installation never has to import project-specific dependencies.
        add("Validate configuration and prepare pinned keyboard dependency", [
            python, "-B", str(Path(__file__).resolve()), "--project", project,
            "--action", "build", "--_prepare-build", configuration, "--_target", target])

    if args.action == "validate":
        validator = project / "tools/python/espos_config.py"
        if not validator.is_file():
            raise RunnerError("Project configuration validator is missing; regenerate the project")
        add("Validate ESP-OS configuration (read only)", [python, "-B", validator, "validate", config, "--target", target])
        return plan
    if args.action in ("qemu", "qemu-debug"):
        if target != "esp32s3":
            raise RunnerError("Graphical ESP-OS QEMU currently supports ESP32-S3 only; hardware build settings were not changed")
        if source is None:
            raise RunnerError("Select the ESP-OS source root to use its tools/qemu backend")
        qemu_executable = path_value(args.qemu_executable, project, env) if args.qemu_executable else None
        if qemu_executable is not None and not qemu_executable.is_file():
            raise RunnerError("The selected QEMU executable does not exist (--qemu-executable)")
        creator = path_value(args.creator, project, env) if args.creator else source / "build/project-creator/bin" / ("ESPOSProjectCreator.exe" if os.name == "nt" else "ESPOSProjectCreator")
        if not creator.is_file():
            raise RunnerError("Select the built Project Creator executable for the graphical QEMU viewer (--creator)")
        trace_viewer = path_value(args.trace_viewer, project, env) if args.trace_viewer else None
        if trace_viewer is not None and not trace_viewer.is_file():
            raise RunnerError("The selected QEMU trace viewer executable does not exist (--trace-viewer)")
        state = project / ".creator/qemu"
        build, config = (state / "build-native").resolve(), (state / "config.yaml").resolve()
        sdkconfig, defaults = (state / "sdkconfig-native").resolve(), (state / "sdkconfig.defaults").resolve()
        for path in (state.resolve(), build, config, sdkconfig, defaults):
            if not path.is_relative_to(project):
                raise RunnerError("QEMU paths must stay inside the selected project; check .creator symlinks")
        add("Prepare isolated QEMU configuration", [python, "-B", source / "tools/qemu/prepare.py",
            "--project", project, "--source", source, "--live-trace"])
        cache.update(ESPOS_QEMU_DISPLAY="ON", ESPOS_CONFIG=str(config), SDKCONFIG=str(sdkconfig), SDKCONFIG_DEFAULTS=str(defaults))
        prepare(config)
        add("Build isolated QEMU firmware", [python, "-B", sdk / "tools/idf.py", "-B", build,
            *["-D" + key + "=" + value for key, value in cache.items()], "build"])
        add("Run graphical QEMU and live trace", [python, "-B", source / "tools/qemu/run.py",
            "--project", project, "--target", target, "--graphics", "--viewer-executable", creator,
            "--build-dir", build, "--sdkconfig", sdkconfig, "--trace-port", args.trace_port])
        if trace_viewer is not None:
            plan.commands[-1].argv.extend(("--trace-viewer", str(trace_viewer)))
        if qemu_executable is not None:
            plan.commands[-1].argv.extend(("--qemu-executable", str(qemu_executable)))
        if args.action == "qemu-debug":
            plan.commands[-1].argv.extend(("--gdb-port", str(args.gdb_port), "--wait-gdb"))
            if args.debug_session:
                plan.commands[-1].argv.extend(("--debug-session", args.debug_session))
            plan.debug = debug_metadata(build, sdk, tools, python, args.gdb_port, env)
        return plan
    if args.action in ("configure", "build", "flash", "menuconfig"):
        prepare(config)
    command = [python, "-B", str(sdk / "tools/idf.py"), "-B", str(build)]
    if args.action != "monitor":
        command.extend("-D" + key + "=" + value for key, value in cache.items())
    if args.port and args.action in ("flash", "monitor"):
        command.extend(("-p", args.port))
    if args.action in ("flash", "monitor"):
        command.extend(("-b", str(args.baud)))
    command.append("reconfigure" if args.action == "configure" else args.action)
    add("ESP-IDF " + args.action, command)
    return plan


def parse_export(output: str, env: Mapping[str, str]) -> dict[str, str]:
    """Interpret idf_tools key=value output as data, including its PATH marker."""
    result = {}
    for line in output.splitlines():
        if not line.strip():
            continue
        key, separator, value = line.partition("=")
        if not separator or not ENV_NAME.fullmatch(key):
            raise RunnerError("Unexpected output from ESP-IDF tools export; expected key=value records")
        if "\x00" in value:
            raise RunnerError("Invalid NUL in ESP-IDF tools export")
        value = value.replace("%PATH%", env.get("PATH", ""))
        value = re.sub(r"\$\{PATH\}|\$PATH\b", lambda match: env.get("PATH", ""), value)
        result[key] = value
    return result


def execute(plan: Plan) -> int:
    if plan.action == "qemu-debug":
        check_debug_port(plan.debug["gdbPort"])
    env = dict(plan.environment)
    if plan.export_command:
        print("ESP-OS: Resolving selected ESP-IDF tool environment", flush=True)
        exported = run_owned(plan.export_command, cwd=plan.project, env=env,
                                  capture_output=True, text=True, encoding="utf-8", errors="replace", shell=False)
        if exported.returncode:
            # SDK diagnostics may contain URLs with access credentials. Let the
            # user run the normal installer rather than echoing arbitrary output.
            raise RunnerError("ESP-IDF tool export failed. Install the selected SDK's tools/Python environment and try again")
        selected = {key: env[key] for key in SAFE_ENV if key in env}
        env.update(parse_export(exported.stdout, env))
        env.update(selected)
        env["PATH"] = str(Path(plan.python).parent) + os.pathsep + env.get("PATH", "")
    for command in plan.commands:
        print("ESP-OS: " + command.label, flush=True)
        result = run_owned(command.argv, cwd=plan.project, env=env, shell=False)
        if result.returncode:
            return result.returncode
    return 0


def prepare_build(project: Path, config: Path, target: str) -> int:
    """Use the same conditional keyboard bootstrap as native Project Creator."""
    validator_dir = project / "tools/python"
    if not (validator_dir / "espos_config.py").is_file():
        raise RunnerError("Project validator is missing; regenerate the project")
    sys.path.insert(0, str(validator_dir))
    try:
        import espos_config
    except (ImportError, SystemExit) as error:
        raise RunnerError("Install project configuration dependencies with the selected SDK Python: "
                          "python -m pip install -r tools/python/requirements.txt") from error
    configuration = espos_config.load_configuration(config, target)
    if (project / "tools/advanced_keyboard_dependency.cmake").is_file() and (
            configuration.profile == "full" or configuration.lvgl_enabled):
        setup = project / "tools/setup_advanced_keyboard.py"
        if not setup.is_file() or not (project / "advanced-keyboard.lock.json").is_file():
            raise RunnerError("AdvancedKeyboard dependency bootstrap is missing; regenerate the project")
        print("ESP-OS: Preparing pinned AdvancedKeyboard checkout", flush=True)
        result = subprocess.run([sys.executable, "-B", str(setup), "--project-root", str(project),
                                 "--kind", "espos", "--init"], cwd=project, shell=False)
        return result.returncode
    return 0


def argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", required=True, help="ESP-OS project directory containing espos.yaml")
    parser.add_argument("--action", required=True, choices=("configure", "build", "flash", "monitor", "menuconfig", "qemu", "qemu-debug", "validate"))
    parser.add_argument("--idf-path", help="Selected ESP-IDF 6.1.x installation")
    parser.add_argument("--python", help="Selected SDK Python executable")
    parser.add_argument("--tools-path", help="Selected ESP-IDF tools directory")
    parser.add_argument("--port", help="Serial port (mandatory for flash)")
    parser.add_argument("--baud", type=int, default=115200, help="Serial baud rate (default: 115200)")
    parser.add_argument("--build-dir", help="Build directory (default: espos preset binaryDir, otherwise build)")
    parser.add_argument("--source-root", help="ESP-OS firmware source root containing tools/qemu")
    parser.add_argument("--creator", help="Project Creator executable for the graphical QEMU viewer")
    parser.add_argument("--trace-viewer", help="Optional trace viewer executable for live QEMU tracing")
    parser.add_argument("--trace-port", type=int, default=45678, help="QEMU live trace TCP port (default: 45678)")
    parser.add_argument("--qemu-executable", help="Explicit QEMU executable, including an extension-bundled runtime")
    parser.add_argument("--gdb-port", type=int, default=3333, help="QEMU loopback GDB port (default: 3333)")
    parser.add_argument("--debug-session", help="Unique token for the owned debug-ready.json handshake")
    parser.add_argument("--dry-run", action="store_true", help="Print a safe JSON command plan without running tools or writing files")
    parser.add_argument("--_prepare-build", help=argparse.SUPPRESS)
    parser.add_argument("--_target", default="esp32s3", help=argparse.SUPPRESS)
    return parser


def main(argv=None) -> int:
    args = argument_parser().parse_args(argv)
    try:
        with cancellation_signals():
            if args._prepare_build:
                if args.dry_run:
                    raise RunnerError("Internal preparation cannot be combined with --dry-run")
                return prepare_build(Path(args.project).resolve(), Path(args._prepare_build).resolve(), args._target)
            plan = build_plan(args)
            if args.dry_run:
                print(json.dumps(plan.safe_dict(), indent=2, ensure_ascii=False))
                return 0
            return execute(plan)
    except (RunnerError, OSError, ValueError) as error:
        print("ESP-OS: " + str(error), file=sys.stderr)
        return 2
    except (KeyboardInterrupt, TaskCancelled) as error:
        # We only inherit/cancel our own terminal children; no PID or process-name
        # search is used, so unrelated QEMU or serial sessions stay untouched.
        print("ESP-OS: Task interrupted", file=sys.stderr)
        return 128 + error.signum if isinstance(error, TaskCancelled) else 130


if __name__ == "__main__":
    raise SystemExit(main())
