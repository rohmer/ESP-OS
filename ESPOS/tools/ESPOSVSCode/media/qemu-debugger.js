/* Native VS Code breakpoint controls for ESP-OS QEMU sessions. */
(() => {
  'use strict';
  const vscode = acquireVsCodeApi();
  const remembered = vscode.getState() || {};
  const app = document.getElementById('app');
  const edits = new Map();
  const controls = new Map();
  let state;
  let lastBreakpoints;
  let tab = remembered.tab === 'function' ? 'function' : 'source';
  const send = (type, extra = {}) => vscode.postMessage({type, ...extra});
  const node = (tag, className, value) => {
    const item = document.createElement(tag);
    if (className) item.className = className;
    if (value !== undefined) item.textContent = String(value);
    return item;
  };
  const button = (label, action, className = 'secondary-button', title = label) => {
    const result = node('button', className, label);
    result.type = 'button'; result.title = title; result.addEventListener('click', action);
    return result;
  };
  const input = (id, placeholder, value = '') => {
    const result = node('input', 'text-input'); result.id = id; result.placeholder = placeholder; result.value = value;
    return result;
  };
  const field = (label, control, className = '') => {
    const item = node('label', `field ${className}`.trim()); item.append(node('span', 'field-label', label), control); return item;
  };
  const identity = node('div', 'identity');
  identity.append(node('div', 'eyebrow', 'ESP-OS / QEMU'), node('h1', '', 'GDB Debugger'));
  const project = node('p', 'project-path', 'Select an ESP-OS project to begin.'); identity.append(project);
  const header = node('header', 'debugger-header');
  const headerActions = node('div', 'header-actions');
  const start = button('Build and debug', () => send('start'), 'primary-button', 'Build isolated QEMU firmware and connect GDB');
  start.id = 'start-debugging';
  headerActions.append(start, button('Configure F5', () => send('configureF5')), button('Run and Debug', () => send('openRunDebug'), 'secondary-button', 'Open the native VS Code variables, call stack, watches and breakpoints'));
  header.append(identity, headerActions);

  const statusPanel = node('section', 'session-panel'); statusPanel.setAttribute('aria-label', 'Debug session');
  const statusRow = node('div', 'session-status-row');
  const statusBadge = node('span', 'session-badge', 'Not connected');
  const sessionName = node('span', 'session-name'); statusRow.append(statusBadge, sessionName);
  const reason = node('p', 'session-reason', 'Create breakpoints, then start QEMU. The guest pauses before boot.');
  const transport = node('div', 'transport');
  for (const [action, label, title] of [
    ['continue', 'Continue', 'Continue execution (F5)'], ['pause', 'Pause', 'Pause the QEMU guest'],
    ['stepOver', 'Step over', 'Step over the next source statement (F10)'],
    ['stepInto', 'Step into', 'Step into the next function (F11)'],
    ['stepOut', 'Step out', 'Step out of the current function (Shift+F11)'],
    ['stop', 'Stop', 'Stop this ESP-OS QEMU debug session (Shift+F5)'],
  ]) {
    const item = button(label, () => send('control', {action}), action === 'stop' ? 'secondary-button stop-button' : 'secondary-button', title);
    item.id = `debug-${action}`; item.disabled = true; controls.set(action, item); transport.append(item);
  }
  statusPanel.append(statusRow, reason, transport);

  const notice = node('div', 'notice'); notice.id = 'debugger-notice'; notice.hidden = true;
  const layout = node('div', 'debugger-layout');
  const add = node('section', 'card'); add.setAttribute('aria-labelledby', 'add-breakpoint-heading');
  const heading = node('h2', '', 'Add a breakpoint'); heading.id = 'add-breakpoint-heading';
  const tip = node('p', 'description', 'Choose a source line or a function. You can also click an editor gutter or press F9.');
  const tabs = node('div', 'tabs'); tabs.setAttribute('role', 'tablist'); tabs.setAttribute('aria-label', 'Breakpoint type');
  const sourceTab = button('Source line', () => selectTab('source'), 'tab'); sourceTab.id = 'source-tab'; sourceTab.setAttribute('role', 'tab'); sourceTab.setAttribute('aria-controls', 'source-form');
  const functionTab = button('Function', () => selectTab('function'), 'tab'); functionTab.id = 'function-tab'; functionTab.setAttribute('role', 'tab'); functionTab.setAttribute('aria-controls', 'function-form');
  tabs.append(sourceTab, functionTab);
  const sourceForm = node('form'); sourceForm.id = 'source-form'; sourceForm.setAttribute('role', 'tabpanel'); sourceForm.setAttribute('aria-labelledby', 'source-tab');
  const source = input('source-path', 'main/main.cpp or an absolute path', typeof remembered.file === 'string' ? remembered.file : '');
  const sourceChoice = node('div', 'path-choice');
  const browse = button('Browse…', () => send('browseSource'), 'secondary-button', 'Choose source file'); sourceChoice.append(source, browse);
  const line = input('source-line', '1', String(Number.isInteger(remembered.line) ? remembered.line : 1)); line.type = 'number'; line.min = '1'; line.max = '2147483647'; line.step = '1'; line.required = true;
  const sourceCondition = input('source-condition', 'Optional, for example count == 10');
  const sourceSubmit = node('button', 'primary-button', 'Add source breakpoint'); sourceSubmit.type = 'submit';
  const current = button('Use current editor line', () => send('addCurrent', {condition: sourceCondition.value})); current.id = 'add-current-breakpoint';
  const sourceActions = node('div', 'form-actions'); sourceActions.append(sourceSubmit, current);
  const currentLocation = node('p', 'current-location');
  sourceForm.append(field('Source file', sourceChoice), field('Line', line, 'short-field'), field('Condition', sourceCondition), sourceActions, currentLocation);
  sourceForm.addEventListener('submit', event => {event.preventDefault(); if (!sourceForm.reportValidity()) return; remember(); send('addSource', {file: source.value, line: Number(line.value), condition: sourceCondition.value});});
  const functionForm = node('form'); functionForm.id = 'function-form'; functionForm.setAttribute('role', 'tabpanel'); functionForm.setAttribute('aria-labelledby', 'function-tab');
  const functionName = input('function-name', 'app_main', typeof remembered.name === 'string' ? remembered.name : 'app_main'); functionName.required = true;
  const functionCondition = input('function-condition', 'Optional GDB expression');
  const functionSubmit = node('button', 'primary-button', 'Add function breakpoint'); functionSubmit.type = 'submit';
  functionForm.append(field('Function name', functionName), field('Condition', functionCondition), functionSubmit,
    node('p', 'description small', 'GDB resolves function names against the QEMU firmware’s debug symbols.'));
  functionForm.addEventListener('submit', event => {event.preventDefault(); if (!functionForm.reportValidity()) return; remember(); send('addFunction', {name: functionName.value, condition: functionCondition.value});});
  add.append(heading, tip, tabs, sourceForm, functionForm);

  const listCard = node('section', 'card breakpoint-card'); listCard.setAttribute('aria-labelledby', 'breakpoint-list-heading');
  const listHeader = node('div', 'list-heading');
  const listTitle = node('h2', '', 'Breakpoints'); listTitle.id = 'breakpoint-list-heading';
  const count = node('span', 'count', '0'); listHeader.append(listTitle, count);
  const budget = node('p', 'description small', 'Source and function breakpoints are saved by VS Code and shared with the editor.');
  const list = node('div', 'breakpoint-list'); list.id = 'breakpoint-list';
  listCard.append(listHeader, budget, list);
  layout.append(add, listCard);
  const footer = node('footer', 'debugger-footer');
  footer.append(node('p', '', 'ESP32-S3 flash code uses hardware breakpoints. Up to two can be active at once.'),
    button('Refresh', () => send('refresh'), 'link-button'));
  app.append(header, statusPanel, notice, layout, footer);

  function remember() {
    vscode.setState({tab, file: source.value, line: Number(line.value), name: functionName.value});
  }
  function selectTab(value) {
    tab = value;
    const sourceActive = tab === 'source';
    sourceForm.hidden = !sourceActive; functionForm.hidden = sourceActive;
    sourceTab.classList.toggle('active', sourceActive); functionTab.classList.toggle('active', !sourceActive);
    sourceTab.setAttribute('aria-selected', String(sourceActive)); functionTab.setAttribute('aria-selected', String(!sourceActive));
    remember();
  }
  function breakpointRow(point) {
    const row = node('article', 'breakpoint-row'); row.dataset.breakpointId = point.id;
    const top = node('div', 'breakpoint-top');
    const enabled = node('input', 'breakpoint-toggle'); enabled.type = 'checkbox'; enabled.checked = point.enabled;
    enabled.setAttribute('aria-label', `Enable ${point.label}`);
    enabled.addEventListener('change', () => send('toggle', {id: point.id, enabled: enabled.checked}));
    const details = node('div', 'breakpoint-details');
    const title = point.kind === 'source'
      ? button(point.label, () => send('reveal', {id: point.id}), 'breakpoint-location', 'Open source location')
      : node('span', 'breakpoint-function', point.label);
    details.append(title);
    if (point.file) {const file = node('div', 'breakpoint-file', point.file); file.title = point.file; details.append(file);}
    const stateLabel = !point.enabled ? 'Disabled' : ({inactive: 'Ready for GDB', pending: 'Pending', verified: 'Verified', unverified: 'Not verified'}[point.verification] || 'Pending');
    const verification = node('span', `verification ${point.enabled ? point.verification : 'inactive'}`, stateLabel);
    verification.title = point.message || (point.verification === 'verified' ? 'GDB accepted this breakpoint.' : 'Breakpoint verification is reported by the active GDB session.');
    const remove = button('Remove', () => {edits.delete(point.id); send('remove', {id: point.id});}, 'link-button remove-breakpoint', `Remove ${point.label}`);
    top.append(enabled, details, verification, remove);
    const condition = input(`condition-${point.id}`, 'No condition', edits.has(point.id) ? edits.get(point.id) : point.condition);
    condition.setAttribute('aria-label', `Condition for ${point.label}`);
    condition.addEventListener('input', () => edits.set(point.id, condition.value));
    const apply = button('Apply', () => {edits.delete(point.id); send('condition', {id: point.id, condition: condition.value});}, 'secondary-button');
    const conditionRow = node('div', 'condition-row'); conditionRow.append(node('span', 'condition-label', 'Condition'), condition, apply);
    row.append(top, conditionRow);
    if (point.hitCondition) row.append(node('p', 'breakpoint-extra', `Hit condition: ${point.hitCondition}`));
    if (point.logMessage) row.append(node('p', 'breakpoint-extra', `Log message: ${point.logMessage}`));
    if (point.message && point.verification === 'unverified') row.append(node('p', 'breakpoint-warning', point.message));
    return row;
  }
  function render() {
    if (!state) return;
    project.textContent = state.project || 'Select an ESP-OS project to begin.';
    project.title = state.project || '';
    const labels = {idle: 'Not connected', starting: 'Starting', connected: 'Connected', paused: 'Paused', running: 'Running'};
    statusBadge.textContent = labels[state.status] || 'Not connected'; statusBadge.className = `session-badge ${state.status}`;
    sessionName.textContent = state.session || '';
    reason.textContent = state.otherSessionActive ? 'Another debug session is selected. Select the ESP-OS QEMU session to use its execution controls.'
      : state.status === 'starting' ? 'Building isolated firmware and connecting GDB. Use the startup notification to cancel.'
      : state.reason ? state.reason
      : state.status === 'idle' ? 'Create breakpoints, then start QEMU. The guest pauses before boot.'
      : state.status === 'running' ? 'The QEMU guest is running. Pause to inspect variables or step.'
      : 'Set breakpoints and press Continue. Use Run and Debug for variables, watches and the call stack.';
    start.disabled = !state.canStart;
    controls.get('continue').disabled = !state.canContinue;
    controls.get('pause').disabled = !state.canPause;
    controls.get('stop').disabled = !state.canStop;
    for (const id of ['stepOver', 'stepInto', 'stepOut']) controls.get(id).disabled = !state.canStep;
    current.disabled = !state.editor;
    currentLocation.textContent = state.editor ? `${state.editor.file}:${state.editor.line}` : 'Open a source file to use its current line.';
    currentLocation.title = currentLocation.textContent;
    const points = Array.isArray(state.breakpoints) ? state.breakpoints : [];
    const fingerprint = JSON.stringify(points);
    if (fingerprint !== lastBreakpoints) {
      lastBreakpoints = fingerprint;
      list.replaceChildren(...points.map(breakpointRow));
      if (!points.length) list.append(node('div', 'empty-state', 'No breakpoints yet. Add a source line or app_main to pause where you want to inspect the program.'));
      for (const id of edits.keys()) if (!points.some(point => point.id === id)) edits.delete(id);
    }
    count.textContent = `${points.filter(point => point.enabled).length} enabled · ${points.length} total`;
    send('rendered', {status: state.status, breakpointCount: points.length, controlCount: controls.size});
  }
  window.addEventListener('message', event => {
    const message = event.data || {};
    if (message.type === 'state') {state = message.state; render();}
    else if (message.type === 'sourceChosen' && typeof message.file === 'string') {source.value = message.file; selectTab('source'); source.focus();}
    else if (message.type === 'status') {
      notice.textContent = String(message.message || ''); notice.hidden = !notice.textContent;
      notice.classList.toggle('error', Boolean(message.error)); notice.setAttribute('role', message.error ? 'alert' : 'status');
    }
  });
  selectTab(tab);
  send('ready');
})();
