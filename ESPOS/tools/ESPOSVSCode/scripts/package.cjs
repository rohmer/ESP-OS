const fs = require('node:fs');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const root = path.resolve(__dirname, '..');
const metadata = require(path.join(root, 'package.json'));
const release = metadata.esposRelease || metadata.version;
if (!/^\d+\.\d+\.\d+(?:\.\d+)?$/.test(release)) {throw new Error('Invalid ESP-OS release version.');}
const target = process.env.ESPOS_VSIX_TARGET || 'win32-x64';
if (target !== 'win32-x64') {throw new Error('The packaged UI Creator runtime currently supports win32-x64.');}
fs.mkdirSync(path.join(root, 'dist'), {recursive: true});
const cli = path.join(path.dirname(require.resolve('@vscode/vsce/package.json')), 'vsce');
const result = spawnSync(process.execPath, [cli, 'package', '--no-dependencies', '--skip-license', '--target', target,
  '--out', path.join(root, 'dist', `${metadata.name}-${release}-${target}.vsix`)],
  {cwd: root, env: {...process.env, ESPOS_VSIX_TARGET: target}, stdio: 'inherit', shell: false});
if (result.error) {throw result.error;}
process.exitCode = result.status ?? 1;
