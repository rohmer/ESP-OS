import importlib.util
import contextlib
import hashlib
import io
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
        (self.project/'sdkconfig').write_text('keep hardware configuration\n')
        for name in ['QemuDisplayEsp.cpp','QemuStartupEsp.cpp']:
            (self.source/'Keyboard'/name).write_text('// QEMU adapter\n')

    def tearDown(self):
        self.folder.cleanup()

    def assert_uart_only_console(self, defaults):
        # Check the UART policy independently of unrelated LVGL feature
        # defaults. Conflicting authored console requirements are rejected.
        values = dict(line.split('=', 1) for line in defaults.splitlines()
                      if line.startswith('CONFIG_') and '=' in line)
        self.assertEqual({name: values.get('CONFIG_' + name) for name in [
            'ESP_CONSOLE_USB_CDC', 'ESP_CONSOLE_USB_SERIAL_JTAG',
            'ESP_CONSOLE_UART_CUSTOM', 'ESP_CONSOLE_NONE',
            'ESP_CONSOLE_UART_DEFAULT', 'ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG',
            'ESP_CONSOLE_SECONDARY_NONE', 'USJ_NO_AUTO_LS_ON_CONNECTION',
            'USJ_ENABLE_USB_SERIAL_JTAG']}, {
            'ESP_CONSOLE_USB_CDC': 'n', 'ESP_CONSOLE_USB_SERIAL_JTAG': 'n',
            'ESP_CONSOLE_UART_CUSTOM': 'n', 'ESP_CONSOLE_NONE': 'n',
            'ESP_CONSOLE_UART_DEFAULT': 'y', 'ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG': 'n',
            'ESP_CONSOLE_SECONDARY_NONE': 'y', 'USJ_NO_AUTO_LS_ON_CONNECTION': 'n',
            'USJ_ENABLE_USB_SERIAL_JTAG': 'n'})

    def test_isolation_legacy_upgrade_and_idempotency(self):
        import yaml
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml','sdkconfig']}
        prepare(self.project,self.source)
        state = self.project/'.creator/qemu'
        config = yaml.safe_load((state/'config.yaml').read_text())
        self.assertEqual(config['espos']['profile'],'full')
        self.assertTrue(config['lvgl']['enabled'])
        self.assertFalse(config['wifi']['enabled'])
        self.assertIn('# user customization',(self.project/'main/CMakeLists.txt').read_text())
        self.assertEqual(len(list((state/'upgrades').iterdir())),2)
        self.assertIn('0x200c0000',(state/'sdkconfig.defaults').read_text())
        self.assert_uart_only_console((state/'sdkconfig.defaults').read_text())
        before = {path:path.stat().st_mtime_ns for path in state.rglob('*') if path.is_file()}
        prepare(self.project,self.source)
        self.assertEqual(before,{path:path.stat().st_mtime_ns for path in before})
        for name,data in original.items(): self.assertEqual((self.project/name).read_bytes(),data)

    def test_invalid_target_changes_nothing(self):
        (self.project/'project.json').write_text(json.dumps({'generator':'ESPOS Project Creator','target':'esp32p4'}))
        with self.assertRaises(ValueError): prepare(self.project,self.source)
        self.assertFalse((self.project/'.creator').exists())

    def test_source_project_needs_no_generated_metadata(self):
        import yaml
        (self.project/'project.json').unlink()
        (self.project/'CMakeLists.txt').write_text('include($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(espos)\n')
        parser = self.project/'tools/python/espos_config.py'
        parser.parent.mkdir(parents=True)
        parser.write_text('# ESPOS_LVGL_CONFIGURATION v1\n')
        for name in ['QemuDisplayEsp.cpp', 'QemuStartupEsp.cpp']:
            shutil.copyfile(self.source/'Keyboard'/name, self.project/'Keyboard'/name)
        original = {name: (self.project/name).read_bytes() for name in ['espos.yaml', 'sdkconfig']}
        prepare(self.project, self.project)
        overlay = yaml.safe_load((self.project/'.creator/qemu/config.yaml').read_text())
        self.assertEqual(overlay['espos']['profile'], 'full')
        self.assertEqual(overlay['lvgl']['width'], 800)
        self.assertFalse(overlay['wifi']['enabled'])
        self.assertFalse((self.project/'project.json').exists())
        for name, content in original.items():
            self.assertEqual((self.project/name).read_bytes(), content)

    def test_missing_metadata_in_an_unrelated_project_is_rejected(self):
        (self.project/'project.json').unlink()
        with self.assertRaisesRegex(ValueError, 'source project itself'):
            prepare(self.project, self.source)
        self.assertFalse((self.project/'.creator').exists())

    def test_physical_display_profile_is_overridden_only_in_new_derived_config(self):
        import yaml
        parser = self.project/'tools/python/espos_config.py'
        parser.parent.mkdir(parents=True)
        parser.write_text('# ESPOS_LVGL_CONFIGURATION v1\n', encoding='utf-8')
        hardware_yaml = self.project/'espos.yaml'
        document = yaml.safe_load(hardware_yaml.read_text())
        document['lvgl'] = {'enabled': True, 'board': 'crowpanel_advance_7_s3',
                            'width': 800, 'height': 480, 'rotation': 90,
                            'buffer_lines': 40, 'double_buffer': True}
        hardware_yaml.write_text(yaml.safe_dump(document), encoding='utf-8')
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml','sdkconfig']}
        prepare(self.project, self.source)
        state = self.project/'.creator/qemu'
        derived = yaml.safe_load((state/'config.yaml').read_text())
        self.assertEqual(derived['lvgl'], {'enabled': True, 'board': 'custom',
            'width': 800, 'height': 480, 'rotation': 0, 'buffer_lines': 16, 'double_buffer': False})
        generator = Path(__file__).resolve().parents[1]/'python/espos_config.py'
        generated = state/'display-generated'
        result = subprocess.run([sys.executable, str(generator), 'generate', str(state/'config.yaml'),
            '--output-dir', str(generated), '--target', 'esp32s3'],
            capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        header = (generated/'espos_lvgl_config.h').read_text()
        self.assertIn('#define ESPOS_LVGL_BOARD 1', header)
        self.assertIn('#define ESPOS_LVGL_WIDTH 800', header)
        self.assertIn('#define ESPOS_LVGL_ROTATION 0', header)
        for name, contents in original.items():
            self.assertEqual((self.project/name).read_bytes(), contents)

    def test_old_project_parser_does_not_gain_unsupported_display_keys(self):
        import yaml
        parser = self.project/'tools/python/espos_config.py'
        parser.parent.mkdir(parents=True)
        parser.write_text('# Older parser accepts lvgl.enabled only\n', encoding='utf-8')
        prepare(self.project, self.source)
        document = yaml.safe_load((self.project/'.creator/qemu/config.yaml').read_text())
        self.assertEqual(document['lvgl'], {'enabled': True})

    def test_managed_sntp_is_disabled_only_in_native_derived_config(self):
        import yaml
        path = self.project/'espos.yaml'
        document = yaml.safe_load(path.read_text(encoding='utf-8'))
        document['libraries'] = {'sntp': True}
        document['sntp'] = {'enabled': True, 'server': 'time.example.org',
                            'sync_on_startup': True, 'daily_sync': True, 'timeout_ms': 23000}
        path.write_text(yaml.safe_dump(document, sort_keys=False), encoding='utf-8')
        hardware = {name:(self.project/name).read_bytes() for name in ['espos.yaml','sdkconfig']}
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            prepare(self.project, self.source)
        state = self.project/'.creator/qemu'
        derived = yaml.safe_load((state/'config.yaml').read_text(encoding='utf-8'))
        self.assertEqual(derived['libraries'], document['libraries'])
        self.assertEqual(derived['sntp'], dict(document['sntp'], enabled=False))
        self.assertFalse(derived['wifi']['enabled'])
        self.assertIn('Automatic SNTP is not started in QEMU', output.getvalue())
        for name, data in hardware.items():
            self.assertEqual((self.project/name).read_bytes(), data)
        # Exercise the real configuration generator: this combination
        # previously rejected managed SNTP after Wi-Fi was forced off.
        generator = Path(__file__).resolve().parents[1]/'python/espos_config.py'
        generated = state/'sntp-generated'
        result = subprocess.run([sys.executable, str(generator), 'generate', str(state/'config.yaml'),
                                 '--output-dir', str(generated), '--target', 'esp32s3'],
                                capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        components = (generated/'espos_components.cmake').read_text(encoding='utf-8')
        self.assertIn('set(ESPOS_USE_SNTP ON)', components)
        self.assertIn('set(ESPOS_CONFIGURED_SNTP OFF)', components)

    def test_manual_sntp_preferences_and_library_are_preserved(self):
        import yaml
        path = self.project/'espos.yaml'
        document = yaml.safe_load(path.read_text(encoding='utf-8'))
        document['libraries'] = {'sntp': True}
        document['sntp'] = {'enabled': False, 'server': '192.0.2.1',
                            'sync_on_startup': False, 'daily_sync': False, 'timeout_ms': 8000}
        path.write_text(yaml.safe_dump(document, sort_keys=False), encoding='utf-8')
        original = path.read_bytes()
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            prepare(self.project, self.source)
        derived = yaml.safe_load((self.project/'.creator/qemu/config.yaml').read_text(encoding='utf-8'))
        self.assertEqual(derived['sntp'], document['sntp'])
        self.assertEqual(derived['libraries'], document['libraries'])
        self.assertEqual(path.read_bytes(), original)
        self.assertNotIn('Automatic SNTP is not started', output.getvalue())

    def test_legacy_config_without_sntp_does_not_gain_a_time_service(self):
        import yaml
        path = self.project/'espos.yaml'
        original = path.read_bytes()
        prepare(self.project, self.source)
        derived = yaml.safe_load((self.project/'.creator/qemu/config.yaml').read_text(encoding='utf-8'))
        self.assertNotIn('sntp', derived)
        self.assertNotIn('sntp', derived.get('libraries', {}))
        self.assertEqual(path.read_bytes(), original)

    def test_invalid_sntp_settings_are_rejected_before_mutation(self):
        import yaml
        path = self.project/'espos.yaml'
        for value in ([], 'invalid', {'enabled': 'yes'}):
            with self.subTest(value=value):
                document = yaml.safe_load(path.read_text(encoding='utf-8'))
                document['sntp'] = value
                path.write_text(yaml.safe_dump(document, sort_keys=False), encoding='utf-8')
                before = {p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()}
                with self.assertRaisesRegex(ValueError, 'sntp'):
                    prepare(self.project, self.source)
                self.assertEqual(before, {p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()})
                self.assertFalse((self.project/'.creator').exists())

    def test_native_preparation_preserves_custom_application_cmake(self):
        root = self.project/'CMakeLists.txt'
        original = '# user component policy\nset(COMPONENTS main custom_component)\nproject(my_application)\n'
        root.write_text(original, encoding='utf-8')
        prepare(self.project, self.source)
        self.assertEqual(root.read_text(encoding='utf-8'), original)
        before = root.stat().st_mtime_ns
        prepare(self.project, self.source)
        self.assertEqual(root.stat().st_mtime_ns, before)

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
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml','sdkconfig']}
        prepare(self.project,self.source)
        state = self.project/'.creator/qemu'
        for name in ['sdkconfig-native']:
            (state/name).write_text('old QEMU settings\n')
        prepare(self.project,self.source, live_trace=True)
        trace = yaml.safe_load((state/'config.yaml').read_text())['trace']
        self.assertEqual(trace, {'enabled': True, 'stream': True, 'buffer_events': 512})
        self.assertIn('QEMU trace settings:', (state/'sdkconfig.defaults').read_text())
        self.assert_uart_only_console((state/'sdkconfig.defaults').read_text())
        for name in ['sdkconfig-native']:
            self.assertFalse((state/name).exists())
            self.assertEqual(len(list((state/'upgrades').glob(name+'-*'))),1)
        for name,data in original.items(): self.assertEqual((self.project/name).read_bytes(),data)
        (state/'sdkconfig-native').write_text('live QEMU settings\n')
        prepare(self.project,self.source, live_trace=True)
        self.assertTrue((state/'sdkconfig-native').is_file())
        prepare(self.project,self.source)
        self.assertFalse((state/'sdkconfig-native').exists())

    def test_live_trace_rejects_old_project_without_changing_files(self):
        before={p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()}
        with self.assertRaisesRegex(ValueError,'Regenerate this project'):
            prepare(self.project,self.source, live_trace=True)
        self.assertEqual(before,{p.relative_to(self.project):p.read_bytes() for p in self.project.rglob('*') if p.is_file()})

    def test_returned_ui_with_uart_only_console_requirements_is_preserved(self):
        self.legacy_ui_startup_fixture(True)
        requirements = self.project/'components/GeneratedUI/espos_ui_sdkconfig.defaults'
        requirements.write_text('CONFIG_LV_USE_QRCODE=y\n'
                                'CONFIG_ESP_CONSOLE_UART_DEFAULT=y\n'
                                '# CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG is not set\n'
                                'CONFIG_ESP_CONSOLE_SECONDARY_NONE=y\n'
                                'CONFIG_USJ_ENABLE_USB_SERIAL_JTAG=n\n', encoding='utf-8')
        original = {name:(self.project/name).read_bytes() for name in [
            'espos.yaml', 'sdkconfig', 'components/GeneratedUI/espos_ui_sdkconfig.defaults']}
        prepare(self.project, self.source)
        defaults = (self.project/'.creator/qemu/sdkconfig.defaults').read_text()
        self.assertIn('CONFIG_LV_USE_QRCODE=y', defaults)
        self.assert_uart_only_console(defaults)
        for name, content in original.items():
            self.assertEqual((self.project/name).read_bytes(), content)

    def test_conflicting_ui_console_requirements_are_rejected_before_mutation(self):
        self.legacy_ui_startup_fixture(True)
        requirements = self.project/'components/GeneratedUI/espos_ui_sdkconfig.defaults'
        conflicts = [
            'CONFIG_ESP_CONSOLE_USB_CDC=y',
            'CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y',
            'CONFIG_ESP_CONSOLE_UART_CUSTOM=y',
            'CONFIG_ESP_CONSOLE_NONE=y',
            '# CONFIG_ESP_CONSOLE_UART_DEFAULT is not set',
            'CONFIG_ESP_CONSOLE_SECONDARY_NONE=n',
            'CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y',
            'CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION=y',
            'CONFIG_USJ_ENABLE_USB_SERIAL_JTAG=y',
            'CONFIG_CONSOLE_UART_DEFAULT=n',
            'CONFIG_CONSOLE_UART_CUSTOM=y',
            'CONFIG_CONSOLE_UART_NONE=y',
            'CONFIG_ESP_CONSOLE_UART_NONE=y',
        ]
        for conflict in conflicts:
            with self.subTest(conflict=conflict):
                requirements.write_text('CONFIG_LV_USE_QRCODE=y\n' + conflict + '\n', encoding='utf-8')
                before = {path.relative_to(self.project):path.read_bytes()
                          for path in self.project.rglob('*') if path.is_file()}
                with self.assertRaisesRegex(ValueError, 'CONFIG_.*unsupported by graphical QEMU'):
                    prepare(self.project, self.source)
                self.assertEqual(before, {path.relative_to(self.project):path.read_bytes()
                                         for path in self.project.rglob('*') if path.is_file()})
                self.assertFalse((self.project/'.creator').exists())

    def test_older_usb_enabled_qemu_config_is_backed_up_and_recreated_once(self):
        hardware = self.project/'sdkconfig'
        hardware.write_text('CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y\n'
                            'CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y\n', encoding='utf-8')
        original = {name:(self.project/name).read_bytes() for name in ['espos.yaml', 'sdkconfig']}
        prepare(self.project, self.source)
        state = self.project/'.creator/qemu'
        defaults = state/'sdkconfig.defaults'
        defaults.write_text(defaults.read_text().replace('\n' + preparation.QEMU_UART_CONSOLE, ''), encoding='utf-8')
        old_config = b'CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y\nCONFIG_USJ_ENABLE_USB_SERIAL_JTAG=y\n'
        sdkconfig = state/'sdkconfig-native'
        sdkconfig.write_bytes(old_config)
        prepare(self.project, self.source)
        self.assertFalse(sdkconfig.exists())
        self.assert_uart_only_console(defaults.read_text())
        backup = state/'upgrades'/('sdkconfig-native-' + hashlib.sha256(old_config).hexdigest()[:12])
        self.assertEqual(backup.read_bytes(), old_config)
        sdkconfig.write_text('CONFIG_ESP_CONSOLE_SECONDARY_NONE=y\n', encoding='utf-8')
        before = {path: path.stat().st_mtime_ns for path in [sdkconfig, defaults, backup]}
        prepare(self.project, self.source)
        self.assertEqual(before, {path: path.stat().st_mtime_ns for path in before})
        for name, content in original.items():
            self.assertEqual((self.project/name).read_bytes(), content)

    def test_pristine_optional_trie_runtime_is_upgraded_once_with_backup(self):
        old = b'// old shipped trie runtime\n'
        updated = b'// ESPOS_OPTIONAL_NGRAM_PARTITION v1\n// recognizes erased flash\n'
        for root in (self.project, self.source):
            (root/'components/ngram_trie').mkdir(parents=True)
        runtime = self.project/'components/ngram_trie/esp_runtime.cpp'
        runtime.write_bytes(old)
        (self.source/'components/ngram_trie/esp_runtime.cpp').write_bytes(updated)
        with mock.patch.object(preparation, 'PRISTINE_TRIE_RUNTIME_SHA256', {hashlib.sha256(old).hexdigest()}):
            prepare(self.project,self.source)
        self.assertEqual(runtime.read_bytes(), updated)
        backups = list((self.project/'.creator/qemu/upgrades').glob('ngram-runtime-*.cpp'))
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_bytes(), old)
        before = {path:path.stat().st_mtime_ns for path in [runtime, *backups]}
        prepare(self.project,self.source)
        self.assertEqual(before,{path:path.stat().st_mtime_ns for path in before})

    def test_customized_trie_runtime_is_preserved(self):
        for root in (self.project, self.source):
            (root/'components/ngram_trie').mkdir(parents=True)
        runtime = self.project/'components/ngram_trie/esp_runtime.cpp'
        customized = b'// user-customized trie runtime\n'
        runtime.write_bytes(customized)
        (self.source/'components/ngram_trie/esp_runtime.cpp').write_bytes(b'// ESPOS_OPTIONAL_NGRAM_PARTITION v1\n')
        prepare(self.project,self.source)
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
        prepare(self.project,self.source)
        content = keyboard.read_text()
        self.assertLess(content.index('set(display_sources "QemuStartupEsp.cpp"'), content.index('# ESPOS_GENERATED_UI_STARTUP v1'))
        state = self.project/'.creator/qemu'
        self.assertIn('CONFIG_LV_USE_QRCODE=y',(state/'sdkconfig.defaults').read_text())
        (state/'sdkconfig-native').write_text('saved old settings\n')
        requirements.write_text('CONFIG_LV_USE_QRCODE=y\nCONFIG_LV_USE_BARCODE=y\n')
        prepare(self.project,self.source)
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
        prepare(self.project,self.source)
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
        prepare(self.project,self.source)
        self.assertEqual(keyboard.stat().st_mtime_ns, before)

    def test_default_typing_view_is_only_used_without_a_defined_ui(self):
        self.legacy_ui_startup_fixture(False)
        prepare(self.project,self.source)
        completed, sources = self.evaluated_startup_sources()
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn('QemuStartupEsp.cpp', sources)
        self.assertNotIn('GeneratedUIStartup.cpp', sources)

    def test_incomplete_defined_ui_does_not_fall_back_to_the_typing_view(self):
        self.legacy_ui_startup_fixture(True)
        (self.project/'components/GeneratedUI/ui.h').unlink()
        prepare(self.project,self.source)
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
            prepare(self.project,self.source)
        self.assertEqual(original, {path.relative_to(self.project):path.read_bytes() for path in self.project.rglob('*') if path.is_file()})

    def test_protobuf_ui_uses_only_qemu_psram_and_resets_only_native_qemu_sdkconfig(self):
        self.legacy_ui_startup_fixture(True)
        marker = self.project/'components/GeneratedUI/espos-ui.json'
        marker.write_text('{"integration":"c"}\n', encoding='utf-8')
        hardware = {name:(self.project/name).read_bytes() for name in ['espos.yaml', 'sdkconfig']}
        prepare(self.project,self.source)
        state = self.project/'.creator/qemu'
        self.assertNotIn('CONFIG_SPIRAM=y', (state/'sdkconfig.defaults').read_text(encoding='utf-8'))
        saved_sdkconfigs = {}
        for name in ['sdkconfig-native']:
            saved_sdkconfigs[name] = ('saved QEMU settings for ' + name + '\n').encode('utf-8')
            (state/name).write_bytes(saved_sdkconfigs[name])
        marker.write_text('{"integration":"protobuf"}\n', encoding='utf-8')
        prepare(self.project,self.source)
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
        prepare(self.project,self.source)
        self.assertEqual((state/'sdkconfig.defaults').stat().st_mtime_ns, before)


@unittest.skipUnless(importlib.util.find_spec('yaml'), 'PyYAML is needed to execute the firmware configuration')
class ComponentRootSelectionTests(unittest.TestCase):
    """Run canonical native component selection without invoking a compiler."""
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
        # Keep the validator's sibling modules with it as its imports evolve.
        for module in (firmware/'tools/python').glob('*.py'):
            shutil.copy2(module, parser.parent/module.name)
        # Dependency resolution has its own integration tests. This fixture
        # executes component policy without initializing an external checkout.
        dependency = self.project/'tools/advanced_keyboard_dependency.cmake'
        dependency.write_text('function(espos_require_advanced_keyboard)\nendfunction()\n', encoding='utf-8')
        for relative in ['third_party/freertos/CMakeLists.txt',
                         'third_party/freertos_libraries/components/core_json/CMakeLists.txt',
                         'components/espos_trace/CMakeLists.txt',
                         'components/aspect/CMakeLists.txt',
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
        # by the separate native ESP-IDF integration build.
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

    def evaluate(self, profile, wifi=False, trace=False, library=False, components=()):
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
set(COMPONENTS [==[@COMPONENTS@]==])
include([==[@PROJECT@/CMakeLists.txt]==])
'''.replace('@PYTHON@', Path(sys.executable).as_posix())
   .replace('@BUILD@', (self.root/'build').as_posix())
   .replace('@RESULT@', result.as_posix())
   .replace('@COMPONENTS@', ';'.join(components))
   .replace('@PROJECT@', self.project.as_posix()), encoding='utf-8')
        environment = os.environ.copy()
        environment['IDF_PATH'] = self.sdk.as_posix()
        completed = subprocess.run([self.cmake, '-P', str(script)], cwd=self.project,
            env=environment, capture_output=True, text=True, encoding='utf-8')
        roots = result.read_text(encoding='utf-8').split(';') if result.is_file() else []
        return completed, [root for root in roots if root]

    def test_native_component_roots_match_enabled_features(self):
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
                completed, roots = self.evaluate(profile, wifi, trace, library, components)
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertEqual(set(roots), expected | {'aspect'})

    def test_minimal_validation_rejects_unselected_components(self):
        completed, roots = self.evaluate('minimal', components=('unexpected_component',))
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn('minimal profile supports only main', completed.stderr)
        self.assertEqual(roots, [])


if __name__ == '__main__': unittest.main()
