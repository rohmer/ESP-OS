"""Prepare the independent GitHub UI Creator checkout used by ESP-OS builds."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit


class SourceError(RuntimeError):
    """The source cannot be updated without replacing local work."""


def git(directory, *arguments):
    environment = dict(os.environ, GIT_TERMINAL_PROMPT='0')
    for name in ('GIT_DIR', 'GIT_WORK_TREE', 'GIT_COMMON_DIR', 'GIT_INDEX_FILE',
                 'GIT_OBJECT_DIRECTORY', 'GIT_ALTERNATE_OBJECT_DIRECTORIES'):
        environment.pop(name, None)
    result = subprocess.run(
        ['git', '-c', 'core.hooksPath=' + os.devnull, '-c', 'core.fsmonitor=false',
         '-c', 'protocol.ext.allow=never', *map(str, arguments)],
        cwd=directory, env=environment, capture_output=True, text=True,
        encoding='utf-8', errors='replace')
    if result.returncode:
        detail = (result.stderr or result.stdout).strip()
        raise SourceError('Git ' + str(arguments[0]) + ' failed: ' + detail)
    # Do not strip path whitespace: diff -z must preserve names such as " file".
    return result.stdout.rstrip('\r\n')


def redirected(path):
    """Reject symlinks/junctions while permitting OneDrive cloud placeholders."""
    if path.is_symlink():
        return True
    try:
        # Windows name-surrogate reparse tags include symlinks and mount points.
        # Cloud tags are not name surrogates and do not redirect path ownership.
        return bool(getattr(path.lstat(), 'st_reparse_tag', 0) & 0x20000000)
    except FileNotFoundError:
        return False


def checkout_path(firmware_root, relative):
    root = Path(firmware_root).resolve(strict=True)
    if not root.is_dir():
        raise SourceError('The firmware root must be an existing directory')
    path = Path(relative)
    # Treat Windows drive/UNC paths as rooted even when running tests on Unix.
    if (not str(relative) or path.is_absolute() or path.anchor or ':' in str(relative)
            or str(relative).startswith(('\\', '/'))
            or any(part in ('.', '..', '.git') for part in re.split(r'[/\\]', str(relative)))):
        raise SourceError('Checkout directory must stay within the firmware root')
    destination = root
    for part in re.split(r'[/\\]', str(relative)):
        if not part:
            raise SourceError('Checkout directory contains an empty path component')
        destination /= part
        if redirected(destination):
            raise SourceError('Checkout path redirects through a symlink or junction: ' + str(destination))
        if destination.exists() and not destination.is_dir():
            raise SourceError('Checkout path is not a directory: ' + str(destination))
    resolved = destination.resolve()
    if resolved == root or not resolved.is_relative_to(root):
        raise SourceError('Checkout directory escaped the firmware root')
    return root, destination


def repository_identity(repository):
    value = str(repository).rstrip('/')
    parsed = urlsplit(value)
    if parsed.scheme:
        return value.removesuffix('.git')
    return str(Path(value).resolve())


def inspect_checkout(checkout, repository, branch):
    administration = checkout / '.git'
    if not administration.is_dir() or redirected(administration):
        raise SourceError('Expected an independent Git checkout at ' + str(checkout))
    if Path(git(checkout, 'rev-parse', '--show-toplevel')).resolve() != checkout.resolve():
        raise SourceError('Git checkout root does not match the owned source directory')
    if Path(git(checkout, 'rev-parse', '--absolute-git-dir')).resolve() != administration.resolve():
        raise SourceError('Git administration directory is outside the owned checkout')
    if repository_identity(git(checkout, 'remote', 'get-url', 'origin')) != repository_identity(repository):
        raise SourceError('The source checkout origin does not match upstream.json')
    if git(checkout, 'symbolic-ref', '--short', 'HEAD') != branch:
        raise SourceError('The source checkout is not on the configured branch: ' + branch)
    if git(checkout, 'status', '--porcelain=v1', '--untracked-files=all'):
        raise SourceError('The source checkout has local changes or untracked files; preserve or commit them before updating')
    remote = 'refs/remotes/origin/' + branch
    ahead, behind = map(int, git(checkout, 'rev-list', '--left-right', '--count', 'HEAD...' + remote).split())
    if ahead:
        raise SourceError('The source checkout has local or divergent commits; a fast-forward update cannot replace them')
    return remote, behind


def protect_ignored_files(checkout, remote):
    # Git normally permits an incoming tracked file to overwrite an ignored
    # local file. Preserve those files too, without rejecting harmless caches.
    # Treat renames as delete/add pairs too: their destinations can collide
    # with ignored local files just like newly introduced tracked paths.
    added = git(checkout, 'diff', '--no-renames', '--name-only', '--diff-filter=A', '-z', 'HEAD', remote)
    for relative in added.split('\0'):
        if not relative:
            continue
        current = checkout
        components = Path(relative).parts
        for index, part in enumerate(components):
            current /= part
            if redirected(current):
                raise SourceError('An incoming source path redirects outside its checkout: ' + relative)
            if current.exists() and (index == len(components) - 1 or not current.is_dir()):
                raise SourceError('An incoming source path would replace an ignored local file: ' + relative)


def remove_staging(staging, parent, prefix):
    if not staging.exists():
        return
    if (redirected(staging) or staging.parent.resolve() != parent.resolve()
            or not staging.name.startswith(prefix)):
        raise SourceError('Refusing to clean an unowned clone staging directory')

    def writable(function, filename, error):
        os.chmod(filename, stat.S_IWRITE | stat.S_IREAD)
        function(filename)
    shutil.rmtree(staging, onerror=writable)


def prepare_source(firmware_root, repository, branch, checkout_directory='third_party/LVGL_UI_Creator', update=True):
    root, checkout = checkout_path(firmware_root, checkout_directory)
    if not branch or branch.startswith('-'):
        raise SourceError('A valid upstream branch is required')
    git(root, 'check-ref-format', 'refs/heads/' + branch)
    if not checkout.exists():
        if not update:
            raise SourceError('The source checkout is missing; run an online build before using --offline')
        checkout.parent.mkdir(parents=True, exist_ok=True)
        # Never publish a partial network clone or overwrite an existing tree.
        prefix = '.' + checkout.name + '-source-'
        staging = Path(tempfile.mkdtemp(prefix=prefix, dir=checkout.parent))
        pending = staging / 'checkout'
        try:
            git(root, '-c', 'core.autocrlf=false', 'clone', '--single-branch', '--branch', branch,
                '--no-hardlinks', repository, pending)
            inspect_checkout(pending, repository, branch)
            if checkout.exists():
                raise SourceError('The checkout destination appeared while cloning; existing files were preserved')
            pending.rename(checkout)
        finally:
            remove_staging(staging, checkout.parent, prefix)
    remote, behind = inspect_checkout(checkout, repository, branch)
    if update:
        git(checkout, 'fetch', '--no-tags', 'origin', '+refs/heads/' + branch + ':' + remote)
        remote, behind = inspect_checkout(checkout, repository, branch)
        if behind:
            protect_ignored_files(checkout, remote)
            git(checkout, 'merge', '--ff-only', '--no-edit', '--no-overwrite-ignore', remote)
        inspect_checkout(checkout, repository, branch)
    return {'root': str(checkout.resolve()), 'repository': repository, 'branch': branch,
            'revision': git(checkout, 'rev-parse', 'HEAD')}


def load_configuration(path):
    config = json.loads(Path(path).read_text(encoding='utf-8-sig'))
    if not isinstance(config, dict) or config.get('format') != 1:
        raise SourceError('Unsupported UI Creator upstream configuration format')
    repository = config.get('repository', '')
    if (not isinstance(repository, str) or not isinstance(config.get('branch'), str)
            or not config['branch'] or not isinstance(config.get('checkout_directory'), str)
            or not config['checkout_directory']):
        raise SourceError('UI Creator upstream repository, branch and checkout directory must be nonempty strings')
    parsed = urlsplit(repository)
    if (parsed.scheme != 'https' or parsed.netloc != 'github.com' or parsed.query or parsed.fragment
            or not re.fullmatch(r'/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+(?:\.git)?', parsed.path)):
        raise SourceError('UI Creator upstream must be an HTTPS GitHub repository URL')
    return config


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--firmware-root', type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument('--config', type=Path, default=Path(__file__).with_name('upstream.json'))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--update', action='store_true', help='Fetch and fast-forward the configured branch (default)')
    mode.add_argument('--offline', action='store_true', help='Use only the existing clean checkout')
    arguments = parser.parse_args()
    try:
        config = load_configuration(arguments.config)
        result = prepare_source(arguments.firmware_root, config['repository'], config['branch'],
                                config['checkout_directory'], update=not arguments.offline)
    except (SourceError, OSError, ValueError, KeyError) as error:
        print('UI Creator source: ' + str(error), file=sys.stderr)
        return 1
    print(json.dumps(result))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
