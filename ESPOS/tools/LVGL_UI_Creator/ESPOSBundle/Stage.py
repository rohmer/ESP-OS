"""Publish a complete built editor runtime without copying user state."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


REQUIRED_EXECUTABLES = (
    'UICreator.exe', 'UICreatorCodeGen.exe', 'LVGLCompiler.exe',
    'UICreatorConverter.exe', 'UICreatorModelGen.exe',
)
ASSET_DIRECTORIES = ('project-creator', 'language-models', 'fonts', 'integrations')


def inside(path, root):
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            result.update(block)
    return result.hexdigest()


def _git(source, *arguments):
    result = subprocess.run(['git', '-C', str(source), *arguments],
                            capture_output=True, text=True, check=False)
    if result.returncode:
        raise ValueError('Cannot verify editor source: ' +
                         (result.stderr.strip() or 'Git command failed'))
    return result.stdout.strip()


def source_provenance(source):
    # Snapshots live in the enclosing ESP-OS repository. Never attribute the
    # ancestor's revision to the separate editor dependency.
    if not (source / '.git').exists():
        return None
    owner = Path(_git(source, 'rev-parse', '--show-toplevel')).resolve(strict=True)
    if owner != source:
        raise ValueError('Editor source is not its own Git repository: ' + str(source))
    return {
        'repository': _git(source, 'remote', 'get-url', 'origin'),
        'branch': _git(source, 'branch', '--show-current') or None,
        'revision': _git(source, 'rev-parse', 'HEAD'),
        'dirty': bool(_git(source, 'status', '--porcelain', '--untracked-files=all')),
    }


def _temporary(parent, prefix):
    with tempfile.NamedTemporaryFile(dir=parent, prefix=prefix, delete=False) as stream:
        return Path(stream.name)


def _install(prepared, destination):
    """Replace one file, retaining a mapped Windows image under a new name."""
    try:
        prepared.replace(destination)
        return None
    except PermissionError:
        if destination.suffix.lower() not in ('.exe', '.dll') or not destination.is_file():
            raise
        retained = destination.with_name(
            destination.stem + '.previous-' + str(time.time_ns()) + destination.suffix)
        destination.rename(retained)
        try:
            prepared.replace(destination)
        except BaseException:
            retained.replace(destination)
            raise
        return retained


def stage(source, build, runtime, crt=None, *, binaries=None, bundle_root=None):
    source = Path(source).resolve(strict=True)
    build = Path(build).resolve(strict=True)
    binaries = Path(binaries).resolve(strict=True) if binaries else build / 'bin'
    bundle_root = (Path(bundle_root).resolve(strict=True) if bundle_root
                   else Path(__file__).resolve().parent)
    runtime = Path(runtime).resolve()
    provenance = source_provenance(source)
    if any(runtime == root or inside(root, runtime) for root in (source, build, binaries)):
        raise ValueError('Runtime must not replace a source/build directory')
    if inside(runtime, binaries):
        raise ValueError('Runtime must not overlap the build binary directory')
    if provenance is not None and inside(runtime, source):
        raise ValueError('Runtime must stay outside the upstream Git source checkout')
    if runtime.exists() and not runtime.is_dir():
        raise ValueError('Runtime is not a directory: ' + str(runtime))

    # Read every required input before creating/replacing runtime files. An
    # incomplete build leaves the last working runtime intact.
    planned = {}

    def include(origin, relative, allowed_root):
        origin = Path(origin)
        if not origin.is_file():
            raise ValueError('Required runtime file is missing: ' + str(origin))
        if not inside(origin.resolve(strict=True), allowed_root):
            raise ValueError('Runtime input redirects outside its source: ' + str(origin))
        relative = Path(relative)
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Runtime destination must be relative: ' + str(relative))
        destination = runtime / relative
        if not inside(destination.resolve(), runtime):
            raise ValueError('Runtime path redirects: ' + str(destination))
        for parent in (destination, *destination.parents):
            if parent == runtime.parent:
                break
            if parent.exists() and ((parent == destination and not parent.is_file()) or
                                    (parent != destination and not parent.is_dir())):
                raise ValueError('Runtime path has an incompatible type: ' + str(parent))
        name = relative.as_posix()
        planned[name] = (origin, destination, {
            'path': name, 'bytes': origin.stat().st_size, 'sha256': digest(origin),
        })

    for name in REQUIRED_EXECUTABLES:
        if not (binaries / name).is_file():
            raise ValueError('Required editor executable was not built: ' + name)
        include(binaries / name, name, binaries)
    if not (binaries / 'SDL3.dll').is_file():
        raise ValueError('Required editor runtime library was not built: SDL3.dll')
    viewer = binaries / 'UICreatorViewer.exe'
    if viewer.is_file():
        if not (binaries / 'LVGLProtobufDisplay.dll').is_file():
            raise ValueError('Required viewer runtime library was not built: LVGLProtobufDisplay.dll')
        include(viewer, viewer.name, binaries)
    for path in sorted(binaries.glob('*.dll')):
        include(path, path.name, binaries)
    adapter_description = None
    if (binaries / 'espos-adapter.json').is_file():
        adapter_description = json.loads((binaries / 'espos-adapter.json').read_text(encoding='utf-8'))
        if not isinstance(adapter_description, dict) or adapter_description.get('format') != 1:
            raise ValueError('Unsupported ESP-OS editor adapter description')
        include(binaries / 'espos-adapter.json', 'espos-adapter.json', binaries)
    for name in ASSET_DIRECTORIES:
        directory = binaries / name
        if not directory.is_dir():
            raise ValueError('Missing editor runtime assets: ' + name)
        if not inside(directory.resolve(strict=True), binaries):
            raise ValueError('Runtime asset directory redirects: ' + str(directory))
        for path in sorted(directory.rglob('*')):
            if path.is_file() and '__pycache__' not in path.parts:
                include(path, path.relative_to(binaries), binaries)
    notices = bundle_root / 'licenses'
    if not notices.is_dir():
        raise ValueError('Missing ESP-OS bundle licenses: ' + str(notices))
    notice_files = sorted(path for path in notices.rglob('*') if path.is_file())
    if not notice_files:
        raise ValueError('ESP-OS bundle licenses are empty: ' + str(notices))
    for path in notice_files:
        include(path, Path('licenses') / path.relative_to(notices), bundle_root)
    include(source / 'LICENSE', 'licenses/LVGL_UI_Creator-LICENSE', source)
    include(source / 'Packaging/THIRD_PARTY_NOTICES.md', 'licenses/THIRD_PARTY_NOTICES.md', source)
    if crt:
        crt = Path(crt).resolve(strict=True)
        if not crt.is_dir():
            raise ValueError('CRT is not a directory: ' + str(crt))
        for path in sorted(crt.glob('*.dll')):
            include(path, path.name, crt)
    manifest_path = runtime / 'runtime-manifest.json'
    if not inside(manifest_path.resolve(), runtime):
        raise ValueError('Runtime manifest redirects outside the runtime')
    if manifest_path.exists() and not manifest_path.is_file():
        raise ValueError('Runtime manifest is not a file')

    manifest = {'format': 1, 'files': [planned[key][2] for key in sorted(planned)]}
    if provenance is not None:
        manifest['upstream'] = provenance
    if adapter_description is not None:
        manifest['espos_adapter'] = adapter_description
    manifest_bytes = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')
    runtime.mkdir(parents=True, exist_ok=True)
    prepared = []
    published = []
    manifest_temporary = None
    try:
        for origin, destination, entry in planned.values():
            if (destination.is_file() and destination.stat().st_size == entry['bytes'] and
                    digest(destination) == entry['sha256']):
                continue
            destination.parent.mkdir(parents=True, exist_ok=True)
            temporary = _temporary(destination.parent, '.stage-')
            rollback = None
            try:
                shutil.copy2(origin, temporary)
                if temporary.stat().st_size != entry['bytes'] or digest(temporary) != entry['sha256']:
                    raise ValueError('Runtime input changed during staging: ' + str(origin))
                if destination.is_file():
                    rollback = _temporary(destination.parent, '.stage-rollback-')
                    shutil.copy2(destination, rollback)
                prepared.append((temporary, destination, rollback))
            except BaseException:
                temporary.unlink(missing_ok=True)
                if rollback:
                    rollback.unlink(missing_ok=True)
                raise
        for temporary, destination, rollback in prepared:
            retained = _install(temporary, destination)
            published.append((destination, rollback, retained))
        # Publish the inventory last. Identical rebuilds retain all timestamps.
        if not manifest_path.is_file() or manifest_path.read_bytes() != manifest_bytes:
            manifest_temporary = _temporary(runtime, '.stage-manifest-')
            manifest_temporary.write_bytes(manifest_bytes)
            manifest_temporary.replace(manifest_path)
    except BaseException:
        for destination, rollback, retained in reversed(published):
            if retained is not None:
                retained.replace(destination)
            elif rollback is not None:
                rollback.replace(destination)
            else:
                destination.unlink(missing_ok=True)
        raise
    finally:
        for temporary, _, rollback in prepared:
            temporary.unlink(missing_ok=True)
            if rollback:
                rollback.unlink(missing_ok=True)
        if manifest_temporary:
            manifest_temporary.unlink(missing_ok=True)
    print('Staged', len(planned), 'runtime files at', runtime)
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    parser.add_argument('--runtime', required=True, type=Path)
    parser.add_argument('--crt', type=Path)
    parser.add_argument('--binaries', type=Path, help='Configuration-specific build binary directory')
    parser.add_argument('--bundle-root', type=Path, help='ESP-OS integration directory containing licenses')
    arguments = parser.parse_args()
    stage(arguments.source, arguments.build, arguments.runtime, arguments.crt,
          binaries=arguments.binaries, bundle_root=arguments.bundle_root)
