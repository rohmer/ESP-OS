import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {createHash} from 'node:crypto';

export interface CatalogFile {name: string; path: string;}
export interface LibraryEntry {id: string; name: string; root: string; description: string; docs: CatalogFile[]; examples: CatalogFile[];}
export interface DesktopTool {id: string; name: string; project: string; description: string;}
export const desktopTools: readonly DesktopTool[] = [
  {id: 'workbench', name: 'Corpus Workbench', project: 'CorpusWorkbench', description: 'Collect corpora, create models and test predictions.'},
  {id: 'crawler', name: 'Corpus Crawler', project: 'CorpusCrawler', description: 'Collect complete sentences from websites.'},
  {id: 'wikipedia', name: 'Wikipedia Corpus', project: 'WikipediaCorpus', description: 'Extract sentences from compressed Wikipedia XML.'},
  {id: 'generator', name: 'N-gram Trie Generator', project: 'NgramTrie.UI', description: 'Generate language-filtered, byte-budgeted n-gram models.'},
  {id: 'keyboard', name: 'Keyboard Simulator', project: 'KeyboardSimulator', description: 'Preview layouts, suggestions and autocorrection.'},
  {id: 'fuzzer', name: 'GBU Fuzzer', project: 'GBUTest.Fuzzer', description: 'Create original/fuzzed sentence pairs.'},
  {id: 'gbu', name: 'GBU Tester and Regression', project: 'GBUTest.UI', description: 'Score corrections and compare autocorrect thresholds.'},
];
const ignored = /^(?:\.git|\.vs|\.creator|node_modules|obj|bin|vendor|third_party|upstream|3rdparty|backups?|build(?:[-_].*)?|cmake-build-.*)$/i;
export function inside(file: string, root: string): boolean {
  const relative = path.relative(root, file);
  return relative === '' || (!path.isAbsolute(relative) && relative !== '..' && !relative.startsWith(`..${path.sep}`));
}
export async function fileExists(file: string): Promise<boolean> {return fs.stat(file).then(value => value.isFile(), () => false);}
async function directoryEntries(root: string): Promise<import('node:fs').Dirent[]> {return fs.readdir(root, {withFileTypes: true}).catch(() => []);}
export async function containedFiles(root: string, pattern: RegExp, depth = 4, maximum = 100): Promise<CatalogFile[]> {
  const result: CatalogFile[] = [];
  const real = await fs.realpath(root).catch(() => undefined);
  if (!real) {return result;}
  const realRoot: string = real;
  async function visit(directory: string, remaining: number): Promise<void> {
    if (remaining < 0 || result.length >= maximum) {return;}
    for (const entry of (await directoryEntries(directory)).sort((a, b) => a.name.localeCompare(b.name))) {
      if (entry.isSymbolicLink()) {continue;}
      const file = path.join(directory, entry.name);
      if (entry.isDirectory() && !ignored.test(entry.name)) {await visit(file, remaining - 1);}
      else if (entry.isFile() && pattern.test(entry.name) && inside(await fs.realpath(file), realRoot)) {
        result.push({name: path.relative(root, file).replaceAll(path.sep, '/'), path: file});
      }
      if (result.length >= maximum) {break;}
    }
  }
  await visit(root, depth);
  return result;
}
export async function discoverLibraries(source: string): Promise<LibraryEntry[]> {
  const result: LibraryEntry[] = [];
  const components = path.join(source, 'components');
  for (const entry of (await directoryEntries(components)).sort((a, b) => a.name.localeCompare(b.name))) {
    if (!entry.isDirectory() || ignored.test(entry.name)) {continue;}
    const root = path.join(components, entry.name);
    if (!inside(await fs.realpath(root), await fs.realpath(components))) {continue;}
    let metadata: Record<string, unknown> = {};
    try {
      const bytes = await fs.readFile(path.join(root, '.espos-library.json'));
      if (bytes.length < 256 * 1024) {metadata = JSON.parse(bytes.toString('utf8'));}
    } catch { /* Components without extracted-library metadata still have useful docs. */ }
    const library = metadata.library as {display_name?: unknown} | undefined;
    const docs = (await containedFiles(root, /\.(?:md|markdown)$/i, 2, 60)).filter(item => !item.name.startsWith('examples/'));
    const examples = await containedFiles(path.join(root, 'examples'), /\.(?:cpp|c|h|hpp|py|yaml|json|md|txt)$/i, 5, 100);
    const readme = docs.find(item => /^(?:README|PACKAGE)\.md$/i.test(item.name));
    const content = readme ? (await fs.readFile(readme.path, 'utf8')).slice(0, 3000) : '';
    const description = content.split(/\r?\n/).map(line => line.trim()).find(line => line && !/^(?:#|\[|```|Extracted from|See \[)/.test(line)) ?? '';
    result.push({id: entry.name, name: typeof library?.display_name === 'string' ? library.display_name : entry.name,
      root, description: description.slice(0, 240), docs, examples});
  }
  return result;
}
export async function toolProject(source: string, project: string): Promise<string | undefined> {
  if (!/^[A-Za-z0-9_.-]+$/.test(project)) {throw new Error('Invalid desktop project name.');}
  for (const prefix of ['third_party/AdvancedKeyboard/tools', 'tools']) {
    const file = path.join(source, prefix, project, `${project}.csproj`);
    if (await fileExists(file)) {return file;}
  }
  return undefined;
}
export interface DesktopPlan {executable: string; args: string[]; cwd: string; build?: {executable: string; args: string[]; cwd: string};}
export async function desktopToolPlan(source: string, id: string, override?: string, platform = process.platform,
  localApplicationData = process.env.LOCALAPPDATA): Promise<DesktopPlan> {
  const tool = desktopTools.find(item => item.id === id);
  if (!tool) {throw new Error('Unknown corpus/keyboard tool.');}
  if (override) {
    if (!path.isAbsolute(override) || /[\x00-\x1f\x7f]/.test(override) || !await fileExists(override)) {throw new Error(`The configured ${tool.name} executable must be an existing absolute path.`);}
    return {executable: override, args: [], cwd: path.dirname(override)};
  }
  if (platform !== 'win32') {throw new Error('The existing corpus and keyboard desktop tools require Windows. Configure an executable override for a compatible external tool.');}
  const candidates: {file: string; changed: number; release: boolean}[] = [];
  const project = await toolProject(source, tool.project);
  for (const prefix of ['third_party/AdvancedKeyboard/tools', 'tools']) {
    const bin = path.join(source, prefix, tool.project, 'bin');
    for (const configuration of ['Release', 'Debug']) {
      for (const target of await directoryEntries(path.join(bin, configuration))) {
        if (!target.isDirectory() || target.isSymbolicLink()) {continue;}
        const file = path.join(bin, configuration, target.name, `${tool.project}.exe`);
        if (await fileExists(file)) {candidates.push({file, changed: (await fs.stat(file)).mtimeMs, release: configuration === 'Release'});}
      }
    }
  }
  candidates.sort((a, b) => b.changed - a.changed || Number(b.release) - Number(a.release));
  if (candidates[0]) {return {executable: candidates[0].file, args: [], cwd: path.dirname(candidates[0].file)};}
  if (id === 'workbench' && localApplicationData && path.isAbsolute(localApplicationData)) {
    const installed = path.join(localApplicationData, 'Programs', 'CorpusWorkbench', 'CorpusWorkbench.exe');
    if (await fileExists(installed)) {return {executable: installed, args: [], cwd: path.dirname(installed)};}
  }
  if (!project) {throw new Error(`${tool.name} is missing. Initialize the project's pinned AdvancedKeyboard dependency or configure espos.desktopToolPaths.${id}.`);}
  return {executable: 'dotnet', args: ['run', '--no-build', '--project', project, '-c', 'Release'], cwd: path.dirname(project),
    build: {executable: 'dotnet', args: ['build', project, '-c', 'Release', '--nologo'], cwd: path.dirname(project)}};
}

interface TrieRecord {first: number; children: number; label: Buffer; mass: bigint; terminal: bigint;}
export interface TrieInspection {file?: string; version: number; bytes: number; nodes: number; logicalNodes: number; budget: number; withinBudget: boolean;
  unigrams: number; bigrams: number; trigrams: number; samples: {text: string; order: number; count: string}[]; sha256: string;}
/** Validate the bounded NGTR image and count terminal paths without expanding its text corpus. */
export function inspectTrie(data: Buffer, budget = 65536): TrieInspection {
  if (data.length < 20 || data.length > 16 * 1024 * 1024 || data.toString('ascii', 0, 4) !== 'NGTR') {throw new Error('Select a valid NGTR model (maximum inspection size 16 MiB).');}
  if (!Number.isInteger(budget) || budget < 20) {throw new Error('Trie budget must be a whole number of at least 20 bytes.');}
  const version = data.readUInt32LE(4), count = data.readUInt32LE(8), field = data.readUInt32LE(12);
  if (![2, 3, 4].includes(version) || count < 2 || count > 1000000 || count > Math.floor((data.length - 16) / 2)) {throw new Error('Invalid NGTR version or node count (inspection supports up to one million nodes).');}
  if (version === 2 && (field !== 12 || data.length !== 16 + count * 12)) {throw new Error('NGTR v2 length/record size does not match its header.');}
  if (version === 3 && field !== 0) {throw new Error('Invalid NGTR v3 header.');}
  if (version === 4 && (field < count || field > 2 + (count - 2) * 256)) {throw new Error('Invalid NGTR v4 logical node count.');}
  const records: TrieRecord[] = [];
  let offset = 16, nextChild = 2, logical = 0, scored = false;
  function byte(): number {if (offset >= data.length) {throw new Error('Truncated NGTR record.');} return data[offset++];}
  function variable(bits: number): bigint {
    let value = 0n;
    for (let shift = 0; shift < bits; shift += 7) {
      const next = byte();
      value |= BigInt(next & 127) << BigInt(shift);
      if (value >= (1n << BigInt(bits))) {throw new Error('NGTR integer overflow.');}
      if (!(next & 128)) {if (shift && next === 0) {throw new Error('Noncanonical NGTR integer.');} return value;}
    }
    throw new Error('Invalid NGTR variable-length integer.');
  }
  for (let index = 0; index < count; index++) {
    let first = 0, children = 0, label: Buffer, terminal = 0n, mass = 0n;
    if (version === 2) {
      first = data.readUInt32LE(offset); mass = BigInt(data.readUInt32LE(offset + 4)); children = data.readUInt16LE(offset + 8);
      label = data.subarray(offset + 10, offset + 11);
      if (data[offset + 11] !== 0) {throw new Error('Reserved NGTR v2 data is nonzero.');}
      offset += 12;
    } else {
      if (index >= nextChild) {throw new Error('NGTR contains unreachable nodes.');}
      if (version === 3) {label = Buffer.from([byte()]);}
      else {
        const length = Number(variable(32));
        if (length > 256 || (length === 0) !== (index < 2) || length > data.length - offset) {throw new Error('Invalid radix label span.');}
        label = data.subarray(offset, offset + length); offset += length;
      }
      const flags = Number(variable(32)); children = flags >>> (version === 3 ? 1 : 3);
      if (children > 255) {throw new Error('NGTR child count exceeds its UTF-8 alphabet.');}
      if (flags & 1) {terminal = variable(version === 4 ? 64 : 32); if (!terminal || index < 2) {throw new Error('Invalid NGTR terminal count.');}}
      if (version === 4) {
        let probability = 0;
        for (const flag of [2, 4]) {if (flags & flag) {if (offset > data.length - 2) {throw new Error('Truncated radix language score.');} if (flag === 2) {probability = data.readInt16LE(offset); if (probability > 0) {throw new Error('Invalid radix probability.');}} offset += 2;}}
        if (index === 0) {scored = Boolean(flags & 2); if ((flags & 4) || (scored && probability !== 0)) {throw new Error('Invalid radix root language score.');}}
        else if (index === 1) {if ((flags & 4) || Boolean(flags & 2) !== scored) {throw new Error('Invalid radix unknown-word probability.');}}
        else if (((flags & 6) && !scored) || (scored && terminal && !(flags & 2))) {throw new Error('Inconsistent radix language scores.');}
        if (index >= 2 && !children && !terminal && !(flags & 6)) {throw new Error('Invalid radix leaf without terminal or language score.');}
      }
      else if (index >= 2 && !children && !terminal) {throw new Error('Invalid NGTR leaf without a terminal count.');}
      first = children ? nextChild : 0; nextChild += children;
      mass = terminal;
    }
    if (children > 255 || (children && (first <= index || first < 2 || first + children > count))) {throw new Error('Invalid NGTR child range.');}
    if (index < 2 ? (label.length > 0 && label.some(value => value !== 0)) : label.length === 0 || label.some(value => value === 0)) {throw new Error('Invalid NGTR label.');}
    logical += index < 2 ? 1 : label.length;
    records.push({first, children, label: index < 2 ? Buffer.alloc(0) : label, terminal, mass});
  }
  if (offset !== data.length || (version !== 2 && nextChild !== count) || (version === 4 && logical !== field)) {throw new Error('NGTR record inventory does not match its header.');}
  const parent = new Int32Array(count).fill(-1);
  for (let index = count - 1; index >= 0; index--) {
    const record = records[index]; let childrenMass = 0n, previous = 0;
    for (let ordinal = 0; ordinal < record.children; ordinal++) {
      const child = record.first + ordinal;
      if (parent[child] !== -1 || records[child].label[0] <= previous) {throw new Error('NGTR has shared or unsorted child nodes.');}
      parent[child] = index; previous = records[child].label[0]; childrenMass += records[child].mass;
    }
    if (version === 2) {if (childrenMass > record.mass) {throw new Error('NGTR child mass exceeds parent mass.');} record.terminal = record.mass - childrenMass;}
    else {record.mass += childrenMass; if (record.mass > 0xffffffffffffffffn) {throw new Error('NGTR subtree mass overflow.');}}
  }
  if (parent[0] !== -1 || parent[1] !== -1 || records.some((_, i) => i >= 2 && parent[i] === -1)) {throw new Error('NGTR contains disconnected roots or nodes.');}
  if (records[0].terminal || records[1].terminal) {throw new Error('NGTR roots cannot contain an empty n-gram.');}
  const total = [0, 0, 0]; const samples: TrieInspection['samples'] = [];
  const stack = [{id: 0, text: Buffer.alloc(0), spaces: 0}];
  while (stack.length) {
    const current = stack.pop()!; const record = records[current.id];
    const text = Buffer.concat([current.text, record.label]);
    if (text.length > 4096) {throw new Error('NGTR path exceeds the inspection limit.');}
    const spaces = current.spaces + record.label.reduce((n, label) => n + Number(label === 32), 0);
    if (spaces > 2) {throw new Error('The combined NGTR contains a path beyond trigrams.');}
    if (record.terminal) {
      total[spaces]++;
      if (samples.length < 100) {samples.push({text: new TextDecoder('utf-8', {fatal: true}).decode(text), order: spaces + 1, count: record.terminal.toString()});}
    }
    for (let i = record.children - 1; i >= 0; i--) {stack.push({id: record.first + i, text, spaces});}
  }
  return {version, bytes: data.length, nodes: count, logicalNodes: version === 4 ? field : count, budget, withinBudget: data.length <= budget,
    unigrams: total[0], bigrams: total[1], trigrams: total[2], samples, sha256: createHash('sha256').update(data).digest('hex')};
}

export interface TestCommand {executable: string; args: string[]; cwd: string;}
export interface ProjectTestSuite {id: string; name: string; sourceFile: string; kind: 'library' | 'native' | 'python' | 'dotnet'; commands: TestCommand[];}
export async function discoverTestSuites(source: string, python: string): Promise<ProjectTestSuite[]> {
  const suites: ProjectTestSuite[] = [];
  const represented = new Set<string>();
  for (const component of await directoryEntries(path.join(source, 'components'))) {
    if (!component.isDirectory() || component.isSymbolicLink()) {continue;}
    const root = path.join(source, 'components', component.name), runner = path.join(root, 'tools/test_library.py');
    if (!await fileExists(runner)) {continue;}
    try {
      const raw = await fs.readFile(path.join(root, '.espos-library.json'), 'utf8');
      if (raw.length > 512 * 1024) {continue;}
      const metadata = JSON.parse(raw) as {test_suites?: {package?: unknown; source?: unknown}[]};
      for (const suite of metadata.test_suites ?? []) {
        if (typeof suite.package !== 'string' || /^(?:\/|[A-Za-z]:)/.test(suite.package) || suite.package.split(/[\\/]/).includes('..')) {continue;}
        const file = path.join(root, suite.package, 'CMakeLists.txt');
        if (!await fileExists(file)) {continue;}
        const cmake = await fs.readFile(file, 'utf8');
        if (/project\.cmake|IDF_PATH|idf_component_register|run_qemu|esptool|idf\.py/.test(cmake)) {continue;}
        const name = `${component.name}: ${suite.package}`;
        suites.push({id: `library:${component.name}:${suite.package}`, name, sourceFile: file, kind: 'library',
          commands: [{executable: python, args: ['-B', runner, '--espos-root', source, '--suite', suite.package, '--jobs', '2'], cwd: source}]});
        if (typeof suite.source === 'string') {represented.add(suite.source.replace(/^ESPOS[\\/]/, '').replaceAll('\\', '/'));}
      }
    } catch { /* Invalid/unavailable metadata is surfaced by the library's own validation. */ }
  }
  for (const file of await containedFiles(path.join(source, 'tests'), /^CMakeLists\.txt$/, 3, 100)) {
    const relative = path.relative(source, path.dirname(file.path)).replaceAll(path.sep, '/');
    if (represented.has(relative) || /(?:^|\/)(?:firmware|fixtures?|data|qemu)(?:\/|$)/i.test(relative)) {continue;}
    const cmake = await fs.readFile(file.path, 'utf8');
    if (!/(?:enable_testing|add_test|include\(CTest)/.test(cmake) || /project\.cmake|IDF_PATH|idf_component_register|run_qemu|esptool|idf\.py/.test(cmake)) {continue;}
    const build = path.join(source, 'build', 'vscode-tests', createHash('sha256').update(relative).digest('hex').slice(0, 12));
    suites.push({id: `native:${relative}`, name: relative, sourceFile: file.path, kind: 'native', commands: [
      {executable: 'cmake', args: ['-S', path.dirname(file.path), '-B', build, '-DCMAKE_BUILD_TYPE=Debug'], cwd: source},
      {executable: 'cmake', args: ['--build', build, '--config', 'Debug', '--parallel', '2'], cwd: source},
      {executable: 'ctest', args: ['--test-dir', build, '-C', 'Debug', '--output-on-failure'], cwd: source},
    ]});
  }
  for (const directory of ['tests/python', 'tools/ESPOSVSCode/tests']) {
    const root = path.join(source, directory);
    const tests = (await directoryEntries(root)).filter(entry => entry.isFile() && /^test_.+\.py$/.test(entry.name));
    if (!tests.length) {continue;}
    suites.push({id: `python:${directory}`, name: `Python: ${directory}`, sourceFile: path.join(root, tests[0].name), kind: 'python',
      commands: [{executable: python, args: ['-B', '-m', 'unittest', 'discover', '-s', root, '-p', 'test_*.py', '-v'], cwd: source}]});
  }
  for (const project of ['KeyboardSimulator.LanguageTests', 'CorpusLanguageTests']) {
    const directory = project.startsWith('Keyboard') ? 'KeyboardSimulator.Tests' : project;
    const file = path.join(source, 'third_party/AdvancedKeyboard/tools', directory, `${project}.csproj`);
    if (await fileExists(file)) {suites.push({id: `dotnet:${project}`, name: project, sourceFile: file, kind: 'dotnet',
      commands: [{executable: 'dotnet', args: ['run', '--project', file, '-c', 'Release'], cwd: source}]});}
  }
  const gbu = await toolProject(source, 'GBUTest');
  if (gbu) {
    const model = (await directoryEntries(path.join(source, 'Trie'))).find(entry => entry.isFile() && /^enUS16\.ngtr$/i.test(entry.name));
    if (model) {suites.push({id: 'dotnet:GBUTest', name: 'GBU common spelling and adjacent-key coverage (enUS16)', sourceFile: gbu, kind: 'dotnet',
      commands: [{executable: 'dotnet', args: ['run', '--project', gbu, '-c', 'Release', '--', path.join(source, 'Trie', model.name), '--json'], cwd: source}]});}
  }
  const configured = new Set<string>();
  let visited = 0;
  async function ctestDirectories(directory: string, depth: number): Promise<void> {
    if (depth < 0 || ++visited > 300) {return;}
    const entries = await directoryEntries(directory);
    const inventory = path.join(directory, 'CTestTestfile.cmake');
    if (await fileExists(inventory) && !configured.has(directory)) {
      configured.add(directory);
      const content = (await fs.readFile(inventory, 'utf8')).slice(0, 1024 * 1024);
      const cache = await fs.readFile(path.join(directory, 'CMakeCache.txt'), 'utf8').catch(() => '');
      if (!/IDF_TARGET:|IDF_PATH:/.test(cache) && !/flash|esptool|idf\.py|run_qemu|serial[_ -]port|COM[1-9]/i.test(content)) {
        for (const match of content.matchAll(/add_test\((?:\[=\[([^\]]+)\]=\]|"([^"]+)"|([^\s)]+))/g)) {
          const name = match[1] ?? match[2] ?? match[3];
          if (!name || /qemu|firmware|hardware|flash|physical|serial|upload/i.test(name)) {continue;}
          const exact = '^' + name.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '$';
          const configuration = /CMAKE_BUILD_TYPE:STRING=([^\r\n]+)/.exec(cache)?.[1] || 'Release';
          suites.push({id: `ctest:${directory}:${name}`, name: `CTest: ${name} (${path.basename(directory)})`, sourceFile: inventory, kind: 'native',
            commands: [{executable: 'ctest', args: ['--test-dir', directory, '-C', configuration, '-R', exact, '--output-on-failure'], cwd: source}]});
        }
      }
    }
    for (const entry of entries) {
      if (entry.isDirectory() && !entry.isSymbolicLink() && !/^(?:CMakeFiles|_deps|node_modules|third_party|managed_components|\.git|\.creator)$/i.test(entry.name)) {
        await ctestDirectories(path.join(directory, entry.name), depth - 1);
      }
    }
  }
  await ctestDirectories(path.join(source, 'build'), 3);
  const outer = path.join(path.dirname(source), 'build');
  if (outer !== path.join(source, 'build')) {await ctestDirectories(outer, 2);}
  return suites.sort((a, b) => a.name.localeCompare(b.name));
}
