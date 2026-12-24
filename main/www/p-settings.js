/* 设置子页面：设备、手电筒、校准、系统、输出数据、日志、升级、关于 */
(function () {
  const W = window.WZ;
  const $ = W.$;
  const esc = W.esc;

  let faults = [];
  let resets = [];

  function renderSettings() {
    const S = W.S;
    const cfg = W.C || {};
    const screenOpts = [0, 15, 30, 60, 120, 300];
    W.view.innerHTML = `
      <div class="section-title"><h2>设备</h2><span>昵称与屏幕</span></div>
      <section class="card">
        <div class="field" style="margin-top:0">
          <label>设备名称</label>
          <input class="input" id="devName" value="${esc(cfg.device_name || '旺仔暖手罐 Pro')}">
        </div>
        <div class="field">
          <label for="screenTitle">主界面标题</label>
          <input class="input" id="screenTitle" placeholder="默认：旺仔暖手罐 Pro" value="${esc(cfg.screen_title || '旺仔暖手罐 Pro')}">
          <p class="hint">设备名称用于网页和后台。主界面标题与开机首行可以单独设置，留空时使用“旺仔暖手罐 Pro”。</p>
        </div>
        <div class="field">
          <label for="bootLine1">开机短句</label>
          <input class="input" id="bootLine1" value="${esc(cfg.boot_line1 ?? '暖意正在路上')}" placeholder="第一句">
          <input class="input" id="bootLine2" style="margin-top:8px" value="${esc(cfg.boot_line2 ?? '准备好暖和了吗')}" placeholder="第二句（可选）">
          <p class="hint">两句各显示约 1 秒，只填一句时全程显示。超长文本会自动滚动。</p>
        </div>
        <div class="field">
          <label>自动息屏</label>
          <select id="screenOff">
            ${screenOpts.map((v) => `<option value="${v}" ${Number(cfg.screen_off) === v ? 'selected' : ''}>${v === 0 ? '常亮' : v + ' 秒'}</option>`).join('')}
          </select>
        </div>
        <div class="field">
          <label>屏幕方向</label>
          <select id="rotate">
            <option value="0" ${cfg.rotate ? '' : 'selected'}>0°</option>
            <option value="1" ${cfg.rotate ? 'selected' : ''}>180°</option>
          </select>
        </div>
        <div class="field">
          <label>网页访问 PIN</label>
          <select id="pinEnabled">
            <option value="0" ${cfg.pin_enabled ? '' : 'selected'}>关闭</option>
            <option value="1" ${cfg.pin_enabled ? 'selected' : ''}>开启</option>
          </select>
        </div>
        <div class="field">
          <label>PIN（4–6 位）</label>
          <input class="input" id="pinValue" inputmode="numeric" maxlength="6" placeholder="不修改就留空">
        </div>
        <div class="actions">
          <button class="btn primary block" data-act="save-device">保存设备设置</button>
        </div>
      </section>

      <details class="card more-details">
        <summary>更多设置</summary>
        <div class="details-body">
        <div class="field" style="margin-top:0">
          <label>云平台上报周期（秒，5–15）</label>
          <input class="input" id="reportS" type="number" min="5" max="15" step="1" value="${Number(cfg.report_s || 5)}">
        </div>
        <div class="field">
          <label>电池容量（mAh，1000–20000）</label>
          <input class="input" id="moreCapacity" type="number" min="1000" max="20000" step="100" value="${Number(cfg.batt_capacity_mah || 5200)}">
        </div>
        <div class="field">
          <label>OLED 对比度（0–255）</label>
          <input class="input" id="contrast" type="number" min="0" max="255" step="1" value="${Number(cfg.contrast || 128)}">
        </div>
        <div class="field">
          <label>运行时间结束策略</label>
          <select class="input" id="moreTimerAction">
            <option value="1" ${Number(cfg.timer_action ?? 1) === 1 ? 'selected' : ''}>停止加热并断电（默认）</option>
            <option value="0" ${Number(cfg.timer_action ?? 1) === 0 ? 'selected' : ''}>只停止加热，系统继续运行</option>
          </select>
        </div>
        <div class="field">
          <label>加热异常检测灵敏度（1–10，默认 3）</label>
          <input class="input" id="moreHeaterSens" type="number" min="1" max="10" step="1" value="${Number(cfg.heater_sens || 3)}">
          <p class="hint">数字越大越容易报 E03，越小越稳。只有在占空比稳定、功率波动不大、连续多次采样都没有电流时才会判定，第一次命中会先暂停 2 秒复测。</p>
        </div>
        <div class="actions">
          <button class="btn primary" data-act="save-advanced">保存更多设置</button>
        </div>
        </div>
      </details>

      <div class="section-title"><h2>手电筒</h2><span>照明与 SOS</span></div>
      <section class="card">
        <div class="row">
          <span class="label">照明开关</span>
          <button class="btn" id="flashToggle" data-act="flash-toggle">--</button>
        </div>
        <div class="field" style="margin-top:12px">
          <label>亮度 <span id="flashBrightVal">--%</span></label>
          <input type="range" id="flashBright" min="0" max="150" step="1" value="60">
        </div>
        <div class="row">
          <span class="label">SOS 求救</span>
          <button class="btn" id="flashSos" data-act="flash-sos">--</button>
        </div>
        <p class="hint">0–150% 亮度，滑动条 1% 一档；100% 对应 PWM 160，150% 对应 255。双击滑动条 +10%。SOS 开启后按 ... --- ... 循环闪烁。</p>
      </section>

      <div class="section-title"><h2>校准与补偿</h2><span>温度 / 电压 / 电流</span></div>
      <section class="card">
        <div class="field" style="margin-top:0">
          <label>温度补偿（℃，−10.0 ~ +10.0，步进 0.1）</label>
          <input class="input" id="tempOffset" type="number" step="0.1" min="-10" max="10" value="${Number(cfg.temp_offset || 0).toFixed(1)}">
        </div>
        <div class="field">
          <label>电压补偿（mV，−1000 ~ +1000，步进 10）</label>
          <input class="input" id="voltOffset" type="number" step="10" min="-1000" max="1000" value="${Number(cfg.voltage_offset || 0)}">
        </div>
        <div class="field">
          <label>电流补偿（mA，−2000 ~ +2000，步进 10）</label>
          <input class="input" id="currOffset" type="number" step="10" min="-2000" max="2000" value="${Number(cfg.current_offset_ma || 0)}">
        </div>
        <div class="actions">
          <button class="btn primary" data-act="save-cal">保存补偿</button>
          <button class="btn" data-act="reset-cal">恢复默认</button>
        </div>
        <p class="hint">补偿值会同时影响显示、控温和电量计算；不确定时保持 0。</p>
      </section>

      <div class="section-title"><h2>系统</h2><span>重启与重置</span></div>
      <section class="card">
        <div class="actions" style="margin-top:0">
          <button class="btn" data-act="reboot">重启设备</button>
          <button class="btn danger" data-act="poweroff">系统关机</button>
          <button class="btn danger" data-act="factory">恢复出厂</button>
        </div>
        <p class="hint">恢复出厂会清除名称、温控与云凭证，保留配网记录。</p>
      </section>

      <div class="section-title"><h2>输出数据</h2><span>本次运行</span></div>
      <section class="card list">
        <div class="list-row"><span class="k">单次输出</span><span class="v" id="outputSingle">--m--s</span></div>
        <div class="list-row"><span class="k">使用输出</span><span class="v" id="outputTotal">0m00s</span></div>
        <div class="list-row"><span class="k">输出功率</span><span class="v" id="outputDuty">--%</span></div>
      </section>

      <details class="card more-details log-section">
        <summary>
          <span class="log-heading"><i class="log-bar"></i><strong>历史故障</strong></span>
          <span class="log-count" id="faultCount">--</span>
        </summary>
        <div class="details-body">
          <div id="faultList"><p class="muted">加载中…</p></div>
          <div class="actions">
            <button class="btn" data-act="fault-refresh">刷新</button>
            <button class="btn danger" data-act="fault-clear">清除记录</button>
          </div>
          <p class="hint">点击单条记录展开详情；时间显示 -- 表示设备尚未同步网络时间。</p>
        </div>
      </details>

      <details class="card more-details log-section">
        <summary>
          <span class="log-heading"><i class="log-bar"></i><strong>异常重启</strong></span>
          <span class="log-count" id="resetCount">--</span>
        </summary>
        <div class="details-body">
          <div id="resetList"><p class="muted">加载中…</p></div>
          <div class="actions">
            <button class="btn" data-act="reset-refresh">刷新</button>
            <button class="btn danger" data-act="reset-clear">清空记录</button>
          </div>
          <p class="hint">只记录异常重启；最新一条在最上面。</p>
        </div>
      </details>

      <div class="section-title"><h2>运行日志</h2><span>最近 120 行</span></div>
      <section class="card">
        <pre id="logBox" class="log-box">加载中…</pre>
        <div class="actions">
          <button class="btn" data-act="log-refresh">刷新日志</button>
        </div>
      </section>

      <details class="card more-details log-section">
        <summary><span class="log-heading"><i class="log-bar"></i><strong>日志导出</strong></span><span class="log-summary-action"><span class="muted">下载文件</span><i class="log-chevron" aria-hidden="true">⌄</i></span></summary>
        <div class="details-body">
          <p class="hint">运行数据包含最近 30 分钟的采样，故障记录为持久化故障历史，错误日志包含最近的警告和错误行。</p>
          <div class="actions">
            <button class="btn" data-act="log-export" data-kind="runtime">运行数据 CSV</button>
            <button class="btn" data-act="log-export" data-kind="fault">故障记录 CSV</button>
            <button class="btn" data-act="log-export" data-kind="error">错误日志 TXT</button>
            <button class="btn" data-act="log-export" data-kind="system">完整系统日志 TXT</button>
          </div>
        </div>
      </details>

      <div class="section-title"><h2>系统升级</h2><span id="otaVer">v${S ? S.version : '—'}</span></div>
      <section class="card">
        <input id="otaFile" type="file" accept=".bin" hidden>
        <div class="file-picker">
          <button class="btn" data-act="ota-pick">选择固件</button>
          <span class="file-name" id="otaFileName">未选择文件</span>
        </div>
        <div class="actions">
          <button class="btn primary block" data-act="ota-upload">开始升级</button>
        </div>
        <div class="progress"><i id="otaProgress"></i></div>
        <div class="progress-text" id="otaPercent">等待选择固件</div>
        <p class="hint">解压后选择 PCB 3.0.0 的 OTA 或同分区通用 .bin 文件。网页只更新应用，保留设备配置。请保持供电，等待自动重启。</p>
      </section>

      <div class="section-title"><h2>简易模式</h2><span>并列设置</span></div>
      <section class="card">
        <div class="row"><span class="label">开机自启动</span><span class="muted">${cfg.auto_heat ? '已开启' : '已关闭'}</span></div>
        <div class="row"><span class="label">简易调温</span><span class="muted">${cfg.simple_temp ? '已开启' : '已关闭'}</span></div>
        <div class="actions"><button class="btn primary block" data-act="simple-page">打开简易模式</button></div>
        <p class="hint">简易模式需要先阅读须知。开机自启动和短按调温都默认关闭。</p>
      </section>

      <div class="section-title"><h2>高级设置</h2><span>仅限调试/扩展</span></div>
      <section class="card">
        <div class="actions" style="margin-top:0">
          <button class="btn danger block" data-act="advanced-page">打开高级设置（有风险）</button>
        </div>
        <p class="hint">可调整电池与主控温度上限、过压和低压保护、Wi-Fi 发射功率、边充边用及电流采样方向。</p>
      </section>

      <div class="section-title"><h2>关于</h2><span>设备信息</span></div>
      <section class="card list">
        <div class="list-row"><span class="k">设备名称</span><span class="v">${esc(S && S.device_name ? S.device_name : '旺仔暖手罐 Pro')}</span></div>
        <div class="list-row"><span class="k">型号</span><span class="v">${esc(S && S.model ? S.model : '--')}</span></div>
        <div class="list-row"><span class="k">固件</span><span class="v">v${S ? S.version : '—'}</span></div>
        <div class="list-row"><span class="k">UUID</span><span class="v">${S && S.cloud ? esc(S.cloud.uuid) : '--'}</span></div>
        <div class="list-row"><span class="k">作者</span><span class="v"><a class="author-link" href="https://Wznsg.DIY.zztxa.Top" target="_blank" rel="noopener">Wznsg.DIY.zztxa.Top</a></span></div>
      </section>

      <details class="card more-details">
        <summary>更多详细数据</summary>
        <div class="list">
          <div class="list-row"><span class="k">硬件版本</span><span class="v" id="detailHw">${esc(S && S.hardware_revision ? S.hardware_revision : '--')}</span></div>
          <div class="list-row"><span class="k">芯片</span><span class="v" id="detailChip">${esc(S && S.chip ? S.chip : '--')}</span></div>
          <div class="list-row"><span class="k">IDF</span><span class="v" id="detailIdf">${esc(S && S.idf_version ? S.idf_version : '--')}</span></div>
          <div class="list-row"><span class="k">MAC</span><span class="v" id="detailMac">${esc(S && S.mac ? S.mac : '--')}</span></div>
          <div class="list-row"><span class="k">运行时间</span><span class="v" id="detailUptime">${S ? W.formatLeft(S.uptime) : '--'}</span></div>
          <div class="list-row"><span class="k">设备时间</span><span class="v" id="detailTime">${S ? esc(S.time_text || '未同步') : '--'}</span></div>
          <div class="list-row"><span class="k">构建日期</span><span class="v" id="detailBuild">${S ? esc(S.build_date || '--') : '--'}</span></div>
          <div class="list-row"><span class="k">空闲内存</span><span class="v" id="detailFree">${S ? Math.round(S.free_heap / 1024) + ' KB' : '--'}</span></div>
          <div class="list-row"><span class="k">最低空闲内存</span><span class="v" id="detailMin">${S ? Math.round(S.mem_min_free / 1024) + ' KB' : '--'}</span></div>
          <div class="list-row"><span class="k">已用存储</span><span class="v" id="detailStorage">${S ? (S.storage_used / 1048576).toFixed(2) + ' / ' + (S.storage_total / 1048576).toFixed(2) + ' MB' : '--'}</span></div>
          <div class="list-row"><span class="k">芯片温度</span><span class="v" id="detailChipTemp">${S && S.chip_temp_ok ? Number(S.chip_temp).toFixed(1) + ' °C' : '--'}</span></div>
          <div class="list-row"><span class="k">电池温度</span><span class="v" id="detailBattTemp">${S && S.batt_temp_ok ? Number(S.batt_temp).toFixed(1) + ' °C' : '--'}</span></div>
          <div class="list-row"><span class="k">IP / 信号</span><span class="v" id="detailIpSig">${esc(S && S.ip ? S.ip : '--')} / ${S && S.wifi ? S.rssi + ' dBm' : '--'}</span></div>
          <div class="list-row"><span class="k">故障 / 重启记录</span><span class="v" id="detailFaultReset">${S ? (S.fault_count || 0) + ' / ' + (S.reset_count || 0) : '--'}</span></div>
        </div>
      </details>
      <p class="footer-note">旺仔暖手罐 Pro · 本地控制</p>
    `;
    W.updateFlashUI();
    onLive();
    loadLogs();
    loadFaults();
    loadResets();
  }

  function onLive() {
    const S = W.S;
    if (!S || !$('#detailHw')) return;
    const set = (id, v) => { const el = $('#' + id); if (el) el.textContent = v; };
    set('detailHw', S.hardware_revision || '--');
    set('detailChip', S.chip || '--');
    set('detailIdf', S.idf_version || '--');
    set('detailMac', S.mac || '--');
    set('detailUptime', W.formatLeft(S.uptime));
    set('detailTime', S.time_text || '未同步');
    set('detailBuild', S.build_date || '--');
    set('detailFree', Math.round((S.free_heap || 0) / 1024) + ' KB');
    set('detailMin', Math.round((S.mem_min_free || 0) / 1024) + ' KB');
    set('detailStorage', ((S.storage_used || 0) / 1048576).toFixed(2) + ' / ' + ((S.storage_total || 0) / 1048576).toFixed(2) + ' MB');
    set('detailChipTemp', S.chip_temp_ok ? Number(S.chip_temp).toFixed(1) + ' °C' : '--');
    set('detailBattTemp', S.batt_temp_ok ? Number(S.batt_temp).toFixed(1) + ' °C' : '--');
    set('detailIpSig', (S.ip || '--') + ' / ' + (S.wifi ? S.rssi + ' dBm' : '--'));
    set('detailFaultReset', (S.fault_count || 0) + ' / ' + (S.reset_count || 0));
    set('outputSingle', W.fmtOutput(S.heater ? S.session_s : S.last_output_s, !S.heater));
    set('outputTotal', W.fmtOutput(S.total_output_s, false));
    set('outputDuty', Number(S.duty || 0) + '%');
  }

  async function loadLogs() {
    const box = $('#logBox');
    if (!box) return;
    const headers = {};
    const pin = localStorage.getItem('pin');
    if (pin) headers['X-Device-PIN'] = pin;
    try {
      const res = await fetch('/api/v1/logs', { headers });
      if (!res.ok) throw new Error('http');
      const text = await res.text();
      const atBottom = box.scrollHeight - box.scrollTop - box.clientHeight < 24;
      const lines = (text.trim() || '暂无日志').split(/\r?\n/).map((line) => {
        const safe = esc(line);
        if (/^W \(/.test(line)) return `<span class="w">${safe}</span>`;
        if (/^E \(/.test(line)) return `<span class="e">${safe}</span>`;
        return safe;
      });
      box.innerHTML = lines.join('\n');
      if (atBottom) box.scrollTop = box.scrollHeight;
    } catch (e) {
      box.textContent = '日志读取失败';
    }
  }

  async function exportLog(kind) {
    const pin = localStorage.getItem('pin');
    const headers = pin ? { 'X-Device-PIN': pin } : {};
    const stamp = new Date();
    const date = stamp.toISOString().slice(0, 10);
    const time = String(stamp.getHours()).padStart(2, '0') + String(stamp.getMinutes()).padStart(2, '0') + String(stamp.getSeconds()).padStart(2, '0');
    try {
      const res = await fetch('/api/v1/logs/export?kind=' + encodeURIComponent(kind) + '&_=' + Date.now(), { headers, cache: 'no-store' });
      if (!res.ok) throw new Error('http');
      const blob = await res.blob();
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = 'wangzai-' + kind + '-' + date + '-' + time + (kind === 'runtime' || kind === 'fault' ? '.csv' : '.txt');
      document.body.appendChild(a); a.click(); a.remove();
      /* 延迟释放 Blob URL，避免用户取消保存后第二次点击失效。 */
      setTimeout(() => URL.revokeObjectURL(url), 60000);
      W.toast('日志已导出');
    } catch (e) { W.toast('日志导出失败'); }
  }

  async function loadFaults() {
    const box = $('#faultList');
    if (!box) return;
    const r = await W.api('/faults');
    if (!r.ok) {
      box.innerHTML = '<p class="muted">故障记录读取失败</p>';
      return;
    }
    faults = (r.data && r.data.items) || [];
    const count = $('#faultCount');
    if (count) count.textContent = faults.length ? faults.length + ' 条' : '暂无';
    if (!faults.length) {
      box.innerHTML = '<p class="muted">暂无故障记录</p>';
      return;
    }
    box.innerHTML = faults.map((f, i) => `
      <details class="fault-item">
        <summary class="fault-top">
          <div class="fault-title">
            <span class="history-num">${i + 1}</span>
            <strong>${esc(f.code)} ${esc(f.title)}</strong>
          </div>
          <span class="muted">${esc(f.time || '--')}</span>
        </summary>
        <p class="fault-detail">${esc(f.detail || '')}</p>
      </details>
    `).join('');
  }

  async function loadResets() {
    const box = $('#resetList');
    if (!box) return;
    const r = await W.api('/resets');
    if (!r.ok) {
      box.innerHTML = '<p class="muted">重启记录读取失败</p>';
      return;
    }
    resets = (r.data && r.data.items) || [];
    const count = $('#resetCount');
    if (count) count.textContent = resets.length ? resets.length + ' 条' : '暂无';
    if (!resets.length) {
      box.innerHTML = '<p class="muted">暂无异常重启记录</p>';
      return;
    }
    box.innerHTML = resets.map((e, i) => `
      <div class="fault-item">
        <div class="fault-top">
          <div class="fault-title">
            <span class="history-num">${i + 1}</span>
            <strong>${esc(e.name || '未知')}</strong>
          </div>
          <span class="muted">R${String(Number(e.code) || 0).padStart(2, '0').toUpperCase()}</span>
        </div>
      </div>
    `).join('');
  }

  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  /* 升级后固件会重启，页面自己盯着设备回来，回来就刷新，不用用户手动按 F5。 */
  async function waitReboot() {
    const bar = $('#otaProgress');
    const pct = $('#otaPercent');
    W.suspend = true;
    const started = Date.now();
    let sawDown = false;
    let dots = 0;
    while (Date.now() - started < 150000) {
      await sleep(1200);
      let online = false;
      try {
        const res = await fetch('/api/v1/status?probe=' + Date.now(), { cache: 'no-store' });
        if (res.ok) {
          const j = await res.json();
          online = !!(j && j.ok);
        }
      } catch (e) {
        online = false;
      }
      if (!online) sawDown = true;
      if (online && (sawDown || Date.now() - started > 12000)) {
        if (bar) bar.style.width = '100%';
        if (pct) pct.textContent = '设备已重启，正在刷新页面…';
        W.toast('设备已重启，正在刷新');
        await sleep(1000);
        location.reload();
        return;
      }
      dots = (dots + 1) % 4;
      if (pct) pct.textContent = '设备重启中' + '.'.repeat(dots) + ' 约 10–30 秒';
    }
    W.suspend = false;
    if (pct) pct.textContent = '设备没有回应，请手动刷新页面';
    W.toast('设备没有回应，请手动刷新');
  }

  function renderSimple() {
    W.view.innerHTML = '<section class="card adv-panel"><div class="section-title"><h2>简易模式须知</h2><span>启用前请阅读</span></div>' +
      '<div class="simple-risk-box"><p><strong>⚠ 开机就可能加热。</strong> 开机自启动会在冷启动且保护条件通过时，按目标温度尝试加热。误按电源键也可能触发。请勿在包内、被褥中或无人看管时使用。</p>' +
      '<p><strong>⚠ 短按会直接改变温度。</strong> 简易调温启用后，主界面短按 K1/K2 会立即降低或提高 1℃，误触可能导致烫伤。</p></div>' +
      '<p class="hint">开机动画期间按住 K2 可跳过本次自启动。长按 K1 进入设置，长按 K1 + K2 仍可启停加热。</p>' +
      '<div class="actions"><button class="btn" data-act="simple-back">返回设置</button><button class="btn primary" data-act="simple-agree">已阅读并同意</button></div></section>';
  }

  W.page('simple', {
    render: renderSimple,
    actions: {
      'simple-back'() { location.hash = '#/settings'; },
      async 'simple-agree'(button) {
        button.disabled = true;
        const r = await W.api('/config');
        button.disabled = false;
        if (!r.ok) return W.toast('读取设置失败，请重试');
        W.C = r.data;
        const toggle = (id, title, checked) => '<div class="row"><label class="label" for="' + id + '">' + title + '</label><label class="switch"><input type="checkbox" id="' + id + '" ' + (checked ? 'checked' : '') + '><span class="switch-track"><span class="switch-thumb"></span></span></label></div>';
        W.view.innerHTML = '<div class="section-title"><h2>简易模式</h2><span>默认关闭</span></div>' +
          '<section class="card adv-panel simple-risk-card">' + toggle('autoHeat', '开机自启动', W.C.auto_heat) + '<p class="simple-warning">⚠ <strong>高风险：打开后设备可能在开机后立即加热。</strong> 低电、传感器异常、保护触发、调试模式、升级重启或按住 K2 时会跳过。</p></section>' +
          '<section class="card adv-panel simple-risk-card">' + toggle('simpleTemp', '简易调温', W.C.simple_temp) + '<p class="simple-warning">⚠ <strong>短按 K1/K2 会直接降低或提高 1℃。</strong> 误触可能导致烫伤。关闭后恢复翻页，长按设置和长按组合启停不变。</p></section>' +
          '<div class="actions"><button class="btn" data-act="simple-back">返回设置</button><button class="btn primary" data-act="simple-save">保存简易模式</button></div>';
      },
      async 'simple-save'(button) {
        button.disabled = true;
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify({ auto_heat: $('#autoHeat').checked, simple_temp: $('#simpleTemp').checked, simple_ack: true }) });
        button.disabled = false;
        if (!r.ok) return W.toast(r.error || '简易模式保存失败');
        W.toast('简易模式已保存');
        location.hash = '#/settings';
      },
    },
  });

  W.page('settings', {
    render: renderSettings,
    onLive,
    tick() { if (W.route === 'settings' && $('#logBox')) loadLogs(); },
    actions: {
      async 'save-device'() {
        const body = {
          device_name: $('#devName').value.trim(),
          screen_title: $('#screenTitle').value.trim(),
          boot_line1: $('#bootLine1').value.trim(),
          boot_line2: $('#bootLine2').value.trim(),
          screen_off: Number($('#screenOff').value),
          rotate: $('#rotate').value === '1',
          pin_enabled: $('#pinEnabled').value === '1',
        };
        if (!$('#devName').value.trim()) return W.toast('请输入设备名称');
        for (const [id, label, max] of [['devName', '设备名称', 32], ['screenTitle', '标题', 64], ['bootLine1', '第一句', 64], ['bootLine2', '第二句', 64]]) {
          if (new Blob([$('#' + id).value]).size > max) return W.toast(label + '过长，请缩短');
        }
        const pin = $('#pinValue').value.trim();
        if (pin) body.pin = pin;
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify(body) });
        if (r.ok) {
          W.toast('设备设置已保存');
          const c = await W.api('/config');
          if (c.ok) W.C = c.data;
        } else W.toast(r.error || '设备设置保存失败');
      },
      async 'save-advanced'() {
        const reportS = Math.max(5, Math.min(15, Number($('#reportS').value) || 5));
        const contrast = Math.max(0, Math.min(255, Number($('#contrast').value) || 128));
        const capacity = Math.max(1000, Math.min(20000, Number($('#moreCapacity').value) || 5200));
        const timerAction = Number($('#moreTimerAction').value) === 0 ? 0 : 1;
        const heaterSens = Math.max(1, Math.min(10, Number($('#moreHeaterSens').value) || 3));
        const r = await W.api('/config', {
          method: 'PATCH',
          body: JSON.stringify({
            report_s: reportS,
            contrast,
            batt_capacity_mah: capacity,
            timer_action: timerAction,
            heater_sens: heaterSens,
          }),
        });
        if (r.ok) {
          W.C.report_s = reportS;
          W.C.contrast = contrast;
          W.C.batt_capacity_mah = capacity;
          W.C.timer_action = timerAction;
          W.C.heater_sens = heaterSens;
          W.toast('更多设置已保存');
        }
      },
      async 'save-cal'() {
        let temp = Number($('#tempOffset') ? $('#tempOffset').value : 0);
        let volt = Number($('#voltOffset') ? $('#voltOffset').value : 0);
        let curr = Number($('#currOffset') ? $('#currOffset').value : 0);
        if (!Number.isFinite(temp)) temp = 0;
        if (!Number.isFinite(volt)) volt = 0;
        if (!Number.isFinite(curr)) curr = 0;
        temp = Math.max(-10, Math.min(10, Math.round(temp * 10) / 10));
        volt = Math.max(-1000, Math.min(1000, Math.round(volt / 10) * 10));
        curr = Math.max(-2000, Math.min(2000, Math.round(curr / 10) * 10));
        const r = await W.api('/config', {
          method: 'PATCH',
          body: JSON.stringify({ temp_offset: temp, voltage_offset: volt, current_offset_ma: curr }),
        });
        if (r.ok) {
          if (W.C) { W.C.temp_offset = temp; W.C.voltage_offset = volt; W.C.current_offset_ma = curr; }
          W.toast('补偿已保存');
        }
      },
      async 'reset-cal'() {
        const r = await W.api('/config', {
          method: 'PATCH',
          body: JSON.stringify({ temp_offset: 0, voltage_offset: 0, current_offset_ma: 0 }),
        });
        if (r.ok) {
          if (W.C) { W.C.temp_offset = 0; W.C.voltage_offset = 0; W.C.current_offset_ma = 0; }
          W.toast('已恢复默认补偿');
          W.render();
        }
      },
      async 'flash-toggle'() {
        const S = W.S;
        if (!S || !S.flash) return;
        const bright = Number($('#flashBright') ? $('#flashBright').value : S.flash.brightness);
        await W.api('/flashlight', {
          method: 'POST',
          body: JSON.stringify({ on: !S.flash.on, brightness: bright, sos: S.flash.sos }),
        });
        W.toast(S.flash.on ? '手电筒已关闭' : '手电筒已开启');
        W.refresh();
      },
      async 'flash-sos'() {
        const S = W.S;
        if (!S || !S.flash) return;
        const bright = Number($('#flashBright') ? $('#flashBright').value : S.flash.brightness);
        await W.api('/flashlight', {
          method: 'POST',
          body: JSON.stringify({ on: true, brightness: bright, sos: !S.flash.sos }),
        });
        W.toast(S.flash.sos ? 'SOS 已关闭' : 'SOS 已开启');
        W.refresh();
      },
      async 'reboot'() {
        if (!confirm('重启设备？')) return;
        await W.api('/system/reboot', { method: 'POST', body: '{}' });
        W.toast('正在重启');
      },
      async 'poweroff'() {
        if (!confirm('关闭设备总电源？')) return;
        if (!confirm('再次确认：关机后需要手动按 POWER 重新开机。')) return;
        await W.api('/system/poweroff', { method: 'POST', body: '{}' });
        W.toast('正在关机');
      },
      async 'factory'() {
        if (!confirm('恢复出厂设置？将清除云凭证、故障和重启记录，保留已保存的 WiFi 列表，电流采样恢复正向。')) return;
        if (!confirm('再次确认：此操作不可撤销，设备会重启。')) return;
        await W.api('/system/factory-reset', { method: 'POST', body: '{}' });
        W.toast('正在恢复出厂');
      },
      'ota-pick'() {
        const input = $('#otaFile');
        if (input) input.click();
      },
      'ota-upload'() {
        const file = $('#otaFile') && $('#otaFile').files[0];
        if (!file) { W.toast('先选一个固件'); return; }
        if (!confirm('开始升级 ' + file.name + '？')) return;
        const bar = $('#otaProgress');
        const pct = $('#otaPercent');
        const upBtn = $('[data-act="ota-upload"]');
        if (upBtn) { upBtn.disabled = true; upBtn.textContent = '正在升级…'; }
        if (bar) bar.style.width = '0%';
        if (pct) pct.textContent = '上传中 0%';
        const started = Date.now();
        const xhr = new XMLHttpRequest();
        xhr.open('POST', '/api/v1/ota');
        const pin = localStorage.getItem('pin');
        if (pin) xhr.setRequestHeader('X-Device-PIN', pin);
        xhr.upload.onprogress = (ev) => {
          if (!ev.lengthComputable) return;
          const p = Math.round(ev.loaded / ev.total * 100);
          const secs = Math.max(0.05, (Date.now() - started) / 1000);
          const kbps = ev.loaded / 1024 / secs;
          const speed = kbps >= 1024 ? (kbps / 1024).toFixed(1) + ' MB/s' : Math.round(kbps) + ' KB/s';
          if (bar) bar.style.width = p + '%';
          if (pct) pct.textContent = p < 100 ? '上传中 ' + p + '% · ' + speed : '写入并校验中…';
        };
        xhr.onload = () => {
          if (xhr.status === 200) {
            if (bar) bar.style.width = '100%';
            if (pct) pct.textContent = '固件已写入，设备正在重启…';
            W.toast('升级完成，等待设备重启');
            waitReboot();
          } else {
            if (upBtn) { upBtn.disabled = false; upBtn.textContent = '开始升级'; }
            let msg = '升级失败';
            try {
              const j = JSON.parse(xhr.responseText || '{}');
              if (j.error) msg = j.error;
            } catch (e) {}
            if (pct) pct.textContent = msg;
            W.toast(msg);
          }
        };
        xhr.onerror = () => {
          if (upBtn) { upBtn.disabled = false; upBtn.textContent = '开始升级'; }
          if (pct) pct.textContent = '升级中断，请重试';
          W.toast('升级中断');
        };
        xhr.send(file);
      },
      'log-refresh'() { return loadLogs(); },
      'log-export'(el) { return exportLog(el.dataset.kind); },
      'fault-refresh'() { return loadFaults(); },
      'reset-refresh'() { return loadResets(); },
      async 'fault-clear'() {
        if (!confirm('清除全部历史故障记录？')) return;
        const r = await W.api('/faults/clear', { method: 'POST', body: '{}' });
        if (r.ok) {
          W.toast('已清除历史故障');
          loadFaults();
        }
      },
      async 'reset-clear'() {
        if (!confirm('清空全部异常重启记录？')) return;
        const r = await W.api('/resets/clear', { method: 'POST', body: '{}' });
        if (r.ok) {
          W.toast('已清空重启记录');
          loadResets();
        }
      },
      'simple-page'() { location.hash = '#/simple'; },
      'advanced-page'() {
        W.advUnlocked = false;
        location.hash = '#/advanced';
      },
    },
  });
})();
