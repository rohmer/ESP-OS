import assert from 'node:assert/strict';
import * as http from 'node:http';
import * as net from 'node:net';
import type {DeviceWorkbench} from '../../deviceWorkbench';

async function until(check: () => boolean, message: string): Promise<void> {
  const deadline = Date.now() + 15000;
  while (!check()) {
    if (Date.now() > deadline) {throw new Error(message);}
    await new Promise(resolve => setTimeout(resolve, 50));
  }
}
/** The real webview/client operate against this one owned loopback fixture.
 * No device, local serial port, multicast service or update server is used.
 */
export async function runDeviceChecks(api: {deviceWorkbench: DeviceWorkbench}, _workspace: string): Promise<void> {
  const token = 'mock-device-secret-token-0123456789abcdef';
  const id = '18446744073709551615';
  let requests = 0, handlerError: unknown;
  let saved: unknown, cron: unknown;
  const sockets = new Set<net.Socket>();
  const server = http.createServer((request, response) => {
    void (async () => {
      requests++;
      assert.equal(request.headers.authorization, `Bearer ${token}`);
      const url = new URL(request.url ?? '/', 'http://fixture');
      const json = (value: unknown): void => {response.writeHead(200, {'Content-Type': 'application/json'}); response.end(JSON.stringify(value));};
      const chunks: Buffer[] = []; for await (const chunk of request) {chunks.push(Buffer.from(chunk));}
      const text = Buffer.concat(chunks).toString('utf8');
      if (url.pathname === '/api/status') {
        json({uptime_ms: 1000 + requests * 100, free_heap: 200000 - requests, free_psram: 8000000, application_ready: true,
          reset_reason: 1, outbox_pending: 2, outbox_acknowledged: 9, echo: token, ota: {state: 1, result: 0, bytes: 0, total: 0}});
      } else if (url.pathname === '/api/settings' && request.method === 'GET') {
        assert.equal(url.searchParams.get('key'), 'app'); json({mode: 'fixture'});
      } else if (url.pathname === '/api/settings' && request.method === 'PUT') {
        assert.equal(url.searchParams.get('key'), 'app'); saved = JSON.parse(text); json({saved: true});
      } else if (url.pathname === '/api/scheduler' && request.method === 'GET') {
        json({tasks: [{id: '2', name: 'worker', state: 'running', core: 0, priority: 3, stack_bytes: 4096, executions: '7'}],
          jobs: [{id, name: 'sample', state: 'scheduled', runs: '11', skipped_runs: '0', next_due_us: '123000', schedule: {kind: 'interval', every: '2', interval_us: '2000000'}}], truncated: false});
      } else if (url.pathname === '/api/scheduler' && request.method === 'POST') {
        cron = JSON.parse(text); json({ok: true});
      } else if (url.pathname === '/api/files/list') {
        assert.equal(url.searchParams.get('path'), '');
        json({entries: [{name: 'assets', path: 'assets', directory: true, size: 0}, {name: 'example.txt', path: 'example.txt', directory: false, size: 3}], truncated: false});
      } else {response.writeHead(404); response.end('{}');}
    })().catch(error => {handlerError = error; if (!response.headersSent) {response.writeHead(500);} response.end('{}');});
  });
  server.on('connection', socket => {sockets.add(socket); socket.once('close', () => sockets.delete(socket));});
  await new Promise<void>(resolve => server.listen(0, '127.0.0.1', resolve));
  const address = server.address(); assert.ok(address && typeof address !== 'string');
  const endpoint = `http://127.0.0.1:${address.port}`;
  const workbench = api.deviceWorkbench;
  try {
    workbench.disconnect();
    await workbench.open('health');
    await until(() => workbench.report()?.section === 'health', 'Device Workbench did not render.');
    assert.ok((workbench.report()?.controls ?? 0) >= 15);
    assert.equal(requests, 0, 'Opening the pane must not contact devices automatically.');
    assert.equal(workbench.snapshot().connected, false);
    await workbench.connect(endpoint, token);
    await until(() => workbench.report()?.connected === true, 'Connected device state did not render.');
    assert.equal(workbench.snapshot().health?.application_ready, true);
    assert.equal(workbench.snapshot().history.length, 1);
    assert.equal(JSON.stringify(workbench.snapshot()).includes(token), false, 'Tokens must never enter webview state, even if reflected by a peer.');
    for (const section of ['health', 'settings', 'ota', 'scheduler', 'files', 'crash']) {
      await workbench.dispatch({type: 'section', section});
      await until(() => workbench.report()?.section === section, `Device ${section} tab did not render.`);
    }
    await workbench.dispatch({type: 'loadSettings', key: 'app'});
    assert.equal(JSON.parse(workbench.snapshot().settings.text).mode, 'fixture');
    await workbench.dispatch({type: 'saveSettings', key: 'app', text: '{"mode":"updated"}'});
    assert.deepEqual(saved, {mode: 'updated'});
    await workbench.dispatch({type: 'scheduler'});
    assert.equal(workbench.snapshot().scheduler?.jobs[0].id, id);
    await workbench.dispatch({type: 'cron', id, action: 'pause'});
    assert.deepEqual(cron, {kind: 'cron', id, action: 'pause'});
    await workbench.dispatch({type: 'listFiles', path: ''});
    assert.equal(workbench.snapshot().files?.entries.length, 2);
    await assert.rejects(workbench.dispatch({type: 'listFiles', path: '../escape'}), /segments/);
    await workbench.dispatch({type: 'startPolling'});
    await until(() => workbench.snapshot().history.length >= 2, 'Live polling did not collect another bounded sample.');
    await workbench.dispatch({type: 'stopPolling'});
    assert.equal(workbench.snapshot().polling, false);
    assert.equal(JSON.stringify(workbench.snapshot()).includes(token), false);
    assert.equal(JSON.stringify(workbench.report()).includes(token), false);
    assert.equal(handlerError, undefined);
    await workbench.dispatch({type: 'disconnect'});
    assert.equal(workbench.snapshot().connected, false);
    await assert.rejects(workbench.dispatch({type: 'refreshHealth'}), /Connect/);
  } finally {
    workbench.disconnect();
    await workbench.dispatch({type: 'forgetToken', endpoint}).catch(() => undefined);
    for (const socket of sockets) {socket.destroy();}
    await new Promise<void>(resolve => server.close(() => resolve()));
  }
}
