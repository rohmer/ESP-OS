import {spawn} from 'node:child_process';
import * as path from 'node:path';

export interface CapturedPlan {executable: string; args: string[]; cwd: string;}
/** Termination is confined to the process tree/session created for this call. */
export function captureProcess(plan: CapturedPlan, signal?: AbortSignal, options: {timeoutMs?: number; maxBytes?: number} = {}): Promise<string> {
  if (signal?.aborted) {return Promise.reject(new Error('Operation cancelled.'));}
  return new Promise((resolve, reject) => {
    const child = spawn(plan.executable, plan.args, {cwd: plan.cwd, windowsHide: true, shell: false,
      detached: process.platform !== 'win32', stdio: ['ignore', 'pipe', 'pipe']});
    let stdout = '', stderr = '', bytes = 0, failure: Error | undefined, finished = false;
    let forceTimer: NodeJS.Timeout | undefined;
    const stop = (reason: Error): void => {
      if (finished || failure) {return;}
      failure = reason;
      if (!child.pid) {return;}
      if (process.platform === 'win32') {
        const killer = spawn(path.join(process.env.SystemRoot ?? 'C:\\Windows', 'System32', 'taskkill.exe'),
          ['/PID', String(child.pid), '/T', '/F'], {windowsHide: true, shell: false, stdio: 'ignore'});
        killer.on('error', () => {child.kill();});
        killer.once('exit', code => {if (code && !finished) {child.kill();}});
      } else {try {process.kill(-child.pid, 'SIGTERM');} catch {child.kill();}}
      forceTimer = setTimeout(() => {
        if (finished || !child.pid) {return;}
        if (process.platform === 'win32') {child.kill('SIGKILL');}
        else {try {process.kill(-child.pid, 'SIGKILL');} catch {child.kill('SIGKILL');}}
      }, 2000);
    };
    const abort = (): void => stop(new Error('Operation cancelled.'));
    const timer = setTimeout(() => stop(new Error('Inspection timed out.')), options.timeoutMs ?? 10 * 60 * 1000);
    const receive = (text: string, error: boolean): void => {
      bytes += Buffer.byteLength(text);
      if (bytes > (options.maxBytes ?? 32 * 1024 * 1024)) {stop(new Error('Inspection output exceeded its size limit.')); return;}
      if (error) {stderr += text;} else {stdout += text;}
    };
    child.stdout?.setEncoding('utf8'); child.stderr?.setEncoding('utf8');
    child.stdout?.on('data', text => receive(String(text), false));
    child.stderr?.on('data', text => receive(String(text), true));
    signal?.addEventListener('abort', abort, {once: true});
    child.once('error', error => {failure ??= error;});
    child.once('close', code => {
      finished = true; clearTimeout(timer); clearTimeout(forceTimer); signal?.removeEventListener('abort', abort);
      if (failure) {reject(failure);}
      else if (code !== 0) {reject(new Error(stderr.trim().slice(-12000) || `Inspection exited with code ${code}.`));}
      else {resolve(stdout);}
    });
    if (signal?.aborted) {abort();}
  });
}
