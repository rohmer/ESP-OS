import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {parseDocument} from 'yaml';
import {EspProject, creatorArguments, isFile, projectKey, readJson} from './core';

type Values = Record<string, unknown>;
type Scalar = boolean | number | string;
type Field = readonly [key: string, flag: string, fallback: Scalar];

const libraries = ['task_scheduler', 'grasp', 'vault', 'amqp', 'coap', 'dds', 'lwm2m', 'websocket',
  'esphome_api', 'fat_filesystem', 'sntp', 'mqtt', 'mqtt_agent', 'ddns', 'upnp', 'ota_manager',
  'runtime_settings', 'diagnostics', 'app_state', 'mdns_service', 'http_service', 'mqtt_outbox',
  'core_mqtt', 'core_mqtt_agent', 'core_sntp', 'core_json', 'core_pkcs11'] as const;
const serviceNames = ['ota_manager', 'runtime_settings', 'diagnostics', 'app_state', 'mdns_service', 'http_service', 'mqtt_outbox'] as const;
const serviceFields: Record<typeof serviceNames[number], readonly Field[]> = {
  ota_manager: [['enabled', 'ota-auto-start', false], ['url', 'ota-url', ''], ['require_signed', 'ota-require-signed', true],
    ['auto_reboot', 'ota-auto-reboot', false], ['flash_capacity_mib', 'ota-flash-capacity-mib', 4], ['slot_size_kib', 'ota-slot-size-kib', 0]],
  runtime_settings: [['enabled', 'settings-auto-start', false], ['partition', 'settings-partition', 'nvs'],
    ['namespace', 'settings-namespace', 'espos_cfg'], ['require_encryption', 'settings-require-encryption', false]],
  diagnostics: [['enabled', 'diagnostics-auto-start', false], ['interval_ms', 'diagnostics-interval-ms', 1000],
    ['watchdog_timeout_ms', 'diagnostics-watchdog-timeout-ms', 0], ['core_dump', 'diagnostics-core-dump', false]],
  app_state: [['enabled', 'state-auto-start', false], ['queue_capacity', 'state-queue-capacity', 32]],
  mdns_service: [['enabled', 'mdns-auto-start', false], ['hostname', 'mdns-hostname', 'esp-os'], ['instance', 'mdns-instance', 'ESP-OS']],
  http_service: [['enabled', 'http-auto-start', false], ['port', 'http-port', 8081], ['tls', 'http-tls', false]],
  mqtt_outbox: [['enabled', 'outbox-auto-start', false], ['directory', 'outbox-directory', '/fat/mqtt-outbox'],
    ['max_bytes', 'outbox-max-bytes', 262144], ['max_records', 'outbox-max-records', 256], ['retry_ms', 'outbox-retry-ms', 1000]],
};
const ddnsFields: readonly Field[] = [['enabled', 'ddns-auto-start', false], ['server', 'ddns-server', ''],
  ['port', 'ddns-port', 53], ['zone', 'ddns-zone', ''], ['hostname', 'ddns-hostname', ''],
  ['ttl_seconds', 'ddns-ttl-seconds', 300], ['refresh_seconds', 'ddns-refresh-seconds', 300],
  ['timeout_ms', 'ddns-timeout-ms', 3000], ['protocol', 'ddns-protocol', 'tcp'], ['allow_unsigned_updates', 'ddns-allow-unsigned-updates', false]];
const upnpFields: readonly Field[] = [['enabled', 'upnp-auto-start', false], ['device_name', 'upnp-device-name', 'ESP-OS'],
  ['http_port', 'upnp-http-port', 8080], ['max_age_seconds', 'upnp-max-age-seconds', 1800]];
const mqttFields: readonly Field[] = [['enabled', 'mqtt-auto-start', false], ['broker', 'mqtt-broker', ''],
  ['client_id', 'mqtt-client-id', ''], ['username', 'mqtt-username', ''], ['tls', 'mqtt-tls', true],
  ['sync_time', 'mqtt-sync-time', true], ['tls_server_name', 'mqtt-tls-server-name', ''],
  ['allow_plaintext_credentials', 'mqtt-allow-plaintext-credentials', false], ['keepalive_seconds', 'mqtt-keepalive-seconds', 60],
  ['connect_timeout_ms', 'mqtt-connect-timeout-ms', 5000], ['retry_seconds', 'mqtt-retry-seconds', 5], ['poll_interval_ms', 'mqtt-poll-interval-ms', 20]];
const bootColors: readonly Field[] = [['background', 'boot-background', '#091722'], ['title', 'boot-title-color', '#f1f7fb'],
  ['text', 'boot-text-color', '#d4e0e8'], ['muted', 'boot-muted-color', '#7e9aa9'], ['bar_background', 'boot-bar-background', '#203542'],
  ['bar', 'boot-bar-color', '#45cdb1'], ['error', 'boot-error-color', '#f17979']];

function mapping(value: unknown, label: string): Values {
  if (value === undefined) {return {};}
  if (!value || typeof value !== 'object' || Array.isArray(value)) {throw new Error(`${label} must be a YAML mapping.`);}
  return value as Values;
}
function section(document: Values, key: string, allowed: readonly string[], label = key): Values {
  const result = mapping(document[key], label);
  for (const name of Object.keys(result)) {
    if (!allowed.includes(name)) {throw new Error(`Cannot regenerate unsupported setting ${label}.${name}; use YAML/native configuration until Project Creator supports it.`);}
  }
  return result;
}
function value(settings: Values, key: string, fallback: string, label: string): string;
function value(settings: Values, key: string, fallback: number, label: string): number;
function value(settings: Values, key: string, fallback: boolean, label: string): boolean;
function value(settings: Values, key: string, fallback: Scalar, label: string): Scalar;
function value(settings: Values, key: string, fallback: Scalar, label: string): Scalar {
  const selected = settings[key] === undefined ? fallback : settings[key];
  if (typeof selected !== typeof fallback || (typeof selected === 'number' && !Number.isSafeInteger(selected))) {
    throw new Error(`${label}.${key} must be ${typeof fallback === 'number' ? 'an integer' : `a ${typeof fallback}`}.`);
  }
  if (typeof selected === 'string' && /[\0\r\n]/.test(selected)) {throw new Error(`${label}.${key} cannot contain NUL or line breaks.`);}
  return selected as Scalar;
}
function emit(args: string[], flag: string, selected: Scalar): void {
  if (typeof selected === 'boolean') {args.push(`--${selected ? '' : 'no-'}${flag}`);}
  else {args.push(`--${flag}`, String(selected));}
}
function emitFields(args: string[], settings: Values, fields: readonly Field[], label: string): void {
  for (const [key, flag, fallback] of fields) {emit(args, flag, value(settings, key, fallback, label));}
}
function inputPath(raw: string, root: string): string {return raw ? path.resolve(root, raw) : '';}
function sameReference(left: string, right: string, root: string): boolean {
  return !left || !right ? left === right : projectKey(inputPath(left, root)) === projectKey(inputPath(right, root));
}

/**
 * Replay edited YAML over Creator's metadata-based load before regeneration.
 * This constructs argv only: it neither writes project/credential files nor
 * reads credential contents. The native generator retains ownership checks,
 * full validation, backups and rollback. Unknown top-level/driver data is left
 * for its normal preserving merge; unsupported managed fields fail explicitly.
 */
export async function regenerationArguments(project: EspProject, source: string): Promise<string[]> {
  if (!project.generated) {throw new Error('This source project is configured directly from YAML. Save it and use Configure Native Build; Creator regeneration is for generated projects.');}
  const args = creatorArguments(source, project, 'project', true);
  const metadata = await readJson(path.join(project.root, 'project.json'));
  if (metadata.format !== 1 || metadata.generator !== 'ESPOS Project Creator') {throw new Error('Regeneration requires valid ESPOS Project Creator metadata.');}
  const parsed = parseDocument(await fs.readFile(project.config, 'utf8'), {prettyErrors: false, uniqueKeys: true});
  if (parsed.errors.length) {throw new Error(`Cannot regenerate invalid YAML (${parsed.errors[0].code}).`);}
  const document = mapping(parsed.toJS({maxAliasCount: 50}), 'Project configuration');
  const identity = section(document, 'espos', ['name', 'profile']);
  const name = value(identity, 'name', '', 'espos');
  if (name !== metadata.name) {throw new Error('Renaming a generated project through YAML is unsupported. Keep espos.name equal to project.json or create a new project.');}
  const profile = value(identity, 'profile', 'full', 'espos');
  if (profile !== 'minimal' && profile !== 'full') {throw new Error('espos.profile must be minimal or full.');}
  emit(args, 'profile', profile);
  const wifi = value(section(document, 'wifi', ['enabled']), 'enabled', profile === 'full', 'wifi');
  emit(args, 'wifi', wifi);

  const flags = section(document, 'libraries', libraries);
  const included = new Map<string, boolean>();
  for (const library of libraries) {included.set(library, value(flags, library, library === 'grasp', 'libraries'));}
  for (const legacy of ['core_mqtt', 'core_mqtt_agent']) {
    if (included.get(legacy)) {throw new Error(`Cannot regenerate libraries.${legacy}: native CLI maps this legacy selection to MQTT. Use libraries.mqtt/mqtt_agent or build the YAML directly.`);}
  }

  const display = section(document, 'lvgl', ['enabled', 'board', 'width', 'height', 'rotation', 'buffer_lines', 'double_buffer', 'draw_buffers_in_psram', 'psram_mode']);
  const lvgl = value(display, 'enabled', false, 'lvgl');
  if (lvgl && profile === 'minimal') {throw new Error('lvgl.enabled requires espos.profile: full.');}
  const board = value(display, 'board', 'automatic', 'lvgl');
  if (!['automatic', 'custom', 'crowpanel_p4', 'crowpanel_advance_7_s3'].includes(board)) {throw new Error('Unsupported lvgl.board.');}
  const advance7 = board === 'crowpanel_advance_7_s3';
  emit(args, 'lvgl', lvgl);
  // Preset selection resets geometry/PSRAM inside the CLI, so it must precede
  // every explicit geometry and memory override.
  emit(args, 'lvgl-board', board);
  emitFields(args, display, [['width', 'lvgl-width', advance7 ? 800 : 1024], ['height', 'lvgl-height', advance7 ? 480 : 600],
    ['rotation', 'lvgl-rotation', 0], ['buffer_lines', 'lvgl-buffer-lines', advance7 ? 40 : 16],
    ['double_buffer', 'lvgl-double-buffer', advance7], ['draw_buffers_in_psram', 'lvgl-draw-buffers-in-psram', false],
    ['psram_mode', 'lvgl-psram-mode', 'automatic']], 'lvgl');

  const boot = section(document, 'boot_screen', ['title', 'logo', 'colors']);
  emit(args, 'boot-title', value(boot, 'title', 'ESP-OS', 'boot_screen'));
  const logo = value(boot, 'logo', '', 'boot_screen');
  if (logo) {emit(args, 'boot-logo', inputPath(logo, project.root));} else {args.push('--no-boot-logo');}
  emitFields(args, section(boot, 'colors', bootColors.map(([key]) => key), 'boot_screen.colors'), bootColors, 'boot_screen.colors');
  emitFields(args, section(document, 'trace', ['enabled', 'stream', 'buffer_events']),
    [['enabled', 'trace', false], ['stream', 'trace-stream', false], ['buffer_events', 'trace-buffer', 1024]], 'trace');

  const sntp = section(document, 'sntp', ['enabled', 'server', 'sync_on_startup', 'daily_sync', 'timeout_ms']);
  const ddns = section(document, 'ddns', ddnsFields.map(([key]) => key));
  const upnp = section(document, 'upnp', upnpFields.map(([key]) => key));
  const mqtt = section(document, 'mqtt', [...mqttFields.map(([key]) => key), 'port', 'password_file', 'ca_certificate']);
  const services = section(document, 'services', serviceNames);
  const active = new Map<string, boolean>();
  for (const service of serviceNames) {
    const extra = service === 'ota_manager' ? ['ca_certificate'] : service === 'http_service' ? ['server_certificate', 'private_key_file', 'token_file'] : [];
    const settings = section(services, service, [...serviceFields[service].map(([key]) => key), ...extra], `services.${service}`);
    active.set(service, value(settings, 'enabled', false, `services.${service}`));
    emitFields(args, settings, serviceFields[service], `services.${service}`);
    if (active.get(service)) {included.set(service, true);}
  }
  const mqttEnabled = value(mqtt, 'enabled', false, 'mqtt');
  const mqttTls = value(mqtt, 'tls', true, 'mqtt');
  const needsTime = (mqttEnabled && mqttTls && value(mqtt, 'sync_time', true, 'mqtt')) || active.get('ota_manager') === true;
  const sntpEnabled = value(sntp, 'enabled', false, 'sntp') || needsTime;
  const sntpStartup = value(sntp, 'sync_on_startup', true, 'sntp');
  const sntpDaily = value(sntp, 'daily_sync', true, 'sntp');
  if (sntpEnabled && !needsTime && !sntpStartup && !sntpDaily) {throw new Error('sntp.enabled requires startup or daily synchronization; use library-only mode for manual synchronization.');}
  const ddnsEnabled = value(ddns, 'enabled', false, 'ddns');
  const upnpEnabled = value(upnp, 'enabled', false, 'upnp');
  if (!wifi && (sntpEnabled || mqttEnabled || ddnsEnabled || upnpEnabled ||
      ['ota_manager', 'mdns_service', 'http_service', 'mqtt_outbox'].some(name => active.get(name)))) {
    throw new Error('Automatic network/time services require wifi.enabled: true; disable their automatic startup for caller-managed networking.');
  }
  if (ddnsEnabled) {included.set('ddns', true);}
  if (upnpEnabled) {included.set('upnp', true);}
  if (mqttEnabled) {included.set('mqtt_agent', true);}
  if (included.get('mqtt_outbox')) {included.set('mqtt_agent', true); included.set('fat_filesystem', true);}
  if (included.get('mqtt_agent')) {included.set('mqtt', true);}
  if (sntpEnabled) {included.set('sntp', true);}

  // The CLI's legacy MQTT switches alias the new API switches. Clear legacy
  // load state first, then emit the canonical library choices last.
  emit(args, 'core-mqtt', false); emit(args, 'core-mqtt-agent', false);
  for (const library of libraries) {
    if (library !== 'core_mqtt' && library !== 'core_mqtt_agent') {emit(args, library.replaceAll('_', '-'), included.get(library) === true);}
  }
  const manualSntp = included.get('sntp') && !sntpEnabled;
  emit(args, 'sntp-startup', manualSntp ? false : needsTime || sntpStartup);
  emit(args, 'sntp-daily', manualSntp ? false : sntpDaily);
  emit(args, 'sntp-server', value(sntp, 'server', 'pool.ntp.org', 'sntp'));
  emit(args, 'sntp-timeout-ms', value(sntp, 'timeout_ms', 15000, 'sntp'));
  emitFields(args, ddns, ddnsFields, 'ddns'); emitFields(args, upnp, upnpFields, 'upnp');
  emitFields(args, mqtt, mqttFields, 'mqtt');
  // --mqtt-tls adjusts the default port unless one was explicitly supplied.
  // Emit the desired port afterwards, using YAML's TLS-dependent default.
  emit(args, 'mqtt-port', value(mqtt, 'port', mqttTls ? 8883 : 1883, 'mqtt'));
  emit(args, 'mqtt-ca-certificate', inputPath(value(mqtt, 'ca_certificate', '', 'mqtt'), project.root));

  const fat = section(document, 'fat_filesystem', ['backend', 'mount_path', 'partition_label', 'partition_size_kib', 'content_directory', 'sdmmc', 'sdspi']);
  const backend = document.fat_filesystem === undefined ? 'library_only' : value(fat, 'backend', 'internal_flash', 'fat_filesystem');
  if (!['library_only', 'internal_flash', 'sdmmc', 'sdspi'].includes(backend) || (backend === 'library_only' && document.fat_filesystem !== undefined)) {
    throw new Error('fat_filesystem.backend must be internal_flash, sdmmc or sdspi; omit the section for library-only mode.');
  }
  emit(args, 'fat-backend', backend);
  emitFields(args, fat, [['mount_path', 'fat-mount-path', '/fat'], ['partition_label', 'fat-partition-label', 'storage'],
    ['partition_size_kib', 'fat-partition-size-kib', 512]], 'fat_filesystem');
  const content = value(fat, 'content_directory', '', 'fat_filesystem');
  if (content) {emit(args, 'fat-content-directory', inputPath(content, project.root));} else {args.push('--no-fat-content');}
  for (const bus of ['sdmmc', 'sdspi'] as const) {
    const fields: readonly Field[] = bus === 'sdmmc'
      ? [['width', 'fat-sdmmc-width', 1], ['slot', 'fat-sdmmc-slot', -1], ...['clk', 'cmd', 'd0', 'd1', 'd2', 'd3'].map(key => [key, `fat-sdmmc-${key}`, -1] as Field)]
      : [['host', 'fat-sdspi-host', 2], ...['clk', 'mosi', 'miso', 'cs'].map(key => [key, `fat-sdspi-${key}`, -1] as Field)];
    emitFields(args, section(fat, bus, fields.map(([key]) => key), `fat_filesystem.${bus}`), fields, `fat_filesystem.${bus}`);
  }
  const ota = mapping(services.ota_manager, 'services.ota_manager');
  const http = mapping(services.http_service, 'services.http_service');
  emit(args, 'ota-ca-certificate', inputPath(value(ota, 'ca_certificate', '', 'services.ota_manager'), project.root));
  emit(args, 'http-server-certificate', inputPath(value(http, 'server_certificate', '', 'services.http_service'), project.root));

  const secret = async (settings: Values, key: string, flag: string, label: string, metadataKey: string, canonical: string, canClear: boolean): Promise<void> => {
    const requested = value(settings, key, '', label);
    // HTTP private paths are intentionally absent from metadata. Their fixed
    // ignored project-local filenames are the native loader's stored contract.
    const recorded = typeof metadata[metadataKey] === 'string' ? metadata[metadataKey] as string : '';
    const previous = recorded || (await isFile(path.join(project.root, canonical)) ? canonical : '');
    if (sameReference(requested, previous, project.root)) {return;}
    if (!requested && previous && !canClear) {
      throw new Error(`${label}.${key} was cleared, but Project Creator preserves its stored MQTT password. Remove the stored private file/reference outside regeneration or keep its path; no project files were changed.`);
    }
    emit(args, flag, inputPath(requested, project.root));
  };
  await secret(mqtt, 'password_file', 'mqtt-password-file', 'mqtt', 'mqtt_password_file', '.espos/secrets/mqtt-password.txt', false);
  await secret(http, 'private_key_file', 'http-private-key-file', 'services.http_service', 'http_private_key_file', '.espos/secrets/http-key.pem', true);
  await secret(http, 'token_file', 'http-token-file', 'services.http_service', 'http_token_file', '.espos/secrets/http-token.txt', true);
  return args;
}
