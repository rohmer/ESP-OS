import * as vscode from 'vscode';
import * as path from 'node:path';
import {randomBytes} from 'node:crypto';
import {ConfigEditorModel, ConfigSection} from './configModel';
import {EspProject, object, projectKey, readJson, readProject} from './core';

export const configurationViewType = 'espos.projectCreator';
interface EditorHooks {
  validate(project: EspProject): Promise<void>;
  configure(project: EspProject): Promise<void>;
  regenerate(project: EspProject): Promise<void>;
  saved(): Promise<void>;
  error(error: unknown): void;
}
interface RenderReport {sectionId: string; fieldCount: number;}
export interface ConfigurationSnapshot {
  projectName: string; projectRoot: string; generated: boolean; dirty: boolean;
  activeSection: string; sections: ConfigSection[]; issues: string[];
}
function escapeAttribute(value: string): string {
  return value.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}

/** A normal VS Code text document backs the form, including undo, save and close prompts. */
export class ConfigurationEditor implements vscode.CustomTextEditorProvider, vscode.Disposable {
  private readonly sessions = new Map<string, EditorSession>();
  private readonly requestedSections = new Map<string, string>();
  private readonly registration: vscode.Disposable;
  private schema?: Record<string, unknown>;
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: EditorHooks) {
    this.registration = vscode.window.registerCustomEditorProvider(configurationViewType, this,
      {webviewOptions: {retainContextWhenHidden: true}, supportsMultipleEditorsPerDocument: false});
  }
  dispose(): void {
    this.registration.dispose();
    for (const session of [...this.sessions.values()]) {session.dispose();}
  }
  async open(project: EspProject, section = 'project'): Promise<void> {
    const key = projectKey(project.config);
    this.requestedSections.set(key, section);
    await vscode.commands.executeCommand('vscode.openWith', vscode.Uri.file(project.config), configurationViewType, {preview: false});
    const session = this.sessions.get(key);
    if (session) {await session.navigate(section);}
  }
  async resolveCustomTextEditor(document: vscode.TextDocument, panel: vscode.WebviewPanel): Promise<void> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace to edit ESP-OS project settings.');}
    this.schema ??= await readJson(this.context.asAbsolutePath('schemas/espos.schema.json'));
    const project = await readProject(document.uri.fsPath);
    const key = projectKey(project.config);
    const session = new EditorSession(document, panel, project, this.schema, this.context, this.hooks,
      this.requestedSections.get(key) ?? 'project', () => this.sessions.delete(key));
    this.sessions.set(key, session);
    this.requestedSections.delete(key);
  }
  // These same operations back the UI and the isolated extension-host integration suite.
  snapshot(config: string): ConfigurationSnapshot | undefined {return this.sessions.get(projectKey(config))?.snapshot();}
  report(config: string): RenderReport | undefined {return this.sessions.get(projectKey(config))?.renderReport;}
  async dispatch(config: string, message: unknown): Promise<void> {
    const session = this.sessions.get(projectKey(config));
    if (!session) {throw new Error('Open this project in the embedded Project Creator first.');}
    await session.dispatch(message);
  }
}

class EditorSession implements vscode.Disposable {
  private readonly disposables: vscode.Disposable[] = [];
  private activeSection: string;
  private ownEdit = false;
  private disposed = false;
  private queue: Promise<void> = Promise.resolve();
  renderReport?: RenderReport;
  constructor(private readonly document: vscode.TextDocument, private readonly panel: vscode.WebviewPanel,
    private readonly project: EspProject, private readonly schema: Record<string, unknown>,
    context: vscode.ExtensionContext, private readonly hooks: EditorHooks, section: string, onDispose: () => void) {
    this.activeSection = section;
    panel.webview.options = {enableScripts: true, localResourceRoots: [vscode.Uri.joinPath(context.extensionUri, 'media')]};
    const nonce = randomBytes(24).toString('hex');
    const resource = (file: string): string => escapeAttribute(panel.webview.asWebviewUri(vscode.Uri.joinPath(context.extensionUri, 'media', file)).toString());
    panel.title = `Project Creator: ${project.name}`;
    panel.iconPath = vscode.Uri.joinPath(context.extensionUri, 'media', 'icon.png');
    panel.webview.html = `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource}; script-src 'nonce-${nonce}'; img-src ${panel.webview.cspSource};">
<title>ESP-OS Project Creator</title><link rel="stylesheet" href="${resource('configurator.css')}"></head>
<body><div id="app"></div><script nonce="${nonce}" src="${resource('configurator.js')}"></script></body></html>`;
    this.disposables.push(panel.onDidDispose(() => {this.dispose(); onDispose();}),
      panel.webview.onDidReceiveMessage(message => {void this.dispatch(message).catch(error => {
        const data = object(message);
        if (['change', 'unset'].includes(String(data.type)) && Array.isArray(data.path)) {
          void panel.webview.postMessage({type: 'fieldError', path: data.path, message: error instanceof Error ? error.message : String(error)});
        }
        this.showError(error);
      });}),
      vscode.workspace.onDidChangeTextDocument(event => {
        if (event.document !== document) {return;}
        if (this.ownEdit) {void this.panel.webview.postMessage({type: 'changed', dirty: document.isDirty});}
        else {void this.sendState().catch(error => this.showError(error));}
      }),
      vscode.workspace.onDidSaveTextDocument(saved => {
        if (saved === document) {
          void this.sendState().catch(error => this.showError(error));
          void this.hooks.saved().catch(error => this.showError(error));
        }
      }));
  }
  dispose(): void {
    if (this.disposed) {return;}
    this.disposed = true;
    for (const disposable of this.disposables) {disposable.dispose();}
  }
  snapshot(): ConfigurationSnapshot {
    const model = new ConfigEditorModel(this.document.getText(), this.schema);
    const sections = model.sections;
    // A generated project's directory/name belongs to Creator's metadata and cannot be renamed by regeneration.
    for (const section of sections) {
      for (const field of section.fields) {
        if (this.project.generated && field.path.join('.') === 'espos.name') {field.readOnly = true;}
      }
    }
    sections.splice(1, 0, {id: 'hardware', title: 'Hardware', description: 'The build target comes from ESP-IDF and the project build configuration. Display and PSRAM options are on the LVGL page.', fields: [
      {path: ['$build', 'target'], label: 'ESP32 target', description: 'The form preserves your selected processor and hardware SDK configuration.',
        type: 'string', value: this.project.target || 'Selected by ESP-IDF (default ESP32-S3)', readOnly: true},
    ]});
    return {projectName: this.project.name, projectRoot: this.project.root, generated: this.project.generated,
      dirty: this.document.isDirty, activeSection: this.activeSection, sections, issues: []};
  }
  async navigate(section: string): Promise<void> {this.activeSection = section; await this.sendState();}
  private async sendState(): Promise<void> {
    if (!this.disposed) {await this.panel.webview.postMessage({type: 'state', state: this.snapshot()});}
  }
  private async status(message: string, error = false): Promise<void> {
    await this.panel.webview.postMessage({type: 'status', message, error});
  }
  private showError(error: unknown): void {
    this.hooks.error(error);
    void this.status(error instanceof Error ? error.message : String(error), true);
  }
  dispatch(message: unknown): Promise<void> {
    const next = this.queue.then(() => this.handle(message));
    this.queue = next.catch(() => undefined);
    return next;
  }
  private async edit(pathParts: unknown, value: unknown, unset = false): Promise<void> {
    if (!Array.isArray(pathParts) || pathParts.some(part => typeof part !== 'string') || pathParts.length > 12) {throw new Error('Invalid setting path.');}
    if (this.project.generated && pathParts.join('.') === 'espos.name') {throw new Error('Renaming a generated project requires creating a new project.');}
    const model = new ConfigEditorModel(this.document.getText(), this.schema);
    if (unset) {model.unset(pathParts as string[]);} else {model.set(pathParts as string[], value);}
    const text = model.serialize();
    if (text === this.document.getText()) {return;}
    const edit = new vscode.WorkspaceEdit();
    edit.replace(this.document.uri, new vscode.Range(0, 0, this.document.lineCount, 0), text);
    this.ownEdit = true;
    try {
      if (!await vscode.workspace.applyEdit(edit)) {throw new Error('The YAML changed before the edit could be applied. Try again.');}
    } finally {this.ownEdit = false;}
    await this.panel.webview.postMessage({type: 'changed', path: pathParts, dirty: this.document.isDirty});
    if (['espos.profile', 'lvgl.board', 'mqtt.tls'].includes(pathParts.join('.'))) {await this.sendState();}
  }
  private async save(): Promise<void> {
    // Parse again so malformed edits from a side-by-side YAML editor cannot be overwritten by stale form state.
    new ConfigEditorModel(this.document.getText(), this.schema);
    if (!await this.document.save()) {throw new Error('The YAML could not be saved. Resolve the editor’s file conflict and try again.');}
    await this.sendState();
    await this.status(this.project.generated ? 'Settings saved. Regenerate the project to update included components and build files.'
      : 'Settings saved. The next native configure/build will apply these features.');
  }
  private async handle(value: unknown): Promise<void> {
    if (this.disposed) {return;}
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace to edit project settings.');}
    const message = object(value);
    switch (message.type) {
      case 'ready': await this.sendState(); break;
      case 'rendered':
        if (typeof message.sectionId === 'string' && Number.isInteger(message.fieldCount)) {
          this.activeSection = message.sectionId;
          this.renderReport = {sectionId: message.sectionId, fieldCount: Number(message.fieldCount)};
        }
        break;
      case 'navigate':
        if (typeof message.sectionId === 'string') {await this.navigate(message.sectionId);}
        break;
      case 'change': await this.edit(message.path, message.value); break;
      case 'unset': await this.edit(message.path, undefined, true); await this.sendState(); break;
      case 'save': await this.save(); break;
      case 'reload':
        // Reload the current document, including unsaved edits; discarding belongs to VS Code's Revert command.
        await this.sendState(); await this.status('Form refreshed from the current YAML document.'); break;
      case 'openYaml':
        await vscode.commands.executeCommand('vscode.openWith', this.document.uri, 'default', {viewColumn: vscode.ViewColumn.Beside, preview: false}); break;
      case 'browse': {
        const field = new ConfigEditorModel(this.document.getText(), this.schema).fields.find(item => JSON.stringify(item.path) === JSON.stringify(message.path));
        if (!field?.browse || field.readOnly) {throw new Error('This setting does not accept a host path.');}
        const selection = await vscode.window.showOpenDialog({title: field.label, defaultUri: vscode.Uri.file(this.project.root),
          canSelectFiles: field.browse === 'file', canSelectFolders: field.browse === 'directory', canSelectMany: false});
        if (selection?.[0]) {
          const selected = selection[0].fsPath;
          const relative = path.relative(this.project.root, selected);
          const file = relative && !relative.startsWith('..' + path.sep) && relative !== '..' && !path.isAbsolute(relative) ? relative : selected;
          await this.edit(message.path, file.split(path.sep).join('/'));
          await this.sendState();
        }
        break;
      }
      case 'validate': await this.save(); await this.hooks.validate(this.project); break;
      case 'configure': await this.save(); await this.hooks.configure(this.project); break;
      case 'regenerate':
        await this.save();
        if (this.project.generated) {await this.hooks.regenerate(this.project);}
        else {await this.hooks.configure(this.project);}
        break;
      default: throw new Error('Unsupported Project Creator action.');
    }
  }
}
