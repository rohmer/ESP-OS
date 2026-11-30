"""Physical display selection, generated ABI and shared peripheral boundaries."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import espos_config as config


class LvglConfigurationTests(unittest.TestCase):
    def document(self, **settings):
        return {"espos": {"name": "display-test", "profile": "full"},
                "wifi": {"enabled": False}, "lvgl": {"enabled": True, **settings}}

    def test_legacy_defaults_preserve_p4_geometry_and_memory(self):
        for target, board in (("esp32p4", "crowpanel_p4"), ("esp32s3", "custom"), ("esp32c3", "custom")):
            with self.subTest(target=target):
                value = config.validate(self.document(), target)
                self.assertEqual(value.lvgl_settings, config.LvglSettings())
                self.assertEqual(value.lvgl_settings.resolved_board(target), board)
                self.assertIn(f"set(ESPOS_LVGL_BOARD {board})", config.cmake_source(value))
                self.assertTrue(value.lvgl_enabled and value.grasp and value.task_scheduler)

    def test_advance_7_preset_has_physical_geometry_and_two_40_line_buffers(self):
        value = config.validate(self.document(board="crowpanel_advance_7_s3"))
        display = value.lvgl_settings
        self.assertEqual((display.width, display.height, display.buffer_lines, display.double_buffer),
                         (800, 480, 40, True))
        self.assertFalse(display.draw_buffers_in_psram)
        self.assertIn("set(ESPOS_LVGL_BOARD crowpanel_advance_7_s3)", config.cmake_source(value))

    def test_fixed_boards_reject_wrong_processor_or_physical_resolution(self):
        cases = (
            ("esp32s3", {"board": "crowpanel_p4"}),
            ("esp32p4", {"board": "crowpanel_advance_7_s3"}),
            ("esp32c3", {"board": "crowpanel_advance_7_s3"}),
            ("esp32p4", {"board": "crowpanel_p4", "width": 800, "height": 480}),
            ("esp32p4", {"width": 800, "height": 480}),
            ("esp32s3", {"board": "crowpanel_advance_7_s3", "width": 480, "height": 800}),
        )
        for target, settings in cases:
            with self.subTest(target=target, settings=settings), self.assertRaisesRegex(config.ConfigError, "physical resolution"):
                config.validate(self.document(**settings), target)

    def test_custom_geometry_and_all_rotations_keep_physical_axes(self):
        for rotation in (0, 90, 180, 270):
            value = config.validate(self.document(board="custom", width=640, height=360,
                                                  rotation=rotation, buffer_lines=64, double_buffer=True), "esp32p4")
            self.assertEqual((value.lvgl_settings.width, value.lvgl_settings.height), (640, 360))
            header = config.lvgl_config_header(value.lvgl_settings, value.target)
            for line in ("#define ESPOS_LVGL_BOARD 1", "#define ESPOS_LVGL_WIDTH 640",
                         "#define ESPOS_LVGL_HEIGHT 360", f"#define ESPOS_LVGL_ROTATION {rotation}",
                         "#define ESPOS_LVGL_BUFFER_LINES 64", "#define ESPOS_LVGL_DOUBLE_BUFFER 1"):
                self.assertIn(line, header)

    def test_settings_types_ranges_and_unknown_keys_are_strict(self):
        for value in (None, [], {"unknown": 1}, {"board": None}, {"board": "esp32s3"},
                      {"width": 63}, {"width": 4097}, {"width": True}, {"height": "480"},
                      {"height": 4097}, {"height": 63}, {"rotation": 1}, {"rotation": 360},
                      {"rotation": False}, {"rotation": 90.0}, {"buffer_lines": 0},
                      {"buffer_lines": 129}, {"buffer_lines": True},
                      {"board": "custom", "height": 64, "buffer_lines": 65},
                      {"double_buffer": 1}, {"double_buffer": "true"}):
            with self.subTest(value=value), self.assertRaises(config.ConfigError):
                doc = self.document()
                doc["lvgl"] = value
                config.validate(doc)
        for width, height, lines in ((64, 64, 1), (4096, 4096, 128)):
            config.validate(self.document(board="custom", width=width, height=height, buffer_lines=lines))

    def test_draw_buffer_placement_is_explicit_and_target_checked(self):
        supported = {"esp32", "esp32s2", "esp32s3", "esp32p4",
                     "esp32c5", "esp32c61", "esp32s31", "esp32h4"}
        unsupported = {"esp32c2", "esp32c3", "esp32c6", "esp32h2", "esp32h21"}
        for target in sorted(supported | unsupported):
            with self.subTest(target=target):
                default = config.validate(self.document(board="custom"), target)
                self.assertFalse(default.lvgl_settings.draw_buffers_in_psram)
                self.assertIn("#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM 0",
                              config.lvgl_config_header(default.lvgl_settings, target))
                self.assertIn("set(ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM OFF)", config.cmake_source(default))
                selected = self.document(board="custom", draw_buffers_in_psram=True)
                if target in supported:
                    value = config.validate(selected, target)
                    self.assertTrue(value.lvgl_settings.draw_buffers_in_psram)
                    self.assertIn("#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM 1",
                                  config.lvgl_config_header(value.lvgl_settings, target))
                    self.assertIn("set(ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM ON)", config.cmake_source(value))
                else:
                    with self.assertRaisesRegex(config.ConfigError, "PSRAM support"):
                        config.validate(selected, target)
        for invalid in (None, 1, 0, "true", "false", [], {}):
            with self.subTest(invalid=invalid), self.assertRaisesRegex(config.ConfigError, "must be true or false"):
                config.validate(self.document(draw_buffers_in_psram=invalid))
        dormant = config.validate(self.document(board="custom", enabled=False, draw_buffers_in_psram=True), "esp32c3")
        self.assertTrue(dormant.lvgl_settings.draw_buffers_in_psram)
        self.assertIn("set(ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM OFF)", config.cmake_source(dormant))

    def test_generated_placement_macro_updates_on_selection_changes(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            enabled = config.validate(self.document(draw_buffers_in_psram=True))
            config.generate(enabled, output)
            header = output / "espos_lvgl_config.h"
            self.assertIn("#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM 1", header.read_text())
            changed = header.stat().st_mtime_ns
            config.generate(enabled, output)
            self.assertEqual(header.stat().st_mtime_ns, changed)
            config.generate(config.validate(self.document()), output)
            self.assertIn("#define ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM 0", header.read_text())

    def test_custom_s3_psram_mode_does_not_change_physical_geometry(self):
        for board in ("automatic", "custom"):
            for mode in ("automatic", "quad", "octal"):
                with self.subTest(board=board, mode=mode):
                    value = config.validate(self.document(board=board, width=1024, height=600,
                        draw_buffers_in_psram=True, psram_mode=mode), "esp32s3")
                    self.assertEqual(value.lvgl_settings.psram_mode, mode)
                    self.assertEqual((value.lvgl_settings.width, value.lvgl_settings.height), (1024, 600))
                    self.assertIn(f"set(ESPOS_LVGL_PSRAM_MODE {mode})", config.cmake_source(value))
        legacy = config.validate(self.document(board="custom", draw_buffers_in_psram=True))
        self.assertEqual(legacy.lvgl_settings.psram_mode, "automatic")
        self.assertIn("set(ESPOS_LVGL_PSRAM_MODE automatic)", config.cmake_source(legacy))

    def test_psram_mode_types_targets_and_board_authority(self):
        for invalid in (None, True, 1, "", "QUAD", "opi", [], {}):
            with self.subTest(invalid=invalid), self.assertRaisesRegex(config.ConfigError, "lvgl.psram_mode"):
                config.validate(self.document(draw_buffers_in_psram=True, psram_mode=invalid))
        for target, board in (("esp32", "custom"), ("esp32s2", "custom"),
                              ("esp32p4", "custom"), ("esp32p4", "automatic"),
                              ("esp32p4", "crowpanel_p4"), ("esp32s3", "crowpanel_advance_7_s3")):
            for mode in ("quad", "octal"):
                with self.subTest(target=target, board=board, mode=mode), self.assertRaisesRegex(config.ConfigError, "lvgl.psram_mode"):
                    config.validate(self.document(board=board, draw_buffers_in_psram=True, psram_mode=mode), target)
        for target, board in (("esp32p4", "crowpanel_p4"), ("esp32s3", "crowpanel_advance_7_s3")):
            config.validate(self.document(board=board, draw_buffers_in_psram=True, psram_mode="automatic"), target)

    def test_inactive_psram_mode_is_remembered_without_enabling_hardware(self):
        for enabled, buffers in ((False, True), (True, False)):
            value = config.validate(self.document(board="custom", enabled=enabled,
                draw_buffers_in_psram=buffers, psram_mode="octal"), "esp32p4")
            self.assertEqual(value.lvgl_settings.psram_mode, "octal")
            cmake = config.cmake_source(value)
            self.assertIn("set(ESPOS_LVGL_PSRAM_MODE octal)", cmake)
            self.assertIn("set(ESPOS_LVGL_DRAW_BUFFERS_IN_PSRAM OFF)", cmake)

    def test_disabled_preferences_remain_saved_without_claiming_board_pins(self):
        doc = self.document(board="crowpanel_advance_7_s3", enabled=False)
        doc["i2c"] = [{"id": "sensors", "sda": 15, "scl": 16},
                      {"id": "other", "sda": 4, "scl": 5}]
        value = config.validate(doc, "esp32p4")
        self.assertFalse(value.lvgl_enabled)
        self.assertEqual(value.lvgl_settings.board, "crowpanel_advance_7_s3")
        self.assertEqual(len(value.buses), 2)

    def test_board_reserves_display_touch_wake_pins_from_configured_i2c(self):
        for pin in sorted(config.CROWPANEL_ADVANCE_7_PINS):
            with self.subTest(pin=pin), self.assertRaises(config.ConfigError):
                doc = self.document(board="crowpanel_advance_7_s3")
                doc["i2c"] = [{"id": "sensors", "sda": pin, "scl": 2}]
                config.validate(doc)

    def test_early_board_bus_leaves_one_controller_for_configured_sensors(self):
        doc = self.document(board="crowpanel_advance_7_s3")
        doc["i2c"] = [{"id": "sensors", "sda": 2, "scl": 6}]
        value = config.validate(doc)
        self.assertEqual(len(value.buses), 1)
        doc["i2c"].append({"id": "other", "sda": 4, "scl": 5})
        with self.assertRaisesRegex(config.ConfigError, "reserves I2C0"):
            config.validate(doc)

    def test_board_pins_also_conflict_with_active_fat_storage(self):
        for backend, pins in (("sdspi", {"clk": 4, "mosi": 5, "miso": 6, "cs": 8}),
                              ("sdmmc", {"width": 1, "clk": 4, "cmd": 5, "d0": 6})):
            doc = self.document(board="crowpanel_advance_7_s3")
            doc["libraries"] = {"fat_filesystem": True}
            doc["fat_filesystem"] = {"backend": backend, backend: pins}
            config.validate(doc)
            invalid = deepcopy(doc)
            invalid["fat_filesystem"][backend]["clk"] = 39
            with self.subTest(backend=backend), self.assertRaisesRegex(config.ConfigError, "lvgl.board"):
                config.validate(invalid)

    def test_header_is_generated_atomically_and_updated_without_stale_settings(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            value = config.validate(self.document(board="crowpanel_advance_7_s3", rotation=270))
            config.generate(value, output)
            header = output / "espos_lvgl_config.h"
            self.assertIn("#define ESPOS_LVGL_BOARD 3", header.read_text())
            self.assertIn("#define ESPOS_LVGL_ROTATION 270", header.read_text())
            modified = header.stat().st_mtime_ns
            config.generate(value, output)
            self.assertEqual(header.stat().st_mtime_ns, modified)
            config.generate(config.validate({"espos": {"name": "headless", "profile": "minimal"}}), output)
            self.assertIn("#define ESPOS_LVGL_BOARD 1", header.read_text())
            self.assertIn("#define ESPOS_LVGL_DOUBLE_BUFFER 0", header.read_text())
            self.assertNotIn("ROTATION 270", header.read_text())


if __name__ == "__main__":
    unittest.main()
