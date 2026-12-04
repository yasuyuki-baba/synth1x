(() => {
  const plugin = document.querySelector('iplug-synth1x');
  const start = document.querySelector('#startBtn');
  if (!plugin || !start) return;
  const status = document.createElement('span');
  status.setAttribute('role', 'status');
  status.className = 'bank-status';
  const online = document.createElement('button');
  online.textContent = 'Online Banks…';
  online.className = 'bank-trigger';
  online.setAttribute('aria-haspopup', 'dialog');
  const panel = document.createElement('dialog');
  panel.className = 'bank-dialog';
  const header = document.createElement('header');
  const eyebrow = document.createElement('p');
  eyebrow.className = 'bank-kicker';
  eyebrow.textContent = 'SYNTH1X / LIBRARY';
  const title = document.createElement('h2');
  title.id = 'synth1x-online-bank-title';
  title.textContent = 'Online Banks';
  panel.setAttribute('aria-labelledby', title.id);
  const instructions = document.createElement('p');
  instructions.textContent = 'Enter a ZIP URL to load a bank into Library.';
  header.append(eyebrow, title, instructions);
  const examples = document.createElement('section');
  examples.className = 'bank-examples';
  const examplesTitle = document.createElement('h3');
  examplesTitle.textContent = 'Example bank URLs';
  const banks = document.createElement('ul');
  examples.append(examplesTitle, banks);
  const officialBanks = new Map();
  for (const [name, filename] of [
    ['Synth1 Factory Preset', 'factory_preset.zip'],
    ['Rydeen Sound Patch Files', 'rydsound.zip'],
  ]) {
    const url = `https://daichilab.sakura.ne.jp/softsynth/${filename}`;
    officialBanks.set(url, filename);
    const row = document.createElement('li');
    const details = document.createElement('div');
    details.className = 'bank-preset-details';
    const bankUrl = document.createElement('button');
    bankUrl.type = 'button';
    bankUrl.className = 'bank-example-url';
    bankUrl.textContent = url;
    const bankName = document.createElement('p');
    bankName.textContent = name;
    details.append(bankUrl, bankName);
    bankUrl.addEventListener('click', () => {
      input.value = url;
      input.setCustomValidity('');
      input.focus();
    });
    row.append(details);
    banks.append(row);
  }
  const actions = document.createElement('form');
  actions.method = 'dialog';
  actions.className = 'bank-actions';
  const close = document.createElement('button');
  close.textContent = 'Close';
  actions.append(close);
  const urlForm = document.createElement('form');
  urlForm.className = 'bank-url';
  const label = document.createElement('label');
  label.textContent = 'Bank URL';
  label.htmlFor = 'synth1x-bank-url';
  const input = document.createElement('input');
  input.type = 'url';
  input.id = label.htmlFor;
  input.required = true;
  input.placeholder = 'https://example.com/bank.zip';
  const submit = document.createElement('button');
  submit.textContent = 'Load from URL';
  const hint = document.createElement('p');
  hint.id = 'synth1x-bank-url-hint';
  hint.textContent = 'Other banks need a direct HTTPS ZIP URL from a site that allows browser access (CORS).';
  input.setAttribute('aria-describedby', hint.id);
  input.addEventListener('input', () => input.setCustomValidity(''));
  const urlFields = document.createElement('div');
  urlFields.append(input, submit);
  urlForm.append(label, urlFields, hint);
  urlForm.addEventListener('submit', event => {
    event.preventDefault();
    let url;
    try { url = new URL(input.value); } catch { /* handled below */ }
    if (url?.protocol !== 'https:' || url.username || url.password) {
      input.setCustomValidity('Enter an HTTPS URL without embedded credentials.');
      input.reportValidity();
      return;
    }
    const name = url.pathname.split('/').pop() || 'online-bank.zip';
    const official = officialBanks.get(url.href);
    panel.close();
    loadBank(name, () => official ? readOfficialBank(official) : readRemoteBank(url));
  });
  panel.append(header, urlForm, examples, actions);
  document.body.append(panel);
  online.addEventListener('click', () => panel.showModal());
  start.after(online, status);
  const mod = () => plugin._uiModule;
  online.disabled = !plugin.isUIReady;
  plugin.addEventListener('uiready', () => { online.disabled = false; }, {once: true});
  async function readOfficialBank(filename) {
    const response = await fetch(`online-banks/${filename}`);
    if (!response.ok || response.headers.get('Content-Type') !== 'application/zip') {
      throw new Error('Online bank unavailable. Check that the local Synth1X server is running and try again.');
    }
    return response.arrayBuffer();
  }
  async function readRemoteBank(url) {
    const signal = AbortSignal.timeout(30000);
    let response;
    try {
      response = await fetch(url, {credentials: 'omit', referrerPolicy: 'no-referrer', signal});
    } catch {
      throw new Error('Could not fetch the ZIP URL. Check the address, network and CORS permissions.');
    }
    if (!response.ok || !response.body) throw new Error(`ZIP URL returned HTTP ${response.status}.`);
    const reader = response.body.getReader();
    const chunks = [];
    let size = 0;
    try {
      while (true) {
        const {done, value} = await reader.read();
        if (done) break;
        size += value.byteLength;
        if (size > 64 * 1024 * 1024) {
          await reader.cancel();
          throw new Error('The ZIP exceeds 64 MiB.');
        }
        chunks.push(value);
      }
    } finally {
      reader.releaseLock();
    }
    return new Blob(chunks).arrayBuffer();
  }
  async function loadBank(name, read) {
    if (online.disabled) return;
    online.disabled = true;
    status.textContent = `Loading ${name}…`;
    try {
      const result = mod().synth1xOpenBank(name, await read());
      if (result.error) throw new Error(result.error);
      status.textContent = `${name}: ${result.count} patches`;
    } catch (error) {
      status.textContent = error.message;
    } finally {
      online.disabled = false;
    }
  }

  const tag = 0x53315842;
  let request = 0;
  let pending;
  let queued;
  window.synth1xBankPatchInFlight = () => pending !== undefined;
  window.synth1xCancelQueuedBankPatch = () => { queued = undefined; };
  function flush() {
    const controller = plugin.controller;
    if (!queued || controller?.audioContext?.state !== 'running') return;
    const bytes = queued;
    queued = undefined;
    pending = setTimeout(() => finish(false), 5000);
    controller.sendArbitraryMsg(tag, ++request, bytes);
  }
  function finish(loaded) {
    clearTimeout(pending);
    pending = undefined;
    mod().synth1xFinishPatch(loaded);
  }
  plugin.addEventListener('audioready', ({detail: {controller}}) => {
    controller.on('arbitraryMsg', ({msgTag, data}) => {
      if (msgTag !== tag || pending === undefined) return;
      const [id, outcome] = new TextDecoder().decode(data).split(':');
      if (Number(id) === request) finish(outcome === 'ok');
    });
    controller.audioContext.addEventListener('statechange', flush);
    flush();
  });
  window.synth1xSendBankPatch = bytes => {
    queued = bytes;
    flush();
  };
})();

function synth1xInstallWebHost(host) {
  const plugin = document.querySelector('iplug-synth1x');
  const releaseKeys = () => plugin._uiModule?.synth1xReleaseComputerKeys?.();
  let preparing;
  let starting;
  let manuallyStopped = false;
  const held = new Map();
  const getController = host.getController.bind(host);
  const startAudio = host.startAudio.bind(host);
  const stopAudio = host.stopAudio.bind(host);

  host.getController = caps => preparing ??= getController(caps).catch(error => {
    preparing = undefined;
    throw error;
  });
  host.startAudio = () => {
    if (starting) return starting;
    if (host.audioStarted) return Promise.resolve();
    manuallyStopped = false;
    const ready = host.getController(host.getCapabilities());
    // Call resume before awaiting the worklet, while the gesture is active.
    const resumed = host.audioContext.resume();
    starting = Promise.all([ready, resumed]).then(async ([controller]) => {
      await startAudio();
      for (const message of held.values()) controller.sendMidi(...message);
    }).finally(() => {
      held.clear();
      starting = undefined;
    });
    return starting;
  };
  host.stopAudio = () => {
    releaseKeys();
    manuallyStopped = true;
    held.clear();
    stopAudio();
  };
  const report = error => {
    host.setStatus('Audio start failed. Try Start Audio.');
    console.error('Synth1X audio start failed:', error);
  };
  const installKeys = () => {
    const canvas = plugin.canvas;
    if (!canvas) return;
    canvas.tabIndex = 0;
    canvas.addEventListener('pointerdown', () => canvas.focus({preventScroll: true}), {capture: true});
    canvas.addEventListener('blur', releaseKeys);
    window.addEventListener('blur', releaseKeys);
    document.addEventListener('visibilitychange', () => { if (document.hidden) releaseKeys(); });
    const key = event => {
      if (event.composedPath()[0] !== canvas || event.isComposing || document.querySelector('dialog[open]')) return;
      const letter = /^[a-z]$/i.test(event.key) ? event.key.toUpperCase() : '';
      if (!letter) return;
      const up = event.type === 'keyup';
      const modified = event.ctrlKey || event.metaKey || event.altKey;
      if (!up && modified) return;
      if (!up && event.repeat) {
        if ('AWSEDFTGYHUJKOLZX'.includes(letter)) event.preventDefault();
        return;
      }
      if (plugin._uiModule.synth1xComputerKey(letter.charCodeAt(0), up, modified) && !modified) {
        event.preventDefault();
      }
    };
    canvas.addEventListener('keydown', key);
    canvas.addEventListener('keyup', key);
  };
  if (plugin.isUIReady) installKeys();
  else plugin.addEventListener('uiready', installKeys, {once: true});
  const prepare = () => host.getController(host.getCapabilities()).then(() => {
    if (!manuallyStopped && host.audioContext.state === 'running') return host.startAudio();
  }).catch(report);
  if (plugin.isUIReady) prepare();
  else plugin.addEventListener('uiready', prepare, {once: true});

  window.synth1xPlayMidi = (status, note, velocity) => {
    if (host.audioStarted) return false;
    const kind = status & 0xf0;
    const key = (status & 15) * 128 + note;
    if (kind === 0x80 || (kind === 0x90 && !velocity)) held.delete(key);
    else if (kind === 0x90 && !manuallyStopped) {
      held.set(key, [status, note, velocity]);
      host.startAudio().catch(report);
    }
    return true;
  };
}
