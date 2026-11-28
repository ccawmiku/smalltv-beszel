const $ = (s) => document.querySelector(s);
const form = $('#settings');
const preview = $('#preview');
const ctx = preview.getContext('2d');
let settings = null;
let latestState = null;

const DIGITS = [
  [14,17,19,21,25,17,14], [4,12,4,4,4,4,14], [14,17,1,2,4,8,31],
  [30,1,1,14,1,1,30], [2,6,10,18,31,2,2], [31,16,16,30,1,1,30],
  [14,16,16,30,17,17,14], [31,1,2,4,8,8,8], [14,17,17,14,17,17,14],
  [14,17,17,15,1,1,14]
];

function setMessage(text, error = false) {
  const el = $('#message');
  el.textContent = text;
  el.className = error ? 'message-error' : 'message-ok';
}

function clockParts() {
  const epoch = Number(latestState?.epoch || Math.floor(Date.now() / 1000));
  const tz = Number(settings?.tzMinutes ?? 480);
  const d = new Date((epoch + tz * 60) * 1000);
  return { hour: d.getUTCHours(), minute: d.getUTCMinutes(), date: d };
}

function drawGlyph(n, x, y, color) {
  if (n < 0 || n > 9) return;
  const scale = 7;
  for (let row = 0; row < 7; row++) {
    const bits = DIGITS[n][row];
    for (let col = 0; col < 5; col++) {
      if (bits & (1 << (4 - col))) {
        ctx.fillStyle = color;
        ctx.fillRect(x + col * scale, y + row * scale, scale, scale);
      }
    }
  }
}

function text(value, x, y, color = '#d8cdb8', align = 'left', font = '11px monospace') {
  ctx.fillStyle = color;
  ctx.font = font;
  ctx.textAlign = align;
  ctx.textBaseline = 'top';
  ctx.fillText(String(value), x, y);
}

function drawDivider(y) {
  ctx.fillStyle = '#34293f';
  for (let x = 10; x < 230; x += 5) ctx.fillRect(x, y, 4, 1);
}

function metricColor(v, temp = false) {
  if (v == null || v < 0) return '#8a7f96';
  if (temp) return v >= 70 ? '#ff5247' : v >= 60 ? '#ffd23f' : '#8fe574';
  return v >= 85 ? '#ff5247' : v >= 65 ? '#ffd23f' : '#8fe574';
}

function metric(key, value, suffix = '%') {
  return value == null || value < 0 ? `${key} --` : `${key} ${Math.round(value)}${suffix}`;
}

function drawHostHeader(y, host, ordinal) {
  if (!host) {
    text(`${ordinal} WAITING`, 10, y, '#8a7f96');
    return;
  }
  text(`${ordinal} ${host.name || 'UNKNOWN'}`, 10, y, '#54b6ff', 'left', '12px monospace');
  const up = String(host.status).toLowerCase() === 'up';
  text(up ? 'UP' : 'DOWN', 230, y, up ? '#8fe574' : '#ff5247', 'right', '12px monospace');
  ctx.fillStyle = up ? '#8fe574' : '#ff5247';
  ctx.fillRect(202, y + 5, 6, 6);
}

function drawHostValues(y, host, showTemp) {
  if (!host) {
    text('CPU --   MEM --   DSK --', 10, y + 1, '#8a7f96');
    return;
  }
  const cpu = metric('CPU', host.cpu);
  const mem = metric('MEM', host.mem);
  const dsk = metric('DSK', host.disk);
  const tmp = metric('TMP', showTemp ? host.temp : -1, 'C');
  text(cpu, 10, y + 1, metricColor(host.cpu));
  text(mem, 125, y + 1, metricColor(host.mem));
  text(dsk, 10, y + 15, metricColor(host.disk));
  text(tmp, 125, y + 15, metricColor(host.temp, true));
}

function drawPreview(state) {
  const { hour, minute, date } = clockParts();
  const hosts = state?.hosts || [];
  const fresh = state?.bridge_fresh && state?.wifi === 'connected';
  const status = state?.wifi !== 'connected' ? 'OFFLINE' : fresh ? 'LIVE' : 'STALE';
  const statusColor = state?.wifi !== 'connected' ? '#ff5247' : fresh ? '#8fe574' : '#ffd23f';

  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, 240, 240);

  const dateText = `${date.getUTCFullYear()}-${String(date.getUTCMonth() + 1).padStart(2, '0')}-${String(date.getUTCDate()).padStart(2, '0')} ${['SUN','MON','TUE','WED','THU','FRI','SAT'][date.getUTCDay()]}`;
  text(dateText, 10, 8, '#d8cdb8');
  ctx.fillStyle = statusColor;
  ctx.fillRect(166, 10, 6, 6);
  text(status, 230, 8, statusColor, 'right', '12px monospace');

  const digits = [Math.floor(hour / 10), hour % 10, Math.floor(minute / 10), minute % 10];
  const xs = [18, 61, 135, 178];
  for (let i = 0; i < 4; i++) drawGlyph(digits[i], xs[i] + 3, 26, i < 2 ? '#fff8e8' : '#ffd23f');
  ctx.fillStyle = '#ffd23f';
  ctx.fillRect(116, 36, 7, 7);
  ctx.fillRect(116, 57, 7, 7);

  drawDivider(84);
  drawHostHeader(94, hosts[0], 1);
  drawHostValues(113, hosts[0], settings?.showTemperature ?? true);
  drawDivider(141);
  drawHostHeader(152, hosts[1], 2);
  drawHostValues(171, hosts[1], settings?.showTemperature ?? true);
  drawDivider(201);
  text(fresh ? 'BESZEL SYNC' : 'BESZEL HOLD', 10, 211, '#8a7f96');
  text(state?.bridge_valid ? `AGE ${state.bridge_age_s || 0}s` : (state?.bridge_error || 'NO DATA'), 230, 211, '#8a7f96', 'right');
}

function renderState(state) {
  latestState = state;
  const pill = $('#link');
  const fresh = state.bridge_fresh && state.wifi === 'connected';
  pill.textContent = state.wifi === 'connected' ? (fresh ? '数据在线' : '数据已过期') : '网络离线';
  pill.className = `pill ${fresh ? 'live' : state.wifi === 'connected' ? 'stale' : 'offline'}`;
  const { hour, minute } = clockParts();
  $('#clock-label').textContent = `${String(hour).padStart(2, '0')}:${String(minute).padStart(2, '0')}`;
  const rows = [
    ['网络', `${state.wifi || '-'} · ${state.ssid || '-'}`],
    ['地址', state.ip || '-'],
    ['信号', `${state.rssi || 0} dBm`],
    ['固件', state.fw || '-'],
    ['堆内存', `${state.heap || 0} B / 最大块 ${state.maxblk || 0} B`],
    ['Bridge', `${state.bridge_error || '正常'} · HTTP ${state.bridge_http || 0}`]
  ];
  $('#state').innerHTML = rows.map(([k, v]) => `<dt>${escapeHtml(k)}</dt><dd>${escapeHtml(v)}</dd>`).join('');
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
  try {
    const state = await fetchJson('/api/state');
    renderState(state);
  } catch (error) {
    const pill = $('#link');
    pill.textContent = '连接失败';
    pill.className = 'pill offline';
  }
}

function applySettings(data) {
  settings = data;
  for (const field of ['wifiSSID', 'wifiPass', 'bridgeUrl', 'refreshSec', 'brightness', 'tzMinutes']) {
    if (form.elements[field]) form.elements[field].value = data[field] ?? '';
  }
  form.elements.invertDisplay.checked = Boolean(data.invertDisplay);
  form.elements.showTemperature.checked = Boolean(data.showTemperature);
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
  if (latestState) drawPreview(latestState);
}

async function loadSettings() {
  try {
    applySettings(await fetchJson('/api/settings'));
  } catch (error) {
    setMessage(`读取设置失败：${error.message}`, true);
  }
}

form.elements.brightness.addEventListener('input', () => {
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
});

form.addEventListener('submit', async (event) => {
  event.preventDefault();
  const payload = {
    wifiSSID: form.elements.wifiSSID.value.trim(),
    wifiPass: form.elements.wifiPass.value,
    bridgeUrl: form.elements.bridgeUrl.value.trim(),
    refreshSec: Number(form.elements.refreshSec.value),
    brightness: Number(form.elements.brightness.value),
    tzMinutes: Number(form.elements.tzMinutes.value),
    invertDisplay: form.elements.invertDisplay.checked,
    showTemperature: form.elements.showTemperature.checked
  };
  try {
    const result = await fetchJson('/api/settings', {
      method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(payload)
    });
    settings = { ...settings, ...payload };
    setMessage(result.restart ? '已保存，设备正在重启' : '设置已保存');
    await loadState();
  } catch (error) {
    setMessage(`保存失败：${error.message}`, true);
  }
});

$('#refresh').addEventListener('click', async () => {
  try {
    await fetchJson('/api/refresh', { method: 'POST' });
    setMessage('已请求刷新');
    setTimeout(loadState, 1200);
  } catch (error) {
    setMessage(`刷新失败：${error.message}`, true);
  }
});

$('#reboot').addEventListener('click', async () => {
  if (!confirm('确定重启设备？')) return;
  try {
    await fetchJson('/api/reboot', { method: 'POST' });
    setMessage('设备正在重启');
  } catch (error) {
    setMessage(`重启失败：${error.message}`, true);
  }
});

$('#import').addEventListener('change', async (event) => {
  const file = event.target.files[0];
  if (!file || !confirm('导入设置会覆盖当前配置并重启设备，继续？')) return;
  try {
    const body = await file.text();
    await fetchJson('/api/import', {
      method: 'POST', headers: {'Content-Type': 'application/json'}, body
    });
    setMessage('备份已导入，设备正在重启');
  } catch (error) {
    setMessage(`导入失败：${error.message}`, true);
  }
});

loadSettings();
loadState();
setInterval(loadState, 5000);
setInterval(() => latestState && drawPreview(latestState), 1000);
