import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {traceExecutable, tracePlan, TraceRuntimeUnavailable, TraceSettings} from '../trace';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-trace-plan-'));
  t.after(async () => {
    const absolute = path.resolve(root);
    assert.equal(path.dirname(absolute), path.resolve(os.tmpdir()));
    assert.match(path.basename(absolute), /^espos-trace-plan-/);
    await fs.rm(absolute, {recursive: true, force: true});
  });
  return root;
}
async function file(root: string, relative: string): Promise<string> {
  const filename = path.join(root, relative);
  await fs.mkdir(path.dirname(filename), {recursive: true});
  await fs.writeFile(filename, 'fake executable; never run by tests');
  return filename;
}
const defaults: TraceSettings = {serialPort: '', monitorBaudRate: 115200, qemuTracePort: 45678};

test('Trace executable selection prioritizes an explicit path, then bundle, then source build', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const sourceRoot = path.join(root, 'source');
  const source = await file(sourceRoot, 'build/espos-trace/bin/ESPOSTrace.exe');
  const options = {extensionRoot, sourceRoot, platform: 'win32' as const};
  assert.equal(await traceExecutable(options), source);
  const bundled = await file(extensionRoot, 'runtime/trace/windows-x64/ESPOSTrace.exe');
  assert.equal(await traceExecutable(options), bundled);
  const explicit = await file(root, 'custom trace & tools/ESPOSTrace.exe');
  assert.equal(await traceExecutable({...options, executable: explicit}), explicit);
});

test('explicit invalid overrides fail without a generic-runtime fallback', async t => {
  const root = await fixture(t); const bundled = await file(root, 'runtime/trace/windows-x64/ESPOSTrace.exe');
  const options = {extensionRoot: root, platform: 'win32' as const};
  assert.equal(await traceExecutable(options), bundled);
  for (const executable of ['relative/ESPOSTrace.exe', path.join(root, 'missing.exe'), root, path.join(root, 'bad\ntrace.exe')]) {
    await assert.rejects(traceExecutable({...options, executable}), error => error instanceof Error && !(error instanceof TraceRuntimeUnavailable));
  }
});

test('bundled host tags select Windows x64 and macOS/Linux x64 or arm64', async t => {
  const root = await fixture(t);
  const combinations: [NodeJS.Platform, string, string][] = [
    ['win32', 'x64', 'windows-x64'], ['win32', 'arm64', 'windows-x64'],
    ['darwin', 'x64', 'macos-x64'], ['darwin', 'arm64', 'macos-arm64'],
    ['linux', 'x64', 'linux-x64'], ['linux', 'arm64', 'linux-arm64'],
  ];
  for (const [platform, arch, tag] of combinations) {
    const executable = await file(root, `runtime/trace/${tag}/${platform === 'win32' ? 'ESPOSTrace.exe' : 'ESPOSTrace'}`);
    assert.equal(await traceExecutable({extensionRoot: root, platform, arch}), executable);
  }
});

test('missing default runtimes report reinstall and setting guidance using the fallback error class', async t => {
  const root = await fixture(t);
  await assert.rejects(traceExecutable({extensionRoot: root, platform: 'win32'}), error =>
    error instanceof TraceRuntimeUnavailable && /Reinstall/.test(error.message) && /espos\.traceViewerPath/.test(error.message));
  await assert.rejects(traceExecutable({platform: 'freebsd'}), TraceRuntimeUnavailable);
});

test('source and generated projects require no SDK or metadata and use runtime assets as cwd', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension with assets');
  const executable = await file(extensionRoot, 'runtime/trace/windows-x64/ESPOSTrace.exe');
  for (const name of ['source with spaces & literal $', 'generated without metadata']) {
    const project = path.join(root, name); await fs.mkdir(project);
    const plan = await tracePlan(project, defaults, {extensionRoot, platform: 'win32'});
    assert.deepEqual(plan, {executable, cwd: path.dirname(executable), args: ['--qemu-default-port', '45678']});
    assert.deepEqual(await fs.readdir(project), [], 'planning must not create metadata, settings or SDK files');
  }
});

test('serial values are trimmed and kept as literal arguments without automatic connection', async t => {
  const root = await fixture(t); const executable = await file(root, 'viewer with spaces/ESPOSTrace.exe');
  const settings = {...defaults, serialPort: '  COM3 & literal; $()  ', monitorBaudRate: 921600, qemuTracePort: 50000};
  const plan = await tracePlan(root, settings, {executable});
  assert.deepEqual(plan.args, ['--qemu-default-port', '50000', '--serial-port', 'COM3 & literal; $()', '--baud', '921600']);
  assert.equal(plan.args.includes('--qemu-port'), false);
  assert.equal(plan.args.some(value => /--connect|auto.connect/i.test(value)), false);
  assert.deepEqual((await tracePlan(root, {...defaults, serialPort: '   '}, {executable})).args, ['--qemu-default-port', '45678']);
});

test('QEMU live connection is a separate explicit option and preserves the shared default port', async t => {
  const root = await fixture(t); const executable = await file(root, 'ESPOSTrace.exe');
  const plan = await tracePlan(root, {...defaults, serialPort: '/dev/tty USB0', qemuTracePort: 45679}, {executable, connectQemu: true});
  assert.deepEqual(plan.args, ['--qemu-default-port', '45679', '--serial-port', '/dev/tty USB0', '--baud', '115200', '--qemu-port', '45679']);
  assert.equal(plan.cwd, path.dirname(executable));
});

test('Trace planning rejects invalid port/baud bounds and serial control characters', async t => {
  const root = await fixture(t); const executable = await file(root, 'ESPOSTrace.exe');
  for (const qemuTracePort of [0, 65536, 45678.5, NaN, Infinity]) {
    await assert.rejects(tracePlan(root, {...defaults, qemuTracePort}, {executable}), /trace port/);
  }
  for (const monitorBaudRate of [0, 299, 4000001, 115200.5, NaN, Infinity]) {
    await assert.rejects(tracePlan(root, {...defaults, monitorBaudRate}, {executable}), /baud rate/);
  }
  for (const serialPort of ['COM3\nextra', 'COM3\r', '\tCOM3', 'COM\0', 'COM\u007f', 'COM\u0085']) {
    await assert.rejects(tracePlan(root, {...defaults, serialPort}, {executable}), /control characters/);
  }
  for (const qemuTracePort of [1, 65535]) {
    for (const monitorBaudRate of [300, 4000000]) {await assert.doesNotReject(tracePlan(root, {...defaults, qemuTracePort, monitorBaudRate}, {executable}));}
  }
});

test('Trace project root must be an existing absolute directory', async t => {
  const root = await fixture(t); const executable = await file(root, 'ESPOSTrace.exe');
  await assert.rejects(tracePlan('relative-project', defaults, {executable}), /absolute project directory/);
  await assert.rejects(tracePlan(path.join(root, 'missing'), defaults, {executable}), /does not exist/);
  await assert.rejects(tracePlan(executable, defaults, {executable}), /does not exist/);
});
