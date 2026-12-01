import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import {normalizeSize, crashLocations, previewAssets} from '../inspectionModel';

const report = {mapFile: '/project/build/app.map', target: 'esp32s3',
  summary: {total_size: 200, layout: [{name: 'DRAM', used: 110, total: 100, free: -10}]},
  components: {'libapp.a': {size: 200, memory_types: {DRAM: {size: 110}, 'Flash Code': {size: 90}}}},
  files: {'libapp.a:main.cpp.obj': {size: 200, memory_types: {DRAM: {size: 110}}}}};

test('size analysis retains overflow information and compares added, changed and removed components', () => {
  const baseline = normalizeSize(report);
  assert.equal(baseline.regions[0].free, -10);
  const current = normalizeSize({...report, components: {'new.a': {size: 80, memory_types: {}}}}, baseline);
  assert.deepEqual(current.components.map(row => [row.name, row.bytes, row.delta]), [['new.a', 80, 80], ['libapp.a', 0, -200]]);
  assert.equal(current.previousTotal, 200);
  assert.equal(current.files[0].delta, 0);
  assert.throws(() => normalizeSize({...report, summary: {total_size: NaN, layout: []}}), /total image/);
  assert.throws(() => normalizeSize({}), /unsupported/);
});

test('crash source links support Windows paths with spaces, POSIX sources and duplicate frames', () => {
  const result = crashLocations('at C:/project with spaces/main.cpp:42\nat /sdk/components/start.c:10\nat C:/project with spaces/main.cpp:42\n');
  assert.equal(result.length, 2);
  assert.equal(result[0].file, 'C:/project with spaces/main.cpp');
  assert.equal(result[0].line, 42);
  assert.equal(result[1].file, '/sdk/components/start.c');
  assert.deepEqual(crashLocations('No source:0\n'), []);
});

test('asset preview counts nested bytes and reports FAT-invalid names and partition overflow', async t => {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-assets-'));
  t.after(async () => {assert.match(path.basename(root), /^espos-assets-/); await fs.rm(root, {recursive: true, force: true});});
  await fs.mkdir(path.join(root, 'nested'));
  await fs.writeFile(path.join(root, 'hello.txt'), 'Hello');
  await fs.writeFile(path.join(root, 'nested', 'café.txt'), 'World!');
  const preview = await previewAssets(root, 10);
  assert.equal(preview.sourceBytes, 11); assert.equal(preview.fileCount, 2);
  assert.ok(preview.entries.some(item => item.path === 'nested/café.txt'));
  assert.ok(preview.issues.some(item => item.includes('filename')));
  assert.ok(preview.issues.some(item => item.includes('capacity')));
  const partial = await previewAssets(root, 100, 1);
  assert.equal(partial.truncated, true); assert.match(partial.issues.join(' '), /partial/);
  const abort = new AbortController(); abort.abort();
  await assert.rejects(previewAssets(root, 100, 10000, abort.signal), /cancelled/);
});

test('asset preview rejects directory links and never follows entries outside the selected root', async t => {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-assets-links-'));
  t.after(async () => {assert.match(path.basename(root), /^espos-assets-links-/); await fs.rm(root, {recursive: true, force: true});});
  const source = path.join(root, 'source'), outside = path.join(root, 'outside');
  await fs.mkdir(source); await fs.mkdir(outside); await fs.writeFile(path.join(outside, 'secret.txt'), 'private');
  try {await fs.symlink(outside, path.join(source, 'link'), process.platform === 'win32' ? 'junction' : 'dir');}
  catch (error) {if ((error as NodeJS.ErrnoException).code === 'EPERM') {t.skip('Directory link privilege unavailable'); return;} throw error;}
  const preview = await previewAssets(source, 100);
  assert.equal(preview.fileCount, 0); assert.ok(preview.issues.some(item => item.includes('Link')));
  await assert.rejects(previewAssets(path.join(source, 'link'), 100), /links or junctions/);
});
