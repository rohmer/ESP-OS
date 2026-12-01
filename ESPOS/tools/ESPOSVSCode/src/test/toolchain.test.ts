import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {inferToolsRoot, matchingInstalledToolchain} from '../toolchain';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-toolchain-'));
  t.after(async () => {
    const absolute = path.resolve(root);
    assert.equal(path.dirname(absolute), path.resolve(os.tmpdir()));
    assert.match(path.basename(absolute), /^espos-toolchain-/);
    await fs.rm(absolute, {recursive: true, force: true});
  });
  return root;
}
async function file(root: string, relative: string, contents = ''): Promise<string> {
  const filename = path.join(root, relative);
  await fs.mkdir(path.dirname(filename), {recursive: true});
  await fs.writeFile(filename, contents);
  return filename;
}
async function sdk(root: string, version: string): Promise<string> {
  const directory = path.join(root, version, 'esp-idf');
  await fs.mkdir(directory, {recursive: true});
  return directory;
}
async function python(root: string, version: string): Promise<string> {
  return file(root, `tools/python/${version}/venv/${process.platform === 'win32' ? 'Scripts/python.exe' : 'bin/python'}`);
}
async function registry(root: string, entries: unknown[], nested = false): Promise<void> {
  await file(root, nested ? 'tools/eim_idf.json' : 'eim_idf.json', JSON.stringify({idfInstalled: entries}));
}

test('inferToolsRoot recognizes Windows EIM and stock IDF Python layouts without filesystem access', () => {
  assert.equal(inferToolsRoot('C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe', 'win32'), 'C:\\Espressif');
  assert.equal(inferToolsRoot('D:\\SDK Tools\\tools\\python\\v6.1\\venv\\Scripts\\python.exe', 'win32'), 'D:\\SDK Tools');
  assert.equal(inferToolsRoot('C:\\Users\\user\\.espressif\\python_env\\idf6.1_py3.11_env\\Scripts\\python.exe', 'win32'), 'C:\\Users\\user\\.espressif');
  assert.equal(inferToolsRoot('C:/SDK/tools/python/v6.1.1/venv/Scripts/python.exe', 'win32'), 'C:\\SDK');
});

test('inferToolsRoot recognizes POSIX EIM and stock layouts, preserving a literal home shorthand', () => {
  assert.equal(inferToolsRoot('/opt/esp/tools/python/v6.1.1/venv/bin/python', 'linux'), '/opt/esp');
  assert.equal(inferToolsRoot('/home/user/.espressif/python_env/idf6.1_py3.11_env/bin/python', 'linux'), '/home/user/.espressif');
  assert.equal(inferToolsRoot('~/.espressif/python_env/idf6.1_py3.11_env/bin/python3', 'linux'), '~/.espressif');
  assert.equal(inferToolsRoot('/Users/user/.espressif/python_env/idf6.1_py3.11_env/bin/python3.11', 'darwin'), '/Users/user/.espressif');
  for (const value of ['', '/usr/bin/python3', '/tmp/venv/bin/python', '/tmp/tools/python/v6.1.1/bin/python', '/tmp/tools/python/v6.1.1/venv/bin/not-python', '/tmp/py\0thon']) {
    assert.equal(inferToolsRoot(value, 'linux'), '', value);
  }
});

test('exact SDK matching selects its own Python when adjacent SDK patch versions coexist', async t => {
  const root = await fixture(t);
  const older = await sdk(root, 'v6.1'); const selected = await sdk(root, 'v6.1.1');
  const tools = path.join(root, 'Espressif');
  const olderPython = await python(tools, 'v6.1'); const selectedPython = await python(tools, 'v6.1.1');
  const marker = path.join(root, 'activation-must-not-run');
  await registry(tools, [
    {path: older, python: olderPython, idfToolsPath: path.join(tools, 'tools'), status: 'finished'},
    {path: selected, python: selectedPython, idfToolsPath: path.join(tools, 'tools'), status: 'finished', activationScript: `write ${marker}`},
  ]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [tools], {}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
  assert.equal(await fs.stat(marker).then(() => true, () => false), false);
  assert.deepEqual(await matchingInstalledToolchain(older, [tools], {}), {idfPath: older, pythonPath: olderPython, toolsPath: tools});
});

test('resolver skips incomplete, malformed and stale entries before accepting a finished match', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const tools = path.join(root, 'tools-root'); const selectedPython = await python(tools, 'v6.1.1');
  const badRegistry = path.join(root, 'malformed-registry');
  await file(badRegistry, 'eim_idf.json', '{"idfInstalled": [broken');
  await registry(tools, [null, false, {},
    {path: selected, python: selectedPython, status: 'installing'},
    {path: selected, python: selectedPython, status: 'failed'},
    {path: selected, python: path.join(tools, 'missing-python.exe'), status: 'finished'},
    {path: selected, python: path.dirname(selectedPython), status: 'finished'},
    {path: selected, python: selectedPython, status: 'finished'},
  ]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [badRegistry, tools], {}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
});

test('older EIM entries without status and nested registry locations remain supported', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const tools = path.join(root, 'legacy'); const selectedPython = await python(tools, 'v6.1.1');
  await registry(tools, [{path: selected, python: selectedPython}], true);
  assert.deepEqual(await matchingInstalledToolchain(selected, [tools], {}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
  assert.deepEqual(await matchingInstalledToolchain(selected, [path.join(tools, 'tools')], {}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
});

test('environment tools root and user .espressif registries are searched without recursive scanning', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const tools = path.join(root, 'environment'); const selectedPython = await python(tools, 'v6.1.1');
  await registry(tools, [{path: selected, python: selectedPython, status: 'finished'}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [], {IDF_TOOLS_PATH: tools}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
  const user = path.join(root, 'user'); const userTools = path.join(user, '.espressif');
  const userPython = await file(userTools, `python_env/idf6.1_py3.11_env/${process.platform === 'win32' ? 'Scripts/python.exe' : 'bin/python'}`);
  await registry(userTools, [{path: selected, python: userPython}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [], {USERPROFILE: user}), {idfPath: selected, pythonPath: userPython, toolsPath: userTools});
  const unrelated = path.join(root, 'unrelated');
  await registry(path.join(unrelated, 'deep', 'hidden'), [{path: selected, python: selectedPython}]);
  assert.equal(await matchingInstalledToolchain(selected, [unrelated], {}), undefined, 'a registry in an arbitrary descendant is never discovered');
});

test('canonical SDK identity handles normalized paths and Windows case differences', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const tools = path.join(root, 'installation'); const selectedPython = await python(tools, 'v6.1.1');
  const spelling = process.platform === 'win32' ? selected.toUpperCase() : path.join(selected, '..', 'esp-idf');
  await registry(tools, [{path: spelling, python: selectedPython}]);
  const result = await matchingInstalledToolchain(path.join(selected, '.'), [tools], {});
  assert.equal(result?.pythonPath, selectedPython);
  assert.equal(result?.toolsPath, tools);
});

test('Windows default installer root is derived from SystemDrive', {skip: process.platform !== 'win32'}, async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const tools = path.join(root, 'Espressif'); const selectedPython = await python(tools, 'v6.1.1');
  await registry(tools, [{path: selected, python: selectedPython, status: 'finished'}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [], {SystemDrive: root}), {idfPath: selected, pythonPath: selectedPython, toolsPath: tools});
});

test('caller-provided roots take priority over environment matches for the same SDK', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const explicit = path.join(root, 'explicit'); const environment = path.join(root, 'environment');
  const explicitPython = await python(explicit, 'v6.1.1'); const environmentPython = await python(environment, 'v6.1.1');
  await registry(explicit, [{path: selected, python: explicitPython}]);
  await registry(environment, [{path: selected, python: environmentPython}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [explicit], {IDF_TOOLS_PATH: environment}),
    {idfPath: selected, pythonPath: explicitPython, toolsPath: explicit});
});

test('custom Python layouts use verified registry tools paths with flat EIM normalization', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'sdk');
  const customPython = await file(root, 'custom-python/python.exe');
  const installation = path.join(root, 'installation');
  await fs.mkdir(path.join(installation, 'tools'), {recursive: true});
  await registry(installation, [{path: selected, python: customPython, idfToolsPath: path.join(installation, 'tools')}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [installation], {}), {idfPath: selected, pythonPath: customPython, toolsPath: installation});
  // A genuine stock tools root named "tools" contains its own tools/ child.
  const stock = path.join(root, 'stock', 'tools');
  await fs.mkdir(path.join(stock, 'tools'), {recursive: true});
  await registry(stock, [{path: selected, python: customPython, idfToolsPath: stock}]);
  assert.deepEqual(await matchingInstalledToolchain(selected, [stock], {}), {idfPath: selected, pythonPath: customPython, toolsPath: stock});
});

test('missing SDKs, unrelated installations and unresolvable tools roots produce no arbitrary fallback', async t => {
  const root = await fixture(t); const selected = await sdk(root, 'selected'); const other = await sdk(root, 'other');
  const tools = path.join(root, 'installation'); const selectedPython = await file(root, 'custom-python/python.exe');
  await fs.mkdir(path.join(root, 'existing-parent'), {recursive: true});
  await registry(tools, [
    {path: other, python: selectedPython, idfToolsPath: tools, status: 'finished'},
    {path: selected, python: selectedPython, idfToolsPath: path.join(root, 'missing'), status: 'finished'},
    {path: selected, python: selectedPython, idfToolsPath: path.join(root, 'existing-parent', 'tools'), status: 'finished'},
    {path: selected, python: selectedPython},
    {path: 'relative-sdk', python: selectedPython, idfToolsPath: tools},
  ]);
  assert.equal(await matchingInstalledToolchain(selected, [tools], {}), undefined);
  assert.equal(await matchingInstalledToolchain(path.join(root, 'missing-sdk'), [tools], {}), undefined);
});
