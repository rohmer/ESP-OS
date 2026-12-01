import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {EspProject} from '../core';
import {sourceDesignerPlan} from '../designer';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-designer-'));
  t.after(async () => {
    const resolved = path.resolve(root);
    assert.equal(path.dirname(resolved), path.resolve(os.tmpdir()));
    assert.match(path.basename(resolved), /^espos-designer-/);
    await fs.rm(resolved, {recursive: true, force: true});
  });
  return root;
}
async function write(root: string, relative: string, contents = ''): Promise<string> {
  const file = path.join(root, relative);
  await fs.mkdir(path.dirname(file), {recursive: true});
  await fs.writeFile(file, contents);
  return file;
}
async function project(root: string): Promise<EspProject> {
  await write(root, 'espos.yaml', 'espos:\n  name: source_project\n  profile: full\n');
  return {root, config: path.join(root, 'espos.yaml'), name: 'source_project', profile: 'full', target: '',
    generated: false, libraries: [], lvgl: true, wifi: false};
}
async function runtime(source: string, target = 'windows-x64'): Promise<string> {
  return write(source, `tools/LVGL_UI_Creator/ESPOSBundle/runtime/${target}/${target === 'windows-x64' ? 'UICreator.exe' : 'UICreator'}`);
}
async function design(root: string, integration?: unknown, cpp = false): Promise<string> {
  const directory = path.join(root, 'components', 'GeneratedUI');
  for (const file of ['ui.h', cpp ? 'ui.cpp' : 'ui.c', 'CMakeLists.txt']) {await write(directory, file, `owned ${file}\n`);}
  await write(directory, 'espos-ui.json', JSON.stringify({format: 1, generator: 'LVGL UI Creator ESPOS Export',
    files: ['ui.h', cpp ? 'ui.cpp' : 'ui.c', 'CMakeLists.txt', 'project.json'], ...(integration === undefined ? {} : {integration})}));
  return write(directory, 'project.json', '{"name":"editable UI design"}');
}
async function link(t: TestContext, target: string, destination: string, directory = true): Promise<boolean> {
  try {
    await fs.mkdir(path.dirname(destination), {recursive: true});
    await fs.symlink(target, destination, directory ? process.platform === 'win32' ? 'junction' : 'dir' : 'file');
    return true;
  } catch (error) {
    if (['EPERM', 'EACCES', 'ENOTSUP'].includes((error as NodeJS.ErrnoException).code ?? '')) {
      t.skip('Filesystem links are unavailable for this test account.'); return false;
    }
    throw error;
  }
}

test('source project opens directly with literal paths and an isolated, uncreated session', async t => {
  const root = await fixture(t); const source = path.join(root, 'source & assets $');
  const app = await project(path.join(root, 'app with spaces & literal $'));
  const executable = await runtime(source);
  const before = await fs.readFile(app.config);
  const plan = await sourceDesignerPlan(source, app, 'win32', 'arm64');
  const canonical = await fs.realpath(app.root);
  assert.deepEqual(plan, {executable, cwd: path.dirname(executable), args: ['--espos-project', canonical, '--espos-format', 'c'],
    env: {UICREATOR_SESSION_DIR: path.join(canonical, '.creator', 'ui', 'session')}});
  assert.deepEqual(await fs.readFile(app.config), before);
  for (const relative of ['project.json', '.creator', 'components']) {
    assert.equal(await fs.stat(path.join(app.root, relative)).then(() => true, () => false), false, `Planner must not create ${relative}`);
  }
  assert.equal(plan.args.some(arg => /--regenerate|--generate|--idf/.test(arg)), false);
});

test('host runtime selection uses the staged Windows, macOS and Linux paths', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); const app = await project(path.join(root, 'app'));
  const combinations: [NodeJS.Platform, string, string][] = [
    ['win32', 'x64', 'windows-x64'], ['win32', 'ia32', 'windows-x64'], ['win32', 'arm64', 'windows-x64'],
    ['darwin', 'arm64', 'macos-arm64'], ['darwin', 'x64', 'macos-x64'],
    ['linux', 'arm64', 'linux-arm64'], ['linux', 'x64', 'linux-x64'],
  ];
  for (const [platform, arch, target] of combinations) {
    const executable = await runtime(source, target);
    const plan = await sourceDesignerPlan(source, app, platform, arch);
    assert.equal(plan.executable, executable);
    assert.equal(plan.cwd, path.dirname(executable));
  }
  await assert.rejects(sourceDesignerPlan(source, app, 'freebsd', 'x64'), /supports Windows, macOS and Linux/);
});

test('missing bundled runtime gives actionable build/staging instructions', async t => {
  const root = await fixture(t); const app = await project(path.join(root, 'app'));
  await assert.rejects(sourceDesignerPlan(path.join(root, 'source'), app, 'win32', 'x64'), /Build\.ps1.*windows-x64.*UICreator\.exe/);
});

test('complete owned C and protobuf designs reopen without requiring creator metadata', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  for (const [index, format] of [undefined, 'c', 'protobuf'].entries()) {
    const app = await project(path.join(root, 'app-' + index));
    const editable = await design(app.root, format, index === 2);
    const marker = path.join(app.root, 'components', 'GeneratedUI', 'espos-ui.json');
    const before = await fs.readFile(marker);
    const plan = await sourceDesignerPlan(source, app, 'win32');
    assert.deepEqual(plan.args, ['--espos-project', await fs.realpath(app.root), '--espos-format', format ?? 'c', await fs.realpath(editable)]);
    assert.deepEqual(await fs.readFile(marker), before);
    assert.equal(await fs.stat(path.join(app.root, 'project.json')).then(() => true, () => false), false);
  }
});

test('partial and unowned components are preserved and are not imported automatically', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const partial = await project(path.join(root, 'partial'));
  await write(partial.root, 'components/GeneratedUI/project.json', '{"name":"manual"}');
  let plan = await sourceDesignerPlan(source, partial, 'win32');
  assert.equal(plan.args.length, 4);
  const unowned = await project(path.join(root, 'unowned')); await design(unowned.root, 'c');
  const marker = path.join(unowned.root, 'components', 'GeneratedUI', 'espos-ui.json');
  for (const contents of ['{"format":1,"generator":"another exporter","files":[]}', '{"format":1,"generator":"LVGL UI Creator ESPOS Export"}', 'malformed JSON']) {
    await fs.writeFile(marker, contents);
    plan = await sourceDesignerPlan(source, unowned, 'win32');
    assert.equal(plan.args.length, 4);
    assert.equal(await fs.readFile(marker, 'utf8'), contents);
  }
});

test('explicit unsupported integration is rejected for an owned design', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); await design(app.root, 'unsupported');
  await assert.rejects(sourceDesignerPlan(source, app, 'win32'), /unsupported integration format/);
});

test('session paths redirected outside the project are rejected before launch', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); const outside = path.join(root, 'outside');
  await fs.mkdir(outside);
  if (!await link(t, outside, path.join(app.root, '.creator'))) {return;}
  await assert.rejects(sourceDesignerPlan(source, app, 'win32'), /session path.*outside the project/);
  assert.deepEqual(await fs.readdir(outside), [], 'verification must not create directories through the link');
});

test('existing non-directory session ancestors are rejected without replacing them', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); const parent = await write(app.root, '.creator', 'keep this file');
  await assert.rejects(sourceDesignerPlan(source, app, 'win32'));
  assert.equal(await fs.readFile(parent, 'utf8'), 'keep this file');
});

test('reopening a GeneratedUI directory redirected outside the project is rejected', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); const outside = path.join(root, 'outside');
  await design(outside, 'protobuf');
  if (!await link(t, path.join(outside, 'components', 'GeneratedUI'), path.join(app.root, 'components', 'GeneratedUI'))) {return;}
  await assert.rejects(sourceDesignerPlan(source, app, 'win32'), /GeneratedUI component path.*outside the project/);
});

test('an individual reopened design file cannot redirect outside the project', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); const editable = await design(app.root, 'c');
  const external = await write(root, 'outside-project.json', '{"name":"external"}');
  await fs.unlink(editable);
  if (!await link(t, external, editable, false)) {return;}
  await assert.rejects(sourceDesignerPlan(source, app, 'win32'), /UI design path.*outside the project/);
});

test('internal session links are rejected consistently with the native exporter', async t => {
  const root = await fixture(t); const source = path.join(root, 'source'); await runtime(source);
  const app = await project(path.join(root, 'app')); const internal = path.join(app.root, 'internal-creator-state');
  await fs.mkdir(internal);
  if (!await link(t, internal, path.join(app.root, '.creator'))) {return;}
  await assert.rejects(sourceDesignerPlan(source, {...app, root: path.join(app.root, '..', 'app')}, 'win32'), /redirects to a different directory/);
  assert.deepEqual(await fs.readdir(internal), []);
});
