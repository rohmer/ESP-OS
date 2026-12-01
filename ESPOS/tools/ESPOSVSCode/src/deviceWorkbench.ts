import * as vscode from 'vscode';
import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {createHash, randomBytes} from 'node:crypto';
import {EspProject, object} from './core';
import {DeviceClient, DeviceFiles, DeviceScheduler, DiscoveredDevice, deviceEndpoint, deviceFilePath, deviceTransferLimit, discoverDevices} from './deviceClient';

export type DeviceSection = 'health' | 'settings' | 'ota' | 'scheduler' | 'files' | 'crash';
const sections: DeviceSection[] = ['health', 'settings', 'ota', 'scheduler', 'files', 'crash'];
export interface DeviceWorkbenchHooks {
  project(): Promise<EspProject>;
  error(error: unknown): void;
  decodeCrash?(filename: string): Promise<void>;
  previewAssets?(): Promise<void>;
}
export interface DeviceSample {at: number; freeHeap: number | null; freePsram: number | null;}
export interface DeviceWorkbenchSnapshot {
  section: DeviceSection; project?: string; endpoint: string; connected: boolean; polling: boolean; busy: boolean;
  caPath: string; health?: Record<string, unknown>; history: DeviceSample[]; discovered: DiscoveredDevice[];
  settings: {key: string; text: string}; directory: string; files?: DeviceFiles; scheduler?: DeviceScheduler;
  crashFile?: string; notice?: {message: string; error: boolean};
}
export function deviceSecretKey(endpoint: string): string {return `espos.device.token:${deviceEndpoint(endpoint)}`;}
function safeText(value: unknown, label: string, maximum = 2048): string {
  if (typeof value !== 'string' || value.length > maximum || /[\x00-\x1f\x7f]/.test(value)) {throw new Error(`${label} must be a single line of at most ${maximum} characters.`);}
  return value.trim();
}
function attribute(value: string): string {return value.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;');}
function numeric(value: unknown): number | null {return typeof value === 'number' && Number.isFinite(value) && value >= 0 ? value : null;}

/** Project-scoped administration UI. Opening/rendering is offline; all network
 * activity and mutations follow explicit actions. Tokens live only in VS Code
 * SecretStorage and the bounded client, never the webview or public preferences.
 */
export class DeviceWorkbench implements vscode.Disposable {
  private panel?: vscode.WebviewPanel;
  private project?: EspProject;
  private client?: DeviceClient;
  private connecting?: DeviceClient;
  private generation = 0;
  private timer?: NodeJS.Timeout;
  private polling = false;
  private busy = false;
  private disposed = false;
  private section: DeviceSection = 'health';
  private endpoint = '';
  private caPath = '';
  private health?: Record<string, unknown>;
  private history: DeviceSample[] = [];
  private discovered: DiscoveredDevice[] = [];
  private setting = {key: 'app', text: '{\n  \n}'};
  private directory = '';
  private files?: DeviceFiles;
  private schedule?: DeviceScheduler;
  private crashFile?: string;
  private notice?: {message: string; error: boolean};
  private rendered?: {section: string; connected: boolean; controls: number; samples: number};
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: DeviceWorkbenchHooks) {}
  private profileKey(): string {return `device.profile.${createHash('sha256').update(this.project?.root ?? 'workspace').digest('hex')}`;}
  dispose(): void {this.disposed = true; this.disconnect(); this.panel?.dispose(); this.panel = undefined;}
  async open(section: DeviceSection = 'health'): Promise<void> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before opening Device Workbench.');}
    if (!sections.includes(section)) {throw new Error('Unknown Device Workbench section.');}
    const project = await this.hooks.project();
    if (this.project?.root !== project.root) {
      this.disconnect(); this.project = project;
      const profile = object(this.context.workspaceState.get(this.profileKey()));
      this.endpoint = typeof profile.endpoint === 'string' ? profile.endpoint : '';
      this.caPath = typeof profile.caPath === 'string' ? profile.caPath : '';
      this.health = undefined; this.history = []; this.files = undefined; this.schedule = undefined; this.directory = ''; this.crashFile = undefined;
    }
    this.section = section;
    if (this.panel) {this.panel.reveal(); await this.refresh(); return;}
    const panel = vscode.window.createWebviewPanel('espos.deviceWorkbench', 'ESP-OS Device Workbench', vscode.ViewColumn.Active,
      {enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [vscode.Uri.joinPath(this.context.extensionUri, 'media')]});
    this.panel = panel;
    panel.iconPath = vscode.Uri.joinPath(this.context.extensionUri, 'media', 'icon.png');
    const nonce = randomBytes(24).toString('hex');
    const resource = (file: string): string => attribute(panel.webview.asWebviewUri(vscode.Uri.joinPath(this.context.extensionUri, 'media', file)).toString());
    panel.webview.html = `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${panel.webview.cspSource}; script-src 'nonce-${nonce}'; img-src ${panel.webview.cspSource};">
<title>ESP-OS Device Workbench</title><link rel="stylesheet" href="${resource('device-workbench.css')}"></head><body><main id="app"></main>
<script nonce="${nonce}" src="${resource('device-workbench.js')}"></script></body></html>`;
    panel.onDidDispose(() => {if (this.panel === panel) {this.disconnect(); this.panel = undefined; this.rendered = undefined;}});
    panel.webview.onDidReceiveMessage(message => {void this.dispatch(message).catch(error => this.fail(error));});
  }
  report(): {section: string; connected: boolean; controls: number; samples: number} | undefined {return this.rendered;}
  snapshot(): DeviceWorkbenchSnapshot {
    // Deliberately construct public state; never spread clients, connections or
    // values returned by the write-only native password/token prompts here.
    return {section: this.section, project: this.project?.root, endpoint: this.endpoint, connected: Boolean(this.client), polling: this.polling,
      busy: this.busy, caPath: this.caPath, health: this.health ? structuredClone(this.health) : undefined,
      history: this.history.map(sample => ({...sample})), discovered: this.discovered.map(device => ({...device, addresses: [...device.addresses]})),
      settings: {...this.setting}, directory: this.directory, files: this.files ? structuredClone(this.files) : undefined,
      scheduler: this.schedule ? structuredClone(this.schedule) : undefined, crashFile: this.crashFile, notice: this.notice ? {...this.notice} : undefined};
  }
  async refresh(): Promise<void> {if (this.panel && !this.disposed) {await this.panel.webview.postMessage({type: 'state', state: this.snapshot()});}}
  private async say(message: string, error = false): Promise<void> {this.notice = {message, error}; await this.refresh();}
  private fail(error: unknown): void {this.hooks.error(error); void this.say(error instanceof Error ? error.message : 'Device action failed.', true);}
  private requireClient(): DeviceClient {if (!this.client) {throw new Error('Connect to a device before using this action.');} return this.client;}
  private async profile(): Promise<void> {await this.context.workspaceState.update(this.profileKey(), {endpoint: this.endpoint, caPath: this.caPath});}
  private async token(endpoint: string, replace = false): Promise<string | undefined> {
    const key = deviceSecretKey(endpoint);
    const existing = replace ? undefined : await this.context.secrets.get(key);
    if (existing) {return existing;}
    const token = await vscode.window.showInputBox({title: `ESP-OS administration token for ${endpoint}`, password: true, ignoreFocusOut: true,
      prompt: 'The token is saved in VS Code SecretStorage and never sent to the webview.',
      validateInput: value => /^[\x21-\x7e]{32,96}$/.test(value) ? undefined : 'Enter the device’s 32–96 character administration token.'});
    if (token === undefined) {return undefined;}
    await this.context.secrets.store(key, token); return token;
  }
  /** Used by native prompts and integration tests, never accepts a webview token. */
  async connect(value: string, tokenOverride?: string): Promise<void> {
    const endpoint = deviceEndpoint(value);
    const token = tokenOverride ?? await this.token(endpoint);
    if (token === undefined) {return;}
    let ca: Buffer | undefined;
    if (this.caPath) {const info = await fs.stat(this.caPath); if (!info.isFile() || info.size > 256 * 1024) {throw new Error('Choose a CA certificate file no larger than 256 KiB.');} ca = await fs.readFile(this.caPath); if (ca.length > 256 * 1024) {throw new Error('The CA certificate file is too large.');}}
    this.disconnect();
    const client = new DeviceClient({endpoint, token, ca});
    const generation = this.generation;
    this.connecting = client;
    try {
      const health = await client.status();
      if (this.disposed || generation !== this.generation) {client.close(); return;}
      if (tokenOverride !== undefined) {await this.context.secrets.store(deviceSecretKey(endpoint), tokenOverride);}
      this.client = client; this.endpoint = endpoint; this.health = health; this.history = []; this.sample(health);
      await this.profile();
      await this.say(`Connected to ${endpoint}. Live polling is off until you start it.`);
    } catch (error) {client.close(); throw error;}
    finally {if (this.connecting === client) {this.connecting = undefined;}}
  }
  disconnect(): void {this.generation++; this.polling = false; if (this.timer) {clearTimeout(this.timer);} this.timer = undefined; this.connecting?.close(); this.connecting = undefined; this.client?.close(); this.client = undefined;}
  private sample(health: Record<string, unknown>): void {
    this.history.push({at: Date.now(), freeHeap: numeric(health.free_heap), freePsram: numeric(health.free_psram)});
    if (this.history.length > 120) {this.history.splice(0, this.history.length - 120);}
  }
  private async healthOnce(): Promise<void> {
    const client = this.requireClient(), health = await client.status();
    if (this.client !== client) {return;}
    this.health = health; this.sample(health); await this.refresh();
  }
  private pollNext(): void {
    if (!this.polling || !this.client || this.disposed) {return;}
    this.timer = setTimeout(() => {
      void this.healthOnce().catch(error => {this.polling = false; this.fail(error);}).finally(() => {this.pollNext();});
    }, 2000);
  }
  private async directoryOnce(directory: string): Promise<void> {
    const client = this.requireClient(); const normalized = deviceFilePath(directory, true); const files = await client.files(normalized);
    if (this.client === client) {this.directory = normalized; this.files = files;}
  }
  private async saveDownload(data: Buffer, suggested: string): Promise<string | undefined> {
    const selected = await vscode.window.showSaveDialog({title: 'Save device download', defaultUri: vscode.Uri.file(path.join(this.project?.root ?? process.cwd(), path.basename(suggested)))});
    if (!selected) {return undefined;} await vscode.workspace.fs.writeFile(selected, data); return selected.fsPath;
  }
  private async credentials(kind: 'wifi' | 'mqtt_auth'): Promise<void> {
    const client = this.requireClient();
    const first = await vscode.window.showInputBox({title: kind === 'wifi' ? 'Wi-Fi network name (SSID)' : 'MQTT username', ignoreFocusOut: true,
      validateInput: value => kind === 'wifi' && (!value || Buffer.byteLength(value) > 32) ? 'Enter an SSID of 1–32 UTF-8 bytes.' : undefined});
    if (first === undefined) {return;}
    const password = await vscode.window.showInputBox({title: kind === 'wifi' ? 'Wi-Fi password' : 'MQTT password', password: true, ignoreFocusOut: true,
      prompt: 'Credentials are write-only. They are not saved in extension settings or shown in this panel.'});
    if (password === undefined) {return;}
    await client.saveSettings(kind, kind === 'wifi' ? {ssid: first, password} : {username: first, password}, true);
    await this.say(kind === 'wifi' ? 'Wi-Fi credentials queued. Reboot explicitly when ready; the current connection remains active.' : 'MQTT credentials saved; the device will reload its MQTT session.');
  }
  async dispatch(value: unknown): Promise<void> {
    if (this.disposed) {throw new Error('Device Workbench has been disposed.');}
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before using Device Workbench.');}
    const message = object(value);
    if (message.type === 'ready') {await this.refresh(); return;}
    if (message.type === 'rendered') {
      if (typeof message.section === 'string' && typeof message.connected === 'boolean' && Number.isInteger(message.controls) && Number.isInteger(message.samples)) {
        this.rendered = {section: message.section, connected: message.connected, controls: Number(message.controls), samples: Number(message.samples)};
      } return;
    }
    if (message.type === 'section') {
      if (!sections.includes(message.section as DeviceSection)) {throw new Error('Unknown Device Workbench section.');}
      this.section = message.section as DeviceSection; await this.refresh(); return;
    }
    if (message.type === 'disconnect') {this.disconnect(); await this.say('Disconnected.'); return;}
    if (message.type === 'stopPolling') {this.polling = false; if (this.timer) {clearTimeout(this.timer);} this.timer = undefined; await this.refresh(); return;}
    if (this.busy) {throw new Error('Wait for the current device action to finish.');}
    this.busy = true; await this.refresh();
    try {
      switch (message.type) {
        case 'connect': await this.connect(safeText(message.endpoint, 'Device address')); break;
        case 'changeToken': {
          const endpoint = deviceEndpoint(safeText(message.endpoint ?? this.endpoint, 'Device address'));
          if (await this.token(endpoint, true) !== undefined) {this.disconnect(); this.endpoint = endpoint; await this.profile(); await this.say('Administration token updated. Connect to verify it.');} break;
        }
        case 'forgetToken': {
          const endpoint = deviceEndpoint(safeText(message.endpoint ?? this.endpoint, 'Device address'));
          this.disconnect(); await this.context.secrets.delete(deviceSecretKey(endpoint)); await this.say('Saved administration token removed.'); break;
        }
        case 'chooseCA': {
          const files = await vscode.window.showOpenDialog({title: 'Choose trusted device CA certificate', canSelectMany: false, canSelectFiles: true, canSelectFolders: false, filters: {'PEM certificates': ['pem', 'crt', 'cer']}});
          if (files?.[0]) {const attributes = await fs.stat(files[0].fsPath); if (!attributes.isFile() || attributes.size > 256 * 1024) {throw new Error('Choose a certificate file no larger than 256 KiB.');} this.disconnect(); this.caPath = files[0].fsPath; await this.profile(); await this.say('Device CA selected. Reconnect to use it.');} break;
        }
        case 'clearCA': this.disconnect(); this.caPath = ''; await this.profile(); await this.say('Using the system trusted certificate authorities.'); break;
        case 'discover': this.discovered = await discoverDevices(); await this.say(`Found ${this.discovered.length} HTTP/HTTPS services. Select an ESP-OS device and connect explicitly.`); break;
        case 'refreshHealth': await this.healthOnce(); break;
        case 'startPolling': this.requireClient(); if (!this.polling) {this.polling = true; this.pollNext();} break;
        case 'loadSettings': {
          const key = safeText(message.key, 'Settings key', 31); const settings = await this.requireClient().settings(key);
          this.setting = {key, text: JSON.stringify(settings, null, 2)}; await this.say(`Loaded public settings: ${key}.`); break;
        }
        case 'saveSettings': {
          const key = safeText(message.key, 'Settings key', 31);
          if (typeof message.text !== 'string' || Buffer.byteLength(message.text) > 2048) {throw new Error('Settings JSON cannot exceed 2048 UTF-8 bytes.');}
          let settings: unknown; try {settings = JSON.parse(message.text);} catch {throw new Error('Enter valid JSON settings.');}
          await this.requireClient().saveSettings(key, settings); this.setting = {key, text: JSON.stringify(settings, null, 2)}; await this.say(`Saved public settings: ${key}.`); break;
        }
        case 'wifiCredentials': await this.credentials('wifi'); break;
        case 'mqttCredentials': await this.credentials('mqtt_auth'); break;
        case 'requestUpdate': await this.requireClient().update(safeText(message.url, 'Firmware URL')); await this.healthOnce(); await this.say('Firmware update requested. Start live polling to watch progress.'); break;
        case 'reboot': await this.requireClient().reboot(); this.disconnect(); await this.say('Reboot requested. Reconnect after the device starts.'); break;
        case 'scheduler': this.schedule = await this.requireClient().scheduler(); break;
        case 'cron': await this.requireClient().cron(message.id, message.action); this.schedule = await this.requireClient().scheduler(); await this.say('Scheduled job action completed.'); break;
        case 'listFiles': await this.directoryOnce(safeText(message.path ?? '', 'Directory', 191)); break;
        case 'downloadFile': {
          const file = deviceFilePath(message.path); const saved = await this.saveDownload(await this.requireClient().download(file), file); if (saved) {await this.say(`Downloaded ${file}.`);} break;
        }
        case 'uploadFile': {
          const client = this.requireClient();
          const selected = await vscode.window.showOpenDialog({title: 'Choose file to upload (maximum 64 KiB)', canSelectMany: false, canSelectFiles: true, canSelectFolders: false});
          if (!selected?.[0]) {break;}
          const attributes = await fs.stat(selected[0].fsPath); if (!attributes.isFile() || attributes.size > deviceTransferLimit) {throw new Error('Choose a file no larger than 64 KiB.');}
          const filename = safeText(message.path ?? '', 'Remote file path', 191) || [this.directory, path.basename(selected[0].fsPath)].filter(Boolean).join('/');
          const body = await fs.readFile(selected[0].fsPath); await client.upload(deviceFilePath(filename), body);
          await this.directoryOnce(this.directory); await this.say(`Uploaded ${filename}.`); break;
        }
        case 'deleteFile': {
          const file = deviceFilePath(message.path); await this.requireClient().removeFile(file); await this.directoryOnce(this.directory); await this.say(`Deleted ${file}.`); break;
        }
        case 'previewAssets': if (!this.hooks.previewAssets) {throw new Error('Host asset preview is unavailable.');} await this.hooks.previewAssets(); break;
        case 'downloadCrash': {
          const saved = await this.saveDownload(await this.requireClient().crash(), 'device-coredump.bin');
          if (saved) {this.crashFile = saved; await this.say('Crash report saved. Decode it with the ELF from the firmware that produced it.');} break;
        }
        case 'decodeCrash': {
          if (!this.hooks.decodeCrash) {throw new Error('Crash decoding is unavailable.');}
          if (!this.crashFile) {throw new Error('Download a crash report first, or use the Analyze Crash command for a local file.');}
          await this.hooks.decodeCrash(this.crashFile); break;
        }
        default: throw new Error('Unknown Device Workbench action.');
      }
    } finally {this.busy = false; await this.refresh();}
  }
}
