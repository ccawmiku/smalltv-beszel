const $ = (s) => document.querySelector(s);
const form = $('#settings');
const preview = $('#preview');
const ctx = preview.getContext('2d');
const P = {
  bg:'#000000', ink:'#fff8e8', dim:'#d8cdb8', line:'#34293f', amber:'#ffd23f', colon:'#ff5247',
  mint:'#8fe574', lilac:'#c385ff', sky:'#54b6ff',
  leds:['#22c55e', '#eab308', '#ef4444', '#6b7280', '#082418']
};
const GREEN = 0, YELLOW = 1, RED = 2, GRAY = 3, DIM = 4;
const BANK_LEFT = 51, BANK_WIDTH = 182, COLUMNS = 10, PROBE_PITCH = 15;
const ROW = { CPU: 87, LOAD: 109, RAM: 131, NET: 153, PING: 178 };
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

function lamp(index, count, center, level) {
  const cols = columns(count);
  const size = count <= 4 ? 19 : count <= 7 ? 16 : 13;
  const span = BANK_WIDTH - size;
  const x = BANK_LEFT + (cols <= 1
    ? Math.floor(span / 2)
    : Math.round(index % cols * span / (cols - 1)));
  const y = center - Math.floor(size / 2);
  rect(x, y, size, size, P.leds[level]);
}

function level(value, fallback = GRAY) {
  return Number.isInteger(value) && value >= GREEN && value <= GRAY ? value : fallback;
}

function lit(now, halfPeriod) {
  return Math.floor(now / halfPeriod) % 2 === 0;
}

function cpuLevel(status, percent, now) {
  if (status !== GREEN) return status;
  if (!Number.isFinite(percent) || percent < 0 || percent > 100) return GRAY;
  if (percent <= 15) return GREEN;
  if (!lit(now, percent <= 40 ? 1000 : 600)) return DIM;
  if (percent > 90) return RED;
  if (percent > 75) return YELLOW;
  return GREEN;
}

function netLevel(status, bytesPerSecond, now) {
  if (status !== GREEN || !Number.isFinite(bytesPerSecond) || bytesPerSecond < 0) return GRAY;
  if (bytesPerSecond === 0) return DIM;
  return lit(now, bytesPerSecond < 125000 ? 1000 : 600) ? GREEN : DIM;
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

function clockParts(elapsed) {
  const epoch = latestState?.epoch_ms ?? (latestState?.epoch || 0) * 1000;
  if (!latestState?.time_synced && epoch <= 1000000000000) return null;
  const offset = settings?.tzMinutes ?? 480;
  return new Date(epoch + elapsed + offset * 60000);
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
  const hh = d ? twoDigits(d.getUTCHours()) : '--';
  const mm = d ? twoDigits(d.getUTCMinutes()) : '--';
  const hourColor = d ? P.ink : P.dim;
  const minuteColor = d ? P.amber : P.dim;
  if (clockFontReady) {
    ctx.font = '86px VT323';
    ctx.textBaseline = 'alphabetic';
    ctx.textAlign = 'left';
    ctx.fillStyle = hourColor;
    ctx.fillText(hh, 16, 58);
    ctx.fillStyle = minuteColor;
    ctx.fillText(mm, 107, 58);
  } else {
    paintNumber(d?.getUTCHours(), 20, 14, hourColor, 6);
    paintNumber(d?.getUTCMinutes(), 111, 14, minuteColor, 6);
  }
  if (d) {
    if (d.getUTCSeconds() % 2 === 0) {
      rect(91, 23, 7, 7, P.colon);
      rect(91, 43, 7, 7, P.colon);
    }
    paintNumber(d.getUTCMonth() + 1, 195, 9, P.ink);
    rect(195, 34, 33, 1, P.line);
    paintNumber(d.getUTCDate(), 195, 39, P.dim);
  }
  const timeLabel = $('#clock-label');
  const label = `${hh}:${mm}`;
  if (timeLabel.textContent !== label) timeLabel.textContent = label;
}

function drawPreview(state) {
  const elapsed = Math.max(0, performance.now() - stateReceivedAt);
  const uptime = state.uptime_ms ?? (state.uptime_s || 0) * 1000;
  const now = (uptime + elapsed) >>> 0;
  const devices = (state.devices?.items ?? fallbackDevices(state)).slice(0, COLUMNS);
  const icmp = (state.network?.icmp || []).slice(0, 16);
  const tcp = (state.network?.tcp || []).slice(0, 16);

  rect(0, 0, 240, 240, P.bg);
  drawTime(clockParts(elapsed));
  for (let x = 8; x < 233; x += 5) {
    rect(x, 72, 1, 1, P.line);
    rect(x, 167, 1, 1, P.line);
  }
  ctx.font = '12px Silkscreen';
  ctx.textAlign = 'left';
  ctx.textBaseline = 'middle';
  for (const [name, y] of Object.entries(ROW)) {
    ctx.fillStyle = LABEL_COLOR[name];
    ctx.fillText(name, 10, y);
  }

  devices.forEach((device, index) => {
    const status = level(device.s);
    const phase = (now + index * 151) >>> 0;
    lamp(index, devices.length, ROW.CPU, cpuLevel(status, device.c, phase));
    lamp(index, devices.length, ROW.LOAD, status === GREEN ? level(device.l) : GRAY);
    lamp(index, devices.length, ROW.RAM, status === GREEN ? level(device.r) : GRAY);
    lamp(index, devices.length, ROW.NET, netLevel(status, device.b, (phase + 350) >>> 0));
  });

  const probes = [...icmp, ...tcp];
  probes.forEach((point, index) => {
    const y = ROW.PING + Math.floor(index / columns(probes.length)) * PROBE_PITCH;
    lamp(index, probes.length, y, level(point.v, probeLevel(point, index >= icmp.length)));
  });
  const footer = state.wifi !== 'connected' ? GRAY : state.bridge_valid && state.bridge_fresh ? GREEN : YELLOW;
  rect(8, 234, 225, 2, P.leds[footer]);
}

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
  settings = data;
  for (const field of ['wifiSSID','wifiPass','bridgeUrl','refreshSec','brightness','tzMinutes']) {
    if (form.elements[field]) form.elements[field].value = data[field] ?? '';
  }
  form.elements.invertDisplay.checked = Boolean(data.invertDisplay);
  form.elements.nightEnabled.checked = Boolean(data.nightEnabled);
  form.elements.nightStart.value = formatTimeInput(data.nightStart ?? 1380);
  form.elements.nightEnd.value = formatTimeInput(data.nightEnd ?? 420);
  form.elements.nightBrightness.value = data.nightBrightness ?? 15;
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
  $('#nightBrightnessOut').textContent = `${form.elements.nightBrightness.value}%`;
  if (latestState) drawPreview(latestState);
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
    brightness: Number(form.elements.brightness.value),
    tzMinutes: Number(form.elements.tzMinutes.value),
    invertDisplay: form.elements.invertDisplay.checked,
    nightEnabled: form.elements.nightEnabled.checked,
    nightStart: parseTimeInput(form.elements.nightStart.value),
    nightEnd: parseTimeInput(form.elements.nightEnd.value),
    nightBrightness: Number(form.elements.nightBrightness.value)
  };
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
