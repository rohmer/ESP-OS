import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import {parse} from 'yaml';
import {ConfigEditorModel, ConfigField} from '../configModel';

const schema = JSON.parse(readFileSync(path.resolve(__dirname, '../../schemas/espos.schema.json'), 'utf8'));
const source = '# ESP-OS project\nespos:\n  name: sample\n  profile: full\n';
function field(model: ConfigEditorModel, name: string): ConfigField {
  const value = model.fields.find(item => item.path.join('.') === name);
  assert.ok(value, `Missing editor field: ${name}`);
  return value;
}

test('opening a source or generated YAML preserves all text exactly without materializing defaults', () => {
  const text = '\uFEFF# local branding\r\nespos:\r\n  name: sample # keep this\r\nunknown: "secret: literal # text"\r\n';
  const model = new ConfigEditorModel(text, schema);
  assert.equal(model.dirty, false);
  assert.equal(model.serialize(), text);
  assert.equal(field(model, 'libraries.grasp').value, true);
  assert.equal(field(model, 'libraries.grasp').configured, false);
  assert.equal(field(model, 'espos.name').required, true);
  assert.equal(field(model, 'espos.profile').value, 'full');
  assert.equal(field(model, 'wifi.enabled').value, true);
  assert.equal(model.serialize(), text, 'reading the complete form must never rewrite YAML');
});

test('every known schema field has an editor control, including nested service and SD settings', () => {
  const model = new ConfigEditorModel(source, schema);
  const names = new Set(model.fields.map(item => item.path.join('.')));
  const expected: string[] = [];
  const walk = (node: Record<string, unknown>, segments: string[]): void => {
    const properties = node.properties as Record<string, Record<string, unknown>> | undefined;
    if (properties && Object.keys(properties).length) {
      for (const [key, value] of Object.entries(properties)) {walk(value, [...segments, key]);}
    } else {expected.push(segments.join('.'));}
  };
  walk(schema, []);
  assert.deepEqual([...names].sort(), expected.sort());
  assert.equal(model.sections.length, 14);
  assert.equal(model.sections[0].id, 'project');
  assert.equal(field(model, 'services.http_service.port').type, 'integer');
  assert.equal(field(model, 'fat_filesystem.sdmmc.d0').default, -1, 'resolve defaults through schema references');
  assert.equal(field(model, 'boot_screen.colors.background').default, '#091722', 'keep $ref sibling defaults');
  assert.equal(field(model, 'drivers').type, 'json');
  assert.equal(field(model, 'i2c').type, 'json');
});

test('conditional defaults follow the selected profile, board and TLS without writing dependent fields', () => {
  const model = new ConfigEditorModel(source, schema);
  assert.deepEqual(['lvgl.width', 'lvgl.height', 'lvgl.buffer_lines', 'lvgl.double_buffer'].map(name => field(model, name).value), [1024, 600, 16, false]);
  assert.equal(field(model, 'mqtt.port').value, 8883);
  model.set(['espos', 'profile'], 'minimal');
  assert.equal(field(model, 'wifi.enabled').value, false);
  model.set(['lvgl', 'board'], 'crowpanel_advance_7_s3');
  assert.deepEqual(['lvgl.width', 'lvgl.height', 'lvgl.buffer_lines', 'lvgl.double_buffer'].map(name => field(model, name).value), [800, 480, 40, true]);
  model.set(['mqtt', 'tls'], false);
  assert.equal(field(model, 'mqtt.port').default, 1883);
  const value = parse(model.serialize());
  assert.deepEqual(value.lvgl, {board: 'crowpanel_advance_7_s3'});
  assert.deepEqual(value.mqtt, {tls: false});
  assert.equal(value.wifi, undefined);
  model.set(['mqtt', 'port'], 1234);
  model.set(['mqtt', 'tls'], true);
  assert.equal(field(model, 'mqtt.port').value, 1234, 'explicit values win over changing defaults');
});

test('changing a known field retains comments, unknown mappings, secrets and quoted colors', () => {
  const text = `${source}# Local extensions are application-owned\ncustom:\n  password: 'a:#literal value' # do not rewrite\nboot_screen:\n  colors:\n    background: "#091722" # panel background\nmqtt:\n  password_file: '.secrets/password with spaces'\n`;
  const model = new ConfigEditorModel(text, schema);
  model.set(['espos', 'name'], 'new_name');
  assert.equal(model.dirty, true);
  const output = model.serialize();
  assert.match(output, /# Local extensions are application-owned/);
  assert.match(output, /password: 'a:#literal value' # do not rewrite/);
  assert.match(output, /background: "#091722" # panel background/);
  assert.match(output, /password_file: '\.secrets\/password with spaces'/);
  assert.equal(parse(output).custom.password, 'a:#literal value');
  assert.equal(parse(output).espos.name, 'new_name');
});

test('unset restores defaults and reverting edits restores the byte-identical original', () => {
  const text = `${source}mqtt:\n  port: 1883 # local broker\n  tls: false\n`;
  const model = new ConfigEditorModel(text, schema);
  model.set(['mqtt', 'port'], 1883);
  assert.equal(model.dirty, false, 'setting the original value is a no-op');
  model.set(['mqtt', 'port'], 8883);
  assert.equal(model.dirty, true);
  model.set(['mqtt', 'port'], 1883);
  assert.equal(model.dirty, false);
  assert.equal(model.serialize(), text);
  model.set(['sntp', 'enabled'], false);
  assert.equal(field(model, 'sntp.enabled').configured, true, 'an explicit default is still a deliberate edit');
  model.unset(['sntp', 'enabled']);
  assert.equal(model.dirty, false);
  assert.equal(model.serialize(), text, 'undoing a new section must not leave an empty YAML mapping');
  model.unset(['mqtt', 'port']);
  assert.equal(field(model, 'mqtt.port').value, 1883);
  assert.equal(field(model, 'mqtt.port').configured, false);
  assert.equal(parse(model.serialize()).mqtt.port, undefined);
  assert.throws(() => model.unset(['espos', 'name']), /required/);
});

test('set strictly checks scalar types, enum values, formats and numeric boundaries', () => {
  const model = new ConfigEditorModel(source, schema);
  const invalid: [string[], unknown][] = [
    [['wifi', 'enabled'], 'true'], [['wifi', 'enabled'], 1], [['espos', 'name'], 1],
    [['espos', 'name'], 'Name with spaces'], [['espos', 'profile'], 'tiny'],
    [['mqtt', 'port'], '1883'], [['mqtt', 'port'], 0], [['mqtt', 'port'], 65536],
    [['mqtt', 'port'], 1883.5], [['mqtt', 'port'], Infinity], [['mqtt', 'port'], NaN],
    [['lvgl', 'rotation'], 45], [['lvgl', 'width'], 63], [['lvgl', 'width'], 4097],
    [['boot_screen', 'colors', 'background'], '#12345'], [['fat_filesystem', 'partition_size_kib'], 65],
    [['services', 'ota_manager', 'slot_size_kib'], 513], [['services', 'runtime_settings', 'namespace'], 'espos_secrets'],
  ];
  for (const [path, value] of invalid) {assert.throws(() => model.set(path, value), path.join('.'));}
  assert.equal(model.dirty, false, 'invalid edits must never alter model state');
  model.set(['mqtt', 'port'], 65535);
  model.set(['boot_screen', 'colors', 'background'], '#ABCDEF');
  model.set(['services', 'ota_manager', 'slot_size_kib'], 0);
  model.set(['services', 'ota_manager', 'slot_size_kib'], 512);
  assert.equal(parse(model.serialize()).services.ota_manager.slot_size_kib, 512);
});

test('JSON controls validate complete list items and accept parsed values or JSON text', () => {
  const model = new ConfigEditorModel(source, schema);
  model.set(['i2c'], '[{"id":"sensors","sda":8,"scl":9,"frequency":100000}]');
  model.set(['drivers'], [{platform: 'sht4x', id: 'temperature', i2c_id: 'sensors', address: 68}]);
  const before = model.serialize();
  const invalid = ['not JSON', '{}', '[{"id":"bus","sda":8}]', '[{"id":"bus","sda":"8","scl":9}]',
    '[{"id":"a","sda":1,"scl":2},{"id":"b","sda":3,"scl":4},{"id":"c","sda":5,"scl":6}]'];
  for (const value of invalid) {assert.throws(() => model.set(['i2c'], value));}
  assert.throws(() => model.set(['drivers'], [{platform: 'adc', id: 'sensor', i2c_id: 'sensors'}]), /listed options/);
  assert.equal(model.serialize(), before);
  assert.equal(field(model, 'i2c').value instanceof Array, true);
  assert.equal(parse(before).drivers[0].platform, 'sht4x');
});

test('only known leaf paths can be changed; prototype paths and non-JSON data are blocked', () => {
  const model = new ConfigEditorModel(source, schema);
  for (const key of ['__proto__', 'constructor', 'prototype']) {
    assert.throws(() => model.set([key, 'polluted'], true), /prototype/);
    assert.throws(() => model.unset(['mqtt', key]), /prototype/);
  }
  assert.throws(() => model.set([], true), /known configuration/);
  assert.throws(() => model.set(['wifi'], {enabled: true}), /not an editable/);
  assert.throws(() => model.set(['unknown', 'value'], 1), /not an editable/);
  assert.throws(() => model.unset(['i2c', '0']), /not an editable/);
  const cycle: unknown[] = []; cycle.push(cycle);
  for (const value of [undefined, new Date(), [undefined], [() => true], cycle, new Array(2), JSON.parse('[{"__proto__":{"polluted":true}}]')]) {
    assert.throws(() => model.set(['i2c'], value));
  }
  assert.equal(model.dirty, false);
  assert.equal(({} as Record<string, unknown>).polluted, undefined);
});

test('snapshots are independent and expose useful path, secret and acronym metadata', () => {
  const model = new ConfigEditorModel(source, schema);
  assert.equal(field(model, 'mqtt.password_file').browse, 'file');
  assert.equal(field(model, 'mqtt.password_file').secret, true);
  assert.equal(field(model, 'services.http_service.private_key_file').secret, true);
  assert.equal(field(model, 'fat_filesystem.content_directory').browse, 'directory');
  assert.match(field(model, 'lvgl.draw_buffers_in_psram').label, /PSRAM/);
  assert.equal(field(model, 'mqtt.client_id').label, 'Client ID');
  const first = field(model, 'i2c');
  (first.value as unknown[]).push({id: 'external_mutation'});
  first.path.push('unexpected');
  assert.deepEqual(field(model, 'i2c').value, []);
  assert.deepEqual(field(model, 'i2c').path, ['i2c']);
  const options = field(model, 'espos.profile').options;
  assert.deepEqual(options, [{value: 'minimal', label: 'Minimal'}, {value: 'full', label: 'Full'}]);
  options?.push({value: 'invalid', label: 'Invalid'});
  assert.equal(field(model, 'espos.profile').options?.length, 2);
  assert.equal(model.dirty, false);
});

test('known aliases are displayed accurately and blocked edits preserve shared sections', () => {
  const model = new ConfigEditorModel(`${source}custom_wifi: &network\n  enabled: false\nwifi: *network\n`, schema);
  assert.equal(field(model, 'wifi.enabled').value, false);
  assert.equal(field(model, 'wifi.enabled').readOnly, true);
  model.set(['espos', 'name'], 'changed');
  const before = model.serialize();
  assert.throws(() => model.set(['wifi', 'enabled'], true), /aliased section/);
  assert.equal(model.serialize(), before, 'failed alias edits must keep earlier valid edits');
  assert.equal(parse(model.serialize()).custom_wifi.enabled, false);
});

test('invalid known parent mappings cannot be overwritten incidentally', () => {
  const model = new ConfigEditorModel(`${source}mqtt: preserve-this-invalid-value\n`, schema);
  model.set(['espos', 'name'], 'changed');
  const before = model.serialize();
  assert.throws(() => model.set(['mqtt', 'port'], 1883), /parent section/);
  assert.equal(model.serialize(), before);
  assert.equal(field(model, 'espos.name').value, 'changed');
  assert.equal(parse(before).mqtt, 'preserve-this-invalid-value');
});

test('malformed YAML, duplicate keys and missing/non-mapping espos are rejected', () => {
  for (const text of ['', '- item', 'wifi: {}', 'espos: null', 'espos: []', 'espos: [broken',
    'espos:\n  name: first\n  name: duplicate\n']) {
    assert.throws(() => new ConfigEditorModel(text, schema));
  }
  assert.doesNotThrow(() => new ConfigEditorModel('espos: {}\n', schema), 'a missing required value can be repaired in the editor');
});

test('open record schema fields use JSON controls with recursive validation', () => {
  const custom = {type: 'object', properties: {espos: {type: 'object', properties: {name: {type: 'string'}}},
    records: {type: 'object', additionalProperties: {type: 'integer', minimum: 0}}}};
  const model = new ConfigEditorModel('espos:\n  name: sample\n', custom);
  assert.equal(field(model, 'records').type, 'json');
  assert.equal(model.sections.at(-1)?.id, 'advanced');
  model.set(['records'], '{"first":1,"second":2}');
  assert.throws(() => model.set(['records'], {first: '1'}), /integer/);
  assert.throws(() => model.set(['records'], {first: -1}), /at least/);
  assert.deepEqual(parse(model.serialize()).records, {first: 1, second: 2});
});
