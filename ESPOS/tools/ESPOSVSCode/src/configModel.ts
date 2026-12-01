import {isAlias, isMap, parseDocument} from 'yaml';
import type {Document} from 'yaml';

export type ConfigFieldType = 'boolean' | 'string' | 'integer' | 'number' | 'enum' | 'json';
export interface ConfigField {
  path: string[];
  label: string;
  description: string;
  type: ConfigFieldType;
  value: unknown;
  default?: unknown;
  options?: {value: unknown; label: string}[];
  minimum?: number;
  maximum?: number;
  multipleOf?: number;
  minLength?: number;
  maxLength?: number;
  pattern?: string;
  required?: boolean;
  configured?: boolean;
  readOnly?: boolean;
  secret?: boolean;
  browse?: 'file' | 'directory';
  hint?: string;
}
export interface ConfigSection {
  id: string;
  title: string;
  description: string;
  fields: ConfigField[];
}

type Schema = Record<string, unknown>;
interface FieldDefinition {path: string[]; schema: Schema; required: boolean; section: string;}
interface Edit {path: string[]; value?: unknown; remove: boolean;}
const blocked = new Set(['__proto__', 'constructor', 'prototype']);
const labels: Record<string, string> = {
  espos: 'ESP-OS', wifi: 'Wi-Fi', lvgl: 'LVGL', mqtt: 'MQTT', sntp: 'SNTP', ddns: 'DDNS', upnp: 'UPnP',
  i2c: 'I2C', id: 'ID', uuid: 'UUID', tls: 'TLS', ca: 'CA', http: 'HTTP', mdns: 'mDNS', ota: 'OTA', api: 'API',
  url: 'URL', nvs: 'NVS', fat: 'FAT', sdmmc: 'SDMMC', sdspi: 'SDSPI', psram: 'PSRAM', ram: 'RAM', gpio: 'GPIO',
  ttl: 'TTL', mib: 'MiB', kib: 'KiB', ms: '(ms)', amqp: 'AMQP', coap: 'CoAP', dds: 'DDS', lwm2m: 'LwM2M',
  websocket: 'WebSocket', esphome: 'ESPHome', grasp: 'Grasp', vault: 'Vault', json: 'JSON', pkcs11: 'PKCS11',
};
const sectionInfo: Record<string, {id: string; title: string}> = {
  espos: {id: 'project', title: 'Project'}, libraries: {id: 'libraries', title: 'Libraries'},
  lvgl: {id: 'lvgl', title: 'LVGL Display'}, boot_screen: {id: 'boot_screen', title: 'Boot Screen'},
  wifi: {id: 'wifi', title: 'Wi-Fi'}, mqtt: {id: 'mqtt', title: 'MQTT'}, sntp: {id: 'sntp', title: 'Time Synchronization'},
  ddns: {id: 'ddns', title: 'Dynamic DNS'}, upnp: {id: 'upnp', title: 'UPnP'},
  services: {id: 'services', title: 'Application Services'}, fat_filesystem: {id: 'storage', title: 'FAT Storage'},
  trace: {id: 'trace', title: 'Tracing'}, i2c: {id: 'i2c', title: 'I2C Buses'}, drivers: {id: 'drivers', title: 'Sensor Drivers'},
};
const sectionOrder = ['project', 'hardware', 'libraries', 'lvgl', 'boot_screen', 'wifi', 'mqtt', 'sntp', 'ddns',
  'upnp', 'services', 'storage', 'trace', 'i2c', 'drivers', 'advanced'];

function record(value: unknown): Schema {
  return value !== null && typeof value === 'object' && !Array.isArray(value) ? value as Schema : {};
}
function own(value: Schema, key: string): boolean {return Object.prototype.hasOwnProperty.call(value, key);}
function copy<T>(value: T): T {
  if (value === undefined) {return value;}
  return JSON.parse(JSON.stringify(value)) as T;
}
function equal(a: unknown, b: unknown): boolean {
  if (a === b) {return true;}
  if (Array.isArray(a) && Array.isArray(b)) {
    return a.length === b.length && a.every((item, index) => equal(item, b[index]));
  }
  if (a !== null && b !== null && typeof a === 'object' && typeof b === 'object' && !Array.isArray(a) && !Array.isArray(b)) {
    const left = Object.keys(a); const right = Object.keys(b);
    return left.length === right.length && left.every(key => own(b as Schema, key) && equal((a as Schema)[key], (b as Schema)[key]));
  }
  return false;
}
function humanize(value: string): string {
  return value.split('_').map(part => labels[part.toLowerCase()] ?? (part.charAt(0).toUpperCase() + part.slice(1))).join(' ');
}
function checkedPath(value: readonly string[]): string[] {
  if (!Array.isArray(value) || !value.length || value.some(part => typeof part !== 'string' || !part || blocked.has(part))) {
    throw new Error('Use a known configuration field path without prototype properties.');
  }
  return [...value];
}
function fieldKey(value: readonly string[]): string {return JSON.stringify(value);}
function parse(text: string): Document {
  const document = parseDocument(text, {uniqueKeys: true, prettyErrors: false, keepSourceTokens: true});
  if (document.errors.length) {throw new Error(`Invalid YAML: ${document.errors[0].message}`);}
  if (!isMap(document.contents) || !isMap(document.get('espos', true))) {
    throw new Error('The configuration must be a YAML mapping containing an espos mapping.');
  }
  // Bound aliases before any values are exposed to the editor. This is read-only.
  document.toJS({maxAliasCount: 50});
  return document;
}

/** Comment-preserving, schema-bound edits for the embedded Project Creator.
 *
 * No default is written merely by opening the editor. Only known schema leaf
 * fields are writable; an array or an open record is edited as one JSON value.
 * Filesystem checks, hardware constraints and dependencies remain the native
 * validator's responsibility. This class never reads files or starts a process.
 */
export class ConfigEditorModel {
  private readonly original: Document;
  private current: Document;
  private readonly definitions = new Map<string, FieldDefinition>();
  private readonly edits = new Map<string, Edit>();
  private readonly rootSchema: Schema;
  private readonly data = new WeakMap<Document, unknown>();

  constructor(private readonly text: string, schema: unknown) {
    this.original = parse(text);
    this.current = this.original.clone();
    this.rootSchema = record(schema);
    if (!Object.keys(record(this.rootSchema.properties)).length) {throw new Error('The configuration schema has no editable properties.');}
    this.collect(this.rootSchema, [], false);
  }

  get dirty(): boolean {return this.edits.size > 0;}
  get fields(): ConfigField[] {return this.sections.flatMap(section => section.fields);}

  /** Independent snapshots: callers may format values without mutating the model. */
  get sections(): ConfigSection[] {
    const sections = new Map<string, ConfigSection>();
    for (const definition of this.definitions.values()) {
      const root = definition.path[0];
      const info = sectionInfo[root] ?? {id: 'advanced', title: 'Advanced'};
      let section = sections.get(info.id);
      if (!section) {
        section = {id: info.id, title: info.title,
          description: String(this.resolve(record(record(this.rootSchema.properties)[root])).description ?? ''), fields: []};
        sections.set(info.id, section);
      }
      section.fields.push(this.snapshot(definition));
    }
    return [...sections.values()].sort((a, b) => sectionOrder.indexOf(a.id) - sectionOrder.indexOf(b.id));
  }

  /** Set a typed scalar, or a structured/JSON-text value for a JSON field. */
  set(path: string[], value: unknown): void {
    const definition = this.definition(path);
    if (this.type(definition.schema) === 'json' && typeof value === 'string') {
      try {value = JSON.parse(value);} catch {throw new Error(`${path.join('.')}: enter valid JSON.`);}
    }
    this.jsonValue(value, path.join('.'));
    this.validate(value, definition.schema, path.join('.'));
    const key = fieldKey(path);
    if (this.has(this.original, path) && equal(this.value(this.original, path), value)) {this.edits.delete(key);}
    else {this.edits.set(key, {path: [...path], value: copy(value), remove: false});}
    this.rebuild();
  }

  /** Remove an explicit optional value so native defaults apply again. */
  unset(path: string[]): void {
    const definition = this.definition(path);
    if (definition.required) {throw new Error(`${path.join('.')} is required and cannot be removed.`);}
    const key = fieldKey(path);
    if (!this.has(this.original, path)) {this.edits.delete(key);}
    else {this.edits.set(key, {path: [...path], remove: true});}
    this.rebuild();
  }

  serialize(): string {return this.dirty ? this.current.toString({lineWidth: 0}) : this.text;}

  private definition(path: string[]): FieldDefinition {
    const valid = checkedPath(path);
    const definition = this.definitions.get(fieldKey(valid));
    if (!definition) {throw new Error(`${valid.join('.')} is not an editable schema field.`);}
    return definition;
  }
  private resolve(schema: Schema, seen = new Set<string>()): Schema {
    if (!own(schema, '$ref')) {return schema;}
    const reference = schema.$ref;
    if (typeof reference !== 'string' || !reference.startsWith('#/') || seen.has(reference)) {
      throw new Error('The editor schema contains an unsupported or recursive reference.');
    }
    seen.add(reference);
    let target: unknown = this.rootSchema;
    for (const key of reference.slice(2).split('/').map(item => item.replace(/~1/g, '/').replace(/~0/g, '~'))) {
      if (blocked.has(key) || !own(record(target), key)) {throw new Error('The editor schema contains an invalid reference.');}
      target = record(target)[key];
    }
    const {$ref: ignored, ...siblings} = schema;
    return {...this.resolve(record(target), seen), ...siblings};
  }
  private collect(input: Schema, path: string[], required: boolean): void {
    const schema = this.resolve(input);
    const properties = record(schema.properties);
    if ((schema.type === 'object' || Object.keys(properties).length) && Object.keys(properties).length) {
      const mandatory = Array.isArray(schema.required) ? schema.required : [];
      for (const [name, child] of Object.entries(properties)) {
        const next = checkedPath([...path, name]);
        this.collect(record(child), next, mandatory.includes(name));
      }
    } else if (path.length) {
      this.definitions.set(fieldKey(path), {path, schema, required, section: sectionInfo[path[0]]?.id ?? 'advanced'});
    }
  }
  private type(schema: Schema): ConfigFieldType {
    if (Array.isArray(schema.enum)) {return 'enum';}
    return ['boolean', 'string', 'integer', 'number'].includes(String(schema.type)) ? schema.type as ConfigFieldType : 'json';
  }
  private value(document: Document, path: string[]): unknown {
    if (!this.data.has(document)) {this.data.set(document, document.toJS({maxAliasCount: 50}));}
    let value = this.data.get(document);
    for (const part of path) {value = record(value)[part];}
    return value;
  }
  private has(document: Document, path: string[]): boolean {
    if (!this.data.has(document)) {this.data.set(document, document.toJS({maxAliasCount: 50}));}
    let value = this.data.get(document);
    for (const part of path) {
      if (!own(record(value), part)) {return false;}
      value = record(value)[part];
    }
    return true;
  }
  private fallback(definition: FieldDefinition): unknown {
    const path = definition.path.join('.');
    if (path === 'wifi.enabled') {return (this.value(this.current, ['espos', 'profile']) ?? 'full') === 'full';}
    const crowpanel = this.value(this.current, ['lvgl', 'board']) === 'crowpanel_advance_7_s3';
    const display: Record<string, unknown> = {
      'lvgl.width': crowpanel ? 800 : 1024, 'lvgl.height': crowpanel ? 480 : 600,
      'lvgl.buffer_lines': crowpanel ? 40 : 16, 'lvgl.double_buffer': crowpanel,
    };
    if (own(display, path)) {return display[path];}
    if (path === 'mqtt.port') {return (this.value(this.current, ['mqtt', 'tls']) ?? true) ? 8883 : 1883;}
    return definition.schema.default;
  }
  private snapshot(definition: FieldDefinition): ConfigField {
    const {path, schema, required} = definition;
    const configured = this.has(this.current, path);
    const fallback = this.fallback(definition);
    const field: ConfigField = {path: [...path], label: path.slice(1).map(humanize).join(' · ') || humanize(path[0]),
      description: String(schema.description ?? ''), type: this.type(schema),
      value: copy(configured ? this.value(this.current, path) : fallback), required, configured};
    if (fallback !== undefined) {field.default = copy(fallback);}
    if (Array.isArray(schema.enum)) {field.options = schema.enum.map(value => ({value: copy(value), label: typeof value === 'string' ? humanize(value) : String(value)}));}
    for (const key of ['minimum', 'maximum', 'multipleOf', 'minLength', 'maxLength'] as const) {
      if (typeof schema[key] === 'number') {field[key] = schema[key] as number;}
    }
    if (typeof schema.pattern === 'string') {field.pattern = schema.pattern;}
    const name = path.at(-1) ?? '';
    if (name === 'content_directory') {field.browse = 'directory';}
    if (['logo', 'password_file', 'ca_certificate', 'server_certificate', 'private_key_file', 'token_file'].includes(name)) {field.browse = 'file';}
    if (/password|private_key|token/.test(name)) {field.secret = true;}
    if (field.browse) {field.hint = 'Paths may be absolute or relative to the project YAML file.';}
    if (field.type === 'json') {field.hint = 'Edit this list or record as JSON; native validation checks dependencies and hardware routing.';}
    for (let length = 1; length < path.length; length++) {
      if (isAlias(this.current.getIn(path.slice(0, length), true))) {
        field.readOnly = true;
        field.hint = 'This section uses a YAML alias. Edit it in YAML to preserve the shared section.';
        break;
      }
    }
    return field;
  }
  private rebuild(): void {
    const next = this.original.clone();
    try {
      for (const edit of this.edits.values()) {
        // Never rewrite an alias target as an incidental effect of another field.
        for (let length = 1; length < edit.path.length; length++) {
          const parent = next.getIn(edit.path.slice(0, length), true);
          if (isAlias(parent)) {throw new Error('Edit this aliased section in YAML before changing its fields.');}
          if (parent !== undefined && !isMap(parent)) {throw new Error('The parent section must be a YAML mapping; fix it in YAML first.');}
        }
        if (edit.remove) {next.deleteIn(edit.path);} else {next.setIn(edit.path, copy(edit.value));}
      }
    } catch (error) {
      // Roll back the proposed edit as well as the AST if a malformed parent or
      // alias prevents the operation. Reconstruct edits from the current tree.
      this.edits.clear();
      for (const definition of this.definitions.values()) {
        const path = definition.path;
        const original = this.has(this.original, path); const current = this.has(this.current, path);
        if (current && (!original || !equal(this.value(this.original, path), this.value(this.current, path)))) {
          this.edits.set(fieldKey(path), {path: [...path], value: copy(this.value(this.current, path)), remove: false});
        } else if (original && !current) {this.edits.set(fieldKey(path), {path: [...path], remove: true});}
      }
      throw error;
    }
    this.current = next;
  }
  private jsonValue(value: unknown, label: string, seen = new Set<object>(), depth = 0): void {
    if (value === null || typeof value === 'string' || typeof value === 'boolean' || (typeof value === 'number' && Number.isFinite(value))) {return;}
    if (!value || typeof value !== 'object' || depth > 64 || seen.has(value)) {throw new Error(`${label}: use a finite, non-cyclic JSON value.`);}
    const prototype = Object.getPrototypeOf(value);
    if (!Array.isArray(value) && prototype !== Object.prototype && prototype !== null) {throw new Error(`${label}: use plain JSON objects.`);}
    if (Array.isArray(value) && Object.keys(value).length !== value.length) {throw new Error(`${label}: sparse arrays and extra array properties are not JSON values.`);}
    seen.add(value);
    for (const [key, item] of Object.entries(value)) {
      if (blocked.has(key)) {throw new Error(`${label}: prototype properties cannot be edited.`);}
      this.jsonValue(item, `${label}.${key}`, seen, depth + 1);
    }
    seen.delete(value);
  }
  private validate(value: unknown, input: Schema, label: string): void {
    const schema = this.resolve(input);
    const fail = (message: string): never => {throw new Error(`${label}: ${message}`);};
    if (own(schema, 'const') && !equal(value, schema.const)) {fail('value does not match the required constant.');}
    if (Array.isArray(schema.enum) && !schema.enum.some(item => equal(item, value))) {fail('choose one of the listed options.');}
    const type = schema.type;
    if (type === 'boolean' && typeof value !== 'boolean') {fail('must be a boolean.');}
    if (type === 'string' && typeof value !== 'string') {fail('must be a string.');}
    if (type === 'number' && (typeof value !== 'number' || !Number.isFinite(value))) {fail('must be a finite number.');}
    if (type === 'integer' && (typeof value !== 'number' || !Number.isInteger(value))) {fail('must be an integer.');}
    if (type === 'array' && !Array.isArray(value)) {fail('must be an array.');}
    if (type === 'object' && (value === null || typeof value !== 'object' || Array.isArray(value))) {fail('must be an object.');}
    if (type === 'null' && value !== null) {fail('must be null.');}
    if (typeof value === 'number') {
      if (typeof schema.minimum === 'number' && value < schema.minimum) {fail(`must be at least ${schema.minimum}.`);}
      if (typeof schema.maximum === 'number' && value > schema.maximum) {fail(`must be at most ${schema.maximum}.`);}
      if (typeof schema.multipleOf === 'number' && Math.abs(value / schema.multipleOf - Math.round(value / schema.multipleOf)) > 1e-9) {fail(`must be a multiple of ${schema.multipleOf}.`);}
    }
    if (typeof value === 'string') {
      const length = Array.from(value).length;
      if (typeof schema.minLength === 'number' && length < schema.minLength) {fail(`must contain at least ${schema.minLength} characters.`);}
      if (typeof schema.maxLength === 'number' && length > schema.maxLength) {fail(`must contain at most ${schema.maxLength} characters.`);}
      if (typeof schema.pattern === 'string' && !new RegExp(schema.pattern).test(value)) {fail('does not match the expected format.');}
    }
    if (Array.isArray(value)) {
      if (typeof schema.minItems === 'number' && value.length < schema.minItems) {fail(`must contain at least ${schema.minItems} items.`);}
      if (typeof schema.maxItems === 'number' && value.length > schema.maxItems) {fail(`must contain at most ${schema.maxItems} items.`);}
      if (schema.items && !Array.isArray(schema.items)) {value.forEach((item, index) => this.validate(item, record(schema.items), `${label}[${index}]`));}
    } else if (value !== null && typeof value === 'object') {
      const data = value as Schema; const properties = record(schema.properties);
      if (Array.isArray(schema.required)) {
        for (const required of schema.required) {if (typeof required === 'string' && !own(data, required)) {fail(`${required} is required.`);}}
      }
      for (const [key, item] of Object.entries(data)) {
        if (own(properties, key)) {this.validate(item, record(properties[key]), `${label}.${key}`);}
        else if (schema.additionalProperties === false) {fail(`${key} is not supported.`);}
        else if (typeof schema.additionalProperties === 'object') {this.validate(item, record(schema.additionalProperties), `${label}.${key}`);}
      }
    }
    const accepts = (candidate: unknown): boolean => {try {this.validate(value, record(candidate), label); return true;} catch {return false;}};
    if (Array.isArray(schema.allOf) && !schema.allOf.every(accepts)) {fail('does not satisfy all required constraints.');}
    if (Array.isArray(schema.anyOf) && !schema.anyOf.some(accepts)) {fail('does not match an allowed value.');}
    if (Array.isArray(schema.oneOf) && schema.oneOf.filter(accepts).length !== 1) {fail('does not match exactly one allowed value.');}
    if (schema.not && accepts(schema.not)) {fail('this value is reserved or not allowed.');}
  }
}
