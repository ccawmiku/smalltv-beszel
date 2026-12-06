const $ = (s) => document.querySelector(s);
const form = $('#settings');
const preview = $('#preview');
const ctx = preview.getContext('2d');
const P = {
  bg:'#000000', ink:'#fff8e8', dim:'#d8cdb8', line:'#34293f', amber:'#ffd23f', colon:'#ff5247',
  mint:'#8fe574', lilac:'#c385ff', sky:'#54b6ff'
};
const GREEN = 0, YELLOW = 1, RED = 2, GRAY = 3, DIM = 4;
const DEFAULT_ROTATE_SEC = 5;
const DEFAULT_STATUS_COLORS = [0, 1, 2, 3, 4];
const STATUS_PALETTE = [
  ['翠绿', 0x262B], ['金黄', 0xED81], ['亮红', 0xEA28], ['灰色', 0x6B8F], ['暗绿（低亮）', 0x0923],
  ['天蓝', 0x55BF], ['薰衣草紫', 0xC43F], ['玫瑰粉', 0xF9AE], ['橙色', 0xFC49], ['冰蓝', 0xCE9F]
];
const STATUS_PALETTE_CSS = STATUS_PALETTE.map(([, rgb565]) => rgb565ToCss(rgb565));
const statusColorInputs = DEFAULT_STATUS_COLORS.map((index) => form.elements[`statusColor${index}`]);
const BANK_LEFT = 51, BANK_WIDTH = 182, COLUMNS = 10, PROBE_PITCH = 11;
const BEAT_MS = 125, NET_BLINK_ABOVE_BPS = 500000;
const ROW = { CPU: 102, LOAD: 123, RAM: 144, NET: 165, PING: 190 };
const VALUE_Y = 221;
const TAG_COLORS = ['#fff8e8', '#ffd23f', '#8fe574', '#3b82f6', '#c385ff'];
const TAG_NAMES = ['白色', '黄色', '绿色', '蓝色', '紫色'];
const LABEL_COLOR = { CPU: P.ink, LOAD: P.amber, RAM: P.lilac, NET: P.mint, PING: P.sky };
const DIGITS = [
  [14, 17, 19, 21, 25, 17, 14], [4, 12, 4, 4, 4, 4, 14], [14, 17, 1, 2, 4, 8, 31],
  [30, 1, 1, 14, 1, 1, 30], [2, 6, 10, 18, 31, 2, 2], [31, 16, 16, 30, 1, 1, 30],
  [14, 16, 16, 30, 17, 17, 14], [31, 1, 2, 4, 8, 8, 8], [14, 17, 17, 14, 17, 17, 14],
  [14, 17, 17, 15, 1, 1, 14]
];
let settings = null;
let latestState = null;
let stateReceivedAt = 0;
let clockFontReady = false;
let previousClock;
let previousClockFontReady;
let deviceOrder = [];
let devicePreferences = [];
let characterImage = null;
if (typeof Image !== 'undefined') {
  characterImage = new Image();
  characterImage.src = '/character.png';
  characterImage.onload = () => latestState && drawPreview(latestState);
}

function rgb565ToCss(rgb565) {
  const r = (rgb565 >> 11) & 31, g = (rgb565 >> 5) & 63, b = rgb565 & 31;
  const rgb = ((r << 3) | (r >> 2)) * 65536 + ((g << 2) | (g >> 4)) * 256 + ((b << 3) | (b >> 2));
  return `#${rgb.toString(16).padStart(6, '0')}`;
}

function normalizeRotateSec(value) {
  return [1, 3, 5, 10].includes(value) ? value : DEFAULT_ROTATE_SEC;
}

function normalizeStatusColors(value) {
  if (!Array.isArray(value) || value.length !== DEFAULT_STATUS_COLORS.length) return [...DEFAULT_STATUS_COLORS];
  return DEFAULT_STATUS_COLORS.map((fallback, state) => {
    const index = value[state];
    return Number.isInteger(index) && index >= 0 && index < STATUS_PALETTE.length ? index : fallback;
  });
}

const statusColorOptions = STATUS_PALETTE.map(([name], index) => `<option value="${index}">${name}</option>`).join('');
statusColorInputs.forEach((input, index) => {
  input.innerHTML = statusColorOptions;
  input.value = index;
});

function setMessage(text, error = false) {
  const el = $('#message');
  el.textContent = text;
  el.className = error ? 'message-error' : 'message-ok';
}

function rect(x, y, w, h, color) {
  ctx.fillStyle = color;
  ctx.fillRect(x, y, w, h);
}

function columns(count) {
  if (count <= COLUMNS) return count;
  return Math.ceil(count / Math.ceil(count / COLUMNS));
}

function lampX(index, count) {
  const cols = columns(count);
  const size = count <= 4 ? 19 : count <= 7 ? 16 : 13;
  const span = BANK_WIDTH - size;
  return BANK_LEFT + (cols <= 1 ? Math.floor(span / 2) : Math.round(index % cols * span / (cols - 1)));
}

function lamp(index, count, center, level) {
  const size = count <= 4 ? 19 : count <= 7 ? 16 : 13;
  const x = lampX(index, count);
  const y = center - Math.floor(size / 2);
  const indexColor = (settings?.statusColors ?? DEFAULT_STATUS_COLORS)[level];
  rect(x, y, size, size, STATUS_PALETTE_CSS[indexColor]);
}

function level(value, fallback = GRAY) {
  return Number.isInteger(value) && value >= GREEN && value <= GRAY ? value : fallback;
}

function cpuLevel(status, percent, beat) {
  // 掉线（红）表示"没有数据"，显示灰色；仅保留 pending/warn 的黄色提示。
  if (status === RED) return GRAY;
  if (status !== GREEN) return status === YELLOW ? YELLOW : GRAY;
  if (!Number.isFinite(percent) || percent < 0 || percent > 100) return GRAY;
  if (percent <= 15) return GREEN;
  const lit = percent <= 40 ? beat < 2 : beat % 2 === 0;
  if (!lit) return DIM;
  if (percent > 90) return RED;
  if (percent > 75) return YELLOW;
  return GREEN;
}

function netLevel(status, bytesPerSecond, beat) {
  if (status !== GREEN || !Number.isFinite(bytesPerSecond) || bytesPerSecond < 0) return GRAY;
  if (bytesPerSecond === 0) return DIM;
  return bytesPerSecond <= NET_BLINK_ABOVE_BPS || beat % 2 === 0 ? GREEN : DIM;
}

function probeLevel(point, tcp) {
  const loss = point.loss ?? -1;
  const latency = point.latency ?? -1;
  const available = point.ok ?? (latency > 0 || loss > 0);
  if (!available || (latency <= 0 && loss <= 0)) return GRAY;
  if (loss > 20 || latency > (tcp ? 2000 : 500)) return RED;
  if (loss > 0 || latency > (tcp ? 500 : 100)) return YELLOW;
  return latency > 0 && loss === 0 ? GREEN : GRAY;
}

function fallbackDevices(state) {
  const resourceLevel = (value) => value < 0 ? GRAY : value >= 90 ? RED : value >= 65 ? YELLOW : GREEN;
  return (state?.hosts || []).map(h => {
    const status = String(h.status).toLowerCase();
    return {
      s: ['up','online'].includes(status) ? GREEN
        : ['down','offline'].includes(status) ? RED
        : ['pending','warn','warning','degraded'].includes(status) ? YELLOW : GRAY,
      l: resourceLevel(Math.max(h.cpu ?? -1, h.mem ?? -1, h.disk ?? -1)),
      r: resourceLevel(h.mem ?? -1),
      c: h.cpu
    };
  });
}

const twoDigits = (value) => String(value).padStart(2, '0');

function paintNumber(value, x, y, color, scale = 3) {
  for (const digit of value == null ? '--' : twoDigits(value)) {
    const rows = digit === '-' ? [0, 0, 0, 31, 0, 0, 0] : DIGITS[Number(digit)];
    rows.forEach((bits, row) => {
      for (let col = 0; col < 5; col++) {
        if (bits & (1 << (4 - col))) rect(x + col * scale, y + row * scale, scale, scale, color);
      }
    });
    x += 6 * scale;
  }
}

function drawTime(d) {
  const first = previousClock === undefined;
  if (first) rect(0, 0, 240, 72, P.bg);
  const drawLarge = (value, oldValue, x, color) => {
    if (!first && previousClockFontReady === clockFontReady && value === oldValue) return;
    rect(x, 2, 72, 67, P.bg);
    if (clockFontReady) {
      ctx.font = '86px VT323';
      ctx.textBaseline = 'alphabetic';
      ctx.textAlign = 'left';
      ctx.fillStyle = color;
      ctx.fillText(value == null ? '--' : twoDigits(value), x, 58); // 2 + VLW font ascent (56)
    } else {
      paintNumber(value, x + 4, 14, color, 6);
    }
  };
  drawLarge(d?.getUTCHours(), previousClock?.getUTCHours(), 4, d ? P.ink : P.dim);
  drawLarge(d?.getUTCMinutes(), previousClock?.getUTCMinutes(), 88, d ? P.amber : P.dim);

  if (first || d?.getUTCMonth() !== previousClock?.getUTCMonth()) {
    rect(204, 2, 33, 21, P.bg);
    if (d) paintNumber(d.getUTCMonth() + 1, 204, 2, P.ink);
  }
  if (first || d?.getUTCDate() !== previousClock?.getUTCDate()) {
    rect(204, 32, 33, 21, P.bg);
    if (d) paintNumber(d.getUTCDate(), 204, 32, P.dim);
  }
  if (first || Boolean(d) !== Boolean(previousClock)) rect(204, 27, 33, 1, d ? P.line : P.bg);
  if (first || d?.getUTCSeconds() !== previousClock?.getUTCSeconds()) {
    rect(164, 44, 24, 16, P.bg);
    paintNumber(d?.getUTCSeconds(), 164, 44, P.lilac, 2);
  }
  const colonLit = (date) => date?.getUTCSeconds() % 2 === 0;
  if (first || colonLit(d) !== colonLit(previousClock)) {
    const color = colonLit(d) ? P.colon : P.bg;
    rect(76, 23, 7, 7, color);
    rect(76, 43, 7, 7, color);
  }
  previousClock = d;
  previousClockFontReady = clockFontReady;
  const timeLabel = $('#clock-label');
  const label = d ? `${twoDigits(d.getUTCHours())}:${twoDigits(d.getUTCMinutes())}` : '--:--';
  if (timeLabel.textContent !== label) timeLabel.textContent = label;
}

function deviceKey(device, index = 0) {
  return String(device._slotKey || device.id || device.name || `slot-${index + 1}`);
}

function displayDeviceName(device, index) {
  return String(device.name || device.id || `上游设备 ${index + 1}`);
}

function orderedDevices(items) {
  const list = [...items].slice(0, COLUMNS).map((item, index) => {
    const keyed = { ...item, _slotKey: deviceKey(item, index) };
    return { item: keyed, key: keyed._slotKey, index };
  });
  if (!deviceOrder.length) return list.map(entry => entry.item);
  const rank = new Map(deviceOrder.map((id, index) => [id, index]));
  return list.sort((a, b) => (rank.get(a.key) ?? 999) - (rank.get(b.key) ?? 999) || a.index - b.index)
    .map(({ item }) => item);
}

function drawPreview(state) {
  const elapsed = Math.max(0, performance.now() - stateReceivedAt);
  const uptime = ((state.uptime_ms ?? (state.uptime_s || 0) * 1000) + elapsed) >>> 0;
  const epoch = state.epoch_ms ?? (state.epoch || 0) * 1000;
  const hasTime = state.time_synced || epoch > 1000000000000;
  const clock = hasTime ? epoch + elapsed : null;
  const beat = Math.floor((clock ?? uptime) / BEAT_MS) % 4;
  const devices = orderedDevices(state.devices?.items ?? fallbackDevices(state));
  const icmp = (state.network?.icmp || []).slice(0, 16);
  const tcp = (state.network?.tcp || []).slice(0, 16);

  rect(0, 72, 240, 168, P.bg);
  drawTime(clock === null ? null : new Date(clock + (settings?.tzMinutes ?? 480) * 60000));
  for (let x = 8; x < 233; x += 5) {
    rect(x, 72, 1, 1, P.line);
    rect(x, 178, 1, 1, P.line);
  }
  ctx.font = '12px Silkscreen';
  ctx.textAlign = 'left';
  ctx.textBaseline = 'middle';
  for (const [name, y] of Object.entries(ROW)) {
    ctx.fillStyle = LABEL_COLOR[name];
    ctx.fillText(name, 10, y);
  }

  const probes = [...icmp, ...tcp];
  const probeLevels = probes.map((point, index) => level(point.v, probeLevel(point, index >= icmp.length)));
  const allGreen = devices.length > 0 && devices.every(device => {
    const cpu = Number(device.c);
    const net = Number(device.b);
    return level(device.s) === GREEN && level(device.l) === GREEN && level(device.r) === GREEN
      && Number.isFinite(cpu) && cpu >= 0 && cpu <= 15
      && Number.isFinite(net) && net > 0 && net <= NET_BLINK_ABOVE_BPS;
  }) && probeLevels.every(value => value === GREEN);
  if (allGreen && characterImage?.complete && characterImage.naturalWidth) {
    rect(0, 73, 240, 167, P.bg);
    ctx.drawImage(characterImage, 44, 78, 152, 152);
    return;
  }

  devices.forEach((device, index) => {
    const pref = devicePreferences.find(item => item.id === deviceKey(device));
    const label = (pref?.label || String(index + 1).padStart(2, '0')).slice(0, 2);
    const color = TAG_COLORS[Math.max(0, Math.min(4, pref?.color || 0))];
    const size = devices.length <= 4 ? 19 : devices.length <= 7 ? 16 : 13;
    ctx.fillStyle = color;
    ctx.textAlign = 'center';
    ctx.fillText(label, lampX(index, devices.length) + size / 2, 82);
    const status = level(device.s);
    lamp(index, devices.length, ROW.CPU, cpuLevel(status, device.c, beat));
    lamp(index, devices.length, ROW.LOAD, status === GREEN ? level(device.l) : GRAY);
    lamp(index, devices.length, ROW.RAM, status === GREEN ? level(device.r) : GRAY);
    lamp(index, devices.length, ROW.NET, netLevel(status, device.b, beat));
  });

  probeLevels.forEach((value, index) => {
    const y = ROW.PING + Math.floor(index / columns(probes.length)) * PROBE_PITCH;
    lamp(index, probes.length, y, value);
  });
  const totalSlots = devices.length * 4;
  const rotateMs = (settings?.rotateSec ?? DEFAULT_ROTATE_SEC) * 1000;
  const selectedSlot = totalSlots ? Math.floor(uptime / rotateMs) % totalSlots : -1;
  if (selectedSlot >= 0) {
    const metric = Math.floor(selectedSlot / devices.length);
    const deviceIndex = selectedSlot % devices.length;
    const device = devices[deviceIndex];
    const size = devices.length <= 4 ? 19 : devices.length <= 7 ? 16 : 13;
    const center = [ROW.CPU, ROW.LOAD, ROW.RAM, ROW.NET][metric];
    const x = lampX(deviceIndex, devices.length);
    const y = center - Math.floor(size / 2);
    rect(x - 2, y - 2, size + 4, 1, P.ink);
    rect(x - 2, y + size + 1, size + 4, 1, P.ink);
    rect(x - 2, y - 2, 1, size + 4, P.ink);
    rect(x + size + 1, y - 2, 1, size + 4, P.ink);
    const value = [device.c, device.lp, device.rp, device.b][metric];
    const reading = !Number.isFinite(value) || value < 0 ? '--'
      : metric === 0 || metric === 2 ? `${value}%`
      : metric === 1 ? String(value)
      : value >= 1000000 ? `${(Math.round(value / 100000) / 10).toFixed(1)}MB/s`
      : value >= 1000 ? `${(Math.round(value / 100) / 10).toFixed(1)}KB/s` : `${value}B/s`;
    ctx.fillStyle = P.ink;
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.font = '12px Silkscreen';
    ctx.fillText(`${['CPU','LOAD','RAM','NET'][metric]} ${reading}`, 8, VALUE_Y);
  }
}

function ensureDevicePreferences(devices) {
  for (let i = 0; i < devices.length; i++) {
    const id = deviceKey(devices[i]);
    if (!id || devicePreferences.some(item => item.id === id)) continue;
    devicePreferences.push({ id, label: String(i + 1).padStart(2, '0'), color: 0 });
  }
}

function renderDeviceOrder() {
  const list = $('#device-order');
  const empty = $('#device-order-empty');
  if (document.activeElement && list.contains?.(document.activeElement)
    && document.activeElement.matches('input,select')) return;
  const items = latestState?.devices?.items || [];
  if (!items.length) {
    list.innerHTML = '';
    empty.hidden = false;
    return;
  }
  const devices = orderedDevices(items);
  ensureDevicePreferences(devices);
  if (!deviceOrder.length) deviceOrder = devices.map(deviceKey);
  empty.hidden = true;
  list.innerHTML = devices.map((device, index) => {
    const id = deviceKey(device);
    const pref = devicePreferences.find(item => item.id === id) || { label: '', color: 0 };
    const color = Math.max(0, Math.min(4, Number(pref.color) || 0));
    return `<li class="device-row" data-id="${escapeHtml(id)}">
      <span class="device-slot">${String(index + 1).padStart(2, '0')}</span>
      <strong class="device-name">${escapeHtml(displayDeviceName(device, index))}</strong>
      <label class="device-edit">屏幕标记<input data-field="label" value="${escapeHtml(pref.label || '')}" maxlength="2" pattern="[A-Za-z0-9]{0,2}" title="输入两个以内的英文字母或数字" placeholder="${String(index + 1).padStart(2, '0')}"></label>
      <label class="device-edit">颜色<select data-field="color" class="device-color-${['white','yellow','green','blue','purple'][color]}">${TAG_NAMES.map((name, value) => `<option value="${value}" ${value === color ? 'selected' : ''}>${name}</option>`).join('')}</select></label>
      <span class="device-move"><button type="button" class="quiet" data-move="up" aria-label="上移" ${index === 0 ? 'disabled' : ''}>↑</button><button type="button" class="quiet" data-move="down" aria-label="下移" ${index === devices.length - 1 ? 'disabled' : ''}>↓</button></span>
    </li>`;
  }).join('');
}

async function saveDeviceSetup() {
  const list = $('#device-order');
  list.classList.add('device-order-saving');
  try {
    await fetchJson('/api/settings', {
      method: 'POST', headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ deviceOrder, devicePreferences })
    });
    if (settings) {
      settings.deviceOrder = [...deviceOrder];
      settings.devicePreferences = devicePreferences.map(item => ({ ...item }));
    }
    if (latestState) renderState(latestState);
    setMessage('设备灯位、标签和颜色已保存');
  } catch (error) {
    setMessage(`设备设置保存失败：${error.message}`, true);
  } finally {
    list.classList.remove('device-order-saving');
  }
}

$('#device-order').addEventListener('click', async (event) => {
  const button = event.target.closest('[data-move]');
  if (!button) return;
  const id = button.closest('[data-id]').dataset.id;
  const index = deviceOrder.indexOf(id);
  const next = index + (button.dataset.move === 'up' ? -1 : 1);
  if (index < 0 || next < 0 || next >= deviceOrder.length) return;
  [deviceOrder[index], deviceOrder[next]] = [deviceOrder[next], deviceOrder[index]];
  renderDeviceOrder();
  if (latestState) drawPreview(latestState);
  await saveDeviceSetup();
});

$('#device-order').addEventListener('change', async (event) => {
  const input = event.target.closest('[data-field]');
  if (!input) return;
  const row = input.closest('[data-id]');
  const pref = devicePreferences.find(item => item.id === row.dataset.id);
  if (!pref) return;
  if (input.dataset.field === 'label') {
    const label = input.value.trim().toUpperCase();
    if (!/^[A-Z0-9]{0,2}$/.test(label)) {
      setMessage('设备标记只能使用两个以内的英文字母或数字', true);
      input.value = pref.label;
      return;
    }
    pref.label = label;
  } else {
    pref.color = Number(input.value);
  }
  renderDeviceOrder();
  if (latestState) drawPreview(latestState);
  await saveDeviceSetup();
});

function renderState(state) {
  latestState = state;
  stateReceivedAt = performance.now();
  const pill = $('#link');
  const fresh = state.bridge_fresh && state.wifi === 'connected';
  pill.textContent = state.wifi === 'connected' ? (fresh ? '数据在线' : '数据已过期') : '网络离线';
  pill.className = `pill ${fresh ? 'live' : state.wifi === 'connected' ? 'stale' : 'offline'}`;
  const rows = [
    ['网络', `${state.wifi || '-'} · ${state.ssid || '-'}`],
    ['地址', state.ip || '-'],
    ['信号', `${state.rssi || 0} dBm`],
    ['固件', state.fw || '-'],
    ['设备', state.devices ? `${state.devices.online || 0}/${state.devices.total || 0} 在线 · ${state.devices.warn || 0} 警告 · ${state.devices.offline || 0} 离线` : '-'],
    ['延迟探测', state.network ? `${(state.network.icmp?.length || 0) + (state.network.tcp?.length || 0)} 项` : '-'],
    ['堆内存', `${state.heap || 0} B / 最大块 ${state.maxblk || 0} B`],
    ['Bridge', `${state.bridge_error || '正常'} · HTTP ${state.bridge_http || 0}`]
  ];
  $('#state').innerHTML = rows.map(([k,v]) => `<dt>${escapeHtml(k)}</dt><dd>${escapeHtml(v)}</dd>`).join('');
  renderDeviceOrder();
  drawPreview(state);
}

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}

async function fetchJson(url, options) {
  const response = await fetch(url, { cache: 'no-store', ...options });
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || `HTTP ${response.status}`);
  return data;
}

async function loadState() {
  try { renderState(await fetchJson('/api/state')); }
  catch (error) {
    const pill = $('#link');
    pill.textContent = '连接失败';
    pill.className = 'pill offline';
  }
}

function applySettings(data) {
  settings = {
    ...data,
    rotateSec: normalizeRotateSec(data.rotateSec),
    statusColors: normalizeStatusColors(data.statusColors)
  };
  form.elements.rotateSec.value = settings.rotateSec;
  statusColorInputs.forEach((input, state) => { input.value = settings.statusColors[state]; });
  deviceOrder = Array.isArray(data.deviceOrder) ? data.deviceOrder.map(String) : [];
  devicePreferences = Array.isArray(data.devicePreferences) ? data.devicePreferences.map(item => ({
    id: String(item.id || ''), label: String(item.label || ''), color: Number(item.color) || 0
  })) : [];
  for (const field of ['wifiSSID','wifiPass','bridgeUrl','refreshSec','brightness','tzMinutes']) {
    if (form.elements[field]) form.elements[field].value = data[field] ?? '';
  }
  form.elements.invertDisplay.checked = Boolean(data.invertDisplay);
  form.elements.nightEnabled.checked = Boolean(data.nightEnabled);
  form.elements.nightStart.value = formatTimeInput(data.nightStart ?? 1380);
  form.elements.nightEnd.value = formatTimeInput(data.nightEnd ?? 420);
  form.elements.nightBrightness.value = data.nightBrightness ?? 15;
  if (form.elements.wolEnabled) {
    form.elements.wolEnabled.checked = Boolean(data.wolEnabled);
    form.elements.pingHost.value = data.pingHost ?? '192.168.1.1';
    form.elements.wolMacs.value = data.wolMacs ?? '50:D2:F5:AA:BB:C0, 4C:36:4E:45:F8:17';
  }
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
  $('#nightBrightnessOut').textContent = `${form.elements.nightBrightness.value}%`;
  if (latestState) {
    renderDeviceOrder();
    drawPreview(latestState);
  }
}

function formatTimeInput(minutes) {
  return `${twoDigits(Math.floor(minutes / 60))}:${twoDigits(minutes % 60)}`;
}

function parseTimeInput(value) {
  const [hours, minutes] = value.split(':').map(Number);
  return hours * 60 + minutes;
}

async function loadSettings() {
  try { applySettings(await fetchJson('/api/settings')); }
  catch (error) { setMessage(`读取设置失败：${error.message}`, true); }
}

form.elements.brightness.addEventListener('input', () => {
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
});

form.elements.nightBrightness.addEventListener('input', () => {
  $('#nightBrightnessOut').textContent = `${form.elements.nightBrightness.value}%`;
});

form.addEventListener('submit', async (event) => {
  event.preventDefault();
  const payload = {
    wifiSSID: form.elements.wifiSSID.value.trim(),
    wifiPass: form.elements.wifiPass.value,
    bridgeUrl: form.elements.bridgeUrl.value.trim(),
    refreshSec: Number(form.elements.refreshSec.value),
    rotateSec: normalizeRotateSec(Number(form.elements.rotateSec.value)),
    statusColors: normalizeStatusColors(statusColorInputs.map(input => Number(input.value))),
    brightness: Number(form.elements.brightness.value),
    tzMinutes: Number(form.elements.tzMinutes.value),
    invertDisplay: form.elements.invertDisplay.checked,
    nightEnabled: form.elements.nightEnabled.checked,
    nightStart: parseTimeInput(form.elements.nightStart.value),
    nightEnd: parseTimeInput(form.elements.nightEnd.value),
    nightBrightness: Number(form.elements.nightBrightness.value)
  };
  if (form.elements.wolEnabled) {
    payload.wolEnabled = form.elements.wolEnabled.checked;
    payload.pingHost = form.elements.pingHost.value.trim();
    payload.wolMacs = form.elements.wolMacs.value.trim();
  }
  if (payload.nightEnabled && payload.nightStart === payload.nightEnd) {
    setMessage('夜间模式的开始时间和结束时间需要不同', true);
    return;
  }
  try {
    const newPassword = form.elements.webPassword.value;
    const body = newPassword ? { ...payload, webPassword: newPassword } : payload;
    const result = await fetchJson('/api/settings', { method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(body) });
    settings = { ...settings, ...payload };
    form.elements.webPassword.value = '';
    setMessage(result.restart ? '已保存，设备正在重启' : '设置已保存');
    if (!result.restart) await loadState();
  } catch (error) { setMessage(`保存失败：${error.message}`, true); }
});

$('#refresh').addEventListener('click', async () => {
  try { await fetchJson('/api/refresh', { method:'POST' }); setMessage('已请求刷新'); setTimeout(loadState, 1200); }
  catch (error) { setMessage(`刷新失败：${error.message}`, true); }
});

$('#reboot').addEventListener('click', async () => {
  if (!confirm('确定重启设备？')) return;
  try { await fetchJson('/api/reboot', { method:'POST' }); setMessage('设备正在重启'); }
  catch (error) { setMessage(`重启失败：${error.message}`, true); }
});

$('#import').addEventListener('change', async (event) => {
  const file = event.target.files[0];
  if (!file || !confirm('导入设置会覆盖当前配置并重启设备，继续？')) return;
  try {
    await fetchJson('/api/import', { method:'POST', headers:{'Content-Type':'application/json'}, body: await file.text() });
    setMessage('备份已导入，设备正在重启');
  } catch (error) { setMessage(`导入失败：${error.message}`, true); }
});

Promise.allSettled([
  document.fonts.load('86px VT323').then(faces => { clockFontReady = faces.length > 0; }),
  document.fonts.load('12px Silkscreen')
]).then(() => {
  loadSettings();
  loadState();
});
setInterval(loadState, 5000);
setInterval(() => latestState && drawPreview(latestState), 80);
