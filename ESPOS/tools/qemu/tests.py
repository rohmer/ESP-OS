"""Tests use synthetic build output, with no running emulator or serial device."""
import importlib.util
import io
import json
from pathlib import Path
import socket
import subprocess
import tempfile
from types import SimpleNamespace
import unittest
import time
from unittest import mock

spec = importlib.util.spec_from_file_location("qemu_runner", Path(__file__).with_name("run.py"))
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class FlashImageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="espos-qemu-test-")
        self.project = Path(self.temporary.name).resolve()
        self.build = self.project / "build"
        self.build.mkdir()
        self.data = {"extra_esptool_args": {"chip": "esp32s3"}, "flash_settings": {"flash_size": "2MB"},
                     "flash_files": {"0x0": "boot.bin", "0x10000": "app.bin"}}
        (self.build / "boot.bin").write_bytes(b"BOOT")
        (self.build / "app.bin").write_bytes(b"APP\x00")
        self.write_manifest()

    def tearDown(self):
        self.temporary.cleanup()

    def write_manifest(self):
        (self.build / "flasher_args.json").write_text(json.dumps(self.data), encoding="utf-8")

    def test_offsets_padding_and_fresh_upload(self):
        flash, efuse = runner.make_flash(self.project, self.build)
        image = flash.read_bytes()
        self.assertEqual(len(image), 2 * 1024 * 1024)
        self.assertEqual(image[:4], b"BOOT")
        self.assertEqual(image[4:12], b"\xff" * 8)
        self.assertEqual(image[0x10000:0x10004], b"APP\x00")
        self.assertEqual(efuse.read_bytes()[38], 12)
        flash.write_bytes(b"old emulated flash state")
        (self.build / "app.bin").write_bytes(b"NEW")
        self.assertEqual(runner.make_flash(self.project, self.build)[0].read_bytes()[0x10000:0x10003], b"NEW")

    def test_native_overlay_manifest(self):
        self.build.rename(self.project / "saved-build")
        self.build = self.project / ".creator/qemu/build-native"
        self.build.parent.mkdir(parents=True)
        (self.project / "saved-build").rename(self.build)
        self.assertTrue(runner.make_flash(self.project, self.build)[0].is_file())

    def test_native_nested_images_keep_manifest_offsets(self):
        self.data["flash_files"] = {"0x0": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin", "0x10000": "project.bin"}
        self.data.update(bootloader={"file": "bootloader/bootloader.bin"}, app={"file": "project.bin"})
        self.data["partition-table"] = {"file": "partition_table/partition-table.bin"}
        (self.build / "bootloader").mkdir()
        (self.build / "partition_table").mkdir()
        (self.build / "bootloader/bootloader.bin").write_bytes(b"SDKBOOT")
        (self.build / "partition_table/partition-table.bin").write_bytes(b"SDKTABLE")
        (self.build / "project.bin").write_bytes(b"SDKAPP")
        self.write_manifest()
        flash, _ = runner.make_flash(self.project, self.build)
        image = flash.read_bytes()
        self.assertEqual(image[:7], b"SDKBOOT")
        self.assertEqual(image[0x8000:0x8008], b"SDKTABLE")
        self.assertEqual(image[0x10000:0x10006], b"SDKAPP")

    def test_configured_ngram_partition_is_included(self):
        payload = b"NGPK\x01\x00\x00\x00configured-model-and-index"
        self.data["flash_files"]["0x180000"] = "ngram.bin"
        self.data["ngram"] = {"offset": "0x180000", "file": "ngram.bin"}
        (self.build / "ngram.bin").write_bytes(payload)
        self.write_manifest()
        flash, _ = runner.make_flash(self.project, self.build)
        image = flash.read_bytes()
        self.assertEqual(image[0x180000:0x180000+len(payload)], payload)
        self.assertEqual(image[0x180000+len(payload):0x180040], b"\xff" * (64-len(payload)))

    def test_invalid_manifest_preserves_previous_image(self):
        flash, _ = runner.make_flash(self.project, self.build)
        previous = flash.read_bytes()
        for change in [
            lambda: self.data["extra_esptool_args"].update(chip="esp32p4"),
            lambda: self.data["flash_settings"].update(flash_size="detect"),
            lambda: self.data.update(flash_files={"0x0": "boot.bin", "0x2": "app.bin"}),
            lambda: self.data.update(flash_files={"0x300000": "boot.bin"}),
            lambda: self.data.update(flash_files={"0x0": "missing.bin"}),
        ]:
            saved = json.loads(json.dumps(self.data))
            change()
            self.write_manifest()
            with self.assertRaises(ValueError):
                runner.make_flash(self.project, self.build)
            self.assertEqual(flash.read_bytes(), previous)
            self.data = saved

    def test_redirected_output_does_not_create_external_directory(self):
        with tempfile.TemporaryDirectory(prefix="espos-qemu-outside-") as location:
            outside = Path(location).resolve()
            try:
                (self.project / ".creator").symlink_to(outside, target_is_directory=True)
            except OSError as error:
                self.skipTest("Cannot create directory symlink: " + str(error))
            with self.assertRaises(ValueError):
                runner.make_flash(self.project, self.build)
            self.assertFalse((outside / "qemu").exists())

    def test_explicit_build_directory_must_stay_in_project(self):
        with tempfile.TemporaryDirectory(prefix="espos-qemu-build-outside-") as outside:
            with self.assertRaisesRegex(ValueError, "within the selected project"):
                runner.main(["--project", str(self.project), "--build-dir", outside, "--prepare-only"])
        self.assertFalse((self.project / ".creator/qemu/flash.bin").exists())

    def test_psram_size_leaves_room_for_flash_mapping_and_preserves_octal_mode(self):
        bundle = self.project / "runner"
        exe = bundle / runner.host_folder() / "qemu/bin" / ("qemu-system-xtensa.exe" if runner.sys.platform == "win32" else "qemu-system-xtensa")
        exe.parent.mkdir(parents=True)
        exe.write_bytes(b"test runtime")
        sdkconfig = self.project / "sdkconfig"
        for configuration, size, octal in [
            ("# CONFIG_SPIRAM is not set\n", "32M", False),
            ("CONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_QUAD=y\n", "16M", False),
            ("CONFIG_SPIRAM=y\nCONFIG_SPIRAM_MODE_OCT=y\n", "16M", True),
        ]:
            with self.subTest(configuration=configuration):
                sdkconfig.write_text(configuration, encoding="utf-8")
                with mock.patch.object(runner, "__file__", str(bundle / "run.py")), \
                     mock.patch.object(runner.subprocess, "call", return_value=0) as launch, \
                     mock.patch.object(runner, "LiveTrace") as trace:
                    self.assertEqual(runner.main(["--project", str(self.project)]), 0)
                    trace.assert_not_called()
                command = launch.call_args.args[0]
                self.assertEqual(command[command.index("-m") + 1], size)
                self.assertEqual("driver=ssi_psram,property=is_octal,value=true" in command, octal)

    def test_explicit_bundled_runtime_uses_its_data_and_paused_loopback_gdb(self):
        exe = self.project / "bundled QEMU & tools/bin/qemu-system-xtensa.exe"
        exe.parent.mkdir(parents=True); exe.write_bytes(b"fake executable")
        data = exe.parent.parent / "share/qemu"; data.mkdir(parents=True)
        with mock.patch.object(runner, "check_debug_port") as check, \
             mock.patch.object(runner, "run_debug_console", return_value=0) as launch:
            self.assertEqual(runner.main(["--project", str(self.project), "--qemu-executable", str(exe),
                "--gdb-port", "3334", "--wait-gdb", "--debug-session", "test-session"]), 0)
        check.assert_called_once_with(3334)
        command = launch.call_args.args[0]
        self.assertEqual(command[0], str(exe))
        self.assertEqual(command[command.index("-L") + 1], str(data))
        self.assertEqual(command[-3:], ["-S", "-gdb", "tcp:127.0.0.1:3334"])

    def test_invalid_override_and_debug_flags_preserve_existing_images(self):
        state = self.project / ".creator/qemu"; state.mkdir(parents=True)
        flash = state / "flash.bin"; flash.write_bytes(b"existing image")
        for extra in (["--qemu-executable", str(self.project / "missing.exe")],
                      ["--wait-gdb", "--gdb-port", "0"], ["--wait-gdb", "--trace-port", "3333"],
                      ["--wait-gdb", "--debug-session", "../unsafe"], ["--wait-gdb", "--debug-session", ""]):
            with self.subTest(extra=extra), self.assertRaises((ValueError, OSError)):
                runner.main(["--project", str(self.project), *extra])
            self.assertEqual(flash.read_bytes(), b"existing image")

    def test_busy_debug_port_fails_before_emulated_flash_mutation(self):
        with socket.socket() as occupied:
            occupied.bind(("127.0.0.1", 0)); occupied.listen(1)
            with self.assertRaisesRegex(ValueError, "already in use"):
                runner.main(["--project", str(self.project), "--wait-gdb", "--gdb-port", str(occupied.getsockname()[1])])
        self.assertFalse((self.project / ".creator").exists())


class FakeChannel:
    def __init__(self, replies):
        self.replies = io.BytesIO(b"".join(json.dumps(reply).encode() + b"\n" for reply in replies))
        self.requests = []
        self.closed = False

    def readline(self):
        return self.replies.readline()

    def write(self, data):
        self.requests.append(json.loads(data))

    def close(self):
        self.closed = True


class DisplayBridgeTests(unittest.TestCase):
    def test_qmp_greeting_events_matching_responses_and_errors(self):
        channel = FakeChannel([{"QMP": {}}, {"event": "RESET"}, {"return": {}, "id": 1},
                               {"return": "unrelated", "id": 99}, {"return": {"done": True}, "id": 2},
                               {"error": {"desc": "Screen unavailable"}, "id": 3}])
        connection = mock.Mock()
        connection.makefile.return_value = channel
        qmp = runner.QmpClient(connection)
        self.assertEqual(qmp.execute("screendump", {"filename": "frame.next.ppm"}), {"done": True})
        self.assertEqual(channel.requests[1]["arguments"], {"filename": "frame.next.ppm"})
        with self.assertRaisesRegex(ValueError, "Screen unavailable"):
            qmp.execute("screendump")
        qmp.close()
        self.assertTrue(channel.closed)
        connection.close.assert_called_once()

    def test_qmp_closes_a_bad_greeting(self):
        channel = FakeChannel([{"unexpected": True}])
        connection = mock.Mock()
        connection.makefile.return_value = channel
        with self.assertRaisesRegex(ValueError, "greeting"):
            runner.QmpClient(connection)
        self.assertTrue(channel.closed)
        connection.close.assert_called_once()

    def test_complete_frames_are_published_atomically_with_windows_retry(self):
        with tempfile.TemporaryDirectory(prefix="espos-qemu-frames-") as location:
            temporary = Path(location) / "frame.next.ppm"
            frame = Path(location) / "frame.ppm"
            frame.write_bytes(b"old complete frame")
            image = b"P6\n2 1\n255\n" + b"\x10\x20\x30" * 2
            qmp = mock.Mock()
            qmp.execute.side_effect = lambda *args: temporary.write_bytes(image)
            original_replace = Path.replace
            calls = []
            def replace(source, destination):
                calls.append(source)
                if len(calls) < 3:
                    self.assertEqual(frame.read_bytes(), b"old complete frame")
                    raise PermissionError("Reader briefly holds previous frame")
                return original_replace(source, destination)
            with mock.patch.object(Path, "replace", replace), mock.patch.object(runner.time, "sleep") as sleep:
                self.assertTrue(runner.publish_frame(qmp, temporary, frame))
            self.assertEqual(sleep.call_count, 2)
            self.assertEqual(frame.read_bytes(), image)
            self.assertFalse(temporary.exists())
            qmp.execute.assert_called_once_with("screendump", {"filename": str(temporary), "format": "ppm"})

    def test_pointer_lines_only_become_touch_packets(self):
        viewer = mock.Mock()
        viewer.stdout = io.StringIO("QEMU_VIEWER_READY\nT 3 4 1\nT 7 8 1\nT 7 8 0\nT 900 4 1\n")
        touch = mock.Mock()
        errors = []
        with mock.patch("builtins.print") as printed:
            runner.forward_viewer_output(viewer, touch, errors)
        self.assertEqual([call.args[0] for call in touch.sendall.call_args_list],
                         [b"T 3 4 1\n", b"T 7 8 1\n", b"T 7 8 0\n"])
        self.assertFalse(errors)
        printed.assert_called_once_with("QEMU_VIEWER_READY\n", end="", flush=True)

    def test_closed_process_does_not_retry_connections(self):
        process = mock.Mock()
        process.poll.return_value = 1
        with mock.patch.object(runner.socket, "create_connection") as connect:
            with self.assertRaises(OSError):
                runner.connect_local(1234, process)
            connect.assert_not_called()

    def test_stop_escalates_only_the_owned_process(self):
        process = mock.Mock()
        process.poll.return_value = None
        process.wait.side_effect = [subprocess.TimeoutExpired("owned-child", 3), 0]
        runner.stop_process(process)
        process.terminate.assert_called_once()
        process.kill.assert_called_once()
        self.assertEqual(process.wait.call_count, 2)
        process.poll.return_value = 0
        process.terminate.reset_mock()
        runner.stop_process(process)
        process.terminate.assert_not_called()

    def test_viewer_exit_stops_qemu_and_releases_display_resources(self):
        process, viewer, touch, qmp = [mock.Mock() for _ in range(4)]
        process.poll.return_value = None
        process.terminate.side_effect = lambda: setattr(process.poll, "return_value", 0)
        viewer.poll.return_value = 0
        viewer.returncode = 0
        viewer.stdout = io.StringIO("T 10 20 1\nT 10 20 0\n")
        frames = []
        def frame_copy(control, temporary, frame):
            frame.write_bytes(b"P6\n1 1\n255\n\0\0\0")
            frames.append(frame)
        args = SimpleNamespace(project=Path.cwd(), headless=False, viewer_executable=Path("viewer.exe"),
                               viewer_headless=True, viewer_input_script=Path("input.txt"),
                               viewer_screenshot=Path("capture.bmp"))
        with mock.patch.object(runner.subprocess, "Popen", side_effect=[process, viewer]) as launch, \
             mock.patch.object(runner, "connect_local", return_value=touch), \
             mock.patch.object(runner, "QmpClient", return_value=qmp), \
             mock.patch.object(runner, "publish_frame", side_effect=frame_copy), mock.patch("builtins.print"):
            self.assertEqual(runner.run_graphics(["qemu.exe"], args), 0)
        process.terminate.assert_called_once()
        viewer.terminate.assert_not_called()
        qmp.close.assert_called_once()
        touch.close.assert_called_once()
        self.assertFalse(frames[0].parent.exists())
        command = launch.call_args_list[1].args[0]
        self.assertIn("--headless", command)
        self.assertIn("--viewer-input-script", command)
        self.assertIn("--screenshot", command)
        self.assertEqual([call.args[0] for call in touch.sendall.call_args_list], [b"T 10 20 1\n", b"T 10 20 0\n"])

    def test_frame_failure_stops_owned_qemu_before_propagating(self):
        process, touch, qmp = [mock.Mock() for _ in range(3)]
        live_trace = mock.Mock()
        process.poll.return_value = None
        process.terminate.side_effect = lambda: setattr(process.poll, "return_value", 0)
        args = SimpleNamespace(project=Path.cwd(), headless=True)
        with mock.patch.object(runner.subprocess, "Popen", return_value=process) as launch, \
             mock.patch.object(runner, "connect_local", return_value=touch), \
             mock.patch.object(runner, "QmpClient", return_value=qmp), \
             mock.patch.object(runner, "publish_frame", side_effect=ValueError("Frame unavailable")):
            with self.assertRaisesRegex(ValueError, "Frame unavailable"):
                runner.run_graphics(["qemu.exe"], args, live_trace)
        self.assertEqual(launch.call_args.kwargs["stdout"], subprocess.PIPE)
        live_trace.pump.assert_called_once_with(process.stdout)
        process.terminate.assert_called_once()
        qmp.close.assert_called_once()
        touch.close.assert_called_once()


class DebugReadinessTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="espos-qemu-debug-")
        self.addCleanup(self.temporary.cleanup)
        self.project = Path(self.temporary.name).resolve()
        (self.project / ".creator/qemu").mkdir(parents=True)
        self.args = SimpleNamespace(project=self.project, wait_gdb=True, gdb_port=3333, debug_session="owned-token")
        self.process = mock.Mock(pid=123456)
        self.process.poll.return_value = None
        self.qmp = mock.Mock()
        self.qmp.execute.return_value = {"running": False, "status": "prelaunch"}

    def test_owned_qmp_readiness_writes_atomic_session_without_probing_gdb(self):
        with mock.patch.object(runner.socket, "create_connection") as probe, mock.patch("builtins.print") as printed:
            runner.publish_debug_ready(self.args, self.process, self.qmp)
        probe.assert_not_called()
        self.qmp.execute.assert_called_once_with("query-status")
        ready = self.project / ".creator/qemu/debug-ready.json"
        self.assertEqual(json.loads(ready.read_text()), {"session": "owned-token", "port": 3333, "pid": 123456})
        printed.assert_called_once_with("ESPOS_QEMU_GDB_READY=3333", flush=True)
        self.assertEqual([p.name for p in ready.parent.iterdir()], ["debug-ready.json"])
        runner.clear_debug_ready(self.args, self.process)
        self.assertFalse(ready.exists())

    def test_no_ready_record_or_line_before_owned_qemu_initializes(self):
        self.qmp.execute.return_value = None
        with mock.patch("builtins.print") as printed:
            with self.assertRaisesRegex(ValueError, "did not finish initializing"):
                runner.publish_debug_ready(self.args, self.process, self.qmp)
        printed.assert_not_called()
        self.assertFalse((self.project / ".creator/qemu/debug-ready.json").exists())

    def test_cleanup_does_not_delete_another_session_or_process_record(self):
        destination = self.project / ".creator/qemu/debug-ready.json"
        for data in ({"session": "another", "pid": 123456}, {"session": "owned-token", "pid": 987654}, []):
            destination.write_text(json.dumps(data))
            runner.clear_debug_ready(self.args, self.process)
            self.assertEqual(json.loads(destination.read_text()), data)

    def test_redirected_ready_record_is_rejected_without_touching_target(self):
        outside = self.project / "outside-record.json"; outside.write_text("keep")
        try:
            (self.project / ".creator/qemu/debug-ready.json").symlink_to(outside)
        except OSError as error:
            self.skipTest("Cannot create a file symlink: " + str(error))
        with self.assertRaisesRegex(ValueError, "readiness path redirects"):
            runner.publish_debug_ready(self.args, self.process, self.qmp)
        runner.clear_debug_ready(self.args, self.process)
        self.assertEqual(outside.read_text(), "keep")

    def test_debug_console_owns_qmp_and_cleans_only_its_own_session(self):
        self.process.wait.return_value = 0
        self.process.terminate.side_effect = lambda: setattr(self.process.poll, "return_value", 0)
        with mock.patch.object(runner.subprocess, "Popen", return_value=self.process), \
             mock.patch.object(runner, "connect_local", return_value=mock.Mock()) as connect, \
             mock.patch.object(runner, "QmpClient", return_value=self.qmp), mock.patch("builtins.print"):
            self.assertEqual(runner.run_debug_console(["qemu.exe", "-S"], self.args), 0)
        self.assertNotEqual(connect.call_args.args[0], 3333, "Only QMP may be probed, never the GDB listener")
        self.qmp.close.assert_called_once()
        self.assertFalse((self.project / ".creator/qemu/debug-ready.json").exists())

    def test_paused_graphics_reports_ready_and_waits_for_its_first_frame(self):
        viewer, touch = mock.Mock(), mock.Mock()
        viewer.poll.return_value = 0; viewer.returncode = 0
        viewer.stdout = io.StringIO("")
        self.process.terminate.side_effect = lambda: setattr(self.process.poll, "return_value", 0)
        self.args.headless = False; self.args.viewer_executable = self.project / "runtime/viewer.exe"
        self.args.viewer_headless = False; self.args.viewer_input_script = None; self.args.viewer_screenshot = None
        with mock.patch.object(runner.subprocess, "Popen", side_effect=[self.process, viewer]) as launch, \
             mock.patch.object(runner, "connect_local", return_value=touch), \
             mock.patch.object(runner, "QmpClient", return_value=self.qmp), \
             mock.patch.object(runner, "publish_frame", side_effect=[ValueError("Display not initialized at reset"), True]) as frames, \
             mock.patch.object(runner.time, "sleep"), mock.patch("builtins.print") as printed:
            self.assertEqual(runner.run_graphics(["qemu.exe", "-S"], self.args), 0)
        self.assertEqual(frames.call_count, 2)
        self.assertEqual(launch.call_args_list[1].kwargs["cwd"], self.args.viewer_executable.parent)
        printed.assert_any_call("ESPOS_QEMU_GDB_READY=3333", flush=True)
        self.assertFalse((self.project / ".creator/qemu/debug-ready.json").exists())


class TraceRelayTests(unittest.TestCase):
    def relay(self, **options):
        relay = runner.TraceRelay(**options)
        self.addCleanup(relay.close)
        return relay

    def connect(self, relay, count=1):
        connection = socket.create_connection(("127.0.0.1", relay.port), timeout=2)
        connection.settimeout(2)
        self.addCleanup(connection.close)
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            with relay.lock:
                if len(relay.clients) >= count:
                    return connection
            time.sleep(0.005)
        self.fail("Relay did not accept the test reader")

    def receive(self, connection, size):
        result = bytearray()
        while len(result) < size:
            data = connection.recv(size - len(result))
            self.assertTrue(data, "Relay closed before all bytes arrived")
            result.extend(data)
        return bytes(result)

    def test_chunked_uart_replay_multiple_readers_and_no_upstream_input(self):
        relay = self.relay()
        header = b"boot\r\n@ETR,1,H,8,1000000,2,128\n"
        partial = b"@ETR,1,E,8,1,42,0,9,3,0,-1,"
        suffix = b"636166c3a9\n"
        relay.publish(header + partial)
        first = self.connect(relay)
        self.assertEqual(self.receive(first, len(header + partial)), header + partial)
        first.sendall(b"cannot send a guest command\n")
        relay.publish(suffix)
        self.assertEqual(self.receive(first, len(suffix)), suffix)
        second = self.connect(relay, 2)
        expected = header + partial + suffix
        self.assertEqual(self.receive(second, len(expected)), expected)
        relay.publish(b"\xff\x00\n")
        self.assertEqual(self.receive(first, 3), b"\xff\x00\n")
        self.assertEqual(self.receive(second, 3), b"\xff\x00\n")
        self.assertEqual(relay.listener.getsockname()[0], "127.0.0.1")

    def test_history_is_bounded_and_wrapped_prefix_is_a_complete_line(self):
        relay = self.relay(replay_limit=32)
        relay.publish(b"x" * 150 + b"\nlast complete\npartial")
        with relay.lock:
            replay = bytes(relay.replay)
        self.assertLessEqual(len(replay), 32)
        self.assertEqual(replay, b"last complete\npartial")
        connection = self.connect(relay)
        self.assertEqual(self.receive(connection, len(replay)), replay)
        relay.publish(b" end\n")
        self.assertEqual(self.receive(connection, 5), b" end\n")

    def test_slow_reader_is_bounded_and_new_reader_can_resume(self):
        relay = self.relay(replay_limit=32, client_limit=64)
        slow = self.connect(relay)
        # One chunk larger than the per-client allowance deterministically
        # tests the bound without depending on host socket-buffer sizing.
        relay.publish(b"lost line" * 16 + b"\n")
        self.assertEqual(slow.recv(1), b"")
        self.assertEqual(relay.dropped_clients, 1)
        with relay.lock:
            self.assertFalse(relay.clients)
        fresh = self.connect(relay)
        relay.publish(b"@ETR,new header\n")
        self.assertEqual(self.receive(fresh, 16), b"@ETR,new header\n")

    def test_close_releases_port_and_readers_with_no_wait_for_guest(self):
        relay = self.relay()
        connection = self.connect(relay)
        started = time.monotonic()
        relay.close()
        self.assertLess(time.monotonic() - started, 1)
        self.assertFalse(relay.thread.is_alive())
        self.assertEqual(connection.recv(1), b"")

    def test_trace_viewer_lifecycle_is_independent_and_forwarded_flags_are_explicit(self):
        args = SimpleNamespace(trace_port=0, trace_viewer=Path("trace viewer.exe"),
            trace_viewer_headless=True, trace_capture_seconds=3.5,
            trace_viewer_screenshot=Path("capture.bmp"), trace_min_events=20)
        with mock.patch("builtins.print"), mock.patch.object(runner.subprocess, "Popen") as launch:
            session = runner.LiveTrace(args)
            self.addCleanup(session.close)
            session.launch_viewer()
            command = launch.call_args.args[0]
            self.assertEqual(command[:3], ["trace viewer.exe", "--qemu-port", str(session.relay.port)])
            self.assertIn("--headless", command)
            self.assertEqual(command[command.index("--capture-seconds") + 1], "3.5")
            self.assertEqual(command[command.index("--min-events") + 1], "20")
            # Stopping the viewer has no authority to terminate the QEMU process.
            self.assertEqual(len(session.pumps), 0)

    def test_uart_pump_preserves_console_and_socket_bytes_without_decoding(self):
        args = SimpleNamespace(trace_port=0, trace_viewer=None)
        with mock.patch("builtins.print"):
            session = runner.LiveTrace(args)
        self.addCleanup(session.close)
        data = b"\xffboot\r\n@ETR,1,H,1,1000000,1,128\n"
        output = io.BytesIO()
        with mock.patch.object(runner.sys, "stdout", SimpleNamespace(buffer=output)):
            session.pump(io.BytesIO(data))
            session.pumps[0].join(timeout=2)
        self.assertFalse(session.pumps[0].is_alive())
        self.assertEqual(output.getvalue(), data)
        connection = self.connect(session.relay)
        self.assertEqual(self.receive(connection, len(data)), data)

    def test_viewer_default_port_and_explicit_port_resolution(self):
        for requested, expected in [(None, 45678), (0, 0), (23456, 23456)]:
            with self.subTest(requested=requested), mock.patch.object(runner, "TraceRelay") as relay, mock.patch("builtins.print"):
                args = SimpleNamespace(trace_port=requested)
                session = runner.LiveTrace(args)
                relay.assert_called_once_with(expected)
                session.close()

    def test_busy_explicit_port_reports_endpoint_without_falling_back(self):
        with socket.socket() as occupied:
            occupied.bind(("127.0.0.1", 0))
            occupied.listen(1)
            port = occupied.getsockname()[1]
            with self.assertRaisesRegex(OSError, f"127.0.0.1:{port}.*Choose another QEMU trace port"):
                runner.LiveTrace(SimpleNamespace(trace_port=port))

    def test_invalid_trace_options_fail_before_flash_files_are_created(self):
        for option in [("--trace-port", "65536"), ("--trace-port", "-1"),
                       ("--trace-capture-seconds", "0"), ("--trace-viewer-headless",)]:
            with self.subTest(option=option), self.assertRaises(ValueError):
                runner.main(["--project", str(Path.cwd()), *option])


if __name__ == "__main__":
    unittest.main()
