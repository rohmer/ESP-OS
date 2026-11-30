"""Embed the ESP-OS Grasp-aware device loader and canonical keyboard headers.

The editor and its code generators build from the GitHub checkout. The firmware
loader remains an ESP-OS deployment adapter so its JSON ownership uses Grasp.
AdvancedKeyboard implementation sources are never copied into this resource set:
generated firmware links ESP-OS's pinned AdvancedKeyboard IDF component instead.
"""
import argparse
from pathlib import Path


def runtime_resources(root: Path, runtime_source: Path | None = None) -> dict[str, str]:
    """Collect deployment resources without reading historical keyboard copies."""
    root = Path(root)
    runtime_source = Path(runtime_source) if runtime_source else Path(__file__).resolve().parents[1]
    files: dict[str, Path] = {}
    for name in ('Runtime/common', 'Runtime/include', 'Runtime/compat', 'LVSerial/Serialization',
                 'LVSerial/Device', 'LVSerial/Proto'):
        directory = runtime_source / name
        if not directory.is_dir():
            raise FileNotFoundError(f'Missing ESP-OS firmware adapter directory: {directory}')
        for path in sorted(directory.rglob('*')):
            if not path.is_file() or (path.suffix not in ('.c', '.cpp', '.h', '.hpp', '.inc', '.inl') and
                                      path.name not in ('ScalingInputCompat.py', 'ScalingInputCompat.cmake')):
                continue
            if path.name in ('Xml.cpp', 'PNGToArray.cpp', 'lodepng.cpp'):
                continue
            files['runtime/' + path.relative_to(runtime_source).as_posix()] = path
    # Match the Grasp-aware firmware serializers; host interfaces come from Git.
    files['runtime/CodeGeneration/Targets/Target.h'] = runtime_source / 'CodeGeneration/Targets/Target.h'
    files['runtime/ImgLib/stb_image.h'] = root / 'ImgLib/stb_image.h'
    keyboard = root / '3rdParty/AdvancedKeyboard'
    # Keep deployment-relative include paths, using only canonical package headers.
    prefix = 'runtime/LVSerial/Widgets/AdvancedKeyboard/'
    for name in ('lv_advanced_keyboard.h', 'lv_advanced_keyboard_prediction.h', 'lv_textarea_input_mode.h'):
        if not (keyboard / 'include' / name).is_file():
            raise FileNotFoundError(f'Missing canonical AdvancedKeyboard header: {keyboard / "include" / name}')
    for path in sorted((keyboard / 'include').rglob('*')):
        if path.is_file() and path.suffix in ('.h', '.hpp'):
            files[prefix + 'include/' + path.relative_to(keyboard / 'include').as_posix()] = path
    for name in ('KeyboardVisibility.h', 'PredictionStorage.h'):
        files[prefix + name] = keyboard / 'src' / name
    for name in ('LICENSE', 'NOTICE.md'):
        files['runtime/licenses/AdvancedKeyboard/' + name] = keyboard / name
    for path in sorted((root / '3rdParty/nanopb').iterdir()):
        if path.is_file() and (path.suffix == '.h' or path.name in ('pb_common.c', 'pb_decode.c', 'pb_encode.c')):
            files['runtime/3rdParty/nanopb/' + path.name] = path
        elif path.is_file() and any(word in path.name.upper() for word in ('LICENSE', 'COPYING')):
            files['runtime/licenses/nanopb/' + path.name] = path
    files['runtime/licenses/LVGL_UI_Creator_LICENSE'] = root / 'LICENSE'
    if not (runtime_source / 'LVSerial/Serialization/Json.h').is_file():
        raise FileNotFoundError('The ESP-OS firmware adapter must provide Serialization/Json.h for Grasp')
    return {name: path.read_text(encoding='utf-8-sig') for name, path in sorted(files.items())}


def render_resources(files: dict[str, str]) -> str:
    lines = ['#pragma once', '#include <map>', '#include <string>', '#include <utility>',
             'namespace ESPOSProtobuf {', 'inline std::map<std::string,std::string> RuntimeFiles() {',
             'std::map<std::string,std::string> files; std::string data;']
    for name, source in sorted(files.items()):
        if ')ESP_PB_RESOURCE"' in source:
            raise ValueError('Resource delimiter collision: ' + name)
        lines.append('data.clear();')
        while source:
            end = min(len(source), 8000)
            if end < len(source):
                boundary = source.rfind('\n', 0, end)
                if boundary > 0:
                    end = boundary + 1
            part, source = source[:end], source[end:]
            lines.append('data += R"ESP_PB_RESOURCE(' + part + ')ESP_PB_RESOURCE";')
        lines.append('files.emplace("' + name + '",std::move(data));')
    lines += ['return files;', '}', '}']
    return '\n'.join(lines) + '\n'


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path, help='GitHub LVGL UI Creator checkout')
    parser.add_argument('destination', type=Path)
    parser.add_argument('--runtime-source', type=Path, default=Path(__file__).resolve().parents[1],
                        help='ESP-OS maintained Grasp-aware firmware deployment adapter')
    args = parser.parse_args()
    content = render_resources(runtime_resources(args.root, args.runtime_source))
    args.destination.parent.mkdir(parents=True, exist_ok=True)
    if not args.destination.exists() or args.destination.read_text(encoding='utf-8') != content:
        args.destination.write_text(content, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
