import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as vscode from 'vscode';
import {InspectionView} from '../../inspectionView';
import {EspProject, readProject} from '../../core';

async function until(check: () => boolean, message: string): Promise<void> {
  const deadline = Date.now() + 15000;
  while (!check()) {if (Date.now() > deadline) {throw new Error(message);} await new Promise(resolve => setTimeout(resolve, 75));}
}

export async function runInspectionChecks(api: {inspection: InspectionView}, workspace: string, selected: string): Promise<void> {
  await vscode.commands.executeCommand('espos.openSizeAnalysis');
  await until(() => api.inspection.report()?.section === 'size', 'Installed build analyzer did not render.');
  await vscode.commands.executeCommand('espos.openCrashAnalyzer');
  await until(() => api.inspection.report()?.section === 'crash', 'Installed crash analyzer did not render.');
  await vscode.commands.executeCommand('espos.previewFatAssets');
  await until(() => api.inspection.report()?.section === 'assets', 'Installed asset preview did not render.');

  const extension = vscode.extensions.getExtension('rohmer.esp-os-tools')!;
  const memory = new Map<string, unknown>();
  const context = {extensionUri: extension.extensionUri, workspaceState: {
    get: (key: string) => memory.get(key), update: async (key: string, value: unknown) => {memory.set(key, value);},
  }} as unknown as vscode.ExtensionContext;
  const config = path.join(workspace, 'inspection-fixture.yaml');
  const assets = path.join(workspace, 'inspection-assets'); await fs.mkdir(assets);
  await fs.writeFile(path.join(assets, 'hello.txt'), 'Hello');
  await fs.writeFile(config, `espos:\n  name: fixture\nfat_filesystem:\n  content_directory: ${JSON.stringify(assets)}\n  partition_size_kib: 64\n`);
  const project: EspProject = {...await readProject(selected), config};
  let currentProject = project;
  const source = path.join(selected, 'main.cpp');
  let total = 100, builds = 0, inspections = 0, delay: Promise<void> | undefined;
  const view = new InspectionView(context, {project: async () => currentProject, error: error => {throw error;}, build: async () => {builds++;},
    inspect: async mode => {
      inspections++;
      if (delay) {await delay;}
      return mode === 'crash' ? {text: `#0 app_main at ${source}:2\n`, elfFile: path.join(selected, 'app.elf')} :
        {mapFile: path.join(selected, 'build/app.map'), target: 'esp32s3', summary: {total_size: total, layout: [{name: 'DRAM', total: 1000, used: total, free: 1000 - total}]},
          components: {'app.a': {size: total, memory_types: {DRAM: {size: total}}}}, files: {'main.cpp.obj': {size: total, memory_types: {DRAM: {size: total}}}}};
    }});
  try {
    await view.open('size'); await until(() => view.report()?.section === 'size', 'Size fixture did not render.');
    assert.equal(inspections, 0, 'Opening inspection must not execute an SDK tool.');
    await view.dispatch({type: 'analyze'});
    await until(() => view.report()?.rowCount === 1, 'Size result table did not render.');
    assert.equal(view.snapshot().size?.totalBytes, 100);
    total = 150; await view.dispatch({type: 'analyze'});
    assert.equal(view.snapshot().size?.components[0].delta, 50);
    await view.dispatch({type: 'baseline'});
    total = 160; await view.dispatch({type: 'analyze'});
    assert.equal(view.snapshot().size?.components[0].delta, 10);
    await view.open('crash', path.join(workspace, 'saved.dump'));
    await view.dispatch({type: 'analyze'});
    await until(() => view.report()?.section === 'crash' && view.report()?.rowCount === 1, 'Crash source links did not render.');
    assert.equal(view.snapshot().locations[0].line, 2);
    await view.dispatch({type: 'source', index: 0});
    assert.equal(vscode.window.activeTextEditor?.selection.active.line, 1);
    await view.open('assets'); await view.dispatch({type: 'analyze'});
    await until(() => view.report()?.section === 'assets' && view.report()?.rowCount === 1, 'FAT asset table did not render.');
    assert.equal(view.snapshot().assets?.sourceBytes, 5);
    assert.equal(view.snapshot().assets?.partitionBytes, 65536);
    assert.equal(builds, 0, 'Previewing assets must not build firmware.');
    await view.dispatch({type: 'buildAssets'}); assert.equal(builds, 1);
    currentProject = {...project, root: path.join(workspace, 'another project')};
    await view.open('size');
    assert.equal(view.snapshot().size, undefined, 'Switching projects must clear stale build reports.');
    assert.equal(view.snapshot().elfFile, '', 'Switching projects must clear the previous ELF choice.');
    assert.equal(view.snapshot().coreFile, '', 'Switching projects must clear the previous crash.');
    let finish!: () => void;
    delay = new Promise(resolve => {finish = resolve;});
    const pending = view.dispatch({type: 'analyze'});
    await until(() => view.snapshot().busy, 'The inspection did not start.');
    currentProject = project;
    await assert.rejects(view.open('size'), /running inspection before switching/);
    finish(); await pending;
  } finally {view.dispose();}
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'The inspection host checks must not start real builds or QEMU.');
}
