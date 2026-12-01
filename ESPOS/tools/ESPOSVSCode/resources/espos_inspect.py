"""Read existing ESP-IDF build artifacts; never configure, build, or access serial ports."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

import espos_runner as runner


def selected_plan(args):
    values = ["--project", args.project, "--action", "build"]
    for flag, value in (("--idf-path", args.idf_path), ("--python", args.python),
                        ("--tools-path", args.tools_path), ("--build-dir", args.build_dir)):
        if value:
            values.extend((flag, value))
    plan = runner.build_plan(runner.argument_parser().parse_args(values))
    command = plan.commands[-1].argv
    idf = next(index for index, value in enumerate(command) if value.replace("\\", "/").endswith("/tools/idf.py"))
    build = Path(command[command.index("-B", idf + 1) + 1]).resolve()
    return plan, build


def checked_file(value, label):
    filename = Path(value).expanduser().resolve(strict=True)
    if not filename.is_file():
        raise ValueError(label + " must be a regular file")
    return filename


def artifact(build, explicit, suffix, key):
    if explicit:
        return checked_file(explicit, suffix + " input")
    description = build / "project_description.json"
    if description.is_file():
        data = json.loads(description.read_text(encoding="utf-8"))
        name = data.get(key)
        if isinstance(name, str) and name:
            candidate = (build / name).resolve()
            if not candidate.is_relative_to(build):
                raise ValueError("Build artifact redirects outside its build directory")
            if candidate.is_file():
                return candidate
        elf = data.get("app_elf")
        if suffix == ".map" and isinstance(elf, str) and elf:
            candidate = (build / elf).with_suffix(".map").resolve()
            if not candidate.is_relative_to(build):
                raise ValueError("Build map redirects outside its build directory")
            if candidate.is_file():
                return candidate
    files = sorted(build.glob("*" + suffix)) if build.is_dir() else []
    if len(files) != 1:
        raise ValueError(f"Select an existing {suffix} file, or build the project first: {build}")
    candidate = files[0].resolve(strict=True)
    if not candidate.is_relative_to(build):
        raise ValueError("Build artifact redirects outside its build directory")
    return candidate


def invoke(plan, argv, env=None, timeout=180):
    result = runner.run_owned(list(map(str, argv)), cwd=plan.project,
                             env=env or plan.environment, capture_output=True,
                             text=True, encoding="utf-8", errors="replace",
                             timeout=timeout, shell=False)
    if result.returncode:
        message = (result.stderr or result.stdout).strip()[-12000:]
        raise ValueError(message or f"Inspection tool exited with code {result.returncode}")
    return result.stdout


def size_report(plan, build, args):
    filename = artifact(build, args.map_file, ".map", "app_map")
    reports = {}
    for name, option in (("summary", None), ("components", "--archives"), ("files", "--files")):
        argv = [plan.python, "-B", "-m", "esp_idf_size", "--format", "json2", "--no-color"]
        if option:
            argv.append(option)
        argv.append(str(filename))
        reports[name] = json.loads(invoke(plan, argv))
    return {"kind": "size", "project": str(plan.project), "buildDirectory": str(build),
            "mapFile": str(filename), "target": plan.target, **reports}


def gdb_executable(plan):
    tools_text = plan.environment.get("IDF_TOOLS_PATH")
    if not tools_text:
        raise ValueError("Select the ESP-IDF tools directory before decoding a crash")
    tools = Path(tools_text).resolve()
    xtensa = plan.target in ("esp32", "esp32s2", "esp32s3")
    prefix = "xtensa-esp-elf-gdb" if xtensa else "riscv32-esp-elf-gdb"
    manifest = json.loads((plan.sdk / "tools/tools.json").read_text(encoding="utf-8"))
    for tool in manifest.get("tools", []):
        if tool.get("name") != prefix:
            continue
        for version in tool.get("versions", []):
            if version.get("status") != "recommended":
                continue
            for parts in tool.get("export_paths", []):
                if not isinstance(parts, list) or any(not isinstance(part, str) or part in ("", ".", "..") or "/" in part or "\\" in part for part in parts):
                    continue
                names = ([f"xtensa-{plan.target}-elf-gdb", prefix] if xtensa else [prefix])
                for name in names:
                    candidate = tools.joinpath("tools", prefix, version["name"], *parts, name + (".exe" if os.name == "nt" else ""))
                    if candidate.is_file() and candidate.resolve().is_relative_to(tools):
                        return candidate.resolve()
    raise ValueError("The GDB version required by the selected ESP-IDF is not installed")


def crash_report(plan, build, args):
    if not args.core_file:
        raise ValueError("Select a local crash dump; automatic serial/flash reads are disabled")
    core = checked_file(args.core_file, "Crash dump")
    if core.stat().st_size > 64 * 1024 * 1024:
        raise ValueError("Crash dump exceeds the 64 MiB analysis limit")
    elf = artifact(build, args.elf_file, ".elf", "app_elf")
    gdb = gdb_executable(plan)
    env = dict(plan.environment)
    if plan.export_command:
        try:
            output = invoke(plan, plan.export_command)
        except ValueError:
            raise ValueError('The selected SDK tool environment could not be exported; check its installation') from None
        selected = {key: env[key] for key in runner.SAFE_ENV if key in env}
        env.update(runner.parse_export(output, env))
        env.update(selected)
    env["PATH"] = str(gdb.parent) + os.pathsep + str(Path(plan.python).parent) + os.pathsep + env.get("PATH", "")
    output = invoke(plan, [plan.python, "-B", "-m", "esp_coredump", "--chip", plan.target,
                          "info_corefile", "--core", core, "--core-format", args.core_format,
                          "--gdb", gdb, elf], env=env)
    return {"kind": "crash", "project": str(plan.project), "buildDirectory": str(build),
            "coreFile": str(core), "elfFile": str(elf), "target": plan.target, "text": output}


def parser():
    result = argparse.ArgumentParser(description=__doc__)
    result.add_argument("--project", required=True)
    result.add_argument("--mode", choices=("size", "crash"), required=True)
    for name in ("idf-path", "python", "tools-path", "build-dir", "map-file", "core-file", "elf-file"):
        result.add_argument("--" + name)
    result.add_argument("--core-format", choices=("auto", "raw", "elf", "b64"), default="auto")
    return result


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        with runner.cancellation_signals():
            plan, build = selected_plan(args)
            result = size_report(plan, build, args) if args.mode == "size" else crash_report(plan, build, args)
            print(json.dumps(result, ensure_ascii=False))
        return 0
    except (runner.RunnerError, OSError, ValueError, subprocess.SubprocessError) as error:
        print("ESP-OS inspection: " + str(error), file=sys.stderr)
        return 2
    except (KeyboardInterrupt, runner.TaskCancelled):
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
