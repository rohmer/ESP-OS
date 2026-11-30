"""Compile/link the real SDK branches; never flash or provision hardware."""
from pathlib import Path
import json, os, re, subprocess, sys
workspace = Path(__file__).resolve().parents[3]
settings = json.loads((workspace / 'my_espos/.vscode/settings.json').read_text())
environment = dict(os.environ)
for name, value in settings['cmake.environment'].items():
    environment[name] = re.sub(r'\$\{env:([^}]+)\}', lambda match: os.environ.get(match[1], ''), value)
environment.update(TEMP=str(workspace / '.t'), TMP=str(workspace / '.t'), PYTHONDONTWRITEBYTECODE='1')
build = workspace / 'build/services-platform-sdk'
build.mkdir(parents=True, exist_ok=True)
project = Path(__file__).parent / 'firmware'
cmake = settings['cmake.cmakePath']
commands = [
    ('configure', [cmake, '-S', project, '-B', build, '-G', 'Ninja', '-DIDF_TARGET=esp32s3',
                   '-DPYTHON=' + str(Path(environment['IDF_PYTHON_ENV_PATH']) / 'Scripts/python.exe'),
                   '-DCMAKE_MAKE_PROGRAM=C:/Espressif/tools/ninja/1.12.1/ninja.exe',
                   '-DSDKCONFIG=' + str(build / 'sdkconfig')]),
    ('build', [cmake, '--build', build, '--parallel', '4'])]
for name, command in commands:
    with (build / (name + '.log')).open('w', encoding='utf-8') as log:
        result = subprocess.run(list(map(str, command)), cwd=project, env=environment, stdout=log, stderr=subprocess.STDOUT, timeout=1500)
    print(name, result.returncode, flush=True)
    if result.returncode:
        print('\n'.join((build / (name + '.log')).read_text().splitlines()[-60:]))
        sys.exit(result.returncode)
