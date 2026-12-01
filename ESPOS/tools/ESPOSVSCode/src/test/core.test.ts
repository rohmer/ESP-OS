import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, { TestContext } from 'node:test';
import {
    choosePython, creatorArguments, creatorExecutable, defaultSettings, EspProject,
    expandPath, findSourceRoot, firmwareSource, jsonObject, NativeAction,
    optionalJson, projectKey, readProject, runnerArguments,
} from '../core';

async function fixture(t: TestContext): Promise<string> {
    const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-vscode-core-'));
    t.after(async () => {
        const resolved = path.resolve(root);
        assert.equal(path.dirname(resolved), path.resolve(os.tmpdir()));
        assert.match(path.basename(resolved), /^espos-vscode-core-/);
        await fs.rm(resolved, { recursive: true, force: true });
    });
    return root;
}

async function write(root: string, relative: string, contents = ''): Promise<string> {
    const file = path.join(root, relative);
    await fs.mkdir(path.dirname(file), { recursive: true });
    await fs.writeFile(file, contents);
    return file;
}

async function projectFiles(root: string, yaml = 'espos:\n  name: test_project\n  profile: full\n'): Promise<void> {
    await write(root, 'espos.yaml', yaml);
    await write(root, 'CMakeLists.txt', 'cmake_minimum_required(VERSION 3.24)\n');
}

function projectAt(root: string, generated = true): EspProject {
    return { root, config: path.join(root, 'espos.yaml'), name: 'test_project', profile: 'full', target: 'esp32s3',
        generated, libraries: [], lvgl: false, wifi: true };
}

test('readProject recognizes YAML identity, explicit enabled libraries and generated target', async t => {
    const root = await fixture(t);
    await projectFiles(root, `espos:
  name: sample_project
  profile: minimal
wifi:
  enabled: false
lvgl:
  enabled: true
libraries:
  vault: true
  grasp: true
  mqtt: false
`);
    await write(root, 'project.json', JSON.stringify({ target: 'esp32c6' }));
    await write(root, 'CMakePresets.json', `{
      // Preset target takes priority over creator metadata.
      "configurePresets": [{"name":"espos", "cacheVariables":{"IDF_TARGET":{"type":"STRING","value":"esp32s3"}}}],
    }`);
    const value = await readProject(root);
    assert.deepEqual(value, { ...projectAt(root), name: 'sample_project', profile: 'minimal', wifi: false,
        lvgl: true, libraries: ['grasp', 'vault'], trace: false, traceStream: false });
    assert.deepEqual(await readProject(path.join(root, 'espos.yaml')), value);
});

test('readProject handles absent presets and effective default profile/Wi-Fi', async t => {
    const root = await fixture(t);
    await projectFiles(root, 'espos:\n  name: default_project\n');
    let value = await readProject(root);
    assert.equal(value.generated, false);
    assert.equal(value.profile, 'full');
    assert.equal(value.target, '');
    assert.equal(value.wifi, true, 'native Full profile enables Wi-Fi unless disabled explicitly');
    await write(root, 'project.json', '{"target":"esp32p4"}');
    value = await readProject(root);
    assert.equal(value.target, 'esp32p4');
    await write(root, 'espos.yaml', 'espos:\n  name: minimal_project\n  profile: minimal\n');
    assert.equal((await readProject(root)).wifi, false);
});

test('readProject exposes recorder and console-stream flags for automatic QEMU tracing', async t => {
    const root = await fixture(t);
    await projectFiles(root, 'espos:\n  name: trace_project\ntrace:\n  enabled: true\n  stream: true\n');
    let project = await readProject(root);
    assert.equal(project.trace, true);
    assert.equal(project.traceStream, true);
    await projectFiles(root, 'espos:\n  name: trace_project\ntrace:\n  enabled: true\n  stream: false\n');
    project = await readProject(root);
    assert.equal(project.trace, true);
    assert.equal(project.traceStream, false);
});

test('readProject rejects missing IDF projects, duplicate keys and malformed documents', async t => {
    const root = await fixture(t);
    await assert.rejects(readProject(root), /CMakeLists\.txt/);
    await projectFiles(root, 'espos:\n  name: duplicate\n  name: duplicate_again\n');
    await assert.rejects(readProject(root), /invalid YAML/);
    await write(root, 'espos.yaml', 'espos: [unterminated');
    await assert.rejects(readProject(root), /invalid YAML/);
    await write(root, 'espos.yaml', 'wifi:\n  enabled: true\n');
    await assert.rejects(readProject(root), /espos section/);
    await write(root, 'espos.yaml', 'espos:\n  name: valid\n');
    await write(root, 'CMakePresets.json', '{"configurePresets": [}');
    await assert.rejects(readProject(root), /CMakePresets\.json/);
});

test('JSONC keeps URL strings and comments but refuses malformed or non-object data', async t => {
    const value = jsonObject(' { // comment\n "url": "https://example.net/a//b", "count": 2, } ', 'settings.json');
    assert.deepEqual(value, { url: 'https://example.net/a//b', count: 2 });
    assert.throws(() => jsonObject('{"url": "https://example.net", broken}', 'settings.json'), /settings\.json/);
    for (const text of ['null', '[]', 'true', '"string"']) {
        assert.throws(() => jsonObject(text, 'settings.json'), /JSON object/);
    }
    const root = await fixture(t);
    assert.deepEqual(await optionalJson(path.join(root, 'missing.json')), {});
    await write(root, 'bad.json', '{"unfinished":');
    await assert.rejects(optionalJson(path.join(root, 'bad.json')), /bad\.json/);
});

test('source discovery accepts inner and outer checkouts and searches project ancestors', async t => {
    const root = await fixture(t);
    const source = path.join(root, 'ESPOS');
    await write(source, 'tools/python/espos_config.py');
    assert.equal(await firmwareSource(root), undefined, 'a validator alone does not identify a complete source tree');
    await write(source, 'tools/ESPOSProjectCreator/CMakeLists.txt');
    assert.equal(await firmwareSource(root), source);
    assert.equal(await firmwareSource(source), source);
    const project = path.join(root, 'projects', 'demo', 'subfolder');
    await fs.mkdir(project, { recursive: true });
    assert.equal(await findSourceRoot(['', path.join(root, 'unrelated'), project]), source);
    // TEMP may itself live below a real checkout. Keep this missing candidate
    // beyond the bounded ancestor search so that fixture remains unrelated.
    const absent = path.join(root, 'not-a-source', 'one', 'two', 'three', 'four', 'five');
    assert.equal(await findSourceRoot([absent]), undefined);
});

test('path expansion preserves literal spaces/metacharacters and only supports declared macros', async t => {
    const root = await fixture(t);
    assert.equal(expandPath('${workspaceFolder}/SDK with spaces & symbols', root, {}), path.join(root, 'SDK with spaces & symbols'));
    assert.equal(expandPath('${env:SDK}/tools', root, { SDK: 'a folder;literal' }), path.join(root, 'a folder;literal', 'tools'));
    assert.equal(expandPath('~/sdk', root, { USERPROFILE: root }), path.join(root, 'sdk'));
    assert.equal(expandPath('', root, {}), '');
    assert.throws(() => expandPath('${env:UNSET}/sdk', root, {}), /UNSET.*not set/);
    assert.throws(() => expandPath('${command:runSomething}', root, {}), /Unsupported variable/);
    assert.throws(() => expandPath('${config:idf.path}', root, {}), /Unsupported variable/);
    assert.equal(projectKey(path.join(root, '..', path.basename(root))), projectKey(root));
});

test('Project Creator discovery prefers the compatible stable build and honors explicit paths', async t => {
    const root = await fixture(t);
    const normal = await write(root, 'build/project-creator/bin/ESPOSProjectCreator.exe');
    assert.equal(await creatorExecutable(root, '', root, 'win32'), normal);
    const preferred = await write(root, 'build/project-creator-vscode/bin/Release/ESPOSProjectCreator.exe');
    assert.equal(await creatorExecutable(root, '', root, 'win32'), preferred);
    const override = await write(root, 'custom tools & extras/Creator.exe');
    assert.equal(await creatorExecutable(root, '${workspaceFolder}/custom tools & extras/Creator.exe', root, 'win32'), override);
    await assert.rejects(creatorExecutable(root, 'missing.exe', root, 'win32'), /not found/);
    assert.equal(await creatorExecutable(undefined, '', root, 'win32'), undefined);
    const posix = await write(root, 'build/project-creator-vscode/bin/ESPOSProjectCreator');
    assert.equal(await creatorExecutable(root, '', root, 'linux'), posix);
});

test('Python resolution prioritizes explicit settings then platform-specific project settings', async t => {
    const root = await fixture(t);
    const project = projectAt(root);
    await write(root, '.vscode/settings.json', JSON.stringify({
        'idf.pythonBinPathWin': '${workspaceFolder}/Windows Python/python.exe',
        'idf.pythonBinPath': '${workspaceFolder}/Unix Python/python3',
    }));
    assert.equal(await choosePython({ ...defaultSettings, pythonPath: '${workspaceFolder}/Chosen/python.exe' }, project, root, 'win32', {}),
        path.join(root, 'Chosen', 'python.exe'));
    assert.equal(await choosePython(defaultSettings, project, root, 'win32', {}), path.join(root, 'Windows Python', 'python.exe'));
    assert.equal(await choosePython(defaultSettings, project, root, 'linux', {}), path.join(root, 'Unix Python', 'python3'));
});

test('Python resolution finds generated virtual environments before environment fallback', async t => {
    const root = await fixture(t);
    const project = projectAt(root);
    const windows = await write(root, 'SDK Venv/Scripts/python.exe');
    const unix = await write(root, 'SDK Venv/bin/python3');
    const fallback = await write(root, 'Environment Venv/Scripts/python.exe');
    await write(root, '.vscode/settings.json', JSON.stringify({ 'cmake.environment': { IDF_PYTHON_ENV_PATH: '${workspaceFolder}/SDK Venv' } }));
    assert.equal(await choosePython(defaultSettings, project, root, 'win32', { IDF_PYTHON_ENV_PATH: path.dirname(path.dirname(fallback)) }), windows);
    assert.equal(await choosePython(defaultSettings, project, root, 'linux', {}), unix);
    assert.equal(await choosePython(defaultSettings, undefined, root, 'win32', { IDF_PYTHON_ENV_PATH: path.dirname(path.dirname(fallback)) }), fallback);
    assert.equal(await choosePython(defaultSettings, undefined, root, 'win32', {}), 'python');
    assert.equal(await choosePython(defaultSettings, undefined, root, 'linux', {}), 'python3');
});

test('runner argv keeps project, SDK and port strings as individual arguments', async t => {
    const root = await fixture(t);
    const project = projectAt(path.join(root, 'project spaces & symbols'));
    const runner = path.join(root, 'runner files', 'espos_runner.py');
    const settings = { ...defaultSettings, idfPath: '${workspaceFolder}/SDK & tools',
        pythonPath: '${workspaceFolder}/Python venv/python.exe', toolsPath: '${workspaceFolder}/tool cache',
        serialPort: 'COM3; echo not-a-shell', monitorBaudRate: 115200, flashBaudRate: 921600,
        qemuTracePort: 50000 };
    const source = path.join(root, 'source code');
    const creator = path.join(root, 'desktop tools', 'creator.exe');
    const args = runnerArguments('flash', project, settings, runner, source, creator, root);
    assert.deepEqual(args, ['-B', runner, '--project', project.root, '--action', 'flash', '--baud', '921600',
        '--trace-port', '50000', '--idf-path', path.join(root, 'SDK & tools'),
        '--python', path.join(root, 'Python venv', 'python.exe'), '--tools-path', path.join(root, 'tool cache'),
        '--port', settings.serialPort, '--source-root', source, '--creator', creator]);
    assert.equal(args.includes('--build-dir'), false, 'an empty override lets the native runner honor the preset binaryDir');
    const monitor = runnerArguments('monitor', project, settings, runner);
    assert.equal(monitor[monitor.indexOf('--baud') + 1], '115200');
    const custom = runnerArguments('build', project, { ...settings, buildDirectory: 'build with spaces' }, runner);
    assert.equal(custom[custom.indexOf('--build-dir') + 1], 'build with spaces');
});

test('runner rejects invalid actions, serial omissions, baud rates and trace ports', async t => {
    const root = await fixture(t);
    const project = projectAt(root);
    assert.throws(() => runnerArguments('upload' as NativeAction, project, defaultSettings, 'runner.py'), /Unsupported/);
    for (const action of ['flash', 'monitor'] as const) {
        assert.throws(() => runnerArguments(action, project, { ...defaultSettings, serialPort: '  ' }, 'runner.py'), /serial port/);
    }
    for (const baud of [0, 299, 5000001, 115200.5, NaN]) {
        assert.throws(() => runnerArguments('monitor', project, { ...defaultSettings, serialPort: 'COM3', monitorBaudRate: baud }, 'runner.py'), /Baud rate/);
        assert.throws(() => runnerArguments('flash', project, { ...defaultSettings, serialPort: 'COM3', flashBaudRate: baud }, 'runner.py'), /Baud rate/);
    }
    for (const port of [0, 65536, 45678.5, NaN]) {
        assert.throws(() => runnerArguments('qemu', project, { ...defaultSettings, qemuTracePort: port }, 'runner.py'), /trace port/);
    }
    assert.throws(() => runnerArguments('build', project, { ...defaultSettings, idfPath: '${command:unknown}' }, 'runner.py'), /Unsupported variable/);
});

test('opening each Creator page hydrates existing settings without regenerating', async t => {
    const root = await fixture(t);
    const project = projectAt(path.join(root, 'project with spaces'));
    const source = path.join(root, 'source');
    const pages = { project: [], libraries: ['--show-libraries'], lvgl: ['--show-lvgl'],
        designer: ['--open-ui-designer'], trace: ['--show-trace'], monitor: ['--show-monitor'] } as const;
    for (const page of Object.keys(pages) as (keyof typeof pages)[]) {
        assert.deepEqual(creatorArguments(source, project, page),
            ['--source', source, '--load-project', project.root, '--no-settings', ...pages[page]]);
    }
    assert.deepEqual(creatorArguments(source), ['--source', source]);
    assert.deepEqual(creatorArguments(source, project, 'project', true),
        ['--source', source, '--load-project', project.root, '--no-settings', '--regenerate']);
});

test('Creator regeneration requires a generated project and protects source templates', async t => {
    const root = await fixture(t);
    assert.throws(() => creatorArguments(root, undefined, 'project', true), /existing generated project/);
    assert.throws(() => creatorArguments(root, projectAt(root, false)), /source project/);
    assert.throws(() => creatorArguments(root, projectAt(root, false), 'project', true), /source project/);
});
