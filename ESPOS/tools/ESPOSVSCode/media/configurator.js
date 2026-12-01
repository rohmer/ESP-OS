/* ESP-OS Project Creator webview. Edits update the unsaved VS Code document. */
(() => {
  'use strict';
  const vscode = acquireVsCodeApi();
  const remembered = vscode.getState() || {};
  const app = document.getElementById('app') || document.body;
  let state;
  let activeSection = typeof remembered.section === 'string' ? remembered.section : '';
  let search = '';
  let statusMessage = '';
  let statusError = false;
  let awaitingSave = false;
  let awaitingReload = false;
  const edits = new Map();
  const invalidFields = new Map();
  const localErrors = new Map();
  const serverErrors = new Map();
  let controls = new Map();

  const element = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = String(text);
    return node;
  };
  const send = (type, extra = {}) => vscode.postMessage({type, ...extra});
  const keyOf = path => JSON.stringify(path);
  const titleOf = value => String(value).replace(/[_-]/g, ' ').replace(/\b\w/g, character => character.toUpperCase());
  const isDirty = () => Boolean(state && state.dirty) || edits.size > 0;
  const defaultText = field => field.default === undefined ? 'Not set' : typeof field.default === 'object' ? JSON.stringify(field.default) : String(field.default);
  const configured = field => edits.has(keyOf(field.path)) ? !edits.get(keyOf(field.path)).unset : field.configured !== undefined ? field.configured : field.value !== undefined;
  const valueOf = field => {
    const edit = edits.get(keyOf(field.path));
    if (edit) return edit.unset ? field.default : edit.value;
    return field.value === undefined ? field.default : field.value;
  };
  const remember = () => vscode.setState({section: activeSection});

  function updateChrome() {
    const save = document.getElementById('save-settings');
    if (save) save.disabled = awaitingSave || !isDirty() || invalidFields.size > 0;
    for (const id of ['validate-settings', 'configure-project', 'regenerate-project']) {
      const action = document.getElementById(id);
      if (action) action.disabled = invalidFields.size > 0;
    }
    const indicator = document.getElementById('save-indicator');
    if (indicator) {
      indicator.textContent = awaitingSave ? 'Saving…' : isDirty() ? 'Unsaved changes' : 'Saved';
      indicator.classList.toggle('dirty', isDirty());
    }
    const notice = document.getElementById('status-message');
    if (notice) {
      notice.textContent = statusMessage;
      notice.classList.toggle('error', statusError);
      notice.hidden = !statusMessage;
      notice.setAttribute('role', statusError ? 'alert' : 'status');
    }
  }

  function change(field, value, unset = false) {
    const key = keyOf(field.path);
    edits.set(key, {value, unset});
    statusMessage = '';
    statusError = false;
    send(unset ? 'unset' : 'change', unset ? {path: field.path} : {path: field.path, value});
    const row = controls.get(key);
    if (row) {
      row.classList.toggle('inherited', unset);
      const badge = row.querySelector('.field-origin');
      if (badge) badge.textContent = unset ? 'Default' : 'Configured';
      const reset = row.querySelector('.reset-field');
      if (reset) reset.disabled = unset || Boolean(field.readOnly) || Boolean(field.required);
    }
    updateChrome();
  }

  function updateFieldValidity(key, input) {
    const text = localErrors.get(key) || serverErrors.get(key) || '';
    if (text) invalidFields.set(key, text);
    else invalidFields.delete(key);
    const row = controls.get(key);
    const control = input || row && row.querySelector('[data-path]');
    if (control) control.setAttribute('aria-invalid', text ? 'true' : 'false');
    const message = row && row.querySelector('.field-error');
    if (message) {
      message.textContent = text || '';
      message.hidden = !text;
    }
    updateChrome();
  }

  function markValidity(field, input, text) {
    const key = keyOf(field.path);
    if (text) localErrors.set(key, text);
    else localErrors.delete(key);
    updateFieldValidity(key, input);
  }

  function createButton(label, className, action) {
    const button = element('button', className, label);
    button.type = 'button';
    button.addEventListener('click', action);
    return button;
  }

  function inputFor(field, id) {
    const value = valueOf(field);
    const kind = field.type;
    let input;
    if (kind === 'boolean') {
      input = element('input', 'setting-toggle');
      input.type = 'checkbox';
      input.checked = value === true;
      input.addEventListener('change', () => change(field, input.checked));
    } else if (kind === 'enum') {
      input = element('select', 'setting-input');
      const options = Array.isArray(field.options) ? field.options : [];
      const empty = element('option', '', 'Use default' + (field.default === undefined ? '' : ' (' + defaultText(field) + ')'));
      empty.value = '';
      empty.disabled = Boolean(field.required);
      input.append(empty);
      options.forEach((option, index) => {
        const object = option && typeof option === 'object' ? option : {value: option, label: option};
        const item = element('option', '', object.label === undefined ? String(object.value) : object.label);
        item.value = String(index + 1);
        input.append(item);
      });
      const selected = options.findIndex(option => JSON.stringify(option && typeof option === 'object' ? option.value : option) === JSON.stringify(value));
      input.value = configured(field) && selected >= 0 ? String(selected + 1) : '';
      if (configured(field) && selected < 0 && value !== undefined) {
        const custom = element('option', '', 'Current: ' + String(value));
        custom.value = 'current';
        input.append(custom);
        input.value = 'current';
      }
      input.addEventListener('change', () => {
        if (!input.value) change(field, undefined, true);
        else if (input.value !== 'current') {
          const option = options[Number(input.value) - 1];
          change(field, option && typeof option === 'object' ? option.value : option);
        }
      });
    } else if (kind === 'json') {
      input = element('textarea', 'setting-input json-input');
      input.rows = 7;
      input.spellcheck = false;
      input.value = value === undefined ? '' : JSON.stringify(value, null, 2);
      input.placeholder = field.default === undefined ? 'Not configured' : JSON.stringify(field.default, null, 2);
      input.addEventListener('input', () => {
        if (!input.value.trim()) {
          markValidity(field, input, '');
          change(field, undefined, true);
          return;
        }
        try {
          const parsed = JSON.parse(input.value);
          markValidity(field, input, '');
          change(field, parsed);
        } catch {
          markValidity(field, input, 'Enter valid JSON, or clear this field to use its default.');
        }
      });
    } else {
      input = element('input', 'setting-input');
      input.type = kind === 'integer' || kind === 'number' ? 'number' : field.secret ? 'password' : 'text';
      input.value = value === undefined || value === null ? '' : String(value);
      input.placeholder = field.default === undefined ? 'Not configured' : defaultText(field);
      input.autocomplete = 'off';
      input.spellcheck = false;
      if (field.minimum !== undefined) input.min = String(field.minimum);
      if (field.maximum !== undefined) input.max = String(field.maximum);
      if (kind === 'integer') input.step = '1';
      if (kind === 'number') input.step = 'any';
      if (field.maxLength !== undefined) input.maxLength = field.maxLength;
      input.addEventListener('input', () => {
        if (kind === 'integer' || kind === 'number') {
          if (input.validity.badInput) {
            markValidity(field, input, 'Enter a number.');
            return;
          }
          if (!input.value.trim()) {
            markValidity(field, input, '');
            change(field, undefined, true);
            return;
          }
          const number = Number(input.value);
          if (!Number.isFinite(number) || kind === 'integer' && !Number.isInteger(number)) {
            markValidity(field, input, kind === 'integer' ? 'Enter a whole number.' : 'Enter a finite number.');
            return;
          }
          if (field.minimum !== undefined && number < field.minimum || field.maximum !== undefined && number > field.maximum) {
            markValidity(field, input, 'Choose a value' + (field.minimum === undefined ? '' : ' of at least ' + field.minimum) + (field.maximum === undefined ? '' : ' no greater than ' + field.maximum) + '.');
            return;
          }
          markValidity(field, input, '');
          change(field, number);
        } else change(field, input.value);
      });
    }
    input.id = id;
    input.dataset.path = keyOf(field.path);
    input.disabled = Boolean(field.readOnly);
    input.setAttribute('aria-describedby', id + '-description ' + id + '-error');
    return input;
  }

  function fieldRow(field, index) {
    const key = keyOf(field.path);
    const id = 'setting-' + index;
    const row = element('div', 'field-row' + (field.type === 'boolean' ? ' boolean-row' : '') + (!configured(field) ? ' inherited' : ''));
    controls.set(key, row);
    const heading = element('div', 'field-heading');
    const label = element('label', 'field-label', field.label || titleOf(field.path[field.path.length - 1]));
    label.htmlFor = id;
    heading.append(label, element('span', 'field-origin', configured(field) ? 'Configured' : 'Default'));
    const description = element('p', 'field-description', field.description || '');
    description.id = id + '-description';
    const metadata = element('div', 'field-metadata');
    metadata.append(element('code', 'field-path', field.path.join('.')));
    const reset = createButton('Use default', 'link-button reset-field', () => {
      localErrors.delete(key);
      updateFieldValidity(key);
      change(field, undefined, true);
      render();
    });
    reset.disabled = !configured(field) || Boolean(field.readOnly) || Boolean(field.required);
    reset.title = 'Remove this setting from YAML. Default: ' + defaultText(field);
    metadata.append(reset);
    const information = element('div', 'field-information');
    information.append(heading);
    if (description.textContent) information.append(description);
    information.append(metadata);
    const inputContainer = element('div', 'field-control');
    const input = inputFor(field, id);
    inputContainer.append(input);
    const browseKind = field.browse || field.pathKind || field.fileKind;
    if ((browseKind === 'file' || browseKind === 'directory') && field.type === 'string') {
      const browse = createButton('Browse…', 'secondary-button browse-button', () => send('browse', {path: field.path, kind: browseKind}));
      browse.disabled = Boolean(field.readOnly);
      browse.setAttribute('aria-label', 'Browse for ' + (field.label || field.path.join('.')));
      inputContainer.append(browse);
    }
    const error = element('p', 'field-error', invalidFields.get(key) || '');
    error.id = id + '-error';
    error.hidden = !error.textContent;
    error.setAttribute('role', 'alert');
    if (invalidFields.has(key)) input.setAttribute('aria-invalid', 'true');
    row.append(information, inputContainer, error);
    return row;
  }

  function matchingFields(section) {
    const query = search.trim().toLowerCase();
    const fields = Array.isArray(section.fields) ? section.fields : [];
    if (!query) return fields;
    return fields.filter(field => [section.title, field.label, field.description, field.path.join('.')].join(' ').toLowerCase().includes(query));
  }

  function render() {
    if (!state) return;
    const focused = document.activeElement;
    const focusPath = focused && focused.dataset && focused.dataset.path;
    const focusedSearch = focused && focused.id === 'settings-search';
    const selection = focused && typeof focused.selectionStart === 'number' ? [focused.selectionStart, focused.selectionEnd] : undefined;
    const scroll = document.querySelector('.settings-content');
    const scrollTop = scroll ? scroll.scrollTop : 0;
    const sections = Array.isArray(state.sections) ? state.sections : [];
    if (!sections.some(section => section.id === activeSection)) activeSection = sections.length ? sections[0].id : '';
    controls = new Map();
    app.replaceChildren();
    const shell = element('div', 'creator-shell');
    const header = element('header', 'creator-header');
    const brand = element('div', 'brand-mark', 'E');
    brand.setAttribute('aria-hidden', 'true');
    const identity = element('div', 'project-identity');
    const titleRow = element('div', 'project-title-row');
    titleRow.append(element('h1', '', 'ESP-OS Project Creator'), element('span', 'project-kind', state.generated ? 'Generated project' : 'Source project'));
    const projectName = element('div', 'project-name', state.projectName || 'ESP-OS');
    const projectRoot = element('p', 'project-root', state.projectRoot || '');
    projectRoot.title = state.projectRoot || '';
    identity.append(titleRow, projectName, projectRoot);
    const headerActions = element('div', 'header-actions');
    const indicator = element('span', 'save-indicator');
    indicator.id = 'save-indicator';
    indicator.setAttribute('role', 'status');
    headerActions.append(indicator, createButton('Open YAML', 'secondary-button', () => send('openYaml')));
    header.append(brand, identity, headerActions);

    const body = element('div', 'creator-body');
    const sidebar = element('aside', 'settings-sidebar');
    const searchLabel = element('label', 'search-label', 'Find a setting');
    searchLabel.htmlFor = 'settings-search';
    const searchInput = element('input', 'settings-search');
    searchInput.id = 'settings-search';
    searchInput.type = 'search';
    searchInput.value = search;
    searchInput.placeholder = 'Search settings…';
    searchInput.autocomplete = 'off';
    searchInput.addEventListener('input', () => {search = searchInput.value; render();});
    const navigation = element('nav', 'section-navigation');
    navigation.setAttribute('aria-label', 'Project configuration sections');
    for (const section of sections) {
      const count = matchingFields(section).length;
      const button = createButton('', 'section-link' + (section.id === activeSection && !search ? ' active' : ''), () => {
        activeSection = section.id;
        search = '';
        remember();
        render();
        const content = document.querySelector('.settings-content');
        if (content) content.scrollTop = 0;
      });
      button.setAttribute('aria-current', section.id === activeSection && !search ? 'page' : 'false');
      if (search && !count) button.classList.add('no-match');
      button.append(element('span', 'section-name', section.title || titleOf(section.id)), element('span', 'section-count', count));
      navigation.append(button);
    }
    const sidebarHelp = element('p', 'sidebar-help', 'Changes are kept as a draft until you save. Existing comments and settings stay in your YAML.');
    sidebar.append(searchLabel, searchInput, navigation, sidebarHelp);

    const content = element('main', 'settings-content');
    content.setAttribute('aria-label', 'Project settings');
    const notice = element('div', 'status-message');
    notice.id = 'status-message';
    content.append(notice);
    if (Array.isArray(state.issues) && state.issues.length) {
      const issues = element('div', 'configuration-issues');
      issues.setAttribute('role', 'alert');
      issues.append(element('h2', '', 'Configuration needs attention'));
      const list = element('ul');
      state.issues.forEach(issue => list.append(element('li', '', issue)));
      issues.append(list);
      content.append(issues);
    }
    const visible = search ? sections.filter(section => matchingFields(section).length) : sections.filter(section => section.id === activeSection);
    if (search) content.append(element('p', 'search-summary', visible.reduce((count, section) => count + matchingFields(section).length, 0) + ' settings match “' + search + '”'));
    let fieldIndex = 0;
    for (const section of visible) {
      const sectionElement = element('section', 'settings-section');
      const sectionHeading = element('div', 'section-heading');
      sectionHeading.append(element('h2', '', section.title || titleOf(section.id)));
      if (section.description) sectionHeading.append(element('p', '', section.description));
      sectionElement.append(sectionHeading);
      const fields = matchingFields(section);
      if (!fields.length) sectionElement.append(element('p', 'empty-state', 'No settings in this section. Additional options can be edited in YAML.'));
      let group;
      for (const field of fields) {
        if (!Array.isArray(field.path) || !field.path.length) continue;
        if (field.group && field.group !== group) {
          group = field.group;
          sectionElement.append(element('h3', 'field-group', group));
        }
        sectionElement.append(fieldRow(field, fieldIndex++));
      }
      content.append(sectionElement);
    }
    if (!visible.length) content.append(element('p', 'empty-state', 'No matching settings. Try another search, or open YAML for advanced configuration.'));
    body.append(sidebar, content);

    const footer = element('footer', 'creator-footer');
    const footerText = element('p', 'footer-help', state.generated ? 'Save your settings, then regenerate to update the project files.' : 'Source builds read this configuration directly. Save to update espos.yaml.');
    const footerActions = element('div', 'footer-actions');
    footerActions.append(createButton('Reload', 'secondary-button', () => {awaitingReload = true; send('reload');}));
    const validate = createButton('Validate', 'secondary-button', () => send('validate'));
    validate.id = 'validate-settings';
    footerActions.append(validate);
    if (state.generated) {
      const regenerate = createButton('Regenerate project', 'secondary-button', () => send('regenerate'));
      regenerate.id = 'regenerate-project';
      footerActions.append(regenerate);
    } else {
      const configure = createButton('Configure build', 'secondary-button', () => send('configure'));
      configure.id = 'configure-project';
      footerActions.append(configure);
    }
    const save = createButton('Save YAML', 'primary-button', () => {
      if (invalidFields.size) return;
      awaitingSave = true;
      send('save');
      updateChrome();
    });
    save.id = 'save-settings';
    footerActions.append(save);
    footer.append(footerText, footerActions);
    shell.append(header, body, footer);
    app.append(shell);
    updateChrome();
    content.scrollTop = scrollTop;
    if (focusedSearch) {
      searchInput.focus();
      if (selection) searchInput.setSelectionRange(selection[0], selection[1]);
    }
    else if (focusPath) {
      const row = controls.get(focusPath);
      const replacement = row && row.querySelector('[data-path]');
      if (replacement) {
        replacement.focus({preventScroll: true});
        if (selection && typeof replacement.setSelectionRange === 'function' && ['text', 'search', 'password', 'textarea'].includes(replacement.type)) {
          try {replacement.setSelectionRange(selection[0], selection[1]);} catch { /* Number inputs do not expose a text selection. */ }
        }
      }
    }
    send('rendered', {sectionId: activeSection, fieldCount: fieldIndex});
  }

  window.addEventListener('message', event => {
    const message = event.data;
    if (!message || typeof message !== 'object') return;
    if (message.type === 'state' && message.state) {
      // The extension document is authoritative, including Undo and text edits.
      // Ordinary typing receives a small "changed" acknowledgement instead.
      edits.clear();
      invalidFields.clear();
      localErrors.clear();
      serverErrors.clear();
      awaitingSave = false;
      awaitingReload = false;
      state = message.state;
      if (typeof state.activeSection === 'string') activeSection = state.activeSection;
      render();
    } else if (message.type === 'changed') {
      if (state) state.dirty = Boolean(message.dirty);
      if (Array.isArray(message.path)) {
        const key = keyOf(message.path);
        serverErrors.delete(key);
        updateFieldValidity(key);
      }
      updateChrome();
    } else if (message.type === 'fieldError' && Array.isArray(message.path)) {
      const key = keyOf(message.path);
      serverErrors.set(key, typeof message.message === 'string' ? message.message : 'This setting is invalid.');
      updateFieldValidity(key);
    } else if (message.type === 'status') {
      statusMessage = typeof message.message === 'string' ? message.message : '';
      statusError = Boolean(message.error);
      if (statusError) awaitingSave = false;
      updateChrome();
    }
  });

  app.append(element('p', 'loading-state', 'Loading ESP-OS Project Creator…'));
  send('ready');
})();
