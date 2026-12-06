const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const painted = [];
const text = [];
const ctx = {
  fillRect(x, y, w, h) { painted.push({ x, y, w, h, color: this.fillStyle }); },
  fillText(value, x, y) { text.push({ value, x, y, color: this.fillStyle }); },
  drawImage(image, x, y, w, h) { painted.push({ image: true, x, y, w, h }); }
};
const elements = new Map();
const handlers = {};
const html = fs.readFileSync(path.join(__dirname, '../data/web/index.html'), 'utf8');
const form = {
  addEventListener(event, listener) { handlers[event] = listener; },
  elements: Object.fromEntries(Array.from(html.matchAll(/<(?:input|select)\b[^>]*\bname="([^"]+)"/g), ([, name]) => [
    name, { addEventListener() {}, value: '', checked: false }
  ]))
};
const palette = ['#21c75a', '#efb208', '#ef4542', '#6b717b', '#082418', '#52b6ff', '#c686ff', '#ff3473', '#ff8a4a', '#ced3ff'];
const [green, yellow, red, gray, dim] = palette;
const requests = [];
let now = 0;
const mocks = {
  document: {
    querySelector(selector) {
      if (!elements.has(selector)) elements.set(selector, { addEventListener() {}, textContent: '' });
      return selector === '#preview' ? { getContext: () => ctx }
        : selector === '#settings' ? form : elements.get(selector);
    },
    fonts: { load: () => new Promise(() => {}) }
  },
  activeElement: null,
  Image: class { constructor() { this.complete = true; this.naturalWidth = 152; } set src(value) { this.url = value; } },
  performance: { now: () => now },
  async fetch(url, options) {
    requests.push({ url, options });
    return { ok: true, json: async () => url === '/api/state' ? sandbox.snapshot : {} };
  },
  setInterval() {}
};
const app = fs.readFileSync(path.join(__dirname, '../data/web/js/app.js'), 'utf8');
const sandbox = vm.createContext(mocks);
vm.runInContext(app, sandbox);

const run = (script) => vm.runInContext(script, sandbox);
const lampsAt = (y) => painted.filter(p => p.y === y && p.w === 19 && p.h === 19);
const lampColors = (y) => lampsAt(y).map(p => p.color);
const colorInputs = Array.from({ length: 5 }, (_, i) => form.elements[`statusColor${i}`]);
const colorValues = () => colorInputs.map(input => Number(input.value));
const optionValues = html => Array.from(html.matchAll(/<option value="(\d+)">/g), ([, value]) => Number(value));
const rotateSelect = html.match(/<select name="rotateSec">([\s\S]*?)<\/select>/);
assert.deepEqual(optionValues(rotateSelect[1]), [1, 3, 10]);
assert.match(rotateSelect[1], /<option value="5" selected>5<\/option>/);
assert.deepEqual(colorValues(), [0, 1, 2, 3, 4]);
for (const input of colorInputs) {
  assert.deepEqual(optionValues(input.innerHTML), palette.map((_, i) => i), 'each state offers all ten colors');
  assert.match(input.innerHTML, /<option value="4">暗绿（低亮）<\/option>/);
}
run('applySettings({})');
assert.equal(Number(form.elements.rotateSec.value), 5, 'legacy settings get the default interval');
assert.equal(form.elements.wolEnabled.checked, false);
assert.equal(form.elements.pingHost.value, '192.168.1.1');
assert.equal(form.elements.wolMacs.value, '50:D2:F5:AA:BB:C0, 4C:36:4E:45:F8:17');
assert.deepEqual(colorValues(), [0, 1, 2, 3, 4], 'legacy settings get the default palette');
run('applySettings({ rotateSec: 7, statusColors: [9, null, 2.5, 10, "0"] })');
assert.equal(Number(form.elements.rotateSec.value), 5, 'ignore an unsupported interval');
assert.deepEqual(colorValues(), [9, 1, 2, 3, 4], 'ignore invalid color indices');
run('applySettings({})');
sandbox.snapshot = {
  wifi: 'connected', bridge_valid: true, bridge_fresh: true, time_synced: true,
  epoch_ms: Date.parse('2026-11-28T15:59:59Z'), uptime_ms: 0,
  devices: { items: [
    { s: 2, c: 0, l: 0, r: 0 },
    { s: 0, c: 10, l: 2, r: 0, b: 120000 },
    { s: 1, c: 10, l: 2, r: 0, b: 999999 }
  ] },
  network: {
    icmp: [{ loss: 0, latency: 110 }, { loss: 0.4, latency: 0 }],
    tcp: [{ loss: 0, latency: 110 }, { loss: 100, latency: 0 }]
  }
};

run('renderState(snapshot)');
assert.equal(elements.get('#clock-label').textContent, '23:59');
assert.deepEqual(lampColors(93), [gray, green, yellow], 'offline CPU is gray, not red');
assert.deepEqual(lampsAt(93).map(({x}) => x), [51, 133, 214], 'lamps use the full row width');
assert.deepEqual(lampColors(156), [gray, green, gray], 'NET never borrows the CPU status color');
assert.deepEqual(lampColors(181), [yellow, yellow, green, red], 'each probe fills one square');
assert.ok(!painted.some(p => p.y >= 72 && p.h > 19 && !['#000000', '#fff8e8'].includes(p.color)), 'the lamp area has no background panel');
assert.equal(text.find(t => t.value === 'LOAD').color, '#ffd23f');
assert.equal(text.find(t => t.value === 'PING').color, '#54b6ff');
assert.ok(!painted.some(p => p.x === 76 && p.color === '#ff5247'));
assert.ok(painted.some(p => p.x === 49 && p.y === 91 && p.w === 23 && p.h === 1 && p.color === '#fff8e8'), 'highlight one CPU lamp cell');
assert.ok(text.some(t => t.value === 'CPU 0%'), 'show selected lamp value at bottom left');
sandbox.snapshot.uptime_ms = 5000;
run('renderState(snapshot)');
painted.length = 0;
text.length = 0;
run('drawPreview(snapshot)');
assert.ok(painted.some(p => p.x === 131 && p.y === 91 && p.w === 23 && p.h === 1 && p.color === '#fff8e8'), 'rotate one cell left to right');
assert.ok(text.some(t => t.value === 'CPU 10%'), 'selected cell value follows the highlight');
sandbox.snapshot.uptime_ms = 0;
run('renderState(snapshot)');

now = 1000;
painted.length = 0;
text.length = 0;
run('drawPreview(snapshot)');
assert.equal(elements.get('#clock-label').textContent, '00:00');
assert.equal(painted.filter(p => p.x === 76 && p.color === '#ff5247').length, 2);
assert.deepEqual(lampColors(156), [gray, green, gray], 'light traffic stays green');
assert.ok(painted.some(p => p.x === 164 && p.y === 44 && p.w === 24 && p.h === 16 && p.color === '#000000'), 'seconds align with the ESP clock');
assert.ok(painted.some(p => p.y === 32 && p.color === '#d8cdb8'), 'the day is drawn below the month');
assert.ok(text.some(t => t.value === 'CPU') && text.some(t => t.value === 'PING'));
painted.length = 0;
run('drawPreview(snapshot)');
assert.ok(!painted.some(p => p.y < 72), 'leave an unchanged clock untouched');
now = 2000;
painted.length = 0;
run('drawPreview(snapshot)');
assert.ok(painted.filter(p => p.y < 72).every(p => p.x === 76 || (p.x >= 164 && p.x < 188)), 'update only seconds and colon within a minute');
assert.equal(run('formatTimeInput(1380)'), '23:00');
assert.equal(run("parseTimeInput('07:00')"), 420);

painted.length = 0;
sandbox.snapshot.network.tcp = Array.from({length: 9}, () => ({ v: 0 }));
run('drawPreview(snapshot)');
const probeRects = (y) => painted.filter(p => p.y === y && p.w === 13 && p.h === 13);
assert.equal(probeRects(184).length, 6);
assert.equal(probeRects(195).length, 5, 'wrap an 11-probe group into balanced rows');

sandbox.snapshot.epoch_ms = Date.parse('2026-11-28T16:00:00Z');
sandbox.snapshot.devices.items = [
  { s: 0, c: 45, b: 500001 }, { s: 0, c: 92, b: 900000 },
  { s: 0, c: 19, b: 500000 }, { s: 0, c: 0, b: 0 }
];
const sampleStart = now;
run('renderState(snapshot)');
for (const [ms, cpu, net] of [
  [0, [green, red, green, green], [green, green, green, dim]],
  [124, [green, red, green, green], [green, green, green, dim]],
  [125, [dim, dim, green, green], [dim, dim, green, dim]],
  [250, [green, red, dim, green], [green, green, green, dim]],
  [500, [green, red, green, green], [green, green, green, dim]],
  [750, [green, red, dim, green], [green, green, green, dim]],
  [1000, [green, red, green, green], [green, green, green, dim]]
]) {
  now = sampleStart + ms;
  painted.length = 0;
  run('drawPreview(snapshot)');
  assert.deepEqual(lampColors(93), cpu, `CPU at ${ms} ms`);
  assert.deepEqual(lampColors(156), net, `NET at ${ms} ms`);
}

sandbox.snapshot.devices.items = [
  { s: 0, l: 0, r: 0, c: 10, b: 1000 },
  { s: 0, l: 0, r: 0, c: 12, b: 2000 }
];
sandbox.snapshot.network = { icmp: [{ v: 0 }], tcp: [{ v: 0 }] };
sandbox.snapshot.uptime_ms = 10000;
run('renderState(snapshot)');
painted.length = 0;
run('drawPreview(snapshot)');
assert.ok(painted.some(p => p.image && p.w === 152 && p.h === 152), 'show the enlarged character in steady all-green state');
assert.ok(!painted.some(p => p.w === 19 && p.h === 19), 'hide indicator lamps while showing the character');

async function verifySettingsAndRotation() {
  assert.deepEqual(JSON.parse(run('JSON.stringify(STATUS_PALETTE_CSS)')), palette);
  sandbox.snapshot.devices.items = [
    { s: 0, c: 10, lp: 73, rp: 21, l: 1, r: 0, b: 0 },
    { s: 2, c: 20, l: 0, r: 0, b: -1 }
  ];
  sandbox.snapshot.network = { tcp: [{ v: 0 }, { v: 1 }, { v: 2 }, { v: 3 }] };
  sandbox.snapshot.uptime_ms = 0;
  now = 0;
  run('renderState(snapshot)');
  run('applySettings({ statusColors: [9, 8, 7, 6, 5] })');
  assert.deepEqual(colorValues(), [9, 8, 7, 6, 5], 'load each independent selection');
  painted.length = 0;
  run('drawPreview(snapshot)');
  assert.deepEqual(lampColors(93), [palette[9], palette[6]], 'offline CPU uses the unknown/gray color');
  assert.deepEqual(lampColors(156), [palette[5], palette[6]], 'dim and unknown use separate colors');
  assert.deepEqual(lampColors(181), [palette[9], palette[8], palette[7], palette[6]], 'PING uses configured colors');

  form.elements.rotateSec.value = '3';
  form.elements.wolEnabled.checked = true;
  form.elements.pingHost.value = ' 192.168.1.254 ';
  colorInputs.forEach((input, i) => { input.value = String([5, 9, 8, 7, 5][i]); });
  await handlers.submit({ preventDefault() {} });
  const post = requests.find(request => request.url === '/api/settings' && request.options.method === 'POST');
  const payload = JSON.parse(post.options.body);
  assert.equal(payload.rotateSec, 3);
  assert.equal(payload.wolEnabled, true);
  assert.equal(payload.pingHost, '192.168.1.254');
  assert.equal(payload.wolMacs.split(',').length, 2);
  assert.deepEqual(payload.statusColors, [5, 9, 8, 7, 5], 'save five integer indices, allowing repeated colors');
  painted.length = 0;
  run('drawPreview(snapshot)');
  assert.deepEqual(lampColors(93), [palette[5], palette[7]], 'saved colors immediately affect the preview');

  for (const sec of [1, 3, 5, 10]) {
    run(`applySettings({ rotateSec: ${sec} })`);
    assert.equal(Number(form.elements.rotateSec.value), sec);
    for (const [ms, label] of [[0, 'CPU 10%'], [sec * 1000 - 1, 'CPU 10%'], [sec * 1000, 'CPU 20%'], [sec * 2000, 'LOAD 73']]) {
      now = ms;
      text.length = 0;
      run('drawPreview(snapshot)');
      assert.ok(text.some(t => t.value === label && t.x === 8 && t.y === 221), `rotate every ${sec}s: ${ms}ms`);
    }
  }

  now = 300000;
  painted.length = 0;
  text.length = 0;
  run('drawPreview(snapshot)');
  assert.ok(text.some(t => t.x === 8 && t.y === 221), 'leave the selected value after a history interval');
  assert.ok(!painted.some(p => p.y >= 210 && p.color !== '#000000'), 'no history graphics in the footer');
}

verifySettingsAndRotation().then(() => {
  console.log('Preview settings, RGB565 palette, rotating value, text-only footer, blink, character and clock verified');
}).catch(error => {
  console.error(error);
  process.exitCode = 1;
});
