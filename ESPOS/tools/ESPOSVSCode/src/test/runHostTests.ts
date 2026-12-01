import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import * as os from 'node:os';
import {execFileSync} from 'node:child_process';
import {runTests} from '@vscode/test-electron';

async function write(root: string, relative: string, contents: string): Promise<void> {
  const file = path.join(root, relative);
  await fs.mkdir(path.dirname(file), {recursive: true});
  await fs.writeFile(file, contents);
}
async function main(): Promise<void> {
  const development = path.resolve(__dirname, '../..');
  const extension = process.env.ESPOS_TEST_EXTENSION_ROOT ? path.resolve(process.env.ESPOS_TEST_EXTENSION_ROOT) : development;
  const repository = path.resolve(development, '../../..');
  const parent = path.join(repository, 'build', 'vscode-extension-tests');
  await fs.mkdir(parent, {recursive: true});
  const run = await fs.mkdtemp(path.join(parent, 'host-'));
  const workspace = path.join(run, 'workspace with spaces & literal $');
  const source = path.join(repository, 'ESPOS');
  const creator = path.join(source, 'build', 'project-creator-vscode', 'bin', process.platform === 'win32' ? 'ESPOSProjectCreator.exe' : 'ESPOSProjectCreator');
  const python = process.env.ESPOS_TEST_PYTHON || execFileSync(process.platform === 'win32' ? 'python' : 'python3', ['-c', 'import sys; print(sys.executable)'], {encoding: 'utf8'}).trim();
  const sdk = path.join(run, 'fake selected SDK & tools');
  await write(sdk, 'tools/cmake/version.cmake', 'set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 1)\n');
  await write(sdk, 'tools/idf.py', 'raise SystemExit("A build or hardware action must not run during host smoke")\n');
  await write(sdk, 'tools/idf_tools.py', 'raise SystemExit("SDK export must not run during read-only validation")\n');
  const settings = {'espos.sourceRoot': source, 'espos.projectCreatorPath': creator, 'espos.idfPath': sdk,
    'espos.pythonPath': python, 'espos.toolsPath': sdk, 'espos.serialPort': 'COM_TEST_ONLY', 'espos.monitorBaudRate': 115200,
    'espos.flashBaudRate': 460800, 'telemetry.telemetryLevel': 'off', 'extensions.autoCheckUpdates': false,
    'extensions.autoUpdate': false, 'update.mode': 'none', 'workbench.enableExperiments': false};
  await write(workspace, '.vscode/settings.json', JSON.stringify(settings, null, 2));
  await write(workspace, '.vscode/launch.json', '{\n  // Preserve existing debug profiles\n  "version": "0.2.0",\n  "configurations": [{"name": "Existing debugger", "type": "cppdbg", "request": "launch", "program": "keep.elf"}],\n  "compounds": []\n}\n');
  await write(workspace, '.vscode/tasks.json', JSON.stringify({version: '2.0.0', tasks: [{label: 'Implicit selected project build', type: 'espos', action: 'build'}]}, null, 2));
  for (const [directory, target] of [['app_alpha', 'esp32c3'], ['app_selected', 'esp32s3']]) {
    const project = path.join(workspace, directory);
    await write(project, 'CMakeLists.txt', 'cmake_minimum_required(VERSION 3.22)\n');
    await write(project, 'main.cpp', 'int app_main() {\n    int counter = 1;\n    return counter;\n}\n');
    await write(project, 'espos.yaml', `# Keep this project comment\nespos:\n  name: ${directory}\n  profile: minimal\n\nwifi:\n  enabled: false\n\nlibraries:\n  grasp: true\n\ntrace:\n  enabled: ${directory === 'app_selected'}\n  stream: ${directory === 'app_selected'}\n\napplication_extension:\n  keep: unchanged\n`);
    if (directory === 'app_selected') {await write(project, 'project.json', JSON.stringify({project: directory, target}));}
    await write(project, 'CMakePresets.json', JSON.stringify({version: 3, configurePresets: [{name: 'espos', binaryDir: '${sourceDir}/custom-build', cacheVariables: {IDF_TARGET: target, ESPOS_CONFIG: '${sourceDir}/espos.yaml', SDKCONFIG_DEFAULTS: '${sourceDir}/sdkconfig.board.defaults'}}]}));
    await write(project, 'tools/python/espos_config.py', 'import sys\nassert sys.argv[1] == "validate"\nprint("Validated read-only extension host fixture", flush=True)\n');
    await write(project, 'sdkconfig', 'HARDWARE CONFIGURATION MUST STAY UNCHANGED\n');
    await write(project, '.vscode/settings.json', JSON.stringify({'idf.currentSetup': 'deleted-old-sdk',
      'idf.pythonBinPathWin': 'deleted-old-python.exe', 'idf.pythonBinPath': 'deleted-old-python',
      'idf.toolsPathWin': 'deleted-old-tools', 'idf.toolsPath': 'deleted-old-tools'}));
    await write(project, '.creator/qemu/existing-session.txt', 'Do not touch existing QEMU state\n');
  }
  // More archived copies than the discovery result limit must never crowd out live projects.
  const archived = [
    'app_selected/.creator/regeneration-backups/regeneration-old/files', '.espos-create-old/staging',
    'Backups/old-export', 'tests/generated-device', 'Test-exports/device', 'fixtures/device', 'build/qa/device',
    ...Array.from({length: 105}, (_, index) => `backups/archive-${index}`),
  ];
  for (const directory of archived) {
    await write(workspace, `${directory}/CMakeLists.txt`, 'cmake_minimum_required(VERSION 3.22)\n');
    await write(workspace, `${directory}/espos.yaml`, 'espos:\n  name: my_espos\n  profile: minimal\nwifi:\n  enabled: false\n');
  }
  const profile = path.join(run, 'profile');
  await write(profile, 'User/settings.json', JSON.stringify({'telemetry.telemetryLevel': 'off', 'update.mode': 'none', 'extensions.autoCheckUpdates': false, 'extensions.autoUpdate': false, 'workbench.enableExperiments': false}));
  const code = process.env.VSCODE_EXECUTABLE || (process.platform === 'win32'
    ? path.join(process.env.LOCALAPPDATA ?? '', 'Programs', 'Microsoft VS Code', 'Code.exe')
    : process.platform === 'darwin' ? '/Applications/Visual Studio Code.app/Contents/MacOS/Electron' : '/usr/share/code/code');
  await fs.access(code);
  const result = await runTests({vscodeExecutablePath: code, extensionDevelopmentPath: extension,
    extensionTestsPath: path.join(development, 'out', 'test', 'host', 'index.js'), reuseMachineInstall: false,
    extensionTestsEnv: {ESPOS_HOST_REPORT: path.join(run, 'verification.json'), ESPOS_HOST_WORKSPACE: workspace},
    launchArgs: [workspace, '--user-data-dir', profile, '--extensions-dir', path.join(run, 'installed-extensions'),
      '--disable-workspace-trust', '--disable-gpu', '--skip-welcome', '--skip-release-notes', '--disable-updates']});
  if (result !== 0) {throw new Error(`Extension host smoke failed with exit code ${result}.`);}
  console.log(`ESP-OS extension host proof: ${path.join(run, 'verification.json')}`);
}
main().catch(error => {console.error(error); process.exitCode = 1;});
