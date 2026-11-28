const $ = (s) => document.querySelector(s);
const form = $('#settings');
const preview = $('#preview');
const ctx = preview.getContext('2d');
const P = {
  bg:'#000000', ink:'#fff8e8', dim:'#d8cdb8', muted:'#8a7f96', line:'#34293f',
  green:'#8fe574', yellow:'#ffd23f', red:'#ff5247', blue:'#54b6ff'
};
let settings = null;
let latestState = null;

function setMessage(text, error = false) {
  const el = $('#message');
  el.textContent = text;
  el.className = error ? 'message-error' : 'message-ok';
}

function rect(x, y, w, h, color) {
  ctx.fillStyle = color;
  ctx.fillRect(Math.round(x), Math.round(y), Math.round(w), Math.round(h));
}

function dotted(y) {
  for (let x = 10; x < 230; x += 5) rect(x, y, 1, 1, P.line);
}

function stateLevelColor(level, status = false) {
  if (level === 0) return P.green;
  if (level === 1) return P.yellow;
  if (level === 2) return status ? P.muted : P.red;
  return P.muted;
}

function lossColor(loss) {
  if (loss == null || loss < 0) return P.muted;
  if (loss > 2) return P.red;
  if (loss > 0) return P.yellow;
  return P.green;
}

function latencyColor(ms) {
  if (ms == null || ms < 0) return P.muted;
  if (ms > 150) return P.red;
  if (ms > 80) return P.yellow;
  return P.green;
}

function fallbackDevices(state) {
  const hosts = state?.hosts || [];
  return hosts.map(h => {
    const loadValue = Math.max(h.cpu ?? -1, h.mem ?? -1, h.disk ?? -1);
    return {
      s: String(h.status).toLowerCase() === 'up' ? 0 : 2,
      l: loadValue < 0 ? 3 : loadValue >= 80 ? 2 : loadValue >= 60 ? 1 : 0,
      r: h.mem == null || h.mem < 0 ? 3 : h.mem >= 80 ? 2 : h.mem >= 60 ? 1 : 0
    };
  });
}

function normalizeLevel(value, fallback = 3) {
  const level = Number(value);
  return Number.isInteger(level) && level >= 0 && level <= 3 ? level : fallback;
}

function getData(state) {
  const devices = state?.devices?.items?.length
    ? state.devices.items.map(x => ({ s: normalizeLevel(x.s), l: normalizeLevel(x.l), r: normalizeLevel(x.r) }))
    : fallbackDevices(state);
  const icmp = state?.network?.icmp || [];
  const tcp = state?.network?.tcp || [];
  return { devices, icmp, tcp };
}

function layout(n, maxSize) {
  const left = 70, width = 160, height = 22;
  if (!n) return [];
  let best = null;
  for (let rows = 1; rows <= Math.min(n, height); rows++) {
    const cols = Math.ceil(n / rows);
    const size = Math.min(maxSize, Math.floor((height - (rows - 1)) / rows), Math.floor((width - (cols - 1)) / cols));
    if (size < 1) continue;
    const score = size * 100 - rows;
    if (!best || score > best.score) best = { rows, cols, size, score };
  }
  if (!best) return [];
  const { rows, size } = best;
  const areaHeight = rows === 1 ? size : height;
  const top = Math.floor((height - areaHeight) / 2);
  const out = [];
  let remaining = n;
  for (let row = 0; row < rows; row++) {
    const inRow = Math.ceil(remaining / (rows - row));
    const yy = top + (rows === 1 ? 0 : Math.round(row * (areaHeight - size) / (rows - 1)));
    for (let col = 0; col < inRow; col++) {
      const x = left + (inRow === 1 ? Math.floor((width - size) / 2) : Math.round(col * (width - size) / (inRow - 1)));
      out.push({ x, y: yy, size });
    }
    remaining -= inRow;
  }
  return out;
}

function sharedSize(data) {
  const densest = Math.max(data.devices.length, data.icmp.length, data.tcp.length);
  return layout(densest, 19)[0]?.size || 1;
}

function drawBlocks(values, y, size, split = false) {
  const boxes = layout(values.length, size);
  boxes.forEach((b, index) => {
    const xx = b.x, yy = y + b.y;
    if (split) {
      const top = Math.floor((b.size - 1) / 2);
      if (top < 1) rect(xx, yy, b.size, b.size, lossColor(values[index].loss));
      else {
        rect(xx, yy, b.size, top, lossColor(values[index].loss));
        rect(xx, yy + top + 1, b.size, b.size - top - 1, latencyColor(values[index].latency));
      }
    } else {
      const level = typeof values[index] === 'number' ? values[index] : values[index].level;
      rect(xx, yy, b.size, b.size, stateLevelColor(level, y === 76));
    }
  });
}

function clockParts() {
  const epoch = Number(latestState?.epoch || Math.floor(Date.now() / 1000));
  const tz = Number(settings?.tzMinutes ?? 480);
  return new Date((epoch + tz * 60) * 1000);
}

function drawTime() {
  const d = clockParts();
  const hh = String(d.getUTCHours()).padStart(2, '0');
  const mm = String(d.getUTCMinutes()).padStart(2, '0');
  ctx.font = '86px VT323';
  ctx.textBaseline = 'middle';
  ctx.textAlign = 'left';
  const widths = [ctx.measureText(hh).width, ctx.measureText(':').width, ctx.measureText(mm).width];
  let x = Math.floor((240 - widths.reduce((a,b)=>a+b,0)) / 2);
  [[hh,P.ink],[':',P.red],[mm,P.yellow]].forEach(([value,color], index) => {
    ctx.fillStyle = color;
    ctx.fillText(value, x, 37);
    x += widths[index];
  });
}

function label(value, y) {
  ctx.font = '12px Silkscreen';
  ctx.textAlign = 'left';
  ctx.textBaseline = 'middle';
  ctx.fillStyle = P.dim;
  ctx.fillText(value, 10, y);
}

function drawPreview(state) {
  const data = getData(state);
  const size = sharedSize(data);
  rect(0, 0, 240, 240, P.bg);
  drawTime();
  dotted(72);
  label('DEV', 87);  drawBlocks(data.devices.map(d => d.s), 76, size);
  label('LOAD', 115); drawBlocks(data.devices.map(d => d.l), 104, size);
  label('RAM', 143);  drawBlocks(data.devices.map(d => d.r), 132, size);
  dotted(158);
  label('ICMP', 176); drawBlocks(data.icmp, 165, size, true);
  label('TCP', 207);  drawBlocks(data.tcp, 196, size, true);
  const fresh = state.bridge_fresh && state.wifi === 'connected';
  rect(10, 230, 220, 1, P.line);
  rect(10, 230, 220, 2, state.wifi !== 'connected' ? P.muted : fresh ? P.green : P.yellow);
}

function renderState(state) {
  latestState = state;
  const pill = $('#link');
  const fresh = state.bridge_fresh && state.wifi === 'connected';
  pill.textContent = state.wifi === 'connected' ? (fresh ? '数据在线' : '数据已过期') : '网络离线';
  pill.className = `pill ${fresh ? 'live' : state.wifi === 'connected' ? 'stale' : 'offline'}`;
  const d = clockParts();
  $('#clock-label').textContent = `${String(d.getUTCHours()).padStart(2,'0')}:${String(d.getUTCMinutes()).padStart(2,'0')}`;
  const rows = [
    ['网络', `${state.wifi || '-'} · ${state.ssid || '-'}`],
    ['地址', state.ip || '-'],
    ['信号', `${state.rssi || 0} dBm`],
    ['固件', state.fw || '-'],
    ['设备', state.devices ? `${state.devices.online || 0}/${state.devices.total || 0} 在线 · ${state.devices.warn || 0} 警告 · ${state.devices.offline || 0} 离线` : '-'],
    ['网络监控', state.network ? `ICMP ${state.network.icmp?.length || 0} · TCP ${state.network.tcp?.length || 0}` : '-'],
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
  $('#brightnessOut').textContent = `${form.elements.brightness.value}%`;
  if (latestState) drawPreview(latestState);
}

async function loadSettings() {
  try { applySettings(await fetchJson('/api/settings')); }
  catch (error) { setMessage(`读取设置失败：${error.message}`, true); }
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
    invertDisplay: form.elements.invertDisplay.checked
  };
  try {
    const result = await fetchJson('/api/settings', { method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(payload) });
    settings = { ...settings, ...payload };
    setMessage(result.restart ? '已保存，设备正在重启' : '设置已保存');
    await loadState();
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

document.fonts.ready.then(() => {
  loadSettings();
  loadState();
});
setInterval(loadState, 5000);
setInterval(() => latestState && drawPreview(latestState), 1000);
