import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as os from 'node:os';
import {createHash} from 'node:crypto';
import test, {TestContext} from 'node:test';

interface Entry {path: string; bytes: number; sha256: string;}
const {stageTraceRuntime} = require(path.resolve(__dirname, '../../scripts/stage-ui-runtime.cjs')) as {
  stageTraceRuntime(options: {source: string; destination: string; target: string}): Promise<{files: number}>;
};
async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-trace-package-'));
  t.after(async () => {
    assert.equal(path.dirname(path.resolve(root)), path.resolve(os.tmpdir()));
    assert.match(path.basename(root), /^espos-trace-package-/);
    await fs.rm(root, {recursive: true, force: true});
  });
  return root;
}
async function put(root: string, name: string, contents: string): Promise<void> {
  const file = path.join(root, name); await fs.mkdir(path.dirname(file), {recursive: true}); await fs.writeFile(file, contents);
}
async function manifest(source: string): Promise<Entry[]> {
  const entries: Entry[] = [];
  for (const name of ['ESPOSTrace.exe', 'msvcp140.dll', 'README.md', 'licenses/LVGL-LICENSE.txt']) {
    const contents = `fixture ${name}\n`; await put(source, name, contents);
    entries.push({path: name, bytes: Buffer.byteLength(contents), sha256: createHash('sha256').update(contents).digest('hex')});
  }
  await put(source, 'runtime-manifest.json', JSON.stringify({format: 1, files: entries}));
  return entries;
}
test('Trace packaging includes its verified executable, CRT and notices without unlisted state', async t => {
  const root = await fixture(t); const source = path.join(root, 'source');
  const extension = path.join(root, 'extension'); await fs.mkdir(extension);
  const destination = path.join(extension, 'runtime', 'trace', 'windows-x64');
  const entries = await manifest(source);
  await put(source, 'TraceModelTests.exe', 'not part of the application');
  await put(source, 'last-capture.etrace', 'private user trace');
  await put(extension, 'runtime/ui-creator/windows-x64/keep.txt', 'preserve UI runtime');
  const result = await stageTraceRuntime({source, destination, target: 'win32-x64'});
  assert.equal(result.files, entries.length + 1);
  for (const entry of entries) {assert.deepEqual(await fs.readFile(path.join(destination, entry.path)), await fs.readFile(path.join(source, entry.path)));}
  assert.equal(await fs.stat(path.join(destination, 'last-capture.etrace')).then(() => true, () => false), false);
  assert.equal(await fs.stat(path.join(destination, 'TraceModelTests.exe')).then(() => true, () => false), false);
  assert.equal(await fs.readFile(path.join(extension, 'runtime/ui-creator/windows-x64/keep.txt'), 'utf8'), 'preserve UI runtime');
});
test('Trace packaging requires its own notices and leaves the previous runtime intact on invalid input', async t => {
  const root = await fixture(t); const source = path.join(root, 'source');
  const extension = path.join(root, 'extension'); await fs.mkdir(extension);
  const destination = path.join(extension, 'runtime', 'trace', 'windows-x64');
  const entries = await manifest(source); await put(destination, 'keep.txt', 'previous runtime');
  await put(source, 'runtime-manifest.json', JSON.stringify({format: 1, files: entries.filter(entry => !entry.path.startsWith('licenses/'))}));
  await assert.rejects(stageTraceRuntime({source, destination, target: 'win32-x64'}), /missing required payload.*LVGL/);
  assert.equal(await fs.readFile(path.join(destination, 'keep.txt'), 'utf8'), 'previous runtime');
  await assert.rejects(stageTraceRuntime({source, destination: path.join(extension, 'runtime/ui-creator/windows-x64'), target: 'win32-x64'}), /runtime\/trace/);
});
