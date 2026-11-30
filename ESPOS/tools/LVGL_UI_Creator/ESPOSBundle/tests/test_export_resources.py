"""The GitHub editor exports an ESP-OS Grasp runtime, with one shared keyboard."""
import importlib.util
from pathlib import Path
import tempfile
import unittest


CODE = Path(__file__).resolve().parents[2] / 'CodeGeneration'
spec = importlib.util.spec_from_file_location('espos_protobuf_embed', CODE / 'EmbedESPOSProtobuf.py')
embed = importlib.util.module_from_spec(spec)
spec.loader.exec_module(embed)
adapter_spec = importlib.util.spec_from_file_location('espos_adapter_embed', CODE / 'EmbedESPOSAdapter.py')
adapter_embed = importlib.util.module_from_spec(adapter_spec)
adapter_spec.loader.exec_module(adapter_embed)


class ProtobufDeploymentResourcesTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='espos-export-resources-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / 'upstream'
        self.adapter = Path(self.temporary.name) / 'adapter'
        for name in ('Runtime/common', 'Runtime/include', 'Runtime/compat',
                     'LVSerial/Serialization', 'LVSerial/Device', 'LVSerial/Proto'):
            (self.adapter / name).mkdir(parents=True)
        self.write(self.adapter, 'Runtime/common/Runtime.cpp', '// ESP-OS Grasp runtime\n')
        self.write(self.adapter, 'LVSerial/Serialization/Json.h', '#include <grasp/json/Json.h>\n')
        self.write(self.adapter, 'CodeGeneration/Targets/Target.h', '// Grasp-aware target\n')
        self.write(self.root, 'Runtime/common/Runtime.cpp', '// ordinary upstream runtime\n')
        self.write(self.root, 'ImgLib/stb_image.h', '// current upstream decoder\n')
        self.write(self.root, '3rdParty/nanopb/pb.h', '// current upstream nanopb\n')
        self.write(self.root, '3rdParty/nanopb/pb_decode.c', '// nanopb implementation\n')
        self.write(self.root, '3rdParty/nanopb/LICENSE.txt', 'nanopb license\n')
        self.write(self.root, 'LICENSE', 'Creator license\n')
        for name in ('include/lv_advanced_keyboard.h', 'include/lv_advanced_keyboard_prediction.h', 'include/lv_textarea_input_mode.h',
                     'include/espos_keyboard/Key.h', 'src/KeyboardVisibility.h', 'src/PredictionStorage.h'):
            self.write(self.root, '3rdParty/AdvancedKeyboard/' + name, '// canonical ' + name + '\n')
        for name in ('LICENSE', 'NOTICE.md'):
            self.write(self.root, '3rdParty/AdvancedKeyboard/' + name, 'Canonical keyboard license\n')
        # Neither implementation sources nor old copied headers are resources.
        self.write(self.root, '3rdParty/AdvancedKeyboard/src/Keyboard.cpp', '// forbidden duplicate implementation\n')
        self.write(self.root, '3rdParty/AdvancedKeyboard/src/TextareaInputMode.c', '// canonical helper implementation\n')
        self.write(self.adapter, 'LVSerial/Widgets/AdvancedKeyboard/include/lv_advanced_keyboard.h', '// stale copy\n')
        self.write(self.root, 'LVSerial/Widgets/AdvancedKeyboard/include/lv_advanced_keyboard.h', '// stale upstream copy\n')

    @staticmethod
    def write(root, name, content):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding='utf-8')

    def test_firmware_resources_keep_grasp_and_use_current_upstream_support(self):
        resources = embed.runtime_resources(self.root, self.adapter)
        self.assertEqual(resources['runtime/Runtime/common/Runtime.cpp'], '// ESP-OS Grasp runtime\n')
        self.assertIn('grasp/json/Json.h', resources['runtime/LVSerial/Serialization/Json.h'])
        self.assertIn('Grasp-aware', resources['runtime/CodeGeneration/Targets/Target.h'])
        self.assertIn('current upstream', resources['runtime/ImgLib/stb_image.h'])
        self.assertIn('current upstream', resources['runtime/3rdParty/nanopb/pb.h'])

    def test_keyboard_resources_only_contain_canonical_headers_and_not_implementation(self):
        resources = embed.runtime_resources(self.root, self.adapter)
        prefix = 'runtime/LVSerial/Widgets/AdvancedKeyboard/'
        self.assertEqual(resources[prefix + 'include/lv_advanced_keyboard.h'], '// canonical include/lv_advanced_keyboard.h\n')
        self.assertIn(prefix + 'include/espos_keyboard/Key.h', resources)
        self.assertIn(prefix + 'PredictionStorage.h', resources)
        self.assertFalse(any(name.startswith(prefix) and name.endswith(('.c', '.cpp', '.inc')) for name in resources))
        self.assertIn('runtime/licenses/AdvancedKeyboard/NOTICE.md', resources)

    def test_missing_canonical_header_fails_instead_of_reading_historical_copy(self):
        (self.root / '3rdParty/AdvancedKeyboard/include/lv_advanced_keyboard.h').unlink()
        with self.assertRaises(FileNotFoundError):
            embed.runtime_resources(self.root, self.adapter)

    def test_grasp_json_shim_is_required(self):
        (self.adapter / 'LVSerial/Serialization/Json.h').unlink()
        with self.assertRaisesRegex(FileNotFoundError, 'Grasp'):
            embed.runtime_resources(self.root, self.adapter)

    def test_resource_output_is_deterministic_and_rejects_literal_collision(self):
        self.assertEqual(embed.render_resources({'z': 'last', 'a': 'first'}),
                         embed.render_resources({'a': 'first', 'z': 'last'}))
        with self.assertRaises(ValueError):
            embed.render_resources({'unsafe': ')ESP_PB_RESOURCE"'})

    def test_protobuf_component_links_the_shared_keyboard_without_helper_copy(self):
        source = (CODE / 'ESPOSProtobufResources.cpp').read_text(encoding='utf-8')
        self.assertIn('REQUIRES lvgl AdvancedKeyboard grasp', source)
        self.assertIn('cxx_std_20', source)
        self.assertNotIn('InputModeCompatibilityCmake("runtime/', source)


class StartupAdapterApiTests(unittest.TestCase):
    def test_export_embeds_the_current_firmware_startup_contract(self):
        firmware = CODE.parents[2]
        startup = firmware / 'Keyboard/GeneratedUIStartup.cpp'
        cmake = firmware / 'Keyboard/CMakeLists.txt'
        with tempfile.TemporaryDirectory(prefix='espos-startup-api-') as directory:
            kconfig = Path(directory) / 'Kconfig'
            kconfig.write_text('config LV_USE_LABEL\n bool "Label"\n', encoding='utf-8')
            embedded = adapter_embed.render_adapter(startup, cmake, kconfig)
        self.assertIn(startup.read_text(encoding='utf-8-sig'), embedded)
        self.assertIn('detail::run_ui(', embedded)
        self.assertIn('startup.begin(options(),ui_task,true)', embedded)
        for name in adapter_embed.STARTUP_API:
            self.assertIn(name + '(', embedded)

    def test_start_keyboard_only_adapter_is_rejected_before_export(self):
        with tempfile.TemporaryDirectory(prefix='espos-startup-api-') as directory:
            root = Path(directory)
            startup = root / 'GeneratedUIStartup.cpp'
            startup.write_text('namespace espos::keyboard { void start_keyboard() {} }\n', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'begin_boot_screen.*begin_startup'):
                adapter_embed.render_adapter(startup, root / 'unused.cmake', root / 'unused.Kconfig')

    def test_startup_declarations_do_not_satisfy_the_definition_contract(self):
        with tempfile.TemporaryDirectory(prefix='espos-startup-api-') as directory:
            startup = Path(directory) / 'GeneratedUIStartup.cpp'
            startup.write_text('\n'.join('void ' + name + '();' for name in adapter_embed.STARTUP_API), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'boot/readiness API'):
                adapter_embed.startup_source(startup)


class StartupAdapterKconfigTests(unittest.TestCase):
    def test_single_kconfig_keeps_legacy_support(self):
        with tempfile.TemporaryDirectory(prefix='espos-kconfig-') as directory:
            path = Path(directory) / 'Kconfig'
            path.write_text('config LV_USE_LABEL\n bool "Label"\nmenuconfig LV_USE_FLEX\n bool\n'
                            'config UNRELATED\n bool\n', encoding='utf-8')
            self.assertEqual(adapter_embed.sdk_macros(path), ['LV_USE_FLEX', 'LV_USE_LABEL'])

    def test_split_configs_are_combined_sorted_and_deduplicated(self):
        with tempfile.TemporaryDirectory(prefix='espos-kconfig-') as directory:
            root = Path(directory)
            ProtobufDeploymentResourcesTests.write(root, 'src/widgets/Kconfig',
                'config LV_USE_BUTTON\n bool "Button"\nconfig LV_USE_LABEL\n bool\n')
            ProtobufDeploymentResourcesTests.write(root, 'src/layouts/Kconfig',
                'menuconfig LV_USE_FLEX\n bool\nconfig LV_USE_LABEL\n bool\n')
            ProtobufDeploymentResourcesTests.write(root, 'src/Kconfig.template', 'config LV_NOT_CONFIGURED\n')
            self.assertEqual(adapter_embed.sdk_macros(root),
                             ['LV_USE_BUTTON', 'LV_USE_FLEX', 'LV_USE_LABEL'])

    def test_missing_or_empty_configs_fail(self):
        with tempfile.TemporaryDirectory(prefix='espos-kconfig-') as directory:
            root = Path(directory)
            with self.assertRaises(FileNotFoundError):
                adapter_embed.sdk_macros(root)
            with self.assertRaises(FileNotFoundError):
                adapter_embed.sdk_macros(root / 'missing')
            (root / 'Kconfig').write_text('# No settings\n', encoding='utf-8')
            with self.assertRaises(ValueError):
                adapter_embed.sdk_macros(root)

    def test_github_lvgl_split_configs_supply_required_firmware_symbols(self):
        firmware = Path(__file__).resolve().parents[4]
        lvgl = firmware / 'third_party/LVGL_UI_Creator/3rdParty/LVGL/lvgl'
        if not lvgl.is_dir():
            self.skipTest('GitHub checkout is not bootstrapped')
        names = adapter_embed.sdk_macros(lvgl)
        for name in ('LV_USE_LABEL', 'LV_USE_BUTTON', 'LV_USE_TEXTAREA', 'LV_USE_FLEX',
                     'LV_FONT_MONTSERRAT_14', 'LV_COLOR_DEPTH_16', 'LV_COLOR_DEPTH'):
            self.assertIn(name, names)
        self.assertNotIn('LV_IMAGINARY_FEATURE', names)


if __name__ == '__main__':
    unittest.main()
