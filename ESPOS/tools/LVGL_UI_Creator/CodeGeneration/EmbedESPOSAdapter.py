"""Embed the maintained ESPOS startup adapter in the packaged C exporter."""
from pathlib import Path
import sys
import re

startup, cmake, kconfig, destination = map(Path,sys.argv[1:])
text = cmake.read_text(encoding='utf-8-sig')
start = text.index('# ESPOS_GENERATED_UI_STARTUP v1')
hook = text[start:text.index('idf_component_register(',start)]
hook = hook.replace('# ESPOS_GENERATED_UI_STARTUP v1\n',
    '# ESPOS_GENERATED_UI_STARTUP v1\n'
    'idf_build_get_property(espos_ui_hook_build_dir BUILD_DIR)\n'
    'include("${espos_ui_hook_build_dir}/generated/espos_components.cmake")\n',1)
definitions = text[text.index('# ESPOS_GENERATED_UI_DEFINITIONS v1'):]
values = [('StartupSource',startup.read_text(encoding='utf-8-sig')),
          ('StartupHook',hook),('DefinitionsHook',definitions)]
lines = ['#pragma once','#include <set>','#include <string>','namespace ESPOSAdapterResources {']
for name,value in values:
    if ')ESPOS_RESOURCE"' in value: raise ValueError('Adapter resource delimiter occurs in source')
    lines += ['inline const char* '+name+'() { return R"ESPOS_RESOURCE('+value+')ESPOS_RESOURCE"; }']
names=sorted(set(re.findall(r'^\s*(?:menuconfig|config)\s+(LV_[A-Z0-9_]+)\s*$',kconfig.read_text(encoding='utf-8-sig'),re.M)))
lines += ['inline bool HasSDKMacro(const std::string& macro) { static const std::set<std::string> names = {']
lines += ['"'+name+'",' for name in names]
lines += ['}; return names.count(macro) != 0; }','}']
result='\n'.join(lines)+'\n'
destination.parent.mkdir(parents=True,exist_ok=True)
if not destination.exists() or destination.read_text(encoding='utf-8') != result:
    destination.write_text(result,encoding='utf-8',newline='\n')
