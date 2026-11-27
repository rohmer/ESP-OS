"""Stage the built editor and its runtime assets without copying user state."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import tempfile
import time


def inside(path, root):
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


def stage(source, build, runtime, crt=None):
    source, build = source.resolve(strict=True), build.resolve(strict=True)
    runtime = runtime.resolve()
    if runtime == source or runtime == build or inside(source, runtime):
        raise ValueError('Runtime must not replace a source/build directory')
    runtime.mkdir(parents=True, exist_ok=True)
    inventory = {}

    def copy(origin, relative):
        destination = runtime/relative
        if not inside(destination.resolve(), runtime):
            raise ValueError('Runtime path redirects: '+str(destination))
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.is_file() and destination.read_bytes() == origin.read_bytes():
            pass
        else:
            with tempfile.NamedTemporaryFile(dir=destination.parent, prefix='.stage-', delete=False) as opened:
                temporary = Path(opened.name)
            try:
                shutil.copy2(origin, temporary)
                try:
                    temporary.replace(destination)
                except PermissionError:
                    # A running editor can retain its mapped image. Preserve it
                    # under a new name so the normal launcher receives the update.
                    if destination.suffix.lower() != '.exe' or not destination.is_file():
                        raise
                    destination.rename(destination.with_name(destination.stem+'.previous-'+str(time.time_ns())+'.exe'))
                    temporary.replace(destination)
            finally:
                temporary.unlink(missing_ok=True)
        relative_path = Path(relative).as_posix()
        inventory[relative_path] = {'path':relative_path, 'bytes':destination.stat().st_size,
                                   'sha256':hashlib.sha256(destination.read_bytes()).hexdigest()}

    binaries = build/'bin'
    required = ['UICreator.exe','UICreatorCodeGen.exe','LVGLCompiler.exe','UICreatorConverter.exe','UICreatorModelGen.exe']
    for name in required:
        if not (binaries/name).is_file(): raise ValueError('Required editor executable was not built: '+name)
    for name in required + ['UICreatorViewer.exe']:
        if (binaries/name).is_file(): copy(binaries/name, name)
    for path in binaries.glob('*.dll'): copy(path, path.name)
    for name in ['project-creator','language-models','fonts','integrations']:
        directory = binaries/name
        if not directory.is_dir(): raise ValueError('Missing editor runtime assets: '+name)
        for path in directory.rglob('*'):
            if path.is_file() and '__pycache__' not in path.parts:
                copy(path, path.relative_to(binaries))
    notices = source/'ESPOSBundle/licenses'
    for path in notices.rglob('*'):
        if path.is_file(): copy(path, Path('licenses')/path.relative_to(notices))
    copy(source/'LICENSE', 'licenses/LVGL_UI_Creator-LICENSE')
    copy(source/'Packaging/THIRD_PARTY_NOTICES.md', 'licenses/THIRD_PARTY_NOTICES.md')
    if crt:
        for path in crt.resolve(strict=True).glob('*.dll'): copy(path, path.name)
    (runtime/'runtime-manifest.json').write_text(json.dumps({'format':1,'files':[inventory[key] for key in sorted(inventory)]},indent=2)+'\n',encoding='utf-8')
    print('Staged',len(inventory),'runtime files at',runtime)


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',required=True,type=Path)
    parser.add_argument('--build',required=True,type=Path)
    parser.add_argument('--runtime',required=True,type=Path)
    parser.add_argument('--crt',type=Path)
    arguments=parser.parse_args()
    stage(arguments.source,arguments.build,arguments.runtime,arguments.crt)
