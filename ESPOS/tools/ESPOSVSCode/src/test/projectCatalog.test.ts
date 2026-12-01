import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {containedFiles, desktopToolPlan, discoverLibraries, discoverTestSuites, inspectTrie, toolProject} from '../projectCatalog';

async function fixture(t: TestContext): Promise<string> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-project-catalog-'));
  t.after(async () => {assert.equal(path.dirname(path.resolve(root)), path.resolve(os.tmpdir())); assert.match(path.basename(root), /^espos-project-catalog-/); await fs.rm(root, {recursive: true, force: true});});
  return root;
}
async function put(root: string, name: string, value = ''): Promise<string> {
  const file = path.join(root, name); await fs.mkdir(path.dirname(file), {recursive: true}); await fs.writeFile(file, value); return file;
}
function header(version: number, count: number, field: number): Buffer {const bytes = Buffer.alloc(16); bytes.write('NGTR'); bytes.writeUInt32LE(version, 4); bytes.writeUInt32LE(count, 8); bytes.writeUInt32LE(field, 12); return bytes;}
function v2(): Buffer {
  const records = [[2,7,2,0],[4,5,1,0],[0,5,0,97],[5,2,1,98],[0,5,0,97],[6,2,1,32],[0,2,0,99]];
  return Buffer.concat([header(2, records.length, 12), ...records.map(([first,mass,children,label]) => {const bytes = Buffer.alloc(12); bytes.writeUInt32LE(first); bytes.writeUInt32LE(mass,4); bytes.writeUInt16LE(children,8); bytes[10]=label; return bytes;})]);
}
function v3(): Buffer {return Buffer.concat([header(3,7,0),Buffer.from([0,4,0,2,97,1,5,98,2,97,1,5,32,2,99,1,2])]);}
function v4(): Buffer {return Buffer.concat([header(4,5,7),Buffer.from([0,16,0,8,1,97,1,5,3,98,32,99,1,2,1,97,1,5])]);}

test('NGTR v2/v3/v4 count combined paths once and report accurate byte budgets', () => {
  for (const data of [v2(),v3(),v4()]) {
    const result = inspectTrie(data, data.length);
    assert.equal(result.unigrams,1); assert.equal(result.bigrams,1); assert.equal(result.trigrams,0);
    assert.equal(result.bytes,data.length); assert.equal(result.withinBudget,true);
    assert.deepEqual(result.samples.map(sample => [sample.text,sample.order,sample.count]), [['a',1,'5'],['b c',2,'2']]);
    assert.equal(result.sha256.length,64);
    assert.equal(inspectTrie(data,20).withinBudget,false);
  }
});
test('NGTR inspector rejects malformed ranges, unreachable nodes, overflow and truncated records', () => {
  const range=v2(); range.writeUInt32LE(9999,16);
  const masses=v2(); masses.writeUInt32LE(1,20);
  const trailing=Buffer.concat([v3(),Buffer.from([0])]);
  const badVersion=v2(); badVersion.writeUInt32LE(999,4);
  const badRadix=v4(); badRadix.writeUInt32LE(8,12);
  const badReserved=v2(); badReserved[27]=1;
  for(const data of [range,masses,trailing,badVersion,badRadix,badReserved,v2().subarray(0,30),Buffer.alloc(20)]) {
    assert.throws(()=>inspectTrie(data),/NGTR|radix/i);
  }
  assert.throws(()=>inspectTrie(v2(),NaN),/budget/);
});
test('NGTR radix inspection preserves Unicode labels and distinguishes trigram terminals', () => {
  const unicode=Buffer.from('café','utf8');
  const record=Buffer.concat([Buffer.from([unicode.length]),unicode,Buffer.from([1,3])]);
  const image=Buffer.concat([header(4,4,2+2*unicode.length),Buffer.from([0,8,0,8]),record,record]);
  assert.deepEqual(inspectTrie(image).samples,[{text:'café',order:1,count:'3'}]);
  const trigram=Buffer.concat([header(4,4,8),Buffer.from([0,8,0,8,5,97,32,98,32,99,1,1,1,97,1,1])]);
  const result=inspectTrie(trigram);
  assert.equal(result.unigrams,0); assert.equal(result.bigrams,0); assert.equal(result.trigrams,1);
  assert.equal(result.samples[0].text,'a b c');
});
test('Library catalog uses canonical display names and excludes vendor/generated example trees', async t => {
  const root=await fixture(t);
  await put(root,'components/grasp/.espos-library.json',JSON.stringify({library:{display_name:'Grasp'}}));
  await put(root,'components/grasp/README.md','# Grasp\n\nManage bounded application memory.\n');
  await put(root,'components/grasp/docs/usage.md','# Usage');
  await put(root,'components/grasp/examples/native/main.cpp','int main() {}');
  await put(root,'components/grasp/examples/vendor/big.cpp','excluded');
  await put(root,'components/grasp/vendor/README.md','excluded');
  const libraries=await discoverLibraries(root);
  assert.equal(libraries.length,1); assert.equal(libraries[0].name,'Grasp');
  assert.equal(libraries[0].description,'Manage bounded application memory.');
  assert.deepEqual(libraries[0].examples.map(file=>file.name),['native/main.cpp']);
  assert.equal(libraries[0].docs.some(file=>file.name.startsWith('vendor/')),false);
});
test('Catalog file enumeration is bounded and refuses linked directories', async t => {
  const root=await fixture(t); await put(root,'examples/a.cpp'); await put(root,'examples/b.cpp');
  assert.equal((await containedFiles(path.join(root,'examples'),/\.cpp$/,4,1)).length,1);
  const external=path.join(root,'outside'); await put(external,'private.cpp');
  try {await fs.symlink(external,path.join(root,'examples/linked'),process.platform==='win32'?'junction':'dir');}
  catch(error){if((error as NodeJS.ErrnoException).code==='EPERM'){t.skip('Creating links needs unavailable Windows privileges.');return;}throw error;}
  assert.equal((await containedFiles(path.join(root,'examples'),/\.cpp$/)).some(file=>file.name.includes('linked')),false);
});
test('Desktop launch uses installed outputs with literal arguments and never invents CLI parameters', async t => {
  const root=await fixture(t);
  const executable=await put(root,'tools/KeyboardSimulator/bin/Release/net8.0-windows/KeyboardSimulator.exe');
  const plan=await desktopToolPlan(root,'keyboard',undefined,'win32');
  assert.equal(plan.executable,executable); assert.deepEqual(plan.args,[]); assert.equal(plan.build,undefined);
  assert.equal(plan.cwd,path.dirname(executable));
  await assert.rejects(desktopToolPlan(root,'keyboard',path.join(root,'missing.exe'),'win32'),/existing absolute/);
  await assert.rejects(desktopToolPlan(root,'keyboard','relative.exe','win32'),/existing absolute/);
});
test('Desktop launch builds only on request when a pinned source project has no binary', async t => {
  const root=await fixture(t); const project=await put(root,'third_party/AdvancedKeyboard/tools/CorpusWorkbench/CorpusWorkbench.csproj');
  assert.equal(await toolProject(root,'CorpusWorkbench'),project);
  const plan=await desktopToolPlan(root,'workbench',undefined,'win32',path.join(root,'empty-local-app-data'));
  assert.deepEqual(plan.build?.args,['build',project,'-c','Release','--nologo']);
  assert.deepEqual(plan.args,['run','--no-build','--project',project,'-c','Release']);
  await assert.rejects(desktopToolPlan(root,'workbench',undefined,'linux'),/require Windows/);
  await assert.rejects(toolProject(root,'../outside'),/Invalid/);
});

test('Installed Corpus Workbench launches without a source build or .NET SDK', async t => {
  const root = await fixture(t), localData = path.join(root, 'local-app-data');
  const installed = await put(localData, 'Programs/CorpusWorkbench/CorpusWorkbench.exe');
  const plan = await desktopToolPlan(root, 'workbench', undefined, 'win32', localData);
  assert.equal(plan.executable, installed); assert.deepEqual(plan.args, []);
  assert.equal(plan.cwd, path.dirname(installed)); assert.equal(plan.build, undefined);
  const override = await put(root, 'custom/CorpusWorkbench.exe');
  assert.equal((await desktopToolPlan(root, 'workbench', override, 'win32', localData)).executable, override);
});
test('Test discovery reuses library metadata and excludes firmware, uploads and duplicate native sources', async t => {
  const root=await fixture(t); const python=path.join(root,'SDK & Python/python.exe');
  await put(root,'components/grasp/tools/test_library.py');
  await put(root,'components/grasp/.espos-library.json',JSON.stringify({test_suites:[{package:'tests/native',source:'ESPOS/tests/grasp'}]}));
  await put(root,'components/grasp/tests/native/CMakeLists.txt','project(GraspTests)\nenable_testing()');
  await put(root,'tests/grasp/CMakeLists.txt','project(GraspTests)\nenable_testing()');
  await put(root,'tests/diagnostics/CMakeLists.txt','project(Diagnostics)\nenable_testing()');
  await put(root,'tests/firmware/CMakeLists.txt','enable_testing()\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)');
  await put(root,'tests/python/test_config.py');
  const suites=await discoverTestSuites(root,python);
  assert.equal(suites.filter(suite=>suite.kind==='library').length,1);
  const library=suites.find(suite=>suite.kind==='library')!;
  assert.equal(library.commands[0].executable,python); assert.ok(library.commands[0].args.includes('--espos-root'));
  assert.equal(suites.some(suite=>suite.id==='native:tests/grasp'),false);
  assert.equal(suites.some(suite=>suite.id.includes('firmware')),false);
  assert.ok(suites.some(suite=>suite.kind==='python'));
  assert.equal(suites.find(suite=>suite.id==='native:tests/diagnostics')?.commands.length,3);
});
test('Configured CTest discovery binds exact test names and never schedules hardware/QEMU tests', async t => {
  const root=await fixture(t);
  await put(root,'build/native/CTestTestfile.cmake','add_test([=[model.test+one]=] "native.exe")\nadd_test(flash_board "flash.exe")\nadd_test(qemu_smoke "run.py")');
  // Any inventory containing an upload command is deliberately excluded.
  let suites=await discoverTestSuites(root,'python');
  assert.equal(suites.filter(suite=>suite.id.startsWith('ctest:')).length,0);
  await put(root,'build/native/CTestTestfile.cmake','add_test([=[model.test+one]=] "native.exe")\nadd_test(qemu_smoke "run.py")');
  suites=await discoverTestSuites(root,'python');
  const suite=suites.find(suite=>suite.id.includes('model.test+one'))!;
  assert.ok(suite); assert.ok(suite.commands[0].args.includes('^model\\.test\\+one$'));
  assert.equal(suites.some(suite=>suite.name.includes('qemu')),false);
});
