import * as vscode from 'vscode';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {randomBytes} from 'node:crypto';
import {spawn} from 'node:child_process';
import {EspProject, object} from './core';
import {CatalogFile, desktopToolPlan, desktopTools, discoverLibraries, fileExists, inside, inspectTrie, LibraryEntry, toolProject, TrieInspection} from './projectCatalog';

export interface ProjectToolsHooks {project(): Promise<EspProject>; source(project?: EspProject): Promise<string | undefined>; error(error: unknown): void;}
type Page = 'libraries' | 'corpus' | 'trie';
export interface ProjectToolsSnapshot {page: Page; source?: string; busy: boolean; libraries: LibraryEntry[]; tools: typeof desktopTools; trie?: TrieInspection;
  generation: {inputs: string[]; output: string; language: string; bytes: number; workers: number; removeOffensiveWords: boolean;};}
function attribute(value: string): string {return value.replaceAll('&', '&amp;').replaceAll('"', '&quot;').replaceAll('<', '&lt;').replaceAll('>', '&gt;');}
function single(value: unknown, label: string): string {
  if (typeof value !== 'string' || !value.trim() || value.length > 32768 || /[\x00-\x1f\x7f]/.test(value)) {throw new Error(`Enter a valid ${label}.`);}
  return value.trim();
}
/** Project-local documentation, corpus tools and model inspection. Heavy jobs
 * are explicit VS Code tasks; opening this view only reads local catalogs. */
export class ProjectTools implements vscode.Disposable {
  private panel?: vscode.WebviewPanel;
  private state: ProjectToolsSnapshot;
  private rendered?: {page: string; libraryCount: number; toolCount: number};
  private readonly output = vscode.window.createOutputChannel('ESP-OS Corpus Tools');
  private disposed = false;
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: ProjectToolsHooks) {
    const saved = context.workspaceState.get<Partial<ProjectToolsSnapshot['generation']>>('projectTools.generation');
    this.state = {page: 'libraries', busy: false, libraries: [], tools: desktopTools, generation:
      {inputs: [], output: '', language: 'en', bytes: 65536, workers: 2, ...saved, removeOffensiveWords: saved?.removeOffensiveWords !== false}};
  }
  dispose(): void {this.disposed = true; this.panel?.dispose(); this.output.dispose();}
  snapshot(): ProjectToolsSnapshot {return structuredClone(this.state);}
  report(): {page: string; libraryCount: number; toolCount: number} | undefined {return this.rendered;}
  async open(page: Page = 'libraries'): Promise<void> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before using ESP-OS project tools.');}
    const project = await this.hooks.project(); const source = await this.hooks.source(project);
    this.state.page = page; this.state.source = source;
    this.state.libraries = source ? await discoverLibraries(source) : [];
    if (this.panel) {this.panel.reveal(); await this.refresh(); return;}
    const panel = vscode.window.createWebviewPanel('espos.projectTools', 'ESP-OS Project Tools', vscode.ViewColumn.Active,
      {enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [vscode.Uri.joinPath(this.context.extensionUri, 'media')]});
    this.panel = panel; panel.iconPath = vscode.Uri.joinPath(this.context.extensionUri, 'media', 'icon.png');
    const nonce = randomBytes(24).toString('hex');
    const asset = (name: string): string => attribute(panel.webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', name)).toString());
    panel.webview.html = `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource}; script-src 'nonce-${nonce}';">
<link rel="stylesheet" href="${asset('project-tools.css')}"><title>ESP-OS Project Tools</title></head><body><main id="app"></main><script nonce="${nonce}" src="${asset('project-tools.js')}"></script></body></html>`;
    panel.onDidDispose(() => {this.panel = undefined; this.rendered = undefined;});
    panel.webview.onDidReceiveMessage(value => {void this.dispatch(value).catch(error => {this.hooks.error(error); void this.status(error instanceof Error ? error.message : String(error), true);});});
  }
  private async refresh(): Promise<void> {if (!this.disposed) {await this.panel?.webview.postMessage({type: 'state', state: this.snapshot()});}}
  private async status(message: string, error = false): Promise<void> {await this.panel?.webview.postMessage({type: 'status', message, error});}
  private source(): string {if (!this.state.source) {throw new Error('Select an ESP-OS source checkout to use its libraries and corpus tools.');} return this.state.source;}
  private async work(action: () => Promise<void>): Promise<void> {
    if (this.state.busy) {throw new Error('A corpus tool operation is already running. Cancel its task before starting another.');}
    this.state.busy = true; await this.refresh();
    try {await action();} finally {this.state.busy = false; await this.refresh();}
  }
  private catalogFile(value: unknown): CatalogFile {
    const file = single(value, 'catalog file');
    const known = this.state.libraries.flatMap(library => [...library.docs, ...library.examples]).find(item => item.path === file);
    if (!known) {throw new Error('Choose a file from the current library catalog.');}
    return known;
  }
  async dispatch(value: unknown): Promise<void> {
    if (this.disposed || !vscode.workspace.isTrusted) {throw new Error('Open a trusted ESP-OS project first.');}
    const message = object(value);
    switch (message.type) {
      case 'ready': await this.refresh(); return;
      case 'rendered':
        if (typeof message.page === 'string' && Number.isInteger(message.libraryCount) && Number.isInteger(message.toolCount)) {
          this.rendered = {page: message.page, libraryCount: Number(message.libraryCount), toolCount: Number(message.toolCount)};
        }
        return;
      case 'page': if (!['libraries', 'corpus', 'trie'].includes(String(message.page))) {throw new Error('Unknown project-tools page.');}
        this.state.page = message.page as Page; break;
      case 'openDocument': {
        const item = this.catalogFile(message.path);
        await vscode.commands.executeCommand(/\.md$/i.test(item.path) ? 'markdown.showPreview' : 'vscode.open', vscode.Uri.file(item.path)); return;
      }
      case 'copyExample': {
        const item = this.catalogFile(message.path);
        const library = this.state.libraries.find(entry => entry.examples.some(example => example.path === item.path));
        if (!library) {throw new Error('Choose a library example.');}
        const project = await this.hooks.project();
        const relative = path.relative(path.join(library.root, 'examples'), item.path);
        const outputRoot = path.join(project.root, 'examples', library.id), output = path.join(outputRoot, relative);
        if (!inside(output, outputRoot)) {throw new Error('Invalid example path.');}
        if (await fileExists(output)) {throw new Error('That example already exists in the project. Open it or choose another example; it was not overwritten.');}
        const source = await fs.realpath(item.path), libraryRoot = await fs.realpath(library.root);
        if (!inside(source, libraryRoot)) {throw new Error('The example redirects outside its library.');}
        let ancestor = path.dirname(output);
        while (!await fs.stat(ancestor).then(entry => entry.isDirectory(), () => false)) {ancestor = path.dirname(ancestor);}
        if (!inside(await fs.realpath(ancestor), await fs.realpath(project.root))) {throw new Error('The example output redirects outside the project.');}
        await fs.mkdir(path.dirname(output), {recursive: true});
        await fs.copyFile(source, output, (await import('node:fs')).constants.COPYFILE_EXCL);
        await vscode.window.showTextDocument(vscode.Uri.file(output)); await this.status('Example copied into the project.'); return;
      }
      case 'launch': await this.work(() => this.launch(single(message.id, 'desktop tool'))); return;
      case 'generation': {
        if (!Array.isArray(message.inputs) || message.inputs.length > 128 || message.inputs.some(value => typeof value !== 'string' || /[\x00-\x1f\x7f]/.test(value))) {throw new Error('Enter one corpus path per line.');}
        if (message.removeOffensiveWords !== undefined && typeof message.removeOffensiveWords !== 'boolean') {throw new Error('Choose whether to remove offensive words.');}
        const draft = {inputs: message.inputs as string[], output: typeof message.output === 'string' ? message.output : '', language: String(message.language), bytes: Number(message.bytes), workers: Number(message.workers), removeOffensiveWords: message.removeOffensiveWords !== false};
        if (!Number.isInteger(draft.bytes) || draft.bytes < 40 || draft.bytes > 16 * 1024 * 1024 || !Number.isInteger(draft.workers) || draft.workers < 1 || draft.workers > 64 || !/^(?:en|es|fr|de|el|ar|hi|zh|bn|id|ur|ru)$/.test(draft.language)) {throw new Error('Choose valid generation settings.');}
        this.state.generation = draft; await this.context.workspaceState.update('projectTools.generation', draft); return;
      }
      case 'pickCorpus': {
        const selected = await vscode.window.showOpenDialog({title: 'Add corpus directories or text files', canSelectFiles: true, canSelectFolders: true, canSelectMany: true});
        if (selected) {this.state.generation.inputs = [...new Set([...this.state.generation.inputs, ...selected.map(uri => uri.fsPath)])];} break;
      }
      case 'pickOutput': {
        const selected = await vscode.window.showSaveDialog({title: 'Trie output', filters: {'N-gram trie': ['ngtr']}, defaultUri: this.state.generation.output ? vscode.Uri.file(this.state.generation.output) : undefined});
        if (selected) {this.state.generation.output = selected.fsPath;} break;
      }
      case 'generate': await this.work(() => this.generate(message)); return;
      case 'inspect': {
        let file: string | undefined = typeof message.file === 'string' && message.file ? message.file : undefined;
        if (!file) {file = (await vscode.window.showOpenDialog({title: 'Inspect a trie', filters: {'N-gram trie': ['ngtr']}, canSelectMany: false}))?.[0]?.fsPath;}
        if (!file) {return;}
        if (!path.isAbsolute(file)) {throw new Error('Select an absolute model path.');}
        const info = await fs.stat(file);
        if (!info.isFile() || info.size > 16 * 1024 * 1024) {throw new Error('Choose a model no larger than 16 MiB for inline inspection.');}
        this.state.trie = {...inspectTrie(await fs.readFile(file), this.state.generation.bytes), file}; this.state.page = 'trie'; break;
      }
      case 'copyModelPath':
        if (!this.state.trie?.file) {throw new Error('Inspect a model first.');}
        await vscode.env.clipboard.writeText(this.state.trie.file); await this.status('Model path copied.'); return;
      case 'runGbu': await this.work(() => this.runGbu()); return;
      default: throw new Error('Unknown project-tools action.');
    }
    await this.context.workspaceState.update('projectTools.generation', this.state.generation);
    await this.refresh();
  }
  private async launch(id: string): Promise<void> {
    const overrides = vscode.workspace.getConfiguration('espos', vscode.Uri.file((await this.hooks.project()).root)).get<Record<string, string>>('desktopToolPaths', {});
    let plan = await desktopToolPlan(this.state.source ?? '', id, overrides[id]);
    if (plan.build) {
      await this.runTask(`Build ${desktopTools.find(tool => tool.id === id)!.name}`, plan.build.executable, plan.build.args, plan.build.cwd, true);
      // Prefer the resulting GUI apphost over leaving a dotnet-run console open.
      plan = await desktopToolPlan(this.state.source ?? '', id, overrides[id]);
    }
    await new Promise<void>((resolve, reject) => {
      const child = spawn(plan.executable, plan.args, {cwd: plan.cwd, windowsHide: false, detached: true, stdio: 'ignore', shell: false});
      child.once('error', reject); child.once('spawn', () => {child.unref(); resolve();});
    });
    await this.status('Desktop tool opened. Its existing saved settings and file selectors remain available.');
  }
  private async generate(message: Record<string, unknown>): Promise<void> {
    const source = this.source(), project = await toolProject(source, 'NgramTrie');
    if (!project) {throw new Error('The NgramTrie CLI is missing. Initialize the pinned AdvancedKeyboard dependency.');}
    const inputs = Array.isArray(message.inputs) ? message.inputs.map(input => single(input, 'corpus input')) : [];
    if (!inputs.length || inputs.some(input => !path.isAbsolute(input))) {throw new Error('Choose at least one absolute corpus directory or file.');}
    for (const input of inputs) {if (!await fs.stat(input).then(entry => entry.isDirectory() || entry.isFile(), () => false)) {throw new Error(`Corpus input is unavailable: ${input}`);}}
    const output = single(message.output, 'output file');
    if (!path.isAbsolute(output) || !/\.ngtr$/i.test(output)) {throw new Error('Choose an absolute .ngtr output file.');}
    if (await fileExists(output)) {
      const replace = await vscode.window.showWarningMessage(`Replace ${path.basename(output)}?`, {modal: true}, 'Replace model');
      if (replace !== 'Replace model') {return;}
    }
    const bytes = Number(message.bytes), workers = Number(message.workers), language = String(message.language);
    if (!Number.isInteger(bytes) || bytes < 40 || bytes > 16 * 1024 * 1024 || !Number.isInteger(workers) || workers < 1 || workers > 64) {throw new Error('Use a trie budget from 40 bytes to 16 MiB and 1–64 workers.');}
    if (!['en', 'es', 'fr', 'de', 'el', 'ar', 'hi', 'zh', 'bn', 'id', 'ur', 'ru'].includes(language)) {throw new Error('Choose a supported corpus language.');}
    if (message.removeOffensiveWords !== undefined && typeof message.removeOffensiveWords !== 'boolean') {throw new Error('Choose whether to remove offensive words.');}
    const removeOffensiveWords = message.removeOffensiveWords !== false;
    const filtering = removeOffensiveWords
      ? ['--offensive-wordlists', path.resolve(path.dirname(project), '..', 'wordlists', 'offensive')]
      : ['--keep-offensive-words'];
    if (removeOffensiveWords && !await fileExists(path.join(filtering[1], language + '.txt'))) {
      throw new Error(`The offensive-word list for ${language} is missing. Restore AdvancedKeyboard/tools/wordlists/offensive before generating a filtered trie.`);
    }
    this.state.generation = {inputs, output, bytes, workers, language, removeOffensiveWords}; await this.context.workspaceState.update('projectTools.generation', this.state.generation);
    await this.runTask('Generate n-gram trie', 'dotnet', ['run', '--project', project, '-c', 'Release', '--', ...inputs,
      '--trie-output', output, '--trie-size', String(bytes), '--workers', String(workers), '--language', language, '--low-memory', ...filtering], source, true);
    this.state.trie = {...inspectTrie(await fs.readFile(output), bytes), file: output}; this.state.page = 'trie';
    await this.refresh(); await this.status('Trie generation completed.');
  }
  private async runGbu(): Promise<void> {
    if (!this.state.trie?.file) {throw new Error('Inspect a model before running the common-spelling GBU suite.');}
    const source = this.source(), project = await toolProject(source, 'GBUTest');
    if (!project) {throw new Error('The GBUTest CLI is missing from AdvancedKeyboard.');}
    await this.runTask('GBU common-spelling and adjacent-key tests', 'dotnet', ['run', '--project', project, '-c', 'Release', '--', this.state.trie.file, '--json'], source, true);
    await this.status('GBU suite completed. Results are in its VS Code task terminal. Use GBU Tester and Regression for sentence-pair scoring.');
  }
  private async runTask(name: string, executable: string, args: string[], cwd: string, wait: boolean): Promise<void> {
    const identity = randomBytes(12).toString('hex');
    const task = new vscode.Task({type: 'espos-tool', tool: identity}, vscode.TaskScope.Workspace, name, 'ESP-OS Tools', new vscode.ProcessExecution(executable, args, {cwd}), ['$gcc']);
    task.presentationOptions = {reveal: vscode.TaskRevealKind.Always, panel: vscode.TaskPanelKind.Dedicated};
    if (!wait) {await vscode.tasks.executeTask(task); return;}
    await vscode.window.withProgress({location: vscode.ProgressLocation.Notification, title: `ESP-OS: ${name}`, cancellable: true}, async (progress, cancellation) => {
      progress.report({message: 'See the task terminal for progress and results.'});
      let execution: vscode.TaskExecution | undefined;
      let finish!: (code: number | undefined) => void;
      const completion = new Promise<number | undefined>(resolve => {finish = resolve;});
      const listener = vscode.tasks.onDidEndTaskProcess(event => {if (event.execution.task.definition.tool === identity) {finish(event.exitCode);}});
      const end = vscode.tasks.onDidEndTask(event => {if (event.execution.task.definition.tool === identity) {setTimeout(() => finish(undefined), 250).unref();}});
      const cancel = cancellation.onCancellationRequested(() => {execution?.terminate();});
      try {
        execution = await vscode.tasks.executeTask(task);
        if (cancellation.isCancellationRequested) {execution.terminate();}
        const code = await completion;
        if (cancellation.isCancellationRequested) {throw new Error(`${name} cancelled.`);}
        if (code !== 0) {throw new Error(`${name} exited with code ${code ?? 'unknown'}. See its task terminal.`);}
      } finally {listener.dispose(); end.dispose(); cancel.dispose();}
    });
  }
}
