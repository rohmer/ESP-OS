import assert from 'node:assert/strict';
import * as crypto from 'node:crypto';
import type {PathLike, RmOptions} from 'node:fs';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';

interface Entry {path: string; bytes: number; sha256: string;}
interface Manifest {format: number; files: Entry[];}
interface Summary {files: number; bytes: number; manifestSha256: string; target: string; retainedBackup?: string;}
const {stageUiRuntime} = require(path.resolve(__dirname, '../../scripts/stage-ui-runtime.cjs')) as {
  stageUiRuntime: (options: {source: string; destination: string; target: string}) => Promise<Summary>;
};
const nativeFs = require('node:fs/promises') as typeof import('node:fs/promises');
const required = ['UICreator.exe', 'SDL3.dll', 'UICreatorCodeGen.exe', 'LVGLCompiler.exe', 'UICreatorConverter.exe',
  'UICreatorModelGen.exe', 'licenses/LVGL_UI_Creator-LICENSE', 'licenses/THIRD_PARTY_NOTICES.md'];
function sha(value: Buffer | string): string {return crypto.createHash('sha256').update(value).digest('hex');}
async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-runtime-packaging-'));
  t.after(async () => {
    const resolved = path.resolve(root);
    assert.equal(path.dirname(resolved), path.resolve(os.tmpdir()));
    assert.match(path.basename(resolved), /^espos-runtime-packaging-/);
    await fs.rm(resolved, {recursive: true, force: true});
  });
  return root;
}
async function write(root: string, relative: string, value: string | Buffer): Promise<string> {
  const filename = path.join(root, ...relative.split('/'));
  await fs.mkdir(path.dirname(filename), {recursive: true});
  await fs.writeFile(filename, value);
  return filename;
}
async function manifestFile(source: string, manifest: unknown): Promise<Buffer> {
  const bytes = Buffer.from(JSON.stringify(manifest, null, 2) + '\n');
  await write(source, 'runtime-manifest.json', bytes);
  return bytes;
}
async function runtime(source: string): Promise<{manifest: Manifest; bytes: Buffer}> {
  const files: Entry[] = [];
  for (const name of [...required, 'fonts/mobile/font.bin', 'language-models/en-US.ngtr', 'licenses/fonts/font-LICENSE']) {
    const bytes = Buffer.from(`fixture bytes: ${name} ©\n`);
    await write(source, name, bytes);
    files.push({path: name, bytes: bytes.length, sha256: sha(bytes)});
  }
  const manifest = {format: 1, files};
  return {manifest, bytes: await manifestFile(source, manifest)};
}
async function options(root: string): Promise<{source: string; destination: string; target: string}> {
  const extension = path.join(root, 'extension with spaces & literal $');
  await fs.mkdir(extension, {recursive: true});
  return {source: path.join(root, 'native runtime source'), destination: path.join(extension, 'runtime', 'ui-creator', 'windows-x64'), target: 'win32-x64'};
}
async function filesBelow(root: string, prefix = ''): Promise<string[]> {
  const result: string[] = [];
  for (const item of await fs.readdir(root, {withFileTypes: true})) {
    const relative = prefix ? `${prefix}/${item.name}` : item.name;
    if (item.isDirectory()) {result.push(...await filesBelow(path.join(root, item.name), relative));}
    else {result.push(relative);}
  }
  return result.sort();
}
async function existingRuntime(destination: string): Promise<void> {
  await write(destination, 'old-runtime.txt', 'previous installed runtime');
  await write(destination, 'stale/extra.log', 'stale data must not survive replacement');
}
async function link(t: TestContext, target: string, destination: string): Promise<boolean> {
  try {
    await fs.mkdir(path.dirname(destination), {recursive: true});
    await fs.symlink(target, destination, process.platform === 'win32' ? 'junction' : 'dir');
    return true;
  } catch (error) {
    if (['EACCES', 'EPERM', 'ENOTSUP'].includes((error as NodeJS.ErrnoException).code ?? '')) {t.skip('Directory links are unavailable.'); return false;}
    throw error;
  }
}

test('runtime staging copies only verified inventory plus its exact manifest and replaces stale destination files', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest, bytes} = await runtime(input.source);
  await write(input.source, '.previous/old.exe', 'exclude');
  await write(input.source, 'session/credentials.json', 'exclude');
  await write(input.source, 'latest.log', 'exclude');
  await existingRuntime(input.destination);
  const summary = await stageUiRuntime(input);
  assert.deepEqual(summary, {files: manifest.files.length + 1, bytes: manifest.files.reduce((total, file) => total + file.bytes, bytes.length),
    manifestSha256: sha(bytes), target: 'win32-x64'});
  assert.deepEqual(await filesBelow(input.destination), [...manifest.files.map(file => file.path), 'runtime-manifest.json'].sort());
  assert.deepEqual(await fs.readFile(path.join(input.destination, 'runtime-manifest.json')), bytes);
  for (const entry of manifest.files) {assert.equal(sha(await fs.readFile(path.join(input.destination, ...entry.path.split('/')))), entry.sha256);}
  assert.deepEqual(await fs.readdir(path.dirname(input.destination)), ['windows-x64'], 'transaction directories must be removed after success');
  assert.equal(await fs.readFile(path.join(input.source, 'latest.log'), 'utf8'), 'exclude', 'source extras remain untouched');
});

test('unsupported targets and unsafe destination layouts are rejected without staging', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source);
  for (const target of ['linux-x64', 'darwin-arm64', 'windows-x64', '']) {await assert.rejects(stageUiRuntime({...input, target}), /only win32-x64/);}
  await assert.rejects(stageUiRuntime({...input, destination: path.join(root, 'arbitrary directory')}), /destination must be/);
  assert.equal(await fs.stat(path.dirname(input.destination)).then(() => true, () => false), false);
});

test('unsafe, duplicate and self-referential inventory names fail before destination mutation', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest} = await runtime(input.source);
  const invalidNames = ['../escape', 'folder/../escape', '/absolute', 'C:/absolute.exe', 'folder\\escape', './dot',
    'folder//empty', 'trailing.', 'folder/space ', 'bad:stream', 'nul.txt', 'runtime-manifest.json', 'RUNTIME-MANIFEST.JSON'];
  for (const filename of invalidNames) {
    await manifestFile(input.source, {...manifest, files: [...manifest.files, {path: filename, bytes: 0, sha256: sha('')}]});
    await assert.rejects(stageUiRuntime(input), /Unsafe|must not list itself/);
  }
  await manifestFile(input.source, {...manifest, files: [...manifest.files, {...manifest.files[0], path: manifest.files[0].path.toUpperCase()}]});
  await assert.rejects(stageUiRuntime(input), /Duplicate case-insensitive/);
  assert.equal(await fs.stat(path.dirname(input.destination)).then(() => true, () => false), false, 'preflight failures cannot create staging parents');
});

test('malformed metadata and missing executables/notices are rejected before staging', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest} = await runtime(input.source);
  for (const invalid of [{format: 2, files: manifest.files}, {format: 1, files: {}}, {format: 1, files: [null]},
    {...manifest, files: [{...manifest.files[0], bytes: -1}]}, {...manifest, files: [{...manifest.files[0], bytes: 1.2}]},
    {...manifest, files: [{...manifest.files[0], bytes: Number.MAX_SAFE_INTEGER + 1}]},
    {...manifest, files: [{...manifest.files[0], sha256: 'not a hash'}]}]) {
    await manifestFile(input.source, invalid);
    await assert.rejects(stageUiRuntime(input), /manifest|byte count/i);
  }
  for (const name of required) {
    await manifestFile(input.source, {...manifest, files: manifest.files.filter(file => file.path !== name)});
    await assert.rejects(stageUiRuntime(input), /missing required payload/);
  }
  await fs.writeFile(path.join(input.source, 'runtime-manifest.json'), '{broken JSON');
  await assert.rejects(stageUiRuntime(input), /not valid JSON/);
  assert.equal(await fs.stat(path.dirname(input.destination)).then(() => true, () => false), false);
});

test('size/hash source mutations preserve the previous destination byte-for-byte', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest} = await runtime(input.source);
  await existingRuntime(input.destination);
  const before = await filesBelow(input.destination);
  const filename = path.join(input.source, 'UICreator.exe'); const original = await fs.readFile(filename);
  await fs.writeFile(filename, Buffer.alloc(original.length, 42));
  await assert.rejects(stageUiRuntime(input), /SHA-256\/size mismatch/);
  assert.deepEqual(await filesBelow(input.destination), before);
  assert.equal(await fs.readFile(path.join(input.destination, 'old-runtime.txt'), 'utf8'), 'previous installed runtime');
  await fs.writeFile(filename, 'wrong size');
  await assert.rejects(stageUiRuntime(input), /size\/type does not match/);
  await fs.writeFile(filename, original); await manifestFile(input.source, manifest);
  await fs.unlink(path.join(input.source, 'SDL3.dll'));
  await assert.rejects(stageUiRuntime(input));
  assert.deepEqual(await fs.readdir(path.dirname(input.destination)), ['windows-x64']);
});

test('copy failure cleans its transaction and leaves the old runtime installed', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source); await existingRuntime(input.destination);
  const originalCopy = nativeFs.copyFile;
  t.mock.method(nativeFs, 'copyFile', async (source: PathLike, destination: PathLike, flags?: number) => {
    if (String(source).endsWith('UICreatorCodeGen.exe')) {throw new Error('Simulated copy failure');}
    return originalCopy(source, destination, flags);
  });
  await assert.rejects(stageUiRuntime(input), /Simulated copy failure/);
  assert.equal(await fs.readFile(path.join(input.destination, 'old-runtime.txt'), 'utf8'), 'previous installed runtime');
  assert.deepEqual(await fs.readdir(path.dirname(input.destination)), ['windows-x64']);
});

test('source changes during copying are caught before replacing the old runtime', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source); await existingRuntime(input.destination);
  const originalCopy = nativeFs.copyFile; let changed = false;
  t.mock.method(nativeFs, 'copyFile', async (source: PathLike, destination: PathLike, flags?: number) => {
    if (!changed && String(source).endsWith('UICreator.exe')) {changed = true; await fs.writeFile(source, 'changed after preflight');}
    return originalCopy(source, destination, flags);
  });
  await assert.rejects(stageUiRuntime(input), /changed while copying/);
  assert.equal(await fs.readFile(path.join(input.destination, 'old-runtime.txt'), 'utf8'), 'previous installed runtime');
  assert.deepEqual(await fs.readdir(path.dirname(input.destination)), ['windows-x64']);
});

test('installation rename failure restores the original runtime from its backup', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source); await existingRuntime(input.destination);
  const originalRename = nativeFs.rename; let failed = false;
  t.mock.method(nativeFs, 'rename', async (source: PathLike, destination: PathLike) => {
    if (!failed && String(source).includes('.windows-x64.stage-') && path.basename(String(destination)) === 'windows-x64') {
      failed = true; throw new Error('Simulated install rename failure');
    }
    return originalRename(source, destination);
  });
  await assert.rejects(stageUiRuntime(input), /Simulated install rename failure/);
  assert.equal(await fs.readFile(path.join(input.destination, 'old-runtime.txt'), 'utf8'), 'previous installed runtime');
  assert.deepEqual(await fs.readdir(path.dirname(input.destination)), ['windows-x64']);
});

test('an in-use previous runtime is retained after a successful verified installation', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest} = await runtime(input.source); await existingRuntime(input.destination);
  const originalRemove = nativeFs.rm;
  t.mock.method(nativeFs, 'rm', async (filename: PathLike, settings?: RmOptions) => {
    if (path.basename(String(filename)).startsWith('.windows-x64.previous-')) {
      throw Object.assign(new Error('Simulated runtime DLL lock'), {code: 'EBUSY'});
    }
    return originalRemove(filename, settings);
  });
  const summary = await stageUiRuntime(input);
  assert.ok(summary.retainedBackup);
  assert.equal(path.dirname(summary.retainedBackup), await fs.realpath(path.dirname(input.destination)));
  assert.match(path.basename(summary.retainedBackup), /^\.windows-x64\.previous-/);
  assert.equal(await fs.readFile(path.join(summary.retainedBackup, 'old-runtime.txt'), 'utf8'), 'previous installed runtime');
  assert.deepEqual(await filesBelow(input.destination), [...manifest.files.map(file => file.path), 'runtime-manifest.json'].sort());
  assert.equal(await fs.stat(path.join(input.destination, 'old-runtime.txt')).then(() => true, () => false), false);
});

test('source and destination overlap is rejected without replacing either tree', async t => {
  const root = await fixture(t); const input = await options(root);
  await runtime(input.destination);
  await assert.rejects(stageUiRuntime({...input, source: input.destination}), /must not overlap/);
  const nested = path.join(input.destination, 'nested source'); await runtime(nested);
  await assert.rejects(stageUiRuntime({...input, source: nested}), /must not overlap/);
  assert.equal(await fs.stat(path.join(nested, 'UICreator.exe')).then(item => item.isFile()), true);
});

test('source entry redirects outside the runtime are rejected before staging', async t => {
  const root = await fixture(t); const input = await options(root); const {manifest} = await runtime(input.source);
  const outside = path.join(root, 'outside'); await write(outside, 'payload.bin', 'external');
  if (!await link(t, outside, path.join(input.source, 'redirect'))) {return;}
  await manifestFile(input.source, {...manifest, files: [...manifest.files, {path: 'redirect/payload.bin', bytes: 8, sha256: sha('external')}]});
  await assert.rejects(stageUiRuntime(input), /redirects outside its source directory/);
  assert.equal(await fs.stat(path.dirname(input.destination)).then(() => true, () => false), false);
});

test('destination parent junctions cannot redirect staging outside the extension', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source);
  const outside = path.join(root, 'outside'); await write(outside, 'sentinel.txt', 'keep');
  const extensionRoot = path.dirname(path.dirname(path.dirname(input.destination)));
  if (!await link(t, outside, path.join(extensionRoot, 'runtime'))) {return;}
  await assert.rejects(stageUiRuntime(input), /must not be symbolic links|outside the extension/);
  assert.deepEqual(await fs.readdir(outside), ['sentinel.txt']);
});

test('destination junctions are preserved instead of replacing or deleting their targets', async t => {
  const root = await fixture(t); const input = await options(root); await runtime(input.source);
  const outside = path.join(root, 'outside'); await write(outside, 'sentinel.txt', 'keep');
  if (!await link(t, outside, input.destination)) {return;}
  await assert.rejects(stageUiRuntime(input), /must not be symbolic links|outside the extension/);
  assert.equal(await fs.readFile(path.join(outside, 'sentinel.txt'), 'utf8'), 'keep');
});
