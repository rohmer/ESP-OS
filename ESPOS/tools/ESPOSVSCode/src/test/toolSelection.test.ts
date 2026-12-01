import assert from 'node:assert/strict';
import * as path from 'node:path';
import test from 'node:test';
import {projectSdkPath, sdkSelection, validProjectName} from '../core';

test('the selected project SDK wins over stale generated toolchain data', () => {
  const root = path.resolve('fixture', 'nested-project');
  const settings = {'idf.currentSetup': './selected-sdk', 'idf.espIdfPathWin': './old-explicit-sdk',
    'cmake.environment': {IDF_PATH: './stale-generated-sdk'}};
  assert.equal(projectSdkPath(settings, root, 'win32'), path.join(root, 'selected-sdk'));
  assert.equal(projectSdkPath({...settings, 'idf.currentSetup': {espIdfPath: './eim-sdk'}}, root, 'win32'), path.join(root, 'eim-sdk'));
  assert.equal(projectSdkPath({'cmake.environment': {IDF_PATH: './sdk'}}, root), path.join(root, 'sdk'));
  assert.equal(sdkSelection({idfPath: '/sdk'}), '/sdk');
  assert.equal(sdkSelection(7), '');
});

test('project wizard names follow native Creator rules and reserve Windows device names', () => {
  for (const name of ['a', 'my-espos', '3d-printer', 'device_1', 'x'.repeat(63)]) {assert.equal(validProjectName(name), true, name);}
  for (const name of ['', 'Uppercase', '-device', 'device name', 'x'.repeat(64), '../escape', 'con', 'prn', 'aux', 'nul', 'com1', 'com9', 'lpt1', 'lpt9']) {
    assert.equal(validProjectName(name), false, name);
  }
});
