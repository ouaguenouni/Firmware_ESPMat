const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');

const root = path.resolve(__dirname, '..');
const html = fs.readFileSync(path.join(root, 'web/interface.html'), 'utf8');
const embedded = fs.readFileSync(path.join(root, 'web/preview.html'), 'utf8');
new vm.Script(embedded.match(/<script>([\s\S]*)<\/script>/)[1]);
assert.match(html, /<select id="ssid"/);
assert.doesNotMatch(html, /<input id="ssid"/);
assert(html.indexOf('id="wifiDetails"') < html.indexOf('<div class="layout">'));
const source = html.slice(html.indexOf('function updateWiFiControls()'), html.indexOf('/*__GIF_PLAYER__*/'));

// Minimal DOM boundary for testing the actual form handlers, without a browser.
class Element {
  constructor(tag = 'div') {
    this.tag = tag; this.children = []; this.dataset = {}; this._value = '';
    this.text = ''; this.disabled = false; this.required = false; this.open = true;
  }
  get options() { return this.children.filter(child => child.tag === 'option'); }
  get value() { return this._value; }
  set value(value) { this._value = String(value); }
  get selectedOptions() { return this.options.filter(option => option.value === this.value); }
  set textContent(value) { this.text = String(value); this.children = []; }
  get textContent() { return this.text + this.children.map(child => child.textContent).join(''); }
  append(child) { this.children.push(child); if (child.selected) this.value = child.value; }
  replaceChildren(...children) { this.children = []; this.text = ''; this.value = ''; children.forEach(child => this.append(child)); }
}

const networks = [
  {ssid: 'Home WiFi', rssi: -40, secure: true},
  {ssid: 'Workshop', rssi: -70, secure: true},
  {ssid: 'Café & <Friends>', rssi: -80, secure: false},
];

function fixture(responses = [{scanning: false, networks}]) {
  const nodes = Object.fromEntries(['ssid', 'wifiPassword', 'scanWiFi', 'saveWiFi',
    'wifiSecurity', 'wifiScanStatus', 'wifiDetails', 'wifiForm', 'wifiMessage',
    'connectionBadge', 'networkInfo', 'brightness'].map(id => [id, new Element(id === 'ssid' ? 'select' : 'div')]));
  nodes.brightness.oninput = () => {};
  let status = {connected: false, connecting: false, ssid: '', brightness: 30,
    ip: '', hostname: 'matrix-test.local'};
  const calls = [];
  const context = vm.createContext({
    document: {hidden: false, getElementById: id => nodes[id],
      createElement: tag => new Element(tag), createTextNode: value => {const node = new Element('text'); node.textContent = value; return node;}},
    location: {pathname: '/setup'}, URLSearchParams,
    setTimeout: callback => queueMicrotask(callback),
    request: async (url, options = {}) => {
      calls.push({url, options});
      if (url === '/api/status') return status;
      if (url.startsWith('/api/wifi/scan')) return responses.length > 1 ? responses.shift() : responses[0];
      if (url === '/api/wifi') return {ok: true, message: 'Saved; connecting now.'};
      throw new Error('Unexpected request: ' + url);
    },
  });
  vm.runInContext(`const $ = id => document.getElementById(id);
    let lastStatus = null, initialized = true, wifiWasEdited = false, statusRefreshing = false;
    let wifiScanBusy = false, wifiScanLoaded = false, wifiAttemptPending = false;
    let busy = false; const requestedTab = 'studio';
    function stopScroll() {} function setTab() {}
    ${source}`, context);
  return {nodes, calls, run: code => vm.runInContext(code, context), setStatus: value => {status = {...status, ...value};}};
}

(async () => {
  const app = fixture([{scanning: true, networks: []}, {scanning: false, networks}]);
  await app.run('scanWiFi()');
  assert.equal(app.calls.length, 2);
  assert.equal(app.nodes.ssid.options.length, 4);
  assert.equal(app.nodes.saveWiFi.disabled, true);
  assert.equal(app.nodes.ssid.options[3].textContent, 'Café & <Friends> · weak · open');
  assert.equal(app.nodes.ssid.options[3].children.length, 0);

  app.nodes.ssid.value = 'Home WiFi'; app.nodes.ssid.onchange();
  assert.equal(app.nodes.wifiPassword.required, true);
  assert.equal(app.nodes.wifiPassword.minLength, 8);
  assert.equal(app.nodes.saveWiFi.disabled, false);
  app.nodes.wifiPassword.value = 'sample-password';
  await app.run('scanWiFi(true)');
  assert.equal(app.nodes.ssid.value, 'Home WiFi');
  assert.equal(app.nodes.wifiPassword.value, 'sample-password');
  assert.equal(app.calls.at(-1).url, '/api/wifi/scan?refresh=1');

  await app.nodes.wifiForm.onsubmit({preventDefault() {}});
  const posted = app.calls.find(call => call.url === '/api/wifi');
  assert.deepEqual(Object.fromEntries(posted.options.body), {ssid: 'Home WiFi', password: 'sample-password'});
  assert.equal(app.nodes.wifiPassword.value, '');
  assert.equal(app.nodes.saveWiFi.disabled, true);
  app.setStatus({connected: false, connecting: true, ssid: 'Home WiFi'});
  await app.run('refreshStatus()');
  assert.equal(app.nodes.saveWiFi.textContent, 'Connecting…');
  app.setStatus({connected: true, connecting: false, ip: '192.168.1.42'});
  await app.run('refreshStatus()');
  assert.equal(app.nodes.saveWiFi.disabled, false);
  assert(app.nodes.networkInfo.children.some(child => child.href === 'http://192.168.1.42/inge'));

  app.nodes.wifiPassword.value = 'wrong-password';
  await app.nodes.wifiForm.onsubmit({preventDefault() {}});
  app.setStatus({connected: false, connecting: false});
  await app.run('refreshStatus()');
  assert.match(app.nodes.wifiMessage.textContent, /Could not connect/);
  assert.equal(app.nodes.ssid.value, 'Home WiFi');
  assert.equal(app.nodes.saveWiFi.disabled, false);

  app.nodes.wifiPassword.value = 'do-not-send-this';
  app.nodes.ssid.value = 'Café & <Friends>'; app.nodes.ssid.onchange();
  assert.equal(app.nodes.wifiPassword.required, false);
  assert.equal(app.nodes.wifiPassword.disabled, true);
  assert.equal(app.nodes.wifiPassword.value, '');
  await app.nodes.wifiForm.onsubmit({preventDefault() {}});
  assert.deepEqual(Object.fromEntries(app.calls.at(-1).options.body), {ssid: 'Café & <Friends>', password: ''});

  const empty = fixture([{scanning: false, networks: []}]);
  await empty.run('scanWiFi()');
  assert.match(empty.nodes.wifiScanStatus.textContent, /No networks found/);
  assert.equal(empty.nodes.saveWiFi.disabled, true);
  assert.equal(empty.nodes.scanWiFi.disabled, false);

  const error = fixture([{error: 'Scan failed'}]);
  await error.run('scanWiFi()');
  assert.equal(error.nodes.wifiScanStatus.textContent, 'Scan failed');
  assert.equal(error.nodes.scanWiFi.disabled, false);

  const timeout = fixture([{scanning: true}]);
  await timeout.run('scanWiFi()');
  assert.equal(timeout.calls.length, 16);
  assert.match(timeout.nodes.wifiScanStatus.textContent, /took too long/);
  assert.equal(timeout.nodes.scanWiFi.disabled, false);

  const delayed = fixture();
  delayed.setStatus({connecting: true});
  await delayed.run('refreshStatus()');
  assert.equal(delayed.calls.filter(call => call.url.startsWith('/api/wifi/scan')).length, 0);
  delayed.setStatus({connecting: false});
  await delayed.run('refreshStatus()');
  await new Promise(setImmediate);
  assert.equal(delayed.nodes.ssid.options.length, 4);

  console.log('Wi-Fi form: asynchronous scans, literal SSID labels, selection preservation, secure/open submission, password clearing, connection failure/retry, empty results, timeout, and deferred scan passed.');
})().catch(error => {console.error(error); process.exitCode = 1;});
