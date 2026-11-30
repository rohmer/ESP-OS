"""Build-time branding contracts: exact pixels, bounded decoding and rebuilds."""

from copy import deepcopy
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/python"))
import boot_screen_assets as assets
import espos_config


def chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))


def png(width=1, height=1, color=6, raw=b"\0\x12\x34\x56\x78", depth=8, interlace=0, before=(), after=()):
    header = chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, interlace))
    return assets.PNG_SIGNATURE + header + b"".join(before) + chunk(b"IDAT", zlib.compress(raw)) + b"".join(after) + chunk(b"IEND", b"")


class PngLogoTests(unittest.TestCase):
    def test_rgba_and_rgb_exact_straight_alpha_bgra_pixels(self):
        image = assets.decode_png(png())
        self.assertEqual((image.width, image.height, image.bgra), (1, 1, b"\x56\x34\x12\x78"))
        image = assets.decode_png(png(color=2, raw=b"\0\x11\x22\x33"))
        self.assertEqual(image.bgra, b"\x33\x22\x11\xff")

    def test_all_five_row_filters_with_previous_rows_and_wrapping(self):
        rows = [bytes((index * 47 + row * 89) % 256 for index in range(20)) for row in range(3)]
        expected = b"".join(bytes((row[x + 2], row[x + 1], row[x], row[x + 3]))
                            for row in rows for x in range(0, len(row), 4))
        for filtering in range(5):
            with self.subTest(filter=filtering):
                previous = bytes(20)
                encoded = bytearray()
                for row in rows:
                    encoded.append(filtering)
                    for x, value in enumerate(row):
                        left = row[x - 4] if x >= 4 else 0
                        up = previous[x]
                        corner = previous[x - 4] if x >= 4 else 0
                        prediction = (0, left, up, (left + up) // 2)[filtering] if filtering < 4 else None
                        if filtering == 4:
                            estimate = left + up - corner
                            candidates = (left, up, corner)
                            prediction = min(candidates, key=lambda candidate: abs(estimate - candidate))
                        encoded.append((value - prediction) % 256)
                    previous = row
                self.assertEqual(assets.decode_png(png(width=5, height=3, raw=encoded)).bgra, expected)

    def test_grayscale_and_grayscale_alpha(self):
        self.assertEqual(assets.decode_png(png(color=0, raw=b"\0\x80")).bgra, b"\x80\x80\x80\xff")
        self.assertEqual(assets.decode_png(png(color=4, raw=b"\0\x80\x40")).bgra, b"\x80\x80\x80\x40")

    def test_color_key_and_indexed_transparency(self):
        gray = png(color=0, raw=b"\0\x45", before=[chunk(b"tRNS", b"\0\x45")])
        self.assertEqual(assets.decode_png(gray).bgra, b"\x45\x45\x45\0")
        rgb = png(color=2, raw=b"\0\x12\x34\x56", before=[chunk(b"tRNS", b"\0\x12\0\x34\0\x56")])
        self.assertEqual(assets.decode_png(rgb).bgra, b"\x56\x34\x12\0")
        indexed = png(width=2, color=3, raw=b"\0\0\1", before=[
            chunk(b"PLTE", b"\x11\x22\x33\xaa\xbb\xcc"), chunk(b"tRNS", b"\x80")])
        self.assertEqual(assets.decode_png(indexed).bgra, b"\x33\x22\x11\x80\xcc\xbb\xaa\xff")

    def test_split_idat_and_ignored_ancillary_chunks(self):
        data = zlib.compress(b"\0\x12\x34\x56\x78")
        image = (assets.PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0)) +
                 chunk(b"tEXt", b"author\0test") + chunk(b"IDAT", data[:3]) + chunk(b"IDAT", data[3:]) + chunk(b"IEND", b""))
        self.assertEqual(assets.decode_png(image).bgra, b"\x56\x34\x12\x78")

    def test_rejects_bad_crc_truncation_signature_and_trailing_bytes(self):
        valid = png()
        crc_bad = valid[:29] + bytes([valid[29] ^ 1]) + valid[30:]
        for data in (b"not a png", valid[:8], valid[:-1], valid[:20], crc_bad, valid + b"tail"):
            with self.subTest(length=len(data)), self.assertRaises(assets.LogoError):
                assets.decode_png(data)

    def test_rejects_dimensions_sample_format_and_interlace(self):
        for changes in ({"width": 0}, {"height": 0}, {"width": 513}, {"height": 513},
                        {"width": 512, "height": 129}, {"depth": 16}, {"depth": 4},
                        {"color": 5}, {"interlace": 1}):
            with self.subTest(changes=changes), self.assertRaises(assets.LogoError):
                assets.decode_png(png(**changes))

    def test_accepts_exact_pixel_bound(self):
        image = assets.decode_png(png(width=256, height=256, color=0, raw=(b"\0" + b"\x7f" * 256) * 256))
        self.assertEqual(len(image.bgra), 65536 * 4)

    def test_rejects_oversize_file_before_parsing(self):
        with self.assertRaisesRegex(assets.LogoError, "2 MiB"):
            assets.decode_png(bytes(assets.MAX_PNG_BYTES + 1))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "large.png"
            path.write_bytes(bytes(assets.MAX_PNG_BYTES + 1))
            with self.assertRaisesRegex(assets.LogoError, "2 MiB"):
                assets.read_png(path)

    def test_rejects_invalid_filter_palette_and_transparency(self):
        invalid = [png(raw=b"\5\x12\x34\x56\x78"), png(color=3, raw=b"\0\0"),
                   png(color=3, raw=b"\0\1", before=[chunk(b"PLTE", b"\1\2\3")]),
                   png(color=6, before=[chunk(b"tRNS", b"\0")]),
                   png(color=0, raw=b"\0\x12", before=[chunk(b"tRNS", b"\x01\x12")])]
        for image in invalid:
            with self.subTest(image=image), self.assertRaises(assets.LogoError):
                assets.decode_png(image)

    def test_rejects_inflation_bomb_wrong_length_and_extra_zlib_stream(self):
        for raw in (b"", b"\0\1\2\3", b"\0" * 1024 * 1024):
            with self.subTest(length=len(raw)), self.assertRaises(assets.LogoError):
                assets.decode_png(png(raw=raw))
        image = assets.PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
        for stream in (b"bad", zlib.compress(b"\0\1\2\3\4")[:-1],
                       zlib.compress(b"\0\1\2\3\4") + zlib.compress(b"ignored")):
            with self.subTest(stream=stream), self.assertRaises(assets.LogoError):
                assets.decode_png(image + chunk(b"IDAT", stream) + chunk(b"IEND", b""))

    def test_rejects_critical_chunks_duplicate_header_and_noncontiguous_data(self):
        header = chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
        for extra in (chunk(b"ABCD", b""), header):
            with self.assertRaises(assets.LogoError):
                assets.decode_png(assets.PNG_SIGNATURE + header + extra + chunk(b"IDAT", zlib.compress(b"\0\1\2\3\4")) + chunk(b"IEND", b""))
        with self.assertRaises(assets.LogoError):
            assets.decode_png(png(after=[chunk(b"tEXt", b"name\0test"), chunk(b"IDAT", b"")]))


class BootConfigurationTests(unittest.TestCase):
    def setUp(self):
        self.document = {"espos": {"name": "boot-node", "profile": "full"}, "lvgl": {"enabled": True}}

    def test_defaults_preserve_existing_title_and_colors(self):
        config = espos_config.validate(self.document)
        self.assertEqual(config.boot_screen.title, "ESP-OS")
        self.assertEqual(config.boot_screen.colors, espos_config.BOOT_COLORS)
        header = espos_config.boot_screen_header(config.boot_screen)
        self.assertIn('#define ESPOS_BOOT_TITLE "ESP-OS"', header)
        self.assertIn("#define ESPOS_BOOT_BAR_COLOR 0x45cdb1u", header)
        self.assertIn("#define ESPOS_BOOT_HAS_LOGO 0", header)

    def test_custom_title_all_colors_and_utf8_escape(self):
        self.document["boot_screen"] = {"title": 'Café "device"', "colors": {key: "#12abEF" for key, _ in espos_config.BOOT_COLORS}}
        config = espos_config.validate(self.document)
        header = espos_config.boot_screen_header(config.boot_screen)
        self.assertIn('\\xc3\\xa9', header)
        self.assertEqual([value for _, value in config.boot_screen.colors], [0x12ABEF] * 7)

    def test_title_and_color_validation(self):
        bad_titles = (None, 4, True, "", "   ", "x" * 97, "é" * 49, "line\nbreak", "tab\ttext", "nul\0text", "control\x85", "\ud800")
        for title in bad_titles:
            with self.subTest(title=repr(title)), self.assertRaises(espos_config.ConfigError):
                espos_config.validate({**self.document, "boot_screen": {"title": title}})
        for color in (None, 0x123456, True, "123456", "#abc", "#1234567", "#12xx34"):
            with self.subTest(color=color), self.assertRaises(espos_config.ConfigError):
                espos_config.validate({**self.document, "boot_screen": {"colors": {"bar": color}}})
        accepted = espos_config.validate({**self.document, "boot_screen": {"title": "é" * 48}})
        self.assertEqual(len(accepted.boot_screen.title.encode("utf-8")), 96)

    def test_rejects_unknown_or_malformed_settings(self):
        for branding in (None, [], {"enabled": True}, {"colors": None}, {"colors": {"unknown": "#123456"}}, {"logo": 7}, {"logo": "bad\0name.png"}):
            with self.subTest(branding=branding), self.assertRaises(espos_config.ConfigError):
                espos_config.validate({**self.document, "boot_screen": branding})

    def test_resolves_yaml_relative_logo_and_embeds_exact_pixels(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            (base / "assets").mkdir()
            logo = base / "assets/logo.png"
            logo.write_bytes(png())
            self.document["boot_screen"] = {"logo": "assets/logo.png"}
            config = espos_config.validate(self.document, base_directory=base)
            self.assertEqual(config.boot_screen.logo, logo.resolve().as_posix())
            header = espos_config.boot_screen_header(config.boot_screen)
            self.assertIn("#define ESPOS_BOOT_HAS_LOGO 1", header)
            self.assertIn("0x56, 0x34, 0x12, 0x78", header)
            self.assertIn("inline constexpr lv_image_dsc_t espos_boot_logo", header)
            self.assertIn("image.header.stride = 4", header)
            self.assertIn(logo.resolve().as_posix(), espos_config.cmake_source(config))

    def test_generation_is_incremental_and_removes_unused_header(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "generated"
            config = espos_config.validate(self.document)
            espos_config.generate(config, output)
            header = output / "espos_boot_screen.h"
            timestamp = header.stat().st_mtime_ns
            espos_config.generate(config, output)
            self.assertEqual(header.stat().st_mtime_ns, timestamp)
            document = deepcopy(self.document)
            document["boot_screen"] = {"title": "Changed title"}
            espos_config.generate(espos_config.validate(document), output)
            self.assertIn("Changed title", header.read_text())
            document["lvgl"]["enabled"] = False
            espos_config.generate(espos_config.validate(document), output)
            self.assertFalse(header.exists())

    def test_logo_edit_changes_generated_flash_pixels_without_yaml_edit(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            logo = base / "logo.png"
            logo.write_bytes(png())
            self.document["boot_screen"] = {"logo": "logo.png"}
            output = base / "generated"
            espos_config.generate(espos_config.validate(self.document, base_directory=base), output)
            before = (output / "espos_boot_screen.h").read_bytes()
            logo.write_bytes(png(raw=b"\0\xff\x80\0\xff"))
            espos_config.generate(espos_config.validate(self.document, base_directory=base), output)
            self.assertNotEqual((output / "espos_boot_screen.h").read_bytes(), before)
            self.assertIn("0x00, 0x80, 0xff, 0xff", (output / "espos_boot_screen.h").read_text())

    def test_selected_bad_logo_fails_before_outputs_change(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            self.document["boot_screen"] = {"logo": "missing.png"}
            with self.assertRaisesRegex(espos_config.ConfigError, "boot_screen.logo"):
                espos_config.validate(self.document, base_directory=base)
            (base / "missing.png").write_bytes(b"not png")
            with self.assertRaisesRegex(espos_config.ConfigError, "boot_screen.logo"):
                espos_config.validate(self.document, base_directory=base)


if __name__ == "__main__":
    unittest.main()
