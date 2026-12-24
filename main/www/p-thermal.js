/* 温控子页面：目标温度、控温模式、回差、功率限制、定时、预约 */
(function () {
  const W = window.WZ;
  const $ = W.$;

  function renderThermal() {
    const S = W.S;
    const C = W.C;
    const min = C ? C.min_temp : 0;
    const max = C ? C.max_temp : 45;
    const step = 1;
    const powerLimit = Number(C?.power_limit_w ?? 18);
    const target = S ? S.setpoint : (C ? C.setpoint : 40);
    const mode = S ? S.mode : (C ? C.mode : 1);

    W.view.innerHTML = `
      <section class="card">
        <div class="row">
          <span class="muted">目标温度</span>
          <span class="muted" id="tTopCur">当前 ${S && S.temp_ok ? Number(S.temp).toFixed(1) : 'NC'}°C</span>
        </div>
        <div class="big-target"><span id="targetVal">${Number(target).toFixed(0)}</span><small>°C</small></div>
        <input type="range" id="targetRange" min="${min}" max="${max}" step="${step}" value="${Math.round(target)}">
        <div class="scale"><span>${min}°C</span><span>${max}°C</span></div>
      </section>

      <section class="card">
        <div class="label" style="margin-bottom:10px">控温模式</div>
        <div class="seg" id="modeSeg">
          <button data-mode="0" class="${mode === 0 ? 'active' : ''}">实时</button>
          <button data-mode="1" class="${mode === 1 ? 'active' : ''}">回差</button>
          <button data-mode="2" class="${mode === 2 ? 'active' : ''}">智控</button>
        </div>
        <p class="hint" id="modeHint">${mode === 0 ? '到温即停，低于目标立即加热，温度最紧，开关最频繁。'
          : mode === 2 ? '智控 连续调功，接近目标自动降功率，温度回落再补功率，更稳。'
          : '超过目标 0.5°C 停，低于目标 1°C 恢复，默认方案。'}</p>
      </section>

      <section class="card" id="hystCard" ${mode === 1 ? '' : 'hidden'}>
        <div class="row">
          <span class="label">回差范围</span>
          <strong><span id="hystVal">${Number((C && C.hysteresis) || 0.5).toFixed(1)}</span>°C</strong>
        </div>
        <input type="range" id="hystRange" min="0.1" max="3" step="0.1" value="${Number((C && C.hysteresis) || 0.5)}">
        <div class="scale"><span>0.1°C</span><span>3.0°C</span></div>
        <div class="actions"><button class="btn primary block" data-act="save-hysteresis">保存回差</button></div>
      </section>

      <section class="card">
        <div class="row"><span class="label">当前</span><strong><span id="tCur">--.-</span> °C</strong></div>
        <div class="row" style="margin-top:8px"><span class="label">输出功率</span><strong id="tDuty">--</strong></div>
        <div class="row" style="margin-top:8px"><span class="label">定时</span><strong id="tTimer">--</strong></div>
      </section>

      <section class="card">
        <div class="row">
          <span class="label">限制输出功率</span>
          <strong id="powerLimitVal">${powerLimit === 0 ? 'OFF' : powerLimit + ' W'}</strong>
        </div>
        <input type="range" id="powerLimitRange" min="0" max="30" step="1" value="${powerLimit}">
        <div class="scale"><span>OFF</span><span>30W</span></div>
        <div class="actions"><button class="btn primary block" data-act="save-power-limit">保存功率限制</button></div>
        <p class="hint">默认 18 W。按实测放电总功率调节，充电功率不计入。拖到最左侧可关闭限功率。</p>
      </section>

      <section class="card">
        <div class="label" style="margin-bottom:8px">定时关机</div>
        <div class="row timer-input-row">
          <input class="input" id="timerInput" type="number" min="0" max="600" step="10" value="${C ? C.timer_min : 120}" style="max-width:140px" oninput="document.getElementById('timerFmt').textContent=timerFmt(this.value)">
          <span class="hint" id="timerFmt">${timerFmt(C ? C.timer_min : 120)}</span>
        </div>
        <div class="actions timer-actions">
          <button class="btn primary" data-act="start-timer">启动定时</button>
          <button class="btn" data-act="cancel-timer">取消定时</button>
        </div>
        <p class="hint">0 表示不自动关机；启动后按设定分钟数倒计时，到点停加热并断电，最长 10 小时。</p>
      </section>

      <section class="card">
        <div class="label" style="margin-bottom:8px">预约加热</div>
        <div class="row timer-input-row">
          <input class="input" id="reserveInput" type="number" min="1" max="600" step="1" value="${Number((C && C.reserve_min) || 30)}" style="max-width:140px">
          <span class="hint">分钟后开始</span>
        </div>
        <div class="actions timer-actions">
          <button class="btn primary" data-act="start-reserve">启动预约</button>
          <button class="btn" data-act="cancel-reserve">取消预约</button>
        </div>
        <p class="hint">仅在未加热时生效；到点会重新检查电池、温度、充电和故障条件。</p>
      </section>

      <section class="card">
        <div class="label" style="margin-bottom:8px">安全</div>
        <div class="list" style="padding:0">
          <div class="list-row"><span class="k">目标温度上限</span><span class="v">${Number(max).toFixed(0)}°C</span></div><div class="list-row"><span class="k">硬保护断电</span><span class="v">53°C</span></div>
          <div class="list-row"><span class="k">低压停热</span><span class="v">${((Number(C && C.low_stop_mv) || 6300) / 1000).toFixed(2)}V</span></div>
        </div>
      </section>

      <section class="card chart-card">
        <header>
          <span>温度 / 功率曲线</span>
          <div class="chart-seg" id="chartSeg">
            <button data-act="chart-win" data-win="600" class="${W.chartWindow === 600 ? 'active' : ''}">10 分钟</button>
            <button data-act="chart-win" data-win="1800" class="${W.chartWindow === 1800 ? 'active' : ''}">30 分钟</button>
          </div>
        </header>
        <canvas id="chart"></canvas>
      </section>
    `;

    if ($('#hystRange')) {
      $('#hystRange').addEventListener('input', () => {
        $('#hystVal').textContent = Number($('#hystRange').value).toFixed(1);
      });
    }
    if ($('#powerLimitRange')) {
      $('#powerLimitRange').addEventListener('input', () => {
        const v = Number($('#powerLimitRange').value);
        $('#powerLimitVal').textContent = v === 0 ? 'OFF' : v + ' W';
      });
    }

    const range = $('#targetRange');
    range.addEventListener('input', () => {
      $('#targetVal').textContent = range.value;
    });
    range.addEventListener('change', async () => {
      const v = Number(range.value);
      const r = await W.api('/thermal/target', { method: 'POST', body: JSON.stringify({ celsius: v }) });
      if (r.ok) W.toast('目标温度已更新');
    });

    $('#modeSeg').addEventListener('click', async (e) => {
      const btn = e.target.closest('button[data-mode]');
      if (!btn) return;
      const m = Number(btn.dataset.mode);
      const names = { 0: 'realtime', 1: 'hysteresis', 2: 'pid' };
      const r = await W.api('/thermal/mode', { method: 'POST', body: JSON.stringify({ mode: names[m] }) });
      if (r.ok) {
        W.S.mode = m;
        renderThermal();
        W.toast('模式已切换');
      }
    });

    onLive();
    W.loadHistory();
  }

  function onLive() {
    const S = W.S;
    if (!S || !$('#tCur')) return;
    const set = (id, v) => { const el = $('#' + id); if (el) el.textContent = v; };
    set('tCur', S.temp_ok ? Number(S.temp).toFixed(1) : 'NC');
    set('tTopCur', '当前 ' + (S.temp_ok ? Number(S.temp).toFixed(1) : 'NC') + '°C');
    set('tDuty', S.ina_ok === false ? '--' : Number(S.power || 0).toFixed(1) + ' W');
    set('tTimer', S.timer_active ? W.formatCountdown(S.timer_left_s) : '未开启');
  }

  W.page('thermal', {
    render: renderThermal,
    onLive,
    actions: {
      async 'save-power-limit'() {
        const v = Math.max(0, Math.min(30, Number($('#powerLimitRange') ? $('#powerLimitRange').value : 0)));
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify({ power_limit_w: v }) });
        if (r.ok) {
          if (W.C) W.C.power_limit_w = v;
          W.toast(v === 0 ? '输出功率限制已关闭' : '输出功率限制已保存');
        }
      },
      async 'save-hysteresis'() {
        const v = Math.max(0.1, Math.min(3, Number($('#hystRange') ? $('#hystRange').value : 0.5)));
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify({ hysteresis: v }) });
        if (r.ok) {
          if (W.C) W.C.hysteresis = v;
          W.toast('回差已保存');
        }
      },
      async 'start-timer'() {
        const v = Number($('#timerInput').value);
        const r = await W.api('/thermal/timer', { method: 'POST', body: JSON.stringify({ minutes: v }) });
        if (r.ok) {
          W.C.timer_min = v;
          W.toast(v > 0 ? '定时已启动' : '定时已关闭');
          W.refresh();
        }
      },
      async 'cancel-timer'() {
        const r = await W.api('/thermal/timer', { method: 'POST', body: JSON.stringify({ cancel: true }) });
        if (r.ok) {
          W.toast('定时已取消');
          W.refresh();
        }
      },
      async 'start-reserve'() {
        const v = Math.max(1, Math.min(600, Number($('#reserveInput').value) || 30));
        const r = await W.api('/thermal/reserve', { method: 'POST', body: JSON.stringify({ minutes: v }) });
        if (r.ok) {
          W.toast(v + ' 分钟后预约加热');
          W.refresh();
        } else {
          W.toast(r.error || '当前状态无法预约');
        }
      },
      async 'cancel-reserve'() {
        const r = await W.api('/thermal/reserve', { method: 'POST', body: JSON.stringify({ cancel: true }) });
        if (r.ok) {
          W.toast('预约已取消');
          W.refresh();
        }
      },
    },
  });
})();
