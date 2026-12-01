import * as http from 'node:http';
import * as https from 'node:https';
import * as dgram from 'node:dgram';
import {isIP} from 'node:net';

export const deviceTransferLimit = 64 * 1024;
export interface DeviceConnection {endpoint: string; token: string; ca?: Buffer; timeoutMs?: number;}
export interface DeviceFile {name: string; path: string; directory: boolean; size: number;}
export interface DeviceFiles {entries: DeviceFile[]; truncated?: boolean;}
export interface DeviceScheduler {tasks: Record<string, unknown>[]; jobs: Record<string, unknown>[]; truncated?: boolean;}
export interface DiscoveredDevice {name: string; endpoint: string; host: string; addresses: string[]; service: string;}

export function deviceEndpoint(value: unknown): string {
  if (typeof value !== 'string' || value.length > 2048 || /[\x00-\x20\x7f]/.test(value)) {throw new Error('Enter an HTTP or HTTPS device address without spaces.');}
  let url: URL;
  try {url = new URL(value);} catch {throw new Error('Enter a complete device address, such as https://espos.local.');}
  if (!['http:', 'https:'].includes(url.protocol) || !url.hostname || url.username || url.password || url.search || url.hash || url.pathname !== '/') {
    throw new Error('The device address must be an HTTP or HTTPS origin without credentials, a path, query or fragment.');
  }
  return url.origin;
}
export function deviceFilePath(value: unknown, allowRoot = false): string {
  if (typeof value !== 'string' || Buffer.byteLength(value, 'utf8') > 191 || /[\\:\x00-\x1f\x7f]/.test(value) || value.startsWith('/')) {
    throw new Error('Use a relative device file path of at most 191 UTF-8 bytes.');
  }
  if (allowRoot && !value) {return '';}
  if (!value || value.split('/').some(part => !part || part === '.' || part === '..')) {throw new Error('Device file paths cannot contain empty, . or .. segments.');}
  return value;
}
export class DeviceHttpError extends Error {
  constructor(readonly status: number) {
    const detail = status === 401 || status === 403 ? 'Authentication was rejected. Check the saved device token.' :
      status === 400 ? 'The device rejected the request parameters or payload.' :
      status === 404 ? 'The item or API was not found. Check that this firmware includes the requested service.' :
      status === 413 ? 'The device transfer limit was exceeded.' :
      status === 409 ? 'The device rejected this action in its current state.' :
      status === 503 ? 'The requested device service is unavailable or not enabled.' : 'The device request failed.';
    super(`${detail} (HTTP ${status})`); this.name = 'DeviceHttpError';
  }
}
function publicJson(value: unknown, token: string, depth = 0, count = {value: 0}): unknown {
  if (depth > 64 || ++count.value > 16384) {throw new Error('The device JSON exceeds the supported nesting or item limit.');}
  if (typeof value === 'string') {return value.split(token).join('[redacted]');}
  if (Array.isArray(value)) {for (let index = 0; index < value.length; index++) {value[index] = publicJson(value[index], token, depth + 1, count);}}
  else if (value && typeof value === 'object') {
    const record = value as Record<string, unknown>;
    for (const key of Object.keys(record)) {if (key.includes(token)) {throw new Error('Invalid public device response.');} record[key] = publicJson(record[key], token, depth + 1, count);}
  }
  return value;
}
/** Bounded authenticated requests. Redirects are never followed and credentials
 * never appear in errors or logs. TLS verification is always enabled.
 */
export class DeviceClient {
  readonly endpoint: string;
  private readonly token: string;
  private readonly timeout: number;
  private readonly pending = new Set<http.ClientRequest>();
  private closed = false;
  constructor(private readonly connection: DeviceConnection) {
    this.endpoint = deviceEndpoint(connection.endpoint);
    if (typeof connection.token !== 'string' || !/^[\x21-\x7e]{32,96}$/.test(connection.token)) {throw new Error('The administration token must contain 32–96 visible ASCII characters.');}
    this.token = connection.token;
    this.timeout = connection.timeoutMs ?? 8000;
    if (!Number.isInteger(this.timeout) || this.timeout < 10 || this.timeout > 120000) {throw new Error('Device request timeout is invalid.');}
  }
  close(): void {
    this.closed = true;
    for (const request of this.pending) {request.destroy(new Error('Device disconnected.'));}
    this.pending.clear();
  }
  async request(route: string, options: {method?: string; body?: Buffer | string; contentType?: string; limit?: number; signal?: AbortSignal} = {}): Promise<Buffer> {
    if (this.closed) {throw new Error('Connect to the device before making a request.');}
    if (!/^\/api\/[a-z]+(?:\/[a-z]+)?(?:\?[^\x00-\x20#]*)?$/.test(route)) {throw new Error('Invalid device API route.');}
    const url = new URL(route, this.endpoint);
    if (url.origin !== this.endpoint) {throw new Error('Device requests must remain on the selected origin.');}
    const body = options.body === undefined ? undefined : Buffer.isBuffer(options.body) ? options.body : Buffer.from(options.body);
    if (body && body.length > deviceTransferLimit) {throw new Error('Device uploads cannot exceed 64 KiB.');}
    const limit = options.limit ?? 256 * 1024;
    if (!Number.isInteger(limit) || limit < 0 || limit > 1024 * 1024) {throw new Error('Invalid response limit.');}
    if (options.signal?.aborted) {throw new Error('Device request cancelled.');}
    return new Promise<Buffer>((resolve, reject) => {
      let done = false;
      const finish = (error?: Error, data?: Buffer): void => {
        if (done) {return;} done = true;
        this.pending.delete(request);
        options.signal?.removeEventListener('abort', abort);
        if (error) {reject(error);} else {resolve(data ?? Buffer.alloc(0));}
      };
      const headers: Record<string, string | number> = {Authorization: `Bearer ${this.token}`, Accept: 'application/json, application/octet-stream', Connection: 'close'};
      if (body !== undefined) {headers['Content-Length'] = body.length; headers['Content-Type'] = options.contentType ?? 'application/json';}
      const request = (url.protocol === 'https:' ? https : http).request(url, {
        method: options.method ?? 'GET', headers, ca: this.connection.ca, rejectUnauthorized: true,
      }, response => {
        const status = response.statusCode ?? 0;
        if (status < 200 || status >= 300) {response.resume(); finish(new DeviceHttpError(status)); return;}
        const size = Number(response.headers['content-length']);
        if (Number.isFinite(size) && size > limit) {finish(new Error('Device response exceeds the bounded transfer limit.')); response.destroy(); return;}
        const chunks: Buffer[] = []; let length = 0;
        response.on('data', (chunk: Buffer) => {
          length += chunk.length;
          if (length > limit) {finish(new Error('Device response exceeds the bounded transfer limit.')); response.destroy();}
          else {chunks.push(chunk);}
        });
        response.once('end', () => finish(undefined, Buffer.concat(chunks, length)));
        response.once('aborted', () => finish(new Error('The device closed an incomplete response.')));
        response.once('error', () => finish(new Error('The device response could not be read.')));
      });
      const abort = (): void => {request.destroy(new Error('Device request cancelled.'));};
      this.pending.add(request);
      options.signal?.addEventListener('abort', abort, {once: true});
      if (options.signal?.aborted) {abort();}
      request.setTimeout(this.timeout, () => request.destroy(new Error('Device request timed out.')));
      const deadline = setTimeout(() => request.destroy(new Error('Device request timed out.')), this.timeout);
      request.once('close', () => clearTimeout(deadline));
      request.once('error', error => {
        const code = (error as NodeJS.ErrnoException).code;
        const known = ['Device disconnected.', 'Device request cancelled.', 'Device request timed out.'].includes(error.message);
        finish(new Error(known ? error.message : code && /CERT|TLS|SSL/.test(code) ? 'TLS verification failed. Choose the correct device CA certificate; verification cannot be disabled.' : 'Could not connect to the device. Check its address, network and HTTP service.'));
      });
      if (body !== undefined) {request.write(body);} request.end();
    });
  }
  async json(route: string, options: {method?: string; body?: unknown; signal?: AbortSignal} = {}): Promise<Record<string, unknown>> {
    const data = await this.request(route, {...options, body: options.body === undefined ? undefined : JSON.stringify(options.body)});
    try {const result: unknown = publicJson(JSON.parse(data.toString('utf8')), this.token); if (!result || typeof result !== 'object' || Array.isArray(result)) {throw new Error();} return result as Record<string, unknown>;}
    catch {throw new Error('The device returned an invalid JSON object.');}
  }
  status(): Promise<Record<string, unknown>> {return this.json('/api/status');}
  settings(key: string): Promise<Record<string, unknown>> {
    if (!/^[A-Za-z0-9_-]{1,31}$/.test(key) || ['wifi', 'mqtt_auth'].includes(key)) {throw new Error('Select a public settings key. Secret settings cannot be read.');}
    return this.json(`/api/settings?key=${encodeURIComponent(key)}`);
  }
  saveSettings(key: string, value: unknown, secret = false): Promise<Record<string, unknown>> {
    if (!/^[A-Za-z0-9_-]{1,31}$/.test(key)) {throw new Error('Invalid settings key.');}
    if (['wifi', 'mqtt_auth'].includes(key) !== secret) {throw new Error('Wi-Fi and MQTT credentials must use the write-only secret namespace.');}
    const body = JSON.stringify(value);
    if (!body || Buffer.byteLength(body) > 2048) {throw new Error('Runtime settings JSON cannot exceed 2048 UTF-8 bytes.');}
    return this.json(`/api/settings?key=${encodeURIComponent(key)}&schema=1${secret ? '&secret=1' : ''}`, {method: 'PUT', body: value});
  }
  async files(path: string): Promise<DeviceFiles> {
    const result = await this.json(`/api/files/list?path=${encodeURIComponent(deviceFilePath(path, true))}`);
    if (!Array.isArray(result.entries) || result.entries.length > 256) {throw new Error('The device returned an invalid file listing.');}
    const entries = result.entries.map(raw => {
      const entry = raw as Record<string, unknown>;
      if (!entry || typeof entry.name !== 'string' || typeof entry.directory !== 'boolean' || typeof entry.size !== 'number' || !Number.isSafeInteger(entry.size) || entry.size < 0) {throw new Error('The device returned an invalid file entry.');}
      const itemPath = deviceFilePath(entry.path);
      if (entry.name.includes('/') || entry.name !== itemPath.split('/').at(-1)) {throw new Error('The device returned an unsafe file entry.');}
      return {name: entry.name, path: itemPath, directory: entry.directory, size: entry.size};
    });
    return {entries, truncated: result.truncated === true};
  }
  download(path: string): Promise<Buffer> {return this.request(`/api/files?path=${encodeURIComponent(deviceFilePath(path))}`, {limit: deviceTransferLimit});}
  upload(path: string, body: Buffer): Promise<Record<string, unknown>> {
    return this.request(`/api/files?path=${encodeURIComponent(deviceFilePath(path))}`, {method: 'PUT', body, contentType: 'application/octet-stream'}).then(data => {
      try {return JSON.parse(data.toString('utf8'));} catch {throw new Error('The device returned an invalid upload result.');}
    });
  }
  removeFile(path: string): Promise<Record<string, unknown>> {return this.json(`/api/files?path=${encodeURIComponent(deviceFilePath(path))}`, {method: 'DELETE'});}
  async scheduler(): Promise<DeviceScheduler> {
    const result = await this.json('/api/scheduler');
    if (!Array.isArray(result.tasks) || !Array.isArray(result.jobs) || result.tasks.length > 256 || result.jobs.length > 256) {throw new Error('The device returned an invalid scheduler snapshot.');}
    return {tasks: result.tasks, jobs: result.jobs, truncated: result.truncated === true};
  }
  cron(id: unknown, action: unknown): Promise<Record<string, unknown>> {
    if (typeof id !== 'string' || !/^[1-9][0-9]{0,19}$/.test(id) || BigInt(id) > 18446744073709551615n || !['pause', 'resume', 'stop'].includes(String(action))) {throw new Error('Choose a valid cron job and action.');}
    return this.json('/api/scheduler', {method: 'POST', body: {kind: 'cron', id, action}});
  }
  update(value: string): Promise<Buffer> {
    if (value === '') {return this.request('/api/update', {method: 'POST', body: '', contentType: 'text/plain'});}
    let url: URL; try {url = new URL(value);} catch {throw new Error('Choose a complete HTTPS firmware URL.');}
    if (url.protocol !== 'https:' || url.username || url.password || url.hash || /[\x00-\x20\x7f]/.test(value)) {throw new Error('Firmware updates require an HTTPS URL without embedded credentials.');}
    return this.request('/api/update', {method: 'POST', body: value, contentType: 'text/plain'});
  }
  reboot(): Promise<Buffer> {return this.request('/api/reboot', {method: 'POST', body: Buffer.alloc(0)});}
  crash(): Promise<Buffer> {return this.request('/api/crash', {limit: deviceTransferLimit});}
}

interface DnsRecord {name: string; type: number; value: string; port?: number;}
/** Parse only bounded DNS-SD records; compression cycles and truncated packets
 * are rejected. Discovery never authenticates or contacts discovered services.
 */
export function mdnsRecords(packet: Buffer): DnsRecord[] {
  if (packet.length < 12 || packet.length > 65535) {return [];}
  function nameAt(start: number): {name: string; end: number} {
    let offset = start, end = start; const labels: string[] = [], visited = new Set<number>(); let jumped = false;
    for (let count = 0; count < 128; count++) {
      if (offset >= packet.length || visited.has(offset)) {throw new Error();} visited.add(offset);
      const length = packet[offset++];
      if ((length & 0xc0) === 0xc0) {if (offset >= packet.length) {throw new Error();} const pointer = ((length & 0x3f) << 8) | packet[offset++]; if (!jumped) {end = offset;} jumped = true; offset = pointer; continue;}
      if (length === 0) {return {name: labels.join('.'), end: jumped ? end : offset};}
      if (length > 63 || offset + length > packet.length) {throw new Error();}
      const label = packet.subarray(offset, offset + length).toString('utf8');
      if (/[\x00-\x1f\x7f]/.test(label)) {throw new Error();} labels.push(label); offset += length;
      if (labels.join('.').length > 255) {throw new Error();}
    }
    throw new Error();
  }
  try {
    let offset = 12; const questions = packet.readUInt16BE(4), count = packet.readUInt16BE(6) + packet.readUInt16BE(8) + packet.readUInt16BE(10);
    if (questions > 64 || count > 256) {return [];}
    for (let index = 0; index < questions; index++) {offset = nameAt(offset).end + 4; if (offset > packet.length) {throw new Error();}}
    const result: DnsRecord[] = [];
    for (let index = 0; index < count; index++) {
      const owner = nameAt(offset); offset = owner.end;
      if (offset + 10 > packet.length) {throw new Error();}
      const type = packet.readUInt16BE(offset), size = packet.readUInt16BE(offset + 8); offset += 10;
      const end = offset + size; if (end > packet.length) {throw new Error();}
      if (type === 12) {const value = nameAt(offset); if (value.end > end) {throw new Error();} result.push({name: owner.name, type, value: value.name});}
      if (type === 33 && size >= 7) {const target = nameAt(offset + 6); if (target.end > end) {throw new Error();} result.push({name: owner.name, type, value: target.name, port: packet.readUInt16BE(offset + 4)});}
      if (type === 1 && size === 4) {result.push({name: owner.name, type, value: [...packet.subarray(offset, end)].join('.')});}
      offset = end;
    }
    return result;
  } catch {return [];}
}
export function mdnsDevices(records: readonly DnsRecord[]): DiscoveredDevice[] {
  const result = new Map<string, DiscoveredDevice>();
  for (const srv of records.filter(item => item.type === 33 && item.port)) {
    const lower = srv.name.toLowerCase();
    const scheme = lower.endsWith('._https._tcp.local') ? 'https' : lower.endsWith('._http._tcp.local') || lower.endsWith('._espos._tcp.local') ? 'http' : undefined;
    if (!scheme || !/^[A-Za-z0-9_.-]+$/.test(srv.value) || srv.port! < 1 || srv.port! > 65535) {continue;}
    const endpoint = deviceEndpoint(`${scheme}://${srv.value}:${srv.port}`);
    result.set(endpoint, {name: srv.name.replace(/\._(?:https?|espos)\._tcp\.local$/i, ''), endpoint, host: srv.value,
      addresses: records.filter(item => item.type === 1 && item.name.toLowerCase() === srv.value.toLowerCase() && isIP(item.value)).map(item => item.value), service: scheme});
    if (result.size >= 64) {break;}
  }
  return [...result.values()];
}
export async function discoverDevices(durationMs = 2500): Promise<DiscoveredDevice[]> {
  if (!Number.isInteger(durationMs) || durationMs < 100 || durationMs > 10000) {throw new Error('Invalid discovery duration.');}
  return new Promise((resolve, reject) => {
    const socket = dgram.createSocket('udp4'), records: DnsRecord[] = []; let packets = 0, finished = false;
    const finish = (error?: Error): void => {if (finished) {return;} finished = true; clearTimeout(timer); try {socket.close();} catch { /* Bind failed before the socket opened. */ } error ? reject(new Error('mDNS discovery is unavailable on this network. Enter the device address manually.')) : resolve(mdnsDevices(records));};
    const timer = setTimeout(() => finish(), durationMs);
    socket.once('error', finish);
    socket.on('message', data => {if (++packets <= 128 && records.length < 4096) {records.push(...mdnsRecords(data).slice(0, 4096 - records.length));}});
    socket.bind(0, () => {
      if (finished) {return;}
      try {socket.setMulticastTTL(255);} catch {finish(new Error('Multicast unavailable')); return;}
      for (const service of ['_espos._tcp.local', '_http._tcp.local', '_https._tcp.local']) {
        const labels = service.split('.').flatMap(label => [Buffer.from([label.length]), Buffer.from(label)]);
        const header = Buffer.alloc(12); header.writeUInt16BE(1, 4);
        const tail = Buffer.from([0, 0, 12, 0x80, 1]); // PTR, unicast-response class
        socket.send(Buffer.concat([header, ...labels, tail]), 5353, '224.0.0.251', error => {if (error) {finish(error);}});
      }
    });
  });
}
