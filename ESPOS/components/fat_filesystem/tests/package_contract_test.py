"""Audit the ESP-IDF-native FAT component and its owned documentation."""
import json
from pathlib import Path
import re

component=Path(__file__).resolve().parents[1]
firmware=component.parents[1]
spec=json.loads((component/'SPECIFICATION.json').read_text())
assert spec['desktop_backend'] is False and spec['vendored_sources']==[]
assert spec['owned_dynamic_allocation'] is False
for header in ('FatFilesystem.h','fat_filesystem/Volume.h'):
    assert (component/'include'/header).is_file(),header
cmake=(component/'CMakeLists.txt').read_text()
assert 'idf_component_register' in cmake and 'REQUIRES fatfs' in cmake
assert 'FATAL_ERROR' in cmake and 'ESP-IDF' in cmake
docs=[component/'README.md',component/'tests/README.md',component/'tests/VALIDATION.md',firmware/'docs/fat-filesystem.md']
for path in (firmware/'examples/fat_filesystem').rglob('README.md'):
    if not any(part in ('build','managed_components','__pycache__') for part in path.parts):docs.append(path)
links=0
for path in docs:
    assert path.is_file(),path
    for target in re.findall(r'\]\(([^)]+)\)',path.read_text(encoding='utf-8')):
        if '://' in target or target.startswith('#'):continue
        assert (path.parent/target.split('#',1)[0]).resolve().exists(),(path,target)
        links+=1
assert (component/'LICENSE.md').is_file()
print(f'FAT_FILESYSTEM_PACKAGE_OK sdk_native=1 headers=2 documents={len(docs)} links={links}')
