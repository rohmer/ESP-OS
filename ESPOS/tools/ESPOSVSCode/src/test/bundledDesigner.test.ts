import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {EspProject} from '../core';
import {designerPlan, sourceDesignerPlan} from '../designer';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-bundled-designer-'));
  t.after(async () => {
    const resolved = path.resolve(root);
    assert.equal(path.dirname(resolved), path.resolve(os.tmpdir()));
    assert.match(path.basename(resolved), /^espos-bundled-designer-/);
    await fs.rm(resolved, {recursive: true, force: true});
  });
  return root;
}
async function write(root: string, relative: string, contents = 'tiny placeholder; never execute'): Promise<string> {
  const filename = path.join(root, relative);
  await fs.mkdir(path.dirname(filename), {recursive: true});
  await fs.writeFile(filename, contents);
  return filename;
}
async function project(root: string, generated = false): Promise<EspProject> {
  const name = path.basename(root);
  await write(root, 'espos.yaml', `espos:\n  name: ${name}\n  profile: minimal\nwifi:\n  enabled: false\nlvgl:\n  enabled: false\n`);
  await write(root, 'CMakeLists.txt', `project(${generated ? name : 'ESPOS'})\n`);
  if (generated) {
    await write(root, 'project.json', JSON.stringify({format: 1, generator: 'ESPOS Project Creator', name,
      target: 'esp32s3', profile: 'minimal', lvgl: false}));
  }
  return {root, config: path.join(root, 'espos.yaml'), name, profile: 'minimal', target: 'esp32s3',
    generated, libraries: [], lvgl: false, wifi: false};
}
async function installed(extensionRoot: string, folder = 'windows-x64'): Promise<string> {
  return write(extensionRoot, path.join('runtime', 'ui-creator', folder, folder.startsWith('windows-') ? 'UICreator.exe' : 'UICreator'));
}
async function staged(sourceRoot: string, folder = 'windows-x64'): Promise<string> {
  return write(sourceRoot, path.join('tools', 'LVGL_UI_Creator', 'ESPOSBundle', 'runtime', folder,
    folder.startsWith('windows-') ? 'UICreator.exe' : 'UICreator'));
}

test('installed Windows Designer takes priority over a separately staged source runtime', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension with spaces & literal $');
  const sourceRoot = path.join(root, 'source checkout'); const app = await project(path.join(root, 'application'));
  const bundled = await installed(extensionRoot); const sourceBinary = await staged(sourceRoot);
  const plan = await designerPlan(app, {extensionRoot, sourceRoot, platform: 'win32', arch: 'x64'});
  assert.equal(plan.executable, bundled);
  assert.notEqual(plan.executable, sourceBinary);
  assert.equal(plan.cwd, path.dirname(bundled));
});

test('generated projects can launch the included Designer without a checkout, Project Creator or SDK', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'installed-extension');
  const app = await project(path.join(root, 'generated_application'), true); const binary = await installed(extensionRoot);
  const yamlBefore = await fs.readFile(app.config);
  const metadataBefore = await fs.readFile(path.join(app.root, 'project.json'));
  const plan = await designerPlan(app, {extensionRoot, platform: 'win32', arch: 'x64'});
  const canonical = await fs.realpath(app.root);
  assert.deepEqual(plan, {executable: binary, cwd: path.dirname(binary),
    args: ['--espos-project', canonical, '--espos-format', 'c'],
    env: {UICREATOR_SESSION_DIR: path.join(canonical, '.creator', 'ui', 'session')}});
  assert.equal(plan.args.some(value => /--(?:idf|generate|regenerate|source)/.test(value)), false);
  assert.deepEqual(await fs.readFile(app.config), yamlBefore);
  assert.deepEqual(await fs.readFile(path.join(app.root, 'project.json')), metadataBefore);
  assert.equal(await fs.stat(path.join(app.root, '.creator')).then(() => true, () => false), false);
});

test('source projects launch the included Designer without creating metadata or enabling LVGL', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension');
  const app = await project(path.join(root, 'source_application')); await installed(extensionRoot);
  const before = await fs.readFile(app.config);
  const files = await fs.readdir(app.root);
  const plan = await designerPlan(app, {extensionRoot, platform: 'win32', arch: 'x64'});
  assert.equal(plan.args[1], await fs.realpath(app.root));
  assert.equal(plan.env.UICREATOR_SESSION_DIR, path.join(await fs.realpath(app.root), '.creator', 'ui', 'session'));
  assert.deepEqual(await fs.readFile(app.config), before);
  assert.deepEqual(await fs.readdir(app.root), files);
  assert.equal(await fs.stat(path.join(app.root, 'project.json')).then(() => true, () => false), false);
});

test('an explicit executable overrides both installed and source runtimes and uses its own resource directory', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const sourceRoot = path.join(root, 'source');
  const app = await project(path.join(root, 'application')); await installed(extensionRoot); await staged(sourceRoot);
  const executable = await write(root, path.join('custom Designer & literal $', 'UICreator.exe'));
  const plan = await designerPlan(app, {extensionRoot, sourceRoot, executable, platform: 'win32', arch: 'x64'});
  assert.equal(plan.executable, executable);
  assert.equal(plan.cwd, path.dirname(executable));
  assert.equal(plan.env.UICREATOR_SESSION_DIR, path.join(await fs.realpath(app.root), '.creator', 'ui', 'session'));
  assert.equal(plan.env.UICREATOR_SESSION_DIR.startsWith(extensionRoot), false);
});

test('a missing explicit executable fails rather than silently falling back to another Designer', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const sourceRoot = path.join(root, 'source');
  const app = await project(path.join(root, 'application')); await installed(extensionRoot); await staged(sourceRoot);
  const executable = path.join(root, 'missing explicit runtime', 'UICreator.exe');
  await assert.rejects(designerPlan(app, {extensionRoot, sourceRoot, executable, platform: 'win32', arch: 'x64'}),
    error => {
      assert.ok(error instanceof Error);
      assert.match(error.message, /missing|not found|does not exist/i);
      assert.ok(error.message.includes(executable), 'Failure must identify the selected override');
      return true;
    });
});

test('a missing included runtime falls back to a complete staged source runtime', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension-without-runtime');
  const sourceRoot = path.join(root, 'source'); const app = await project(path.join(root, 'application'));
  const executable = await staged(sourceRoot);
  const plan = await designerPlan(app, {extensionRoot, sourceRoot, platform: 'win32', arch: 'x64'});
  assert.equal(plan.executable, executable);
  assert.equal(plan.cwd, path.dirname(executable));
  assert.deepEqual(plan, await sourceDesignerPlan(sourceRoot, app, 'win32', 'x64'),
    'The existing four-argument source planner remains compatible');
});

test('missing included and staged runtimes provide reinstall and explicit-path guidance', async t => {
  const root = await fixture(t); const app = await project(path.join(root, 'application'));
  await assert.rejects(designerPlan(app, {extensionRoot: path.join(root, 'extension'), sourceRoot: path.join(root, 'source'),
    platform: 'win32', arch: 'x64'}), error => {
    assert.ok(error instanceof Error);
    assert.match(error.message, /reinstall/i);
    assert.match(error.message, /uiDesignerPath|UI Designer Path/i);
    return true;
  });
});

test('included runtime selection follows host platform and architecture instead of choosing a Windows binary everywhere', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const app = await project(path.join(root, 'application'));
  const targets: [NodeJS.Platform, string, string][] = [
    ['win32', 'x64', 'windows-x64'], ['darwin', 'arm64', 'macos-arm64'], ['darwin', 'x64', 'macos-x64'],
    ['linux', 'arm64', 'linux-arm64'], ['linux', 'x64', 'linux-x64'],
  ];
  for (const [platform, arch, folder] of targets) {
    const executable = await installed(extensionRoot, folder);
    const plan = await designerPlan(app, {extensionRoot, platform, arch});
    assert.equal(plan.executable, executable, `${platform}/${arch}`);
    assert.equal(plan.cwd, path.dirname(executable));
    assert.equal(plan.env.UICREATOR_SESSION_DIR, path.join(await fs.realpath(app.root), '.creator', 'ui', 'session'));
  }
});

test('a Windows-only installed payload is not selected for a Linux host', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'extension'); const app = await project(path.join(root, 'application'));
  await installed(extensionRoot, 'windows-x64');
  await assert.rejects(designerPlan(app, {extensionRoot, platform: 'linux', arch: 'x64'}), /runtime|Designer|uiDesignerPath/i);
});

test('the included Designer reopens a complete owned Protobuf design and keeps project state outside the install directory', async t => {
  const root = await fixture(t); const extensionRoot = path.join(root, 'installed-extension');
  const app = await project(path.join(root, 'generated_application'), true); const executable = await installed(extensionRoot);
  const component = path.join(app.root, 'components', 'GeneratedUI');
  for (const name of ['ui.h', 'ui.cpp', 'CMakeLists.txt']) {await write(component, name);}
  await write(component, 'espos-ui.json', JSON.stringify({format: 1, generator: 'LVGL UI Creator ESPOS Export',
    integration: 'protobuf', files: ['ui.h', 'ui.cpp', 'CMakeLists.txt', 'project.json']}));
  const editable = await write(component, 'project.json', '{"canvas":{"width":800,"height":480},"obj":[]}');
  const plan = await designerPlan(app, {extensionRoot, platform: 'win32', arch: 'x64'});
  assert.deepEqual(plan.args, ['--espos-project', await fs.realpath(app.root), '--espos-format', 'protobuf', await fs.realpath(editable)]);
  assert.equal(plan.executable, executable);
  assert.equal(await fs.stat(path.join(extensionRoot, '.creator')).then(() => true, () => false), false);
  assert.equal(await fs.stat(path.join(app.root, '.creator')).then(() => true, () => false), false);
});
