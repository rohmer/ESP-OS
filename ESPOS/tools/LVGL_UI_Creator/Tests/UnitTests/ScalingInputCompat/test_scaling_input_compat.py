import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "Runtime/compat/ScalingInputCompat.py"
MODULE = ROOT / "Runtime/compat/ScalingInputCompat.cmake"
SPEC = importlib.util.spec_from_file_location("scaling_input_compat", SCRIPT)
COMPAT = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(COMPAT)

TEXTAREA = """/* untouched header */
static void update_cursor_position_on_click(lv_event_t * e)
{
    lv_obj_t * obj = lv_event_get_current_target(e);
    lv_point_t point_act, vect_act;
    lv_indev_get_point(click_source, &point_act);
    lv_indev_get_vect(click_source, &vect_act);

    if(point_act.x < 0 || point_act.y < 0) return; /*Ignore event from keypad*/
    lv_point_t rel_pos;
    rel_pos.x = point_act.x - label_coords.x1;
}
/* untouched trailer */
"""
KEYBOARD = """/* untouched keyboard header */
void show_variants(KeyboardView& view, const Slot& slot)
{
    const auto screen_width = lv_display_get_horizontal_resolution(display);
    lv_area_t anchor;
    lv_obj_get_coords(slot.button, &anchor);
    const auto padding = std::min<std::int32_t>(4, (std::min(screen_width, screen_height) - 1) / 2);
}
"""


def widget_source(kind):
    functions = []
    for signature in dict.fromkeys(spec[0] for spec in COMPAT.WIDGET_POINTS[kind]):
        lines = [signature, "{"]
        for expected, indentation, _ in COMPAT.WIDGET_POINTS[kind]:
            if expected == signature:
                lines.append(" " * indentation + "lv_indev_get_point(indev, &p);")
        functions.append("\n".join(lines + ["}"]))
    return "/* untouched widget source */\n" + "\n\n".join(functions) + "\n"


class PatchTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.textarea = self.root / "lvgl/src/widgets/textarea/lv_textarea.c"
        self.keyboard = self.root / "keyboard/src/Keyboard.cpp"
        self.version = self.root / "lvgl/include/lvgl/lv_version.h"
        for path, value in ((self.textarea, TEXTAREA), (self.keyboard, KEYBOARD),
                            (self.version, "#define LVGL_VERSION_MAJOR 9\n#define LVGL_VERSION_MINOR 6\n#define LVGL_VERSION_PATCH 0\n")):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(value.encode())
        self.output = self.root / "build/generated"

    def tearDown(self):
        self.temporary.cleanup()

    def test_two_exact_insertions_and_original_sources_unchanged(self):
        before = [p.read_bytes() for p in (self.textarea, self.keyboard)]
        manifest = COMPAT.generate(self.textarea, self.keyboard, self.output)
        for original, source, entry, statement in zip(before, (self.textarea, self.keyboard), manifest["files"], (COMPAT.CARET, COMPAT.ANCHOR)):
            generated = Path(entry["output"]).read_bytes()
            self.assertEqual(generated.replace((statement + "\n").encode(), b"", 1), original)
            self.assertEqual(source.read_bytes(), original)
            self.assertEqual(entry["input_sha256"], COMPAT.sha256(original))
            self.assertEqual(entry["output_sha256"], COMPAT.sha256(generated))
        patched = (self.output / "lv_textarea.c").read_text()
        self.assertLess(patched.index("Ignore event from keypad"), patched.index(COMPAT.CARET))
        self.assertLess(patched.index(COMPAT.CARET), patched.index("lv_point_t rel_pos"))

    def test_crlf_and_already_correct_are_preserved(self):
        for original, kind in ((TEXTAREA, "textarea"), (KEYBOARD, "keyboard")):
            patched, status = COMPAT.insert_statement(original.replace("\n", "\r\n").encode(), kind)
            self.assertEqual(status, "applied")
            self.assertNotIn(b"\n", patched.replace(b"\r\n", b""))
            again, status = COMPAT.insert_statement(patched, kind)
            self.assertEqual(status, "already-correct")
            self.assertEqual(again, patched)

    def test_optional_widgets_have_only_the_audited_insertions(self):
        widgets = {}
        for kind, specifications in COMPAT.WIDGET_POINTS.items():
            original = widget_source(kind).encode()
            patched, status = COMPAT.insert_statement(original, kind)
            self.assertEqual(status, "applied")
            self.assertEqual(patched.count(b"lv_obj_transform_point("), len(specifications))
            restored = patched
            for _, indentation, object_name in specifications:
                statement = " " * indentation + f"lv_obj_transform_point({object_name}, &p, LV_OBJ_POINT_TRANSFORM_FLAG_INVERSE_RECURSIVE);\n"
                restored = restored.replace(statement.encode(), b"", 1)
            self.assertEqual(restored, original)
            self.assertEqual(COMPAT.insert_statement(patched, kind), (patched, "already-correct"))
            with self.assertRaises(COMPAT.CompatibilityError):
                COMPAT.insert_statement(original.replace(b"get_point(indev", b"get_point(other", 1), kind)
            path = self.root / f"lvgl/src/widgets/{kind}/lv_{kind}.c"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(original)
            widgets[kind] = path
        manifest = COMPAT.generate(self.textarea, self.keyboard, self.output, widgets=widgets)
        self.assertEqual(len(manifest["files"]), 7)
        for kind, path in widgets.items():
            self.assertEqual(path.read_text(), widget_source(kind))

    def test_malformed_and_duplicate_contexts_rejected(self):
        bad_cases = [
            (TEXTAREA.replace("lv_indev_get_point(click_source", "lv_indev_get_point(other"), "textarea"),
            (TEXTAREA + TEXTAREA, "textarea"),
            (TEXTAREA.replace("\n}", "\n"), "textarea"),
            (TEXTAREA.replace("    lv_indev_get_vect", COMPAT.CARET + "\n    lv_indev_get_vect"), "textarea"),
            (KEYBOARD.replace("    lv_area_t anchor;", "    lv_area_t other;"), "keyboard"),
            (KEYBOARD.replace("    lv_obj_get_coords(slot.button, &anchor);", "    lv_obj_get_coords(slot.button, &anchor);\n    lv_obj_get_coords(slot.button, &anchor);"), "keyboard"),
        ]
        for source, kind in bad_cases:
            with self.subTest(kind=kind, source=source), self.assertRaises(COMPAT.CompatibilityError):
                COMPAT.insert_statement(source.encode(), kind)

    def test_both_validate_before_any_output_and_version_fail_closed(self):
        self.keyboard.write_text("not the audited keyboard")
        with self.assertRaises(COMPAT.CompatibilityError):
            COMPAT.generate(self.textarea, self.keyboard, self.output)
        self.assertFalse(self.output.exists())
        self.keyboard.write_bytes(KEYBOARD.encode())
        self.version.write_text("#define LVGL_VERSION_MAJOR 9\n#define LVGL_VERSION_MINOR 7\n#define LVGL_VERSION_PATCH 0\n")
        with self.assertRaises(COMPAT.CompatibilityError):
            COMPAT.generate(self.textarea, self.keyboard, self.output)
        self.assertFalse(self.output.exists())

    def test_sources_cannot_be_overwritten_and_keyboard_is_optional(self):
        with self.assertRaises(COMPAT.CompatibilityError):
            COMPAT.generate(self.textarea, self.keyboard, self.textarea.parent)
        manifest = COMPAT.generate(self.textarea, None, self.output)
        self.assertEqual(len(manifest["files"]), 1)
        self.assertFalse((self.output / "Keyboard.cpp").exists())

    def test_repeated_generation_preserves_outputs_and_records_version_hash(self):
        first = COMPAT.generate(self.textarea, self.keyboard, self.output)
        paths = list(self.output.iterdir())
        times = {p: p.stat().st_mtime_ns for p in paths}
        self.assertEqual(first, COMPAT.generate(self.textarea, self.keyboard, self.output))
        self.assertEqual(times, {p: p.stat().st_mtime_ns for p in paths})
        self.assertEqual(json.loads((self.output / "manifest.json").read_text()), first)
        self.assertEqual(first["version_header_sha256"], COMPAT.sha256(self.version.read_bytes()))

    def test_cmake_replaces_only_selected_sources_and_preserves_flags(self):
        cmake = os.environ.get("CMAKE_COMMAND") or shutil.which("cmake")
        ninja = shutil.which("ninja") or "C:/Espressif/tools/ninja/1.12.1/ninja.exe"
        if not cmake or not Path(ninja).exists():
            self.skipTest("CMake/Ninja unavailable")
        for with_keyboard in (True, False):
            project = self.root / ("two-targets" if with_keyboard else "no-keyboard")
            project.mkdir()
            untouched = project / "untouched.c"
            untouched.write_text("/* unrelated */\n")
            optional_sources = []
            if with_keyboard:
                for kind in COMPAT.WIDGET_POINTS:
                    path = self.root / f"lvgl/src/widgets/{kind}/lv_{kind}.c"
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text(widget_source(kind))
                    optional_sources.append(path)
            source_arguments = " ".join('"' + path.as_posix() + '"' for path in optional_sources)
            keyboard_target = f'add_custom_target(keyboard SOURCES "{self.keyboard.as_posix()}")\n' if with_keyboard else ""
            keyword = "KEYBOARD_TARGET keyboard" if with_keyboard else ""
            project.joinpath("CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.24)
project(ScalingInputCompat LANGUAGES NONE)
add_custom_target(lvgl SOURCES "{self.textarea.as_posix()}" "{untouched.as_posix()}" {source_arguments})
{keyboard_target}
set_property(TARGET lvgl PROPERTY COMPILE_DEFINITIONS KEEP_TARGET=1)
set_source_files_properties("{self.textarea.as_posix()}" PROPERTIES COMPILE_OPTIONS "-DKEEP_SOURCE=1" INCLUDE_DIRECTORIES "{project.as_posix()}")
include("{MODULE.as_posix()}")
espos_apply_scaling_input_compat(LVGL_TARGET lvgl {keyword} PYTHON_EXECUTABLE "{Path(sys.executable).as_posix()}")
espos_apply_scaling_input_compat(LVGL_TARGET lvgl {keyword} PYTHON_EXECUTABLE "{Path(sys.executable).as_posix()}")
get_target_property(sources lvgl SOURCES)
list(LENGTH sources count)
if(NOT count EQUAL {2 + len(optional_sources)} OR NOT "{untouched.as_posix()}" IN_LIST sources)
  message(FATAL_ERROR "Unrelated target source was changed")
endif()
list(GET sources 0 generated)
if(NOT generated MATCHES "scaling-input-compat/lv_textarea\\\\.c$")
  message(FATAL_ERROR "Selected source was not replaced")
endif()
get_target_property(definitions lvgl COMPILE_DEFINITIONS)
get_source_file_property(options "${{generated}}" TARGET_DIRECTORY lvgl COMPILE_OPTIONS)
get_source_file_property(includes "${{generated}}" TARGET_DIRECTORY lvgl INCLUDE_DIRECTORIES)
if(NOT definitions STREQUAL "KEEP_TARGET=1" OR NOT options STREQUAL "-DKEEP_SOURCE=1")
  message(FATAL_ERROR "Compilation flags were changed")
endif()
set(expected_original "{self.textarea.parent.as_posix()}")
set(expected_preserved "{project.as_posix()}")
if(WIN32)
  string(TOLOWER "${{includes}}" includes)
  string(TOLOWER "${{expected_original}}" expected_original)
  string(TOLOWER "${{expected_preserved}}" expected_preserved)
endif()
if(NOT expected_original IN_LIST includes OR NOT expected_preserved IN_LIST includes)
  message(FATAL_ERROR "Original relative-include resolution was lost: ${{includes}}; expected {self.textarea.parent.as_posix()} and {project.as_posix()}")
endif()
''')
            result = subprocess.run([cmake, "-S", str(project), "-B", str(project / "build"), "-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_idf_hook_waits_for_later_component_targets(self):
        cmake = os.environ.get("CMAKE_COMMAND") or shutil.which("cmake")
        ninja = shutil.which("ninja") or "C:/Espressif/tools/ninja/1.12.1/ninja.exe"
        if not cmake or not Path(ninja).exists():
            self.skipTest("CMake/Ninja unavailable")
        project = self.root / "deferred-idf"
        component = project / "GeneratedUI"
        component.mkdir(parents=True)
        component.joinpath("CMakeLists.txt").write_text(f'''include("{MODULE.as_posix()}")
espos_apply_scaling_input_compat()
espos_apply_scaling_input_compat()
''')
        project.joinpath("CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.24)
project(DeferredInputCompat LANGUAGES NONE)
function(idf_component_get_property result component property)
  set(${{result}} "__idf_${{component}}" PARENT_SCOPE)
endfunction()
function(idf_build_get_property result property)
  set(${{result}} "{Path(sys.executable).as_posix()}" PARENT_SCOPE)
endfunction()
add_subdirectory(GeneratedUI)
add_custom_target(__idf_lvgl SOURCES "{self.textarea.as_posix()}")
add_custom_target(__idf_AdvancedKeyboard SOURCES "{self.keyboard.as_posix()}")
function(verify_deferred_sources)
  foreach(target IN ITEMS __idf_lvgl __idf_AdvancedKeyboard)
    get_target_property(generated ${{target}} ESPOS_SCALING_INPUT_COMPAT)
    if(NOT generated OR NOT EXISTS "${{generated}}")
      message(FATAL_ERROR "Deferred hook missed ${{target}}")
    endif()
  endforeach()
endfunction()
cmake_language(DEFER CALL verify_deferred_sources)
''')
        result = subprocess.run([cmake, "-S", str(project), "-B", str(project / "build"), "-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
