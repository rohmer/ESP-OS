"""Generate audited input-coordinate fixes without modifying dependencies.

LVGL 9.6 textarea pointer coordinates need an inverse recursive transform before
native caret/selection calculations. AdvancedKeyboard's top-layer Unicode popup
needs its key anchor transformed into display coordinates. Each correction adds
exactly one statement; source/version/context mismatches fail closed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile


class CompatibilityError(ValueError):
    pass


CARET = "    lv_obj_transform_point(obj, &point_act, LV_OBJ_POINT_TRANSFORM_FLAG_INVERSE_RECURSIVE);"
ANCHOR = "    lv_obj_get_transformed_area(slot.button, &anchor, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);"
WIDGET_POINTS = {
    "arc": [("static void lv_arc_event(const lv_obj_class_t * class_p, lv_event_t * e)", 8, "obj")],
    "buttonmatrix": [("static void lv_buttonmatrix_event(const lv_obj_class_t * class_p, lv_event_t * e)", 12, "obj"),
                     ("static void lv_buttonmatrix_event(const lv_obj_class_t * class_p, lv_event_t * e)", 16, "obj")],
    "chart": [("static void lv_chart_event(const lv_obj_class_t * class_p, lv_event_t * e)", 8, "obj")],
    "table": [("static lv_result_t get_pressed_cell(lv_obj_t * obj, uint32_t * row, uint32_t * col)", 4, "obj")],
    "dropdown": [("static lv_result_t list_release_handler(lv_obj_t * list_obj)", 8, "list_obj"),
                 ("static void list_press_handler(lv_obj_t * list_obj)", 8, "list_obj")],
}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def source_text(data: bytes) -> tuple[str, str]:
    text = data.decode("utf-8")
    newline = "\r\n" if "\r\n" in text else "\n"
    if "\r" in text.replace("\r\n", "") or (newline == "\r\n" and "\n" in text.replace("\r\n", "")):
        raise CompatibilityError("Mixed/unsupported source line endings")
    return text.replace("\r\n", "\n"), newline


def function_body(text: str, signature: str) -> tuple[int, int, str]:
    pattern = re.compile(r"(?m)^" + re.escape(signature) + r"\n\{\n")
    matches = list(pattern.finditer(text))
    if len(matches) != 1:
        raise CompatibilityError(f"Expected one audited function definition: {signature}")
    begin = matches[0].start()
    end = text.find("\n}", matches[0].end())
    if end < 0:
        raise CompatibilityError("Audited function has no closing brace")
    end += 2
    return begin, end, text[begin:end]


def insert_statement(data: bytes, kind: str) -> tuple[bytes, str]:
    text, newline = source_text(data)
    if kind in WIDGET_POINTS:
        changed = False
        signatures = dict.fromkeys(spec[0] for spec in WIDGET_POINTS[kind])
        for signature in signatures:
            begin, end, body = function_body(text, signature)
            lines = body.split("\n")
            insertions = []
            already_correct = 0
            for expected_signature, indentation, object_name in WIDGET_POINTS[kind]:
                if expected_signature != signature:
                    continue
                spaces = " " * indentation
                before = spaces + "lv_indev_get_point(indev, &p);"
                statement = spaces + f"lv_obj_transform_point({object_name}, &p, LV_OBJ_POINT_TRANSFORM_FLAG_INVERSE_RECURSIVE);"
                positions = [i for i, line in enumerate(lines) if line == before]
                if len(positions) != 1:
                    raise CompatibilityError(f"Unique audited pointer read missing for {kind}: {signature}")
                position = positions[0] + 1
                if position < len(lines) and lines[position] == statement:
                    already_correct += 1
                else:
                    insertions.append((position, statement))
            if body.count("lv_obj_transform_point(") != already_correct:
                raise CompatibilityError(f"Widget {kind} has a different existing pointer transform; review required")
            for position, statement in sorted(insertions, reverse=True):
                lines.insert(position, statement)
                changed = True
            text = text[:begin] + "\n".join(lines) + text[end:]
        return text.replace("\n", newline).encode("utf-8"), "applied" if changed else "already-correct"
    if kind == "textarea":
        begin, end, body = function_body(text, "static void update_cursor_position_on_click(lv_event_t * e)")
        guard = "    if(point_act.x < 0 || point_act.y < 0) return; /*Ignore event from keypad*/"
        before, statement, after = guard, CARET, "    lv_point_t rel_pos;"
        if body.count("    lv_indev_get_point(click_source, &point_act);") != 1 or body.count("    lv_obj_t * obj = lv_event_get_current_target(e);") != 1:
            raise CompatibilityError("Textarea pointer/object context differs from audited LVGL 9.6 source")
        if "lv_obj_transform_point(" in body and statement not in body:
            raise CompatibilityError("Textarea already has a different transform; review required")
    elif kind == "keyboard":
        begin, end, body = function_body(text, "void show_variants(KeyboardView& view, const Slot& slot)")
        before, statement = "    lv_obj_get_coords(slot.button, &anchor);", ANCHOR
        after = "    const auto padding = std::min<std::int32_t>(4, (std::min(screen_width, screen_height) - 1) / 2);"
        if body.count("    lv_area_t anchor;") != 1 or body.count(before) != 1 or body.count("    const auto screen_width = lv_display_get_horizontal_resolution(display);") != 1:
            raise CompatibilityError("Keyboard popup context differs from audited source")
        if "lv_obj_get_transformed_area(" in body and statement not in body:
            raise CompatibilityError("Keyboard already has a different anchor transform; review required")
    else:
        raise CompatibilityError(f"Unknown patch kind: {kind}")
    old = before + "\n" + after
    corrected = before + "\n" + statement + "\n" + after
    if body.count(corrected) == 1 and body.count(statement) == 1:
        return data, "already-correct"
    if statement in body or body.count(old) != 1:
        raise CompatibilityError(f"Unique insertion context missing for {kind}")
    body = body.replace(old, corrected, 1)
    return (text[:begin] + body + text[end:]).replace("\n", newline).encode("utf-8"), "applied"


def version_header(textarea: Path, explicit: Path | None) -> tuple[Path, tuple[int, int, int]]:
    if explicit:
        candidates = [explicit]
    else:
        if len(textarea.parents) < 4:
            raise CompatibilityError("Cannot locate LVGL root from the selected textarea source")
        root = textarea.parents[3]
        candidates = [root / "include/lvgl/lv_version.h", root / "lv_version.h"]
    for header in candidates:
        if header is None or not header.is_file():
            continue
        text = header.read_text(encoding="utf-8")
        values = []
        for key in ("MAJOR", "MINOR", "PATCH"):
            matches = re.findall(r"(?m)^\s*#\s*define\s+LVGL_VERSION_" + key + r"\s+(\d+)\s*$", text)
            if len(matches) != 1:
                break
            values.append(int(matches[0]))
        if len(values) == 3:
            if values[:2] != [9, 6]:
                raise CompatibilityError(f"Compatibility fixes require LVGL 9.6.x, found {values}")
            return header.resolve(), tuple(values)
    raise CompatibilityError("Cannot verify the selected LVGL 9.6 version header")


def write_if_changed(path: Path, data: bytes) -> None:
    if path.is_file() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    descriptor, temporary = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(data)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def generate(textarea: Path, keyboard: Path | None, output: Path, version: Path | None = None,
             widgets: dict[str, Path] | None = None) -> dict:
    textarea, output = textarea.resolve(), output.resolve()
    keyboard = keyboard.resolve() if keyboard else None
    if textarea.name != "lv_textarea.c" or (keyboard and keyboard.name != "Keyboard.cpp"):
        raise CompatibilityError("Expected lv_textarea.c and Keyboard.cpp source files")
    header, selected_version = version_header(textarea, version)
    prepared = []
    inputs = [("textarea", textarea, "lv_textarea.c")]
    if keyboard:
        inputs.append(("keyboard", keyboard, "Keyboard.cpp"))
    for kind, source in (widgets or {}).items():
        if kind not in WIDGET_POINTS or source.name != f"lv_{kind}.c":
            raise CompatibilityError(f"Unexpected optional widget source: {kind}: {source}")
        inputs.append((kind, source.resolve(), source.name))
    source_paths = [entry[1] for entry in inputs]
    for kind, source, name in inputs:
        destination = output / name
        if destination in source_paths:
            raise CompatibilityError("Build output must not overwrite dependency source files")
        original = source.read_bytes()
        patched, status = insert_statement(original, kind)
        prepared.append((destination, patched, {"kind": kind, "input": str(source), "output": str(destination),
                         "input_sha256": sha256(original), "output_sha256": sha256(patched), "status": status}))
    manifest = {"format_version": 1, "compatibility": "espos-scaling-input-v1", "lvgl_version": list(selected_version),
                "version_header": str(header), "version_header_sha256": sha256(header.read_bytes()),
                "files": [entry[2] for entry in prepared]}
    # Validate both sources before creating any output. Dependencies are read-only.
    for destination, data, _ in prepared:
        write_if_changed(destination, data)
    write_if_changed(output / "manifest.json", (json.dumps(manifest, indent=2) + "\n").encode("utf-8"))
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lvgl-textarea", type=Path, required=True)
    parser.add_argument("--advanced-keyboard", type=Path)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--lvgl-version-header", type=Path)
    for kind in WIDGET_POINTS:
        parser.add_argument("--lvgl-" + kind, type=Path)
    options = parser.parse_args()
    try:
        widgets = {kind: getattr(options, "lvgl_" + kind) for kind in WIDGET_POINTS if getattr(options, "lvgl_" + kind)}
        result = generate(options.lvgl_textarea, options.advanced_keyboard, options.output_dir, options.lvgl_version_header, widgets)
    except (CompatibilityError, OSError, UnicodeError) as error:
        parser.exit(1, f"Scaling input compatibility: {error}\n")
    print(json.dumps(result, separators=(",", ":")))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
