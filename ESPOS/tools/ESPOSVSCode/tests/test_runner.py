"""Isolated runner tests: fake SDKs and subprocesses; never flash or start QEMU."""
import contextlib
import importlib.util
import io
import json
import os
import socket
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch


MODULE = Path(__file__).resolve().parents[1] / "resources/espos_runner.py"
SPEC = importlib.util.spec_from_file_location("espos_runner", MODULE)
runner = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = runner
SPEC.loader.exec_module(runner)


class RunnerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="ESP OS runner & ")
        self.root = Path(self.temporary.name).resolve()
        self.project = self.root / "my project & test"
        self.project.mkdir()
        self.write(self.project / "espos.yaml", "espos:\n  name: example\n  profile: minimal\n")
        self.write(self.project / "tools/python/espos_config.py", "# fake read-only validator\n")
        self.sdk = self.make_sdk("SDK 6.1 & selected")
        self.python = self.root / "venv & selected/Scripts/python.exe"
        self.write(self.python, "fake SDK Python")
        self.tools = self.root / "tools & selected"
        self.tools.mkdir()
        self.environment = {"PATH": os.pathsep.join(("inherited-tools", "private-path")),
                            "DO_NOT_PRINT": "secret-inherited-token"}
        self.settings({"cmake.environment": {
            "IDF_PATH": str(self.sdk), "IDF_TOOLS_PATH": str(self.tools),
            "IDF_PYTHON_ENV_PATH": str(self.python.parent.parent),
            "PATH": "generated-tools" + os.pathsep + "${env:PATH}",
        }})
        self.preset({"IDF_TARGET": "esp32s3", "SDKCONFIG": "${sourceDir}/sdkconfig",
                     "SDKCONFIG_DEFAULTS": "${sourceDir}/sdkconfig.board.defaults",
                     "ESPOS_CONFIG": "${sourceDir}/espos.yaml"})

    def tearDown(self):
        self.temporary.cleanup()

    @staticmethod
    def write(path, content):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def make_sdk(self, name, major=6, minor=1, patch_version=1):
        sdk = self.root / name
        self.write(sdk / "tools/idf.py", "# fake IDF entry point")
        self.write(sdk / "tools/idf_tools.py", "# fake SDK tools exporter")
        self.write(sdk / "tools/cmake/version.cmake", f"set(IDF_VERSION_MAJOR {major})\n"
                   f"set(IDF_VERSION_MINOR {minor})\nset(IDF_VERSION_PATCH {patch_version})\n")
        return sdk

    def settings(self, values):
        self.write(self.project / ".vscode/settings.json", json.dumps(values))

    def preset(self, cache, **extra):
        self.write(self.project / "CMakePresets.json", json.dumps({"version": 3,
            "configurePresets": [{"name": "espos", "binaryDir": "${sourceDir}/build", "cacheVariables": cache, **extra}]}))

    def args(self, action="build", *extra):
        return runner.argument_parser().parse_args(["--project", str(self.project), "--action", action, *extra])

    def plan(self, action="build", *extra):
        return runner.build_plan(self.args(action, *extra), self.environment)

    def make_qemu(self):
        source = self.root / "ESP OS source & libraries"
        for name in ("tools/qemu/prepare.py", "tools/qemu/run.py", "Keyboard/QemuDisplayEsp.cpp"):
            self.write(source / name, "# fake QEMU support")
        creator = self.root / "GUI tools/Project Creator.exe"
        self.write(creator, "fake graphical viewer")
        return source, creator

    def test_project_environment_resolves_sdk_python_and_path(self):
        plan = self.plan()
        self.assertEqual(plan.sdk, self.sdk.resolve())
        self.assertEqual(plan.sdk_version, "6.1.1")
        self.assertEqual(plan.python, str(self.python.resolve()))
        self.assertTrue(plan.generated_environment)
        self.assertIsNone(plan.export_command)
        self.assertIn("generated-tools", plan.environment["PATH"])
        self.assertIn(self.environment["PATH"], plan.environment["PATH"])
        self.assertTrue(plan.environment["PATH"].startswith(str(self.python.parent)))

    def test_explicit_selections_override_project_and_inherited_values(self):
        other_sdk = self.make_sdk("SDK replacement")
        other_python = self.root / "another env/bin/python"
        self.write(other_python, "fake")
        other_tools = self.root / "another tools"
        self.environment.update(IDF_PATH="ignored SDK", IDF_TOOLS_PATH="ignored tools")
        plan = self.plan("build", "--idf-path", str(other_sdk), "--python", str(other_python),
                         "--tools-path", str(other_tools))
        self.assertEqual(plan.sdk, other_sdk.resolve())
        self.assertEqual(plan.python, str(other_python.resolve()))
        self.assertEqual(plan.environment["IDF_TOOLS_PATH"], str(other_tools.resolve()))
        self.assertFalse(plan.generated_environment)
        self.assertNotIn("generated-tools", plan.environment["PATH"])
        self.assertEqual(plan.export_command, [str(other_python.resolve()), "-B",
            str(other_sdk / "tools/idf_tools.py"), "export", "--format", "key-value"])

    def test_vscode_idf_settings_precede_inherited_environment(self):
        self.settings({"idf.currentSetup": str(self.sdk), "idf.pythonBinPathWin": str(self.python),
                       "idf.toolsPathWin": str(self.tools)})
        self.environment.update(IDF_PATH="bad inherited SDK", IDF_PYTHON_ENV_PATH="missing")
        plan = self.plan()
        self.assertEqual(plan.sdk, self.sdk.resolve())
        self.assertEqual(plan.python, str(self.python.resolve()))
        self.assertIsNotNone(plan.export_command)

    def test_environment_fallback(self):
        self.settings({})
        self.environment.update(IDF_PATH=str(self.sdk), IDF_PYTHON_ENV_PATH=str(self.python.parent.parent))
        self.assertEqual(self.plan().python, str(self.python.resolve()))

    def test_matching_project_python_without_generated_path_uses_sdk_export(self):
        self.settings({"cmake.environment": {"IDF_PATH": str(self.sdk),
            "IDF_TOOLS_PATH": str(self.tools), "IDF_PYTHON_ENV_PATH": str(self.python.parent.parent)}})
        plan = self.plan()
        self.assertEqual(plan.python, str(self.python))
        self.assertFalse(plan.generated_environment)
        self.assertIsNotNone(plan.export_command)
        self.assertEqual(plan.export_command[0], str(self.python))

    def test_matching_configure_python_without_generated_path_is_honored(self):
        self.settings({"cmake.environment": {"IDF_PATH": str(self.sdk), "IDF_TOOLS_PATH": str(self.tools)},
                       "cmake.configureArgs": ["-DPYTHON:FILEPATH=" + str(self.python)]})
        self.assertEqual(self.plan().python, str(self.python))

    def test_generated_python_does_not_carry_over_to_different_sdk(self):
        replacement = self.make_sdk("replacement SDK without matching project Python")
        self.settings({"cmake.environment": {"IDF_PATH": str(self.sdk),
            "IDF_TOOLS_PATH": str(self.tools), "IDF_PYTHON_ENV_PATH": str(self.python.parent.parent)},
            "cmake.configureArgs": ["-DPYTHON=" + str(self.python)]})
        plan = self.plan("build", "--idf-path", str(replacement))
        self.assertEqual(plan.python, str(Path(sys.executable).absolute()))
        self.assertNotEqual(plan.python, str(self.python))

    def test_generated_python_does_not_carry_over_to_different_tools(self):
        self.settings({"cmake.environment": {"IDF_PATH": str(self.sdk),
            "IDF_TOOLS_PATH": str(self.tools), "IDF_PYTHON_ENV_PATH": str(self.python.parent.parent),
            "PATH": "stale-compiler-tools"}, "cmake.configureArgs": ["-DPYTHON=" + str(self.python)]})
        plan = self.plan("build", "--tools-path", str(self.root / "replacement tools"))
        self.assertEqual(plan.python, str(Path(sys.executable).absolute()))
        self.assertFalse(plan.generated_environment)
        self.assertNotIn("stale-compiler-tools", plan.environment["PATH"])

    def test_wrong_sdk_version_rejected_before_subprocess(self):
        wrong = self.make_sdk("old SDK", major=5, minor=4)
        with patch.object(runner.subprocess, "run") as run:
            with self.assertRaisesRegex(runner.RunnerError, "requires ESP-IDF 6.1.x"):
                self.plan("build", "--idf-path", str(wrong))
        run.assert_not_called()

    def test_missing_sdk_is_actionable(self):
        self.settings({})
        with self.assertRaisesRegex(runner.RunnerError, "Select ESP-IDF"):
            self.plan()

    def test_jsonc_preserves_urls_and_comment_characters_inside_strings(self):
        self.write(self.project / ".vscode/settings.json", '{\n// comment\n"url":"https://x/a//b",'
                   '"path":"a/*keep*/b", /* block */ "items":[1,2,],\n}')
        settings = runner.read_jsonc(self.project / ".vscode/settings.json")
        self.assertEqual(settings, {"url": "https://x/a//b", "path": "a/*keep*/b", "items": [1, 2]})

    def test_invalid_jsonc_has_actionable_error(self):
        self.write(self.project / ".vscode/settings.json", '{ /* missing ending')
        with self.assertRaisesRegex(runner.RunnerError, "Unterminated comment"):
            self.plan()

    def test_board_preset_values_are_passed_as_single_arguments(self):
        plan = self.plan()
        arguments = plan.commands[-1].argv
        self.assertIn("-DSDKCONFIG_DEFAULTS=" + (self.project / "sdkconfig.board.defaults").as_posix(), arguments)
        self.assertIn("-DESPOS_CONFIG=" + (self.project / "espos.yaml").as_posix(), arguments)
        self.assertIn("-DPYTHON=" + str(self.python), arguments)
        self.assertEqual(arguments[-1], "build")
        self.assertIn(str(self.project / "build"), arguments)

    def test_explicit_build_dir_does_not_replace_sdkconfig(self):
        plan = self.plan("configure", "--build-dir", "build alternate")
        arguments = plan.commands[-1].argv
        self.assertIn(str(self.project / "build alternate"), arguments)
        self.assertIn("-DSDKCONFIG=" + (self.project / "sdkconfig").as_posix(), arguments)
        self.assertEqual(arguments[-1], "reconfigure")

    def test_preset_binary_directory_is_honored(self):
        self.preset({"IDF_TARGET": "esp32s3"}, binaryDir="${sourceDir}/custom build")
        self.assertIn(str(self.project / "custom build"), self.plan().commands[-1].argv)

    def test_typed_cache_values_and_environment_macros(self):
        self.environment["BOARD_DEFAULT"] = "board-specific.defaults"
        self.preset({"SDKCONFIG_DEFAULTS": "$env{BOARD_DEFAULT}", "IDF_TARGET": "esp32s3",
                     "CMAKE_EXPORT_COMPILE_COMMANDS": {"type": "BOOL", "value": True}})
        arguments = self.plan().commands[-1].argv
        self.assertIn("-DSDKCONFIG_DEFAULTS=board-specific.defaults", arguments)
        self.assertIn("-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", arguments)

    def test_preset_inheritance_includes_and_first_parent_priority(self):
        self.write(self.project / "base-presets.json", json.dumps({"configurePresets": [
            {"name": "one", "cacheVariables": {"IDF_TARGET": "esp32s3", "SDKCONFIG": "first"}},
            {"name": "two", "cacheVariables": {"IDF_TARGET": "esp32p4", "SDKCONFIG_DEFAULTS": "board"}}]}))
        self.write(self.project / "CMakePresets.json", json.dumps({"include": ["base-presets.json"],
            "configurePresets": [{"name": "espos", "inherits": ["one", "two"]}]}))
        plan = self.plan()
        self.assertEqual(plan.target, "esp32s3")
        self.assertIn("-DSDKCONFIG=first", plan.commands[-1].argv)
        self.assertIn("-DSDKCONFIG_DEFAULTS=board", plan.commands[-1].argv)

    def test_cyclic_preset_fails_cleanly(self):
        self.preset({}, inherits="espos")
        with self.assertRaisesRegex(runner.RunnerError, "Cyclic"):
            self.plan()

    def test_flash_requires_explicit_port(self):
        self.environment["ESPPORT"] = "COM99"
        with self.assertRaisesRegex(runner.RunnerError, "explicit serial port"):
            self.plan("flash")

    def test_serial_port_shell_characters_remain_single_argv_element(self):
        port = "COM3 & never-run $(touch test)"
        plan = self.plan("flash", "--port", port, "--baud", "460800")
        arguments = plan.commands[-1].argv
        self.assertEqual(arguments[arguments.index("-p") + 1], port)
        self.assertEqual(arguments[arguments.index("-b") + 1], "460800")
        self.assertEqual(arguments[-1], "flash")

    def test_monitor_does_not_prepare_dependencies_or_reconfigure(self):
        plan = self.plan("monitor", "--port", "COM3")
        self.assertEqual(len(plan.commands), 1)
        self.assertNotIn("--_prepare-build", plan.commands[0].argv)
        self.assertFalse(any(arg.startswith("-D") for arg in plan.commands[0].argv))

    def test_validation_needs_no_sdk_and_never_prepares_or_generates(self):
        self.settings({})
        args = self.args("validate", "--python", str(self.python))
        plan = runner.build_plan(args, {"PATH": "", "SECRET": "never log me"})
        self.assertIsNone(plan.sdk)
        self.assertIsNone(plan.export_command)
        self.assertEqual(len(plan.commands), 1)
        self.assertIn("validate", plan.commands[0].argv)
        self.assertNotIn("generate", plan.commands[0].argv)
        self.assertIn("-B", plan.commands[0].argv)

    def test_qemu_build_and_sdkconfig_are_isolated(self):
        source, creator = self.make_qemu()
        original = (self.project / "CMakePresets.json").read_bytes()
        plan = self.plan("qemu", "--source-root", str(source), "--creator", str(creator), "--trace-port", "45679")
        self.assertEqual(len(plan.commands), 4)
        prepare, dependency, build, run = (command.argv for command in plan.commands)
        state = self.project / ".creator/qemu"
        self.assertIn("--live-trace", prepare)
        self.assertIn(str(state / "config.yaml"), dependency)
        self.assertIn(str(state / "build-native"), build)
        self.assertIn("-DSDKCONFIG=" + str(state / "sdkconfig-native"), build)
        self.assertIn("-DSDKCONFIG_DEFAULTS=" + str(state / "sdkconfig.defaults"), build)
        self.assertIn("--graphics", run)
        self.assertIn(str(creator), run)
        self.assertIn("45679", run)
        self.assertEqual((self.project / "CMakePresets.json").read_bytes(), original)
        self.assertFalse(state.exists())

    def test_qemu_rejects_unsupported_target_without_touching_files(self):
        self.preset({"IDF_TARGET": "esp32p4"})
        source, creator = self.make_qemu()
        with self.assertRaisesRegex(runner.RunnerError, "ESP32-S3 only"):
            self.plan("qemu", "--source-root", str(source), "--creator", str(creator))
        self.assertFalse((self.project / ".creator").exists())

    def test_qemu_requires_built_graphical_viewer(self):
        source, creator = self.make_qemu()
        creator.unlink()
        with self.assertRaisesRegex(runner.RunnerError, "Project Creator executable"):
            self.plan("qemu", "--source-root", str(source), "--creator", str(creator))

    def test_dry_run_hides_secrets_and_never_runs_subprocess(self):
        self.preset({"IDF_TARGET": "esp32s3", "BROKER_PASSWORD": "secret-cache-password"})
        with patch.object(runner.subprocess, "run") as run:
            plan = self.plan()
            output = json.dumps(plan.safe_dict())
        run.assert_not_called()
        self.assertNotIn("secret-inherited-token", output)
        self.assertNotIn("secret-cache-password", output)
        self.assertNotIn("private-path", output)
        self.assertIn("<redacted>", output)

    def test_export_parser_handles_both_path_markers_without_evaluation(self):
        for marker in ("%PATH%", "$PATH", "${PATH}"):
            result = runner.parse_export("PATH=sdk-bin" + os.pathsep + marker + "\nESP_ROM_ELF_DIR=/sdk/rom\n", {"PATH": "host-bin"})
            self.assertEqual(result["PATH"], "sdk-bin" + os.pathsep + "host-bin")
        self.assertEqual(runner.parse_export("VALUE=$(never-run); & also-never-run\n", {})["VALUE"],
                         "$(never-run); & also-never-run")
        with self.assertRaisesRegex(runner.RunnerError, "key=value"):
            runner.parse_export("export PATH=unknown", {})

    def test_execute_uses_argv_and_stops_at_first_failure(self):
        plan = self.plan()
        with patch.object(runner, "run_owned", return_value=types.SimpleNamespace(returncode=7)) as run:
            with contextlib.redirect_stdout(io.StringIO()):
                result = runner.execute(plan)
        self.assertEqual(result, 7)
        self.assertEqual(run.call_count, 1)
        self.assertEqual(run.call_args.args[0], plan.commands[0].argv)
        self.assertFalse(run.call_args.kwargs["shell"])
        self.assertEqual(run.call_args.kwargs["cwd"], self.project)

    def test_execute_merges_sdk_export_but_keeps_explicit_selections(self):
        self.settings({"idf.currentSetup": str(self.sdk), "idf.pythonBinPath": str(self.python)})
        plan = self.plan("monitor")
        results = [types.SimpleNamespace(returncode=0, stdout="PATH=new-sdk-bin;$PATH\nIDF_PATH=/wrong-sdk\n"),
                   types.SimpleNamespace(returncode=0)]
        with patch.object(runner, "run_owned", side_effect=results) as run:
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(runner.execute(plan), 0)
        environment = run.call_args.kwargs["env"]
        self.assertEqual(environment["IDF_PATH"], str(self.sdk))
        self.assertIn("new-sdk-bin", environment["PATH"])
        self.assertTrue(environment["PATH"].startswith(str(self.python.parent)))

    def test_sdk_export_failure_does_not_echo_arbitrary_secrets(self):
        self.settings({"idf.currentSetup": str(self.sdk), "idf.pythonBinPath": str(self.python)})
        plan = self.plan("monitor")
        failure = types.SimpleNamespace(returncode=1, stdout="", stderr="https://secret:password@example.test")
        with patch.object(runner, "run_owned", return_value=failure):
            with contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(runner.RunnerError, "tool export failed") as error:
                    runner.execute(plan)
        self.assertNotIn("password", str(error.exception))

    def test_prepare_build_minimal_does_not_initialize_keyboard(self):
        fake_validator = types.SimpleNamespace(load_configuration=lambda path, target:
            types.SimpleNamespace(profile="minimal", lvgl_enabled=False))
        self.write(self.project / "tools/advanced_keyboard_dependency.cmake", "# dependency bridge")
        with patch.dict(sys.modules, {"espos_config": fake_validator}), patch.object(runner.subprocess, "run") as run:
            self.assertEqual(runner.prepare_build(self.project, self.project / "espos.yaml", "esp32s3"), 0)
        run.assert_not_called()

    def test_prepare_build_full_reuses_safe_pinned_dependency_tool(self):
        fake_validator = types.SimpleNamespace(load_configuration=lambda path, target:
            types.SimpleNamespace(profile="full", lvgl_enabled=True))
        self.write(self.project / "tools/advanced_keyboard_dependency.cmake", "# bridge")
        self.write(self.project / "tools/setup_advanced_keyboard.py", "# pinned helper")
        self.write(self.project / "advanced-keyboard.lock.json", "{}")
        with patch.dict(sys.modules, {"espos_config": fake_validator}), patch.object(runner.subprocess, "run",
                return_value=types.SimpleNamespace(returncode=0)) as run:
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(runner.prepare_build(self.project, self.project / "espos.yaml", "esp32s3"), 0)
        arguments = run.call_args.args[0]
        self.assertIn("--init", arguments)
        self.assertNotIn("--force", arguments)
        self.assertEqual(arguments[-3:], ["--kind", "espos", "--init"])
        self.assertFalse(run.call_args.kwargs["shell"])

    def test_real_subprocess_keeps_serial_shell_metacharacters_as_data(self):
        """Execute a fake idf.py using real Python, without any serial/device API."""
        self.write(self.sdk / "tools/idf.py", 'import json, os, sys\n'
                   'print(json.dumps({"argv": sys.argv[1:], "target": os.environ["IDF_TARGET"]}))\n')
        port = "COM3 & echo NEVER $(do-not-run)"
        result = subprocess.run([sys.executable, "-B", str(MODULE), "--project", str(self.project),
            "--action", "monitor", "--python", sys.executable, "--port", port],
            capture_output=True, text=True, shell=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads(result.stdout.splitlines()[-1])
        self.assertEqual(payload["argv"][payload["argv"].index("-p") + 1], port)
        self.assertEqual(payload["target"], "esp32s3")

    def test_real_validation_subprocess_does_not_write_project_files(self):
        self.write(self.project / "tools/python/espos_config.py", 'import sys\n'
                   'assert sys.argv[1] == "validate"\nprint("Read-only validation completed")\n')
        snapshot = {file.relative_to(self.project): file.read_bytes()
                    for file in self.project.rglob("*") if file.is_file()}
        result = subprocess.run([sys.executable, "-B", str(MODULE), "--project", str(self.project),
            "--action", "validate", "--python", sys.executable],
            capture_output=True, text=True, shell=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Read-only validation completed", result.stdout)
        after = {file.relative_to(self.project): file.read_bytes()
                 for file in self.project.rglob("*") if file.is_file()}
        self.assertEqual(after, snapshot)

    def test_python_virtual_environment_symlink_is_preserved(self):
        if os.name == "nt":
            self.skipTest("POSIX virtualenv symlink behavior")
        selected = self.root / "actual venv/bin/python"
        selected.parent.mkdir(parents=True)
        selected.symlink_to(sys.executable)
        self.assertEqual(runner.executable(str(selected), self.project, self.environment), str(selected))

    def test_qemu_forwards_selected_trace_viewer(self):
        source, creator = self.make_qemu()
        viewer = self.root / "Trace tools/ESP OS Trace.exe"
        self.write(viewer, "fake trace viewer")
        plan = self.plan("qemu", "--source-root", str(source), "--creator", str(creator),
                         "--trace-viewer", str(viewer))
        self.assertEqual(plan.commands[-1].argv[-2:], ["--trace-viewer", str(viewer)])

    def test_qemu_missing_trace_viewer_fails_before_any_tool_runs(self):
        source, creator = self.make_qemu()
        with patch.object(runner.subprocess, "Popen") as popen:
            with self.assertRaisesRegex(runner.RunnerError, "trace viewer executable"):
                self.plan("qemu", "--source-root", str(source), "--creator", str(creator),
                          "--trace-viewer", str(self.root / "missing-viewer"))
        popen.assert_not_called()

    def test_qemu_debug_forwards_bundled_runtime_pause_port_and_session(self):
        source, creator = self.make_qemu()
        qemu = self.root / "bundled QEMU & tools/bin/qemu-system-xtensa.exe"
        self.write(qemu, "fake QEMU")
        original = (self.project / "CMakePresets.json").read_bytes()
        plan = self.plan("qemu-debug", "--source-root", str(source), "--creator", str(creator),
                         "--qemu-executable", str(qemu), "--gdb-port", "3334", "--debug-session", "session-123")
        self.assertEqual(len(plan.commands), 4)
        arguments = plan.commands[-1].argv
        self.assertEqual(arguments[arguments.index("--qemu-executable") + 1], str(qemu))
        self.assertEqual(arguments[arguments.index("--gdb-port") + 1], "3334")
        self.assertIn("--wait-gdb", arguments)
        self.assertEqual(arguments[arguments.index("--debug-session") + 1], "session-123")
        self.assertEqual(plan.safe_dict()["debug"]["gdbPort"], 3334)
        self.assertEqual((self.project / "CMakePresets.json").read_bytes(), original)
        self.assertFalse((self.project / ".creator").exists())

    def test_qemu_legacy_fallback_and_invalid_explicit_executable(self):
        source, creator = self.make_qemu()
        legacy = self.plan("qemu", "--source-root", str(source), "--creator", str(creator))
        self.assertNotIn("--qemu-executable", legacy.commands[-1].argv)
        with self.assertRaisesRegex(runner.RunnerError, "QEMU executable"):
            self.plan("qemu", "--source-root", str(source), "--creator", str(creator),
                      "--qemu-executable", str(self.root / "missing QEMU.exe"))
        self.assertFalse((self.project / ".creator").exists())

    def test_debug_ports_and_session_tokens_are_validated_without_mutation(self):
        source, creator = self.make_qemu()
        base = ("--source-root", str(source), "--creator", str(creator))
        for port in ("0", "65536"):
            with self.assertRaisesRegex(runner.RunnerError, "GDB port"):
                self.plan("qemu-debug", *base, "--gdb-port", port)
        with self.assertRaisesRegex(runner.RunnerError, "must be different"):
            self.plan("qemu-debug", *base, "--gdb-port", "45678")
        for token in ("", "../unsafe", "bad token", "x" * 97):
            with self.assertRaisesRegex(runner.RunnerError, "session token"):
                self.plan("qemu-debug", *base, "--debug-session", token)
        self.assertFalse((self.project / ".creator").exists())

    def test_busy_debug_port_is_rejected_before_any_build_or_export(self):
        source, creator = self.make_qemu()
        with socket.socket() as occupied:
            occupied.bind(("127.0.0.1", 0)); occupied.listen(1)
            port = occupied.getsockname()[1]
            plan = self.plan("qemu-debug", "--source-root", str(source), "--creator", str(creator), "--gdb-port", str(port))
            with patch.object(runner, "run_owned") as run:
                with self.assertRaisesRegex(runner.RunnerError, "already in use"):
                    runner.execute(plan)
            run.assert_not_called()
        self.assertFalse((self.project / ".creator").exists())

    def test_debug_metadata_uses_selected_sdk_pin_and_built_elf_not_yaml_name(self):
        source, creator = self.make_qemu()
        self.write(self.sdk / "tools/tools.json", json.dumps({"tools": [{"name": "xtensa-esp-elf-gdb",
            "versions": [{"name": "selected-v1", "status": "recommended"}], "export_paths": [["xtensa-esp-elf-gdb", "bin"]]}]}))
        name = "xtensa-esp32s3-elf-gdb" + (".exe" if os.name == "nt" else "")
        gdb = self.tools / "tools/xtensa-esp-elf-gdb/selected-v1/xtensa-esp-elf-gdb/bin" / name
        self.write(gdb, "selected GDB")
        self.write(self.tools / "tools/xtensa-esp-elf-gdb/other-v2/xtensa-esp-elf-gdb/bin" / name, "must not choose another version")
        build = self.project / ".creator/qemu/build-native"
        elf = build / "actual-cmake-name.elf"
        self.write(elf, "ELF fixture")
        self.write(build / "project_description.json", json.dumps({"app_elf": elf.name}))
        plan = self.plan("qemu-debug", "--source-root", str(source), "--creator", str(creator))
        debug = plan.safe_dict()["debug"]
        self.assertEqual(debug["gdbPath"], str(gdb.resolve()))
        self.assertEqual(debug["elfPath"], str(elf.resolve()))
        self.assertEqual(debug["buildDirectory"], str(build))
        self.assertNotIn("private-path", json.dumps(debug))
        self.write(build / "project_description.json", json.dumps({"app_elf": "../../../outside.elf"}))
        with self.assertRaisesRegex(runner.RunnerError, "ELF must stay inside"):
            self.plan("qemu-debug", "--source-root", str(source), "--creator", str(creator))

    def test_run_owned_cancellation_cleans_only_retained_child(self):
        child = types.SimpleNamespace(pid=43210, stdout=None, stderr=None,
                                      wait=unittest.mock.Mock(side_effect=KeyboardInterrupt))
        with patch.object(runner.subprocess, "Popen", return_value=child) as popen, \
                patch.object(runner, "stop_owned_process") as stop:
            with self.assertRaises(KeyboardInterrupt):
                runner.run_owned(["fake QEMU wrapper"], cwd=self.project, env={})
        stop.assert_called_once_with(child)
        self.assertFalse(popen.call_args.kwargs["shell"])
        if os.name == "nt":
            self.assertEqual(popen.call_args.kwargs["creationflags"], subprocess.CREATE_NEW_PROCESS_GROUP)
        else:
            self.assertTrue(popen.call_args.kwargs["start_new_session"])

    def test_stop_owned_windows_tree_uses_only_its_child_pid(self):
        child = types.SimpleNamespace(pid=43210, wait=unittest.mock.Mock(),
                                      poll=unittest.mock.Mock(), kill=unittest.mock.Mock())
        with patch.object(runner.subprocess, "run", return_value=types.SimpleNamespace(returncode=0)) as run:
            runner.stop_owned_process(child, windows=True)
        self.assertEqual(run.call_args.args[0], ["taskkill", "/PID", "43210", "/T", "/F"])
        self.assertFalse(run.call_args.kwargs["shell"])
        child.kill.assert_not_called()

    def test_stop_owned_posix_session_cleans_descendants_after_parent_exit(self):
        child = types.SimpleNamespace(pid=43210, wait=unittest.mock.Mock(), kill=unittest.mock.Mock())
        with patch.object(runner.os, "killpg", create=True) as killpg:
            runner.stop_owned_process(child, windows=False)
        self.assertEqual([call.args for call in killpg.call_args_list],
                         [(43210, runner.signal.SIGTERM), (43210, getattr(runner.signal, "SIGKILL", 9))])

    def test_cancelled_owned_process_reports_signal_exit_code(self):
        with patch.object(runner, "build_plan", return_value=self.plan()), \
                patch.object(runner, "execute", side_effect=runner.TaskCancelled(runner.signal.SIGTERM)):
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(runner.main(["--project", str(self.project), "--action", "build"]),
                                 128 + runner.signal.SIGTERM)


if __name__ == "__main__":
    unittest.main()
