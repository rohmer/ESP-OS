import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {isFile} from './core';

export interface TraceOptions {
  extensionRoot?: string;
  sourceRoot?: string;
  executable?: string;
  platform?: NodeJS.Platform;
  arch?: string;
}
export interface TracePlanOptions extends TraceOptions {connectQemu?: boolean;}
export interface TraceSettings {serialPort: string; monitorBaudRate: number; qemuTracePort: number;}
export interface TracePlan {executable: string; args: string[]; cwd: string;}

/** Missing optional default runtimes may use a caller's legacy tools fallback.
 * Explicit executable mistakes are ordinary errors and must not silently fall
 * back to a different program.
 */
export class TraceRuntimeUnavailable extends Error {
  constructor(message: string) {super(message); this.name = 'TraceRuntimeUnavailable';}
}

function runtimeTag(platform: NodeJS.Platform, arch: string): string {
  if (platform === 'win32') {return 'windows-x64';}
  if (platform === 'darwin') {return arch === 'arm64' ? 'macos-arm64' : 'macos-x64';}
  if (platform === 'linux') {return arch === 'arm64' ? 'linux-arm64' : 'linux-x64';}
  throw new TraceRuntimeUnavailable(`No bundled ESP-OS Trace runtime is available for ${platform}. Set espos.traceViewerPath to a native executable.`);
}

/** Resolve Trace without requiring project metadata or an ESP-IDF SDK. */
export async function traceExecutable(options: TraceOptions = {}): Promise<string> {
  if (options.executable) {
    if (!path.isAbsolute(options.executable) || /[\0\r\n]/.test(options.executable)) {
      throw new Error('The configured espos.traceViewerPath must be an absolute executable path.');
    }
    const explicit = path.normalize(options.executable);
    if (!await isFile(explicit)) {throw new Error(`The configured ESP-OS Trace executable does not exist: ${explicit}`);}
    return explicit;
  }
  const platform = options.platform ?? process.platform;
  const name = platform === 'win32' ? 'ESPOSTrace.exe' : 'ESPOSTrace';
  const tag = runtimeTag(platform, options.arch ?? process.arch);
  const candidates: string[] = [];
  if (options.extensionRoot) {candidates.push(path.resolve(options.extensionRoot, 'runtime', 'trace', tag, name));}
  if (options.sourceRoot) {candidates.push(path.resolve(options.sourceRoot, 'build', 'espos-trace', 'bin', name));}
  for (const candidate of candidates) {if (await isFile(candidate)) {return candidate;}}
  throw new TraceRuntimeUnavailable('ESP-OS Trace is unavailable. Reinstall the ESP-OS extension with its bundled Trace tools, ' +
    'build tools/ESPOSTrace from the ESP-OS source, or set espos.traceViewerPath to the executable.');
}

/** Prepare serial/QEMU controls without starting a connection. connectQemu
 * explicitly adds the native viewer's live-connect flag; serial flags only
 * prefill its controls. Paths and port text remain separate literal arguments.
 */
export async function tracePlan(projectRoot: string, settings: TraceSettings, options: TracePlanOptions = {}): Promise<TracePlan> {
  if (typeof projectRoot !== 'string' || !path.isAbsolute(projectRoot)) {throw new Error('Select an absolute project directory before opening ESP-OS Trace.');}
  let directory = false;
  try {directory = (await fs.stat(projectRoot)).isDirectory();} catch { /* Report a project-specific error below. */ }
  if (!directory) {throw new Error('The selected ESP-OS Trace project directory does not exist.');}
  if (!Number.isInteger(settings.qemuTracePort) || settings.qemuTracePort < 1 || settings.qemuTracePort > 65535) {
    throw new Error('QEMU trace port must be an integer between 1 and 65535.');
  }
  if (!Number.isInteger(settings.monitorBaudRate) || settings.monitorBaudRate < 300 || settings.monitorBaudRate > 4000000) {
    throw new Error('Trace serial baud rate must be an integer between 300 and 4000000.');
  }
  if (typeof settings.serialPort !== 'string' || /[\x00-\x1f\x7f-\x9f]/.test(settings.serialPort)) {
    throw new Error('Trace serial port must be text without control characters.');
  }
  if (options.connectQemu !== undefined && typeof options.connectQemu !== 'boolean') {throw new Error('QEMU connection selection must be a boolean.');}
  const executable = await traceExecutable(options);
  const args = ['--qemu-default-port', String(settings.qemuTracePort)];
  const serial = settings.serialPort.trim();
  if (serial) {args.push('--serial-port', serial, '--baud', String(settings.monitorBaudRate));}
  if (options.connectQemu) {args.push('--qemu-port', String(settings.qemuTracePort));}
  return {executable, args, cwd: path.dirname(executable)};
}
