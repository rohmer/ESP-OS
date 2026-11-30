"""Run the real CMake updater/build/stager graph with a tiny private editor."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


BUNDLE = Path(__file__).resolve().parents[1]


@unittest.skipUnless(os.name == 'nt', 'The ESP-OS runtime adapter targets Windows x64')
class AutomaticBundlePipelineTests(unittest.TestCase):
    def setUp(self):
        self.cmake = os.environ.get('CMAKE_COMMAND') or shutil.which('cmake')
        self.ninja = os.environ.get('ESPOS_TEST_NINJA') or shutil.which('ninja')
        if not self.cmake or not self.ninja:
            self.skipTest('CMake and Ninja are required for the actual build graph test')
        self.temporary = tempfile.TemporaryDirectory(prefix='espos pipeline space-')
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)
        self.firmware = self.directory / 'firmware'
        self.bundle = self.firmware / 'tools/LVGL_UI_Creator/ESPOSBundle'
        self.bundle.mkdir(parents=True)
        for name in ('CMakeLists.txt', 'Stage.py', 'upstream.json'):
            shutil.copyfile(BUNDLE / name, self.bundle / name)
        (self.bundle / 'licenses').mkdir()
        (self.bundle / 'licenses/test-LICENSE').write_text('Fixture license\n')
        self.upstream = self.firmware / 'third_party/LVGL_UI_Creator'
        self.template = self.directory / 'upstream template'
        self.template.mkdir()
        self.build = self.directory / 'build'
        self.runtime = self.bundle / 'runtime/windows-x64'
        self.crt = self.directory / 'CRT'
        self.crt.mkdir()
        (self.crt / 'fixture-crt.dll').write_bytes(b'fixture matching CRT\n')
        self.create_upstream_template()
        self.create_source_stub()
        self.configure()

    def execute(self, *arguments, expected=0):
        result = subprocess.run([str(self.cmake), *map(str, arguments)],
                                capture_output=True, text=True, timeout=90)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        return result

    def create_source_stub(self):
        # The source appears only during the updater target. ExternalProject
        # must not create an empty unowned checkout during CMake configure.
        text = '''import argparse, json, shutil
from pathlib import Path
p = argparse.ArgumentParser()
p.add_argument('--firmware-root', type=Path, required=True)
p.add_argument('--offline', action='store_true')
p.add_argument('--update', action='store_true')
a = p.parse_args()
destination = a.firmware_root / 'third_party/LVGL_UI_Creator'
if destination.exists() and not (destination / '.fixture-source').is_file():
    raise SystemExit('An unowned checkout directory was created before the updater')
if not destination.exists():
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(TEMPLATE, destination)
with (a.firmware_root / 'source-updates.log').open('a') as log:
    log.write(('offline' if a.offline else 'update') + '\\n')
print(json.dumps({'root': str(destination), 'repository': 'fixture', 'branch': 'Master', 'revision': 'fixture'}))
'''
        text = 'TEMPLATE = ' + repr(str(self.template)) + '\n' + text
        (self.bundle / 'Source.py').write_text(text, encoding='utf-8')

    def create_upstream_template(self):
        (self.template / '.fixture-source').write_text('Private test source\n')
        (self.template / 'version.txt').write_text('one')
        (self.template / 'LICENSE').write_text('Editor fixture license\n')
        (self.template / 'Packaging').mkdir()
        (self.template / 'Packaging/THIRD_PARTY_NOTICES.md').write_text('Fixture notices\n')
        dependency = self.template / 'Integrations/AdvancedKeyboard'
        dependency.mkdir(parents=True)
        (dependency / 'dependency.py').write_text('print("Private fixture dependency ready")\n')
        cmake = r'''cmake_minimum_required(VERSION 3.24)
project(PrivateEditor LANGUAGES NONE)
set(outputs)
foreach(name IN ITEMS UICreator.exe UICreatorCodeGen.exe LVGLCompiler.exe UICreatorConverter.exe UICreatorModelGen.exe UICreatorViewer.exe SDL3.dll LVGLProtobufDisplay.dll)
    list(APPEND outputs "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${name}")
endforeach()
add_custom_command(OUTPUT ${outputs}
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DBIN=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/fake-build.cmake"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" "${CMAKE_CURRENT_SOURCE_DIR}/fake-build.cmake"
    VERBATIM)
foreach(name IN ITEMS UICreator UICreatorCodeGen LVGLCompiler UICreatorConverter UICreatorModelGen UICreatorViewer)
    add_custom_target(${name} DEPENDS ${outputs})
endforeach()
'''
        (self.template / 'CMakeLists.txt').write_text(cmake, encoding='utf-8')
        build_script = r'''if(EXISTS "${SOURCE}/fail.txt")
    message(FATAL_ERROR "Intentional private editor build failure")
endif()
file(READ "${SOURCE}/version.txt" version)
file(MAKE_DIRECTORY "${BIN}")
foreach(name IN ITEMS UICreator.exe UICreatorCodeGen.exe LVGLCompiler.exe UICreatorConverter.exe UICreatorModelGen.exe UICreatorViewer.exe SDL3.dll LVGLProtobufDisplay.dll)
    file(WRITE "${BIN}/${name}" "${name}:${version}\n")
endforeach()
foreach(name IN ITEMS project-creator language-models fonts integrations)
    file(MAKE_DIRECTORY "${BIN}/${name}")
    file(WRITE "${BIN}/${name}/fixture.txt" "${name}:${version}\n")
endforeach()
'''
        (self.template / 'fake-build.cmake').write_text(build_script, encoding='utf-8')

    def configure(self):
        self.execute('-S', self.bundle, '-B', self.build, '-G', 'Ninja',
                     '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF', '-DESPOS_UI_EXPORT_ADAPTER=OFF',
                     '-DCMAKE_MAKE_PROGRAM=' + str(self.ninja),
                     '-DPython3_EXECUTABLE=' + sys.executable,
                     '-DESPOS_UI_RUNTIME_DIRECTORY=' + str(self.runtime),
                     '-DESPOS_UI_CRT_DIRECTORY=' + str(self.crt))
        self.assertFalse(self.upstream.exists(), 'Configure claimed the Git source directory before the updater')

    def build_editor(self, expected=0):
        return self.execute('--build', self.build, '--target', 'UICreator', '--parallel', '2', expected=expected)

    def runtime_files(self):
        return {path.relative_to(self.runtime).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in self.runtime.rglob('*') if path.is_file()}

    def test_initial_build_and_source_change_automatically_update_runtime(self):
        self.build_editor()
        executable = self.runtime / 'UICreator.exe'
        self.assertEqual(executable.read_text(), 'UICreator.exe:one\n')
        (self.upstream / 'version.txt').write_text('two')
        self.build_editor()
        self.assertEqual(executable.read_text(), 'UICreator.exe:two\n')
        self.assertEqual((self.runtime / 'SDL3.dll').read_text(), 'SDL3.dll:two\n')
        self.assertEqual((self.runtime / 'fonts/fixture.txt').read_text(), 'fonts:two\n')
        manifest = json.loads((self.runtime / 'runtime-manifest.json').read_text())
        self.assertIn('fixture-crt.dll', {item['path'] for item in manifest['files']})

    def test_noop_build_repairs_manually_stale_bundle_without_relinking(self):
        self.build_editor()
        native = self.build / 'bin/UICreator.exe'
        unchanged_mtime = native.stat().st_mtime_ns
        (self.runtime / 'UICreator.exe').write_bytes(b'stale bundled editor\n')
        self.build_editor()
        self.assertEqual(native.stat().st_mtime_ns, unchanged_mtime)
        self.assertEqual((self.runtime / 'UICreator.exe').read_bytes(), native.read_bytes())
        self.assertGreaterEqual(len((self.firmware / 'source-updates.log').read_text().splitlines()), 2)

    def test_failed_native_build_preserves_previous_complete_runtime(self):
        self.build_editor()
        before = self.runtime_files()
        (self.upstream / 'fail.txt').write_text('injected failure\n')
        (self.upstream / 'version.txt').write_text('must not publish')
        failed = self.build_editor(expected=1)
        self.assertIn('Intentional private editor build failure', failed.stdout + failed.stderr)
        self.assertEqual(self.runtime_files(), before)


if __name__ == '__main__':
    unittest.main()
