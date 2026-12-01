"""Prepare an isolated graphical QEMU build without replacing hardware settings."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from run import inside


# Only upgrade the unmodified runtime shipped before optional erased partitions
# were recognized. Customized project sources must remain under user control.
PRISTINE_TRIE_RUNTIME_SHA256 = frozenset({
    'd0ae0ed283114e96381e23f124abaf9930b94be6d0de9fc3ad15a4d391c93f73',
})
OPTIONAL_TRIE_RUNTIME_MARKER = b'ESPOS_OPTIONAL_NGRAM_PARTITION v1'
QEMU_DISPLAY_STARTUP = '''# QEMU display adapter; hardware builds keep their original sources.
if(ESPOS_QEMU_DISPLAY)
    set(display_sources "QemuStartupEsp.cpp" "QemuDisplayEsp.cpp")
    set(display_requires esp_timer freertos log esp_driver_uart heap task_scheduler)
endif()
'''
QEMU_PROTOBUF_MEMORY = '''# The Protobuf document decoder uses the emulator's external RAM.
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_QUAD=y
CONFIG_SPIRAM_TYPE_AUTO=y
CONFIG_SPIRAM_SPEED_40M=y
CONFIG_SPIRAM_BOOT_INIT=y
CONFIG_SPIRAM_USE_MALLOC=y
CONFIG_SPIRAM_MEMTEST=n
'''
QEMU_UART_CONSOLE = '''# QEMU exposes UART0, not the USB Serial/JTAG PHY.
# Its USB connection monitor waits for unsupported BBPLL calibration at boot.
CONFIG_ESP_CONSOLE_USB_CDC=n
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n
CONFIG_ESP_CONSOLE_UART_CUSTOM=n
CONFIG_ESP_CONSOLE_NONE=n
CONFIG_ESP_CONSOLE_UART_DEFAULT=y
CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=n
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION=n
CONFIG_USJ_ENABLE_USB_SERIAL_JTAG=n
'''
QEMU_CONSOLE_VALUES = dict(line.split('=', 1) for line in QEMU_UART_CONSOLE.splitlines()
                           if line.startswith('CONFIG_'))
QEMU_CONSOLE_ALIASES = {
    'CONFIG_CONSOLE_UART_DEFAULT': 'CONFIG_ESP_CONSOLE_UART_DEFAULT',
    'CONFIG_CONSOLE_UART_CUSTOM': 'CONFIG_ESP_CONSOLE_UART_CUSTOM',
    'CONFIG_CONSOLE_UART_NONE': 'CONFIG_ESP_CONSOLE_NONE',
    'CONFIG_ESP_CONSOLE_UART_NONE': 'CONFIG_ESP_CONSOLE_NONE',
}


def check_ui_console_requirements(requirements):
    # Root CMake appends this authored file again after the QEMU defaults.
    # Reject conflicting console choices instead of silently changing the UI
    # or allowing its later defaults to restore the unsupported USB monitor.
    for line in requirements.splitlines():
        line = line.strip()
        if line.startswith('# CONFIG_') and line.endswith(' is not set'):
            name, value = line[2:-len(' is not set')], 'n'
        elif line.startswith('CONFIG_') and '=' in line:
            name, value = (part.strip() for part in line.split('=', 1))
        else:
            continue
        canonical = QEMU_CONSOLE_ALIASES.get(name, name)
        expected = QEMU_CONSOLE_VALUES.get(canonical)
        if expected is not None and value != expected:
            raise ValueError('The returned UI requires ' + name + '=' + value +
                             ', which is unsupported by graphical QEMU. Its UI SDK requirements '
                             'must use UART0 with no secondary console; project files were not changed.')

def prefer_defined_ui(keyboard):
    # Early QEMU preparation appended this adapter after an existing UI hook,
    # replacing the sent UI with the default typing view. Keep the fallback
    # before UI selection, including projects that already have QEMU support.
    marker = '# ESPOS_GENERATED_UI_STARTUP v1'
    ui = keyboard.find(marker)
    fallback = keyboard.find(QEMU_DISPLAY_STARTUP)
    if ui >= 0 and fallback > ui:
        if keyboard.count(QEMU_DISPLAY_STARTUP) != 1:
            raise ValueError('The customized Keyboard CMake file has ambiguous QEMU startup adapters')
        keyboard = keyboard.replace(QEMU_DISPLAY_STARTUP, '', 1)
        ui = keyboard.index(marker)
        keyboard = keyboard[:ui] + QEMU_DISPLAY_STARTUP + keyboard[ui:]
    return keyboard


def write_changed(path, content):
    content = content.encode('utf-8') if isinstance(content, str) else content
    if path.is_file() and path.read_bytes() == content:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix='.qemu-', delete=False) as file:
        temporary = Path(file.name)
        file.write(content)
    try:
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def checked(project, relative):
    path = project / relative
    if not inside(path.resolve(), project) or path.is_symlink():
        raise ValueError('QEMU project path redirects: ' + str(path))
    return path


def trie_runtime_upgrade(project, source):
    path = checked(project, 'components/ngram_trie/esp_runtime.cpp')
    baseline = source/'components/ngram_trie/esp_runtime.cpp'
    if not path.is_file() or not baseline.is_file():
        return None
    original, updated = path.read_bytes(), baseline.read_bytes()
    if original == updated or OPTIONAL_TRIE_RUNTIME_MARKER not in updated:
        return None
    digest = hashlib.sha256(original).hexdigest()
    if digest not in PRISTINE_TRIE_RUNTIME_SHA256:
        return None
    backup = checked(project, '.creator/qemu/upgrades/ngram-runtime-'+digest[:12]+'.cpp')
    return path, backup, original, updated


def prepare(project, source, live_trace=False):
    project, source = project.resolve(strict=True), source.resolve(strict=True)
    metadata_path = checked(project, 'project.json')
    if metadata_path.is_file():
        metadata = json.loads(metadata_path.read_text(encoding='utf-8'))
        if metadata.get('generator') != 'ESPOS Project Creator' or metadata.get('target') != 'esp32s3':
            raise ValueError('Graphical QEMU requires an ESP32-S3 project generated by Project Creator')
    elif project != source or not checked(project, 'tools/python/espos_config.py').is_file() or not checked(project, 'CMakeLists.txt').is_file():
        raise ValueError('Graphical QEMU requires an ESP32-S3 generated project or the ESP-OS source project itself')
    state = checked(project, '.creator/qemu')
    # Check every destination before creating directories or applying compatibility updates.
    for relative in ['.creator/qemu/upgrades', 'CMakeLists.txt', 'main/CMakeLists.txt', 'Keyboard/CMakeLists.txt',
                     'Keyboard/QemuStartupEsp.cpp', 'Keyboard/QemuDisplayEsp.cpp',
                     '.creator/qemu/config.yaml', '.creator/qemu/sdkconfig.defaults',
                     '.creator/qemu/partitions.csv', '.creator/qemu/sdkconfig-native']:
        checked(project, relative)
    support = {}
    for name in ['QemuStartupEsp.cpp', 'QemuDisplayEsp.cpp']:
        support[name] = (source/'Keyboard'/name).read_bytes()
    main_path, keyboard_path = project/'main/CMakeLists.txt', project/'Keyboard/CMakeLists.txt'
    original_main = main_path.read_text(encoding='utf-8')
    original_keyboard = keyboard_path.read_text(encoding='utf-8')
    runtime_upgrade = trie_runtime_upgrade(project, source)
    updated_keyboard = original_keyboard
    updated_main = original_main
    if 'QemuDisplayEsp.cpp' not in original_keyboard:
        if '${display_sources}' not in original_keyboard or '${display_requires}' not in original_keyboard:
            raise ValueError('The customized Keyboard CMake file needs the QEMU display adapter integrated manually')
        if original_keyboard.count('idf_component_register(') != 1:
            raise ValueError('Cannot safely add the QEMU display adapter to Keyboard/CMakeLists.txt')
        marker = '# ESPOS_GENERATED_UI_STARTUP v1' if '# ESPOS_GENERATED_UI_STARTUP v1' in original_keyboard else 'idf_component_register('
        updated_keyboard = original_keyboard.replace(marker, '''# QEMU UART dependency is visible to ESP-IDF's separate dependency expansion pass.
if(espos_target STREQUAL "esp32s3")
    list(APPEND display_requires esp_timer freertos log esp_driver_uart heap task_scheduler)
endif()
''' + QEMU_DISPLAY_STARTUP + marker, 1)
    updated_keyboard = prefer_defined_ui(updated_keyboard)
    if 'ESPOS_QEMU_DISPLAY' not in original_main:
        updated_main += '''
# QEMU uses the same application keyboard startup with a virtual display port.
if(ESPOS_QEMU_DISPLAY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ESPOS_START_KEYBOARD=1)
endif()
'''
    try:
        import yaml
    except ImportError:
        print('Preparing PyYAML for the QEMU configuration overlay...', flush=True)
        subprocess.check_call([sys.executable, '-m', 'pip', 'install', '--no-input',
                               '--disable-pip-version-check', 'PyYAML==6.0.3'])
        import yaml
    document = yaml.safe_load(checked(project, 'espos.yaml').read_text(encoding='utf-8'))
    if not isinstance(document, dict):
        raise ValueError('Project YAML must be a mapping')
    for name in ['espos', 'wifi', 'lvgl', 'trace', 'sntp']:
        if not isinstance(document.get(name, {}), dict):
            raise ValueError('Project YAML section must be a mapping: ' + name)
    automatic_sntp = False
    if 'sntp' in document:
        automatic_sntp = document['sntp'].get('enabled', False)
        if type(automatic_sntp) is not bool:
            raise ValueError('sntp.enabled must be true or false')
        # This UART-based emulator has no usable Wi-Fi station. Disable only
        # the managed startup policy in the derived config; retain the library
        # and all server/schedule preferences for manual application use.
        document['sntp']['enabled'] = False
    document.setdefault('espos', {})['profile'] = 'full'
    document.setdefault('wifi', {})['enabled'] = False
    document.setdefault('lvgl', {})['enabled'] = True
    # New projects have a physical-board profile. Keep the UART framebuffer's
    # geometry and hardware dependencies separate without introducing new YAML
    # keys into exports whose older parser only accepts lvgl.enabled.
    display_parser = checked(project, 'tools/python/espos_config.py')
    if display_parser.is_file() and 'ESPOS_LVGL_CONFIGURATION v1' in display_parser.read_text(encoding='utf-8'):
        document['lvgl'].update(board='custom', width=800, height=480, rotation=0,
                                buffer_lines=16, double_buffer=False)
    if live_trace:
        parser = checked(project, 'tools/python/espos_config.py')
        component = checked(project, 'components/espos_trace/CMakeLists.txt')
        if not component.is_file() or not parser.is_file() or 'ESPOS_TRACE_CONFIGURATION v1' not in parser.read_text(encoding='utf-8'):
            raise ValueError('Regenerate this project with the current ESPOS Project Creator before enabling live QEMU tracing')
        document.setdefault('trace', {})['enabled'] = True
        document['trace']['stream'] = True
    partitions = '# QEMU-only flash layout\nnvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,4M\nngram,data,0x40,0x410000,128K,readonly\n'
    defaults = ('# Graphical QEMU only; physical board SDK configuration is unchanged.\n'
                'CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y\nCONFIG_PARTITION_TABLE_CUSTOM=y\n'
                'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="' + (state/'partitions.csv').as_posix() + '"\n'
                'CONFIG_LV_USE_STDLIB_MALLOC=0\nCONFIG_LV_MEM_SIZE=524288\n'
                'CONFIG_LV_MEM_ADR=0x200c0000\n')
    # Trace defaults are generated by the root CMake from this YAML. Recording
    # their effective values here also invalidates an existing QEMU sdkconfig
    # when only the YAML capture settings change.
    if 'trace' in document:
        defaults += '# QEMU trace settings: ' + json.dumps(document['trace'], sort_keys=True) + '\n'
    ui_marker = checked(project, 'components/GeneratedUI/espos-ui.json')
    if ui_marker.is_file():
        if '# ESPOS_GENERATED_UI_STARTUP v1' not in updated_keyboard:
            raise ValueError('A UI is defined, but the customized Keyboard CMake file has no supported UI startup hook. Send the UI again from UI Creator; the default keyboard was not started.')
        ui_metadata = json.loads(ui_marker.read_text(encoding='utf-8'))
        if not isinstance(ui_metadata, dict):
            raise ValueError('The returned UI manifest must be an object')
        if ui_metadata.get('integration') == 'protobuf':
            # run.py provisions 16 MiB of emulated PSRAM. Make it
            # available to C++ new/malloc as well as capability allocations.
            # Physical-board SDK settings remain outside this overlay.
            defaults += '\n' + QEMU_PROTOBUF_MEMORY
        requirements = checked(project, 'components/GeneratedUI/espos_ui_sdkconfig.defaults')
        if not requirements.is_file():
            raise ValueError('The returned UI is missing its LVGL build requirements. Send it again from UI Creator.')
        ui_defaults = requirements.read_text(encoding='utf-8')
        check_ui_console_requirements(ui_defaults)
        defaults += '\n# LVGL features required by the returned UI\n' + ui_defaults + '\n'
    # Disabling only USJ_ENABLE is not enough; the secondary console selects
    # it and forces the startup monitor into the link whenever the USB driver
    # is present (including via tracing).
    defaults += '\n' + QEMU_UART_CONSOLE
    state.mkdir(parents=True, exist_ok=True)
    if runtime_upgrade:
        path, backup, original, updated = runtime_upgrade
        write_changed(backup, original)
        write_changed(path, updated)
        print('Updated the unmodified trie runtime to recognize an empty optional model partition; original source backed up.', flush=True)
    # Back up only files changed by the compatibility upgrade, once per original content.
    for path, original, updated in [(main_path, original_main, updated_main),
                                    (keyboard_path, original_keyboard, updated_keyboard)]:
        if updated != original:
            digest = hashlib.sha256(original.encode()).hexdigest()[:12]
            backup = state/'upgrades'/(path.parent.name+'-'+digest+'-CMakeLists.txt')
            write_changed(backup, original)
            write_changed(path, updated)
    for name, data in support.items():
        path = project/'Keyboard'/name
        if not path.exists():
            write_changed(path, data)
    write_changed(state/'config.yaml', yaml.safe_dump(document, sort_keys=False, allow_unicode=True))
    old_defaults = (state/'sdkconfig.defaults').read_text() if (state/'sdkconfig.defaults').is_file() else ''
    if old_defaults != defaults:
        for name in ['sdkconfig-native']:
            path = state/name
            if path.exists():
                saved = state/'upgrades'/(name+'-'+hashlib.sha256(path.read_bytes()).hexdigest()[:12])
                write_changed(saved, path.read_bytes())
                path.unlink()
    write_changed(state/'sdkconfig.defaults', defaults)
    write_changed(state/'partitions.csv', partitions)
    if automatic_sntp:
        print('Automatic SNTP is not started in QEMU because this emulator has no Wi-Fi station; hardware time-sync settings are unchanged.', flush=True)
    print('Prepared a separate Full + LVGL QEMU keyboard build. Hardware YAML, SDK configuration and build output are preserved.', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', required=True, type=Path)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--live-trace', action='store_true', help='Enable console trace streaming in the QEMU-only overlay')
    arguments = parser.parse_args()
    try:
        prepare(arguments.project, arguments.source, arguments.live_trace)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print('QEMU preparation: '+str(error), file=sys.stderr)
        raise SystemExit(1)
