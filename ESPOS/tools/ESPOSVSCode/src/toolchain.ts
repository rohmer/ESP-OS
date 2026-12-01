import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {isFile, object, optionalJson} from './core';

export interface InstalledToolchain {idfPath: string; pythonPath: string; toolsPath: string;}

/** Infer stock IDF_TOOLS_PATH from a known ESP-IDF Python environment layout.
 * This function inspects the path only: it does not execute Python, expand shell
 * commands, read activation scripts or search arbitrary virtual environments.
 */
export function inferToolsRoot(pythonExecutable: string, platform: NodeJS.Platform = process.platform): string {
  if (!pythonExecutable || /[\0\r\n]/.test(pythonExecutable)) {return '';}
  const api = platform === 'win32' ? path.win32 : path.posix;
  const normalized = api.normalize(pythonExecutable);
  const pythonName = api.basename(normalized);
  if (!/^python(?:3(?:\.\d+)?)?(?:\.exe)?$/i.test(pythonName)) {return '';}
  const executableDirectory = api.dirname(normalized);
  const bin = api.basename(executableDirectory).toLowerCase();
  if (bin !== 'scripts' && bin !== 'bin') {return '';}
  const environment = api.dirname(executableDirectory);
  const environmentParent = api.dirname(environment);
  // Stock IDF installation: <IDF_TOOLS_PATH>/python_env/idf*_env/bin/python.
  if (api.basename(environmentParent).toLowerCase() === 'python_env' && /^idf.+_env$/i.test(api.basename(environment))) {
    return api.dirname(environmentParent);
  }
  // EIM installation: <IDF_TOOLS_PATH>/tools/python/<version>/venv/.../python.
  if (api.basename(environment).toLowerCase() === 'venv') {
    const pythonDirectory = api.dirname(environmentParent);
    const toolsDirectory = api.dirname(pythonDirectory);
    if (api.basename(pythonDirectory).toLowerCase() === 'python' && api.basename(toolsDirectory).toLowerCase() === 'tools') {
      return api.dirname(toolsDirectory);
    }
  }
  return '';
}

function manifestPath(value: unknown): string | undefined {
  return typeof value === 'string' && value && !/[\0\r\n]/.test(value) && path.isAbsolute(value)
    ? path.normalize(value) : undefined;
}
async function directory(filename: string): Promise<boolean> {
  try {return (await fs.stat(filename)).isDirectory();} catch {return false;}
}
async function canonical(filename: string): Promise<string | undefined> {
  try {
    const resolved = await fs.realpath(filename);
    return process.platform === 'win32' ? resolved.toLowerCase() : resolved;
  } catch {return undefined;}
}
function candidateRoots(toolsRoots: string[], env: NodeJS.ProcessEnv): string[] {
  const candidates = [...toolsRoots];
  if (env.IDF_TOOLS_PATH) {candidates.push(env.IDF_TOOLS_PATH);}
  if (process.platform === 'win32') {
    const drive = env.SystemDrive || env.SYSTEMDRIVE || 'C:';
    candidates.push(path.join(drive.endsWith(':') ? drive + path.sep : drive, 'Espressif'));
  }
  const user = env.USERPROFILE || env.HOME;
  if (user) {candidates.push(path.join(user, '.espressif'));}
  const roots: string[] = []; const seen = new Set<string>();
  const add = (candidate: unknown): void => {
    const resolved = manifestPath(candidate);
    if (!resolved) {return;}
    const key = process.platform === 'win32' ? resolved.toLowerCase() : resolved;
    if (!seen.has(key)) {seen.add(key); roots.push(resolved);}
  };
  // Only explicit roots and their direct flat-package parent are considered.
  // There is no recursive filesystem search or arbitrary first-Python fallback.
  for (const candidate of candidates) {
    add(candidate);
    const resolved = manifestPath(candidate);
    if (resolved && path.basename(resolved).toLowerCase() === 'tools') {add(path.dirname(resolved));}
  }
  return roots;
}

/** Find the finished EIM installation for one exact, existing SDK checkout.
 *
 * Each candidate root contributes only eim_idf.json and tools/eim_idf.json.
 * Stale and malformed registries are optional and therefore skipped. Only SDK,
 * Python and tools paths are returned; activationScript and installer blobs are
 * never evaluated or opened. Explicit caller selections should take precedence
 * over this resolver's result.
 */
export async function matchingInstalledToolchain(sdk: string, toolsRoots: string[],
  env: NodeJS.ProcessEnv = process.env): Promise<InstalledToolchain | undefined> {
  const selected = manifestPath(sdk);
  if (!selected || !await directory(selected)) {return undefined;}
  const selectedKey = await canonical(selected);
  if (!selectedKey) {return undefined;}
  const visited = new Set<string>();
  for (const root of candidateRoots(toolsRoots, env)) {
    for (const registry of [path.join(root, 'eim_idf.json'), path.join(root, 'tools', 'eim_idf.json')]) {
      const key = process.platform === 'win32' ? registry.toLowerCase() : registry;
      if (visited.has(key)) {continue;}
      visited.add(key);
      let contents: Record<string, unknown>;
      try {contents = await optionalJson(registry);} catch {continue;}
      if (!Array.isArray(contents.idfInstalled)) {continue;}
      for (const value of contents.idfInstalled) {
        const entry = object(value);
        if (entry.status !== undefined && entry.status !== 'finished') {continue;}
        const idfPath = manifestPath(entry.path);
        const pythonPath = manifestPath(entry.python);
        if (!idfPath || !pythonPath || await canonical(idfPath) !== selectedKey || !await isFile(pythonPath)) {continue;}
        let toolsPath = inferToolsRoot(pythonPath);
        if (!toolsPath) {
          toolsPath = manifestPath(entry.idfToolsPath) ?? '';
          if (!toolsPath || !await directory(toolsPath)) {continue;}
          // EIM often stores its flat package directory, while stock idf_tools
          // expects its parent (which contains tools/, dist/, python_env/, ...).
          if (toolsPath && path.basename(toolsPath).toLowerCase() === 'tools' && !await directory(path.join(toolsPath, 'tools'))) {
            toolsPath = path.dirname(toolsPath);
          }
        }
        if (toolsPath && await directory(toolsPath)) {return {idfPath, pythonPath, toolsPath};}
      }
    }
  }
  return undefined;
}
