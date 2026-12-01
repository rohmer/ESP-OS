import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as os from 'node:os';
import {createHash} from 'node:crypto';
import test, {TestContext} from 'node:test';

interface Entry {path: string; bytes: number; sha256: string;}
const {stageQemuRuntime} = require(path.resolve(__dirname, '../../scripts/stage-ui-runtime.cjs')) as {
  stageQemuRuntime(options: {source: string; destination: string; target: string}): Promise<{files: number; bytes: number; manifestSha256: string}>;
};

async function fixture(t: TestContext): Promise<{root: string; source: string; extension: string; destination: string}> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-qemu-package-'));
  t.after(async () => {
    assert.equal(path.dirname(path.resolve(root)), path.resolve(os.tmpdir()));
    assert.match(path.basename(root), /^espos-qemu-package-/);
    await fs.rm(root, {recursive: true, force: true});
  });
  const extension = path.join(root, 'extension'); await fs.mkdir(extension);
  return {root, source: path.join(root, 'source'), extension, destination: path.join(extension, 'runtime/qemu/windows-x64')};
}
async function put(root: string, name: string, contents: string): Promise<void> {
  const file = path.join(root, name); await fs.mkdir(path.dirname(file), {recursive: true}); await fs.writeFile(file, contents);
}
async function writeManifest(source: string, entries: Entry[]): Promise<void> {
  await put(source, 'runtime-manifest.json', JSON.stringify({format: 1, target: 'win32-x64', files: entries}));
}
async function payload(source: string): Promise<Entry[]> {
  const entries: Entry[] = [];
  const contents = new Map([
    ['qemu/bin/qemu-system-xtensa.exe', 'Espressif emulator fixture, never executed'],
    ['qemu/bin/libglib-2.0-0.dll', 'Example package dependency'],
    ['qemu/share/qemu/esp32s3_rev0_rom.bin', 'ESP32-S3 ROM fixture'],
    ['viewer/ESPOSProjectCreator.exe', 'Framebuffer viewer fixture, never executed'],
    ['viewer/msvcp140.dll', 'Viewer C++ runtime fixture'],
    ['viewer/vcruntime140.dll', 'Viewer VC runtime fixture'],
    ['viewer/vcruntime140_1.dll', 'Viewer VC runtime extension fixture'],
    ['viewer/licenses/LVGL-LICENSE.txt', 'Original LVGL license fixture'],
    ['viewer/licenses/MSVC-runtime-NOTICE.txt', 'Original runtime distribution notice fixture'],
    ['licenses/COPYING', 'Original GPL notice fixture'],
    ['licenses/COPYING.LIB', 'Original library notice fixture'],
    ['licenses/SOURCE.txt', 'Corresponding source fixture: https://github.com/espressif/qemu/tree/esp-develop-9.2.2-20260417'],
    ['UPSTREAM.json', JSON.stringify({release: 'esp-develop-9.2.2-20260417', version: 'esp_develop_9.2.2_20260417',
      hosts: {'windows-x64': {sha256: '3c483d77f5350a568df1faf4d8dbc82c95d6bc2b826d0d4be910485e0a68ca2a', size: 35996720}}})],
    ['README.md', 'Pinned Espressif QEMU plus its framebuffer viewer'],
  ]);
  for (const [name, text] of contents) {
    await put(source, name, text);
    entries.push({path: name, bytes: Buffer.byteLength(text), sha256: createHash('sha256').update(text).digest('hex')});
  }
  await writeManifest(source, entries);
  return entries;
}

test('QEMU packaging preserves the pinned runtime inventory and excludes unlisted guest and user state', async t => {
  const {source, destination, extension} = await fixture(t);
  const entries = await payload(source);
  const unlisted = ['flash.bin', 'efuse.bin', 'debug-ready.json', 'captures/private.etrace', 'qemu/bin/user-session.log'];
  for (const name of unlisted) {await put(source, name, 'Private VM/user state, never distribute');}
  await put(extension, 'runtime/trace/windows-x64/preserve.txt', 'keep Trace tools');
  await put(extension, 'runtime/ui-creator/windows-x64/preserve.txt', 'keep UI tools');
  const result = await stageQemuRuntime({source, destination, target: 'win32-x64'});
  assert.equal(result.files, entries.length + 1);
  const raw = await fs.readFile(path.join(destination, 'runtime-manifest.json'));
  assert.equal(result.manifestSha256, createHash('sha256').update(raw).digest('hex'));
  assert.deepEqual(JSON.parse(raw.toString()).files, entries);
  let total = raw.length;
  for (const entry of entries) {
    const bytes = await fs.readFile(path.join(destination, entry.path));
    assert.equal(bytes.length, entry.bytes); assert.equal(createHash('sha256').update(bytes).digest('hex'), entry.sha256);
    total += bytes.length;
  }
  assert.equal(result.bytes, total);
  const upstream = JSON.parse(await fs.readFile(path.join(destination, 'UPSTREAM.json'), 'utf8'));
  assert.equal(upstream.release, 'esp-develop-9.2.2-20260417');
  assert.equal(upstream.hosts['windows-x64'].sha256, '3c483d77f5350a568df1faf4d8dbc82c95d6bc2b826d0d4be910485e0a68ca2a');
  for (const name of unlisted) {assert.equal(await fs.stat(path.join(destination, name)).then(() => true, () => false), false, name);}
  assert.equal(await fs.readFile(path.join(extension, 'runtime/trace/windows-x64/preserve.txt'), 'utf8'), 'keep Trace tools');
  assert.equal(await fs.readFile(path.join(extension, 'runtime/ui-creator/windows-x64/preserve.txt'), 'utf8'), 'keep UI tools');
});

test('QEMU packaging requires licenses, the S3 ROM and viewer DLLs before replacing an installed runtime', async t => {
  const {source, destination} = await fixture(t); const entries = await payload(source);
  await put(destination, 'previous.txt', 'working installed QEMU');
  for (const missing of ['licenses/COPYING', 'qemu/share/qemu/esp32s3_rev0_rom.bin', 'viewer/msvcp140.dll']) {
    await writeManifest(source, entries.filter(entry => entry.path !== missing));
    await assert.rejects(stageQemuRuntime({source, destination, target: 'win32-x64'}), /missing required payload/);
    assert.deepEqual(await fs.readdir(destination), ['previous.txt']);
    assert.equal(await fs.readFile(path.join(destination, 'previous.txt'), 'utf8'), 'working installed QEMU');
  }
  await writeManifest(source, entries);
  await fs.unlink(path.join(source, 'qemu/bin/libglib-2.0-0.dll'));
  await assert.rejects(stageQemuRuntime({source, destination, target: 'win32-x64'}), /ENOENT/);
  assert.deepEqual(await fs.readdir(destination), ['previous.txt']);
});

test('QEMU packaging rejects altered provenance without changing the previous runtime', async t => {
  const {source, destination} = await fixture(t); await payload(source);
  await put(destination, 'previous.txt', 'working installed QEMU');
  // Change the pin without changing its owned file inventory: staging must fail
  // before swapping the previous installation, even if all binaries are present.
  await put(source, 'UPSTREAM.json', 'tampered source metadata');
  await assert.rejects(stageQemuRuntime({source, destination, target: 'win32-x64'}), /manifest|SHA-256/);
  assert.deepEqual(await fs.readdir(destination), ['previous.txt']);
});

test('QEMU packaging only owns the QEMU runtime slot and its supported VSIX target', async t => {
  const {source, destination, extension} = await fixture(t); await payload(source);
  for (const invalid of [extension, path.join(extension, 'runtime/trace/windows-x64'), path.join(extension, 'runtime/ui-creator/windows-x64')]) {
    await assert.rejects(stageQemuRuntime({source, destination: invalid, target: 'win32-x64'}), /runtime\/qemu/);
  }
  await assert.rejects(stageQemuRuntime({source, destination, target: 'linux-x64'}), /only win32-x64/);
  assert.deepEqual(await fs.readdir(extension), []);
});
