import assert from 'node:assert/strict';
import * as path from 'node:path';
import test from 'node:test';
import {parse} from 'jsonc-parser';
import {mergeQemuLaunchProfile, qemuLaunchProfile, QemuLaunchProfile} from '../debugProfiles';

const root = path.resolve('fixture project & literal $');

test('QEMU F5 profiles are SDK-independent and optionally select an absolute project', () => {
  assert.deepEqual(qemuLaunchProfile(), {name: 'ESP-OS: QEMU (GDB)', type: 'espos-qemu', request: 'launch'});
  assert.deepEqual(qemuLaunchProfile(path.join(root, 'nested', '..')), {
    name: `ESP-OS: QEMU (GDB) — ${path.basename(root)} (${root})`, type: 'espos-qemu', request: 'launch', project: root,
  });
  for (const project of ['', 'relative/project', root + '\ncommand', root + '\0']) {
    assert.throws(() => qemuLaunchProfile(project), /absolute path|control characters/);
  }
});

test('QEMU F5 profile creates launch.json from empty content and preserves comment-only content', () => {
  const profile = qemuLaunchProfile(root);
  for (const source of ['', '   \r\n', '// My debugger configurations\n']) {
    const merged = mergeQemuLaunchProfile(source, profile);
    assert.deepEqual(parse(merged), {version: '0.2.0', configurations: [profile]});
    if (source.includes('//')) {assert.ok(merged.includes('// My debugger configurations'));}
    assert.equal(mergeQemuLaunchProfile(merged, profile), merged);
  }
});

test('QEMU F5 profile append preserves existing JSONC comments, configurations and compounds', () => {
  const source = `{
  // A user-maintained debugger
  "version": "0.2.0",
  "configurations": [
    { "name": "Hardware", "type": "cppdbg", "request": "launch", "program": "keep.elf" }, // keep hardware
  ],
  "compounds": [{"name": "All", "configurations": ["Hardware"]}],
  "userSettings": {"keep": true},
}
`;
  const merged = mergeQemuLaunchProfile(source, qemuLaunchProfile(root));
  assert.ok(merged.includes('// A user-maintained debugger'));
  assert.ok(merged.includes('// keep hardware'));
  assert.ok(merged.includes('{ "name": "Hardware", "type": "cppdbg", "request": "launch", "program": "keep.elf" }'));
  const parsed = parse(merged);
  assert.deepEqual(parsed.configurations[0], parse(source).configurations[0]);
  assert.deepEqual(parsed.compounds, parse(source).compounds);
  assert.deepEqual(parsed.userSettings, {keep: true});
  assert.equal(parsed.configurations.length, 2);
  assert.equal(mergeQemuLaunchProfile(merged, qemuLaunchProfile(root)), merged);
});

test('QEMU F5 profile updates only its exact named project entry and retains unknown options', () => {
  const profile = qemuLaunchProfile(root);
  const source = JSON.stringify({version: '0.2.0', configurations: [
    {...profile, name: 'My renamed QEMU', request: 'attach', keepRenamed: 1},
    {...profile, type: 'cppdbg', request: 'attach', keepOtherType: 2},
    {...profile, request: 'attach', keepOwnedOption: 3},
  ]}, null, 2).replace('"keepOwnedOption": 3', '// retain my comment\n      "keepOwnedOption": 3');
  const merged = mergeQemuLaunchProfile(source, profile);
  const before = parse(source); const after = parse(merged);
  assert.deepEqual(after.configurations[0], before.configurations[0]);
  assert.deepEqual(after.configurations[1], before.configurations[1]);
  assert.deepEqual(after.configurations[2], {...profile, keepOwnedOption: 3});
  assert.ok(merged.includes('// retain my comment'));
  assert.equal(mergeQemuLaunchProfile(merged, profile), merged);
});

test('multiple QEMU project profiles and selected-project profiles remain independent and idempotent', () => {
  const first = qemuLaunchProfile(path.join(root, 'one/device')); const second = qemuLaunchProfile(path.join(root, 'two/device'));
  const selected = qemuLaunchProfile();
  assert.notEqual(first.name, second.name, 'Projects with the same basename must have distinct Run and Debug labels.');
  assert.notEqual(first.name, selected.name);
  let merged = mergeQemuLaunchProfile('', first);
  merged = mergeQemuLaunchProfile(merged, second);
  merged = mergeQemuLaunchProfile(merged, selected);
  assert.deepEqual(parse(merged).configurations, [first, second, selected]);
  for (const profile of [first, second, selected]) {assert.equal(mergeQemuLaunchProfile(merged, profile), merged);}
});

test('QEMU F5 profile adds missing configuration/version fields and preserves CRLF and tabs', () => {
  const source = '{\r\n\t// Keep this custom launch metadata\r\n\t"custom": true\r\n}\r\n';
  const merged = mergeQemuLaunchProfile(source, qemuLaunchProfile(root));
  assert.equal(merged.replace(/\r\n/g, '').includes('\n'), false);
  assert.ok(merged.includes('\t"configurations"'));
  assert.ok(merged.includes('// Keep this custom launch metadata'));
  assert.deepEqual(parse(merged), {custom: true, version: '0.2.0', configurations: [qemuLaunchProfile(root)]});
});

test('QEMU F5 profile preserves user-authored project expressions and rejects malformed launch shape', () => {
  const profile = qemuLaunchProfile(root);
  const source = JSON.stringify({configurations: [{...profile, project: '${workspaceFolder}', userOwned: true}]});
  const merged = mergeQemuLaunchProfile(source, profile);
  assert.deepEqual(parse(merged).configurations[0], parse(source).configurations[0]);
  assert.equal(parse(merged).configurations.length, 2);
  for (const invalid of ['{', '[]', 'null', '3', '{"version": 2}', '{"configurations": {}}', '{"configurations": null}', '{"configurations": [null]}']) {
    assert.throws(() => mergeQemuLaunchProfile(invalid, profile), /launch\.json/);
  }
});

test('QEMU F5 profile rejects invalid templates and ambiguous duplicate owned entries', () => {
  const profile = qemuLaunchProfile(root);
  for (const invalid of [{...profile, type: 'cppdbg'}, {...profile, request: 'attach'}, {...profile, name: ''}, {...profile, project: 'relative'}]) {
    assert.throws(() => mergeQemuLaunchProfile('{}', invalid as QemuLaunchProfile), /QEMU launch/);
  }
  const duplicates = JSON.stringify({configurations: [profile, {...profile, custom: true}]});
  assert.throws(() => mergeQemuLaunchProfile(duplicates, profile), /multiple matching/);
});
