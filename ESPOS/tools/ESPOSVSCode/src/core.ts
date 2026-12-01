import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {parse as parseJsonc, ParseError, printParseErrorCode} from 'jsonc-parser';
import {parseDocument} from 'yaml';

export type NativeAction = 'configure' | 'build' | 'flash' | 'monitor' | 'menuconfig' | 'qemu' | 'qemu-debug' | 'validate';
export const nativeActions: readonly NativeAction[] = ['configure', 'build', 'flash', 'monitor', 'menuconfig', 'qemu', 'qemu-debug', 'validate'];
export interface EspProject {
  root: string; config: string; name: string; profile: string; target: string;
  generated: boolean; libraries: string[]; lvgl: boolean; wifi: boolean; trace?: boolean; traceStream?: boolean;
}
export interface ToolSettings {
  sourceRoot: string; projectCreatorPath: string; uiDesignerPath: string; traceViewerPath: string; qemuPath: string;
  idfPath: string; pythonPath: string; toolsPath: string; serialPort: string;
  monitorBaudRate: number; flashBaudRate: number; buildDirectory: string; qemuTracePort: number; qemuGdbPort: number;
}
export const defaultSettings: ToolSettings = {
  sourceRoot: '', projectCreatorPath: '', uiDesignerPath: '', traceViewerPath: '', qemuPath: '', idfPath: '', pythonPath: '', toolsPath: '', serialPort: '',
  monitorBaudRate: 115200, flashBaudRate: 460800, buildDirectory: '', qemuTracePort: 45678, qemuGdbPort: 3333,
};
export interface ProcessPlan {executable: string; args: string[]; cwd: string;}

export function object(value: unknown): Record<string, unknown> {
  return value !== null && typeof value === 'object' && !Array.isArray(value) ? value as Record<string, unknown> : {};
}
export function jsonObject(text: string, filename: string): Record<string, unknown> {
  const errors: ParseError[] = [];
  const result: unknown = parseJsonc(text, errors, {allowTrailingComma: true});
  if (errors.length) {throw new Error(`${filename}: ${printParseErrorCode(errors[0].error)} at offset ${errors[0].offset}.`);}
  if (!result || typeof result !== 'object' || Array.isArray(result)) {throw new Error(`${filename} must contain a JSON object.`);}
  return result as Record<string, unknown>;
}
export async function isFile(filename: string): Promise<boolean> {
  try {return (await fs.stat(filename)).isFile();} catch {return false;}
}
export async function readJson(filename: string): Promise<Record<string, unknown>> {
  return jsonObject(await fs.readFile(filename, 'utf8'), filename);
}
export async function optionalJson(filename: string): Promise<Record<string, unknown>> {
  return await isFile(filename) ? readJson(filename) : {};
}
export function expandPath(value: string, root: string, env: NodeJS.ProcessEnv = process.env): string {
  if (!value) {return '';}
  const expanded = value.replace(/\$\{workspaceFolder\}/g, root)
    .replace(/\$\{env:([^}]+)\}/g, (_, key: string) => {
      if (env[key] === undefined) {throw new Error(`Environment variable ${key} is not set.`);}
      return env[key];
    })
    .replace(/^~(?=[\\/]|$)/, env.USERPROFILE ?? env.HOME ?? '~');
  if (/\$\{[^}]+\}/.test(expanded)) {throw new Error('Unsupported variable in an ESP-OS path setting. Use ${workspaceFolder} or ${env:NAME}.');}
  return path.resolve(root, expanded);
}
export function projectKey(root: string): string {
  const resolved = path.resolve(root);
  return process.platform === 'win32' ? resolved.toLowerCase() : resolved;
}
export function validProjectName(name: string): boolean {
  return /^[a-z0-9][a-z0-9_-]{0,62}$/.test(name) &&
    !/^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])$/.test(name);
}
export function sdkSelection(value: unknown): string {
  if (typeof value === 'string') {return value;}
  const setup = object(value);
  const candidate = setup.espIdfPath ?? setup.idfPath;
  return typeof candidate === 'string' ? candidate : '';
}
export function projectSdkPath(settings: Record<string, unknown>, root: string, platform: NodeJS.Platform = process.platform): string {
  const generated = object(settings['cmake.environment']);
  const selected = sdkSelection(settings['idf.currentSetup']) ||
    sdkSelection(settings[platform === 'win32' ? 'idf.espIdfPathWin' : 'idf.espIdfPath']) ||
    sdkSelection(settings['idf.espIdfPath']) || sdkSelection(generated.IDF_PATH);
  return selected ? expandPath(selected, root) : '';
}
export async function readProject(configOrDirectory: string): Promise<EspProject> {
  const config = path.basename(configOrDirectory).toLowerCase() === 'espos.yaml'
    ? path.resolve(configOrDirectory) : path.resolve(configOrDirectory, 'espos.yaml');
  const root = path.dirname(config);
  if (!await isFile(path.join(root, 'CMakeLists.txt'))) {throw new Error(`No ESP-IDF CMakeLists.txt beside ${config}.`);}
  const document = parseDocument(await fs.readFile(config, 'utf8'), {prettyErrors: false, uniqueKeys: true});
  if (document.errors.length) {throw new Error(`${config}: invalid YAML (${document.errors[0].code}). Open the YAML file to fix it.`);}
  const data = object(document.toJS({maxAliasCount: 50}));
  const project = object(data.espos);
  if (!Object.keys(project).length) {throw new Error(`${config} must contain an espos section.`);}
  const presets = await optionalJson(path.join(root, 'CMakePresets.json'));
  const configurations = Array.isArray(presets.configurePresets) ? presets.configurePresets : [];
  const preset = object(configurations.find(value => object(value).name === 'espos'));
  const cache = object(preset.cacheVariables);
  const metadata = await optionalJson(path.join(root, 'project.json'));
  const targetValue = object(cache.IDF_TARGET).value ?? cache.IDF_TARGET ?? metadata.target ?? '';
  const profile = typeof project.profile === 'string' ? project.profile : 'full';
  const wifi = object(data.wifi).enabled;
  return {root, config, name: typeof project.name === 'string' ? project.name : path.basename(root),
    profile,
    target: typeof targetValue === 'string' ? targetValue : '', generated: await isFile(path.join(root, 'project.json')),
    libraries: Object.entries(object(data.libraries)).filter(([, value]) => value === true).map(([name]) => name).sort(),
    lvgl: object(data.lvgl).enabled === true, wifi: wifi === undefined ? profile === 'full' : wifi === true,
    trace: object(data.trace).enabled === true, traceStream: object(data.trace).stream === true};
}
export async function firmwareSource(candidate: string): Promise<string | undefined> {
  for (const directory of [candidate, path.join(candidate, 'ESPOS')]) {
    if (await isFile(path.join(directory, 'tools', 'ESPOSProjectCreator', 'CMakeLists.txt')) &&
        await isFile(path.join(directory, 'tools', 'python', 'espos_config.py'))) {return path.resolve(directory);}
  }
  return undefined;
}
export async function findSourceRoot(candidates: string[]): Promise<string | undefined> {
  const visited = new Set<string>();
  for (const candidate of candidates.filter(Boolean)) {
    let current = path.resolve(candidate);
    for (let depth = 0; depth < 5 && !visited.has(current); depth++) {
      visited.add(current);
      const source = await firmwareSource(current);
      if (source) {return source;}
      const parent = path.dirname(current);
      if (parent === current) {break;}
      current = parent;
    }
  }
  return undefined;
}
export async function creatorExecutable(source: string | undefined, override: string, root: string,
  platform: NodeJS.Platform = process.platform): Promise<string | undefined> {
  if (override) {
    const explicit = expandPath(override, root);
    if (!await isFile(explicit)) {throw new Error(`Project Creator executable not found: ${explicit}`);}
    return explicit;
  }
  if (!source) {return undefined;}
  const name = platform === 'win32' ? 'ESPOSProjectCreator.exe' : 'ESPOSProjectCreator';
  for (const build of ['project-creator-vscode', 'project-creator']) {
    for (const suffix of [path.join('bin', name), path.join('bin', 'Release', name), name]) {
      const candidate = path.join(source, 'build', build, suffix);
      if (await isFile(candidate)) {return candidate;}
    }
  }
  return undefined;
}
export async function choosePython(settings: ToolSettings, project: EspProject | undefined, base: string,
  platform: NodeJS.Platform = process.platform, env: NodeJS.ProcessEnv = process.env): Promise<string> {
  if (settings.pythonPath) {return expandPath(settings.pythonPath, base, env);}
  const config = project ? await optionalJson(path.join(project.root, '.vscode', 'settings.json')) : {};
  for (const key of platform === 'win32' ? ['idf.pythonBinPathWin', 'idf.pythonBinPath'] : ['idf.pythonBinPath']) {
    if (typeof config[key] === 'string' && config[key]) {return expandPath(config[key] as string, project?.root ?? base, env);}
  }
  const generated = object(config['cmake.environment']);
  for (const candidate of [generated.IDF_PYTHON_ENV_PATH, env.IDF_PYTHON_ENV_PATH]) {
    if (typeof candidate !== 'string' || !candidate) {continue;}
    const directory = expandPath(candidate, project?.root ?? base, env);
    for (const suffix of platform === 'win32' ? [path.join('Scripts', 'python.exe'), 'python.exe'] : [path.join('bin', 'python'), path.join('bin', 'python3')]) {
      const executable = path.join(directory, suffix);
      if (await isFile(executable)) {return executable;}
    }
  }
  return platform === 'win32' ? 'python' : 'python3';
}
export function runnerArguments(action: NativeAction, project: EspProject, settings: ToolSettings,
  runner: string, source?: string, creator?: string, base = project.root): string[] {
  if (!nativeActions.includes(action)) {throw new Error('Unsupported ESP-OS task action.');}
  if ((action === 'flash' || action === 'monitor') && !settings.serialPort.trim()) {throw new Error('Select a serial port before flashing or monitoring.');}
  if (!Number.isInteger(settings.qemuTracePort) || settings.qemuTracePort < 1 || settings.qemuTracePort > 65535) {throw new Error('QEMU trace port must be between 1 and 65535.');}
  if (action === 'qemu-debug') {
    if (!Number.isInteger(settings.qemuGdbPort) || settings.qemuGdbPort < 1 || settings.qemuGdbPort > 65535) {throw new Error('QEMU GDB port must be between 1 and 65535.');}
    if (settings.qemuGdbPort === settings.qemuTracePort) {throw new Error('QEMU GDB and trace ports must be different.');}
  }
  const baud = action === 'flash' ? settings.flashBaudRate : settings.monitorBaudRate;
  if (!Number.isInteger(baud) || baud < 300 || baud > 4000000) {throw new Error('Baud rate must be an integer between 300 and 4000000.');}
  const args = ['-B', runner, '--project', project.root, '--action', action,
    '--baud', String(baud), '--trace-port', String(settings.qemuTracePort)];
  if (action === 'qemu-debug') {args.push('--gdb-port', String(settings.qemuGdbPort));}
  if (settings.buildDirectory) {args.push('--build-dir', settings.buildDirectory);}
  for (const [option, value] of [['--idf-path', settings.idfPath], ['--python', settings.pythonPath], ['--tools-path', settings.toolsPath]] as const) {
    if (value) {args.push(option, expandPath(value, base));}
  }
  if (settings.serialPort) {args.push('--port', settings.serialPort);}
  if (source) {args.push('--source-root', source);}
  if (creator) {args.push('--creator', creator);}
  return args;
}
export type CreatorPage = 'project' | 'libraries' | 'lvgl' | 'designer' | 'trace' | 'monitor';
export function creatorArguments(source: string, project?: EspProject, page: CreatorPage = 'project', regenerate = false): string[] {
  const args = ['--source', source];
  if (project) {
    if (!project.generated) {throw new Error('The desktop Project Creator requires generated-project metadata. Use ESP-OS: Configure Project to edit a source project.');}
    args.push('--load-project', project.root, '--no-settings');
  }
  const pages: Record<CreatorPage, string[]> = {project: [], libraries: ['--show-libraries'], lvgl: ['--show-lvgl'],
    designer: ['--open-ui-designer'], trace: ['--show-trace'], monitor: ['--show-monitor']};
  args.push(...pages[page]);
  if (regenerate) {
    if (!project) {throw new Error('Select an existing generated project before regenerating.');}
    args.push('--regenerate');
  }
  return args;
}
