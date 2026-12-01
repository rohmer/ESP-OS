import * as path from 'node:path';
import {applyEdits, modify, parse, ParseError, printParseErrorCode} from 'jsonc-parser';

export interface QemuLaunchProfile {
  name: string;
  type: 'espos-qemu';
  request: 'launch';
  project?: string;
}

function projectPath(value: unknown): string {
  if (typeof value !== 'string' || !path.isAbsolute(value) || /[\x00-\x1f\x7f]/.test(value)) {
    throw new Error('The QEMU launch project must be an absolute path without control characters.');
  }
  return path.normalize(value);
}

/** A portable F5 entry resolves the SDK, emulator, ELF and ports at launch time.
 * Omitting project follows the selected ESP-OS project, rather than freezing a
 * workspace-specific SDK or generated build path into launch.json.
 */
export function qemuLaunchProfile(projectRoot?: string): QemuLaunchProfile {
  const project = projectRoot === undefined ? undefined : projectPath(projectRoot);
  const label = project === undefined ? '' : path.basename(project);
  return {name: 'ESP-OS: QEMU (GDB)' + (project === undefined ? '' : ` — ${label ? `${label} (${project})` : project}`),
    type: 'espos-qemu', request: 'launch', ...(project === undefined ? {} : {project})};
}

function mapping(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function checkedProfile(raw: QemuLaunchProfile): QemuLaunchProfile {
  if (!mapping(raw) || typeof raw.name !== 'string' || !raw.name.trim() || /[\x00-\x1f\x7f]/.test(raw.name) ||
      raw.type !== 'espos-qemu' || raw.request !== 'launch') {
    throw new Error('A QEMU launch profile must have a name, type espos-qemu and request launch.');
  }
  return {name: raw.name, type: 'espos-qemu', request: 'launch',
    ...(raw.project === undefined ? {} : {project: projectPath(raw.project)})};
}

function projectKey(value: unknown): string | undefined {
  if (value === undefined) {return undefined;}
  // User-authored relative paths and VS Code substitution expressions belong to
  // the user. Never treat those entries as our absolute-project saved profile.
  if (typeof value !== 'string' || !path.isAbsolute(value) || /[\x00-\x1f\x7f]/.test(value)) {return '\0user-project';}
  const normalized = path.normalize(value);
  return process.platform === 'win32' ? normalized.toLowerCase() : normalized;
}

/** Add/update exactly this named ESP-OS QEMU entry while preserving JSONC,
 * other projects, renamed entries, comments, compounds and unknown options.
 * This only returns edited text; the caller owns normal VS Code save/undo.
 */
export function mergeQemuLaunchProfile(text: string, rawProfile: QemuLaunchProfile): string {
  if (typeof text !== 'string') {throw new Error('launch.json content must be text.');}
  const profile = checkedProfile(rawProfile);
  const errors: ParseError[] = [];
  const document: unknown = parse(text, errors, {allowTrailingComma: true, allowEmptyContent: true});
  if (errors.length) {throw new Error(`Cannot update launch.json: ${printParseErrorCode(errors[0].error)} at offset ${errors[0].offset}.`);}
  if (document !== undefined && !mapping(document)) {throw new Error('launch.json must contain a JSON object.');}
  const settings = {formattingOptions: {insertSpaces: !/\n\t/.test(text), tabSize: 2,
    eol: text.includes('\r\n') ? '\r\n' : '\n'}};
  if (document === undefined) {
    return applyEdits(text, modify(text, [], {version: '0.2.0', configurations: [profile]}, settings));
  }
  if (document.version !== undefined && typeof document.version !== 'string') {throw new Error('launch.json version must be text.');}
  if (document.configurations !== undefined && (!Array.isArray(document.configurations) || document.configurations.some(item => !mapping(item)))) {
    throw new Error('launch.json configurations must be an array of objects.');
  }
  const configurations = (document.configurations ?? []) as Record<string, unknown>[];
  const matches = configurations.flatMap((entry, index) => entry.name === profile.name && entry.type === profile.type &&
    projectKey(entry.project) === projectKey(profile.project) ? [index] : []);
  if (matches.length > 1) {throw new Error('launch.json contains multiple matching ESP-OS QEMU profiles; give them unique names before updating.');}
  let updated = text;
  const edit = (jsonPath: (string | number)[], value: unknown): void => {
    updated = applyEdits(updated, modify(updated, jsonPath, value, settings));
  };
  if (document.version === undefined) {edit(['version'], '0.2.0');}
  if (matches.length === 0) {
    if (document.configurations === undefined) {edit(['configurations'], [profile]);}
    else {
      // Formatting an insertion with jsonc-parser also reformats the preceding
      // array item. Keep user configuration text intact and indent only the
      // newly owned entry, applying the parser's minimal structural edit.
      const unit = settings.formattingOptions.insertSpaces ? '  ' : '\t';
      const parentIndent = updated.match(/^[ \t]*(?="configurations"\s*:)/m)?.[0] || unit;
      const indent = parentIndent + unit;
      const encoded = JSON.stringify(profile);
      const formatted = JSON.stringify(profile, null, unit).replace(/\n/g, settings.formattingOptions.eol + indent);
      const edits = modify(updated, ['configurations', -1], profile, {});
      for (const insertion of edits) {
        if (insertion.length !== 0 || !insertion.content.endsWith(encoded)) {throw new Error('Cannot safely append the QEMU launch profile.');}
        insertion.content = insertion.content.slice(0, -encoded.length) + settings.formattingOptions.eol + indent + formatted +
          (updated[insertion.offset] === ']' ? settings.formattingOptions.eol + parentIndent : '');
      }
      updated = applyEdits(updated, edits);
    }
  } else {
    const index = matches[0];
    const previous = configurations[index];
    for (const key of ['name', 'type', 'request', 'project'] as const) {
      if (previous[key] !== profile[key]) {edit(['configurations', index, key], profile[key]);}
    }
  }
  return updated;
}
