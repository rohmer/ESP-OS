import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {EspProject, isFile, readJson} from './core';

export interface SourceDesignerPlan {
  executable: string;
  args: string[];
  cwd: string;
  env: Record<string, string>;
}
export interface DesignerOptions {
  extensionRoot?: string;
  sourceRoot?: string;
  executable?: string;
  platform?: NodeJS.Platform;
  arch?: string;
}
export class DesignerRuntimeUnavailable extends Error {}

function inside(candidate: string, root: string): boolean {
  const relative = path.relative(root, candidate);
  return relative === '' || (relative !== '..' && !relative.startsWith('..' + path.sep) && !path.isAbsolute(relative));
}

/** Verify a future directory without creating it or following an unchecked
 * redirect. The exporter's directory checks also reject internal redirects.
 */
async function containedDirectory(candidate: string, root: string, label: string): Promise<void> {
  if (!inside(candidate, root)) {throw new Error(`${label} must remain inside the project.`);}
  let ancestor = candidate;
  for (;;) {
    try {
      await fs.lstat(ancestor);
      const actual = await fs.realpath(ancestor);
      if (!inside(actual, root)) {throw new Error(`${label} redirects outside the project.`);}
      if (path.relative(actual, ancestor) !== '') {throw new Error(`${label} redirects to a different directory; select a direct project path.`);}
      if (!(await fs.stat(actual)).isDirectory()) {throw new Error(`${label} has an existing parent that is not a directory.`);}
      return;
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code !== 'ENOENT') {throw error;}
      // A broken link is an existing redirect, not permission to create a
      // replacement directory. lstat distinguishes it when walking upward.
      try {
        if ((await fs.lstat(ancestor)).isSymbolicLink()) {throw new Error(`${label} contains an unresolved redirect.`);}
      } catch (linkError) {
        if ((linkError as NodeJS.ErrnoException).code !== 'ENOENT') {throw linkError;}
      }
      const parent = path.dirname(ancestor);
      if (parent === ancestor || !inside(parent, root)) {throw new Error(`${label} could not be verified inside the project.`);}
      ancestor = parent;
    }
  }
}

async function containedFile(filename: string, root: string): Promise<void> {
  if (!inside(await fs.realpath(filename), root)) {throw new Error('The UI design path redirects outside the project.');}
}

function runtimeDirectory(platform: NodeJS.Platform, arch: string): string {
  if (platform === 'win32') {return 'windows-x64';}
  if (platform === 'darwin') {return arch === 'arm64' ? 'macos-arm64' : 'macos-x64';}
  if (platform === 'linux') {return arch === 'arm64' ? 'linux-arm64' : 'linux-x64';}
  throw new Error(`The bundled UI Designer supports Windows, macOS and Linux; no runtime is available for ${platform}.`);
}

/** Prepare the bundled UI Designer for an existing source or generated project
 * without requiring SDK configuration or regeneration. This function is read
 * only: the caller may launch the returned executable with these literal argv
 * entries and merge env with its process environment.
 */
export async function designerPlan(project: EspProject, options: DesignerOptions = {}): Promise<SourceDesignerPlan> {
  const root = await fs.realpath(project.root);
  if (!(await fs.stat(root)).isDirectory()) {throw new Error('Select an ESP-OS project directory before opening UI Designer.');}
  const platform = options.platform ?? process.platform;
  const tag = runtimeDirectory(platform, options.arch ?? process.arch);
  const name = platform === 'win32' ? 'UICreator.exe' : 'UICreator';
  const candidates: string[] = [];
  let executable = options.executable ? path.resolve(options.executable) : '';
  if (executable && !await isFile(executable)) {throw new Error(`The configured UI Designer Path does not exist: ${executable}`);}
  if (!executable) {
    if (options.extensionRoot) {candidates.push(path.resolve(options.extensionRoot, 'runtime', 'ui-creator', tag, name));}
    if (options.sourceRoot) {candidates.push(path.resolve(options.sourceRoot, 'tools', 'LVGL_UI_Creator', 'ESPOSBundle', 'runtime', tag, name));}
    for (const candidate of candidates) {if (await isFile(candidate)) {executable = candidate; break;}}
  }
  if (!executable) {
    throw new DesignerRuntimeUnavailable(`The bundled UI Creator runtime is missing for ${tag}. Reinstall ESP-OS Tools or set ESP-OS: UI Designer Path. ` +
      'For a development checkout, build tools/LVGL_UI_Creator/ESPOSBundle (Build.ps1 on Windows). ' + candidates.join(', '));
  }
  const runtime = path.dirname(executable);
  const session = path.join(root, '.creator', 'ui', 'session');
  await containedDirectory(session, root, 'The UI Designer session path');
  const component = path.join(root, 'components', 'GeneratedUI');
  await containedDirectory(component, root, 'The GeneratedUI component path');
  const marker = path.join(component, 'espos-ui.json');
  const design = path.join(component, 'project.json');
  const header = path.join(component, 'ui.h');
  const cmake = path.join(component, 'CMakeLists.txt');
  const c = path.join(component, 'ui.c');
  const cpp = path.join(component, 'ui.cpp');
  const sourceFile = await isFile(c) ? c : cpp;
  let format = 'c';
  let reopen = false;
  if (await isFile(marker) && await isFile(design) && await isFile(header) && await isFile(cmake) && await isFile(sourceFile)) {
    for (const file of [marker, design, header, cmake, sourceFile]) {await containedFile(file, root);}
    let metadata: Record<string, unknown> | undefined;
    try {metadata = await readJson(marker);} catch { /* An invalid ownership marker is never imported as an owned design. */ }
    if (metadata?.generator === 'LVGL UI Creator ESPOS Export' && metadata.format === 1 && Array.isArray(metadata.files)) {
      if (metadata.integration !== undefined && metadata.integration !== 'c' && metadata.integration !== 'protobuf') {
        throw new Error('The owned UI design has an unsupported integration format; select c or protobuf in its ownership marker.');
      }
      format = metadata.integration as string | undefined ?? 'c';
      reopen = true;
    }
  }
  const args = ['--espos-project', root, '--espos-format', format];
  if (reopen) {args.push(design);}
  return {executable, args, cwd: runtime, env: {UICREATOR_SESSION_DIR: session}};
}

/** Compatibility entry point for repository-based development launchers. */
export async function sourceDesignerPlan(source: string, project: EspProject,
  platform: NodeJS.Platform = process.platform, arch: string = process.arch): Promise<SourceDesignerPlan> {
  return designerPlan(project, {sourceRoot: source, platform, arch});
}
