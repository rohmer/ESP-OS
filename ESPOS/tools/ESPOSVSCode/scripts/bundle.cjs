const fs = require('node:fs');
const path = require('node:path');
const esbuild = require('esbuild');
const root = path.resolve(__dirname, '..');
esbuild.buildSync({entryPoints: [path.join(root, 'src/extension.ts')], outfile: path.join(root, 'out/extension.js'),
  bundle: true, platform: 'node', target: 'node20', format: 'cjs', external: ['vscode'], sourcemap: false,
  mainFields: ['module', 'main'],
  minify: true, legalComments: 'eof', logLevel: 'info'});
fs.mkdirSync(path.join(root, 'licenses'), {recursive: true});
for (const [dependency, name] of [['yaml', 'LICENSE'], ['jsonc-parser', 'LICENSE.md']]) {
  fs.copyFileSync(path.join(root, 'node_modules', dependency, name), path.join(root, 'licenses', dependency + '.LICENSE'));
}
