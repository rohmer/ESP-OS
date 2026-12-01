import * as fs from 'node:fs/promises';
import * as path from 'node:path';
import {object} from './core';

export interface SizeRegion {name: string; used: number; total: number; free: number;}
export interface SizeRow {name: string; bytes: number; memory: Record<string, number>; delta?: number;}
export interface SizeReport {mapFile: string; target: string; totalBytes: number; regions: SizeRegion[]; components: SizeRow[]; files: SizeRow[]; previousTotal?: number;}
export interface AssetEntry {path: string; bytes: number; directory: boolean;}
export interface AssetPreview {directory: string; partitionBytes: number; sourceBytes: number; fileCount: number; entries: AssetEntry[]; issues: string[]; truncated: boolean;}
export interface SourceLocation {file: string; line: number; label: string;}

function number(value: unknown, label: string): number {
  if (typeof value !== 'number' || !Number.isFinite(value) || value < 0) {throw new Error(`Invalid ${label} in size report.`);}
  return value;
}
export function normalizeSize(raw: unknown, previous?: SizeReport): SizeReport {
  const data = object(raw), summary = object(data.summary);
  if (typeof data.mapFile !== 'string' || !Array.isArray(summary.layout)) {throw new Error('The selected SDK returned an unsupported size report.');}
  const rows = (input: unknown, old: SizeRow[] = []): SizeRow[] => {
    const baseline = new Map(old.map(row => [row.name, row.bytes]));
    const current = Object.entries(object(input)).map(([name, value]) => {
      const item = object(value);
      const memory = Object.fromEntries(Object.entries(object(item.memory_types)).map(([kind, entry]) => [kind, number(object(entry).size, 'memory usage')]));
      const bytes = number(item.size, 'component size');
      return {name, bytes, memory, ...(previous ? {delta: bytes - (baseline.get(name) ?? 0)} : {})};
    });
    if (previous) {
      const names = new Set(current.map(row => row.name));
      for (const row of old) {if (!names.has(row.name)) {current.push({name: row.name, bytes: 0, memory: {}, delta: -row.bytes});}}
    }
    return current.sort((a, b) => b.bytes - a.bytes || a.name.localeCompare(b.name));
  };
  return {mapFile: data.mapFile, target: typeof data.target === 'string' ? data.target : '',
    totalBytes: number(summary.total_size, 'total image size'),
    regions: summary.layout.map(value => {
      const region = object(value);
      if (typeof region.name !== 'string') {throw new Error('Invalid memory region name.');}
      if (typeof region.free !== 'number' || !Number.isFinite(region.free)) {throw new Error('Invalid free space in size report.');}
      return {name: region.name, used: number(region.used, 'region usage'), total: number(region.total, 'region capacity'), free: region.free};
    }), components: rows(data.components, previous?.components), files: rows(data.files, previous?.files),
    ...(previous ? {previousTotal: previous.totalBytes} : {})};
}

export function crashLocations(text: string): SourceLocation[] {
  const result: SourceLocation[] = [], seen = new Set<string>();
  const expression = /(?:[A-Za-z]:[\\/]|\/)[^\r\n<>"|]*?\.(?:cpp|cxx|cc|c|hpp|hxx|h|S):([1-9][0-9]*)/g;
  for (const match of text.matchAll(expression)) {
    const line = Number(match[1]), file = match[0].slice(0, -match[1].length - 1);
    const key = `${file}:${line}`;
    if (line > 2147483647 || seen.has(key)) {continue;}
    seen.add(key); result.push({file, line, label: `${path.basename(file)}:${line}`});
  }
  return result;
}

/** Count source bytes separately from FAT metadata, which the native image builder adds. */
export async function previewAssets(directory: string, partitionBytes: number, limit = 10000, signal?: AbortSignal): Promise<AssetPreview> {
  const cancelled = (): void => {if (signal?.aborted) {throw new Error('Asset preview cancelled.');}};
  cancelled();
  if (!path.isAbsolute(directory) || /[\x00-\x1f]/.test(directory)) {throw new Error('Choose an absolute asset directory.');}
  if (!Number.isSafeInteger(partitionBytes) || partitionBytes < 0) {throw new Error('Partition size must be a nonnegative byte count.');}
  const root = await fs.realpath(directory);
  if ((await fs.lstat(directory)).isSymbolicLink()) {throw new Error('Asset directories cannot be symbolic links or junctions.');}
  const result: AssetPreview = {directory: root, partitionBytes, sourceBytes: 0, fileCount: 0, entries: [], issues: [], truncated: false};
  const pending = [root]; let scanned = 0, hidden = false;
  while (pending.length) {
    cancelled();
    const current = pending.pop()!;
    const names = new Set<string>();
    for (const item of await fs.readdir(current, {withFileTypes: true})) {
      cancelled();
      if (++scanned > limit) {result.truncated = true; result.issues.push(`Preview stopped after ${limit} entries; totals are partial.`); return result;}
      const filename = path.join(current, item.name), relative = path.relative(root, filename);
      const info = await fs.lstat(filename);
      if (info.isSymbolicLink()) {result.issues.push(`Link or junction is unsupported: ${relative}`); continue;}
      const real = await fs.realpath(filename);
      const outside = path.relative(root, real);
      if (outside === '..' || outside.startsWith(`..${path.sep}`) || path.isAbsolute(outside)) {throw new Error(`Asset path redirects outside its directory: ${relative}`);}
      const folded = item.name.toLowerCase();
      if (names.has(folded)) {result.issues.push(`FAT names collide ignoring case: ${relative}`);}
      names.add(folded);
      if (!/^[\x20-\x7e]+$/.test(item.name) || /[<>:"/\\|?*]/.test(item.name) || /[ .]$/.test(item.name) || item.name.length > 255) {
        result.issues.push(`Unsupported native FAT image filename: ${relative}`);
      }
      if (info.isDirectory()) {pending.push(filename);}
      else if (info.isFile()) {result.sourceBytes += info.size; result.fileCount++;}
      else {result.issues.push(`Unsupported non-regular file: ${relative}`); continue;}
      if (result.entries.length < 2000) {result.entries.push({path: relative.replace(/\\/g, '/'), bytes: info.isFile() ? info.size : 0, directory: info.isDirectory()});}
      else {hidden = true;}
    }
  }
  if (partitionBytes && result.sourceBytes > partitionBytes) {result.issues.push('Source files already exceed the partition capacity before FAT metadata overhead.');}
  if (hidden) {result.issues.push('Only the first 2,000 entries are displayed; byte and file totals include all scanned entries.');}
  cancelled();
  return result;
}
