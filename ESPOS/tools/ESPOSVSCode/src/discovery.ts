import * as path from 'node:path';

// Keep the search glob and the final path check in agreement. The glob prunes
// large generated trees; the path check also covers remembered selections.
const excludedDirectories = [
  '.git', '.t', '.cache', 'node_modules', 'managed_components', 'third_party', '3rdparty', 'vendor', 'upstream', 'examples',
  'build', 'build-*', 'build_*', 'cmake-build-*',
  '.creator', '.espos-create-*', '.vscode-test',
  'backup', 'backups', 'backup-*', 'backup_*', 'backups-*', 'backups_*',
  '.backup', '.backups', '.backup-*', '.backup_*', '.backups-*', '.backups_*',
  '*-backup', '*-backups', '*-backup-*', '*-backups-*',
  '*_backup', '*_backups', '*_backup_*', '*_backups_*',
  '*.backup', '*.backups', '*.backup-*', '*.backups-*', '*.bak',
  'test', 'tests', 'testing', 'test-*', 'test_*', 'tests-*', 'tests_*',
  '__tests__', 'fixture', 'fixtures', 'testdata',
];
const excludedComponent = new RegExp(`^(?:${excludedDirectories.map(pattern =>
  pattern.split('*').map(part => part.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('.*')).join('|')})$`, 'i');

// VS Code search globs are case-sensitive, including on Windows. Explicit
// character classes skip Backups/Tests too before the search result limit.
export const projectDiscoveryExclude = `**/{${excludedDirectories.map(pattern =>
  pattern.replace(/[a-z]/g, letter => `[${letter}${letter.toUpperCase()}]`)).join(',')}}/**`;

/** Ignore generated/backup/test directory components beneath this workspace.
 * A project explicitly opened as the workspace root remains usable even when
 * its parent directory elsewhere on disk is named "build" or "tests".
 */
export function isProjectDiscoveryCandidate(config: string, workspaceRoot: string): boolean {
  const relative = path.relative(path.resolve(workspaceRoot), path.resolve(config));
  if (!relative || path.isAbsolute(relative) || relative === '..' || relative.startsWith(`..${path.sep}`)) {return false;}
  const components = relative.split(path.sep);
  if (components.pop()?.toLowerCase() !== 'espos.yaml') {return false;}
  return !components.some(component => excludedComponent.test(component));
}
