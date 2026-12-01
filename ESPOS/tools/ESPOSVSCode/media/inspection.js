(() => {
  const vscode = acquireVsCodeApi();
  const app = document.getElementById('app');
  let state = {}, listMode = 'components', filter = '';
  const send = (type, values = {}) => vscode.postMessage({type, ...values});
  const node = (tag, value, cls) => {const element = document.createElement(tag); if (value !== undefined) element.textContent = value; if (cls) element.className = cls; return element;};
  const button = (label, action, disabled = false) => {const item = node('button', label); item.type = 'button'; item.disabled = disabled; item.onclick = action; return item;};
  const bytes = value => Number(value || 0).toLocaleString() + ' B';
  const change = value => value === undefined ? '—' : (value > 0 ? '+' : '') + bytes(value);
  function table(headers, rows) {
    const element = node('table'), head = node('tr');
    for (const label of headers) head.append(node('th', label));
    const thead = node('thead'); thead.append(head); element.append(thead);
    const body = node('tbody');
    for (const row of rows) {const line = node('tr'); for (const cell of row) {const td = node('td'); td.append(cell instanceof Node ? cell : node('span', String(cell))); line.append(td);} body.append(line);}
    element.append(body); return element;
  }
  function field(label, key) {
    const wrapper = node('label', undefined, 'field'), row = node('div', undefined, 'row'), input = node('input');
    wrapper.append(node('span', label)); input.value = state[key] || ''; input.dataset.field = key; input.placeholder = key === 'mapFile' ? 'Use the selected project build, or choose another map' : key === 'elfFile' ? 'Use the selected build ELF, or choose the matching ELF' : 'Choose a downloaded or local crash dump';
    row.append(input, button('Browse…', () => send('browse', {field: key}), state.busy)); wrapper.append(row); return wrapper;
  }
  function render() {
    app.replaceChildren();
    app.append(node('p', 'ESP-OS / INSPECTION', 'eyebrow'), node('h1', 'Build and crash analysis'));
    if (state.project) app.append(node('p', state.project, 'muted path'));
    const tabs = node('nav');
    for (const [section, label] of [['size', 'Flash and RAM'], ['crash', 'Crash analyzer'], ['assets', 'FAT assets']]) {
      const tab = button(label, () => send('section', {section}), state.busy); if (state.section === section) tab.className = 'selected'; tabs.append(tab);
    }
    app.append(tabs);
    if (state.message) app.append(node('p', state.message, 'notice'));
    const form = node('section', undefined, 'card');
    if (state.section === 'size') form.append(field('Linker map (optional)', 'mapFile'));
    if (state.section === 'crash') form.append(field('Crash dump', 'coreFile'), field('Matching application ELF (optional)', 'elfFile'));
    const controls = node('div', undefined, 'row');
    controls.append(button(state.busy ? 'Working…' : state.section === 'assets' ? 'Preview configured assets' : state.section === 'crash' ? 'Decode crash' : 'Analyze existing build', () => {
      const values = {}; for (const input of document.querySelectorAll('input[data-field]')) values[input.dataset.field] = input.value; send('analyze', values);
    }, state.busy));
    if (state.busy) controls.append(button('Cancel', () => send('cancel')));
    if (state.section === 'size') controls.append(button('Save baseline', () => send('baseline'), state.busy || !state.size));
    if (state.section === 'assets') controls.append(button('Build filesystem image', () => send('buildAssets'), state.busy));
    controls.append(button('Export report', () => send('export'), state.busy)); form.append(controls); app.append(form);
    let rowCount = 0;
    if (state.section === 'size' && state.size) {
      const report = state.size;
      app.append(node('h2', `Image: ${bytes(report.totalBytes)}${report.previousTotal === undefined ? '' : ' · change ' + change(report.totalBytes - report.previousTotal)}`));
      app.append(node('p', `${report.target} · ${report.mapFile}`, 'muted path'));
      app.append(table(['Memory region', 'Used', 'Capacity', 'Free'], report.regions.map(region => [region.name, bytes(region.used), region.total ? bytes(region.total) : '—', region.total ? bytes(region.free) : '—'])));
      const tools = node('div', undefined, 'row');
      tools.append(button('Components', () => {listMode = 'components'; render();}), button('Source objects', () => {listMode = 'files'; render();}));
      const search = node('input'); search.placeholder = 'Filter by component or source object'; search.value = filter;
      search.onchange = () => {filter = search.value; render();}; tools.append(search); app.append(tools);
      const matching = report[listMode].filter(row => row.name.toLowerCase().includes(filter.toLowerCase())); rowCount = matching.length;
      app.append(node('p', `${matching.length} entries · displaying up to 200`, 'muted'));
      app.append(table(['Component / object', 'Bytes', 'Change', 'Memory breakdown'], matching.slice(0, 200).map(row => [row.name, bytes(row.bytes), change(row.delta), Object.entries(row.memory).filter(([, value]) => value).map(([key, value]) => `${key}: ${bytes(value)}`).join(' · ')])));
    }
    if (state.section === 'crash' && state.crash) {
      const links = node('section', undefined, 'card'); links.append(node('h2', 'Source locations'));
      for (const [index, location] of state.locations.entries()) links.append(button(location.label, () => send('source', {index})));
      app.append(links, node('pre', state.crash)); rowCount = state.locations.length;
    }
    if (state.section === 'assets' && state.assets) {
      const report = state.assets; rowCount = report.entries.length;
      app.append(node('h2', `${report.fileCount} files · ${bytes(report.sourceBytes)} of source data`));
      app.append(node('p', `${report.directory} · partition ${bytes(report.partitionBytes)}`, 'muted path'));
      app.append(node('p', 'FAT metadata and allocation padding are added by the native image builder. Uploading the image replaces that device partition.', 'muted'));
      for (const issue of report.issues) app.append(node('p', issue, 'notice'));
      app.append(table(['Relative path', 'Type', 'Bytes'], report.entries.map(entry => [entry.path, entry.directory ? 'Directory' : 'File', entry.directory ? '—' : bytes(entry.bytes)])));
    }
    send('rendered', {section: state.section, rowCount});
  }
  window.addEventListener('message', event => {if (event.data.type === 'state') {state = event.data.state; render();}});
  send('ready');
})();
