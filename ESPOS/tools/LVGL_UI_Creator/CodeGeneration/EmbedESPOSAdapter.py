"""Embed the maintained ESPOS startup adapter in the packaged C exporter."""
import argparse
from pathlib import Path
import re


STARTUP_API = ('begin_boot_screen', 'boot_screen_status', 'update_boot_progress',
               'finish_boot_screen', 'begin_startup', 'startup_status',
               'stop_application_startup', 'stop_startup', 'start_keyboard')


def startup_source(startup: Path) -> str:
    """Reject legacy adapters before they can replace the firmware startup."""
    source = Path(startup).read_text(encoding='utf-8-sig')
    missing = [name for name in STARTUP_API
               if not re.search(r'\b' + name + r'\s*\([^;{}]*\)\s*\{', source)]
    if missing:
        raise ValueError('ESP-OS generated UI startup adapter lacks the current '
                         'boot/readiness API: ' + ', '.join(missing) + '. '
                         'Use ESPOS/Keyboard/GeneratedUIStartup.cpp.')
    return source


def sdk_macros(kconfig: Path) -> list[str]:
    """Read monolithic LVGL Kconfig or the split LVGL 9.6 Kconfig tree."""
    kconfig = Path(kconfig)
    paths = sorted(path for path in kconfig.rglob('Kconfig') if path.is_file()) if kconfig.is_dir() else [kconfig]
    if not paths or not all(path.is_file() for path in paths):
        raise FileNotFoundError(f'No LVGL Kconfig files found: {kconfig}')
    names = set()
    for path in paths:
        names.update(re.findall(r'^\s*(?:menuconfig|config)\s+(LV_[A-Z0-9_]+)\s*$',
                               path.read_text(encoding='utf-8-sig'), re.M))
    if not names:
        raise ValueError(f'No LVGL configuration symbols found: {kconfig}')
    return sorted(names)


def render_adapter(startup: Path, cmake: Path, kconfig: Path) -> str:
    source = startup_source(startup)
    text = cmake.read_text(encoding='utf-8-sig')
    start = text.index('# ESPOS_GENERATED_UI_STARTUP v1')
    hook = text[start:text.index('idf_component_register(', start)]
    hook = hook.replace('# ESPOS_GENERATED_UI_STARTUP v1\n',
        '# ESPOS_GENERATED_UI_STARTUP v1\n'
        'idf_build_get_property(espos_ui_hook_build_dir BUILD_DIR)\n'
        'include("${espos_ui_hook_build_dir}/generated/espos_components.cmake")\n', 1)
    definitions = text[text.index('# ESPOS_GENERATED_UI_DEFINITIONS v1'):]
    values = [('StartupSource', source),
              ('StartupHook', hook), ('DefinitionsHook', definitions)]
    lines = ['#pragma once', '#include <set>', '#include <string>', 'namespace ESPOSAdapterResources {']
    for name, value in values:
        if ')ESPOS_RESOURCE"' in value:
            raise ValueError('Adapter resource delimiter occurs in source')
        lines += ['inline const char* ' + name + '() { return R"ESPOS_RESOURCE(' + value + ')ESPOS_RESOURCE"; }']
    lines += ['inline bool HasSDKMacro(const std::string& macro) { static const std::set<std::string> names = {']
    lines += ['"' + name + '",' for name in sdk_macros(kconfig)]
    lines += ['}; return names.count(macro) != 0; }', '}']
    return '\n'.join(lines) + '\n'


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('startup', type=Path)
    parser.add_argument('cmake', type=Path)
    parser.add_argument('kconfig', type=Path, help='LVGL Kconfig file or LVGL source directory')
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    result = render_adapter(args.startup, args.cmake, args.kconfig)
    args.destination.parent.mkdir(parents=True, exist_ok=True)
    if not args.destination.exists() or args.destination.read_text(encoding='utf-8') != result:
        args.destination.write_text(result, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
