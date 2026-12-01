import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {qemuDebugConfiguration, qemuExecutable, qemuRuntime, QemuDebugInfo, QemuRuntimeUnavailable} from '../qemu';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-qemu-plan-'));
  t.after(async () => {
    const absolute = path.resolve(root);
    assert.equal(path.dirname(absolute), path.resolve(os.tmpdir()));
    assert.match(path.basename(absolute), /^espos-qemu-plan-/);
    await fs.rm(absolute, {recursive: true, force: true});
  });
  return root;
}
async function file(root: string, relative: string): Promise<string> {
  const filename = path.join(root, relative);
  await fs.mkdir(path.dirname(filename), {recursive: true});
  await fs.writeFile(filename, 'fixture only; never execute');
  return filename;
}
async function runtime(root: string, windows = true): Promise<string> {
  await file(root, 'share/qemu/esp32s3_rev0_rom.bin');
  return file(root, `bin/qemu-system-xtensa${windows ? '.exe' : ''}`);
}
async function debugFixture(t: TestContext): Promise<{project: string; info: QemuDebugInfo}> {
  const root = await fixture(t);
  const project = path.join(root, 'project with spaces & literal $');
  const buildDirectory = path.join(project, '.creator/qemu/build-native');
  const gdbPath = await file(root, 'selected SDK & tools/bin/xtensa-esp-elf-gdb.exe');
  const elfPath = await file(buildDirectory, 'actual-cmake-app.elf');
  return {project, info: {gdbPath, elfPath, buildDirectory, gdbPort: 3333}};
}

test('QEMU selection prefers explicit runtime, bundled runtime, then the pinned source runtime', async t => {
  const root = await fixture(t);
  const sourceRoot = path.join(root, 'source'); const extensionRoot = path.join(root, 'extension');
  const source = await runtime(path.join(sourceRoot, 'tools/qemu/windows-x64/qemu'));
  const options = {sourceRoot, extensionRoot, platform: 'win32' as const, arch: 'x64'};
  assert.equal(await qemuExecutable(options), source);
  const bundled = await runtime(path.join(extensionRoot, 'runtime/qemu/windows-x64/qemu'));
  assert.equal(await qemuExecutable(options), bundled);
  const explicit = await runtime(path.join(root, 'custom tools & package'));
  assert.deepEqual(await qemuRuntime({...options, executable: explicit}), {
    executable: explicit, dataDirectory: path.join(root, 'custom tools & package/share/qemu'),
  });
});

test('QEMU explicit mistakes never fall back to a complete installed package', async t => {
  const root = await fixture(t);
  await runtime(path.join(root, 'runtime/qemu/windows-x64/qemu'));
  for (const executable of ['relative.exe', path.join(root, 'missing.exe'), root, path.join(root, 'bad\nqemu.exe')]) {
    await assert.rejects(qemuRuntime({extensionRoot: root, platform: 'win32', arch: 'x64', executable}), error =>
      error instanceof Error && !(error instanceof QemuRuntimeUnavailable));
  }
  const incomplete = await file(root, 'incomplete/bin/qemu-system-xtensa.exe');
  await assert.rejects(qemuRuntime({extensionRoot: root, executable: incomplete}), /esp32s3_rev0_rom\.bin/);
});

test('an incomplete selected bundle reports missing ROM data instead of selecting a different source emulator', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const sourceRoot = path.join(root, 'source');
  await file(extensionRoot, 'runtime/qemu/windows-x64/qemu/bin/qemu-system-xtensa.exe');
  await runtime(path.join(sourceRoot, 'tools/qemu/windows-x64/qemu'));
  await assert.rejects(qemuRuntime({extensionRoot, sourceRoot, platform: 'win32', arch: 'x64'}), /runtime is incomplete/);
});

test('non-Windows source runtimes use matching host tags without selecting a Windows bundle', async t => {
  const root = await fixture(t);
  await runtime(path.join(root, 'runtime/qemu/windows-x64/qemu'));
  for (const [platform, arch, tag] of [['linux', 'x64', 'linux-x64'], ['linux', 'arm64', 'linux-arm64'],
    ['darwin', 'x64', 'macos-x64'], ['darwin', 'arm64', 'macos-arm64']] as const) {
    const source = await runtime(path.join(root, 'tools/qemu', tag, 'qemu'), false);
    assert.equal(await qemuExecutable({extensionRoot: root, sourceRoot: root, platform, arch}), source);
  }
  await assert.rejects(qemuRuntime({extensionRoot: root, platform: 'linux', arch: 'ia32'}), QemuRuntimeUnavailable);
  await assert.rejects(qemuRuntime({extensionRoot: root, platform: 'win32', arch: 'arm64'}), QemuRuntimeUnavailable);
});

test('a missing QEMU package reports installation guidance without creating project or SDK state', async t => {
  const root = await fixture(t);
  await assert.rejects(qemuRuntime({extensionRoot: root, platform: 'win32', arch: 'x64'}), error =>
    error instanceof QemuRuntimeUnavailable && /Reinstall/.test(error.message) && /espos\.qemuPath/.test(error.message));
  assert.deepEqual(await fs.readdir(root), []);
});

test('QEMU debugging connects the selected SDK GDB to the overlay ELF and leaves the guest stopped', async t => {
  const {project, info} = await debugFixture(t);
  const before = await fs.readFile(info.elfPath);
  const config = await qemuDebugConfiguration(project, info);
  assert.equal(config.type, 'cppdbg'); assert.equal(config.request, 'launch'); assert.equal(config.MIMode, 'gdb');
  assert.equal(config.miDebuggerPath, info.gdbPath); assert.equal(config.program, info.elfPath); assert.equal(config.cwd, project);
  assert.equal(config.miDebuggerServerAddress, '127.0.0.1:3333');
  assert.equal(config.stopAtConnect, true); assert.equal(config.launchCompleteCommand, 'None');
  assert.deepEqual(config.hardwareBreakpoints, {require: true, limit: 2});
  assert.equal(config.setupCommands.some(command => /load|reset|monitor|target/.test(command.text)), false);
  assert.deepEqual(await fs.readFile(info.elfPath), before);
  assert.equal(await fs.stat(path.join(project, '.vscode')).then(() => true, () => false), false);
});

test('QEMU debugging rejects invalid ports and accepts the TCP port boundaries', async t => {
  const {project, info} = await debugFixture(t);
  for (const gdbPort of [0, 65536, 3333.5, NaN, Infinity]) {await assert.rejects(qemuDebugConfiguration(project, {...info, gdbPort}), /GDB port/);}
  for (const gdbPort of [1, 65535]) {
    assert.equal((await qemuDebugConfiguration(project, {...info, gdbPort})).miDebuggerServerAddress, `127.0.0.1:${gdbPort}`);
  }
});

test('QEMU debugging rejects a hardware-build ELF, missing tools and unsafe paths', async t => {
  const {project, info} = await debugFixture(t);
  const hardwareElf = await file(project, 'build/hardware.elf');
  await assert.rejects(qemuDebugConfiguration(project, {...info, elfPath: hardwareElf}), /isolated/);
  await assert.rejects(qemuDebugConfiguration(project, {...info, buildDirectory: path.join(project, 'build')}), /isolated/);
  await assert.rejects(qemuDebugConfiguration(project, {...info, gdbPath: path.join(project, 'missing-gdb.exe')}), /GDB executable does not exist/);
  await assert.rejects(qemuDebugConfiguration(project, {...info, elfPath: path.join(info.buildDirectory, 'missing.elf')}), /ELF does not exist/);
  for (const key of ['gdbPath', 'elfPath', 'buildDirectory'] as const) {
    await assert.rejects(qemuDebugConfiguration(project, {...info, [key]: 'relative'}), /absolute path/);
    await assert.rejects(qemuDebugConfiguration(project, {...info, [key]: info[key] + '\ncommand'}), /control characters/);
  }
  await assert.rejects(qemuDebugConfiguration('relative-project', info), /absolute path/);
});

test('QEMU debugging rejects build-directory junctions escaping the project', async t => {
  const root = await fixture(t); const project = path.join(root, 'project'); const external = path.join(root, 'outside');
  const gdbPath = await file(root, 'SDK/bin/gdb.exe'); const elfPath = await file(external, 'other-project.elf');
  const buildDirectory = path.join(project, '.creator/qemu/build-native');
  await fs.mkdir(path.dirname(buildDirectory), {recursive: true});
  try {await fs.symlink(external, buildDirectory, process.platform === 'win32' ? 'junction' : 'dir');}
  catch (error) {if ((error as NodeJS.ErrnoException).code === 'EPERM') {t.skip('Creating a directory link requires unavailable Windows permissions.'); return;} throw error;}
  await assert.rejects(qemuDebugConfiguration(project, {gdbPath, buildDirectory, elfPath: path.join(buildDirectory, path.basename(elfPath)), gdbPort: 3333}), /redirect outside/);
});
