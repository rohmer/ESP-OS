"""Embed the existing device Protobuf loader, excluding LVGL and keyboard copies."""
from pathlib import Path
import sys

root, destination = map(Path, sys.argv[1:])
files = {}
for name in ('Runtime/common', 'Runtime/include', 'Runtime/compat', 'LVSerial/Serialization',
             'LVSerial/Device', 'LVSerial/Proto'):
    for path in sorted((root/name).rglob('*')):
        if not path.is_file() or path.suffix not in ('.c','.cpp','.h','.hpp','.inc','.inl'):
            continue
        if path.name in ('Xml.cpp','PNGToArray.cpp','lodepng.cpp'):
            continue
        files['runtime/'+path.relative_to(root).as_posix()] = path
for name in ('ImgLib/stb_image.h','CodeGeneration/Targets/Target.h',
             'LVSerial/Widgets/AdvancedKeyboard/KeyboardVisibility.h',
             'LVSerial/Widgets/AdvancedKeyboard/PredictionStorage.h',
             'LVSerial/Widgets/AdvancedKeyboard/TextareaInputMode.c',
             'LVSerial/Widgets/AdvancedKeyboard/UnicodeCase.inc',
             'LVSerial/Widgets/AdvancedKeyboard/include/lv_advanced_keyboard.h',
             'LVSerial/Widgets/AdvancedKeyboard/include/lv_advanced_keyboard_prediction.h',
             'LVSerial/Widgets/AdvancedKeyboard/include/lv_textarea_input_mode.h'):
    files['runtime/'+name] = root/name
for path in sorted((root/'3rdParty/nanopb').iterdir()):
    if path.is_file() and (path.suffix=='.h' or path.name in ('pb_common.c','pb_decode.c','pb_encode.c')):
        files['runtime/3rdParty/nanopb/'+path.name] = path
    elif path.is_file() and any(word in path.name.upper() for word in ('LICENSE','COPYING')):
        files['runtime/licenses/nanopb/'+path.name] = path
files['runtime/licenses/LVGL_UI_Creator_LICENSE'] = root/'LICENSE'
lines = ['#pragma once', '#include <map>', '#include <string>', '#include <utility>',
         'namespace ESPOSProtobuf {', 'inline std::map<std::string,std::string> RuntimeFiles() {',
         'std::map<std::string,std::string> files; std::string data;']
for name,path in sorted(files.items()):
    text=path.read_text(encoding='utf-8-sig')
    if ')ESP_PB_RESOURCE"' in text: raise ValueError('Resource delimiter collision: '+name)
    lines.append('data.clear();')
    while text:
        end=min(len(text),8000)
        if end<len(text):
            boundary=text.rfind('\n',0,end)
            if boundary>0:end=boundary+1
        part,text=text[:end],text[end:]
        lines.append('data += R"ESP_PB_RESOURCE('+part+')ESP_PB_RESOURCE";')
    lines.append('files.emplace("'+name+'",std::move(data));')
lines+=['return files;', '}', '}']
content='\n'.join(lines)+'\n'
destination.parent.mkdir(parents=True,exist_ok=True)
if not destination.exists() or destination.read_text(encoding='utf-8')!=content:
    destination.write_text(content,encoding='utf-8',newline='\n')
