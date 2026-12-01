const path = require('node:path');
const {stageUiRuntime, stageTraceRuntime, stageQemuRuntime} = require('./stage-ui-runtime.cjs');
const root = path.resolve(__dirname, '..');
const target = process.env.ESPOS_VSIX_TARGET || 'win32-x64';
if (target !== 'win32-x64') {throw new Error('The packaged UI Creator runtime currently supports win32-x64.');}
stageUiRuntime({
  source: process.env.ESPOS_UI_RUNTIME_SOURCE || path.resolve(root, '../LVGL_UI_Creator/ESPOSBundle/runtime/windows-x64'),
  destination: path.join(root, 'runtime', 'ui-creator', 'windows-x64'), target,
}).then(async result => {
  console.log(`Bundled UI Creator: ${result.files} files, ${(result.bytes / 1024 / 1024).toFixed(2)} MiB (${target}).`);
  const trace = await stageTraceRuntime({
    source: process.env.ESPOS_TRACE_RUNTIME_SOURCE || path.resolve(root, '../ESPOSTrace/runtime/windows-x64'),
    destination: path.join(root, 'runtime', 'trace', 'windows-x64'), target,
  });
  console.log(`Bundled Trace Tools: ${trace.files} files, ${(trace.bytes / 1024 / 1024).toFixed(2)} MiB (${target}).`);
  const qemu = await stageQemuRuntime({
    source: process.env.ESPOS_QEMU_RUNTIME_SOURCE || path.resolve(root, '../qemu/runtime/windows-x64'),
    destination: path.join(root, 'runtime', 'qemu', 'windows-x64'), target,
  });
  console.log(`Bundled QEMU and framebuffer viewer: ${qemu.files} files, ${(qemu.bytes / 1024 / 1024).toFixed(2)} MiB (${target}).`);
}).catch(error => {console.error(error.message); process.exitCode = 1;});
