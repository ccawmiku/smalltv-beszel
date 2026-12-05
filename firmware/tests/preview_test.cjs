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
let now = 0;
const mocks = {
  document: {
    querySelector(selector) {
      if (!elements.has(selector)) elements.set(selector, { addEventListener() {}, textContent: '' });
      return selector === '#preview' ? { getContext: () => ctx }
        : selector === '#settings' ? { addEventListener() {}, elements: { brightness: elements.get(selector), nightBrightness: elements.get(selector) } }
        : elements.get(selector);
    },
    fonts: { load: () => new Promise(() => {}) }
  },
  activeElement: null,
  Image: class { constructor() { this.complete = true; this.naturalWidth = 152; } set src(value) { this.url = value; } },
  performance: { now: () => now },
  setInterval() {}
};
const app = fs.readFileSync(path.join(__dirname, '../data/web/js/app.js'), 'utf8');
const sandbox = vm.createContext(mocks);
vm.runInContext(app, sandbox);

const run = (script) => vm.runInContext(script, sandbox);
const lampsAt = (y) => painted.filter(p => p.y === y && p.w === 19 && p.h === 19);
const lampColors = (y) => lampsAt(y).map(p => p.color);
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
assert.deepEqual(lampColors(93), ['#ef4444', '#22c55e', '#eab308'], 'CPU runs left to right');
assert.deepEqual(lampsAt(93).map(({x}) => x), [51, 133, 214], 'lamps use the full row width');
assert.deepEqual(lampColors(156), ['#6b7280', '#22c55e', '#6b7280'], 'NET never borrows the CPU status color');
assert.deepEqual(lampColors(181), ['#eab308', '#eab308', '#22c55e', '#ef4444'], 'each probe fills one square');
assert.ok(!painted.some(p => p.y >= 72 && p.h > 19 && p.color !== '#fff8e8'), 'the lamp area has no background panel');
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
assert.deepEqual(lampColors(156), ['#6b7280', '#22c55e', '#6b7280'], 'light traffic stays green');
assert.ok(painted.some(p => p.y === 32 && p.color === '#d8cdb8'), 'the day is drawn below the month');
assert.ok(text.some(t => t.value === 'CPU') && text.some(t => t.value === 'PING'));
assert.equal(run('formatTimeInput(1380)'), '23:00');
assert.equal(run("parseTimeInput('07:00')"), 420);

painted.length = 0;
sandbox.snapshot.network.tcp = Array.from({length: 9}, () => ({ v: 0 }));
run('drawPreview(snapshot)');
const probeRects = (y) => painted.filter(p => p.y === y && p.w === 13 && p.h === 13);
assert.equal(probeRects(184).length, 6);
assert.equal(probeRects(195).length, 5, 'wrap an 11-probe group into balanced rows');

const green = '#22c55e', dim = '#082418', red = '#ef4444';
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

console.log('Preview lamp order, single-cell selector, value labels, all-green character, blink, midnight and time inputs verified');
