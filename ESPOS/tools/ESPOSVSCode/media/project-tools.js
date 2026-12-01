(() => {
  'use strict';
  const vscode = acquireVsCodeApi();
  const app = document.getElementById('app');
  let state, filter = '', libraryId;
  const node = (tag, cls, text) => {const element = document.createElement(tag); if (cls) element.className = cls; if (text !== undefined) element.textContent = text; return element;};
  const send = (type, values = {}) => vscode.postMessage({type, ...values});
  const button = (label, click, primary = false) => {const element = node('button', primary ? 'primary' : ''); element.type = 'button'; element.textContent = label; element.onclick = click; return element;};
  const field = (label, element) => {const wrapper = node('label', 'field'); wrapper.append(node('span', '', label), element); return wrapper;};
  const input = (value = '', type = 'text') => {const element = node('input'); element.type = type; element.value = value; return element;};
  const select = (options, value) => {const element = node('select'); for (const [id, label] of options) {const option = node('option', '', label); option.value = id; element.append(option);} element.value = value; return element;};
  function render() {
    if (!state) return;
    const focused = document.activeElement?.id;
    const selection = document.activeElement instanceof HTMLInputElement ? [document.activeElement.selectionStart, document.activeElement.selectionEnd] : undefined;
    app.replaceChildren();
    const header = node('header'); header.append(node('p', 'eyebrow', 'ESP-OS WORKSPACE'), node('h1', '', 'Project tools'), node('p', 'subtle', state.source || 'Select the ESP-OS source checkout to browse libraries and tools.'));
    const tabs = node('nav', 'tabs');
    for (const [id, title] of [['libraries', 'Libraries and examples'], ['corpus', 'Corpus and keyboards'], ['trie', 'Trie inspector']]) {
      const tab = button(title, () => send('page', {page: id})); tab.classList.toggle('active', state.page === id); tabs.append(tab);
    }
    const notice = node('p', 'notice'); notice.id = 'notice'; notice.hidden = !state.busy; notice.textContent = state.busy ? 'A tool is running. Its task terminal shows progress; use the task controls to cancel.' : '';
    app.append(header, tabs, notice);
    if (state.page === 'libraries') libraries();
    if (state.page === 'corpus') corpus();
    if (state.page === 'trie') trie();
    send('rendered', {page: state.page, libraryCount: state.libraries.length, toolCount: state.tools.length});
    if (focused) {const element = document.getElementById(focused); element?.focus(); if (selection && element instanceof HTMLInputElement && element.type === 'text') element.setSelectionRange(...selection);}
  }
  function libraries() {
    const search = input(filter); search.id = 'library-search'; search.placeholder = 'Search libraries, documentation and examples';
    search.oninput = () => {filter = search.value; render();};
    app.append(field('Find a library', search));
    const layout = node('div', 'library-layout'), list = node('section', 'library-list');
    const visible = state.libraries.filter(item => `${item.name} ${item.id} ${item.description} ${item.examples.map(x => x.name).join(' ')}`.toLowerCase().includes(filter.toLowerCase()));
    const active = visible.find(item => item.id === libraryId) || visible[0];
    for (const entry of visible) {const item = button(entry.name, () => {libraryId = entry.id; render();}); item.classList.toggle('selected', entry === active); list.append(item);}
    const details = node('section', 'card');
    if (!active) details.append(node('p', 'subtle', 'No matching libraries.'));
    else {
      details.append(node('h2', '', active.name), node('p', 'subtle', active.description || active.id));
      details.append(node('h3', '', 'Documentation'));
      for (const file of active.docs) details.append(button(file.name, () => send('openDocument', {path: file.path})));
      details.append(node('h3', '', 'Examples'));
      if (!active.examples.length) details.append(node('p', 'subtle', 'This component has no packaged examples.'));
      for (const example of active.examples) {
        const row = node('div', 'example-row'); row.append(node('code', '', example.name), button('Open', () => send('openDocument', {path: example.path})), button('Copy to project', () => send('copyExample', {path: example.path}))); details.append(row);
      }
    }
    layout.append(list, details); app.append(layout);
  }
  function corpus() {
    const grid = node('section', 'tool-grid');
    for (const tool of state.tools) {
      const card = node('article', 'card'); const open = button('Open', () => send('launch', {id: tool.id}), true); open.disabled = state.busy;
      card.append(node('h2', '', tool.name), node('p', 'subtle', tool.description), open); grid.append(card);
    }
    app.append(grid, node('h2', '', 'Generate a model'));
    const settings = state.generation;
    const form = node('form', 'card');
    const corpora = node('textarea'); corpora.rows = 5; corpora.value = settings.inputs.join('\n'); corpora.placeholder = 'One corpus directory or text file per line'; corpora.id = 'corpus-inputs';
    form.append(field('Corpus inputs', corpora), button('Add corpus…', () => send('pickCorpus')));
    const output = input(settings.output); output.id = 'trie-output'; output.placeholder = 'C:\\models\\model.ngtr';
    form.append(field('Output model', output), button('Choose output…', () => send('pickOutput')));
    const row = node('div', 'form-row');
    const language = select([['en','English'],['es','Spanish'],['fr','French'],['de','German'],['el','Greek'],['ar','Arabic'],['hi','Hindi'],['zh','Mandarin'],['bn','Bengali'],['id','Indonesian'],['ur','Urdu'],['ru','Russian']], settings.language);
    const budget = input(settings.bytes, 'number'); budget.min = '40'; budget.max = String(16 * 1024 * 1024);
    const workers = input(settings.workers, 'number'); workers.min = '1'; workers.max = '64';
    row.append(field('Language', language), field('Trie budget (bytes)', budget), field('Workers', workers));
    const removeOffensiveWords = input('', 'checkbox'); removeOffensiveWords.id = 'remove-offensive-words';
    removeOffensiveWords.checked = settings.removeOffensiveWords !== false;
    removeOffensiveWords.disabled = state.busy;
    const filtering = node('label', 'actions'); filtering.append(removeOffensiveWords, node('span', '', 'Remove offensive words'));
    const submit = node('button', 'primary', 'Generate trie'); submit.type = 'submit'; submit.disabled = state.busy || !state.source;
    const draft = () => ({inputs: corpora.value.split(/\r?\n/).map(value => value.trim()).filter(Boolean), output: output.value, language: language.value, bytes: Number(budget.value), workers: Number(workers.value), removeOffensiveWords: removeOffensiveWords.checked});
    for (const element of [corpora, output, language, budget, workers, removeOffensiveWords]) element.onchange = () => send('generation', draft());
    form.onsubmit = event => {event.preventDefault(); send('generate', draft());};
    form.append(row, filtering, node('p', 'subtle', 'Offensive-word removal uses the selected language\'s list. Recursive counting, cached counts, vocabulary filtering and disk-backed low-memory mode are enabled. Generation progress appears in the task terminal.'), submit);
    app.append(form);
  }
  function trie() {
    const actions = node('div', 'actions'); const inspect = button('Open .ngtr…', () => send('inspect'), true); const gbu = button('Run common-spelling GBU suite', () => send('runGbu')); gbu.disabled = !state.trie || state.busy || !state.source;
    actions.append(inspect, gbu, button('Open GBU regression UI', () => send('launch', {id: 'gbu'})), button('Open Keyboard Simulator', () => send('launch', {id: 'keyboard'}))); app.append(actions);
    const info = state.trie;
    if (!info) {app.append(node('section', 'card', 'Open a model to validate its structure, inspect retained n-grams and check its flash budget.')); return;}
    const summary = node('section', 'card'); summary.append(node('h2', '', info.file), node('p', info.withinBudget ? 'ok' : 'warning', `${info.bytes.toLocaleString()} bytes / ${info.budget.toLocaleString()} byte budget · ${info.withinBudget ? 'within budget' : 'over budget'}`));
    const dl = node('dl', 'summary');
    for (const [label, value] of [['NGTR version', info.version], ['Physical nodes', info.nodes], ['Logical nodes', info.logicalNodes], ['Unigrams', info.unigrams], ['Bigrams', info.bigrams], ['Trigrams', info.trigrams], ['SHA-256', info.sha256]]) dl.append(node('dt', '', label), node('dd', '', String(value)));
    summary.append(dl, button('Copy model path', () => send('copyModelPath'))); app.append(summary);
    const table = node('table'); const head = node('tr'); ['N-gram','Order','Count'].forEach(value => head.append(node('th', '', value))); table.append(head);
    for (const example of info.samples) {const row = node('tr'); [example.text, example.order, example.count].forEach(value => row.append(node('td', '', String(value)))); table.append(row);}
    app.append(node('h2', '', 'First 100 retained paths'), table);
  }
  window.addEventListener('message', event => {
    const message = event.data;
    if (message.type === 'state') {state = message.state; render();}
    if (message.type === 'status') {const notice = document.getElementById('notice'); if (notice) {notice.hidden = false; notice.classList.toggle('error', Boolean(message.error)); notice.textContent = message.message;}}
  });
  send('ready');
})();
