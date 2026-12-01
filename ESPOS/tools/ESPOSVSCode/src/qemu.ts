import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {isFile} from './core';

export interface QemuOptions {
  extensionRoot?: string;
  sourceRoot?: string;
  executable?: string;
  platform?: NodeJS.Platform;
  arch?: string;
}
export interface QemuRuntime {executable: string; dataDirectory: string;}
export interface QemuDebugInfo {
  gdbPath: string;
  elfPath: string;
  gdbPort: number;
  buildDirectory: string;
}
export interface QemuDebugLaunchConfiguration {
  name: string;
  type: 'cppdbg';
  request: 'launch';
  program: string;
  cwd: string;
  MIMode: 'gdb';
  miDebuggerPath: string;
  miDebuggerServerAddress: string;
  stopAtEntry: boolean;
  stopAtConnect: boolean;
  launchCompleteCommand: 'None';
  externalConsole: boolean;
  hardwareBreakpoints: {require: boolean; limit: number};
  setupCommands: {text: string; description: string; ignoreFailures: boolean}[];
}

export class QemuRuntimeUnavailable extends Error {
  constructor(message: string) {super(message); this.name = 'QemuRuntimeUnavailable';}
}

function absolute(value: unknown, label: string): string {
  if (typeof value !== 'string' || !path.isAbsolute(value) || /[\x00-\x1f\x7f]/.test(value)) {
    throw new Error(`${label} must be an absolute path without control characters.`);
  }
  return path.normalize(value);
}

function sourceTag(platform: NodeJS.Platform, arch: string): string {
  if (platform === 'win32' && arch === 'x64') {return 'windows-x64';}
  if ((platform === 'darwin' || platform === 'linux') && (arch === 'x64' || arch === 'arm64')) {
    return `${platform === 'darwin' ? 'macos' : 'linux'}-${arch}`;
  }
  throw new QemuRuntimeUnavailable(`ESP-OS has no QEMU runtime for ${platform}-${arch}. Set espos.qemuPath to a compatible Espressif QEMU executable.`);
}

async function checkedRuntime(executable: string): Promise<QemuRuntime> {
  if (!await isFile(executable)) {throw new Error(`The configured QEMU executable does not exist: ${executable}`);}
  const dataDirectory = path.resolve(path.dirname(executable), '..', 'share', 'qemu');
  // Espressif's S3 machine uses this single combined ROM image. The separate
  // esp32-v3-rom*.bin pair belongs to the original ESP32, not the S3.
  if (!await isFile(path.join(dataDirectory, 'esp32s3_rev0_rom.bin'))) {
    throw new Error(`The QEMU runtime is incomplete: ${dataDirectory} must contain esp32s3_rev0_rom.bin. Reinstall the complete ESP-OS extension or select a complete Espressif QEMU package.`);
  }
  return {executable, dataDirectory};
}

/** Prefer the extension's installed emulator over a checkout or system PATH.
 * An explicit override must be complete; a mistake must never silently select
 * a different emulator. No SDK, download, or project mutation is required.
 */
export async function qemuRuntime(options: QemuOptions = {}): Promise<QemuRuntime> {
  if (options.executable) {return checkedRuntime(absolute(options.executable, 'espos.qemuPath'));}
  const platform = options.platform ?? process.platform;
  const tag = sourceTag(platform, options.arch ?? process.arch);
  const name = platform === 'win32' ? 'qemu-system-xtensa.exe' : 'qemu-system-xtensa';
  const candidates: string[] = [];
  if (platform === 'win32' && options.extensionRoot) {
    candidates.push(path.resolve(options.extensionRoot, 'runtime', 'qemu', tag, 'qemu', 'bin', name));
  }
  if (options.sourceRoot) {candidates.push(path.resolve(options.sourceRoot, 'tools', 'qemu', tag, 'qemu', 'bin', name));}
  for (const executable of candidates) {
    if (await isFile(executable)) {return checkedRuntime(executable);}
  }
  throw new QemuRuntimeUnavailable('Espressif QEMU is unavailable. Reinstall the Windows x64 ESP-OS extension with its bundled emulator, ' +
    'install the pinned runtime using tools/qemu/install.py in your ESP-OS checkout, or set espos.qemuPath to its executable.');
}

export async function qemuExecutable(options: QemuOptions = {}): Promise<string> {return (await qemuRuntime(options)).executable;}

function inside(candidate: string, root: string): boolean {
  const relative = path.relative(root, candidate);
  return relative === '' || (!relative.startsWith(`..${path.sep}`) && relative !== '..' && !path.isAbsolute(relative));
}

/** Use only the emulator overlay's ELF and the selected SDK's resolved GDB.
 * The guest stays halted after connection; Continue is an explicit user action.
 * No flash load, reset, or hardware debugger command is sent by this config.
 */
export async function qemuDebugConfiguration(projectRoot: string, rawInfo: unknown): Promise<QemuDebugLaunchConfiguration> {
  const project = absolute(projectRoot, 'QEMU project directory');
  if (!rawInfo || typeof rawInfo !== 'object' || Array.isArray(rawInfo)) {throw new Error('QEMU debug information is missing. Build the QEMU debug project first.');}
  const info = rawInfo as Record<string, unknown>;
  if (typeof info.gdbPort !== 'number' || !Number.isInteger(info.gdbPort) || info.gdbPort < 1 || info.gdbPort > 65535) {
    throw new Error('QEMU GDB port must be an integer between 1 and 65535.');
  }
  const gdb = absolute(info.gdbPath, 'Selected ESP-IDF GDB executable');
  const elf = absolute(info.elfPath, 'QEMU ELF');
  const build = absolute(info.buildDirectory, 'QEMU build directory');
  const overlay = path.join(project, '.creator', 'qemu', 'build-native');
  if (path.relative(overlay, build) !== '' || !inside(elf, build) || !/\.elf$/i.test(elf)) {
    throw new Error('QEMU debugging must use an ELF from this project\'s isolated .creator/qemu/build-native directory.');
  }
  if (!await isFile(gdb)) {throw new Error(`Selected ESP-IDF GDB executable does not exist: ${gdb}`);}
  if (!await isFile(elf)) {throw new Error(`QEMU ELF does not exist: ${elf}. Build the QEMU debug project first.`);}
  const realProject = await fs.realpath(project);
  const realBuild = await fs.realpath(build);
  const realElf = await fs.realpath(elf);
  if (!inside(realBuild, realProject) || !inside(realElf, realBuild)) {
    throw new Error('QEMU debug paths redirect outside the selected project or its isolated build.');
  }
  return {
    name: 'ESP-OS: Debug in QEMU', type: 'cppdbg', request: 'launch', program: elf, cwd: project,
    MIMode: 'gdb', miDebuggerPath: gdb, miDebuggerServerAddress: `127.0.0.1:${info.gdbPort}`,
    stopAtEntry: false, stopAtConnect: true, launchCompleteCommand: 'None', externalConsole: false,
    hardwareBreakpoints: {require: true, limit: 2},
    setupCommands: [{text: 'set remote hardware-watchpoint-limit 2', description: 'ESP32-S3 watchpoint limit', ignoreFailures: false}],
  };
}
