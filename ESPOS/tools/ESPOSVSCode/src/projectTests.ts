import * as vscode from 'vscode';
import * as path from 'node:path';
import {spawn} from 'node:child_process';
import {EspProject, projectKey} from './core';
import {discoverTestSuites, ProjectTestSuite, TestCommand} from './projectCatalog';

export interface ProjectTestHooks {
  projects(): Promise<EspProject[]>;
  source(project?: EspProject): Promise<string | undefined>;
  python(project: EspProject): Promise<string>;
  error(error: unknown): void;
}
/** Test Explorer starts only explicitly selected host suites. Discovery reads
 * bounded local metadata; it never configures firmware or opens a device. */
export class ProjectTests implements vscode.Disposable {
  readonly controller = vscode.tests.createTestController('espos.tests', 'ESP-OS Tests');
  private readonly suites = new Map<string, ProjectTestSuite>();
  private readonly disposables: vscode.Disposable[] = [];
  private disposed = false;
  private running = false;
  constructor(private readonly context: vscode.ExtensionContext, private readonly hooks: ProjectTestHooks) {
    this.controller.resolveHandler = () => this.refresh();
    this.disposables.push(this.controller,
      this.controller.createRunProfile('Run ESP-OS host tests', vscode.TestRunProfileKind.Run, (request, token) => this.run(request, token), true));
  }
  dispose(): void {this.disposed = true; for (const item of this.disposables) {item.dispose();}}
  async refresh(): Promise<void> {
    if (this.disposed || this.running) {return;}
    const roots = new Set<string>(); const found = new Map<string, ProjectTestSuite>();
    for (const project of await this.hooks.projects()) {
      try {
        const source = await this.hooks.source(project) ?? project.root;
        const canonical = projectKey(source);
        if (roots.has(canonical)) {continue;}
        roots.add(canonical);
        const suites = await discoverTestSuites(source, await this.hooks.python(project));
        for (const suite of suites) {found.set(`${canonical}:${suite.id}`, suite);}
      } catch (error) {this.hooks.error(error);}
    }
    const items = [...found].map(([id, suite]) => {
      const item = this.controller.createTestItem(id, suite.name, vscode.Uri.file(suite.sourceFile));
      item.description = `${suite.kind} · host only`;
      item.range = new vscode.Range(0, 0, 0, 0);
      return item;
    });
    if (!this.disposed) {this.suites.clear(); for (const [id, suite] of found) {this.suites.set(id, suite);} this.controller.items.replace(items);}
  }
  snapshot(): {id: string; name: string; kind: string; sourceFile: string}[] {
    return [...this.suites].map(([id, suite]) => ({id, name: suite.name, kind: suite.kind, sourceFile: suite.sourceFile}));
  }
  private async run(request: vscode.TestRunRequest, token: vscode.CancellationToken): Promise<void> {
    if (!vscode.workspace.isTrusted) {throw new Error('Trust this workspace before running project tests.');}
    if (this.running) {throw new Error('An ESP-OS test run is already active. Cancel it before starting another.');}
    const run = this.controller.createTestRun(request);
    const excluded = new Set(request.exclude?.map(item => item.id) ?? []);
    const selected: vscode.TestItem[] = [];
    const collect = (item: vscode.TestItem): void => {
      if (excluded.has(item.id)) {return;}
      if (this.suites.has(item.id)) {selected.push(item);}
      else {item.children.forEach(collect);}
    };
    if (request.include) {request.include.forEach(collect);} else {this.controller.items.forEach(collect);}
    selected.forEach(item => run.enqueued(item)); this.running = true;
    try {
      for (const item of selected) {
        if (token.isCancellationRequested) {run.skipped(item); continue;}
        const suite = this.suites.get(item.id)!; const start = Date.now(); run.started(item);
        try {
          let code = 0;
          for (const command of suite.commands) {
            if (token.isCancellationRequested) {break;}
            run.appendOutput(`\r\n> ${command.executable} ${command.args.map(value => JSON.stringify(value)).join(' ')}\r\n`, undefined, item);
            code = await this.command(command, token, value => run.appendOutput(value.replace(/\r?\n/g, '\r\n'), undefined, item));
            if (code !== 0) {break;}
          }
          if (token.isCancellationRequested) {run.skipped(item);}
          else if (code === 0) {run.passed(item, Date.now() - start);}
          else {const message = new vscode.TestMessage(`Host test process exited with code ${code}. See test output.`);
            message.location = new vscode.Location(vscode.Uri.file(suite.sourceFile), new vscode.Position(0, 0)); run.failed(item, message, Date.now() - start);}
        } catch (error) {
          if (token.isCancellationRequested) {run.skipped(item);} else {run.errored(item, new vscode.TestMessage(error instanceof Error ? error.message : String(error)), Date.now() - start);}
        }
      }
    } finally {this.running = false; run.end();}
  }
  private command(plan: TestCommand, token: vscode.CancellationToken, output: (value: string) => void): Promise<number> {
    return new Promise((resolve, reject) => {
      const child = spawn(plan.executable, plan.args, {cwd: plan.cwd, windowsHide: true, shell: false, detached: process.platform !== 'win32', stdio: ['ignore', 'pipe', 'pipe']});
      let cancelled = false;
      const stop = (): void => {
        cancelled = true;
        if (child.exitCode !== null || child.signalCode !== null || !child.pid) {return;}
        if (process.platform === 'win32') {
          const system = process.env.SystemRoot ?? 'C:\\Windows';
          const killer = spawn(path.join(system, 'System32/taskkill.exe'), ['/PID', String(child.pid), '/T', '/F'], {windowsHide: true, stdio: 'ignore'});
          killer.on('error', () => {child.kill();});
        } else {
          try {process.kill(-child.pid, 'SIGTERM');} catch {child.kill('SIGTERM');}
          setTimeout(() => {if (child.exitCode === null && child.signalCode === null && child.pid) {try {process.kill(-child.pid, 'SIGKILL');} catch {child.kill('SIGKILL');}}}, 2000).unref();
        }
      };
      const cancellation = token.onCancellationRequested(stop);
      if (token.isCancellationRequested) {stop();}
      child.stdout.on('data', data => output(data.toString('utf8'))); child.stderr.on('data', data => output(data.toString('utf8')));
      child.once('error', error => {cancellation.dispose(); reject(error);});
      child.once('close', code => {cancellation.dispose(); resolve(cancelled ? 130 : code ?? 1);});
    });
  }
}
