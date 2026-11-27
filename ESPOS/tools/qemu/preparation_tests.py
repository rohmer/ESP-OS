import importlib.util
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import prepare as preparation
from prepare import prepare


@unittest.skipUnless(importlib.util.find_spec('yaml'), 'PyYAML is needed for overlay preparation')
class PreparationTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory(prefix='espos-qemu-prepare-')
        self.root = Path(self.folder.name).resolve()
        self.project, self.source = self.root/'project', self.root/'source'
        for root in [self.project, self.source]:
            (root/'Keyboard').mkdir(parents=True)
        (self.project/'main').mkdir()
        (self.project/'project.json').write_text(json.dumps({'generator':'ESPOS Project Creator','target':'esp32s3'}))
        (self.project/'espos.yaml').write_text('espos:\n  name: test\n  profile: minimal\nwifi:\n  enabled: true\nlvgl:\n  enabled: false\ni2c: []\ndrivers: []\n')
        (self.project/'main/CMakeLists.txt').write_text('idf_component_register(SRCS "main.cpp")\n# user customization\n')
        (self.project/'Keyboard/CMakeLists.txt').write_text('idf_build_get_property(espos_target IDF_TARGET)\nidf_component_register(SRCS ${display_sources} PRIV_REQUIRES ${display_requires})\n')
        (self.project/'platformio.ini').write_text('[platformio]\nsrc_dir=main\n[env:espos]\nplatform=fixture\nboard=esp32-s3-devkitc-1\n')
        (self.project/'sdkconfig').write_text('keep hardware configuration\n')
        for name in ['QemuDisplayEsp.cpp','QemuStartupEsp.cpp']:
            (self.source/'Keyboard'/name).write_text('// QEMU adapter\n')

    def tearDown(self):
        self.folder.cleanup()

    def test_isolation_legacy_upgrade_and_idempotency(self):
        import yaml
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml','platformio.ini','sdkconfig']}
        prepare(self.project,self.source,'native')
        state = self.project/'.creator/qemu'
        config = yaml.safe_load((state/'config.yaml').read_text())
        self.assertEqual(config['espos']['profile'],'full')
        self.assertTrue(config['lvgl']['enabled'])
        self.assertFalse(config['wifi']['enabled'])
        self.assertIn('# user customization',(self.project/'main/CMakeLists.txt').read_text())
        self.assertEqual(len(list((state/'upgrades').iterdir())),2)
        self.assertIn('0x200c0000',(state/'sdkconfig.defaults').read_text())
        before = {path:path.stat().st_mtime_ns for path in state.rglob('*') if path.is_file()}
        prepare(self.project,self.source,'native')
        self.assertEqual(before,{path:path.stat().st_mtime_ns for path in before})
        prepare(self.project,self.source,'platformio')
        text = (state/'platformio.ini').read_text()
        self.assertIn('[env:espos-qemu]',text)
        self.assertIn('sdkconfig-platformio',text)
        self.assertIn('pio-build',text)
        for name,data in original.items(): self.assertEqual((self.project/name).read_bytes(),data)

    def test_invalid_target_changes_nothing(self):
        (self.project/'project.json').write_text(json.dumps({'generator':'ESPOS Project Creator','target':'esp32p4'}))
        with self.assertRaises(ValueError): prepare(self.project,self.source,'native')
        self.assertFalse((self.project/'.creator').exists())

    def test_platformio_component_upgrade_preserves_custom_code_and_is_idempotent(self):
        root = self.project/'CMakeLists.txt'
        original = ('# custom before the generated component selection\n'
                    'set(MY_LOCAL_OPTION "keep this value")\n'
                    'if(ESPOS_PROFILE STREQUAL "minimal")\n'
                    '    foreach(component IN LISTS COMPONENTS)\n'
                    '        if(NOT component STREQUAL "main" AND NOT component IN_LIST espos_core_library_components)\n'
                    '            message(FATAL_ERROR "Unsupported minimal component")\n'
                    '        endif()\n'
                    '    endforeach()\n'
                    'endif()\n' + preparation.LEGACY_COMPONENT_ROOTS +
                    '\nproject(my_custom_application)\n# custom after the generated selection\n')
        root.write_text(original, encoding='utf-8', newline='\n')
        custom_main = self.project/'main/my_application.cpp'
        custom_main.write_bytes(b'// Application source must survive compatibility updates.\n')
        hardware = {name:(self.project/name).read_bytes() for name in ['espos.yaml','platformio.ini','sdkconfig']}
        prepare(self.project, self.source, 'native')
        self.assertEqual(root.read_text(encoding='utf-8'), original)
        prepare(self.project, self.source, 'platformio')
        updated = root.read_text(encoding='utf-8')
        self.assertIn('# ESPOS_PLATFORMIO_COMPONENT_ROOTS v1', updated)
        self.assertIn('set(MY_LOCAL_OPTION "keep this value")', updated)
        self.assertIn('project(my_custom_application)', updated)
        self.assertIn('# custom before', updated)
        self.assertIn('# custom after', updated)
        self.assertIn('AND NOT (ESPOS_PLATFORMIO AND component STREQUAL "__pio_env")', updated)
        backups = list((self.project/'.creator/qemu/upgrades').glob('*-CMakeLists.txt'))
        originals = [path for path in backups if path.read_text(encoding='utf-8') == original]
        self.assertEqual(len(originals), 1)
        before = root.stat().st_mtime_ns
        prepare(self.project, self.source, 'platformio')
        self.assertEqual(root.stat().st_mtime_ns, before)
        self.assertEqual(root.read_text(encoding='utf-8'), updated)
        self.assertEqual(custom_main.read_bytes(), b'// Application source must survive compatibility updates.\n')
        for name,data in hardware.items(): self.assertEqual((self.project/name).read_bytes(), data)

    def test_platformio_component_upgrade_leaves_unknown_selection_code_alone(self):
        for original in [
                '# custom selection\nset(COMPONENTS main custom_component)\n',
                preparation.LEGACY_COMPONENT_ROOTS + '\n' + preparation.LEGACY_COMPONENT_ROOTS]:
            with self.subTest(original=original):
                self.assertEqual(preparation.platformio_component_roots(original), original)

    def test_live_trace_is_qemu_only_and_invalidates_old_sdk_configuration(self):
        import yaml
        component = self.project/'components/espos_trace'
        component.mkdir(parents=True)
        (component/'CMakeLists.txt').write_text('# recorder\n')
        parser = self.project/'tools/python/espos_config.py'
        parser.parent.mkdir(parents=True)
        parser.write_text('# ESPOS_TRACE_CONFIGURATION v1\n')
        document = yaml.safe_load((self.project/'espos.yaml').read_text())
        document['trace'] = {'enabled': True, 'stream': False, 'buffer_events': 512}
        (self.project/'espos.yaml').write_text(yaml.safe_dump(document))
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml','sdkconfig','platformio.ini']}
        prepare(self.project,self.source,'native')
        state = self.project/'.creator/qemu'
        for name in ['sdkconfig-native','sdkconfig-platformio']:
            (state/name).write_text('old QEMU settings\n')
        prepare(self.project,self.source,'native', live_trace=True)
        trace = yaml.safe_load((state/'config.yaml').read_text())['trace']
        self.assertEqual(trace, {'enabled': True, 'stream': True, 'buffer_events': 512})
        self.assertIn('QEMU trace settings:', (state/'sdkconfig.defaults').read_text())
        for name in ['sdkconfig-native','sdkconfig-platformio']:
            self.assertFalse((state/name).exists())
            self.assertEqual(len(list((state/'upgrades').glob(name+'-*'))),1)
        for name,data in original.items(): self.assertEqual((self.project/name).read_bytes(),data)
        (state/'sdkconfig-native').write_text('live QEMU settings\n')
        prepare(self.project,self.source,'native', live_trace=True)
        self.assertTrue((state/'sdkconfig-native').is_file())
        prepare(self.project,self.source,'native')
        self.assertFalse((state/'sdkconfig-native').exists())

    def test_live_trace_rejects_old_project_without_changing_files(self):
        before={p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()}
        with self.assertRaisesRegex(ValueError,'Regenerate this project'):
            prepare(self.project,self.source,'native', live_trace=True)
        self.assertEqual(before,{p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()})

    def test_pristine_optional_trie_runtime_is_upgraded_once_with_backup(self):
        old = b'// old shipped trie runtime\n'
        updated = b'// ESPOS_OPTIONAL_NGRAM_PARTITION v1\n// recognizes erased flash\n'
        for root in (self.project, self.source):
            (root/'components/ngram_trie').mkdir(parents=True)
        runtime = self.project/'components/ngram_trie/esp_runtime.cpp'
        runtime.write_bytes(old)
        (self.source/'components/ngram_trie/esp_runtime.cpp').write_bytes(updated)
        with mock.patch.object(preparation, 'PRISTINE_TRIE_RUNTIME_SHA256', {hashlib.sha256(old).hexdigest()}):
            prepare(self.project,self.source,'native')
        self.assertEqual(runtime.read_bytes(), updated)
        backups = list((self.project/'.creator/qemu/upgrades').glob('ngram-runtime-*.cpp'))
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_bytes(), old)
        before = {path:path.stat().st_mtime_ns for path in [runtime, *backups]}
        prepare(self.project,self.source,'native')
        self.assertEqual(before,{path:path.stat().st_mtime_ns for path in before})

    def test_customized_trie_runtime_is_preserved(self):
        for root in (self.project, self.source):
            (root/'components/ngram_trie').mkdir(parents=True)
        runtime = self.project/'components/ngram_trie/esp_runtime.cpp'
        customized = b'// user-customized trie runtime\n'
        runtime.write_bytes(customized)
        (self.source/'components/ngram_trie/esp_runtime.cpp').write_bytes(b'// ESPOS_OPTIONAL_NGRAM_PARTITION v1\n')
        prepare(self.project,self.source,'native')
        self.assertEqual(runtime.read_bytes(), customized)
        self.assertFalse(list((self.project/'.creator/qemu/upgrades').glob('ngram-runtime-*.cpp')))

    def test_ui_before_first_qemu_keeps_ui_startup_and_required_features(self):
        keyboard = self.project/'Keyboard/CMakeLists.txt'
        keyboard.write_text('idf_build_get_property(espos_target IDF_TARGET)\n'
                            '# ESPOS_GENERATED_UI_STARTUP v1\n'
                            'if(ESPOS_QEMU_DISPLAY)\n# generated UI definitions\nendif()\n'
                            'idf_component_register(SRCS ${display_sources} PRIV_REQUIRES ${display_requires})\n')
        component = self.project/'components/GeneratedUI'
        component.mkdir(parents=True)
        (component/'espos-ui.json').write_text('{}\n')
        requirements = component/'espos_ui_sdkconfig.defaults'
        requirements.write_text('CONFIG_LV_USE_QRCODE=y\n')
        prepare(self.project,self.source,'native')
        content = keyboard.read_text()
        self.assertLess(content.index('set(display_sources "QemuStartupEsp.cpp"'), content.index('# ESPOS_GENERATED_UI_STARTUP v1'))
        state = self.project/'.creator/qemu'
        self.assertIn('CONFIG_LV_USE_QRCODE=y',(state/'sdkconfig.defaults').read_text())
        (state/'sdkconfig-native').write_text('saved old settings\n')
        requirements.write_text('CONFIG_LV_USE_QRCODE=y\nCONFIG_LV_USE_BARCODE=y\n')
        prepare(self.project,self.source,'native')
        self.assertFalse((state/'sdkconfig-native').exists())

    def legacy_ui_startup_fixture(self, with_ui):
        template = (Path(__file__).resolve().parents[2]/'Keyboard/CMakeLists.txt').read_text(encoding='utf-8')
        hook = template[template.index('# ESPOS_GENERATED_UI_STARTUP v1'):template.index('idf_component_register(')]
        keyboard = self.project/'Keyboard/CMakeLists.txt'
        keyboard.write_text('idf_build_get_property(espos_target IDF_TARGET)\n' + hook +
                            preparation.QEMU_DISPLAY_STARTUP + '# keep custom application settings\n' +
                            'idf_component_register(SRCS ${display_sources} PRIV_REQUIRES ${display_requires})\n',
                            encoding='utf-8', newline='\n')
        if with_ui:
            component = self.project/'components/GeneratedUI'
            (component/'_espos').mkdir(parents=True)
            for name in ['espos-ui.json', 'espos_ui_sdkconfig.defaults', 'ui.h', 'ui.c', '_espos/GeneratedUIStartup.cpp']:
                (component/name).write_text('{}\n' if name == 'espos-ui.json' else '// fixture\n', encoding='utf-8')
        return keyboard

    def evaluated_startup_sources(self):
        cmake = shutil.which('cmake')
        if not cmake:
            self.skipTest('CMake is needed to evaluate the firmware startup selection')
        script = self.root/'startup.cmake'
        result = self.root/'startup-sources.txt'
        script.write_text('''cmake_minimum_required(VERSION 3.24)
set(ESPOS_QEMU_DISPLAY ON)
set(ESPOS_USE_LVGL ON)
function(idf_build_get_property output property)
    if(property STREQUAL "IDF_TARGET")
        set(${output} esp32s3 PARENT_SCOPE)
    elseif(property STREQUAL "PROJECT_DIR")
        set(${output} "@PROJECT@" PARENT_SCOPE)
    endif()
endfunction()
function(idf_component_register)
    cmake_parse_arguments(component "" "" "SRCS;PRIV_REQUIRES" ${ARGN})
    file(WRITE "@RESULT@" "${component_SRCS}")
endfunction()
include("@KEYBOARD@")
'''.replace('@PROJECT@', self.project.as_posix())
   .replace('@RESULT@', result.as_posix())
   .replace('@KEYBOARD@', (self.project/'Keyboard/CMakeLists.txt').as_posix()), encoding='utf-8')
        result.unlink(missing_ok=True)
        completed = subprocess.run([cmake, '-P', str(script)], capture_output=True, text=True, encoding='utf-8')
        return completed, result.read_text(encoding='utf-8') if result.is_file() else ''

    def test_existing_qemu_adapter_cannot_replace_a_defined_ui(self):
        keyboard = self.legacy_ui_startup_fixture(True)
        original = keyboard.read_bytes()
        prepare(self.project,self.source,'native')
        content = keyboard.read_text(encoding='utf-8')
        self.assertLess(content.index(preparation.QEMU_DISPLAY_STARTUP), content.index('# ESPOS_GENERATED_UI_STARTUP v1'))
        self.assertIn('# keep custom application settings', content)
        completed, sources = self.evaluated_startup_sources()
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn('GeneratedUIStartup.cpp', sources)
        self.assertIn('QemuDisplayEsp.cpp', sources)
        self.assertNotIn('QemuStartupEsp.cpp', sources)
        self.assertNotIn(';StartupEsp.cpp', sources)
        backups = list((self.project/'.creator/qemu/upgrades').glob('Keyboard-*-CMakeLists.txt'))
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_bytes(), original)
        before = keyboard.stat().st_mtime_ns
        prepare(self.project,self.source,'platformio')
        self.assertEqual(keyboard.stat().st_mtime_ns, before)

    def test_default_typing_view_is_only_used_without_a_defined_ui(self):
        self.legacy_ui_startup_fixture(False)
        prepare(self.project,self.source,'native')
        completed, sources = self.evaluated_startup_sources()
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn('QemuStartupEsp.cpp', sources)
        self.assertNotIn('GeneratedUIStartup.cpp', sources)

    def test_incomplete_defined_ui_does_not_fall_back_to_the_typing_view(self):
        self.legacy_ui_startup_fixture(True)
        (self.project/'components/GeneratedUI/ui.h').unlink()
        prepare(self.project,self.source,'native')
        completed, sources = self.evaluated_startup_sources()
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn('The sent UI is incomplete: ui.h', completed.stderr)
        self.assertEqual(sources, '')

    def test_ui_with_a_missing_startup_hook_cannot_start_the_default_keyboard(self):
        component = self.project/'components/GeneratedUI'
        component.mkdir(parents=True)
        (component/'espos-ui.json').write_text('{}\n', encoding='utf-8')
        original = {path.relative_to(self.project):path.read_bytes() for path in self.project.rglob('*') if path.is_file()}
        with self.assertRaisesRegex(ValueError, 'A UI is defined.*default keyboard was not started'):
            prepare(self.project,self.source,'native')
        self.assertEqual(original, {path.relative_to(self.project):path.read_bytes() for path in self.project.rglob('*') if path.is_file()})

    def test_protobuf_ui_uses_only_qemu_psram_and_resets_only_qemu_sdkconfigs(self):
        self.legacy_ui_startup_fixture(True)
        marker = self.project/'components/GeneratedUI/espos-ui.json'
        marker.write_text('{"integration":"c"}\n', encoding='utf-8')
        (self.project/'sdkconfig.espos').write_text('# CONFIG_SPIRAM is not set\n', encoding='utf-8')
        hardware = {name:(self.project/name).read_bytes() for name in ['espos.yaml', 'platformio.ini', 'sdkconfig', 'sdkconfig.espos']}
        prepare(self.project,self.source,'native')
        state = self.project/'.creator/qemu'
        self.assertNotIn('CONFIG_SPIRAM=y', (state/'sdkconfig.defaults').read_text(encoding='utf-8'))
        saved_sdkconfigs = {}
        for name in ['sdkconfig-native', 'sdkconfig-platformio']:
            saved_sdkconfigs[name] = ('saved QEMU settings for ' + name + '\n').encode('utf-8')
            (state/name).write_bytes(saved_sdkconfigs[name])
        marker.write_text('{"integration":"protobuf"}\n', encoding='utf-8')
        prepare(self.project,self.source,'platformio')
        defaults = (state/'sdkconfig.defaults').read_text(encoding='utf-8')
        for setting in ['CONFIG_SPIRAM=y', 'CONFIG_SPIRAM_MODE_QUAD=y', 'CONFIG_SPIRAM_TYPE_AUTO=y',
                        'CONFIG_SPIRAM_SPEED_40M=y', 'CONFIG_SPIRAM_BOOT_INIT=y', 'CONFIG_SPIRAM_USE_MALLOC=y']:
            self.assertIn(setting, defaults)
        for name,data in saved_sdkconfigs.items():
            self.assertFalse((state/name).exists())
            backups = list((state/'upgrades').glob(name+'-*'))
            self.assertEqual(len(backups), 1)
            self.assertEqual(backups[0].read_bytes(), data)
        for name,data in hardware.items():
            self.assertEqual((self.project/name).read_bytes(), data)
        before = (state/'sdkconfig.defaults').stat().st_mtime_ns
        prepare(self.project,self.source,'platformio')
        self.assertEqual((state/'sdkconfig.defaults').stat().st_mtime_ns, before)


@unittest.skipUnless(importlib.util.find_spec('yaml'), 'PyYAML is needed to execute the firmware configuration')
class ComponentRootSelectionTests(unittest.TestCase):
    """Run the canonical pre-project policy; the SDK boundary needs no compiler.

    PlatformIO's real builder requires __pio_env in the CMake codemodel. These
    checks exercise the selection and validation branches that previously
    excluded it, while the real PlatformIO build verifies SDK discovery.
    """
    def setUp(self):
        self.cmake = shutil.which('cmake')
        if not self.cmake:
            self.skipTest('CMake is needed to execute component selection')
        self.folder = tempfile.TemporaryDirectory(prefix='espos-component-roots-')
        self.root = Path(self.folder.name).resolve()
        self.project = self.root/'project'
        self.project.mkdir()
        firmware = Path(__file__).resolve().parents[2]
        shutil.copy2(firmware/'CMakeLists.txt', self.project/'CMakeLists.txt')
        parser = self.project/'tools/python/espos_config.py'
        parser.parent.mkdir(parents=True)
        shutil.copy2(firmware/'tools/python/espos_config.py', parser)
        # Dependency resolution has its own integration tests. This fixture
        # executes component policy without initializing an external checkout.
        dependency = self.project/'tools/advanced_keyboard_dependency.cmake'
        dependency.write_text('function(espos_require_advanced_keyboard)\nendfunction()\n', encoding='utf-8')
        for relative in ['third_party/freertos/CMakeLists.txt',
                         'third_party/freertos_libraries/components/core_json/CMakeLists.txt',
                         'components/espos_trace/CMakeLists.txt',
                         'components/cron_scheduler/CMakeLists.txt',
                         'components/task_scheduler/CMakeLists.txt',
                         'components/grasp/CMakeLists.txt']:
            path = self.project/relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('# component fixture\n', encoding='utf-8')
        for component in ['esp_wifi','wpa_supplicant','lwip','esp_netif','esp_netif_stack',
                          'esp_event','esp_http_server','nvs_flash','esp_phy','esp_coex']:
            path = self.project/'third_party/wifi/components'/component/'CMakeLists.txt'
            path.parent.mkdir(parents=True)
            path.write_text('# component fixture\n', encoding='utf-8')
        self.sdk = self.root/'sdk'
        sdk_project = self.sdk/'tools/cmake/project.cmake'
        sdk_project.parent.mkdir(parents=True)
        # Stop at the actual SDK project() boundary after root selection has
        # executed. Compiler setup, dependency expansion and linking are covered
        # by the separate full PlatformIO integration build.
        sdk_project.write_text('''set(IDF_VERSION_MAJOR 6)
set(IDF_VERSION_MINOR 1)
function(idf_build_set_property)
endfunction()
function(set_property)
endfunction()
macro(project)
    file(WRITE "${ROOTS_RESULT}" "${COMPONENTS}")
    return()
endmacro()
''', encoding='utf-8')

    def tearDown(self):
        if hasattr(self, 'folder'): self.folder.cleanup()

    def evaluate(self, profile, platformio, wifi=False, trace=False, library=False, components=()):
        import yaml
        document = {'espos':{'name':'component-policy-test','profile':profile},
                    'wifi':{'enabled':wifi}, 'lvgl':{'enabled':False},
                    'trace':{'enabled':trace}, 'libraries':{'core_json':library},
                    'i2c':[], 'drivers':[]}
        (self.project/'espos.yaml').write_text(yaml.safe_dump(document), encoding='utf-8')
        result = self.root/'roots.txt'
        result.unlink(missing_ok=True)
        script = self.root/'selection.cmake'
        script.write_text('''cmake_minimum_required(VERSION 3.24)
set(PYTHON [==[@PYTHON@]==])
set(CMAKE_BINARY_DIR [==[@BUILD@]==])
set(ROOTS_RESULT [==[@RESULT@]==])
set(ESPOS_PLATFORMIO @PLATFORMIO@)
set(COMPONENTS [==[@COMPONENTS@]==])
include([==[@PROJECT@/CMakeLists.txt]==])
'''.replace('@PYTHON@', Path(sys.executable).as_posix())
   .replace('@BUILD@', (self.root/'build').as_posix())
   .replace('@RESULT@', result.as_posix())
   .replace('@PLATFORMIO@', 'ON' if platformio else 'OFF')
   .replace('@COMPONENTS@', ';'.join(components))
   .replace('@PROJECT@', self.project.as_posix()), encoding='utf-8')
        environment = os.environ.copy()
        environment['IDF_PATH'] = self.sdk.as_posix()
        completed = subprocess.run([self.cmake, '-P', str(script)], cwd=self.project,
            env=environment, capture_output=True, text=True, encoding='utf-8')
        roots = result.read_text(encoding='utf-8').split(';') if result.is_file() else []
        return completed, [root for root in roots if root]

    def test_platformio_keeps_its_language_environment_in_selected_roots(self):
        cases = [
            ('minimal-default', 'minimal', False, False, False, (), {'main','cron_scheduler','grasp','__pio_env'}),
            ('minimal-trace', 'minimal', False, True, False, (), {'main','cron_scheduler','grasp','espos_trace','__pio_env'}),
            ('minimal-library', 'minimal', False, False, True, (), {'main','cron_scheduler','grasp','core_json','__pio_env'}),
            ('minimal-existing-helper', 'minimal', False, True, False, ('__pio_env',), {'main','cron_scheduler','grasp','espos_trace','__pio_env'}),
            ('full-no-wifi-trace', 'full', False, True, False, (), {'main','cron_scheduler','task_scheduler','grasp','espos_trace','__pio_env'}),
            ('full-wifi-default', 'full', True, False, False, (), {'main','cron_scheduler','task_scheduler','grasp','__pio_env'}),
            ('full-wifi-explicit-library', 'full', True, False, True, ('core_json',), {'main','cron_scheduler','task_scheduler','grasp','core_json','__pio_env'}),
        ]
        for name,profile,wifi,trace,library,components,expected in cases:
            with self.subTest(name=name):
                completed, roots = self.evaluate(profile, True, wifi, trace, library, components)
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertEqual(set(roots), expected)
                self.assertEqual(len(roots), len(set(roots)))

    def test_native_roots_do_not_depend_on_platformio(self):
        cases = [
            ('minimal-default', 'minimal', False, False, False, (), {'main','cron_scheduler','grasp'}),
            ('minimal-trace', 'minimal', False, True, False, (), {'main','cron_scheduler','grasp','espos_trace'}),
            ('minimal-library', 'minimal', False, False, True, (), {'main','cron_scheduler','grasp','core_json'}),
            ('full-no-wifi-trace', 'full', False, True, False, (), {'main','cron_scheduler','task_scheduler','grasp','espos_trace'}),
            ('full-wifi-default', 'full', True, False, False, (), {'main','cron_scheduler','task_scheduler','grasp'}),
            ('full-wifi-explicit-library', 'full', True, False, True, ('core_json',), {'main','cron_scheduler','task_scheduler','grasp','core_json'}),
        ]
        for name,profile,wifi,trace,library,components,expected in cases:
            with self.subTest(name=name):
                completed, roots = self.evaluate(profile, False, wifi, trace, library, components)
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertEqual(set(roots), expected)
                self.assertNotIn('__pio_env', roots)

    def test_minimal_validation_rejects_platformio_helper_in_native_builds(self):
        completed, roots = self.evaluate('minimal', False, components=('__pio_env',))
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn('minimal profile supports only main', completed.stderr)
        self.assertEqual(roots, [])


if __name__ == '__main__': unittest.main()
