"""Check real QEMU pixels and compiled-flash logo placement, using SDK Python.

The fixture deliberately uses four solid RGBA panels and a white border so
geometry, alpha and RGB565 conversion can be checked without OCR or mockups.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

from elftools.elf.elffile import ELFFile

CUSTOM = dict(background=0x182C48, title=0xF8C040, text=0xF8F0E0,
              muted=0x80A8D0, bar_background=0x304C70, bar=0x48D890, error=0xF06088)
DEFAULT = dict(background=0x091722, title=0xF1F7FB, text=0xD4E0E8,
               muted=0x7E9AA9, bar_background=0x203542, bar=0x45CDB1, error=0xF17979)


def rgb565(color):
    red, green, blue = color >> 16, (color >> 8) & 255, color & 255
    return ((red & 0xF8) | (red >> 5), (green & 0xFC) | (green >> 6),
            (blue & 0xF8) | (blue >> 5))


class Frame:
    def __init__(self, path):
        data = path.read_bytes()
        header = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
        assert header, path
        self.width, self.height = map(int, header.groups())
        self.pixels = data[header.end():]
        assert (self.width, self.height) == (800, 480), path
        assert len(self.pixels) == self.width * self.height * 3, path

    def pixel(self, x, y):
        start = (y * self.width + x) * 3
        return tuple(self.pixels[start:start + 3])

    def count(self, color, box):
        left, top, right, bottom = box
        return sum(self.pixel(x, y) == color for y in range(top, bottom) for x in range(left, right))


def verify_overlay(frame, label, custom):
    palette = {key: rgb565(color) for key, color in (CUSTOM if custom else DEFAULT).items()}
    assert frame.pixel(10, 10) == palette["background"], (label, "background")
    assert frame.pixel(780, 460) == palette["background"], (label, "background")
    shift = 44 if custom else 0
    text_counts = {}
    for key, box in (("title", (140, 125 + shift, 660, 162 + shift)),
                     ("muted", (140, 175 + shift, 660, 201 + shift)),
                     ("text", (140, 234 + shift, 660, 263 + shift))):
        text_counts[key] = frame.count(palette[key], box)
        assert text_counts[key] > 15, (label, key)
    assert frame.pixel(650, 300 + shift) == palette["bar_background"], (label, "rail")
    accent = "error" if label == "failed" else "bar"
    assert frame.count(palette[accent], (350, 323 + shift, 450, 349 + shift)) > 5, (label, "percentage")
    if label in ("progress", "failed"):
        assert frame.pixel(200, 300 + shift) == palette[accent], (label, "fill")
    result = {"label": label, "background_rgb565": palette["background"],
              "accent_rgb565": palette[accent], "theme_pixels_verified": True,
              "rgb565_palette": palette, "text_color_pixel_counts": text_counts}
    if custom:
        cyan, yellow = rgb565(0x00FFFF), rgb565(0xFFDC00)
        assert frame.pixel(280, 96) == cyan, (label, "opaque cyan")
        assert frame.pixel(360, 96) == yellow, (label, "opaque yellow")
        assert frame.pixel(520, 96) == palette["background"], (label, "transparent green")
        # Half-alpha straight RGBA pink over the selected background. RGB565
        # blending/rounding may differ by one 5-bit channel level (at most 8).
        expected = rgb565((140 << 16) | (22 << 8) | 100)
        actual = frame.pixel(440, 96)
        assert all(abs(a - b) <= 8 for a, b in zip(actual, expected)), (label, "half alpha", actual, expected)
        ink = [(x, y) for y in range(30, 155) for x in range(215, 585)
               if frame.pixel(x, y) != palette["background"]]
        assert ink, (label, "logo missing")
        left, right = min(x for x, _ in ink), max(x for x, _ in ink)
        top, bottom = min(y for _, y in ink), max(y for _, y in ink)
        assert abs((right - left + 1) - 320) <= 3 and abs((bottom - top + 1) - 80) <= 3, (label, "scaled logo bounds", left, top, right, bottom)
        assert abs((left + right) / 2 - 400) <= 2 and abs((top + bottom) / 2 - 96) <= 2, (label, "logo center")
        result.update(logo_bounds_inclusive=[left, top, right, bottom], logo_center=[(left + right) / 2, (top + bottom) / 2],
                      opaque_panels_verified=True, transparent_panel_verified=True,
                      half_alpha_pixel=list(actual), expected_half_alpha_rgb565=list(expected))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--default", action="store_true")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    report = json.loads(args.report.read_text(encoding="utf-8"))
    custom = not args.default
    header_path = Path(report["generated_boot_header"]["path"])
    header = header_path.read_text(encoding="utf-8")
    assert hashlib.sha256(header_path.read_bytes()).hexdigest() == report["generated_boot_header"]["sha256"]
    assert '#define ESPOS_BOOT_TITLE "' + ("ORBIT SYSTEMS" if custom else "ESP-OS") + '"' in header
    assert f"#define ESPOS_BOOT_HAS_LOGO {int(custom)}" in header
    for key, color in (CUSTOM if custom else DEFAULT).items():
        assert f"#define ESPOS_BOOT_{key.upper()}_COLOR 0x{color:06x}u" in header, key
    build = args.report.resolve().parent
    settings = (build / "sdkconfig").read_text(encoding="utf-8")
    assert "CONFIG_LV_USE_LODEPNG=y" not in settings and "CONFIG_LV_USE_LIBPNG=y" not in settings
    elf_path = Path(report.get("saved_elf", build / "ESPOS.elf"))
    with elf_path.open("rb") as source:
        elf = ELFFile(source)
        symbols = list(elf.get_section_by_name(".symtab").iter_symbols())
        logo = [symbol for symbol in symbols if symbol.name == "espos_boot_logo_pixels"]
        assert not any("lodepng" in symbol.name.lower() or "lv_libpng" in symbol.name.lower() for symbol in symbols)
        assert bool(logo) == custom
        logo_storage = None
        if custom:
            assert len(logo) == 1 and logo[0]["st_size"] == 384 * 96 * 4
            section = elf.get_section(logo[0]["st_shndx"])
            assert section.name == ".flash.rodata", section.name
            logo_storage = {"symbol": logo[0].name, "bytes": logo[0]["st_size"],
                            "address": hex(logo[0]["st_value"]), "section": section.name}
    frames = []
    for screenshot in report.get("qemu", {}).get("screenshots", []):
        png = Path(screenshot["png"])
        assert hashlib.sha256(png.read_bytes()).hexdigest() == screenshot["png_sha256"]
        frame = Frame(png.with_suffix(".ppm"))
        if screenshot["label"] == "application":
            assert frame.pixel(10, 10) != rgb565((CUSTOM if custom else DEFAULT)["background"])
            frames.append({"label": "application", "boot_overlay_removed": True})
        else:
            frames.append(verify_overlay(frame, screenshot["label"], custom))
    result = {"case": report["case"], "report": str(args.report.resolve()),
              "generated_title_and_seven_colors_verified": True,
              "runtime_png_decoders_disabled_and_unlinked": True,
              "logo_flash_storage": logo_storage, "frames": frames,
              "title_text_requires_visual_review": True}
    output = args.output or args.report.with_name("branding-pixel-results.json")
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
