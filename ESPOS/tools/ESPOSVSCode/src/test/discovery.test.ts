import assert from 'node:assert/strict';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import {isProjectDiscoveryCandidate, projectDiscoveryExclude} from '../discovery';

// Pure path fixtures: these tests neither enumerate nor modify real projects.
const workspace = path.resolve(os.tmpdir(), 'espos-discovery-contract', 'workspace');
const config = (...components: string[]): string => path.join(workspace, ...components, 'espos.yaml');

test('discovery retains both actual source and application locations and nested projects', () => {
  for (const components of [[], ['ESPOS'], ['my_espos'], ['src', 'devices', 'panel'], ['applications', 'my_espos']]) {
    assert.equal(isProjectDiscoveryCandidate(config(...components), workspace), true, components.join('/') || 'workspace root');
  }
  // Names are not project identities: two independently located applications
  // with the same folder/YAML name must both remain discoverable.
  assert.equal(isProjectDiscoveryCandidate(config('first', 'my_espos'), workspace), true);
  assert.equal(isProjectDiscoveryCandidate(config('second', 'my_espos'), workspace), true);
});

test('discovery excludes Creator internal state, regeneration copies and staging directories', () => {
  const excluded = [
    ['my_espos', '.creator', 'regeneration-backups', 'regeneration-17960531224022249-0', 'files'],
    ['my_espos', '.creator', 'ui', 'backups', 'previous'],
    ['my_espos', '.creator', 'qemu'],
    ['.espos-create-1796053122-0'],
    ['exports', '.espos-create-regeneration-lock-my_espos'],
    ['.CREATOR', 'regeneration-backups', 'files'],
  ];
  for (const components of excluded) {
    assert.equal(isProjectDiscoveryCandidate(config(...components), workspace), false, components.join('/'));
  }
});

test('discovery excludes generated build trees at any depth', () => {
  for (const directory of ['build', 'build-debug', 'build_qa', 'cmake-build-release', 'BUILD', 'Build-Debug']) {
    assert.equal(isProjectDiscoveryCandidate(config(directory, 'my_espos'), workspace), false, directory);
    assert.equal(isProjectDiscoveryCandidate(config('nested', directory, 'creator_ui_smoke'), workspace), false, `nested/${directory}`);
  }
});

test('discovery excludes backup directory names and variants case insensitively', () => {
  for (const directory of ['backup', 'backups', 'BACKUPS', 'backup-20261130', 'backups_old',
    '.backup', '.backups', '.backup-previous', '.backups_old', 'regeneration-backups',
    'my_espos.backup', 'my_espos.backups', 'my_espos-backup', 'my_espos_backups']) {
    assert.equal(isProjectDiscoveryCandidate(config(directory, 'my_espos'), workspace), false, directory);
    assert.equal(isProjectDiscoveryCandidate(config('nested', directory), workspace), false, `nested/${directory}`);
  }
});

test('discovery excludes test and fixture directories without inspecting YAML names', () => {
  for (const directory of ['test', 'tests', 'testing', 'test-unit', 'test_qa', 'tests-smoke', 'tests_native',
    '__tests__', 'fixtures', 'testdata', '.vscode-test', 'TESTS', 'Test-QA']) {
    assert.equal(isProjectDiscoveryCandidate(config(directory, 'normal_application'), workspace), false, directory);
    assert.equal(isProjectDiscoveryCandidate(config('nested', directory, 'my_espos'), workspace), false, `nested/${directory}`);
  }
});

test('discovery excludes vendor and tooling state trees', () => {
  for (const directory of ['.git', '.t', '.cache', 'node_modules', 'managed_components', 'third_party',
    'vendor', 'upstream', '3rdParty', 'examples']) {
    assert.equal(isProjectDiscoveryCandidate(config('nested', directory, 'project'), workspace), false, directory);
  }
});

test('directory filtering matches path components rather than arbitrary substrings', () => {
  for (const directory of ['contest', 'latest', 'attest', 'testimony', 'my_test_project',
    'src-test-support', 'builder', 'rebuild-system', 'vendor_api', 'upstream_client']) {
    assert.equal(isProjectDiscoveryCandidate(config(directory, 'application'), workspace), true, directory);
  }
});

test('excluded ancestor names outside the workspace do not hide intentionally opened projects', () => {
  for (const ancestor of ['build', 'test', 'tests', 'backups', '.creator', 'vendor']) {
    const openedRoot = path.join(os.tmpdir(), ancestor, 'intentionally-opened-project');
    assert.equal(isProjectDiscoveryCandidate(path.join(openedRoot, 'espos.yaml'), openedRoot), true, `${ancestor}/workspace root`);
    assert.equal(isProjectDiscoveryCandidate(path.join(openedRoot, 'src', 'nested', 'espos.yaml'), openedRoot), true, `${ancestor}/nested project`);
    assert.equal(isProjectDiscoveryCandidate(path.join(openedRoot, 'tests', 'fixture', 'espos.yaml'), openedRoot), false,
      `${ancestor}/workspace/tests still excluded`);
  }
});

test('discovery requires the canonical config filename and containment within the workspace', () => {
  for (const filename of ['espos.yml', 'other.yaml', 'backup-espos.yaml', 'espos.yaml.bak', 'espos.yaml.txt']) {
    assert.equal(isProjectDiscoveryCandidate(path.join(workspace, 'my_espos', filename), workspace), false, filename);
  }
  for (const outside of [
    path.join(workspace, '..', 'outside', 'espos.yaml'),
    path.join(`${workspace}-sibling`, 'my_espos', 'espos.yaml'),
    path.join(path.dirname(workspace), 'espos.yaml'),
  ]) {
    assert.equal(isProjectDiscoveryCandidate(outside, workspace), false, outside);
  }
  assert.equal(isProjectDiscoveryCandidate(path.join(workspace, 'src', '..', 'my_espos', 'espos.yaml'), workspace), true,
    'Lexically normalized paths within the workspace remain valid');
});

test('the VS Code discovery glob declares exclusions for internal copies and test/build trees', () => {
  assert.equal(typeof projectDiscoveryExclude, 'string');
  // VS Code globs may express case-insensitive letters as [aA]. Normalize
  // those equivalent pairs without depending on one particular glob spelling.
  const readable = projectDiscoveryExclude.replace(/\[([a-z])([a-z])\]/gi,
    (pair, first: string, second: string) => first.toLowerCase() === second.toLowerCase() ? first.toLowerCase() : pair);
  assert.match(readable, /\.creator/);
  assert.match(readable, /\.espos-create-/);
  assert.match(readable, /backup/i);
  assert.match(readable, /test/i);
  assert.match(readable, /build/i);
});
