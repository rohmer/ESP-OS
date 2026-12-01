import assert from 'node:assert/strict';
import test from 'node:test';
import {captureProcess} from '../processCapture';

const plan = (script: string) => ({executable: process.execPath, args: ['-e', script], cwd: process.cwd()});
test('captured inspection preserves Unicode and reports failed commands', async () => {
  assert.equal(await captureProcess(plan('process.stdout.write("café Ελληνικά")')), 'café Ελληνικά');
  await assert.rejects(captureProcess(plan('process.stderr.write("invalid dump");process.exitCode=2')), /invalid dump/);
});
test('inspection output limits stop the owned producer', async () => {
  await assert.rejects(captureProcess(plan('process.stdout.write("x".repeat(100000));setInterval(()=>{},1000)'), undefined, {maxBytes: 128}), /size limit/);
});
test('inspection timeout terminates even a process that ignores SIGTERM', async () => {
  const started = Date.now();
  await assert.rejects(captureProcess(plan('process.on("SIGTERM",()=>{});setInterval(()=>{},1000)'), undefined, {timeoutMs: 100}), /timed out/);
  assert.ok(Date.now() - started < 7000);
  const abort = new AbortController(); abort.abort();
  await assert.rejects(captureProcess(plan('throw new Error("must not start")'), abort.signal), /cancelled/);
});
