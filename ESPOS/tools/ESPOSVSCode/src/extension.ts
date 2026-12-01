import * as vscode from 'vscode';
import * as path from 'node:path';
import * as fs from 'node:fs/promises';
import {randomUUID} from 'node:crypto';
import {execFile, spawn} from 'node:child_process';
import {promisify} from 'node:util';
import {ConfigurationEditor} from './configEditor';
import {regenerationArguments} from './regeneration';
import {isProjectDiscoveryCandidate, projectDiscoveryExclude} from './discovery';
import {inferToolsRoot, matchingInstalledToolchain} from './toolchain';
import {designerPlan, DesignerRuntimeUnavailable} from './designer';
import {traceExecutable, tracePlan, TraceRuntimeUnavailable} from './trace';
import {qemuRuntime, qemuDebugConfiguration, QemuRuntimeUnavailable} from './qemu';
import {QemuDebugger} from './qemuDebugger';
import {qemuLaunchProfile, mergeQemuLaunchProfile} from './debugProfiles';
import {DeviceWorkbench} from './deviceWorkbench';
import {InspectionView} from './inspectionView';
import {ProjectTests} from './projectTests';
import {ProjectTools} from './projectTools';
import {captureProcess} from './processCapture';
import {CreatorPage, EspProject, NativeAction, ToolSettings, choosePython, creatorArguments,
  creatorExecutable, defaultSettings, expandPath, findSourceRoot, isFile, nativeActions, object,
  optionalJson, projectKey, projectSdkPath, readProject, runnerArguments, sdkSelection, validProjectName} from './core';

const execFileAsync = promisify(execFile);
const labels: Record<NativeAction, string> = {configure: 'Configure', build: 'Build', flash: 'Build and flash',
  monitor: 'Serial monitor', menuconfig: 'Menuconfig', qemu: 'Build and run QEMU', 'qemu-debug': 'Build and debug QEMU', validate: 'Validate configuration'};
interface TaskDefinition extends vscode.TaskDefinition {type: 'espos'; action: NativeAction; project?: string; serialPort?: string; buildDirectory?: string; debugSession?: string;}
type Item = vscode.TreeItem & {children?: Item[];};

class Controller implements vscode.Disposable, vscode.TreeDataProvider<Item>, vscode.TaskProvider {
  readonly editor: ConfigurationEditor;
  readonly debugger: QemuDebugger;
  readonly deviceWorkbench: DeviceWorkbench;
  readonly inspection: InspectionView;
  readonly projectTests: ProjectTests;
  readonly projectTools: ProjectTools;
  readonly output = vscode.window.createOutputChannel('ESP-OS');
  private readonly changed = new vscode.EventEmitter<Item | undefined>();
  readonly onDidChangeTreeData = this.changed.event;
  private readonly status = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 40);
  private readonly disposables: vscode.Disposable[] = [];
  private readonly running = new Map<vscode.TaskExecution, {project: string; label: string}>();
  private readonly debugTasks = new Map<string, vscode.TaskExecution>();
  private readonly pendingDebugTimers = new Map<string, NodeJS.Timeout>();
  private projects: EspProject[] = [];
  private selected?: EspProject;
  private refreshTimer?: NodeJS.Timeout;
  private disposed = false;

  constructor(readonly context: vscode.ExtensionContext) {
    this.editor = new ConfigurationEditor(context, {
      validate: project => this.run('validate', project.root),
      configure: project => this.run('configure', project.root),
      regenerate: project => this.regenerate(project.root),
      saved: () => this.refresh(), error: error => this.logError(error),
    });
    this.debugger = new QemuDebugger(context, {start: () => this.debugQemu(),
      configure: () => this.configureQemuDebugging(), error: error => this.logError(error), selectedProject: () => this.selected?.root});
    this.inspection = new InspectionView(context, {project: () => this.project(),
      inspect: (mode, options, cancellation) => this.inspectArtifact(mode, options, cancellation),
      build: () => this.run('build'), error: error => this.logError(error)});
    this.deviceWorkbench = new DeviceWorkbench(context, {project: () => this.project(), error: error => this.logError(error),
      decodeCrash: file => this.inspection.open('crash', file), previewAssets: () => this.inspection.open('assets')});
    this.projectTests = new ProjectTests(context, {projects: async () => [...this.projects],
      source: project => this.source(project), python: async project => choosePython(await this.executionSettings(project), project, this.base(project)),
      error: error => this.logError(error)});
    this.projectTools = new ProjectTools(context, {project: () => this.project(), source: project => this.source(project), error: error => this.logError(error)});
    this.status.command = 'espos.selectProject';
    this.status.name = 'ESP-OS selected project';
    this.disposables.push(this.output, this.changed, this.status, this.editor, this.debugger,
      this.deviceWorkbench, this.inspection, this.projectTests, this.projectTools,
      vscode.tasks.registerTaskProvider('espos', this),
      vscode.tasks.onDidStartTask(event => {
        const task = event.execution.task;
        if (task.source !== 'ESP-OS' || !['espos', 'espos-regenerate'].includes(task.definition.type)) {return;}
        const cwd = task.execution instanceof vscode.ProcessExecution ? task.execution.options?.cwd : undefined;
        const project = typeof cwd === 'string' ? cwd : String(task.definition.project ?? '');
        const conflict = [...this.running.values()].some(other => projectKey(other.project) === projectKey(project));
        if (conflict) {
          event.execution.terminate();
          void vscode.window.showErrorMessage('ESP-OS: Another ESP-OS task is already running for this project. Stop that task first.');
          return;
        }
        this.running.set(event.execution, {project, label: task.name});
        this.changed.fire(undefined);
      }),
      vscode.tasks.onDidEndTask(event => {
        if (this.running.delete(event.execution)) {this.changed.fire(undefined);}
        for (const [token, task] of this.debugTasks) {
          if (task === event.execution) {this.releaseDebugTask(token, false);}
        }
      }),
      vscode.debug.onDidStartDebugSession(session => {
        const token: unknown = session.configuration.__esposQemuSession;
        if (typeof token === 'string') {
          clearTimeout(this.pendingDebugTimers.get(token));
          this.pendingDebugTimers.delete(token);
        }
      }),
      vscode.debug.onDidTerminateDebugSession(session => {
        const token: unknown = session.configuration.__esposQemuSession;
        if (typeof token === 'string') {this.releaseDebugTask(token, true);}
      }),
      vscode.workspace.onDidChangeWorkspaceFolders(() => this.scheduleRefresh()),
      vscode.workspace.onDidChangeConfiguration(event => {
        if (event.affectsConfiguration('espos') || event.affectsConfiguration('idf')) {this.scheduleRefresh();}
      }));
    const watcher = vscode.workspace.createFileSystemWatcher('**/{espos.yaml,project.json,CMakePresets.json}');
    const refreshForProjectFile = (uri: vscode.Uri): void => {
      const folder = vscode.workspace.getWorkspaceFolder(uri);
      if (folder && isProjectDiscoveryCandidate(path.join(path.dirname(uri.fsPath), 'espos.yaml'), folder.uri.fsPath)) {this.scheduleRefresh();}
    };
    this.disposables.push(watcher, watcher.onDidChange(refreshForProjectFile),
      watcher.onDidCreate(refreshForProjectFile), watcher.onDidDelete(refreshForProjectFile));
    for (const execution of vscode.tasks.taskExecutions) {
      const task = execution.task;
      if (task.source !== 'ESP-OS' || !['espos', 'espos-regenerate'].includes(task.definition.type)) {continue;}
      const cwd = task.execution instanceof vscode.ProcessExecution ? task.execution.options?.cwd : undefined;
      this.running.set(execution, {project: typeof cwd === 'string' ? cwd : String(task.definition.project ?? ''), label: task.name});
      if (typeof task.definition.debugSession === 'string') {this.debugTasks.set(task.definition.debugSession, execution);}
    }
  }
  dispose(): void {
    this.disposed = true;
    if (this.refreshTimer) {clearTimeout(this.refreshTimer);}
    for (const timer of this.pendingDebugTimers.values()) {clearTimeout(timer);}
    // Running user tasks belong to VS Code's Tasks UI and are not killed on reload.
    for (const disposable of this.disposables) {disposable.dispose();}
  }
  private scheduleRefresh(): void {
    if (this.refreshTimer) {clearTimeout(this.refreshTimer);}
    this.refreshTimer = setTimeout(() => void this.refresh().catch(error => this.logError(error)), 250);
  }
  private logError(error: unknown): void {this.output.appendLine(error instanceof Error ? error.message : String(error));}
  private releaseDebugTask(token: string, terminate: boolean): void {
    clearTimeout(this.pendingDebugTimers.get(token));
    this.pendingDebugTimers.delete(token);
    const task = this.debugTasks.get(token);
    this.debugTasks.delete(token);
    if (terminate) {task?.terminate();}
  }
  private folder(project = this.selected): vscode.WorkspaceFolder | undefined {
    return project ? vscode.workspace.getWorkspaceFolder(vscode.Uri.file(project.root)) : vscode.workspace.workspaceFolders?.[0];
  }
  settings(project = this.selected): ToolSettings {
    const config = vscode.workspace.getConfiguration('espos', project ? vscode.Uri.file(project.root) : this.folder()?.uri);
    const result = {...defaultSettings};
    for (const key of Object.keys(defaultSettings) as (keyof ToolSettings)[]) {
      const value: unknown = config.get(key);
      if (typeof value === typeof defaultSettings[key]) {(result as unknown as Record<string, unknown>)[key] = value;}
    }
    return result;
  }
  private base(project = this.selected): string {return this.folder(project)?.uri.fsPath ?? project?.root ?? process.cwd();}
  private async executionSettings(project: EspProject): Promise<ToolSettings> {
    const settings = this.settings(project);
    const raw = await optionalJson(path.join(project.root, '.vscode', 'settings.json'));
    const generated = object(raw['cmake.environment']);
    const idf = vscode.workspace.getConfiguration('idf', vscode.Uri.file(project.root));
    if (!settings.idfPath) {
      const selectedProject = projectSdkPath(raw, project.root);
      const selected = sdkSelection(idf.get('currentSetup'));
      const conventional = sdkSelection(idf.get(process.platform === 'win32' ? 'espIdfPathWin' : 'espIdfPath'));
      settings.idfPath = selectedProject || (selected ? expandPath(selected, this.base(project)) : '') ||
        (conventional ? expandPath(conventional, this.base(project)) : '');
    }
    const projectTools = raw[process.platform === 'win32' ? 'idf.toolsPathWin' : 'idf.toolsPath'] ?? generated.IDF_TOOLS_PATH;
    const conventionalTools: unknown = idf.get(process.platform === 'win32' ? 'toolsPathWin' : 'toolsPath');
    const toolsRoots = [[settings.toolsPath, this.base(project)], [projectTools, project.root],
      [conventionalTools, this.base(project)]].flatMap(([value, base]) =>
      typeof value === 'string' && value ? [expandPath(value, String(base))] : []);
    const installed = settings.idfPath ? await matchingInstalledToolchain(expandPath(settings.idfPath, this.base(project)), toolsRoots) : undefined;
    // EIM records the Python environment belonging to this exact SDK. A global
    // Python/default tools directory may instead belong to an older install.
    if (!settings.pythonPath && installed) {settings.pythonPath = installed.pythonPath;}
    if (!settings.pythonPath && !generated.IDF_PYTHON_ENV_PATH && !raw['idf.pythonBinPathWin'] && !raw['idf.pythonBinPath']) {
      const python: unknown = idf.get(process.platform === 'win32' ? 'pythonBinPathWin' : 'pythonBinPath');
      if (typeof python === 'string') {settings.pythonPath = python;}
    }
    if (!settings.pythonPath) {
      const executable = await choosePython(settings, project, this.base(project));
      if (path.isAbsolute(executable)) {settings.pythonPath = executable;}
    }
    if (!settings.toolsPath) {
      const paired = inferToolsRoot(settings.pythonPath) || installed?.toolsPath;
      if (paired) {settings.toolsPath = paired;}
      else if (typeof projectTools === 'string') {settings.toolsPath = expandPath(projectTools, project.root);}
      else if (typeof conventionalTools === 'string') {settings.toolsPath = conventionalTools;}
    }
    return settings;
  }
  async refresh(): Promise<void> {
    const configs = new Map<string, string>();
    const addConfig = (config: string, folder: vscode.WorkspaceFolder): void => {
      if (isProjectDiscoveryCandidate(config, folder.uri.fsPath)) {configs.set(projectKey(config), config);}
    };
    for (const folder of vscode.workspace.workspaceFolders ?? []) {
      const found = await vscode.workspace.findFiles(new vscode.RelativePattern(folder, '**/espos.yaml'), projectDiscoveryExclude, 100);
      for (const uri of found) {if (uri.scheme === 'file') {addConfig(uri.fsPath, folder);}}
    }
    const remembered = this.context.workspaceState.get<string>('selectedProject');
    for (const root of [this.selected?.root, remembered]) {
      const folder = root ? this.folder({root} as EspProject) : undefined;
      if (root && folder && await isFile(path.join(root, 'espos.yaml'))) {addConfig(path.join(root, 'espos.yaml'), folder);}
    }
    const projects: EspProject[] = [];
    for (const config of [...configs.values()].sort()) {
      try {projects.push(await readProject(config));}
      catch (error) {this.logError(error);}
    }
    if (this.disposed) {return;}
    this.projects = projects;
    const chosen = this.selected?.root ?? remembered;
    this.selected = projects.find(project => chosen && projectKey(project.root) === projectKey(chosen)) ?? projects[0];
    if (this.selected) {
      await this.context.workspaceState.update('selectedProject', this.selected.root);
      this.status.text = `$(circuit-board) ESP-OS: ${this.selected.name}`;
      this.status.tooltip = `${this.selected.root}\n${this.selected.profile} · ${this.selected.target || 'target from SDK'}\nClick to select project.`;
      this.status.show();
    } else {this.status.hide();}
    this.changed.fire(undefined);
    await this.debugger.refresh();
  }
  async selectProject(argument?: unknown): Promise<void> {
    if (argument instanceof vscode.Uri || typeof argument === 'string') {
      const value = argument instanceof vscode.Uri ? argument.fsPath : argument;
      const project = await readProject(value);
      if (!vscode.workspace.getWorkspaceFolder(vscode.Uri.file(project.root))) {
        await vscode.commands.executeCommand('vscode.openFolder', vscode.Uri.file(project.root), {forceNewWindow: false});
        return;
      }
      this.selected = project;
      if (!this.projects.some(item => item.root === project.root)) {this.projects.push(project);}
      await this.context.workspaceState.update('selectedProject', project.root);
      await this.refresh();
      return;
    }
    const pick = await vscode.window.showQuickPick([
      ...this.projects.map(project => ({label: project.name, description: project.root, project})),
      {label: 'Browse for an ESP-OS project…', description: '', project: undefined},
    ], {title: 'ESP-OS: Select project', placeHolder: 'Choose the project whose build, device, and settings to use'});
    if (!pick) {return;}
    if (pick.project) {await this.selectProject(pick.project.root); return;}
    const directory = await vscode.window.showOpenDialog({title: 'Select directory containing espos.yaml', canSelectFolders: true, canSelectFiles: false, canSelectMany: false});
    if (directory?.[0]) {await this.selectProject(directory[0]);}
  }
  private async project(argument?: unknown): Promise<EspProject> {
    if (argument instanceof vscode.Uri || typeof argument === 'string') {
      return readProject(argument instanceof vscode.Uri ? argument.fsPath : argument);
    }
    if (!this.selected) {await this.selectProject();}
    if (!this.selected) {throw new Error('Select an ESP-OS project containing espos.yaml first.');}
    return readProject(this.selected.root);
  }
  private async source(project?: EspProject, prompt = false): Promise<string | undefined> {
    const settings = this.settings(project);
    if (settings.sourceRoot) {
      const explicit = await findSourceRoot([expandPath(settings.sourceRoot, this.base(project))]);
      if (!explicit) {throw new Error('ESP-OS source root must contain tools/ESPOSProjectCreator and tools/python/espos_config.py.');}
      return explicit;
    }
    const source = await findSourceRoot([project?.root ?? '', this.context.globalState.get<string>('lastSourceRoot') ?? '',
      ...(vscode.workspace.workspaceFolders ?? []).map(folder => folder.uri.fsPath)]);
    if (source || !prompt) {return source;}
    const selected = await vscode.window.showOpenDialog({title: 'Select your ESP-OS source checkout', canSelectFolders: true, canSelectFiles: false, canSelectMany: false});
    if (!selected?.[0]) {return undefined;}
    const found = await findSourceRoot([selected[0].fsPath]);
    if (!found) {throw new Error('The selected directory is not an ESP-OS source checkout.');}
    await this.context.globalState.update('lastSourceRoot', found);
    return found;
  }
  private async creator(project?: EspProject): Promise<{source: string; executable: string} | undefined> {
    const source = await this.source(project, true);
    if (!source) {return undefined;}
    const executable = await creatorExecutable(source, this.settings(project).projectCreatorPath, this.base(project));
    if (!executable) {throw new Error('Build ESPOS/tools/ESPOSProjectCreator first, or set ESP-OS: Project Creator Path in Settings.');}
    return {source, executable};
  }
  private async requireLoader(executable: string): Promise<void> {
    const {stdout} = await execFileAsync(executable, ['--help'], {windowsHide: true, timeout: 15000, maxBuffer: 1024 * 1024});
    if (!stdout.includes('--load-project')) {
      throw new Error('This Project Creator build cannot load projects safely. Rebuild it from the current ESP-OS source or select the compatible build under build/project-creator-vscode.');
    }
  }
  private async launch(executable: string, args: string[], cwd: string, environment: Record<string, string> = {}): Promise<void> {
    await new Promise<void>((resolve, reject) => {
      // LVGL's first ShowWindow call honors the startup visibility flag. These
      // are GUI applications; hiding their process also hides their main window.
      const child = spawn(executable, args, {cwd, env: {...process.env, ...environment}, windowsHide: false, detached: true, stdio: 'ignore'});
      child.once('error', reject);
      child.once('spawn', () => {child.unref(); resolve();});
    });
    this.output.appendLine(`Opened ${executable}.`);
  }
  async openCreator(page: CreatorPage = 'project', argument?: unknown, selected = true): Promise<void> {
    const project = selected ? await this.project(argument) : undefined;
    const tool = await this.creator(project);
    if (!tool) {return;}
    if (project) {await this.requireLoader(tool.executable);}
    const args = creatorArguments(tool.source, project, page);
    if (project) {
      const settings = await this.executionSettings(project);
      if (settings.serialPort) {args.push('--port', settings.serialPort);}
      args.push('--baud', String(settings.monitorBaudRate), '--qemu-trace-port', String(settings.qemuTracePort));
      for (const [flag, value] of [['--idf-path', settings.idfPath], ['--idf-python', settings.pythonPath]] as const) {
        if (value) {args.push(flag, expandPath(value, this.base(project)));}
      }
    }
    await this.launch(tool.executable, args, project?.root ?? tool.source);
  }
  async planUiDesigner(argument?: unknown): Promise<Awaited<ReturnType<typeof designerPlan>>> {
    const project = await this.project(argument);
    const override = this.settings(project).uiDesignerPath;
    const options = {extensionRoot: this.context.extensionPath,
      executable: override ? expandPath(override, this.base(project)) : undefined};
    return designerPlan(project, options).catch(async error => {
      if (!(error instanceof DesignerRuntimeUnavailable)) {throw error;}
      // Development launches can use the checkout's staged runtime. An installed
      // VSIX reaches neither this fallback nor an SDK/source selection dialog.
      const source = await this.source(project);
      if (!source) {throw error;}
      return designerPlan(project, {...options, sourceRoot: source});
    });
  }
  async openUiDesigner(argument?: unknown): Promise<void> {
    const plan = await this.planUiDesigner(argument);
    await this.launch(plan.executable, plan.args, plan.cwd, plan.env);
  }
  async resolveTraceExecutable(project = this.selected): Promise<string> {
    const override = this.settings(project).traceViewerPath;
    const options = {extensionRoot: this.context.extensionPath,
      executable: override ? expandPath(override, this.base(project)) : undefined};
    return traceExecutable(options).catch(async error => {
      if (!(error instanceof TraceRuntimeUnavailable)) {throw error;}
      const source = await this.source(project);
      if (!source) {throw error;}
      return traceExecutable({...options, sourceRoot: source});
    });
  }
  async planTrace(argument?: unknown, connectQemu = false): Promise<Awaited<ReturnType<typeof tracePlan>>> {
    const project = argument instanceof vscode.Uri || typeof argument === 'string' || this.selected ? await this.project(argument) : undefined;
    const settings = this.settings(project);
    const executable = await this.resolveTraceExecutable(project);
    return tracePlan(project?.root ?? this.base(project), settings, {executable, connectQemu});
  }
  async openTrace(argument?: unknown, connectQemu = false): Promise<void> {
    const plan = await this.planTrace(argument, connectQemu);
    await this.launch(plan.executable, plan.args, plan.cwd);
  }
  async planQemu(argument?: unknown): Promise<Awaited<ReturnType<typeof qemuRuntime>>> {
    const project = argument === undefined ? this.selected : await this.project(argument);
    const settings = this.settings(project);
    const options = {extensionRoot: this.context.extensionPath,
      executable: settings.qemuPath ? expandPath(settings.qemuPath, this.base(project)) : undefined};
    try {return await qemuRuntime(options);}
    catch (error) {
      if (!(error instanceof QemuRuntimeUnavailable)) {throw error;}
      const source = await this.source(project);
      if (!source) {throw error;}
      return qemuRuntime({...options, sourceRoot: source});
    }
  }
  async verifyQemu(argument?: unknown): Promise<void> {
    const runtime = await this.planQemu(argument);
    const options = {cwd: path.dirname(runtime.executable), windowsHide: true, timeout: 15000, maxBuffer: 1024 * 1024};
    const [{stdout: version}, {stdout: machines}] = await Promise.all([
      execFileAsync(runtime.executable, ['--version'], options),
      execFileAsync(runtime.executable, ['-L', runtime.dataDirectory, '-machine', 'help'], options),
    ]);
    if (!/\besp32s3\b/.test(machines)) {throw new Error('The selected QEMU does not support the ESP32-S3 machine. Select the Espressif QEMU build.');}
    this.output.appendLine(`QEMU installation: ${runtime.executable}\n${version.trim()}\nESP32-S3 machine available.`);
    this.output.show(true);
    void vscode.window.showInformationMessage('ESP-OS: QEMU is installed and supports ESP32-S3.');
  }
  async prepareQemuDebug(argument?: unknown, outerCancellation?: vscode.CancellationToken): Promise<vscode.DebugConfiguration> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before debugging ESP-OS firmware.');}
    const project = await this.project(argument);
    if (!vscode.extensions.getExtension('ms-vscode.cpptools')) {
      throw new Error('Install the Microsoft C/C++ extension (ms-vscode.cpptools) to use the VS Code QEMU debugger.');
    }
    if (!await this.saveProject()) {throw new Error('Save the project files before debugging.');}
    if ([...this.running.values()].some(task => projectKey(task.project) === projectKey(project.root))) {
      throw new Error('An ESP-OS task is already running for this project. Stop that task before starting another.');
    }
    const session = randomUUID();
    const task = await this.makeTask('qemu-debug', project, {type: 'espos', action: 'qemu-debug', project: project.root, debugSession: session});
    const process = task.execution;
    if (!(process instanceof vscode.ProcessExecution)) {throw new Error('QEMU debugging requires a native process task.');}
    let execution: vscode.TaskExecution | undefined;
    let ended = false;
    const listener = vscode.tasks.onDidEndTask(event => {
      if (event.execution.task.definition.debugSession === session) {ended = true;}
    });
    let prepared = false;
    try {
      return await vscode.window.withProgress({location: vscode.ProgressLocation.Notification, title: `ESP-OS: Debug ${project.name} in QEMU`, cancellable: true}, async (progress, cancellation) => {
        if (cancellation.isCancellationRequested || outerCancellation?.isCancellationRequested) {throw new Error('QEMU debug startup cancelled.');}
        progress.report({message: 'Building firmware and waiting for the QEMU debug server…'});
        execution = await vscode.tasks.executeTask(task);
        const ready = path.join(project.root, '.creator', 'qemu', 'debug-ready.json');
        const deadline = Date.now() + 30 * 60 * 1000;
        let readFailures = 0;
        while (true) {
          if (cancellation.isCancellationRequested || outerCancellation?.isCancellationRequested) {throw new Error('QEMU debug startup cancelled.');}
          if (ended) {throw new Error('QEMU debug task ended before the debugger connected. See its terminal for details.');}
          if (Date.now() > deadline) {throw new Error('QEMU debug startup timed out. See its terminal for details.');}
          try {
            const status: unknown = JSON.parse(await fs.readFile(ready, 'utf8'));
            readFailures = 0;
            if (object(status).session === session) {break;}
          } catch (error) {
            const code = (error as NodeJS.ErrnoException).code;
            const locked = (code === 'EACCES' || code === 'EPERM' || code === 'EBUSY') && ++readFailures <= 20;
            if (!(error instanceof SyntaxError) && code !== 'ENOENT' && !locked) {throw error;}
          }
          await new Promise(resolve => setTimeout(resolve, 250));
        }
        progress.report({message: 'Connecting the ESP-IDF GDB debugger…'});
        const {stdout} = await execFileAsync(process.process, [...process.args, '--dry-run'],
          {cwd: project.root, windowsHide: true, timeout: 30000, maxBuffer: 4 * 1024 * 1024});
        const plan = object(JSON.parse(stdout));
        const config = await qemuDebugConfiguration(project.root, plan.debug);
        if (cancellation.isCancellationRequested || outerCancellation?.isCancellationRequested) {throw new Error('QEMU debug startup cancelled.');}
        if (ended) {throw new Error('QEMU ended before the debugger connected. See its terminal for details.');}
        const configuration: vscode.DebugConfiguration = {...config, __esposQemuSession: session, __esposQemuProject: project.root};
        this.debugTasks.set(session, execution);
        // Also clean up failed F5 launches that never create a debug session.
        this.pendingDebugTimers.set(session, setTimeout(() => {
          this.releaseDebugTask(session, true);
          this.output.appendLine('QEMU stopped because its debugger did not start within two minutes.');
        }, 120000));
        prepared = true;
        return configuration;
      });
    } finally {
      listener.dispose();
      if (!prepared) {this.releaseDebugTask(session, false); execution?.terminate();}
    }
  }
  async debugQemu(argument?: unknown): Promise<void> {
    const config = await this.prepareQemuDebug(argument);
    try {
      const root = String(config.__esposQemuProject);
      if (!await vscode.debug.startDebugging(vscode.workspace.getWorkspaceFolder(vscode.Uri.file(root)), config)) {
        throw new Error('The C/C++ debugger could not start. See the Debug Console for details.');
      }
    } catch (error) {this.releaseDebugTask(String(config.__esposQemuSession), true); throw error;}
  }
  async configureQemuDebugging(argument?: unknown): Promise<void> {
    const project = await this.project(argument);
    const root = this.folder(project)?.uri.fsPath ?? project.root;
    const uri = vscode.Uri.file(path.join(root, '.vscode', 'launch.json'));
    if (!await isFile(uri.fsPath)) {
      await vscode.workspace.fs.createDirectory(vscode.Uri.file(path.dirname(uri.fsPath)));
      await vscode.workspace.fs.writeFile(uri, Buffer.from('{\n  "version": "0.2.0",\n  "configurations": []\n}\n'));
    }
    const document = await vscode.workspace.openTextDocument(uri);
    const before = document.getText();
    const updated = mergeQemuLaunchProfile(before, qemuLaunchProfile(project.root));
    if (before !== updated) {
      const edit = new vscode.WorkspaceEdit();
      edit.replace(uri, new vscode.Range(document.positionAt(0), document.positionAt(before.length)), updated);
      if (!await vscode.workspace.applyEdit(edit)) {throw new Error('Could not add the QEMU debug profile to launch.json.');}
    }
    await vscode.window.showTextDocument(document);
    void vscode.window.showInformationMessage('ESP-OS: Save launch.json, select the ESP-OS QEMU profile in Run and Debug, then press F5.');
  }
  async openSettings(section = 'project', argument?: unknown): Promise<void> {
    await this.editor.open(await this.project(argument), section);
  }
  async openProjectCreator(): Promise<void> {
    if (this.selected) {await this.openSettings();}
    else {await this.createProject();}
  }
  async createProject(): Promise<void> {
    const tool = await this.creator();
    if (!tool) {return;}
    const parent = await vscode.window.showOpenDialog({title: 'Choose the parent directory for your new ESP-OS project', canSelectFolders: true, canSelectFiles: false, canSelectMany: false});
    if (!parent?.[0]) {return;}
    const name = await vscode.window.showInputBox({title: 'ESP-OS project name', value: 'my_espos',
      validateInput: value => validProjectName(value) ? undefined : 'Use 1–63 lowercase letters, digits, hyphens or underscores, starting with a letter or digit. Avoid reserved names such as con or nul.'});
    if (!name) {return;}
    await this.launch(tool.executable, ['--source', tool.source, '--output', parent[0].fsPath, '--name', name], tool.source);
  }
  async openConfiguration(argument?: unknown): Promise<void> {
    const project = await this.project(argument);
    await vscode.window.showTextDocument(vscode.Uri.file(project.config));
  }
  private async saveProject(): Promise<boolean> {return vscode.workspace.saveAll(false);}
  private async inspectArtifact(mode: 'size' | 'crash', options: Record<string, string>, cancellation: vscode.CancellationToken): Promise<unknown> {
    const project = await this.project();
    const settings = await this.executionSettings(project);
    const python = await choosePython(settings, project, this.base(project));
    const args = ['-B', this.context.asAbsolutePath('resources/espos_inspect.py'), '--project', project.root, '--mode', mode];
    for (const [flag, value] of [['--idf-path', settings.idfPath], ['--python', python], ['--tools-path', settings.toolsPath]] as const) {
      if (value) {args.push(flag, flag === '--python' ? python : expandPath(value, this.base(project)));}
    }
    if (settings.buildDirectory) {args.push('--build-dir', settings.buildDirectory);}
    for (const [key, flag] of [['mapFile', '--map-file'], ['coreFile', '--core-file'], ['elfFile', '--elf-file']] as const) {
      if (options[key]) {args.push(flag, options[key]);}
    }
    const abort = new AbortController();
    if (cancellation.isCancellationRequested) {abort.abort();}
    const subscription = cancellation.onCancellationRequested(() => abort.abort());
    try {return JSON.parse(await captureProcess({executable: python, args, cwd: project.root}, abort.signal));}
    finally {subscription.dispose();}
  }
  async openTests(): Promise<void> {
    await this.projectTests.refresh();
    await vscode.commands.executeCommand('workbench.view.testing.focus');
  }
  async makeTask(action: NativeAction, project: EspProject, definition?: TaskDefinition): Promise<vscode.Task> {
    const settings = await this.executionSettings(project);
    if (action !== 'validate' && settings.idfPath && !await isFile(path.join(expandPath(settings.idfPath, this.base(project)), 'tools', 'idf.py'))) {
      throw new Error(`The selected ESP-IDF installation is missing tools/idf.py: ${settings.idfPath}. Run ESP-OS: Select ESP-IDF and Python to select the installed SDK and its environment.`);
    }
    if (definition?.serialPort !== undefined) {settings.serialPort = definition.serialPort;}
    if (definition?.buildDirectory !== undefined) {settings.buildDirectory = definition.buildDirectory;}
    const source = await this.source(project);
    let creator: string | undefined;
    const qemu = action === 'qemu' || action === 'qemu-debug';
    if (qemu) {
      const viewer = this.context.asAbsolutePath(path.join('runtime', 'qemu', 'windows-x64', 'viewer', 'ESPOSProjectCreator.exe'));
      creator = !settings.projectCreatorPath && process.platform === 'win32' && process.arch === 'x64' && await isFile(viewer)
        ? viewer : await creatorExecutable(source, settings.projectCreatorPath, this.base(project));
      if (!creator) {throw new Error('Build Project Creator or set its executable path before running graphical QEMU.');}
    }
    const python = await choosePython(settings, project, this.base(project));
    if (path.isAbsolute(python) && !await isFile(python)) {
      throw new Error(`The selected SDK Python does not exist: ${python}. Run ESP-OS: Select ESP-IDF and Python.`);
    }
    const runner = this.context.asAbsolutePath(path.join('resources', 'espos_runner.py'));
    const args = runnerArguments(action, project, settings, runner, source, creator, this.base(project));
    if (qemu) {args.push('--qemu-executable', (await this.planQemu(project.root)).executable);}
    if (action === 'qemu-debug' && definition?.debugSession) {args.push('--debug-session', definition.debugSession);}
    if (qemu && (settings.traceViewerPath || (project.trace && project.traceStream))) {
      args.push('--trace-viewer', await this.resolveTraceExecutable(project));
    }
    const scope = this.folder(project) ?? vscode.TaskScope.Workspace;
    const task = new vscode.Task(definition ?? {type: 'espos', action, project: project.root}, scope,
      `${labels[action]}: ${project.name}`, 'ESP-OS', new vscode.ProcessExecution(python, args, {cwd: project.root}),
      action === 'build' || action === 'configure' || action === 'flash' || qemu ? ['$gcc'] : []);
    task.presentationOptions = {reveal: vscode.TaskRevealKind.Always, panel: vscode.TaskPanelKind.Dedicated, clear: false, showReuseMessage: true};
    if (action === 'build') {task.group = vscode.TaskGroup.Build;}
    task.detail = `${project.root} · native ESP-IDF · ${qemu ? 'isolated QEMU build' : settings.buildDirectory || 'espos preset build directory'}`;
    return task;
  }
  async run(action: NativeAction, argument?: unknown): Promise<void> {
    const project = await this.project(argument);
    if (!await this.saveProject()) {throw new Error('Save the project files before starting an ESP-OS task.');}
    if ([...this.running.values()].some(task => task.project === project.root)) {
      throw new Error('An ESP-OS task is already running for this project. Use ESP-OS: Stop ESP-OS Task or the Tasks UI before starting another.');
    }
    if ((action === 'flash' || action === 'monitor') && !this.settings(project).serialPort) {
      if (!await this.selectPort(project)) {return;}
    }
    const task = await this.makeTask(action, project);
    await vscode.tasks.executeTask(task);
  }
  async regenerate(argument?: unknown): Promise<void> {
    const project = await this.project(argument);
    // The source tree consumes YAML directly during native CMake configuration.
    if (!project.generated) {await this.run('configure', project.root); return;}
    if ([...this.running.values()].some(task => task.project === project.root)) {throw new Error('Stop this extension’s active task before regenerating the project.');}
    if (!await this.saveProject()) {throw new Error('Save the project files before regeneration.');}
    const tool = await this.creator(project);
    if (!tool) {return;}
    await this.requireLoader(tool.executable);
    const args = await regenerationArguments(project, tool.source);
    const settings = await this.executionSettings(project);
    for (const [flag, value] of [['--idf-path', settings.idfPath], ['--idf-python', settings.pythonPath]] as const) {
      if (value) {args.push(flag, expandPath(value, this.base(project)));}
    }
    const task = new vscode.Task({type: 'espos-regenerate', project: project.root}, this.folder(project) ?? vscode.TaskScope.Workspace,
      `Regenerate: ${project.name}`, 'ESP-OS', new vscode.ProcessExecution(tool.executable, args, {cwd: project.root}));
    task.presentationOptions = {reveal: vscode.TaskRevealKind.Always, panel: vscode.TaskPanelKind.Dedicated};
    await vscode.tasks.executeTask(task);
  }
  async selectPort(projectArgument?: EspProject): Promise<boolean> {
    const project = projectArgument ?? await this.project();
    const settings = await this.executionSettings(project);
    const python = await choosePython(settings, project, this.base(project));
    let ports: {device: string; description: string}[] = [];
    try {
      const code = 'import json; from serial.tools import list_ports; print(json.dumps([dict(device=p.device, description=p.description) for p in list_ports.comports()]))';
      const {stdout} = await execFileAsync(python, ['-B', '-c', code], {windowsHide: true, timeout: 15000});
      const result: unknown = JSON.parse(stdout);
      if (Array.isArray(result)) {ports = result.filter(value => typeof object(value).device === 'string') as typeof ports;}
    } catch { /* Manual entry works when the selected Python has no pyserial. */ }
    const choices = ports.map(port => ({label: port.device, description: port.description ?? '', value: port.device}));
    if (settings.serialPort && !choices.some(port => port.value === settings.serialPort)) {
      choices.unshift({label: settings.serialPort, description: 'Current selection', value: settings.serialPort});
    }
    choices.push({label: 'Enter serial port…', description: 'COM3, /dev/ttyUSB0, /dev/cu.usbserial…', value: ''});
    const choice = await vscode.window.showQuickPick(choices, {title: 'ESP-OS serial port'});
    if (!choice) {return false;}
    const port = choice.value || await vscode.window.showInputBox({title: 'Serial port', value: settings.serialPort,
      validateInput: value => value.trim() && !/[\r\n\0]/.test(value) ? undefined : 'Enter a serial port.'});
    if (!port) {return false;}
    await vscode.workspace.getConfiguration('espos', vscode.Uri.file(project.root)).update('serialPort', port.trim(), vscode.ConfigurationTarget.WorkspaceFolder);
    this.changed.fire(undefined);
    return true;
  }
  async selectBaud(): Promise<void> {
    const project = await this.project();
    const selected = await vscode.window.showQuickPick(['9600', '19200', '38400', '57600', '115200', '230400', '460800', '921600'], {title: 'ESP-OS monitor baud rate'});
    if (selected) {
      await vscode.workspace.getConfiguration('espos', vscode.Uri.file(project.root)).update('monitorBaudRate', Number(selected), vscode.ConfigurationTarget.WorkspaceFolder);
      this.changed.fire(undefined);
    }
  }
  async configureToolchain(): Promise<void> {
    const selected = await vscode.window.showOpenDialog({title: 'Select ESP-IDF 6.1.x directory (contains tools/idf.py)', canSelectFolders: true, canSelectFiles: false, canSelectMany: false});
    if (!selected?.[0]) {return;}
    if (!await isFile(path.join(selected[0].fsPath, 'tools', 'idf.py'))) {throw new Error('The selected directory does not contain tools/idf.py.');}
    const previous = this.settings();
    const installed = await matchingInstalledToolchain(selected[0].fsPath, [previous.toolsPath].filter(Boolean));
    const pythonDefault = installed?.pythonPath || previous.pythonPath;
    const python = await vscode.window.showOpenDialog({title: 'Select the Python executable in this ESP-IDF environment',
      defaultUri: pythonDefault ? vscode.Uri.file(expandPath(pythonDefault, this.base())) : undefined,
      canSelectFolders: false, canSelectFiles: true, canSelectMany: false});
    if (!python?.[0]) {return;}
    if (!await isFile(python[0].fsPath)) {throw new Error('Select an existing SDK Python executable.');}
    let toolsPath = inferToolsRoot(python[0].fsPath) || installed?.toolsPath;
    if (!toolsPath) {
      const tools = await vscode.window.showOpenDialog({title: 'Select the ESP-IDF tools root (contains tools/ and the SDK constraints)',
        defaultUri: previous.toolsPath ? vscode.Uri.file(expandPath(previous.toolsPath, this.base())) : undefined,
        canSelectFolders: true, canSelectFiles: false, canSelectMany: false});
      if (!tools?.[0]) {return;}
      toolsPath = tools[0].fsPath;
    }
    const resource = this.selected ? vscode.Uri.file(this.selected.root) : this.folder()?.uri;
    const target = this.folder() ? vscode.ConfigurationTarget.WorkspaceFolder : vscode.ConfigurationTarget.Global;
    const config = vscode.workspace.getConfiguration('espos', resource);
    await config.update('idfPath', selected[0].fsPath, target);
    await config.update('pythonPath', python[0].fsPath, target);
    await config.update('toolsPath', toolsPath, target);
    this.changed.fire(undefined);
  }
  async stopTask(): Promise<void> {
    if (!this.running.size) {void vscode.window.showInformationMessage('No task started by this ESP-OS extension is running.'); return;}
    if (this.running.size === 1) {this.running.keys().next().value?.terminate(); return;}
    const selected = await vscode.window.showQuickPick([...this.running.entries()].map(([execution, task]) => ({label: task.label, description: task.project, execution})), {title: 'Stop an ESP-OS task'});
    selected?.execution.terminate();
  }
  async provideTasks(): Promise<vscode.Task[]> {
    const tasks: vscode.Task[] = [];
    for (const project of this.projects) {
      for (const action of nativeActions) {
        try {tasks.push(await this.makeTask(action, project));} catch { /* An action requiring missing tools/port remains available through its command. */ }
      }
    }
    return tasks;
  }
  async resolveTask(task: vscode.Task): Promise<vscode.Task | undefined> {
    const definition = task.definition as TaskDefinition;
    if (definition.type !== 'espos' || !nativeActions.includes(definition.action)) {return undefined;}
    const folder = typeof task.scope === 'object' ? task.scope : this.folder();
    const root = definition.project ? expandPath(definition.project, folder?.uri.fsPath ?? this.base()) : this.selected?.root ?? folder?.uri.fsPath;
    try {
      const resolved = await this.makeTask(definition.action, root ? await readProject(root) : await this.project(), definition);
      resolved.name = task.name;
      resolved.presentationOptions = {...resolved.presentationOptions, ...task.presentationOptions};
      resolved.runOptions = task.runOptions;
      if (task.group) {resolved.group = task.group;}
      if (task.problemMatchers.length) {resolved.problemMatchers = task.problemMatchers;}
      return resolved;
    }
    catch (error) {this.logError(error); return undefined;}
  }
  getTreeItem(element: Item): vscode.TreeItem {return element;}
  async getChildren(element?: Item): Promise<Item[]> {
    if (element) {return element.children ?? [];}
    if (!this.projects.length) {return [];}
    const projectItems: Item[] = this.projects.map(project => {
      const item = new vscode.TreeItem(project.name, vscode.TreeItemCollapsibleState.None) as Item;
      item.description = project.root === this.selected?.root ? `${project.profile} · selected` : project.profile;
      item.tooltip = project.root;
      item.resourceUri = vscode.Uri.file(project.root);
      item.iconPath = new vscode.ThemeIcon(project.root === this.selected?.root ? 'pass-filled' : 'circuit-board');
      item.command = {command: 'espos.selectProject', title: 'Select project', arguments: [project.root]};
      return item;
    });
    const group = (label: string, children: Item[]): Item => Object.assign(new vscode.TreeItem(label, vscode.TreeItemCollapsibleState.Expanded), {children});
    const action = (label: string, command: string, icon: string): Item => {
      const item = new vscode.TreeItem(label) as Item;
      item.command = {command, title: label}; item.iconPath = new vscode.ThemeIcon(icon); return item;
    };
    const selected = this.selected;
    const result = [group('Projects', projectItems)];
    if (selected) {
      const settings = this.settings(selected);
      const info = new vscode.TreeItem(`${selected.profile} · ${selected.target || 'SDK target'} · Wi-Fi ${selected.wifi ? 'on' : 'off'} · LVGL ${selected.lvgl ? 'on' : 'off'}`) as Item;
      info.tooltip = selected.config;
      result.push(group('Selected project', [info, action('Open project YAML', 'espos.openConfiguration', 'file-code'),
        action('Validate configuration', 'espos.validateConfiguration', 'check'), action('Configure project', 'espos.configureProject', 'settings-gear'),
        selected.generated ? action('Regenerate project', 'espos.regenerateProject', 'sync') : action('Apply settings to native build', 'espos.configure', 'sync')]));
      result.push(group('Build and device', [action('Configure native build', 'espos.configure', 'gear'),
        action('Build', 'espos.build', 'tools'), action('Build and flash', 'espos.flash', 'cloud-upload'),
        action('Serial monitor', 'espos.monitor', 'terminal'), action(`Port: ${settings.serialPort || 'select…'}`, 'espos.selectSerialPort', 'plug'),
        action(`Monitor baud: ${settings.monitorBaudRate}`, 'espos.selectBaudRate', 'dashboard'),
        action('ESP-IDF menuconfig', 'espos.menuconfig', 'list-tree'), action('Select SDK and Python', 'espos.configureToolchain', 'folder-library')]));
      result.push(group('Design and simulation', [action('Build and run QEMU', 'espos.runQemu', 'vm'),
        action('QEMU debugger and breakpoints', 'espos.openQemuDebugger', 'debug-breakpoint'),
        action('Build and debug in QEMU', 'espos.debugQemu', 'debug-alt'), action('Verify QEMU installation', 'espos.verifyQemu', 'check'),
        action('UI Designer', 'espos.openUiDesigner', 'layout'), action('Libraries', 'espos.openLibraries', 'library'),
        action('LVGL setup', 'espos.openLvglSetup', 'device-desktop'), action('Trace tools', 'espos.openTrace', 'pulse'),
        action('Connect trace to QEMU', 'espos.connectTraceQemu', 'debug-disconnect')]));
      result.push(group('Device management', [action('Live device dashboard', 'espos.openDeviceDashboard', 'dashboard'),
        action('OTA deployment', 'espos.openOta', 'cloud-upload'), action('Runtime settings', 'espos.openRuntimeSettings', 'settings-gear'),
        action('Tasks and scheduler', 'espos.openScheduler', 'list-tree'), action('FAT / SD files', 'espos.openDeviceFiles', 'files')]));
      result.push(group('Analysis and development', [action('Test Explorer', 'espos.openTests', 'beaker'),
        action('Build size and memory', 'espos.openSizeAnalysis', 'graph'), action('Crash analyzer', 'espos.openCrashAnalyzer', 'bug'),
        action('FAT asset preview', 'espos.previewFatAssets', 'folder-library'), action('Library documentation and examples', 'espos.openExamples', 'book'),
        action('Corpus tools', 'espos.openCorpusTools', 'file-text'), action('Trie models and keyboard testing', 'espos.openTrieTools', 'symbol-key')]));
      if (selected.libraries.length) {
        result.push(group('Configured library flags', selected.libraries.map(name => new vscode.TreeItem(name) as Item)));
      }
    }
    if (this.running.size) {
      result.push(group('Active ESP-OS tasks', [...this.running.values()].map(task => {
        const item = action(task.label, 'espos.stopTask', 'debug-stop'); item.description = 'running'; return item;
      })));
    }
    result.push(action('Project Creator', 'espos.openProjectCreator', 'new-folder'), action('Show output', 'espos.showOutput', 'output'));
    return result;
  }
  showOutput(): void {this.output.show(true);}
}

export async function activate(context: vscode.ExtensionContext): Promise<{refresh: () => Promise<void>; configurationEditor: ConfigurationEditor;
  qemuDebugger: QemuDebugger;
  deviceWorkbench: DeviceWorkbench; inspection: InspectionView; projectTests: ProjectTests; projectTools: ProjectTools;
  planUiDesigner: (argument?: unknown) => Promise<Awaited<ReturnType<typeof designerPlan>>>;
  planQemu: (argument?: unknown) => Promise<Awaited<ReturnType<typeof qemuRuntime>>>;
  planTrace: (argument?: unknown, connectQemu?: boolean) => Promise<Awaited<ReturnType<typeof tracePlan>>>}> {
  const controller = new Controller(context);
  context.subscriptions.push(controller, vscode.window.createTreeView('espos.projects', {treeDataProvider: controller}));
  context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider('espos-qemu', {
    provideDebugConfigurations: () => [qemuLaunchProfile()],
    resolveDebugConfiguration: async (folder, configuration, cancellation) => {
      try {
        if (configuration.request !== 'launch') {throw new Error('ESP-OS QEMU debugging requires request: launch.');}
        if (configuration.project !== undefined && typeof configuration.project !== 'string') {throw new Error('The QEMU project must be a directory path.');}
        const project = configuration.project ? expandPath(configuration.project, folder?.uri.fsPath ?? process.cwd()) : undefined;
        if (configuration.noDebug) {await controller.run('qemu', project); return undefined;}
        return await controller.prepareQemuDebug(project, cancellation);
      } catch (error) {
        const message = error instanceof Error ? error.message : String(error);
        controller.output.appendLine(message);
        void vscode.window.showErrorMessage(`ESP-OS: ${message}`);
        return undefined;
      }
    },
  }));
  const register = (name: string, handler: (...args: unknown[]) => unknown): void => {
    context.subscriptions.push(vscode.commands.registerCommand(`espos.${name}`, async (...args: unknown[]) => {
      try {
        if (!vscode.workspace.isTrusted) {throw new Error('Open this project in a trusted workspace to use ESP-OS tools.');}
        return await handler(...args);
      } catch (error) {
        const message = error instanceof Error ? error.message : String(error);
        controller.output.appendLine(message);
        void vscode.window.showErrorMessage(`ESP-OS: ${message}`);
      }
    }));
  };
  register('refresh', () => controller.refresh());
  register('selectProject', argument => controller.selectProject(argument));
  register('openConfiguration', argument => controller.openConfiguration(argument));
  register('createProject', () => controller.createProject());
  register('configureProject', argument => controller.openSettings('project', argument));
  register('regenerateProject', argument => controller.regenerate(argument));
  register('openProjectCreator', () => controller.openProjectCreator());
  register('openDesktopProjectCreator', argument => controller.openCreator('project', argument));
  register('openUiDesigner', argument => controller.openUiDesigner(argument));
  register('openLibraries', argument => controller.openSettings('libraries', argument));
  register('openLvglSetup', argument => controller.openSettings('lvgl', argument));
  register('openTrace', argument => controller.openTrace(argument));
  register('connectTraceQemu', argument => controller.openTrace(argument, true));
  register('verifyQemu', argument => controller.verifyQemu(argument));
  register('debugQemu', argument => controller.debugQemu(argument));
  register('openQemuDebugger', () => controller.debugger.open());
  register('configureQemuDebugging', argument => controller.configureQemuDebugging(argument));
  register('openTests', () => controller.openTests());
  register('openDeviceDashboard', () => controller.deviceWorkbench.open('health'));
  register('openOta', () => controller.deviceWorkbench.open('ota'));
  register('openRuntimeSettings', () => controller.deviceWorkbench.open('settings'));
  register('openScheduler', () => controller.deviceWorkbench.open('scheduler'));
  register('openDeviceFiles', () => controller.deviceWorkbench.open('files'));
  register('openDeviceCrash', () => controller.deviceWorkbench.open('crash'));
  register('openSizeAnalysis', () => controller.inspection.open('size'));
  register('openCrashAnalyzer', () => controller.inspection.open('crash'));
  register('previewFatAssets', () => controller.inspection.open('assets'));
  register('openExamples', () => controller.projectTools.open('libraries'));
  register('openCorpusTools', () => controller.projectTools.open('corpus'));
  register('openTrieTools', () => controller.projectTools.open('trie'));
  register('configureToolchain', () => controller.configureToolchain());
  register('selectSerialPort', () => controller.selectPort());
  register('selectBaudRate', () => controller.selectBaud());
  register('stopTask', () => controller.stopTask());
  register('showOutput', () => controller.showOutput());
  const commands: Record<string, NativeAction> = {configure: 'configure', build: 'build', flash: 'flash', monitor: 'monitor',
    menuconfig: 'menuconfig', runQemu: 'qemu', validateConfiguration: 'validate'};
  for (const [command, action] of Object.entries(commands)) {register(command, argument => controller.run(action, argument));}
  await controller.refresh();
  return {refresh: () => controller.refresh(), configurationEditor: controller.editor, qemuDebugger: controller.debugger,
    deviceWorkbench: controller.deviceWorkbench, inspection: controller.inspection, projectTests: controller.projectTests, projectTools: controller.projectTools,
    planUiDesigner: argument => controller.planUiDesigner(argument),
    planQemu: argument => controller.planQemu(argument),
    planTrace: (argument, connectQemu) => controller.planTrace(argument, connectQemu)};
}
export function deactivate(): void { /* VS Code owns task lifetime and disposes subscriptions. */ }
