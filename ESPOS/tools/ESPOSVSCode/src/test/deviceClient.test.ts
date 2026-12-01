import assert from 'node:assert/strict';
import * as http from 'node:http';
import * as https from 'node:https';
import * as net from 'node:net';
import test, {TestContext} from 'node:test';
import {DeviceClient, DeviceHttpError, deviceEndpoint, deviceFilePath, deviceTransferLimit, mdnsDevices, mdnsRecords} from '../deviceClient';
import {deviceTestCertificate, deviceTestKey} from './deviceTlsFixture';

const token = 'test-device-token-0123456789abcdef';
async function fixture(t: TestContext, handler: http.RequestListener): Promise<{client: DeviceClient; endpoint: string; server: http.Server}> {
  const sockets = new Set<net.Socket>();
  const server = http.createServer(handler);
  server.on('connection', socket => {sockets.add(socket); socket.once('close', () => sockets.delete(socket));});
  await new Promise<void>(resolve => server.listen(0, '127.0.0.1', resolve));
  const address = server.address(); assert.ok(address && typeof address !== 'string');
  const endpoint = `http://127.0.0.1:${address.port}`;
  const client = new DeviceClient({endpoint, token, timeoutMs: 500});
  t.after(async () => {client.close(); for (const socket of sockets) {socket.destroy();} await new Promise<void>(resolve => server.close(() => resolve()));});
  return {client, endpoint, server};
}
async function body(request: http.IncomingMessage): Promise<Buffer> {const chunks: Buffer[] = []; for await (const chunk of request) {chunks.push(Buffer.from(chunk));} return Buffer.concat(chunks);}
function json(response: http.ServerResponse, value: unknown, status = 200): void {response.writeHead(status, {'Content-Type': 'application/json'}); response.end(JSON.stringify(value));}

test('device endpoints reject credentials, route injection and invalid schemes', () => {
  assert.equal(deviceEndpoint('http://espos.local:80/'), 'http://espos.local');
  assert.equal(deviceEndpoint('https://[::1]:8443/'), 'https://[::1]:8443');
  for (const value of ['https://user:password@espos.local', 'file:///secret', 'http://host/path', 'https://host/?token=x', 'http://host/#fragment', 'http://host/\n', '', null]) {
    assert.throws(() => deviceEndpoint(value), /address|origin/);
  }
  assert.throws(() => new DeviceClient({endpoint: 'http://host', token: 'short'}), /32–96/);
});

test('device file paths are relative UTF-8 bounded paths and preserve literal names', () => {
  assert.equal(deviceFilePath('assets/hello #é.txt'), 'assets/hello #é.txt');
  assert.equal(deviceFilePath('', true), '');
  for (const value of ['', '../file', 'assets/../file', '/root/file', 'C:/file', 'a\\b', 'a//b', 'a/./b', 'file\0', 'é'.repeat(96)]) {
    assert.throws(() => deviceFilePath(value), /relative|segments/);
  }
});

test('device status sends origin-scoped bearer credentials without following redirects', async t => {
  let requests = 0;
  const {client} = await fixture(t, (request, response) => {
    requests++; assert.equal(request.headers.authorization, `Bearer ${token}`);
    assert.equal(request.url, '/api/status');
    response.writeHead(302, {Location: 'http://127.0.0.1:9/steal'}); response.end(token);
  });
  await assert.rejects(client.status(), error => error instanceof DeviceHttpError && error.status === 302 && !error.message.includes(token));
  assert.equal(requests, 1);
  await assert.rejects(client.request('//other.invalid/api/status'), /Invalid device API/);
});

test('successful public JSON is bounded and never reflects the administration token', async t => {
  const {client} = await fixture(t, (_request, response) => json(response, {free_heap: 1234, metadata: `echo ${token}`, nested: [token]}));
  const result = await client.status();
  assert.equal(result.free_heap, 1234);
  assert.equal(result.metadata, 'echo [redacted]');
  assert.equal(JSON.stringify(result).includes(token), false);
});

test('device errors do not copy secret response bodies into logs', async t => {
  const {client} = await fixture(t, (_request, response) => json(response, {error: token, password: 'do-not-log'}, 401));
  await assert.rejects(client.status(), error => error instanceof DeviceHttpError && /Authentication/.test(error.message) && !error.message.includes('do-not-log') && !error.message.includes(token));
});

test('HTTPS verifies certificates and accepts an explicitly trusted device CA', async t => {
  let requests = 0;
  const server = https.createServer({cert: deviceTestCertificate, key: deviceTestKey}, (_request, response) => {requests++; json(response, {free_heap: 42});});
  await new Promise<void>(resolve => server.listen(0, '127.0.0.1', resolve));
  const address = server.address(); assert.ok(address && typeof address !== 'string');
  const endpoint = `https://127.0.0.1:${address.port}`;
  const untrusted = new DeviceClient({endpoint, token});
  const trusted = new DeviceClient({endpoint, token, ca: Buffer.from(deviceTestCertificate)});
  t.after(async () => {untrusted.close(); trusted.close(); await new Promise<void>(resolve => server.close(() => resolve()));});
  await assert.rejects(untrusted.status(), /TLS verification failed/);
  assert.equal(requests, 0);
  assert.equal((await trusted.status()).free_heap, 42);
  assert.equal(requests, 1);
});

test('public settings and write-only Wi-Fi/MQTT credentials use their defined namespaces', async t => {
  const received: {url?: string; method?: string; body: unknown}[] = [];
  const {client} = await fixture(t, (request, response) => {void body(request).then(value => {received.push({url: request.url, method: request.method, body: value.length ? JSON.parse(value.toString()) : null}); json(response, request.method === 'GET' ? {theme: 'blue'} : {saved: true});});});
  assert.deepEqual(await client.settings('app'), {theme: 'blue'});
  await client.saveSettings('app', {theme: 'green'});
  await client.saveSettings('wifi', {ssid: 'Example', password: 'test'}, true);
  await client.saveSettings('mqtt_auth', {username: 'test', password: 'test'}, true);
  assert.equal(received[0].url, '/api/settings?key=app');
  assert.equal(received[1].method, 'PUT'); assert.equal(received[1].url, '/api/settings?key=app&schema=1');
  assert.equal(received[2].url, '/api/settings?key=wifi&schema=1&secret=1');
  assert.equal(received[3].url, '/api/settings?key=mqtt_auth&schema=1&secret=1');
  assert.throws(() => client.settings('wifi'), /Secret/);
  assert.throws(() => client.saveSettings('wifi', {password: 'test'}), /write-only/);
  assert.throws(() => client.saveSettings('app', {value: 'x'.repeat(2048)}), /2048/);
});

test('file listing validates entries and transfers use literal encoded relative paths', async t => {
  const seen: string[] = [];
  const file = 'assets/a #é.txt';
  const {client} = await fixture(t, (request, response) => {
    seen.push(`${request.method} ${request.url}`);
    if (request.url?.startsWith('/api/files/list')) {json(response, {entries: [{name: 'a #é.txt', path: file, directory: false, size: 3}], truncated: false});}
    else if (request.method === 'GET') {response.end('abc');}
    else {void body(request).then(value => {if (request.method === 'PUT') {assert.equal(value.toString(), 'new');} json(response, {saved: true});});}
  });
  assert.equal((await client.files('assets')).entries[0].path, file);
  assert.equal((await client.download(file)).toString(), 'abc');
  await client.upload(file, Buffer.from('new')); await client.removeFile(file);
  assert.ok(seen.includes(`GET /api/files?path=${encodeURIComponent(file)}`));
  assert.ok(seen.includes(`PUT /api/files?path=${encodeURIComponent(file)}`));
  assert.ok(seen.includes(`DELETE /api/files?path=${encodeURIComponent(file)}`));
  await assert.rejects(client.upload(file, Buffer.alloc(deviceTransferLimit + 1)), /64 KiB/);
});

test('unsafe file entries from an untrusted peer cannot escape device root', async t => {
  const {client} = await fixture(t, (_request, response) => json(response, {entries: [{name: 'secret', path: '../secret', directory: false, size: 1}]}));
  await assert.rejects(client.files(''), /segments/);
});

test('scheduler keeps uint64 identifiers exact and validates actions', async t => {
  const id = '18446744073709551615'; let command: unknown;
  const {client} = await fixture(t, (request, response) => {
    if (request.method === 'GET') {json(response, {tasks: [], jobs: [{id, name: 'job'}], truncated: false});}
    else {void body(request).then(value => {command = JSON.parse(value.toString()); json(response, {ok: true});});}
  });
  assert.equal((await client.scheduler()).jobs[0].id, id);
  await client.cron(id, 'pause');
  assert.deepEqual(command, {kind: 'cron', id, action: 'pause'});
  assert.throws(() => client.cron('18446744073709551616', 'stop'), /valid cron/);
  assert.throws(() => client.cron('1', '__proto__'), /valid cron/);
});

test('OTA and reboot are explicit requests and OTA rejects embedded credentials', async t => {
  const seen: string[] = [];
  const {client} = await fixture(t, (request, response) => {void body(request).then(value => {seen.push(`${request.method} ${request.url} ${value}`); json(response, {accepted: true}, 202);});});
  assert.throws(() => client.update('http://updates.invalid/image.bin'), /HTTPS/);
  assert.throws(() => client.update('https://user:pass@updates.invalid/image.bin'), /credentials/);
  await client.update('https://updates.invalid/image.bin'); await client.update(''); await client.reboot();
  assert.deepEqual(seen, ['POST /api/update https://updates.invalid/image.bin', 'POST /api/update ', 'POST /api/reboot ']);
});

test('binary response and upload limits are enforced without trusting Content-Length', async t => {
  const {client} = await fixture(t, (_request, response) => {response.write(Buffer.alloc(40000)); response.end(Buffer.alloc(40000));});
  await assert.rejects(client.crash(), /transfer limit/);
});

test('request deadline cancels slow streaming and close cancels in-flight operations', async t => {
  const {endpoint, client} = await fixture(t, (_request, response) => {response.writeHead(200); response.write('{'); const timer = setInterval(() => response.write(' '), 10); response.once('close', () => clearInterval(timer));});
  const short = new DeviceClient({endpoint, token, timeoutMs: 80}); t.after(() => short.close());
  await assert.rejects(short.status(), /timed out/);
  const pending = client.status(); setTimeout(() => client.close(), 20);
  await assert.rejects(pending, /disconnected/);
  await assert.rejects(client.status(), /Connect/);
});

test('AbortSignal cancels a pending request and malformed/deep JSON is rejected', async t => {
  const {client} = await fixture(t, (request, response) => {if (request.url?.includes('deep')) {response.end('{"data":' + '['.repeat(70) + '0' + ']'.repeat(70) + '}');} else {response.writeHead(200); response.write('{');}});
  const controller = new AbortController(); const pending = client.request('/api/status', {signal: controller.signal}); controller.abort();
  await assert.rejects(pending, /cancelled/);
  await assert.rejects(client.json('/api/deep'), /invalid JSON/);
});

function dnsName(value: string): Buffer {return Buffer.concat([...value.split('.').flatMap(label => [Buffer.from([Buffer.byteLength(label)]), Buffer.from(label)]), Buffer.from([0])]);}
function dnsRecord(name: string, type: number, data: Buffer): Buffer {const header = Buffer.alloc(10); header.writeUInt16BE(type); header.writeUInt16BE(1, 2); header.writeUInt32BE(60, 4); header.writeUInt16BE(data.length, 8); return Buffer.concat([dnsName(name), header, data]);}
test('bounded DNS-SD discovery parses service names, SRV ports and addresses without contacting services', () => {
  const srv = Buffer.alloc(6); srv.writeUInt16BE(8443, 4);
  const records = [dnsRecord('_https._tcp.local', 12, dnsName('ESP-OS._https._tcp.local')),
    dnsRecord('ESP-OS._https._tcp.local', 33, Buffer.concat([srv, dnsName('espos.local')])), dnsRecord('espos.local', 1, Buffer.from([192, 168, 1, 42]))];
  const header = Buffer.alloc(12); header.writeUInt16BE(records.length, 6);
  const result = mdnsDevices(mdnsRecords(Buffer.concat([header, ...records])));
  assert.deepEqual(result, [{name: 'ESP-OS', endpoint: 'https://espos.local:8443', host: 'espos.local', addresses: ['192.168.1.42'], service: 'https'}]);
  assert.deepEqual(mdnsRecords(Buffer.from([0, 1])), []);
  const cyclic = Buffer.alloc(24); cyclic.writeUInt16BE(1, 6); cyclic[12] = 0xc0; cyclic[13] = 12;
  assert.deepEqual(mdnsRecords(cyclic), []);
  assert.deepEqual(mdnsRecords(Buffer.concat([header, ...records]).subarray(0, 30)), []);
});
