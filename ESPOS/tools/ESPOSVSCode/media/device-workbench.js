(() => {
  'use strict';
  const vscode = acquireVsCodeApi();
  const app = document.getElementById('app');
  const node = (tag, className, value) => {const el = document.createElement(tag); if (className) el.className = className; if (value !== undefined) el.textContent = String(value); return el;};
  const send = (type, fields = {}) => vscode.postMessage({type, ...fields});
  const buttons = [];
  function button(label, action, kind = 'secondary', connected = false) {
    const result = node('button', kind, label); result.type = 'button'; result.addEventListener('click', action); buttons.push({element: result, connected}); return result;
  }
  function field(label, input) {const wrapper = node('label', 'field'); wrapper.append(node('span', 'field-label', label), input); return wrapper;}
  function input(type = 'text', value = '') {const el = node('input'); el.type = type; el.value = value; return el;}
  function card(title, description) {const el = node('section', 'card'); el.append(node('h2', '', title)); if (description) el.append(node('p', 'muted', description)); return el;}
  function row(...children) {const el = node('div', 'actions'); el.append(...children); return el;}
  function bytes(value) {if (typeof value !== 'number' || !Number.isFinite(value)) return '—'; return value >= 1048576 ? `${(value / 1048576).toFixed(2)} MiB` : value >= 1024 ? `${(value / 1024).toFixed(1)} KiB` : `${value} B`;}
  function valueText(value) {return value === undefined || value === null ? '—' : typeof value === 'object' ? JSON.stringify(value) : String(value);}
  function table(headers, rows) {const el = node('table'); const head = node('thead'), tr = node('tr'); headers.forEach(header => tr.append(node('th', '', header))); head.append(tr); const body = node('tbody'); for (const values of rows) {const line = node('tr'); for (const value of values) {const cell = node('td'); cell.append(value instanceof Node ? value : document.createTextNode(valueText(value))); line.append(cell);} body.append(line);} el.append(head, body); return el;}
  const header = node('header'); header.append(node('div', 'eyebrow', 'ESP-OS'), node('h1', '', 'Device Workbench'), node('p', 'muted', 'Health, configuration, updates and storage for the selected ESP-OS device.'));
  const project = node('p', 'project'); header.append(project);
  const connection = card('Connection', 'Connect to the device’s configured administration HTTP/HTTPS service. Tokens are saved securely by VS Code.');
  const endpoint = input('url'); endpoint.placeholder = 'https://espos.local:443'; endpoint.id = 'device-endpoint';
  const connect = button('Connect', () => send('connect', {endpoint: endpoint.value}), 'primary');
  const disconnect = button('Disconnect', () => send('disconnect'), 'secondary', true);
  connection.append(field('Device address', endpoint), row(connect, disconnect,
    button('Discover devices', () => send('discover')), button('Set token', () => send('changeToken', {endpoint: endpoint.value})),
    button('Forget token', () => send('forgetToken', {endpoint: endpoint.value})), button('Choose CA certificate', () => send('chooseCA')),
    button('Use system CAs', () => send('clearCA'))));
  const connectionDetails = node('p', 'muted small'); connection.append(connectionDetails);
  const discovered = node('div', 'discovered'); connection.append(discovered);
  const notice = node('div', 'notice'); notice.hidden = true; notice.setAttribute('role', 'status');
  const navigation = node('nav', 'tabs'); navigation.setAttribute('aria-label', 'Device workbench sections');
  const sectionNames = {health: 'Health', settings: 'Runtime settings', ota: 'Firmware updates', scheduler: 'Tasks and scheduler', files: 'FAT / SD files', crash: 'Crash reports'};
  const panes = new Map(), tabs = new Map();
  for (const [id, name] of Object.entries(sectionNames)) {const tab = button(name, () => send('section', {section: id}), 'tab'); tab.setAttribute('role', 'tab'); navigation.append(tab); tabs.set(id, tab); const pane = node('div', 'pane'); pane.id = `device-${id}`; pane.setAttribute('role', 'tabpanel'); panes.set(id, pane);}

  const health = panes.get('health');
  const live = card('Device health', 'Snapshots are read only. Live polling samples every two seconds and retains the most recent 120 samples.');
  const refreshHealth = button('Refresh', () => send('refreshHealth'), 'primary', true);
  const startPolling = button('Start live polling', () => send('startPolling'), 'secondary', true), stopPolling = button('Stop polling', () => send('stopPolling'), 'secondary', true);
  live.append(row(refreshHealth, startPolling, stopPolling));
  const metrics = node('div', 'metrics'); live.append(metrics);
  const chart = document.createElementNS('http://www.w3.org/2000/svg', 'svg'); chart.setAttribute('viewBox', '0 0 800 180'); chart.setAttribute('role', 'img'); chart.setAttribute('aria-label', 'Free heap and PSRAM history'); chart.classList.add('chart');
  const heapLine = document.createElementNS(chart.namespaceURI, 'polyline'), psramLine = document.createElementNS(chart.namespaceURI, 'polyline'); heapLine.classList.add('heap-line'); psramLine.classList.add('psram-line'); chart.append(heapLine, psramLine);
  const chartLabel = node('p', 'muted small'); live.append(chart, chartLabel, node('p', 'small legend', '● Heap   ○ PSRAM — each series is scaled to its own observed maximum.'));
  const rawHealth = node('pre', 'data'); live.append(rawHealth); health.append(live);

  const settingsPane = panes.get('settings');
  const settings = card('Public runtime settings', 'Read or save a bounded JSON record. Credentials use separate write-only native prompts below.');
  const settingKey = input('text', 'app'); settingKey.maxLength = 31;
  const settingsText = node('textarea'); settingsText.rows = 14; settingsText.spellcheck = false; settingsText.id = 'device-settings-json';
  settings.append(field('Record key', settingKey), field('JSON value (maximum 2048 UTF-8 bytes)', settingsText), row(
    button('Load settings', () => send('loadSettings', {key: settingKey.value}), 'primary', true),
    button('Save settings', () => send('saveSettings', {key: settingKey.value, text: settingsText.value}), 'secondary', true)));
  const credentials = card('Wi-Fi and MQTT credentials', 'Passwords are collected in VS Code’s masked input. They never enter the webview or ordinary settings. Wi-Fi changes apply after an explicit reboot.');
  credentials.append(row(button('Update Wi-Fi credentials', () => send('wifiCredentials'), 'secondary', true), button('Update MQTT credentials', () => send('mqttCredentials'), 'secondary', true), button('Reboot device', () => send('reboot'), 'danger', true)));
  settingsPane.append(settings, credentials);

  const otaPane = panes.get('ota');
  const update = card('Deploy firmware over HTTPS', 'The device downloads and verifies the image using its configured OTA/signing policy. The selected URL must be reachable from the device.');
  const updateUrl = input('url'); updateUrl.placeholder = 'https://updates.example.com/firmware.bin (leave blank for configured default)';
  const otaState = node('p', 'status'), otaProgress = node('progress'); otaProgress.max = 1; otaProgress.value = 0;
  const otaDetails = node('p', 'muted');
  update.append(field('Firmware HTTPS URL', updateUrl), row(button('Request firmware update', () => send('requestUpdate', {url: updateUrl.value}), 'primary', true),
    button('Refresh status', () => send('refreshHealth'), 'secondary', true), button('Poll update progress', () => send('startPolling'), 'secondary', true), button('Reboot device', () => send('reboot'), 'danger', true)), otaState, otaProgress, otaDetails);
  otaPane.append(update);

  const schedulerPane = panes.get('scheduler');
  const scheduler = card('Task and cron inspector', 'Managed task snapshots are read only. Cron pause, resume and stop are cooperative; a stopped job cannot be resumed.');
  scheduler.append(button('Refresh scheduler', () => send('scheduler'), 'primary', true));
  const schedulerDetails = node('p', 'muted'), taskList = node('div', 'table-wrap'), jobList = node('div', 'table-wrap');
  scheduler.append(schedulerDetails, node('h3', '', 'Managed tasks'), taskList, node('h3', '', 'Scheduled jobs'), jobList); schedulerPane.append(scheduler);

  const filesPane = panes.get('files');
  const storage = card('FAT / SD files', 'Paths are relative to the configured device FAT root. File transfers are limited to 64 KiB. Directory creation and recursive deletion are not performed.');
  const directory = input('text'); directory.placeholder = 'Root directory (empty), or assets';
  const remoteUpload = input('text'); remoteUpload.placeholder = 'Optional upload destination; otherwise uses the current directory';
  const filesList = node('div', 'table-wrap'), filesDetails = node('p', 'muted');
  storage.append(field('Device directory', directory), row(button('Browse directory', () => send('listFiles', {path: directory.value}), 'primary', true),
    button('Parent directory', () => send('listFiles', {path: directory.value.split('/').slice(0, -1).join('/')}), 'secondary', true), button('Preview host assets', () => send('previewAssets'))),
    field('Upload destination', remoteUpload), button('Choose file and upload', () => send('uploadFile', {path: remoteUpload.value}), 'secondary', true), filesDetails, filesList);
  filesPane.append(storage);

  const crashPane = panes.get('crash');
  const crashes = card('Crash reports', 'Download the stored report without erasing it. Decode it using the ELF matching the firmware that crashed, to get source locations and task information.');
  const crashDetails = node('p', 'muted');
  const decodeCrash = button('Decode downloaded report', () => send('decodeCrash'));
  crashes.append(row(button('Download crash report', () => send('downloadCrash'), 'primary', true), decodeCrash), crashDetails); crashPane.append(crashes);
  app.append(header, connection, notice, navigation, ...panes.values());

  let lastSettings = '', lastDirectory, lastEndpoint;
  function render(state) {
    project.textContent = state.project || 'No project selected';
    if (state.endpoint !== lastEndpoint && document.activeElement !== endpoint) {endpoint.value = state.endpoint || ''; lastEndpoint = state.endpoint;}
    for (const {element, connected} of buttons) element.disabled = Boolean(state.busy || connected && !state.connected);
    // Disconnect and stop remain available while a request is in progress.
    disconnect.disabled = !state.connected; stopPolling.disabled = !state.polling;
    startPolling.disabled = Boolean(state.busy || !state.connected || state.polling);
    connectionDetails.textContent = `${state.connected ? 'Connected' : 'Disconnected'}${state.polling ? ' · Live polling active' : ''} · TLS: ${state.caPath || 'system certificate authorities'}`;
    discovered.replaceChildren();
    for (const device of state.discovered || []) {const item = node('div', 'discovery-row'); const select = node('button', 'link', `${device.name} — ${device.endpoint}`); select.type = 'button'; select.disabled = Boolean(state.busy); select.addEventListener('click', () => {endpoint.value = device.endpoint; endpoint.focus();}); item.append(select); if (device.addresses?.length) item.append(node('span', 'muted small', device.addresses.join(', '))); discovered.append(item);}
    notice.hidden = !state.notice; notice.textContent = state.notice?.message || ''; notice.classList.toggle('error', Boolean(state.notice?.error));
    for (const [id, pane] of panes) {const active = state.section === id; pane.hidden = !active; tabs.get(id).classList.toggle('active', active); tabs.get(id).setAttribute('aria-selected', String(active)); tabs.get(id).disabled = false;}
    const status = state.health || {}, ota = status.ota || {};
    const metricData = [['Uptime', typeof status.uptime_ms === 'number' ? `${(status.uptime_ms / 1000).toFixed(0)} s` : '—'], ['Application', status.application_ready === undefined ? '—' : status.application_ready ? 'Ready' : 'Starting'], ['Free heap', bytes(status.free_heap)], ['Free PSRAM', bytes(status.free_psram)], ['Minimum heap', bytes(status.minimum_free_heap)], ['Largest free block', bytes(status.largest_free_block)], ['Free internal RAM', bytes(status.free_internal)], ['Current task stack margin', bytes(status.current_task_stack_high_water_bytes)], ['Reset reason', valueText(status.reset_reason)], ['MQTT queued', valueText(status.outbox_pending)], ['MQTT acknowledged', valueText(status.outbox_acknowledged)], ['Rejected commands', valueText(status.rejected_commands)]];
    metrics.replaceChildren(...metricData.map(([label, value]) => {const metric = node('div', 'metric'); metric.append(node('span', 'metric-label', label), node('strong', '', value)); return metric;}));
    const samples = state.history || [];
    function points(key) {const max = Math.max(1, ...samples.map(sample => typeof sample[key] === 'number' ? sample[key] : 0)); return samples.flatMap((sample, index) => typeof sample[key] === 'number' ? [`${20 + index * 760 / Math.max(samples.length - 1, 1)},${160 - sample[key] / max * 140}`] : []).join(' ');}
    heapLine.setAttribute('points', points('freeHeap')); psramLine.setAttribute('points', points('freePsram'));
    chartLabel.textContent = samples.length ? `${samples.length} / 120 samples · latest ${new Date(samples.at(-1).at).toLocaleTimeString()}` : 'Connect and refresh to collect samples.';
    rawHealth.textContent = state.health ? JSON.stringify(state.health, null, 2) : 'No device snapshot yet.';
    const settingsSignature = JSON.stringify(state.settings);
    if (settingsSignature !== lastSettings) {settingKey.value = state.settings.key; settingsText.value = state.settings.text; lastSettings = settingsSignature;}
    const otaNames = ['Stopped', 'Idle', 'Queued', 'Connecting', 'Downloading', 'Verifying', 'Ready to reboot', 'Failed', 'Cancelled'];
    otaState.textContent = `OTA: ${otaNames[ota.state] || valueText(ota.state)}`;
    otaProgress.max = typeof ota.total === 'number' && ota.total > 0 ? ota.total : 1; otaProgress.value = typeof ota.bytes === 'number' ? Math.min(ota.bytes, otaProgress.max) : 0;
    otaDetails.textContent = `${bytes(ota.bytes)} / ${bytes(ota.total)} · result ${valueText(ota.result)}${ota.pending_validation ? ' · New firmware is awaiting application health validation' : ''}`;
    const schedule = state.scheduler;
    schedulerDetails.textContent = schedule ? `${schedule.tasks.length} task(s), ${schedule.jobs.length} job(s)${schedule.truncated ? ' · snapshot is truncated' : ''}` : 'Refresh to inspect managed tasks and jobs.';
    taskList.replaceChildren(schedule ? table(['Name', 'ID', 'State', 'Core', 'Priority', 'Stack budget', 'Executions'], schedule.tasks.map(task => [task.name, task.id, task.state, task.core, task.priority, bytes(task.stack_bytes), task.executions])) : node('p', 'empty', 'No task snapshot loaded.'));
    jobList.replaceChildren(schedule ? table(['Name / ID', 'State', 'Schedule', 'Runs / skipped', 'Next due', 'Controls'], schedule.jobs.map(job => {
      const actions = row();
      for (const action of ['pause', 'resume', 'stop']) {const control = node('button', action === 'stop' ? 'danger compact' : 'secondary compact', action[0].toUpperCase() + action.slice(1)); control.type = 'button'; control.disabled = Boolean(state.busy || !state.connected || job.state === 'stopped' || action === 'resume' && job.state !== 'paused' || action === 'pause' && job.state === 'paused'); control.addEventListener('click', () => send('cron', {id: String(job.id), action})); actions.append(control);}
      return [`${valueText(job.name)} (${valueText(job.id)})`, job.state, JSON.stringify(job.schedule || {}), `${valueText(job.runs)} / ${valueText(job.skipped_runs)}`, job.awaiting_clock ? 'Waiting for wall clock' : job.next_due_utc || job.next_due_us, actions];
    })) : node('p', 'empty', 'No cron snapshot loaded.'));
    if (state.directory !== lastDirectory) {directory.value = state.directory; lastDirectory = state.directory;}
    filesDetails.textContent = state.files ? `${state.files.entries.length} entries${state.files.truncated ? ' · listing is truncated' : ''}` : 'Browse a directory to list files.';
    filesList.replaceChildren(state.files ? table(['Name', 'Type', 'Size', 'Actions'], state.files.entries.map(file => {
      const actions = row();
      if (file.directory) {const open = node('button', 'secondary compact', 'Open'); open.type = 'button'; open.disabled = Boolean(state.busy || !state.connected); open.addEventListener('click', () => send('listFiles', {path: file.path})); actions.append(open);}
      else {for (const [label, type, kind] of [['Download', 'downloadFile', 'secondary compact'], ['Delete', 'deleteFile', 'danger compact']]) {const action = node('button', kind, label); action.type = 'button'; action.disabled = Boolean(state.busy || !state.connected); action.addEventListener('click', () => send(type, {path: file.path})); actions.append(action);}}
      return [file.name, file.directory ? 'Directory' : 'File', file.directory ? '—' : bytes(file.size), actions];
    })) : node('p', 'empty', 'No directory listing loaded.'));
    decodeCrash.disabled = Boolean(state.busy || !state.crashFile);
    crashDetails.textContent = state.crashFile ? `Downloaded report: ${state.crashFile}` : 'No downloaded crash report in this session.';
    send('rendered', {section: state.section, connected: Boolean(state.connected), controls: buttons.length, samples: samples.length});
  }
  window.addEventListener('message', event => {if (event.data?.type === 'state') render(event.data.state);});
  send('ready');
})();
