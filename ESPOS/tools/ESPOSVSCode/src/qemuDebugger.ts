import * as vscode from 'vscode';
import * as path from 'node:path';
import {randomBytes} from 'node:crypto';
import {object} from './core';

export interface QemuDebuggerHooks {
  start(): Promise<void>;
  error(error: unknown): void;
  selectedProject(): string | undefined;
  configure?(): Promise<void>;
}
export interface DebuggerBreakpoint {
  id: string;
  kind: 'source' | 'function';
  enabled: boolean;
  label: string;
  file?: string;
  line?: number;
  condition: string;
  hitCondition: string;
  logMessage: string;
  verification: 'inactive' | 'pending' | 'verified' | 'unverified';
  message?: string;
}
export interface QemuDebuggerSnapshot {
  project?: string;
  session?: string;
  status: 'idle' | 'starting' | 'connected' | 'paused' | 'running';
  reason?: string;
  otherSessionActive: boolean;
  canStart: boolean;
  canContinue: boolean;
  canPause: boolean;
  canStep: boolean;
  canStop: boolean;
  editor?: {file: string; line: number};
  breakpoints: DebuggerBreakpoint[];
}
export interface QemuDebuggerRenderReport {breakpointCount: number; status: string; controlCount: number;}
interface Verification {verified: boolean; message?: string;}
interface SessionState {
  status: 'connected' | 'paused' | 'running';
  thread?: number;
  reason?: string;
  pending: Map<number, string[]>;
  verification: Map<string, Verification>;
  adapterIds: Map<number, string>;
}

function attribute(value: string): string {
  return value.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}
function fileKey(file: string, line: number): string {
  const normalized = path.normalize(file);
  return `source:${process.platform === 'win32' ? normalized.toLowerCase() : normalized}:${line}`;
}
function key(breakpoint: vscode.Breakpoint): string | undefined {
  if (breakpoint instanceof vscode.SourceBreakpoint) {return fileKey(breakpoint.location.uri.fsPath, breakpoint.location.range.start.line + 1);}
  if (breakpoint instanceof vscode.FunctionBreakpoint) {return `function:${breakpoint.functionName}`;}
  return undefined;
}
function owned(session: vscode.DebugSession | undefined): session is vscode.DebugSession {
  return Boolean(session && session.type === 'cppdbg' && typeof session.configuration.__esposQemuSession === 'string' && session.configuration.__esposQemuSession);
}
function text(value: unknown, label: string, maximum = 4096): string {
  if (typeof value !== 'string' || value.length > maximum || /[\x00-\x1f\x7f]/.test(value)) {throw new Error(`${label} must be a single line of at most ${maximum} characters.`);}
  return value.trim();
}

/** A native VS Code breakpoint editor and controls for ESP-OS-owned GDB sessions.
 * No project files or independent breakpoint store are created. The editor gutter,
 * this panel and the built-in Run and Debug view share VS Code's breakpoint API.
 */
export class QemuDebugger implements vscode.Disposable {
  private panel?: vscode.WebviewPanel;
  private readonly disposables: vscode.Disposable[] = [];
  private readonly sessions = new Map<string, SessionState>();
  private editor?: {file: string; line: number};
  private starting = false;
  private disposed = false;
  private rendered?: QemuDebuggerRenderReport;
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: QemuDebuggerHooks) {
    this.rememberEditor(vscode.window.activeTextEditor);
    this.disposables.push(
      vscode.debug.onDidChangeBreakpoints(() => {void this.refresh();}),
      vscode.debug.onDidChangeActiveDebugSession(() => {void this.refresh();}),
      vscode.debug.onDidStartDebugSession(() => {void this.refresh();}),
      vscode.debug.onDidTerminateDebugSession(session => {this.sessions.delete(session.id); void this.refresh();}),
      vscode.window.onDidChangeActiveTextEditor(editor => {this.rememberEditor(editor); void this.refresh();}),
      vscode.window.onDidChangeTextEditorSelection(event => {this.rememberEditor(event.textEditor); void this.refresh();}),
      vscode.debug.registerDebugAdapterTrackerFactory('cppdbg', {
        createDebugAdapterTracker: session => {
          if (!owned(session)) {return undefined;}
          const state: SessionState = {status: 'connected', pending: new Map(), verification: new Map(), adapterIds: new Map()};
          this.sessions.set(session.id, state);
          return {
            onWillReceiveMessage: message => this.trackRequest(state, message),
            onDidSendMessage: message => {if (this.trackResponse(state, message)) {void this.refresh();}},
            onExit: () => {this.sessions.delete(session.id); void this.refresh();},
          };
        },
      }));
  }
  private rememberEditor(editor: vscode.TextEditor | undefined): void {
    if (editor?.document.uri.scheme === 'file') {this.editor = {file: editor.document.uri.fsPath, line: editor.selection.active.line + 1};}
  }
  dispose(): void {
    if (this.disposed) {return;}
    this.disposed = true;
    this.panel?.dispose();
    this.panel = undefined;
    for (const disposable of this.disposables) {disposable.dispose();}
  }
  async open(): Promise<void> {
    if (this.disposed) {throw new Error('The QEMU debugger has been disposed.');}
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace to use the QEMU debugger.');}
    if (this.panel) {this.panel.reveal(); await this.refresh(); return;}
    const panel = vscode.window.createWebviewPanel('espos.qemuDebugger', 'ESP-OS QEMU Debugger', vscode.ViewColumn.Active,
      {enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [vscode.Uri.joinPath(this.context.extensionUri, 'media')]});
    this.panel = panel;
    panel.iconPath = vscode.Uri.joinPath(this.context.extensionUri, 'media', 'icon.png');
    const nonce = randomBytes(24).toString('hex');
    const resource = (file: string): string => attribute(panel.webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', file)).toString());
    panel.webview.html = `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource}; script-src 'nonce-${nonce}'; img-src ${panel.webview.cspSource};">
<title>ESP-OS QEMU Debugger</title><link rel="stylesheet" href="${resource('qemu-debugger.css')}"></head>
<body><main id="app" aria-label="QEMU debugger"></main><script nonce="${nonce}" src="${resource('qemu-debugger.js')}"></script></body></html>`;
    panel.onDidDispose(() => {if (this.panel === panel) {this.panel = undefined; this.rendered = undefined;}});
    panel.webview.onDidReceiveMessage(message => {void this.dispatch(message).catch(error => this.showError(error));});
  }
  report(): QemuDebuggerRenderReport | undefined {return this.rendered;}
  snapshot(): QemuDebuggerSnapshot {
    const session = vscode.debug.activeDebugSession;
    const active = owned(session) ? session : undefined;
    const state = active ? this.sessions.get(active.id) : undefined;
    const status = this.starting ? 'starting' : active ? state?.status ?? 'connected' : 'idle';
    const paused = status === 'paused' || status === 'connected';
    const breakpoints = vscode.debug.breakpoints.flatMap<DebuggerBreakpoint>(breakpoint => {
      const common = {id: breakpoint.id, enabled: breakpoint.enabled, condition: breakpoint.condition ?? '',
        hitCondition: breakpoint.hitCondition ?? '', logMessage: breakpoint.logMessage ?? ''};
      const verification = state?.verification.get(key(breakpoint) ?? '');
      const verified = !active || !breakpoint.enabled ? 'inactive' : verification ? verification.verified ? 'verified' : 'unverified' : 'pending';
      if (breakpoint instanceof vscode.SourceBreakpoint) {
        const file = breakpoint.location.uri.fsPath, line = breakpoint.location.range.start.line + 1;
        return [{...common, kind: 'source', label: `${path.basename(file)}:${line}`, file, line,
          verification: verified, message: verification?.message}];
      }
      if (breakpoint instanceof vscode.FunctionBreakpoint) {
        return [{...common, kind: 'function', label: breakpoint.functionName, verification: verified, message: verification?.message}];
      }
      return [];
    });
    return {project: this.hooks.selectedProject(), session: active?.name, status, reason: state?.reason,
      otherSessionActive: Boolean(session && !active), canStart: !this.starting && !active,
      canContinue: Boolean(active && paused), canStep: Boolean(active && paused),
      canPause: Boolean(active && (status === 'running' || status === 'connected')), canStop: Boolean(active),
      editor: this.editor ? {...this.editor} : undefined, breakpoints};
  }
  async refresh(): Promise<void> {
    if (this.panel && !this.disposed) {await this.panel.webview.postMessage({type: 'state', state: this.snapshot()});}
  }
  private showError(error: unknown): void {
    this.hooks.error(error);
    void this.panel?.webview.postMessage({type: 'status', error: true, message: error instanceof Error ? error.message : String(error)});
  }
  private async status(message: string): Promise<void> {await this.panel?.webview.postMessage({type: 'status', message, error: false});}
  private find(id: unknown): vscode.SourceBreakpoint | vscode.FunctionBreakpoint {
    const breakpoint = typeof id === 'string' ? vscode.debug.breakpoints.find(item => item.id === id) : undefined;
    if (!(breakpoint instanceof vscode.SourceBreakpoint) && !(breakpoint instanceof vscode.FunctionBreakpoint)) {throw new Error('This breakpoint no longer exists. Refresh the debugger.');}
    return breakpoint;
  }
  private replace(original: vscode.SourceBreakpoint | vscode.FunctionBreakpoint, enabled: boolean, condition = original.condition): void {
    const replacement = original instanceof vscode.SourceBreakpoint
      ? new vscode.SourceBreakpoint(original.location, enabled, condition, original.hitCondition, original.logMessage)
      : new vscode.FunctionBreakpoint(original.functionName, enabled, condition, original.hitCondition, original.logMessage);
    vscode.debug.removeBreakpoints([original]);
    vscode.debug.addBreakpoints([replacement]);
  }
  private async addSource(fileValue: unknown, lineValue: unknown, conditionValue: unknown): Promise<void> {
    let file = text(fileValue, 'Source path', 32768);
    if (!file) {throw new Error('Choose a source file.');}
    if (!path.isAbsolute(file)) {
      const project = this.hooks.selectedProject();
      if (!project) {throw new Error('Select a project before using a relative source path.');}
      file = path.resolve(project, file);
    }
    if (!Number.isInteger(lineValue) || Number(lineValue) < 1 || Number(lineValue) > 2147483647) {throw new Error('Line must be a whole number starting at 1.');}
    const line = Number(lineValue);
    const condition = text(conditionValue ?? '', 'Breakpoint condition') || undefined;
    const uri = vscode.Uri.file(file);
    const document = await vscode.workspace.openTextDocument(uri);
    if (line > document.lineCount) {throw new Error(`The source has ${document.lineCount} lines. Choose a line within this file.`);}
    const existing = vscode.debug.breakpoints.find(item => item instanceof vscode.SourceBreakpoint && key(item) === fileKey(file, line));
    if (existing instanceof vscode.SourceBreakpoint) {this.replace(existing, true, condition);}
    else {vscode.debug.addBreakpoints([new vscode.SourceBreakpoint(new vscode.Location(uri, new vscode.Position(line - 1, 0)), true, condition)]);}
    await this.status(`Breakpoint added at ${path.basename(file)}:${line}.`);
  }
  /** The webview and extension-host tests use the same validated operations. */
  async dispatch(value: unknown): Promise<void> {
    if (this.disposed) {throw new Error('The QEMU debugger has been disposed.');}
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace to use the QEMU debugger.');}
    const message = object(value);
    switch (message.type) {
      case 'ready': case 'refresh': await this.refresh(); return;
      case 'rendered':
        if (Number.isInteger(message.breakpointCount) && Number(message.breakpointCount) >= 0 && Number.isInteger(message.controlCount) && Number(message.controlCount) >= 0 && typeof message.status === 'string') {
          this.rendered = {breakpointCount: Number(message.breakpointCount), controlCount: Number(message.controlCount), status: message.status};
        }
        return;
      case 'start':
        if (this.starting || owned(vscode.debug.activeDebugSession)) {throw new Error('An ESP-OS QEMU debug session is already starting or active.');}
        this.starting = true; await this.refresh();
        try {await this.hooks.start();} finally {this.starting = false; await this.refresh();}
        return;
      case 'openRunDebug': await vscode.commands.executeCommand('workbench.view.debug'); return;
      case 'configureF5':
        if (!this.hooks.configure) {throw new Error('F5 configuration is unavailable.');}
        await this.hooks.configure(); return;
      case 'control': await this.control(message.action); return;
      case 'browseSource': {
        const selected = await vscode.window.showOpenDialog({title: 'Choose breakpoint source', canSelectMany: false, canSelectFiles: true, canSelectFolders: false,
          defaultUri: this.hooks.selectedProject() ? vscode.Uri.file(this.hooks.selectedProject()!) : undefined});
        if (selected?.[0]) {await this.panel?.webview.postMessage({type: 'sourceChosen', file: selected[0].fsPath});}
        return;
      }
      case 'addSource': await this.addSource(message.file, message.line, message.condition); break;
      case 'addCurrent':
        if (!this.editor) {throw new Error('Open a source file and place the cursor on the desired line first.');}
        await this.addSource(this.editor.file, this.editor.line, message.condition); break;
      case 'addFunction': {
        const name = text(message.name, 'Function name', 1024);
        if (!name) {throw new Error('Enter a function name, such as app_main.');}
        const condition = text(message.condition ?? '', 'Breakpoint condition') || undefined;
        const existing = vscode.debug.breakpoints.find(item => item instanceof vscode.FunctionBreakpoint && item.functionName === name);
        if (existing instanceof vscode.FunctionBreakpoint) {this.replace(existing, true, condition);}
        else {vscode.debug.addBreakpoints([new vscode.FunctionBreakpoint(name, true, condition)]);}
        await this.status(`Function breakpoint added: ${name}.`); break;
      }
      case 'toggle': {
        if (typeof message.enabled !== 'boolean') {throw new Error('Breakpoint enabled state must be true or false.');}
        const breakpoint = this.find(message.id); this.replace(breakpoint, message.enabled); break;
      }
      case 'condition': {
        const breakpoint = this.find(message.id);
        this.replace(breakpoint, breakpoint.enabled, text(message.condition, 'Breakpoint condition') || undefined); break;
      }
      case 'remove': vscode.debug.removeBreakpoints([this.find(message.id)]); break;
      case 'reveal': {
        const breakpoint = this.find(message.id);
        if (!(breakpoint instanceof vscode.SourceBreakpoint)) {throw new Error('This breakpoint has no source location until GDB resolves the function.');}
        await vscode.window.showTextDocument(breakpoint.location.uri, {viewColumn: vscode.ViewColumn.Beside, preview: false, selection: breakpoint.location.range}); break;
      }
      default: throw new Error('Unknown QEMU debugger action.');
    }
    await this.refresh();
  }
  private async control(action: unknown): Promise<void> {
    const session = vscode.debug.activeDebugSession;
    if (!owned(session)) {throw new Error('Select an active ESP-OS QEMU debug session before using these controls.');}
    if (action === 'stop') {await vscode.debug.stopDebugging(session); return;}
    const commands: Record<string, string> = {continue: 'continue', pause: 'pause', stepOver: 'next', stepInto: 'stepIn', stepOut: 'stepOut'};
    const command = typeof action === 'string' && Object.hasOwn(commands, action) ? commands[action] : undefined;
    if (!command) {throw new Error('Unknown QEMU execution control.');}
    const state = this.sessions.get(session.id);
    let thread = state?.thread;
    if (thread === undefined) {
      const result = object(await session.customRequest('threads'));
      const threads = Array.isArray(result.threads) ? result.threads : [];
      thread = threads.map(item => object(item).id).find(id => Number.isInteger(id) && Number(id) >= 0) as number | undefined;
    }
    if (thread === undefined) {throw new Error('GDB has not reported a thread yet. Wait for the connection to finish.');}
    await session.customRequest(command, {threadId: thread});
  }
  private trackRequest(state: SessionState, value: unknown): void {
    const message = object(value);
    if (message.type !== 'request' || !Number.isInteger(message.seq)) {return;}
    const args = object(message.arguments);
    const breakpoints = Array.isArray(args.breakpoints) ? args.breakpoints : [];
    if (message.command === 'setBreakpoints') {
      const file = object(args.source).path;
      if (typeof file !== 'string') {return;}
      state.pending.set(Number(message.seq), breakpoints.map(item => fileKey(file, Number(object(item).line))));
    } else if (message.command === 'setFunctionBreakpoints') {
      state.pending.set(Number(message.seq), breakpoints.map(item => `function:${String(object(item).name)}`));
    }
  }
  private trackResponse(state: SessionState, value: unknown): boolean {
    const message = object(value), body = object(message.body);
    if (message.type === 'event') {
      if (message.event === 'stopped') {
        state.status = 'paused';
        state.thread = Number.isInteger(body.threadId) ? Number(body.threadId) : undefined;
        state.reason = typeof body.description === 'string' ? body.description : typeof body.reason === 'string' ? body.reason : undefined;
        return true;
      } else if (message.event === 'continued') {state.status = 'running'; state.reason = undefined; return true;}
      else if (message.event === 'breakpoint') {
        const breakpoint = object(body.breakpoint), original = state.adapterIds.get(Number(breakpoint.id));
        if (original) {
          state.verification.set(original, {verified: breakpoint.verified === true, message: typeof breakpoint.message === 'string' ? breakpoint.message : undefined});
          return true;
        }
      }
      return false;
    }
    if (message.type !== 'response') {return false;}
    const pending = state.pending.get(Number(message.request_seq));
    if (!pending) {return false;}
    state.pending.delete(Number(message.request_seq));
    const results = Array.isArray(body.breakpoints) ? body.breakpoints : [];
    pending.forEach((original, index) => {
      const result = object(results[index]);
      state.verification.set(original, {verified: message.success === true && result.verified === true,
        message: typeof result.message === 'string' ? result.message : message.success === false && typeof message.message === 'string' ? message.message : undefined});
      if (Number.isInteger(result.id)) {state.adapterIds.set(Number(result.id), original);}
    });
    return true;
  }
}
