/* 旺仔暖手罐 Pro 网页核心：状态轮询、首页、路由、按需加载子页面 */
const $ = (sel, el = document) => el.querySelector(sel);
const view = $('#view');

let S = null;
let C = null;
let route = 'home';
let netTab = 'wifi';
let hist = [];
/* 曲线时间窗口：600 = 10 分钟，1800 = 30 分钟 */
let chartWindow = 600;
const CHART_WIN_KEY = 'wz_chart_win';
try {
  if (Number(localStorage.getItem(CHART_WIN_KEY)) === 1800) chartWindow = 1800;
} catch (e) { /* 隐私模式忽略 */ }
let advUnlocked = false;
let bootError = false;
/* 升级重启期间暂停状态轮询，避免页面每秒弹“设备暂时联系不上” */
let pollSuspend = false;

/* 子页面按需加载：首页在核心里，其余页面第一次进入时才下载。 */
const PAGE_MODULES = {
  thermal: 'p-thermal',
  network: 'p-network',
  settings: 'p-settings',
  simple: 'p-settings',
  advanced: 'p-adv',
};
const pageModules = {};
const assetBase = (function () {
  const src = document.currentScript ? document.currentScript.src : '';
  const cut = src.lastIndexOf('/');
  return cut > 0 ? src.slice(0, cut + 1) : '/';
})();

const esc = (s) => String(s == null ? '' : s).replace(/[&<>"']/g, (c) => ({
  '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
}[c]));

function toast(text) {
  const t = $('#toast');
  t.textContent = text;
  t.classList.add('show');
  clearTimeout(t._timer);
  t._timer = setTimeout(() => t.classList.remove('show'), 1800);
}

/* 复制文本：HTTPS 用 clipboard API，HTTP 局域网用 execCommand 兜底，
   都不弹浏览器 prompt。 */
async function copyText(text, okText) {
  const value = String(text || '');
  if (!value) return false;
  try {
    if (navigator.clipboard && window.isSecureContext) {
      await navigator.clipboard.writeText(value);
      toast(okText);
      return true;
    }
  } catch (e) { /* 继续走兜底 */ }
  try {
    const ta = document.createElement('textarea');
    ta.value = value;
    ta.setAttribute('readonly', '');
    ta.style.position = 'fixed';
    ta.style.top = '-100px';
    ta.style.left = '0';
    ta.style.opacity = '0';
    document.body.appendChild(ta);
    ta.focus();
    ta.select();
    ta.setSelectionRange(0, value.length);
    const ok = document.execCommand('copy');
    document.body.removeChild(ta);
    if (ok) {
      toast(okText);
      return true;
    }
  } catch (e) { /* ignore */ }
  toast('复制失败，长按可选中后再复制');
  return false;
}

async function api(path, opts = {}) {
  const headers = Object.assign({ 'Content-Type': 'application/json' }, opts.headers || {});
  const pin = localStorage.getItem('pin');
  if (pin) headers['X-Device-PIN'] = pin;
  let res;
  try {
    res = await fetch('/api/v1' + path, Object.assign({}, opts, { headers }));
  } catch (e) {
    if (!pollSuspend) toast('设备暂时联系不上');
    return { ok: false };
  }
  if (res.status === 401) {
    const p = prompt('请输入网页访问 PIN');
    if (p) {
      localStorage.setItem('pin', p);
      return api(path, opts);
    }
    return { ok: false };
  }
  try {
    return await res.json();
  } catch (e) {
    return { ok: false };
  }
}

function applyTheme(theme) {
  document.documentElement.dataset.theme = Number(theme) === 1 ? 'dark' : 'light';
  document.querySelector('meta[name="theme-color"]').setAttribute(
    'content', Number(theme) === 1 ? '#121110' : '#f7f4f0');
}

function applyChrome() {
  if (!S) return;
  $('#deviceName').textContent = S.device_name || '旺仔暖手罐 Pro';
  const dot = $('#netDot');
  const cloudOnline = S.wifi && S.cloud && S.cloud.state === 6;
  if (cloudOnline) {
    /* 已连互联网：绿灯闪烁 */
    dot.className = 'dot linking';
    dot.title = '设备已连接互联网';
  } else {
    /* 仍能从网页访问设备（局域网/AP），只是设备没连互联网：绿灯常亮 */
    dot.className = 'dot online';
    dot.title = S.wifi ? '设备已连接，但云端未在线' : '通过设备局域网访问，未连接互联网';
  }
}

function statusChip() {
  if (!S) return { cls: 'idle', text: '读取中' };
  if (S.fault) return { cls: 'danger', text: S.fault };
  if (S.heater) {
    if (S.duty > 0) return { cls: 'danger', text: '正在努力升温' };
    return { cls: 'ok', text: '正在努力恒温' };
  }
  return { cls: 'idle', text: '待机中' };
}

function batteryStroke(pct) {
  const p = Math.max(0, Math.min(100, Number(pct) || 0));
  let h;
  if (p <= 20) h = 0;                         // 红
  else if (p <= 40) h = (p - 20) / 20 * 45;    // 红 → 黄
  else if (p <= 50) h = 45 + (p - 40) / 10 * 75; // 黄 → 绿
  else h = 120;                               // 绿
  return `hsl(${h}, 72%, 48%)`;
}

function setRing(el, pct) {
  if (!el) return;
  const c = 2 * Math.PI * 52;
  const v = Math.max(0, Math.min(100, Number(pct) || 0));
  el.style.strokeDasharray = String(c);
  el.style.strokeDashoffset = String(c * (1 - v / 100));
  if (el.id === 'batRing') el.style.stroke = batteryStroke(v);
}

function fmtOutput(sec, blank) {
  const s = Math.max(0, Math.floor(Number(sec) || 0));
  if (blank && s === 0) return '--m--s';
  const m = String(Math.floor((s % 3600) / 60)).padStart(2, '0');
  const ss = String(s % 60).padStart(2, '0');
  if (s < 3600) return m + 'm' + ss + 's';
  return Math.floor(s / 3600) + 'h' + m + 'm' + ss + 's';
}

function fmtMinutes(minutes) {
  const m = Math.max(0, Math.round(minutes || 0));
  if (m >= 6039) return '99h99m';
  return Math.floor(m / 60) + 'h' + String(m % 60).padStart(2, '0') + 'm';
}

function chargeText() {
  if (!S) return '99h99m';
  if (S.charge_valid && Number(S.charge_min) < 6039) return fmtMinutes(S.charge_min);
  return '99h99m';
}

function remainText() {
  if (!S) return '99h99m';
  if (S.charging) return chargeText();
  if (S.remaining_valid && Number(S.remaining) < 6039) return fmtMinutes(S.remaining);
  return '99h99m';
}

function exclaim(text) {
  const t = String(text || '').trim();
  if (!t) return '';
  return /[！!]$/.test(t) ? t : t.replace(/[。.]$/, '') + '！';
}

const BANNER_ICON = {
  danger: `<svg class="banner-icon" viewBox="0 0 24 24" aria-hidden="true"><circle cx="12" cy="12" r="10" fill="currentColor"/><rect x="11" y="6" width="2" height="8" rx="1" fill="#fff"/><circle cx="12" cy="17.2" r="1.3" fill="#fff"/></svg>`,
  warn: `<svg class="banner-icon" viewBox="0 0 24 24" aria-hidden="true"><path d="M12 2.2 23 21H1Z" fill="currentColor"/><rect x="11" y="9" width="2" height="6" rx="1" fill="#fff"/><circle cx="12" cy="18" r="1.2" fill="#fff"/></svg>`,
};

function updateBanner() {
  const b = $('#banner');
  if (!b) return;
  if (!S) { b.hidden = true; b.innerHTML = ''; return; }

  const items = [];
  const add = (level, text) => items.push({ level, text });

  if (S.fault) {
    add('danger', '系统告警：' + S.fault);
  } else if (!S.temp_ok) {
    add('danger', '温度传感器异常，温控已暂停');
  }

  if (S.battery <= 0) {
    add('warn', '严重亏电，请立即充电');
  } else if (S.battery <= 10) {
    add('warn', `电量过低（${Math.round(S.battery)}%），请立即充电`);
  } else if (S.battery <= 20) {
    add('warn', `电量不足（${Math.round(S.battery)}%），请尽快充电`);
  } else if (S.battery <= 30) {
    add('warn', `电量较低（${Math.round(S.battery)}%），建议充电`);
  }

  if (S.cloud && S.cloud.state === 7) {
    add('warn', '云端连接异常' + (S.cloud.message ? '：' + S.cloud.message : ''));
  } else if (S.cloud && S.cloud.protocol !== 0 && S.cloud.state === 4) {
    add('warn', '官方协议等待后台签发');
  } else if (S.cloud && S.cloud.protocol !== 0 && !S.wifi) {
    add('warn', '未连接网络，云端暂不可用');
  }

  if (!items.length) {
    b.hidden = true;
    b.innerHTML = '';
    return;
  }
  b.hidden = false;
  b.innerHTML = items.map((it) =>
    `<div class="banner ${it.level}">${BANNER_ICON[it.level]}<span>${esc(exclaim(it.text))}</span></div>`
  ).join('');
}

function updateLive() {
  if (!S) return;
  applyChrome();
  updateBanner();
  updateFlashUI();

  const chip = statusChip();
  const chipEl = $('#chip');
  if (chipEl) {
    chipEl.textContent = chip.text;
    chipEl.className = 'chip ' + chip.cls;
  }

  const set = (id, v) => { const el = $('#' + id); if (el) el.textContent = v; };

  set('curTemp', S.temp_ok ? Number(S.temp).toFixed(1) : 'NC');
  set('heroTarget', Number(S.setpoint).toFixed(0));
  set('remain', remainText());
  const heatBtn = $('#heaterToggle');
  if (heatBtn) {
    heatBtn.textContent = S.heater ? '停止加热' : '开始加热';
    heatBtn.classList.toggle('primary', !S.heater);
    heatBtn.classList.toggle('heater-stop', !!S.heater);
    heatBtn.classList.remove('danger');
    heatBtn.disabled = !!S.fault;
  }

  if (S.temp_ok) {
    const pct = Math.max(0, Math.min(100, (Number(S.temp) / Math.max(1, Number(S.setpoint))) * 100));
    const bar = $('#tempBar');
    if (bar) bar.style.width = pct + '%';
  } else {
    const bar = $('#tempBar');
    if (bar) bar.style.width = '0%';
  }
  set('batPct', S.battery);
  const batState = S.charge_full ? '已充满' :
    (S.charging ? '充电中' :
      (Number(S.current) > 0.01 || Number(S.power) > 0.05 || S.heater ? '放电中' : '待机'));
  set('batLabel', batState);
  set('remainLabel', S.charging ? '预计充满' : '预计可用');
  set('remain', S.charge_full ? '已满' : (S.charging ? chargeText() : remainText()));
  const dl = $('#detailRemainLabel');
  if (dl) dl.textContent = S.charging ? '预计充满' : '预计可用';
  const batRingEl = $('#batRing');
  if (batRingEl) batRingEl.classList.toggle('charging', !!S.charging);
  const inaOk = S.ina_ok !== false;
  set('voltage', inaOk ? Number(S.voltage).toFixed(2) : '--');
  set('current', inaOk ? Number(S.current).toFixed(2) : '--');
  set('power', inaOk ? Number(S.power).toFixed(1) : '--');

  set('detailCharge', S.charge_full ? '已充满' : batState);
  set('detailRemain', S.charge_full ? '已满' : (S.charging ? chargeText() : remainText()));
  set('detailTimer', S.timer_active ? formatCountdown(S.timer_left_s) : '未开启');
  set('detailIp', S.ip || '--');
  set('detailSsid', S.wifi ? (S.ssid || '已连接') : '未连接');
  set('detailRssi', S.wifi ? S.rssi + ' dBm' : '--');
  set('detailCloud', !S.wifi ? '网络离线' :
      (!S.cloud || S.cloud.protocol === 0 ? '云端未启用' : S.cloud.text));
  set('detailUuid', S.cloud && S.cloud.uuid ? S.cloud.uuid : '--');
  set('detailVer', 'v' + S.version);

  if ($('#chart')) drawChart();
  setRing($('#batRing'), S.battery);

  const page = WZ.pages[route];
  if (page && page.onLive) page.onLive();
}

/* ---------- 首页 ---------- */

function renderHome() {
  view.innerHTML = `
    <div class="hero-cards">
      <section class="card temp-card">
        <div class="temp-head">
          <span class="ring-label">当前温度</span>
          <span class="chip" id="chip">读取中</span>
        </div>
        <div class="temp-big"><span id="curTemp">--.-</span><small>°C</small></div>
        <div class="target-line">目标 <strong id="heroTarget">--</strong>°C</div>
        <div class="mini-track"><i id="tempBar"></i></div>
        <div class="actions hero-actions">
          <button class="btn primary block" id="heaterToggle" data-act="heater-toggle">开始加热</button>
        </div>
      </section>

      <section class="card battery-card">
        <div class="ring-block battery-ring">
          <svg class="ring" viewBox="0 0 120 120" aria-hidden="true">
            <circle class="ring-bg" cx="60" cy="60" r="52"></circle>
            <circle class="ring-fg ring-battery" id="batRing" cx="60" cy="60" r="52"></circle>
          </svg>
          <div class="ring-center">
            <div class="ring-value"><span id="batPct">--</span><small>%</small></div>
            <div class="ring-label" id="batLabel">电池状态</div>
          </div>
        </div>
        <div class="remain-mini">
          <span class="muted" id="remainLabel">预计可用</span>
          <strong id="remain">--h--m</strong>
        </div>
      </section>
    </div>

    <div class="metrics">
      <div class="metric card"><span>电压</span><strong id="voltage">--</strong><em>V</em></div>
      <div class="metric card"><span>电流</span><strong id="current">--</strong><em>A</em></div>
      <div class="metric card"><span>功率</span><strong id="power">--</strong><em>W</em></div>
    </div>

    <section class="card chart-card">
      <header>
        <span>温度曲线</span>
        <div class="chart-seg" id="chartSeg">
          <button data-act="chart-win" data-win="600" class="${chartWindow === 600 ? 'active' : ''}">10 分钟</button>
          <button data-act="chart-win" data-win="1800" class="${chartWindow === 1800 ? 'active' : ''}">30 分钟</button>
        </div>
      </header>
      <canvas id="chart"></canvas>
    </section>

    <section class="card list">
      <div class="list-row"><span class="k">充电状态</span><span class="v" id="detailCharge">--</span></div>
      <div class="list-row"><span class="k" id="detailRemainLabel">预计可用</span><span class="v" id="detailRemain">--</span></div>
      <div class="list-row"><span class="k">定时关机</span><span class="v" id="detailTimer">--</span></div>
      <div class="list-row"><span class="k">IP 地址</span><span class="v ip-value"><button class="ip-link" data-act="copy-ip"><span id="detailIp">--</span></button></span></div>
      <div class="list-row"><span class="k">WiFi</span><span class="v" id="detailSsid">--</span></div>
      <div class="list-row"><span class="k">信号</span><span class="v" id="detailRssi">--</span></div>
      <div class="list-row"><span class="k">云端</span><span class="v" id="detailCloud">--</span></div>
      <div class="list-row"><span class="k">UUID</span><span class="v" id="detailUuid">--</span></div>
      <div class="list-row"><span class="k">固件</span><span class="v" id="detailVer">--</span></div>
    </section>
  `;
  updateLive();
  loadHistory();
}

async function loadHistory() {
  const r = await api('/history');
  if (!r.ok) return;
  const raw = Array.isArray(r.data) ? r.data : [];
  const step = Number(r.step_s) || 10;
  hist = raw.map((item, i) => {
    if (Array.isArray(item)) return [Number(item[0]) || 0, Number(item[1])];
    /* 兼容旧格式（纯温度数组）：按固定采样间隔推算时间 */
    return [(raw.length - 1 - i) * step, Number(item)];
  }).filter((p) => Number.isFinite(p[1]));
  drawChart();
}

function setChartWindow(w) {
  chartWindow = Number(w) === 1800 ? 1800 : 600;
  try { localStorage.setItem(CHART_WIN_KEY, String(chartWindow)); } catch (e) { /* ignore */ }
  document.querySelectorAll('#chartSeg button').forEach((b) => {
    b.classList.toggle('active', Number(b.dataset.win) === chartWindow);
  });
  drawChart();
}

/* 温度曲线：横轴是真实时间（10 分钟 / 30 分钟窗口），不是按点数均分 */
function drawChart() {
  const c = $('#chart');
  if (!c) return;
  const w = c.clientWidth || 300, h = c.clientHeight || 140;
  const dpr = window.devicePixelRatio || 1;
  c.width = Math.max(1, Math.round(w * dpr)); c.height = Math.max(1, Math.round(h * dpr));
  const ctx = c.getContext('2d'); ctx.setTransform(dpr, 0, 0, dpr, 0, 0); ctx.clearRect(0, 0, w, h);
  const style = getComputedStyle(document.documentElement);
  const line = style.getPropertyValue('--line').trim() || '#e8e2da';
  const accent = style.getPropertyValue('--accent').trim() || '#d9643a';
  const powerColor = style.getPropertyValue('--gold').trim() || '#dd9f3d';
  const muted = style.getPropertyValue('--muted').trim() || '#7a736c';
  const WINDOW = chartWindow, padL = 38, padR = 38, padT = 18, padB = 18;
  const plotW = Math.max(1, w - padL - padR), plotH = Math.max(1, h - padT - padB);
  const xOf = age => padL + plotW * (1 - Math.max(0, Math.min(WINDOW, age)) / WINDOW);
  ctx.font = '10px -apple-system, BlinkMacSystemFont, "PingFang SC", sans-serif'; ctx.textBaseline = 'middle';
  const tickAges = WINDOW <= 720 ? [600, 300, 0] : [1800, 1200, 600, 0];
  ctx.strokeStyle = line; ctx.lineWidth = 1; ctx.fillStyle = muted;
  for (const age of tickAges) {
    const x = Math.round(xOf(age)) + 0.5, label = age === 0 ? '现在' : '-' + Math.round(age / 60) + 'm';
    ctx.beginPath(); ctx.moveTo(x, padT); ctx.lineTo(x, padT + plotH); ctx.stroke();
    ctx.textAlign = age === 0 ? 'right' : (age >= WINDOW ? 'left' : 'center'); ctx.fillText(label, age === 0 ? Math.min(x, padL + plotW) : (age >= WINDOW ? x + 1 : x), padT + plotH + 10);
  }
  const pts = (hist || []).filter(p => Array.isArray(p) && Number.isFinite(Number(p[0])))
    .map(p => ({ age: Math.max(0, Number(p[0]) || 0), temp: Number(p[1]), power: Number(p[2]) }))
    .filter(p => p.age <= WINDOW).sort((a, b) => b.age - a.age);
  if (S && S.temp_ok && Number.isFinite(Number(S.temp))) pts.push({ age: 0, temp: Number(S.temp), power: Number(S.power) });
  const tempPts = pts.filter(p => Number.isFinite(p.temp));
  const powerPts = pts.filter(p => Number.isFinite(p.power));
  if (!tempPts.length && !powerPts.length) { ctx.fillStyle = muted; ctx.textAlign = 'center'; ctx.fillText('还没有采样数据', padL + plotW / 2, padT + plotH / 2); return; }
  let tmin = tempPts.length ? Math.min(...tempPts.map(p => p.temp)) : 0, tmax = tempPts.length ? Math.max(...tempPts.map(p => p.temp)) : 1;
  if (tmax - tmin < 1) { const mid = (tmax + tmin) / 2; tmin = mid - 0.5; tmax = mid + 0.5; }
  tmin = Math.floor((tmin - 0.3) * 2) / 2; tmax = Math.ceil((tmax + 0.3) * 2) / 2;
  const tspan = Math.max(0.5, tmax - tmin), pmax = Math.max(1, powerPts.length ? Math.max(...powerPts.map(p => Math.abs(p.power))) : 1);
  const pspan = Math.max(1, Math.ceil(pmax * 1.15 * 2) / 2), yTemp = v => padT + plotH - ((v - tmin) / tspan) * plotH, yPower = v => padT + plotH / 2 - (v / pspan) * (plotH / 2 - 4);
  ctx.strokeStyle = line; ctx.fillStyle = muted; ctx.textAlign = 'right';
  for (let i = 0; i < 3; i++) { const v = tmin + tspan * i / 2, y = Math.round(yTemp(v)) + 0.5; ctx.beginPath(); ctx.moveTo(padL, y); ctx.lineTo(padL + plotW, y); ctx.stroke(); ctx.fillText(v.toFixed(1), padL - 5, y); }
  ctx.textAlign = 'left'; for (let i = -1; i <= 1; i++) { const v = pspan * i, y = Math.round(yPower(v)) + 0.5; if (i === 0) { ctx.setLineDash([3, 3]); ctx.beginPath(); ctx.moveTo(padL, y); ctx.lineTo(padL + plotW, y); ctx.stroke(); ctx.setLineDash([]); } ctx.fillText(v.toFixed(0) + 'W', padL + plotW + 5, y); }
  const drawLine = (field, yFn, color) => { ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.lineJoin = 'round'; ctx.beginPath(); let prev = null; for (const p of pts) { const v = p[field]; if (!Number.isFinite(v)) { prev = null; continue; } const x = xOf(p.age), y = yFn(v); if (!prev || Math.abs(prev.age - p.age) > 60) ctx.moveTo(x, y); else ctx.lineTo(x, y); prev = p; } ctx.stroke(); };
  drawLine('temp', yTemp, accent); drawLine('power', yPower, powerColor);
  ctx.font = '10px -apple-system, sans-serif'; ctx.textAlign = 'left'; ctx.fillStyle = accent; ctx.fillText('温度', padL, 9); ctx.fillStyle = powerColor; ctx.fillText('功率', padL + 38, 9);
  const live = pts.find(p => p.age === 0); if (live) { if (Number.isFinite(live.temp)) { ctx.beginPath(); ctx.arc(xOf(0), yTemp(live.temp), 2.5, 0, Math.PI * 2); ctx.fillStyle = accent; ctx.fill(); } if (Number.isFinite(live.power)) { ctx.beginPath(); ctx.arc(xOf(0), yPower(live.power), 2.5, 0, Math.PI * 2); ctx.fillStyle = powerColor; ctx.fill(); } }
}

function modeName(m) {
  return m === 0 ? '实时' : (m === 2 ? '智控' : '回差');
}

function timerFmt(m) {
  m = Math.max(0, Number(m) || 0);
  if (!m) return "OFF";
  if (m < 60) return m + "m";
  return Math.floor(m / 60) + "h" + String(m % 60).padStart(2, "0") + "m";
}

function formatLeft(sec) {
  sec = Math.max(0, Math.floor(Number(sec) || 0));
  const h = Math.floor(sec / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = sec % 60;
  if (h > 0) return h + ' 小时 ' + m + ' 分 ' + s + ' 秒';
  if (m > 0) return m + ' 分 ' + s + ' 秒';
  return s + ' 秒';
}

function formatCountdown(sec) {
  sec = Math.max(0, Number(sec) || 0);
  const h = Math.floor(sec / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = Math.floor(sec % 60);
  const p = (v) => String(v).padStart(2, '0');
  return h > 0 ? h + ':' + p(m) + ':' + p(s) : m + ':' + p(s);
}

/* ---------- 提示灯 / 手电筒 ---------- */

function updateFlashUI() {
  const f = S && S.flash;
  if (!f) return;
  if ($('#flashToggle')) $('#flashToggle').textContent = f.on ? '关闭' : '开启';
  if ($('#flashBright')) $('#flashBright').value = Math.max(0, Math.min(150, f.brightness));
  if ($('#flashBrightVal')) $('#flashBrightVal').textContent = Math.max(0, Math.min(150, f.brightness)) + '%';
  if ($('#flashSos')) $('#flashSos').textContent = f.sos ? '关闭 SOS' : '开启 SOS';
}

async function setFlashBrightness(value) {
  if (!S || !S.flash) return;
  const v = Math.max(0, Math.min(150, Math.round(Number(value) || 0)));
  if ($('#flashBright')) $('#flashBright').value = v;
  if ($('#flashBrightVal')) $('#flashBrightVal').textContent = v + '%';
  await api('/flashlight', {
    method: 'POST',
    body: JSON.stringify({ on: S.flash.on, brightness: v, sos: S.flash.sos }),
  });
  refresh();
}

/* ---------- 路由 ---------- */

function updateTabs() {
  document.querySelectorAll('#tabbar a').forEach((a) => {
    a.classList.toggle('active', a.dataset.tab === (['simple', 'advanced'].includes(route) ? 'settings' : route));
  });
}

function loadPage(name) {
  const mod = PAGE_MODULES[name];
  if (!mod) return Promise.resolve();
  if (!pageModules[mod]) {
    pageModules[mod] = new Promise((resolve, reject) => {
      const s = document.createElement('script');
      s.src = assetBase + mod + '.js';
      s.async = true;
      s.onload = () => resolve();
      s.onerror = () => {
        delete pageModules[mod];
        reject(new Error(mod));
      };
      document.head.appendChild(s);
    });
  }
  return pageModules[mod];
}

async function render() {
  updateTabs();
  document.body.dataset.route = route;
  if (!S) {
    view.innerHTML = bootError
      ? '<section class="card"><p class="muted">设备暂时联系不上，检查一下 WiFi。</p><div class="actions"><button class="btn primary" data-act="reload">重新加载</button></div></section>'
      : '<section class="card"><p class="muted">正在读取设备状态…</p></section>';
    return;
  }
  const name = route;
  if (PAGE_MODULES[name] && !WZ.pages[name]) {
    view.innerHTML = '<section class="card"><p class="muted">正在加载…</p></section>';
    try {
      await loadPage(name);
    } catch (e) {
      if (route === name) {
        view.innerHTML = '<section class="card"><p class="muted">页面加载失败，请刷新重试。</p></section>';
      }
      return;
    }
    if (route !== name) return;
  }
  const page = WZ.pages[name];
  if (page && page.render) page.render();
  else renderHome();
}

function routeFromHash() {
  const parts = location.hash.replace(/^#\/?/, '').split('/');
  const h = parts[0] || 'home';
  route = ['home', 'thermal', 'network', 'settings', 'simple', 'advanced'].includes(h) ? h : 'home';
  if (route === 'network' && ['wifi', 'cloud', 'hotspot'].includes(parts[1])) {
    netTab = parts[1];
  }
  if (route !== 'advanced') advUnlocked = false;
}

window.addEventListener('hashchange', () => {
  routeFromHash();
  render();
  window.scrollTo(0, 0);
});

document.querySelectorAll('#tabbar a').forEach((a) => {
  a.addEventListener('click', () => {
    setTimeout(() => window.scrollTo(0, 0), 0);
  });
});

/* ---------- 公共接口（子页面用） ---------- */

const WZ = window.WZ = {
  get S() { return S; },
  set S(v) { S = v; },
  get C() { return C; },
  set C(v) { C = v; },
  get route() { return route; },
  get netTab() { return netTab; },
  set netTab(v) { netTab = v; },
  get advUnlocked() { return advUnlocked; },
  set advUnlocked(v) { advUnlocked = v; },
  get suspend() { return pollSuspend; },
  set suspend(v) { pollSuspend = !!v; },
  get chartWindow() { return chartWindow; },
  setChartWindow,
  pages: {},
  $, view, esc, toast, api, copyText,
  applyTheme, applyChrome, statusChip, batteryStroke, setRing,
  fmtOutput, fmtMinutes, chargeText, remainText,
  formatLeft, formatCountdown, timerFmt, modeName,
  updateBanner, updateLive, updateFlashUI, setFlashBrightness,
  renderHome, loadHistory, drawChart, render, refresh,
  page(name, def) { WZ.pages[name] = def; },
  openWifiModal,
};

/* ---------- 自绘下拉控件 ---------- */
function closeCustomSelects(except) {
  document.querySelectorAll('.custom-select.is-open').forEach(box => {
    if (box !== except) {
      box.classList.remove('is-open');
      const trigger = box.querySelector('[data-custom-select-trigger]');
      const menu = box.querySelector('.custom-select-menu');
      if (trigger) trigger.setAttribute('aria-expanded', 'false');
      if (menu) menu.hidden = true;
    }
  });
}
function toggleCustomSelect(trigger) {
  const box = trigger.closest('.custom-select');
  if (!box) return;
  const menu = box.querySelector('.custom-select-menu');
  const open = !box.classList.contains('is-open');
  closeCustomSelects(open ? box : null);
  box.classList.toggle('is-open', open);
  trigger.setAttribute('aria-expanded', String(open));
  if (menu) menu.hidden = !open;
  if (open) {
    const selected = box.querySelector('.custom-select-option.selected') || box.querySelector('.custom-select-option');
    if (selected) selected.scrollIntoView({ block: 'nearest' });
  }
}
function chooseCustomSelect(option) {
  const id = option.dataset.customSelectOption;
  const box = option.closest('.custom-select');
  const input = id && document.getElementById(id);
  const triggerValue = id && document.getElementById(id + 'Value');
  if (!box || !input || !triggerValue) return;
  input.value = option.dataset.value ?? '';
  triggerValue.textContent = option.textContent.trim();
  box.querySelectorAll('.custom-select-option').forEach(item => {
    const selected = item === option;
    item.classList.toggle('selected', selected);
    item.setAttribute('aria-selected', String(selected));
  });
  closeCustomSelects();
  input.dispatchEvent(new Event('change', { bubbles: true }));
}
document.addEventListener('click', (e) => {
  const trigger = e.target.closest('[data-custom-select-trigger]');
  if (trigger) { e.preventDefault(); toggleCustomSelect(trigger); return; }
  const option = e.target.closest('[data-custom-select-option]');
  if (option) { e.preventDefault(); chooseCustomSelect(option); return; }
  if (!e.target.closest('.custom-select')) closeCustomSelects();
});
document.addEventListener('keydown', (e) => {
  const trigger = e.target.closest('[data-custom-select-trigger]');
  const box = trigger && e.target.closest('.custom-select');
  if (!trigger || !box) return;
  const options = [...box.querySelectorAll('.custom-select-option')];
  if (!options.length) return;
  const current = Math.max(0, options.findIndex(item => item.classList.contains('selected')));
  let next = current;
  if (e.key === 'ArrowDown') next = Math.min(options.length - 1, current + 1);
  else if (e.key === 'ArrowUp') next = Math.max(0, current - 1);
  else if (e.key === 'Home') next = 0;
  else if (e.key === 'End') next = options.length - 1;
  else if (e.key === 'Escape') { closeCustomSelects(); return; }
  else if (e.key === 'Enter' || e.key === ' ') {
    e.preventDefault();
    if (box.classList.contains('is-open')) chooseCustomSelect(options[current]);
    else toggleCustomSelect(trigger);
    return;
  } else return;
  e.preventDefault();
  if (!box.classList.contains('is-open')) toggleCustomSelect(trigger);
  options[next].focus();
});

/* ---------- 事件分发 ---------- */

const CORE_ACTIONS = {
  async 'copy-ip'() {
    const ip = S && S.ip ? S.ip : '';
    if (!ip) return;
    await copyText(ip, 'IP 已复制');
  },
  async 'heater-toggle'() {
    if (!S) return;
    if (S.fault) { toast('故障状态下不能开启加热'); return; }
    const on = !S.heater;
    /* 充电联锁先在本地拦一次，点了立刻有反馈，不用等一次网络往返 */
    if (on && S.charging && !(C && C.allow_charge_heat)) {
      toast('充电中无法加热，请断开充电');
      return;
    }
    const r = await api('/heater', { method: 'POST', body: JSON.stringify({ on }) });
    if (r.ok) {
      toast(on ? '开始加热' : '停止加热');
      refresh();
    } else {
      toast(r.error || '操作没有生效');
    }
  },
  'reload'() { location.reload(); },
  'chart-win'(el) { setChartWindow(Number(el.dataset.win)); },
};

view.addEventListener('click', async (e) => {
  const el = e.target.closest('[data-act]');
  if (!el) return;
  const act = el.dataset.act;
  const page = WZ.pages[route];
  const fn = (page && page.actions && page.actions[act]) || CORE_ACTIONS[act];
  if (!fn) return;
  await fn(el, e);
});

/* ---------- wifi 密码弹窗 ---------- */

let pendingSsid = '';
function openWifiModal(ssid) {
  pendingSsid = ssid;
  $('#modalTitle').textContent = '连接 ' + ssid;
  $('#modalDesc').textContent = '输入这个网络的密码';
  $('#modalInput').value = '';
  $('#modal').hidden = false;
  setTimeout(() => $('#modalInput').focus(), 50);
}

$('#modalCancel').addEventListener('click', () => { $('#modal').hidden = true; });
$('#modalOk').addEventListener('click', async () => {
  const pass = $('#modalInput').value;
  $('#modal').hidden = true;
  const r = await api('/wifi/connect', { method: 'POST', body: JSON.stringify({ ssid: pendingSsid, password: pass }) });
  if (r.ok) {
    toast('正在连接 ' + pendingSsid);
    setTimeout(refresh, 2500);
  } else {
    toast('连接请求没发出去');
  }
});

/* ---------- 主题 ---------- */

$('#themeBtn').addEventListener('click', async () => {
  const dark = document.documentElement.dataset.theme === 'dark';
  const next = dark ? 0 : 1;
  applyTheme(next);
  if (C) C.theme = next;
  await api('/config', { method: 'PATCH', body: JSON.stringify({ theme: next }) });
});

/* ---------- 启动 ---------- */

async function refresh() {
  if (pollSuspend) return;
  const r = await api('/status');
  if (r.ok) {
    S = r.data;
    if (bootError) {
      bootError = false;
      render();
    }
    updateLive();
  } else {
    const dot = $('#netDot');
    if (dot) dot.className = 'dot offline';
  }
}

async function boot() {
  const c = await api('/config');
  if (c.ok) {
    C = c.data;
    applyTheme(C.theme);
  }
  const q = new URLSearchParams(location.search);
  if (q.get('theme') === 'dark') applyTheme(1);
  if (q.get('theme') === 'light') applyTheme(0);
  const s = await api('/status');
  if (s.ok) S = s.data;
  bootError = !s.ok;
  render();
  setInterval(refresh, 1000);
  setInterval(() => { if (route === 'home' || route === 'thermal') loadHistory(); }, 3000);
  setInterval(() => {
    const page = WZ.pages[route];
    if (page && page.tick) page.tick();
  }, 3000);
}

document.addEventListener('input', (e) => {
  if (e.target.id === 'flashBright' && $('#flashBrightVal')) {
    $('#flashBrightVal').textContent = e.target.value + '%';
  }
});

document.addEventListener('change', async (e) => {
  if (e.target.id === 'otaFile') {
    const f = e.target.files && e.target.files[0];
    if ($('#otaFileName')) $('#otaFileName').textContent = f ? f.name : '未选择文件';
    if ($('#otaPercent')) $('#otaPercent').textContent = f ? '已选择，等待升级' : '等待选择固件';
    return;
  }
  if (e.target.id !== 'flashBright' || !S || !S.flash) return;
  await setFlashBrightness(Number(e.target.value));
});

document.addEventListener('dblclick', async (e) => {
  if (e.target.id !== 'flashBright' || !S || !S.flash) return;
  await setFlashBrightness(Number(e.target.value) + 10);
});

routeFromHash();
window.__WZ_READY = true;
boot();
