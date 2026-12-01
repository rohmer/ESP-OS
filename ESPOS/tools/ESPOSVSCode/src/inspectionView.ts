import * as vscode from 'vscode';
import * as path from 'node:path';
import * as fs from 'node:fs/promises';
import {createHash, randomBytes} from 'node:crypto';
import {parseDocument} from 'yaml';
import {EspProject, object, projectKey} from './core';
import {AssetPreview, SourceLocation, SizeReport, crashLocations, normalizeSize, previewAssets} from './inspectionModel';

type Section = 'size' | 'crash' | 'assets';
interface InspectionHooks {
  project(): Promise<EspProject>;
  inspect(mode: 'size' | 'crash', options: Record<string, string>, cancellation: vscode.CancellationToken): Promise<unknown>;
  build(): Promise<void>;
  error(error: unknown): void;
}
export interface InspectionSnapshot {
  section: Section; busy: boolean; project?: string; size?: SizeReport; assets?: AssetPreview;
  coreFile: string; elfFile: string; mapFile: string; crash?: string; locations: SourceLocation[]; message?: string;
}
export class InspectionView implements vscode.Disposable {
  private panel?: vscode.WebviewPanel;
  private cancellation?: vscode.CancellationTokenSource;
  private state: InspectionSnapshot = {section: 'size', busy: false, coreFile: '', elfFile: '', mapFile: '', locations: []};
  private rendered?: {section: string; rowCount: number};
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: InspectionHooks) {}
  dispose(): void {this.cancellation?.cancel(); this.cancellation?.dispose(); this.panel?.dispose(); this.panel = undefined;}
  snapshot(): InspectionSnapshot {return structuredClone(this.state);}
  report(): {section: string; rowCount: number} | undefined {return this.rendered;}
  async open(section: Section = 'size', coreFile?: string): Promise<void> {
    const project = await this.hooks.project();
    const changed = Boolean(this.state.project && projectKey(this.state.project) !== projectKey(project.root));
    if (this.state.busy && changed) {throw new Error('Cancel the running inspection before switching projects.');}
    if (this.state.busy && coreFile && coreFile !== this.state.coreFile) {throw new Error('Cancel the running inspection before choosing another crash dump.');}
    if (this.state.busy && section !== this.state.section) {throw new Error('Cancel the current inspection before changing views.');}
    if (changed) {this.state = {section, busy: false, project: project.root, coreFile: '', elfFile: '', mapFile: '', locations: []};}
    this.state.project = project.root;
    this.state.section = section;
    if (coreFile) {this.state.coreFile = coreFile;}
    if (!this.panel) {
      const panel = vscode.window.createWebviewPanel('espos.inspection', 'ESP-OS Build and Crash Analysis', vscode.ViewColumn.Active,
        {enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [vscode.Uri.joinPath(this.context.extensionUri, 'media')]});
      this.panel = panel;
      const nonce = randomBytes(24).toString('hex');
      const resource = (file: string): string => panel.webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', file)).toString();
      panel.webview.html = `<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource}; script-src 'nonce-${nonce}';"><link rel="stylesheet" href="${resource('inspection.css')}"></head><body><main id="app"></main><script nonce="${nonce}" src="${resource('inspection.js')}"></script></body></html>`;
      panel.onDidDispose(() => {if (this.panel === panel) {this.cancellation?.cancel(); this.panel = undefined; this.rendered = undefined;}});
      panel.webview.onDidReceiveMessage(message => {void this.dispatch(message).catch(error => {
        this.hooks.error(error); this.state.message = error instanceof Error ? error.message : String(error); void this.refresh();
      });});
    } else {this.panel.reveal();}
    await this.refresh();
  }
  private async refresh(): Promise<void> {await this.panel?.webview.postMessage({type: 'state', state: this.state});}
  private baselineKey(): string {
    const filename = this.state.size!.mapFile;
    return 'inspection.baseline.' + createHash('sha256').update(process.platform === 'win32' ? filename.toLowerCase() : filename).digest('hex');
  }
  async dispatch(value: unknown): Promise<void> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before inspecting project artifacts.');}
    const message = object(value);
    if (message.type === 'ready') {await this.refresh(); return;}
    if (message.type === 'rendered') {
      if (typeof message.section === 'string' && Number.isSafeInteger(message.rowCount)) {this.rendered = {section: message.section, rowCount: Number(message.rowCount)};}
      return;
    }
    if (message.type === 'section' && ['size', 'crash', 'assets'].includes(String(message.section))) {
      if (this.state.busy) {throw new Error('Cancel the current inspection before changing views.');}
      this.state.section = message.section as Section; await this.refresh(); return;
    }
    if (message.type === 'cancel') {this.cancellation?.cancel(); return;}
    if (message.type === 'browse' && ['coreFile', 'elfFile', 'mapFile'].includes(String(message.field))) {
      const field = message.field as 'coreFile' | 'elfFile' | 'mapFile';
      const picked = await vscode.window.showOpenDialog({canSelectMany: false, canSelectFolders: false, title: `Select ${field === 'coreFile' ? 'crash dump' : field === 'elfFile' ? 'matching application ELF' : 'linker map'}`});
      if (picked?.[0]) {this.state[field] = picked[0].fsPath;}
      await this.refresh(); return;
    }
    if (message.type === 'baseline') {
      if (!this.state.size) {throw new Error('Analyze an existing build before saving a baseline.');}
      await this.context.workspaceState.update(this.baselineKey(), this.state.size);
      this.state.message = 'Baseline saved for this map file.'; await this.refresh(); return;
    }
    if (message.type === 'export') {
      const save = await vscode.window.showSaveDialog({defaultUri: vscode.Uri.file(path.join(this.state.project ?? '.', `espos-${this.state.section}-report.json`))});
      if (save) {await vscode.workspace.fs.writeFile(save, Buffer.from(JSON.stringify(this.state, null, 2)));}
      return;
    }
    if (message.type === 'source') {
      const location = this.state.locations[Number(message.index)];
      if (!location || !Number.isInteger(message.index)) {throw new Error('Choose a source location from the decoded crash report.');}
      await vscode.window.showTextDocument(vscode.Uri.file(location.file), {preview: false, selection: new vscode.Range(location.line - 1, 0, location.line - 1, 0)}); return;
    }
    if (message.type === 'buildAssets') {await this.hooks.build(); return;}
    if (message.type !== 'analyze') {throw new Error('Unknown inspection action.');}
    if (this.state.busy) {throw new Error('An inspection is already running.');}
    this.state.busy = true; this.state.message = undefined;
    this.cancellation = new vscode.CancellationTokenSource();
    try {
      const project = await this.hooks.project();
      if (this.state.project && projectKey(this.state.project) !== projectKey(project.root)) {throw new Error('The selected project changed. Reopen the inspection view to choose that project\'s artifacts.');}
      this.state.project = project.root;
      for (const field of ['mapFile', 'coreFile', 'elfFile'] as const) {
        if (typeof message[field] === 'string') {
          if (/[\x00-\x1f\x7f]/.test(message[field] as string)) {throw new Error('File paths cannot contain control characters.');}
          this.state[field] = (message[field] as string).trim();
        }
      }
      await this.refresh();
      if (this.state.section === 'assets') {
        const document = parseDocument(await fs.readFile(project.config, 'utf8'));
        if (document.errors.length) {throw new Error('Fix invalid project YAML before previewing assets.');}
        const config = object(document.toJS({maxAliasCount: 50}));
        const storage = object(config.fat_filesystem);
        const input = storage.content_directory;
        if (typeof input !== 'string' || !input.trim()) {throw new Error('Select a FAT host content directory in Project Creator first.');}
        const directory = path.isAbsolute(input) ? input : path.resolve(project.root, input);
        const bytes = typeof storage.partition_size_kib === 'number' ? storage.partition_size_kib * 1024 : 512 * 1024;
        const abort = new AbortController();
        const subscription = this.cancellation.token.onCancellationRequested(() => abort.abort());
        if (this.cancellation.token.isCancellationRequested) {abort.abort();}
        try {this.state.assets = await previewAssets(directory, bytes, 10000, abort.signal);}
        finally {subscription.dispose();}
        this.state.message = 'Source bytes exclude FAT metadata. The native filesystem builder validates the final image during Build.';
      } else {
        const options: Record<string, string> = {};
        if (this.state.section === 'size') {options.mapFile = this.state.mapFile;}
        else {options.coreFile = this.state.coreFile; options.elfFile = this.state.elfFile;}
        const raw = await this.hooks.inspect(this.state.section, options, this.cancellation.token);
        if (this.cancellation.token.isCancellationRequested) {throw new Error('Inspection cancelled.');}
        if (this.state.section === 'size') {
          this.state.size = normalizeSize(raw);
          const previous = this.context.workspaceState.get<SizeReport>(this.baselineKey());
          if (previous?.target === this.state.size.target) {this.state.size = normalizeSize(raw, previous);}
          else {await this.context.workspaceState.update(this.baselineKey(), this.state.size); this.state.message = 'First report saved as baseline. Later reports show changes; Save baseline replaces it.';}
        } else {
          const output = object(raw);
          if (typeof output.text !== 'string') {throw new Error('The crash decoder returned an unsupported report.');}
          this.state.crash = output.text;
          this.state.elfFile = typeof output.elfFile === 'string' ? output.elfFile : this.state.elfFile;
          this.state.locations = crashLocations(output.text);
        }
      }
    } finally {
      this.state.busy = false; this.cancellation.dispose(); this.cancellation = undefined; await this.refresh();
    }
  }
}
