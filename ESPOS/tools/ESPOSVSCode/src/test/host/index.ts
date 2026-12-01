import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as vscode from 'vscode';
import {parse} from 'yaml';
import type {ConfigurationEditor} from '../../configEditor';
import {projectKey} from '../../core';
import type {SourceDesignerPlan} from '../../designer';
import type {TracePlan} from '../../trace';
import type {QemuRuntime} from '../../qemu';
import type {QemuDebugger} from '../../qemuDebugger';
import type {DeviceWorkbench} from '../../deviceWorkbench';
import type {InspectionView} from '../../inspectionView';
import type {ProjectTests} from '../../projectTests';
import type {ProjectTools} from '../../projectTools';
import {runDeviceChecks} from './deviceChecks';
import {runProjectToolsChecks} from './projectToolsChecks';
import {runInspectionChecks} from './inspectionChecks';

async function until(check: () => boolean, message: string): Promise<void> {
  const start = Date.now();
  while (!check()) {
    if (Date.now() - start > 30000) {throw new Error(message);}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
}

export async function run(): Promise<void> {
  const workspace = process.env.ESPOS_HOST_WORKSPACE;
  const report = process.env.ESPOS_HOST_REPORT;
  assert.ok(workspace && report, 'Isolated test workspace is required.');
  const selected = path.join(workspace, 'app_selected');
  const other = path.join(workspace, 'app_alpha');
  const before = new Map<string, Buffer>();
  for (const project of [selected, other]) {
    for (const relative of ['espos.yaml', 'sdkconfig', '.creator/qemu/existing-session.txt']) {
      const file = path.join(project, relative); before.set(file, await fs.readFile(file));
    }
  }
  const extension = vscode.extensions.getExtension('rohmer.esp-os-tools');
  assert.ok(extension, 'Development extension must be discoverable.');
  const api = await extension.activate() as {refresh: () => Promise<void>; configurationEditor: ConfigurationEditor;
    qemuDebugger: QemuDebugger;
    deviceWorkbench: DeviceWorkbench; inspection: InspectionView; projectTests: ProjectTests; projectTools: ProjectTools;
    planUiDesigner: (argument?: unknown) => Promise<SourceDesignerPlan>;
    planQemu: (argument?: unknown) => Promise<QemuRuntime>;
    planTrace: (argument?: unknown, connectQemu?: boolean) => Promise<TracePlan>};
  assert.equal(extension.isActive, true);
  await api.refresh();
  const includedDesigner = path.join(extension.extensionPath, 'runtime', 'ui-creator', 'windows-x64', 'UICreator.exe');
  const includedTrace = path.join(extension.extensionPath, 'runtime', 'trace', 'windows-x64', 'ESPOSTrace.exe');
  const includedQemu = path.join(extension.extensionPath, 'runtime', 'qemu', 'windows-x64', 'qemu', 'bin', 'qemu-system-xtensa.exe');
  let includedDesignerVerified = false;
  let includedTraceVerified = false;
  let includedQemuVerified = false;
  if (process.platform === 'win32' && await fs.stat(includedDesigner).then(item => item.isFile(), () => false)) {
    const configuration = vscode.workspace.getConfiguration('espos', vscode.Uri.file(selected));
    const previousSource = configuration.get<string>('sourceRoot');
    const previousSdk = configuration.get<string>('idfPath');
    const previousCreator = configuration.get<string>('projectCreatorPath');
    const previousTracePort = configuration.get<number>('qemuTracePort');
    try {
      await configuration.update('sourceRoot', path.join(workspace, 'no-source-checkout'), vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('idfPath', path.join(workspace, 'no-sdk-installed'), vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('projectCreatorPath', path.join(workspace, 'no-desktop-creator.exe'), vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('qemuTracePort', 45987, vscode.ConfigurationTarget.WorkspaceFolder);
      for (const project of [selected, other]) {
        if (await fs.stat(includedQemu).then(item => item.isFile(), () => false)) {
          const runtime = await api.planQemu(project);
          assert.equal(projectKey(runtime.executable), projectKey(includedQemu));
          assert.equal(projectKey(runtime.dataDirectory), projectKey(path.resolve(path.dirname(includedQemu), '../share/qemu')));
          includedQemuVerified = true;
        }
        const plan = await api.planUiDesigner(project);
        assert.equal(projectKey(plan.executable), projectKey(includedDesigner));
        assert.equal(projectKey(plan.cwd), projectKey(path.dirname(includedDesigner)));
        assert.equal(projectKey(plan.args[1]), projectKey(project));
        assert.equal(plan.env.UICREATOR_SESSION_DIR, path.join(await fs.realpath(project), '.creator', 'ui', 'session'));
        if (await fs.stat(includedTrace).then(item => item.isFile(), () => false)) {
          const trace = await api.planTrace(project);
          assert.equal(projectKey(trace.executable), projectKey(includedTrace));
          assert.equal(projectKey(trace.cwd), projectKey(path.dirname(includedTrace)));
          assert.equal(trace.args[trace.args.indexOf('--qemu-default-port') + 1], '45987');
          assert.equal(trace.args[trace.args.indexOf('--serial-port') + 1], 'COM_TEST_ONLY');
          assert.equal(trace.args[trace.args.indexOf('--baud') + 1], '115200');
          assert.equal(trace.args.includes('--qemu-port'), false, 'Opening Trace Tools must not connect automatically.');
          const connected = await api.planTrace(project, true);
          assert.equal(connected.args[connected.args.indexOf('--qemu-port') + 1], '45987');
          includedTraceVerified = true;
        }
      }
      includedDesignerVerified = true;
    } finally {
      await configuration.update('sourceRoot', previousSource, vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('idfPath', previousSdk, vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('projectCreatorPath', previousCreator, vscode.ConfigurationTarget.WorkspaceFolder);
      await configuration.update('qemuTracePort', previousTracePort, vscode.ConfigurationTarget.WorkspaceFolder);
    }
  }
  const manifest = extension.packageJSON as {contributes: {commands: {command: string}[]}};
  const commands = await vscode.commands.getCommands(true);
  for (const command of manifest.contributes.commands) {assert.ok(commands.includes(command.command), `Missing ${command.command}`);}
  await vscode.commands.executeCommand('espos.selectProject', selected);
  await vscode.commands.executeCommand('espos.openConfiguration');
  assert.equal(path.normalize(vscode.window.activeTextEditor?.document.uri.fsPath ?? '').toLowerCase(), selected.toLowerCase() + path.sep + 'espos.yaml');
  const tasks = await vscode.tasks.fetchTasks({type: 'espos'});
  assert.ok(tasks.length > 0);
  const liveRoots = [selected, other].map(projectKey);
  assert.deepEqual(tasks.filter(task => task.definition.project && !liveRoots.includes(projectKey(String(task.definition.project))))
    .map(task => task.definition.project), [], 'Backups, tests and staging directories must not contribute projects or tasks.');
  const builds = tasks.filter(task => task.definition.action === 'build');
  assert.ok(builds.some(task => task.name.includes('app_selected')), 'Nested selected project must contribute a build task.');
  assert.ok(builds.some(task => task.name.includes('app_alpha')), 'Other detected projects must contribute tasks.');
  const implicit = builds.find(task => task.name === 'Implicit selected project build');
  assert.ok(implicit, 'Authored task should retain its configured label.');
  assert.ok(implicit.execution instanceof vscode.ProcessExecution);
  assert.equal(path.normalize(implicit.execution.options?.cwd ?? '').toLowerCase(), selected.toLowerCase());
  assert.ok(implicit.execution.args.includes('--action') && implicit.execution.args.includes('build'));
  assert.ok(!implicit.execution.args.includes('--build-dir'), 'Preset binaryDir must not be overridden by extension defaults.');
  const build = builds.find(task => task.definition.project === selected);
  assert.ok(build?.execution instanceof vscode.ProcessExecution);
  assert.ok(build.execution.args.includes(selected), 'Project path is one literal process argument.');
  const taskSettings = vscode.workspace.getConfiguration('espos', vscode.Uri.file(selected));
  for (const [flag, key] of [['--idf-path', 'idfPath'], ['--python', 'pythonPath'], ['--tools-path', 'toolsPath']] as const) {
    const position = build.execution.args.indexOf(flag);
    assert.ok(position >= 0, `The selected ${key} must be passed to the runner.`);
    assert.equal(projectKey(build.execution.args[position + 1]), projectKey(taskSettings.get<string>(key)!));
  }
  assert.equal(projectKey(build.execution.process), projectKey(taskSettings.get<string>('pythonPath')!));
  assert.ok(build.execution.args.some(argument => argument.endsWith('espos_runner.py')));
  const qemu = tasks.find(task => task.definition.action === 'qemu' && task.definition.project === selected);
  assert.ok(qemu?.execution instanceof vscode.ProcessExecution);
  assert.ok(qemu.execution.args.includes('--creator'));
  if (includedTraceVerified) {
    assert.equal(projectKey(qemu.execution.args[qemu.execution.args.indexOf('--trace-viewer') + 1]), projectKey(includedTrace), 'Enabled QEMU tracing must use the bundled viewer automatically.');
  }
  if (includedQemuVerified) {
    assert.equal(projectKey(qemu.execution.args[qemu.execution.args.indexOf('--qemu-executable') + 1]), projectKey(includedQemu));
    const debug = tasks.find(task => task.definition.action === 'qemu-debug' && task.definition.project === selected);
    assert.ok(debug?.execution instanceof vscode.ProcessExecution);
    assert.equal(debug.execution.args[debug.execution.args.indexOf('--gdb-port') + 1], '3333');
    assert.equal(projectKey(debug.execution.args[debug.execution.args.indexOf('--qemu-executable') + 1]), projectKey(includedQemu));
    const includedViewer = path.join(extension.extensionPath, 'runtime', 'qemu', 'windows-x64', 'viewer', 'ESPOSProjectCreator.exe');
    const configuration = vscode.workspace.getConfiguration('espos', vscode.Uri.file(selected));
    const previousCreator = configuration.get<string>('projectCreatorPath');
    try {
      await configuration.update('projectCreatorPath', '', vscode.ConfigurationTarget.WorkspaceFolder);
      const bundledTasks = await vscode.tasks.fetchTasks({type: 'espos'});
      const bundled = bundledTasks.find(task => task.definition.action === 'qemu' && task.definition.project === selected);
      assert.ok(bundled?.execution instanceof vscode.ProcessExecution);
      assert.equal(projectKey(bundled.execution.args[bundled.execution.args.indexOf('--creator') + 1]), projectKey(includedViewer));
    } finally {await configuration.update('projectCreatorPath', previousCreator, vscode.ConfigurationTarget.WorkspaceFolder);}
  }
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Activation/discovery must not start tasks.');
  await api.refresh();
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Refreshing must not execute tasks.');
  const breakpointIds = new Set(vscode.debug.breakpoints.map(breakpoint => breakpoint.id));
  const breakpointFile = path.join(selected, 'main.cpp');
  const breakpointDocument = await vscode.workspace.openTextDocument(vscode.Uri.file(breakpointFile));
  const breakpointEditor = await vscode.window.showTextDocument(breakpointDocument);
  breakpointEditor.selection = new vscode.Selection(2, 0, 2, 0);
  await vscode.commands.executeCommand('espos.openQemuDebugger');
  await until(() => (api.qemuDebugger.report()?.controlCount ?? 0) >= 6, 'The actual QEMU debugger webview did not render.');
  assert.equal(api.qemuDebugger.snapshot().status, 'idle');
  assert.equal(api.qemuDebugger.snapshot().canStop, false);
  try {
    await api.qemuDebugger.dispatch({type: 'addSource', file: breakpointFile, line: 2, condition: 'counter > 0'});
    let sourceBreakpoint = vscode.debug.breakpoints.find(item => item instanceof vscode.SourceBreakpoint && projectKey(item.location.uri.fsPath) === projectKey(breakpointFile) && item.location.range.start.line === 1);
    assert.ok(sourceBreakpoint instanceof vscode.SourceBreakpoint);
    assert.equal(sourceBreakpoint.condition, 'counter > 0');
    await api.qemuDebugger.dispatch({type: 'toggle', id: sourceBreakpoint.id, enabled: false});
    sourceBreakpoint = vscode.debug.breakpoints.find(item => item instanceof vscode.SourceBreakpoint && projectKey(item.location.uri.fsPath) === projectKey(breakpointFile) && item.location.range.start.line === 1);
    assert.equal(sourceBreakpoint?.enabled, false);
    await api.qemuDebugger.dispatch({type: 'condition', id: sourceBreakpoint!.id, condition: 'counter == 2'});
    assert.ok(vscode.debug.breakpoints.some(item => item instanceof vscode.SourceBreakpoint && item.condition === 'counter == 2' && !item.enabled));
    await api.qemuDebugger.dispatch({type: 'addFunction', name: 'app_main'});
    assert.ok(vscode.debug.breakpoints.some(item => item instanceof vscode.FunctionBreakpoint && item.functionName === 'app_main'));
    await api.qemuDebugger.dispatch({type: 'addCurrent'});
    assert.ok(vscode.debug.breakpoints.some(item => item instanceof vscode.SourceBreakpoint && projectKey(item.location.uri.fsPath) === projectKey(breakpointFile) && item.location.range.start.line === 2));
    const fromGutter = new vscode.SourceBreakpoint(new vscode.Location(vscode.Uri.file(breakpointFile), new vscode.Position(0, 0)), true, undefined, '2', 'counter: {counter}');
    vscode.debug.addBreakpoints([fromGutter]);
    assert.ok(api.qemuDebugger.snapshot().breakpoints.some(item => item.id === fromGutter.id && item.hitCondition === '2' && item.logMessage === 'counter: {counter}'));
    await api.qemuDebugger.dispatch({type: 'condition', id: fromGutter.id, condition: 'counter != 0'});
    assert.ok(vscode.debug.breakpoints.some(item => item.condition === 'counter != 0' && item.hitCondition === '2' && item.logMessage === 'counter: {counter}'));
    await until(() => (api.qemuDebugger.report()?.breakpointCount ?? 0) >= 4, 'The webview did not synchronize native breakpoint edits.');
    await assert.rejects(api.qemuDebugger.dispatch({type: 'addSource', file: breakpointFile, line: 0}), /Line/);
    await assert.rejects(api.qemuDebugger.dispatch({type: 'addFunction', name: ''}), /function|name/i);
    await assert.rejects(api.qemuDebugger.dispatch({type: 'control', action: 'stop'}), /QEMU/);
    const remove = api.qemuDebugger.snapshot().breakpoints.find(item => item.kind === 'function' && item.label === 'app_main');
    assert.ok(remove);
    await api.qemuDebugger.dispatch({type: 'remove', id: remove.id});
    assert.equal(vscode.debug.breakpoints.some(item => item.id === remove.id), false);
  } finally {vscode.debug.removeBreakpoints(vscode.debug.breakpoints.filter(item => !breakpointIds.has(item.id)));}
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Editing breakpoints must not start QEMU or a firmware build.');
  const launchUri = vscode.Uri.file(path.join(workspace, '.vscode', 'launch.json'));
  const launchDocument = await vscode.workspace.openTextDocument(launchUri);
  const originalLaunch = launchDocument.getText();
  await vscode.commands.executeCommand('espos.configureQemuDebugging', selected);
  assert.equal(launchDocument.isDirty, true, 'Debug profile edits use the normal save/undo workflow.');
  assert.ok(launchDocument.getText().includes('// Preserve existing debug profiles'));
  const launchProfiles = JSON.parse(launchDocument.getText().replace(/^\s*\/\/.*$/gm, '')).configurations;
  assert.ok(launchProfiles.some((profile: {type: string; project?: string}) => profile.type === 'espos-qemu' && profile.project === selected));
  assert.ok(launchProfiles.some((profile: {name: string; program?: string}) => profile.name === 'Existing debugger' && profile.program === 'keep.elf'));
  const configuredLaunch = launchDocument.getText();
  await api.qemuDebugger.dispatch({type: 'configureF5'});
  assert.equal(launchDocument.getText(), configuredLaunch, 'The panel F5 button must be wired and idempotent.');
  const restoreLaunch = new vscode.WorkspaceEdit();
  restoreLaunch.replace(launchUri, new vscode.Range(launchDocument.positionAt(0), launchDocument.positionAt(launchDocument.getText().length)), originalLaunch);
  assert.ok(await vscode.workspace.applyEdit(restoreLaunch));
  await launchDocument.save();
  const backup = path.join(selected, '.creator', 'regeneration-backups', 'regeneration-old', 'files');
  await vscode.commands.executeCommand('espos.selectProject', backup);
  await api.refresh();
  assert.ok((await vscode.tasks.fetchTasks({type: 'espos'})).every(task => !task.definition.project || projectKey(String(task.definition.project)) !== projectKey(backup)), 'A remembered backup selection must not be reinserted after filtering.');
  // Exercise the actual webview script, CSP and shared TextDocument editing for a source project.
  const sourceConfig = path.join(other, 'espos.yaml');
  await vscode.commands.executeCommand('espos.selectProject', other);
  await vscode.commands.executeCommand('espos.openLibraries');
  await until(() => api.configurationEditor.report(sourceConfig)?.sectionId === 'libraries', 'The embedded Libraries page did not render.');
  let settings = api.configurationEditor.snapshot(sourceConfig);
  assert.equal(settings?.generated, false, 'A source project needs no Creator metadata to edit features.');
  assert.ok((api.configurationEditor.report(sourceConfig)?.fieldCount ?? 0) >= 20, 'Library checkboxes must render in the webview.');
  const sourceDocument = await vscode.workspace.openTextDocument(sourceConfig);
  await api.configurationEditor.dispatch(sourceConfig, {type: 'change', path: ['libraries', 'vault'], value: true});
  assert.equal(sourceDocument.isDirty, true, 'Form changes participate in normal VS Code unsaved document handling.');
  assert.deepEqual(await fs.readFile(sourceConfig), before.get(sourceConfig), 'Form changes must not save until requested.');
  await api.configurationEditor.dispatch(sourceConfig, {type: 'change', path: ['wifi', 'enabled'], value: true});
  await vscode.commands.executeCommand('undo');
  await until(() => parse(sourceDocument.getText()).wifi.enabled === false, 'Undo did not restore the source setting.');
  await vscode.commands.executeCommand('redo');
  await until(() => parse(sourceDocument.getText()).wifi.enabled === true, 'Redo did not reapply the source setting.');
  await api.configurationEditor.dispatch(sourceConfig, {type: 'save'});
  const editedText = await fs.readFile(sourceConfig, 'utf8');
  const edited = parse(editedText);
  assert.equal(edited.libraries.vault, true);
  assert.equal(edited.wifi.enabled, true);
  assert.equal(edited.application_extension.keep, 'unchanged');
  assert.ok(editedText.includes('# Keep this project comment'));
  await assert.rejects(api.configurationEditor.dispatch(sourceConfig, {type: 'change', path: ['libraries', 'vault'], value: 'false'}), /boolean/);
  assert.equal(parse(sourceDocument.getText()).libraries.vault, true, 'Rejected form values cannot overwrite accepted settings.');
  await vscode.commands.executeCommand('espos.openLvglSetup');
  await until(() => api.configurationEditor.report(sourceConfig)?.sectionId === 'lvgl', 'The embedded LVGL page did not render.');
  assert.ok(api.configurationEditor.snapshot(sourceConfig)?.sections.find(section => section.id === 'lvgl')?.fields.some(field => field.path.join('.') === 'lvgl.draw_buffers_in_psram'));
  await vscode.commands.executeCommand('espos.openProjectCreator');
  await until(() => api.configurationEditor.report(sourceConfig)?.sectionId === 'project', 'Project Creator did not open the selected source project.');
  // An external edit updates the form instead of being replaced by a stale snapshot.
  const edit = new vscode.WorkspaceEdit();
  edit.replace(sourceDocument.uri, new vscode.Range(0, 0, sourceDocument.lineCount, 0), before.get(sourceConfig)!.toString('utf8'));
  assert.ok(await vscode.workspace.applyEdit(edit));
  assert.equal(api.configurationEditor.snapshot(sourceConfig)?.sections.find(section => section.id === 'libraries')?.fields.find(field => field.path.at(-1) === 'vault')?.value, false);
  await sourceDocument.save();
  await vscode.commands.executeCommand('espos.selectProject', selected);
  await vscode.commands.executeCommand('espos.configureProject');
  const generatedConfig = path.join(selected, 'espos.yaml');
  await until(() => api.configurationEditor.report(generatedConfig)?.sectionId === 'project', 'The generated project editor did not render.');
  settings = api.configurationEditor.snapshot(generatedConfig);
  assert.equal(settings?.generated, true);
  assert.equal(settings?.sections.find(section => section.id === 'project')?.fields.find(field => field.path.join('.') === 'espos.name')?.readOnly, true);
  assert.equal(vscode.tasks.taskExecutions.length, 0, 'Opening and saving settings must not launch builds, native applications or QEMU.');
  const completion = new Promise<number | undefined>((resolve, reject) => {
    const timeout = setTimeout(() => {listener.dispose(); reject(new Error('Validation task did not complete.'));}, 30000);
    const listener = vscode.tasks.onDidEndTaskProcess(event => {
      if (event.execution.task.definition.action === 'validate') {clearTimeout(timeout); listener.dispose(); resolve(event.exitCode);}
    });
  });
  await vscode.commands.executeCommand('espos.validateConfiguration');
  assert.equal(await completion, 0, 'The real task process must complete read-only validation successfully.');
  await runProjectToolsChecks(api, workspace, selected);
  await runDeviceChecks(api, workspace);
  await runInspectionChecks(api, workspace, selected);
  for (const [file, bytes] of before) {assert.deepEqual(await fs.readFile(file), bytes, `Unexpected mutation: ${file}`);}
  assert.equal(await fs.stat(path.join(selected, 'build')).then(() => true, () => false), false);
  assert.equal(await fs.stat(path.join(selected, 'custom-build')).then(() => true, () => false), false);
  await fs.writeFile(report, JSON.stringify({status: 'passed', extension: extension.id, commandCount: manifest.contributes.commands.length,
    detectedProjects: 2, selectedNestedProject: selected, taskCount: tasks.length, authoredTaskUsesSelection: true,
    nativePresetPreserved: true, actualValidationProcessExitCode: 0, embeddedSourceAndGeneratedEditorPassed: true,
    realWebviewLibrariesAndLvglRendered: true, formSavePreservesCommentsAndUnknownFields: true,
    standardUndoAndRedoPassed: true,
    archivedProjectsExcluded: true, rememberedBackupNotRestored: true,
    selectedSdkPythonAndToolsOverrideStaleProjectSettings: true,
    includedDesignerWorksWithoutSourceSdkOrDesktopCreator: includedDesignerVerified,
    includedTraceWorksWithoutSourceSdkOrDesktopCreator: includedTraceVerified,
    includedQemuWorksWithoutSourceSdkOrDesktopCreator: includedQemuVerified,
    qemuDebuggerRenderedAndNativeBreakpointsSynchronized: true,
    qemuDebugProfilePreservesCommentsAndExistingProfiles: true,
    deviceWorkbenchMockRequestsAndSecretsPassed: true,
    testExplorerAndLibraryCorpusTrieViewsPassed: true,
    buildCrashAndFilesystemInspectionViewsPassed: true,
    configurationAndQemuFixturesUnchanged: true,
    noBuildFlashMonitorOrQemuWasRun: true}, null, 2) + '\n');
}
