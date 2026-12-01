import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as vscode from 'vscode';
import type {ProjectTests} from '../../projectTests';
import type {ProjectTools} from '../../projectTools';

async function until(check: () => boolean, message: string): Promise<void> {
  const start = Date.now();
  while (!check()) {
    if (Date.now() - start > 30000) {throw new Error(message);}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
}

/** Exercise the installed webview, local examples and native Test Explorer
 * catalog without running a suite, launching a desktop tool or generating data. */
export async function runProjectToolsChecks(api: {projectTests: ProjectTests; projectTools: ProjectTools}, workspace: string, selected: string): Promise<void> {
  assert.ok(path.isAbsolute(workspace) && path.isAbsolute(selected));
  await vscode.commands.executeCommand('espos.selectProject', selected);
  await api.projectTests.refresh();
  const suites = api.projectTests.snapshot();
  assert.ok(suites.length > 0, 'Test Explorer should discover the source checkout host suites.');
  assert.ok(suites.length < 1000, 'Host test discovery must remain bounded.');
  assert.ok(suites.some(item => item.kind === 'library'), 'Extracted library contract suites should be available.');
  assert.ok(suites.some(item => item.kind === 'python'), 'Python validation suites should be available.');
  assert.ok(suites.some(item => item.kind === 'native'), 'Native CTest suites should be available.');
  assert.equal(api.projectTests.controller.items.size, suites.length);
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Discovering tests must not build firmware or start QEMU.');

  await api.projectTools.open('libraries');
  await until(() => api.projectTools.report()?.page === 'libraries' && (api.projectTools.report()?.libraryCount ?? 0) > 0,
    'The actual library browser did not render its catalog.');
  const catalog = api.projectTools.snapshot();
  assert.ok(catalog.source && path.isAbsolute(catalog.source));
  assert.ok(catalog.libraries.some(library => library.id === 'grasp' && library.docs.length > 0));
  assert.ok(catalog.libraries.some(library => library.examples.length > 0));
  assert.equal(catalog.busy, false);

  const exampleLibrary = catalog.libraries.find(library => library.examples.some(example => /\.(?:c|cpp)$/i.test(example.path)));
  assert.ok(exampleLibrary, 'A documented native example should be available.');
  const example = exampleLibrary.examples.find(item => /\.(?:c|cpp)$/i.test(item.path))!;
  const originalExample = await fs.readFile(example.path);
  const originalStamp = (await fs.stat(example.path)).mtimeMs;
  const target = path.join(selected, 'examples', exampleLibrary.id, path.relative(path.join(exampleLibrary.root, 'examples'), example.path));
  assert.equal(await fs.stat(target).then(() => true, () => false), false, 'The fixture should not already contain this example.');
  await api.projectTools.dispatch({type: 'copyExample', path: example.path});
  assert.deepEqual(await fs.readFile(target), originalExample, 'A project-local example must be copied byte for byte.');
  assert.deepEqual(await fs.readFile(example.path), originalExample, 'The pinned source example must stay unchanged.');
  assert.equal((await fs.stat(example.path)).mtimeMs, originalStamp);
  await assert.rejects(api.projectTools.dispatch({type: 'copyExample', path: example.path}), /already exists|not overwritten/);
  assert.deepEqual(await fs.readFile(target), originalExample, 'A repeated copy must not replace project files.');
  await assert.rejects(api.projectTools.dispatch({type: 'openDocument', path: path.join(workspace, 'unknown-file.cpp')}), /catalog/);

  await api.projectTools.open('corpus');
  await until(() => api.projectTools.report()?.page === 'corpus' && (api.projectTools.report()?.toolCount ?? 0) >= 7,
    'The corpus and keyboard tool launchers did not render.');
  assert.equal(api.projectTools.snapshot().busy, false);
  assert.ok(api.projectTools.snapshot().tools.some(tool => tool.id === 'gbu'));
  assert.ok(api.projectTools.snapshot().tools.some(tool => tool.id === 'keyboard'));
  assert.ok(api.projectTools.snapshot().tools.some(tool => tool.id === 'workbench'));

  const model = path.join(catalog.source, 'Trie', 'enUS16.ngtr');
  const originalModel = await fs.readFile(model);
  await api.projectTools.dispatch({type: 'inspect', file: model});
  await until(() => api.projectTools.report()?.page === 'trie', 'The trie inspector did not render.');
  const inspected = api.projectTools.snapshot().trie;
  assert.ok(inspected);
  assert.equal(inspected.bytes, originalModel.length);
  assert.equal(inspected.withinBudget, true);
  assert.ok(inspected.unigrams > 0 && inspected.bigrams > 0 && inspected.trigrams > 0);
  assert.ok(inspected.samples.length > 0 && inspected.samples.length <= 100);
  assert.deepEqual(await fs.readFile(model), originalModel, 'Inspecting a model must not modify it.');
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Catalog, example and model actions must not launch a process.');
}
