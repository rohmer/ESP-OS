'use strict';

const fs = require('node:fs');
const fsp = require('node:fs/promises');
const path = require('node:path');
const crypto = require('node:crypto');

const manifestName = 'runtime-manifest.json';
const uiRequiredFiles = [
  'UICreator.exe', 'SDL3.dll', 'UICreatorCodeGen.exe', 'LVGLCompiler.exe',
  'UICreatorConverter.exe', 'UICreatorModelGen.exe',
  'licenses/LVGL_UI_Creator-LICENSE', 'licenses/THIRD_PARTY_NOTICES.md',
];

function fold(value) { return value.normalize('NFC').toLowerCase(); }
function inside(candidate, root) {
  const relative = path.relative(root, candidate);
  return relative === '' || (relative !== '..' && !relative.startsWith('..' + path.sep) && !path.isAbsolute(relative));
}
function same(left, right) { return process.platform === 'win32' ? fold(left) === fold(right) : left === right; }
function absolute(value, label) {
  if (typeof value !== 'string' || !value || /[\0\r\n]/.test(value)) { throw new Error(`${label} must be a nonempty filesystem path.`); }
  return path.resolve(value);
}
async function statOrMissing(filename) {
  try { return await fsp.lstat(filename); } catch (error) { if (error.code === 'ENOENT') { return undefined; } throw error; }
}
async function futureRealpath(filename) {
  let current = filename;
  const remaining = [];
  while (!await statOrMissing(current)) {
    const parent = path.dirname(current);
    if (parent === current) { throw new Error(`Cannot resolve runtime staging path: ${filename}`); }
    remaining.unshift(path.basename(current)); current = parent;
  }
  const actual = await fsp.realpath(current);
  if (!(await fsp.stat(actual)).isDirectory() && remaining.length) { throw new Error(`Runtime staging parent is not a directory: ${current}`); }
  return path.join(actual, ...remaining);
}
function validateName(value) {
  if (typeof value !== 'string' || !value || value.includes('\\') || value.includes(':') || value.startsWith('/') ||
      /[\x00-\x1f\x7f<>"|?*]/.test(value)) { throw new Error(`Unsafe runtime manifest path: ${String(value)}`); }
  const segments = value.split('/');
  if (segments.some(part => !part || part === '.' || part === '..' || /[. ]$/.test(part) || /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)/i.test(part))) {
    throw new Error(`Unsafe runtime manifest path: ${value}`);
  }
  if (fold(value) === manifestName) { throw new Error('The runtime manifest must not list itself.'); }
  return value;
}
async function digest(filename) {
  const hash = crypto.createHash('sha256'); let bytes = 0;
  for await (const chunk of fs.createReadStream(filename)) { bytes += chunk.length; hash.update(chunk); }
  return {bytes, sha256: hash.digest('hex')};
}
async function verifiedSource(source, entry) {
  const filename = path.join(source, ...entry.path.split('/'));
  const actual = await fsp.realpath(filename);
  if (!inside(actual, source)) { throw new Error(`Runtime source file redirects outside its source directory: ${entry.path}`); }
  const attributes = await fsp.stat(actual);
  if (!attributes.isFile() || attributes.size !== entry.bytes) { throw new Error(`Runtime source size/type does not match its manifest: ${entry.path}`); }
  const result = await digest(actual);
  if (result.bytes !== entry.bytes || result.sha256 !== entry.sha256) { throw new Error(`Runtime source SHA-256/size mismatch: ${entry.path}`); }
  return actual;
}

/** Copy one verified, manifest-owned Windows UI Creator payload into the VSIX.
 * No SDK/build process is run. Files outside the manifest are never copied.
 * Destination replacement happens only after a complete verified staging copy.
 */
async function stageRuntime({source, destination, target}, tool, requiredFiles) {
  if (target !== 'win32-x64') { throw new Error('Native desktop runtime packaging currently supports only win32-x64.'); }
  const sourceRoot = await fsp.realpath(absolute(source, 'Runtime source'));
  if (!(await fsp.stat(sourceRoot)).isDirectory()) { throw new Error('Runtime source must be a directory.'); }
  const requestedDestination = absolute(destination, 'Runtime destination');
  const requestedParent = path.dirname(requestedDestination);
  // The API deliberately owns one location below the supplied extension root;
  // it cannot accidentally replace that root or an arbitrary system directory.
  if (path.basename(requestedDestination) !== 'windows-x64' || path.basename(requestedParent) !== tool ||
      path.basename(path.dirname(requestedParent)) !== 'runtime') {
    throw new Error(`Runtime destination must be <extension root>/runtime/${tool}/windows-x64.`);
  }
  const extensionRoot = await fsp.realpath(path.dirname(path.dirname(requestedParent)));
  if (!(await fsp.stat(extensionRoot)).isDirectory()) { throw new Error('The extension staging root must be a directory.'); }
  for (const candidate of [path.dirname(requestedParent), requestedParent, requestedDestination]) {
    const attributes = await statOrMissing(candidate);
    if (attributes?.isSymbolicLink()) { throw new Error('Runtime destination directories must not be symbolic links or junctions.'); }
    if (attributes && !attributes.isDirectory()) { throw new Error('Runtime destination and its parents must be directories.'); }
    if (!inside(await futureRealpath(candidate), extensionRoot)) { throw new Error('Runtime destination redirects outside the extension root.'); }
  }
  const destinationRoot = await futureRealpath(requestedDestination);
  if (inside(sourceRoot, destinationRoot) || inside(destinationRoot, sourceRoot)) { throw new Error('Runtime source and destination must not overlap.'); }

  const manifestPath = path.join(sourceRoot, manifestName);
  if (!inside(await fsp.realpath(manifestPath), sourceRoot) || !(await fsp.stat(manifestPath)).isFile()) {
    throw new Error('The runtime manifest must be a regular file inside the runtime source.');
  }
  const manifestBytes = await fsp.readFile(manifestPath);
  let manifest;
  try { manifest = JSON.parse(manifestBytes.toString('utf8')); } catch { throw new Error('The runtime manifest is not valid JSON.'); }
  if (!manifest || manifest.format !== 1 || !Array.isArray(manifest.files)) { throw new Error('The runtime manifest requires format 1 and a files array.'); }
  const names = new Set(); const entries = [];
  for (const entry of manifest.files) {
    if (!entry || typeof entry !== 'object' || Array.isArray(entry)) { throw new Error('Invalid runtime manifest file entry.'); }
    const filename = validateName(entry.path); const key = fold(filename);
    if (names.has(key)) { throw new Error(`Duplicate case-insensitive runtime manifest path: ${filename}`); }
    if (!Number.isSafeInteger(entry.bytes) || entry.bytes < 0 || typeof entry.sha256 !== 'string' || !/^[0-9a-f]{64}$/i.test(entry.sha256)) {
      throw new Error(`Invalid byte count or SHA-256 in runtime manifest: ${filename}`);
    }
    names.add(key); entries.push({path: filename, bytes: entry.bytes, sha256: entry.sha256.toLowerCase()});
  }
  for (const required of requiredFiles) { if (!names.has(fold(required))) { throw new Error(`Runtime manifest is missing required payload: ${required}`); } }
  // Complete source validation precedes even directory creation at destination.
  for (const entry of entries) { entry.source = await verifiedSource(sourceRoot, entry); }

  await fsp.mkdir(requestedParent, {recursive: true});
  const parent = await fsp.realpath(requestedParent);
  if (!inside(parent, extensionRoot)) { throw new Error('Runtime staging parent redirects outside the extension root.'); }
  const destinationPath = path.join(parent, 'windows-x64');
  if (!same(destinationPath, destinationRoot)) { throw new Error('Runtime destination changed while validating the payload.'); }
  const stagePrefix = '.windows-x64.stage-'; const backupPrefix = '.windows-x64.previous-';
  const stage = await fsp.mkdtemp(path.join(parent, stagePrefix));
  const backup = path.join(parent, backupPrefix + crypto.randomUUID());
  const assertParent = async () => {
    if (!same(await fsp.realpath(parent), parent) || !inside(parent, extensionRoot)) { throw new Error('Runtime staging parent changed during the transaction.'); }
  };
  const removeOwned = async filename => {
    const resolved = path.resolve(filename); const basename = path.basename(resolved);
    if (path.dirname(resolved) !== parent || (!basename.startsWith(stagePrefix) && !basename.startsWith(backupPrefix)) || same(resolved, destinationPath)) {
      throw new Error('Refusing cleanup outside the owned runtime staging directories.');
    }
    await assertParent();
    const attributes = await statOrMissing(resolved);
    if (!attributes) { return; }
    if (attributes.isSymbolicLink() || !inside(await fsp.realpath(resolved), parent)) { throw new Error('Refusing cleanup of a redirected runtime staging directory.'); }
    await fsp.rm(resolved, {recursive: true, force: true});
  };
  let backedUp = false; let installed = false; let retainedBackup;
  try {
    for (const entry of entries) {
      const output = path.join(stage, ...entry.path.split('/'));
      if (!inside(output, stage)) { throw new Error('Runtime output escaped its transaction directory.'); }
      await fsp.mkdir(path.dirname(output), {recursive: true});
      // A second check plus a destination hash catches source changes after the
      // preflight pass without replacing the currently installed runtime.
      const actual = await fsp.realpath(entry.source);
      if (!inside(actual, sourceRoot)) { throw new Error(`Runtime source moved outside its source directory: ${entry.path}`); }
      await fsp.copyFile(actual, output, fs.constants.COPYFILE_EXCL);
      const copied = await digest(output);
      if (copied.bytes !== entry.bytes || copied.sha256 !== entry.sha256) { throw new Error(`Runtime changed while copying: ${entry.path}`); }
    }
    await fsp.writeFile(path.join(stage, manifestName), manifestBytes, {flag: 'wx'});
    await assertParent();
    const previous = await statOrMissing(destinationPath);
    if (previous) {
      if (previous.isSymbolicLink() || !previous.isDirectory() || !inside(await fsp.realpath(destinationPath), extensionRoot)) {
        throw new Error('Runtime destination changed or redirects outside the extension root.');
      }
      if (await statOrMissing(backup)) { throw new Error('Runtime backup path already exists.'); }
      await fsp.rename(destinationPath, backup); backedUp = true;
    }
    try { await fsp.rename(stage, destinationPath); installed = true; }
    catch (error) {
      if (backedUp) { await fsp.rename(backup, destinationPath); backedUp = false; }
      throw error;
    }
    if (backedUp) {
      try { await removeOwned(backup); backedUp = false; }
      catch (error) {
        // An older extension development host may still map DLLs from this
        // directory. Keep its uniquely named backup rather than closing it or
        // failing a completed, verified install. Packaging excludes siblings.
        if (!['EPERM', 'EACCES', 'EBUSY'].includes(error.code)) { throw error; }
        retainedBackup = backup;
      }
    }
    return {files: entries.length + 1, bytes: entries.reduce((total, entry) => total + entry.bytes, manifestBytes.length),
      manifestSha256: crypto.createHash('sha256').update(manifestBytes).digest('hex'), target,
      ...(retainedBackup ? {retainedBackup} : {})};
  } finally {
    if (!installed) { await removeOwned(stage); }
    // A failed restore deliberately retains its uniquely named backup for
    // recovery; never recursively remove the last preserved previous runtime.
  }
}

async function stageUiRuntime(options) { return stageRuntime(options, 'ui-creator', uiRequiredFiles); }
async function stageTraceRuntime(options) {
  return stageRuntime(options, 'trace', ['ESPOSTrace.exe', 'licenses/LVGL-LICENSE.txt', 'README.md']);
}
async function stageQemuRuntime(options) {
  return stageRuntime(options, 'qemu', ['qemu/bin/qemu-system-xtensa.exe', 'qemu/share/qemu/esp32s3_rev0_rom.bin',
    'viewer/ESPOSProjectCreator.exe', 'viewer/msvcp140.dll', 'viewer/vcruntime140.dll', 'viewer/vcruntime140_1.dll',
    'viewer/licenses/LVGL-LICENSE.txt', 'viewer/licenses/MSVC-runtime-NOTICE.txt',
    'licenses/COPYING', 'licenses/COPYING.LIB', 'licenses/SOURCE.txt', 'UPSTREAM.json', 'README.md']);
}
module.exports = {stageUiRuntime, stageTraceRuntime, stageQemuRuntime};
