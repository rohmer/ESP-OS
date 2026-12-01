import assert from 'node:assert/strict';
import * as fs from 'node:fs/promises';
import * as os from 'node:os';
import * as path from 'node:path';
import test, {TestContext} from 'node:test';
import {execFile} from 'node:child_process';
import {promisify} from 'node:util';
import {parse, stringify} from 'yaml';
import {EspProject} from '../core';
import {regenerationArguments} from '../regeneration';

async function fixture(t: TestContext): Promise<{project: EspProject; root: string; source: string;
  save: (yaml: unknown, metadata?: Record<string, unknown>) => Promise<void>}> {
  const root = await fs.mkdtemp(path.join(os.tmpdir(), 'espos-regeneration-'));
  t.after(async () => {
    const resolved = path.resolve(root);
    assert.equal(path.dirname(resolved), path.resolve(os.tmpdir()));
    assert.match(path.basename(resolved), /^espos-regeneration-/);
    await fs.rm(resolved, {recursive: true, force: true});
  });
  const project: EspProject = {root, config: path.join(root, 'espos.yaml'), generated: true,
    name: 'test_project', profile: 'full', target: 'esp32s3', libraries: [], wifi: true, lvgl: false};
  const save = async (yaml: unknown, metadata: Record<string, unknown> = {}): Promise<void> => {
    await fs.writeFile(project.config, typeof yaml === 'string' ? yaml : stringify(yaml));
    await fs.writeFile(path.join(root, 'project.json'), JSON.stringify({format: 1, generator: 'ESPOS Project Creator',
      name: 'test_project', target: 'esp32s3', ...metadata}));
  };
  await save({espos: {name: 'test_project'}});
  return {project, root, source: path.join(root, 'source checkout'), save};
}
function argument(args: string[], flag: string): string {
  const index = args.lastIndexOf(`--${flag}`);
  assert.ok(index >= 0, `Missing --${flag}`);
  return args[index + 1];
}
function enabled(args: string[], flag: string, selected: boolean): void {
  const positive = args.lastIndexOf(`--${flag}`), negative = args.lastIndexOf(`--no-${flag}`);
  assert.ok(Math.max(positive, negative) >= 0, `Missing explicit ${flag} setting`);
  assert.equal(positive > negative, selected, `Wrong ${flag} setting`);
}
async function privateFile(root: string, relative: string): Promise<void> {
  const file = path.join(root, relative); await fs.mkdir(path.dirname(file), {recursive: true});
  await fs.writeFile(file, 'PRIVATE-FIXTURE-CONTENTS-MUST-NOT-ENTER-ARGV');
}

test('regeneration replays all feature groups instead of stale metadata and retains the target', async t => {
  const f = await fixture(t);
  await privateFile(f.root, '.espos/secrets/http-key.pem');
  await privateFile(f.root, '.espos/secrets/http-token.txt');
  const document = {
    espos: {name: 'test_project', profile: 'full'}, wifi: {enabled: true},
    libraries: {task_scheduler: true, grasp: false, vault: true, amqp: true, coap: true, dds: true,
      lwm2m: true, websocket: true, esphome_api: true, mqtt: true, mqtt_agent: true, sntp: true,
      ddns: true, upnp: true, fat_filesystem: true, core_sntp: true, core_json: true, core_pkcs11: true},
    lvgl: {enabled: true, board: 'crowpanel_advance_7_s3', width: 800, height: 480, rotation: 270,
      buffer_lines: 32, double_buffer: false, draw_buffers_in_psram: true, psram_mode: 'automatic'},
    boot_screen: {title: 'My ESP-OS', logo: 'assets/brand logo.png', colors: {background: '#112233',
      title: '#ffffff', text: '#eeeeee', muted: '#888888', bar_background: '#333333', bar: '#00aabb', error: '#ff0000'}},
    trace: {enabled: true, stream: true, buffer_events: 512},
    sntp: {enabled: true, server: 'time.example.org', sync_on_startup: true, daily_sync: false, timeout_ms: 22000},
    ddns: {enabled: true, server: '192.0.2.1', port: 5353, zone: 'example.org', hostname: 'device.example.org',
      ttl_seconds: 600, refresh_seconds: 900, timeout_ms: 1200, protocol: 'udp', allow_unsigned_updates: true},
    upnp: {enabled: true, device_name: 'My device', http_port: 8083, max_age_seconds: 3600},
    mqtt: {enabled: true, broker: 'broker.example.org', port: 8893, client_id: 'my-client', username: 'device-user',
      password_file: '.espos/secrets/mqtt-password.txt', tls: true, sync_time: true, ca_certificate: 'certs/mqtt.pem',
      tls_server_name: 'broker.example.org', allow_plaintext_credentials: false, keepalive_seconds: 90,
      connect_timeout_ms: 8000, retry_seconds: 15, poll_interval_ms: 25},
    fat_filesystem: {backend: 'internal_flash', mount_path: '/storage', partition_label: 'data_store',
      partition_size_kib: 2048, content_directory: 'host content'},
    services: {
      ota_manager: {enabled: true, url: 'https://example.org/fw.bin', ca_certificate: 'certs/ota.pem',
        require_signed: false, auto_reboot: true, flash_capacity_mib: 16, slot_size_kib: 2048},
      runtime_settings: {enabled: true, partition: 'private_nvs', namespace: 'application', require_encryption: true},
      diagnostics: {enabled: true, interval_ms: 2000, watchdog_timeout_ms: 10000, core_dump: true},
      app_state: {enabled: true, queue_capacity: 64},
      mdns_service: {enabled: true, hostname: 'my-device', instance: 'My device'},
      http_service: {enabled: true, port: 8443, tls: true, server_certificate: 'certs/http.pem',
        private_key_file: '.espos/secrets/http-key.pem', token_file: '.espos/secrets/http-token.txt'},
      mqtt_outbox: {enabled: true, directory: '/storage/outbox', max_bytes: 524288, max_records: 1024, retry_ms: 5000},
    },
    i2c: [{id: 'sensors', sda: 7, scl: 8}], drivers: [{platform: 'sht4x', id: 'room', i2c_id: 'sensors'}],
    custom_future_section: {preserve: 'untouched'},
  };
  await f.save(document, {profile: 'minimal', wifi: false, lvgl: false, mqtt_password_file: '.espos/secrets/mqtt-password.txt'});
  const originalYaml = await fs.readFile(f.project.config, 'utf8');
  const originalMetadata = await fs.readFile(path.join(f.root, 'project.json'), 'utf8');
  const args = await regenerationArguments(f.project, f.source);
  assert.deepEqual(args.slice(0, 6), ['--source', f.source, '--load-project', f.root, '--no-settings', '--regenerate']);
  assert.equal(args.includes('--target'), false, 'Target is retained from native metadata/preset, not YAML');
  enabled(args, 'wifi', true); enabled(args, 'lvgl', true); enabled(args, 'grasp', false);
  for (const library of ['vault', 'amqp', 'coap', 'dds', 'lwm2m', 'websocket', 'esphome-api', 'mqtt', 'mqtt-agent',
    'sntp', 'ddns', 'upnp', 'fat-filesystem', 'ota-manager', 'runtime-settings', 'diagnostics', 'app-state',
    'mdns-service', 'http-service', 'mqtt-outbox', 'core-sntp', 'core-json', 'core-pkcs11']) {enabled(args, library, true);}
  assert.ok(args.indexOf('--lvgl-board') < args.indexOf('--lvgl-width'));
  assert.equal(argument(args, 'lvgl-rotation'), '270');
  enabled(args, 'lvgl-double-buffer', false); enabled(args, 'lvgl-draw-buffers-in-psram', true);
  assert.equal(argument(args, 'boot-background'), '#112233');
  assert.equal(argument(args, 'boot-logo'), path.join(f.root, 'assets/brand logo.png'));
  assert.equal(argument(args, 'trace-buffer'), '512'); enabled(args, 'trace-stream', true);
  assert.equal(argument(args, 'sntp-server'), 'time.example.org'); enabled(args, 'sntp-daily', false);
  assert.equal(argument(args, 'ddns-port'), '5353'); assert.equal(argument(args, 'ddns-protocol'), 'udp');
  enabled(args, 'ddns-allow-unsigned-updates', true); assert.equal(argument(args, 'upnp-http-port'), '8083');
  assert.equal(argument(args, 'mqtt-client-id'), 'my-client'); assert.equal(argument(args, 'mqtt-port'), '8893');
  assert.equal(argument(args, 'mqtt-ca-certificate'), path.join(f.root, 'certs/mqtt.pem'));
  assert.equal(argument(args, 'fat-partition-size-kib'), '2048');
  assert.equal(argument(args, 'fat-content-directory'), path.join(f.root, 'host content'));
  assert.equal(argument(args, 'ota-slot-size-kib'), '2048'); enabled(args, 'ota-auto-reboot', true);
  assert.equal(argument(args, 'settings-namespace'), 'application'); enabled(args, 'settings-require-encryption', true);
  assert.equal(argument(args, 'diagnostics-watchdog-timeout-ms'), '10000'); enabled(args, 'diagnostics-core-dump', true);
  assert.equal(argument(args, 'state-queue-capacity'), '64'); assert.equal(argument(args, 'mdns-hostname'), 'my-device');
  assert.equal(argument(args, 'http-server-certificate'), path.join(f.root, 'certs/http.pem'));
  assert.equal(argument(args, 'outbox-max-bytes'), '524288');
  for (const flag of ['--mqtt-password-file', '--http-private-key-file', '--http-token-file']) {assert.equal(args.includes(flag), false);}
  assert.equal(args.join(' ').includes('PRIVATE-FIXTURE-CONTENTS'), false);
  assert.equal(await fs.readFile(f.project.config, 'utf8'), originalYaml);
  assert.equal(await fs.readFile(path.join(f.root, 'project.json'), 'utf8'), originalMetadata);
});

test('removed YAML fields explicitly reset stale loaded settings to runtime defaults', async t => {
  const f = await fixture(t);
  await f.save({espos: {name: 'test_project', profile: 'minimal'}, wifi: {enabled: false}},
    {profile: 'full', lvgl: true, wifi: true, vault: true, ddns_auto_start: true, mqtt_auto_start: true, fat_backend: 'sdspi'});
  const args = await regenerationArguments(f.project, f.source);
  assert.equal(argument(args, 'profile'), 'minimal'); enabled(args, 'wifi', false); enabled(args, 'lvgl', false);
  for (const library of ['vault', 'amqp', 'coap', 'dds', 'lwm2m', 'websocket', 'mqtt', 'mqtt-agent', 'ddns', 'upnp',
    'sntp', 'fat-filesystem', 'ota-manager', 'http-service', 'mqtt-outbox']) {enabled(args, library, false);}
  for (const policy of ['ddns-auto-start', 'upnp-auto-start', 'mqtt-auto-start', 'ota-auto-start', 'http-auto-start', 'outbox-auto-start']) {enabled(args, policy, false);}
  enabled(args, 'grasp', true); enabled(args, 'mqtt-tls', true);
  assert.equal(argument(args, 'lvgl-width'), '1024'); assert.equal(argument(args, 'lvgl-height'), '600');
  assert.equal(argument(args, 'boot-title'), 'ESP-OS'); assert.ok(args.includes('--no-boot-logo'));
  assert.equal(argument(args, 'fat-backend'), 'library_only'); assert.ok(args.includes('--no-fat-content'));
  assert.equal(argument(args, 'mqtt-broker'), ''); assert.equal(argument(args, 'mqtt-port'), '8883');
  assert.equal(argument(args, 'http-server-certificate'), ''); assert.equal(argument(args, 'ota-ca-certificate'), '');
});

test('conditional defaults use Full Wi-Fi, board geometry, TLS port and manual SNTP semantics', async t => {
  const f = await fixture(t);
  await f.save({espos: {name: 'test_project'}, libraries: {sntp: true},
    lvgl: {enabled: true, board: 'crowpanel_advance_7_s3'}, mqtt: {tls: false}});
  const args = await regenerationArguments(f.project, f.source);
  enabled(args, 'wifi', true); assert.equal(argument(args, 'profile'), 'full');
  assert.equal(argument(args, 'lvgl-width'), '800'); assert.equal(argument(args, 'lvgl-height'), '480');
  assert.equal(argument(args, 'lvgl-buffer-lines'), '40'); enabled(args, 'lvgl-double-buffer', true);
  enabled(args, 'sntp', true); enabled(args, 'sntp-startup', false); enabled(args, 'sntp-daily', false);
  assert.equal(argument(args, 'mqtt-port'), '1883');
  assert.ok(args.lastIndexOf('--no-core-mqtt') < args.lastIndexOf('--no-mqtt'));
});

test('changed private inputs are absolute argv paths and never load secret contents', async t => {
  const f = await fixture(t);
  await privateFile(f.root, '.espos/secrets/http-token.txt');
  await f.save({espos: {name: 'test_project'}, mqtt: {password_file: 'inputs/new password.txt'},
    services: {http_service: {private_key_file: 'inputs/new key.pem', token_file: 'inputs/new token.txt'}}},
    {mqtt_password_file: '.espos/secrets/mqtt-password.txt'});
  const args = await regenerationArguments(f.project, f.source);
  assert.equal(argument(args, 'mqtt-password-file'), path.join(f.root, 'inputs/new password.txt'));
  assert.equal(argument(args, 'http-private-key-file'), path.join(f.root, 'inputs/new key.pem'));
  assert.equal(argument(args, 'http-token-file'), path.join(f.root, 'inputs/new token.txt'));
  assert.equal(args.join(' ').includes('PRIVATE-FIXTURE-CONTENTS'), false);
});

test('equivalent stored paths are preserved, HTTP clears are explicit, unsupported MQTT clearing fails safely', async t => {
  const f = await fixture(t);
  await privateFile(f.root, '.espos/secrets/http-token.txt');
  await f.save({espos: {name: 'test_project'}, mqtt: {password_file: path.join(f.root, '.espos/secrets/mqtt-password.txt')}},
    {mqtt_password_file: '.espos/secrets/mqtt-password.txt'});
  let args = await regenerationArguments(f.project, f.source);
  assert.equal(args.includes('--mqtt-password-file'), false);
  assert.equal(argument(args, 'http-token-file'), '', 'Empty HTTP input is an explicit native clear flag');
  await f.save({espos: {name: 'test_project'}}, {mqtt_password_file: '.espos/secrets/mqtt-password.txt'});
  const before = await fs.readFile(f.project.config, 'utf8');
  await assert.rejects(regenerationArguments(f.project, f.source), /preserves its stored MQTT password/);
  assert.equal(await fs.readFile(f.project.config, 'utf8'), before);
  await f.save({espos: {name: 'test_project'}});
  await privateFile(f.root, '.espos/secrets/mqtt-password.txt');
  await assert.rejects(regenerationArguments(f.project, f.source), /preserves its stored MQTT password/);
});

test('FAT absence keeps library-only mode; SDMMC/SDSPI GPIO fields map to supported native options', async t => {
  const f = await fixture(t);
  await f.save({espos: {name: 'test_project'}, libraries: {fat_filesystem: true}});
  let args = await regenerationArguments(f.project, f.source);
  enabled(args, 'fat-filesystem', true); assert.equal(argument(args, 'fat-backend'), 'library_only');
  await f.save({espos: {name: 'test_project'}, libraries: {fat_filesystem: true},
    fat_filesystem: {backend: 'sdmmc', sdmmc: {width: 4, slot: 1, clk: 10, cmd: 11, d0: 12, d1: 13, d2: 14, d3: 15}}});
  args = await regenerationArguments(f.project, f.source);
  assert.equal(argument(args, 'fat-sdmmc-width'), '4'); assert.equal(argument(args, 'fat-sdmmc-d3'), '15');
  await f.save({espos: {name: 'test_project'}, libraries: {fat_filesystem: true},
    fat_filesystem: {backend: 'sdspi', sdspi: {host: 3, clk: 18, mosi: 23, miso: 19, cs: 5}}});
  args = await regenerationArguments(f.project, f.source);
  assert.equal(argument(args, 'fat-sdspi-host'), '3'); assert.equal(argument(args, 'fat-sdspi-miso'), '19');
});

test('unsupported, malformed and inconsistent settings fail before returning an executable plan', async t => {
  const f = await fixture(t);
  await assert.rejects(regenerationArguments({...f.project, generated: false}, f.source), /source project/);
  for (const [document, error] of [
    [{espos: {name: 'new_name'}}, /Renaming/],
    [{espos: {name: 'test_project'}, libraries: {future_library: true}}, /unsupported setting libraries.future_library/],
    [{espos: {name: 'test_project'}, libraries: {core_mqtt: true}}, /legacy selection/],
    [{espos: {name: 'test_project'}, boot_screen: {colors: {future_color: '#ffffff'}}}, /unsupported setting boot_screen.colors.future_color/],
    [{espos: {name: 'test_project'}, services: {future_service: {enabled: true}}}, /unsupported setting services.future_service/],
    [{espos: {name: 'test_project'}, fat_filesystem: {backend: 'library_only'}}, /omit the section/],
    [{espos: {name: 'test_project'}, wifi: {enabled: 'true'}}, /wifi.enabled must be a boolean/],
    [{espos: {name: 'test_project'}, trace: {buffer_events: 512.5}}, /trace.buffer_events must be an integer/],
    [{espos: {name: 'test_project', profile: 'minimal'}, lvgl: {enabled: true}}, /requires espos.profile: full/],
    [{espos: {name: 'test_project'}, wifi: {enabled: false}, upnp: {enabled: true}}, /require wifi.enabled/],
    [{espos: {name: 'test_project'}, sntp: {enabled: true, sync_on_startup: false, daily_sync: false}}, /requires startup or daily/],
  ] as const) {
    await f.save(document); await assert.rejects(regenerationArguments(f.project, f.source), error);
  }
  await f.save('espos:\n  name: test_project\n  name: duplicate\n');
  await assert.rejects(regenerationArguments(f.project, f.source), /invalid YAML/);
  await f.save({espos: {name: 'test_project'}}, {generator: 'foreign'});
  await assert.rejects(regenerationArguments(f.project, f.source), /valid ESPOS Project Creator metadata/);
});

test('native Creator accepts the full override list and retains edited features in an isolated generated project',
  {skip: !process.env.ESPOS_CREATOR_CLI_TEST}, async t => {
    const f = await fixture(t);
    const run = promisify(execFile);
    const application = path.resolve(process.env.ESPOS_CREATOR_CLI_TEST!);
    const source = path.join(f.root, 'source');
    const output = path.join(f.root, 'output');
    const root = path.join(output, 'test_project');
    const put = async (relative: string, contents = '# native test fixture\n'): Promise<void> => {
      const filename = path.join(source, relative); await fs.mkdir(path.dirname(filename), {recursive: true});
      await fs.writeFile(filename, contents);
    };
    await fs.mkdir(output);
    await put('CMakeLists.txt', 'cmake_minimum_required(VERSION 3.22)\nproject(ESPOS)\n');
    for (const file of ['partitions.crowpanel.csv', 'partitions.ngram.csv', 'sdkconfig.crowpanel.defaults',
      'sdkconfig.freertos-minimal.defaults', 'sdkconfig.keyboard-languages.defaults', 'sdkconfig.ngram.defaults',
      'sdkconfig.ngram-psram.defaults', 'main/CMakeLists.txt', 'main/minimal.cpp', 'main/main.cpp',
      'Keyboard/CMakeLists.txt', 'Keyboards/README.md', 'examples/README.md', 'components/cron_scheduler/CMakeLists.txt',
      'components/grasp/CMakeLists.txt', 'components/vault/CMakeLists.txt', 'components/espos_trace/CMakeLists.txt',
      'tools/python/espos_config.py', 'tools/python/requirements.txt', 'tools/python/pack_ngram_partition.py',
      'tools/python/build_ngtr_index.py', 'tools/python/fat_storage_targets.json']) {await put(file);}
    await put('tools/python/espos_config.py', '# ESPOS_BOOT_SCREEN_CONFIGURATION v1\n');
    await put('tools/python/boot_screen_assets.py');
    await put('third_party/freertos/CMakeLists.txt'); await put('third_party/freertos/LICENSE', 'MIT\n');
    await put('third_party/freertos/UPSTREAM.json', JSON.stringify({commit: 'fixture', files: [{path: 'CMakeLists.txt'}, {path: 'LICENSE'}]}));
    const invoke = async (args: string[]): Promise<string> => {
      const result = await run(application, args, {cwd: f.root, windowsHide: true, timeout: 60000, maxBuffer: 1024 * 1024});
      return result.stdout;
    };
    await invoke(['--source', source, '--output', output, '--name', 'test_project', '--target', 'esp32s3',
      '--profile', 'minimal', '--no-grasp', '--generate']);
    const project = {...f.project, root, config: path.join(root, 'espos.yaml')};
    const yaml = parse(await fs.readFile(project.config, 'utf8'));
    yaml.libraries.vault = true; yaml.libraries.grasp = true;
    yaml.trace.enabled = true; yaml.trace.buffer_events = 512;
    yaml.boot_screen.title = 'Saved from embedded editor';
    await fs.writeFile(project.config, stringify(yaml));
    await fs.writeFile(path.join(root, 'main/custom.cpp'), '// authored application must stay intact\n');
    await fs.mkdir(path.join(root, '.creator/qemu'), {recursive: true});
    await fs.writeFile(path.join(root, '.creator/qemu/running.marker'), 'existing session state');
    const args = await regenerationArguments(project, source);
    const serializedLength = JSON.stringify([application, ...args]).length;
    assert.ok(serializedLength < 30000, 'Generated argv must fit the Windows process command line limit');
    t.diagnostic(`${args.length} argv entries; conservative quoted length ${serializedLength} characters`);
    const beforeHelp = await fs.readFile(project.config, 'utf8');
    assert.match(await invoke([...args, '--help']), /--load-project/);
    assert.equal(await fs.readFile(project.config, 'utf8'), beforeHelp, 'Argument recognition must not regenerate');
    assert.match(await invoke(args), /Regenerated/);
    const regenerated = parse(await fs.readFile(project.config, 'utf8'));
    assert.equal(regenerated.libraries.vault, true);
    assert.equal(regenerated.trace.enabled, true);
    assert.equal(regenerated.trace.buffer_events, 512);
    assert.equal(regenerated.boot_screen.title, 'Saved from embedded editor');
    const metadata = JSON.parse(await fs.readFile(path.join(root, 'project.json'), 'utf8'));
    assert.equal(metadata.target, 'esp32s3'); assert.equal(metadata.vault, true);
    assert.equal(await fs.readFile(path.join(root, 'main/custom.cpp'), 'utf8'), '// authored application must stay intact\n');
    assert.equal(await fs.readFile(path.join(root, '.creator/qemu/running.marker'), 'utf8'), 'existing session state');
  });
