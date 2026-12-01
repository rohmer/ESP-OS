import assert from 'node:assert/strict';
import { readFileSync, existsSync } from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import Ajv from 'ajv';
import { parse } from 'yaml';

const extensionRoot = path.resolve(__dirname, '../..');
const schema = JSON.parse(readFileSync(path.join(extensionRoot, 'schemas/espos.schema.json'), 'utf8'));
const validate = new Ajv({ allErrors: true, strict: true }).compile(schema);

function accepted(configuration: unknown): void {
    assert.equal(validate(configuration), true, JSON.stringify(validate.errors, null, 2));
}

test('schema accepts the shipped ESP-OS template', { skip: !existsSync(path.resolve(extensionRoot, '../../espos.yaml')) }, () => {
    accepted(parse(readFileSync(path.resolve(extensionRoot, '../../espos.yaml'), 'utf8')));
});

test('schema accepts minimal and CrowPanel projects without inserting defaults', () => {
    accepted({ espos: { name: 'minimal_project', profile: 'minimal' }, wifi: { enabled: false } });
    const display = {
        espos: { name: 'crowpanel', profile: 'full' },
        wifi: { enabled: true },
        lvgl: {
            enabled: true, board: 'crowpanel_advance_7_s3', width: 800, height: 480,
            rotation: 90, buffer_lines: 40, double_buffer: true,
            draw_buffers_in_psram: true, psram_mode: 'automatic',
        },
        boot_screen: { title: 'ESP-OS', colors: { background: '#091722', bar: '#45cdb1' } },
        trace: { enabled: true, buffer_events: 1024, stream: false },
    };
    const original = JSON.stringify(display);
    accepted(display);
    assert.equal(JSON.stringify(display), original, 'completion schema must not mutate configuration');
});

test('schema accepts automatic network, storage and service settings', () => {
    accepted({
        espos: { name: 'network_project', profile: 'full' },
        wifi: { enabled: true },
        libraries: { grasp: true, mqtt: true, mqtt_agent: true, fat_filesystem: true, sntp: true },
        mqtt: {
            enabled: true, broker: 'broker.example.net', port: 8883, client_id: 'esp-os-device',
            username: 'device', password_file: '.secrets/mqtt-password', tls: true, sync_time: true,
            ca_certificate: 'certificates/ca.pem', tls_server_name: 'broker.example.net',
            allow_plaintext_credentials: false, keepalive_seconds: 60, connect_timeout_ms: 5000,
            retry_seconds: 5, poll_interval_ms: 20,
        },
        ddns: {
            enabled: true, server: '192.0.2.53', port: 53, zone: 'example.net', hostname: 'device.example.net',
            ttl_seconds: 300, refresh_seconds: 300, timeout_ms: 3000, protocol: 'tcp', allow_unsigned_updates: true,
        },
        upnp: { enabled: true, device_name: 'ESP-OS device', http_port: 8080, max_age_seconds: 1800 },
        sntp: { enabled: true, server: 'pool.ntp.org', sync_on_startup: true, daily_sync: true, timeout_ms: 15000 },
        fat_filesystem: {
            backend: 'internal_flash', mount_path: '/fat', partition_label: 'storage', partition_size_kib: 512,
            content_directory: '', sdmmc: { width: 1, slot: -1, clk: -1, cmd: -1, d0: -1 },
            sdspi: { host: 2, clk: -1, mosi: -1, miso: -1, cs: -1 },
        },
        services: {
            ota_manager: { enabled: false, flash_capacity_mib: 16, slot_size_kib: 3072 },
            runtime_settings: { enabled: true, partition: 'nvs', namespace: 'espos_cfg', require_encryption: false },
            diagnostics: { enabled: true, interval_ms: 1000, watchdog_timeout_ms: 5000, core_dump: false },
            app_state: { enabled: true, queue_capacity: 32 },
            mdns_service: { enabled: true, hostname: 'esp-os', instance: 'ESP-OS' },
            http_service: { enabled: false, port: 8081, tls: false, token_file: '.secrets/admin-token' },
            mqtt_outbox: { enabled: true, directory: '/fat/mqtt-outbox', max_bytes: 262144, max_records: 256, retry_ms: 1000 },
        },
        i2c: [{ id: 'sensors', sda: 8, scl: 9, frequency: 100000, pullups: true }],
        drivers: [{ platform: 'sht4x', id: 'temperature', i2c_id: 'sensors', address: 0x44 }],
    });
});

test('schema rejects common editor mistakes and unsafe numeric bounds', () => {
    const invalid = [
        {},
        { espos: { name: 'bad name' } },
        { espos: { name: 'test', profile: 'tiny' } },
        { espos: { name: 'test' }, wifi: { enabled: 'true' } },
        { espos: { name: 'test' }, libraries: { mqtt: 1 } },
        { espos: { name: 'test' }, lvgl: { rotation: 45 } },
        { espos: { name: 'test' }, lvgl: { width: 0 } },
        { espos: { name: 'test' }, lvgl: { board: 'unknown_board' } },
        { espos: { name: 'test' }, trace: { buffer_events: 4097 } },
        { espos: { name: 'test' }, boot_screen: { colors: { background: '#12345' } } },
        { espos: { name: 'test' }, mqtt: { port: 65536 } },
        { espos: { name: 'test' }, ddns: { protocol: 'https' } },
        { espos: { name: 'test' }, sntp: { timeout_ms: 999 } },
        { espos: { name: 'test' }, fat_filesystem: { partition_size_kib: 65 } },
        { espos: { name: 'test' }, fat_filesystem: { sdmmc: { width: 2 } } },
        { espos: { name: 'test' }, services: { ota_manager: { slot_size_kib: 513 } } },
        { espos: { name: 'test' }, services: { runtime_settings: { namespace: 'espos_secrets' } } },
        { espos: { name: 'test' }, i2c: [{ id: 'bus', sda: 8 }] },
        { espos: { name: 'test' }, drivers: [{ platform: 'adc', id: 'sensor', i2c_id: 'bus' }] },
    ];
    for (const configuration of invalid) {
        assert.equal(validate(configuration), false, `Unexpected acceptance: ${JSON.stringify(configuration)}`);
    }
});

test('newer extension fields remain available for authoritative native validation', () => {
    accepted({
        espos: { name: 'future_project', language: 'el-GR' },
        libraries: { newer_library: true },
        lvgl: { language: 'de-DE', future_setting: true },
        services: { future_service: { enabled: true } },
        future_section: { enabled: true },
    });
});
