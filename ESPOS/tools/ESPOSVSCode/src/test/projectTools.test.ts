import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import * as fs from 'node:fs/promises';
import {createRequire} from 'node:module';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {Script} from 'node:vm';
import type {ExtensionContext} from 'vscode';
import type {ProjectTools, ProjectToolsHooks} from '../projectTools';

function controller(saved?: unknown): {tools: ProjectTools; values: Map<string, unknown>} {
  const values = new Map<string, unknown>();
  if (saved !== undefined) values.set('projectTools.generation', saved);
  const uri = (file: string) => ({fsPath: file, toString: () => file});
  const api = {
    workspace: {isTrusted: true}, ViewColumn: {Active: 1},
    Uri: {file: uri, joinPath: (base: {fsPath: string}, ...parts: string[]) => uri(path.join(base.fsPath, ...parts))},
    window: {
      createOutputChannel: () => ({dispose() {}}),
      createWebviewPanel: () => ({onDidDispose() {}, reveal() {}, dispose() {}, webview:
        {cspSource: 'test', asWebviewUri: (value: unknown) => value, onDidReceiveMessage() {}, async postMessage() {}}}),
    },
  };
  // Load the real controller with only the VS Code process boundary replaced.
  // The normal Node unit runner has no extension-host `vscode` module.
  const file = path.resolve(__dirname, '../projectTools.js'), requireFrom = createRequire(file), module = {exports: {}};
  new Function('require', 'module', 'exports', readFileSync(file, 'utf8'))(
    (id: string) => id === 'vscode' ? api : requireFrom(id), module, module.exports);
  const Constructor = (module.exports as typeof import('../projectTools')).ProjectTools;
  const context = {extensionUri: uri(path.resolve(__dirname, '../..')), workspaceState: {
    get: (key: string, fallback: unknown) => values.has(key) ? structuredClone(values.get(key)) : fallback,
    update: async (key: string, value: unknown) => {values.set(key, structuredClone(value));},
  }} as unknown as ExtensionContext;
  const hooks: ProjectToolsHooks = {async project() {return {root: process.cwd(), config: path.join(process.cwd(), 'espos.yaml'),
    name: 'test', profile: 'full', target: 'esp32s3', generated: false, libraries: [], lvgl: false, wifi: false};},
    async source() {return process.cwd();}, error() {}};
  return {tools: new Constructor(context, hooks), values};
}

async function fixture(t: TestContext): Promise<{root: string; source: string; input: string; lists: string}> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-project-tools-'));
  t.after(async () => {
    assert.equal(path.dirname(path.resolve(root)), path.resolve(os.tmpdir()));
    assert.match(path.basename(root), /^espos-project-tools-/);
    await fs.rm(root, {recursive: true, force: true});
  });
  const source = path.join(root, 'source'), keyboard = path.join(source, 'third_party', 'AdvancedKeyboard');
  const project = path.join(keyboard, 'tools', 'NgramTrie', 'NgramTrie.csproj');
  const lists = path.join(keyboard, 'tools', 'wordlists', 'offensive'), input = path.join(root, 'corpus.txt');
  await fs.mkdir(path.dirname(project), {recursive: true}); await fs.writeFile(project, '<Project/>');
  await fs.mkdir(lists, {recursive: true}); await fs.writeFile(input, 'Example corpus sentence.');
  return {root, source, input, lists};
}

const draft = {inputs: [], output: '', language: 'en', bytes: 65536, workers: 2};

test('trie filtering defaults on for new and legacy workspace state and persists an explicit opt-out', async () => {
  for (const saved of [undefined, draft, {...draft, removeOffensiveWords: true}]) {
    const {tools} = controller(saved); assert.equal(tools.snapshot().generation.removeOffensiveWords, true); tools.dispose();
  }
  const {tools, values} = controller(draft);
  await tools.dispatch({type: 'generation', ...draft, removeOffensiveWords: false});
  assert.equal(tools.snapshot().generation.removeOffensiveWords, false);
  const reopened = controller(values.get('projectTools.generation'));
  assert.equal(reopened.tools.snapshot().generation.removeOffensiveWords, false);
  await assert.rejects(tools.dispatch({type: 'generation', ...draft, removeOffensiveWords: 'false'}), /whether to remove/);
  await tools.dispatch({type: 'generation', ...draft});
  assert.equal(tools.snapshot().generation.removeOffensiveWords, true, 'Older clients retain the checked default.');
  tools.dispose(); reopened.tools.dispose();
});

test('trie generation passes the selected-language list, and opt-out works without any list', async t => {
  const f = await fixture(t), {tools, values} = controller(); t.after(() => tools.dispose());
  await fs.writeFile(path.join(f.lists, 'fr.txt'), 'candidate\n');
  const hooks = tools as unknown as {hooks: ProjectToolsHooks; runTask(name: string, executable: string, args: string[]): Promise<void>};
  hooks.hooks.source = async () => f.source;
  await tools.open('corpus');
  const calls: string[][] = [];
  hooks.runTask = async (_name, executable, args) => {
    assert.equal(executable, 'dotnet'); calls.push(args);
    const output = args[args.indexOf('--trie-output') + 1];
    const model = Buffer.alloc(20); model.write('NGTR'); model.writeUInt32LE(3, 4); model.writeUInt32LE(2, 8);
    await fs.writeFile(output, model);
  };
  await tools.dispatch({type: 'generate', ...draft, inputs: [f.input], output: path.join(f.root, 'filtered.ngtr'), language: 'fr'});
  assert.equal(calls[0][calls[0].indexOf('--offensive-wordlists') + 1], f.lists);
  assert.equal(calls[0][calls[0].indexOf('--language') + 1], 'fr');
  assert.equal(calls[0].includes('--keep-offensive-words'), false);
  assert.equal(tools.snapshot().generation.removeOffensiveWords, true);
  await tools.dispatch({type: 'generate', ...draft, inputs: [f.input], output: path.join(f.root, 'unfiltered.ngtr'), removeOffensiveWords: false});
  assert.equal(calls[1].includes('--keep-offensive-words'), true);
  assert.equal(calls[1].includes('--offensive-wordlists'), false);
  assert.equal((values.get('projectTools.generation') as {removeOffensiveWords: boolean}).removeOffensiveWords, false);
  await assert.rejects(tools.dispatch({type: 'generate', ...draft, inputs: [f.input], output: path.join(f.root, 'missing.ngtr')}), /offensive-word list for en is missing/);
  assert.equal(calls.length, 2, 'Missing enabled data must fail before launching generation.');
  assert.equal(await fs.stat(path.join(f.root, 'missing.ngtr')).then(() => true, () => false), false);
});

test('corpus webview renders the checked default and sends checkbox changes and submissions', () => {
  class Element {
    children: Element[] = []; id = ''; type = ''; value = ''; checked = false; disabled = false;
    classList = {toggle() {}};
    onchange?: () => void; onsubmit?: (event: {preventDefault(): void}) => void;
    constructor(readonly tag: string) {}
    append(...items: Element[]): void {this.children.push(...items);}
    replaceChildren(): void {this.children = [];}
  }
  const app = new Element('main'), messages: Record<string, unknown>[] = [];
  const all = (element: Element): Element[] => [element, ...element.children.flatMap(all)];
  let receive!: (event: {data: unknown}) => void;
  new Script(readFileSync(path.resolve(__dirname, '../../media/project-tools.js'), 'utf8')).runInNewContext({
    acquireVsCodeApi: () => ({postMessage: (message: Record<string, unknown>) => messages.push(message)}),
    document: {createElement: (tag: string) => new Element(tag), getElementById: (id: string) => id === 'app' ? app : all(app).find(element => element.id === id)},
    window: {addEventListener: (_name: string, callback: typeof receive) => {receive = callback;}}, HTMLInputElement: Element,
  });
  const state = {page: 'corpus', source: 'source', busy: false, libraries: [], tools: [], generation: draft};
  receive({data: {type: 'state', state}});
  const checkbox = all(app).find(element => element.id === 'remove-offensive-words')!;
  assert.equal(checkbox.type, 'checkbox'); assert.equal(checkbox.checked, true);
  checkbox.checked = false; checkbox.onchange!();
  assert.equal(messages.at(-1)?.type, 'generation'); assert.equal(messages.at(-1)?.removeOffensiveWords, false);
  all(app).find(element => element.tag === 'form')!.onsubmit!({preventDefault() {}});
  assert.equal(messages.at(-1)?.type, 'generate'); assert.equal(messages.at(-1)?.removeOffensiveWords, false);
  receive({data: {type: 'state', state: {...state, busy: true, generation: {...draft, removeOffensiveWords: false}}}});
  const restored = all(app).find(element => element.id === 'remove-offensive-words')!;
  assert.equal(restored.checked, false); assert.equal(restored.disabled, true);
});
