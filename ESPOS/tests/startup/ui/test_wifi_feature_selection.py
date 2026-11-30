"""Execute Keyboard's real CMake source/definition selection without ESP-IDF."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


KEYBOARD_CMAKE = Path(__file__).resolve().parents[3] / 'Keyboard/CMakeLists.txt'

# Only SDK registration/target primitives are replaced. The copied component
# CMake is unmodified: its own conditions choose the sources and definitions.
DRIVER = r'''cmake_minimum_required(VERSION 3.22)
set(fixture_root "${CMAKE_CURRENT_LIST_DIR}")
set(COMPONENT_LIB fixture_keyboard)
function(idf_build_get_property output property)
    if(property STREQUAL "IDF_TARGET")
        set(${output} esp32s3 PARENT_SCOPE)
    elseif(property STREQUAL "BUILD_DIR")
        set(${output} "${fixture_root}/sdk-build" PARENT_SCOPE)
    elseif(property STREQUAL "PROJECT_DIR")
        set(${output} "${fixture_root}" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "Unexpected SDK property: ${property}")
    endif()
endfunction()
function(idf_component_register)
    cmake_parse_arguments(component "" "" "SRCS;INCLUDE_DIRS;PRIV_INCLUDE_DIRS;REQUIRES;PRIV_REQUIRES" ${ARGN})
    if(component_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unexpected component registration argument")
    endif()
    set_property(GLOBAL PROPERTY selected_sources "${component_SRCS}")
endfunction()
function(target_compile_definitions target)
    if(NOT target STREQUAL "fixture_keyboard")
        message(FATAL_ERROR "Unexpected compile-definition target")
    endif()
    set_property(GLOBAL APPEND PROPERTY selected_definitions ${ARGN})
endfunction()
function(target_compile_features)
endfunction()
function(target_compile_options)
endfunction()
include("${CMAKE_CURRENT_LIST_DIR}/Keyboard/CMakeLists.txt")
set(result "{\"sources\": [], \"definitions\": []}")
foreach(field IN ITEMS sources definitions)
    get_property(values GLOBAL PROPERTY "selected_${field}")
    foreach(value IN LISTS values)
        string(REPLACE "\\" "\\\\" escaped "${value}")
        string(REPLACE "\"" "\\\"" escaped "${escaped}")
        string(JSON length LENGTH "${result}" "${field}")
        string(JSON result SET "${result}" "${field}" ${length} "\"${escaped}\"")
    endforeach()
endforeach()
file(WRITE "${CMAKE_CURRENT_LIST_DIR}/selected.json" "${result}\n")
'''


class WifiSetupFeatureSelection(unittest.TestCase):
    def assert_selection(self, lvgl, wifi):
        cmake = os.environ.get('ESPOS_CMAKE_COMMAND') or shutil.which('cmake')
        self.assertTrue(cmake, 'CMake is required for the component selection test')
        with tempfile.TemporaryDirectory(prefix='espos wifi selection ') as temporary:
            root = Path(temporary)
            (root / 'Keyboard').mkdir()
            shutil.copyfile(KEYBOARD_CMAKE, root / 'Keyboard/CMakeLists.txt')
            (root / 'tools').mkdir()
            (root / 'tools/advanced_keyboard_dependency.cmake').write_text(
                'function(espos_require_advanced_keyboard)\n'
                'set(ADVANCED_KEYBOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}/dependency" PARENT_SCOPE)\n'
                'endfunction()\n', encoding='utf-8')
            generated = root / 'sdk-build/generated'
            generated.mkdir(parents=True)
            (generated / 'espos_components.cmake').write_text(
                f'set(ESPOS_USE_LVGL {"ON" if lvgl else "OFF"})\n'
                f'set(ESPOS_USE_WIFI {"ON" if wifi else "OFF"})\n'
                'set(ESPOS_PROFILE full)\nset(ESPOS_LVGL_BOARD custom)\n', encoding='utf-8')
            (root / 'driver.cmake').write_text(DRIVER, encoding='utf-8')
            result = subprocess.run([str(cmake), '-P', str(root / 'driver.cmake')],
                                    capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            selection = json.loads((root / 'selected.json').read_text(encoding='utf-8'))
            sources = [Path(source).name for source in selection['sources']]
            expected = lvgl and wifi
            self.assertEqual(sources.count('WifiSetupEsp.cpp'), int(expected), selection)
            self.assertEqual(selection['definitions'].count('ESPOS_WIFI_SETUP_UI=1'),
                             int(expected), selection)
            self.assertIn('StartupEsp.cpp', sources, 'Fixture must exercise the real component registration')
            self.assertIn('ESPOS_KEYBOARD_LEGACY_VIEW_ADAPTER=1', selection['definitions'])

    def test_neither_feature(self):
        self.assert_selection(lvgl=False, wifi=False)

    def test_wifi_without_lvgl(self):
        self.assert_selection(lvgl=False, wifi=True)

    def test_lvgl_without_wifi(self):
        self.assert_selection(lvgl=True, wifi=False)

    def test_lvgl_and_wifi(self):
        self.assert_selection(lvgl=True, wifi=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)
