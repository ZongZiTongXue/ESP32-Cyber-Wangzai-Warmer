/* 高级设置子页面：高风险参数，需要先同意风险提示 */
(function () {
  const W = window.WZ;
  const $ = W.$;

  function renderAdvanced() {
    const S = W.S;
    const c = W.C || {};
    if (!W.advUnlocked) {
      W.view.innerHTML = `
        <section class="card danger-card" id="advRiskGate">
          <div class="section-title" style="margin-top:0"><h2>高风险操作</h2><span>请先阅读并同意</span></div>
          <p class="hint" style="color:var(--danger);line-height:1.75">
            <strong>高级参数不是普通用户功能。</strong><br><br>
            修改温度上限、允许充电时加热、改变低压保护阈值或结束策略、调整采样精度，可能导致电池过热、热失控、器件损坏、保护逻辑失效，甚至引发烫伤、火灾或其他安全风险。<br><br>
            未完成热测试、电气测试、电池测试和保护验证前，不要让设备无人看管运行。不要长期使用 55℃ 上限，也不要在未验证的情况下边充边放。<br><br>
            因修改高级参数造成的设备损坏、电池损坏、人身伤害或财产损失，由使用者自行承担。普通用户请保持默认设置并退出。
          </p>
          <div class="actions">
            <button class="btn danger block" data-act="adv-agree">我已阅读并同意，进入高级设置</button>
            <button class="btn block" data-act="advanced-back">不同意，返回设置</button>
          </div>
        </section>
      `;
      return;
    }
    W.view.innerHTML = `
      <section class="card">
        <div class="section-title" style="margin-top:0"><h2>高级设置</h2><span>高风险</span></div>
        <p class="hint" style="color:var(--danger)">仅限调试和扩展。修改前请确认设备有人看管，并已完成热测试和电气测试。</p>
        <div class="field" style="margin-top:12px">
          <label>温度上限（30–55℃，普通默认 46℃）</label>
          <input class="input" id="advMaxTemp" type="number" min="30" max="55" step="1" value="${Number(c.max_temp || 46)}">
        </div>
        <div class="field">
          <label>电池加热温度上限（-15–50℃，默认 45℃）</label>
          <input class="input" id="advBattMax" type="number" min="-15" max="50" step="1" value="${Number(c.batt_max_c ?? 45)}">
          <p class="hint">电池温度超过该值立即停止加热并记 E11，降到“上限 −3℃”以下才解除。最高可设 50℃；无论怎么设，主温度或电池温度 &gt;53℃ 持续 3 秒都会直接断电。</p>
        </div>
        <div class="field">
          <label>主控温度上限（40–100℃，默认 65℃）</label>
          <input class="input" id="advChipMax" type="number" min="40" max="100" step="1" value="${Number(c.chip_max_c ?? 65)}">
          <p class="hint">芯片温度超过该值报 E12 并停止加热；持续 15 秒直接断电，降到“上限 −5℃”以下才解除。</p>
        </div>
        <div class="row" style="margin-top:14px">
          <span class="label">充电时禁止加热</span>
          <label class="switch">
            <input type="checkbox" id="advChargeDisable" ${c.allow_charge_heat ? '' : 'checked'}>
            <span class="switch-track"><span class="switch-thumb"></span></span>
          </label>
        </div>
        <p class="hint">默认开启。开启时充电中立即禁止加热；关闭后才允许充电时输出和设置直驱供电。</p>

        <div id="advDirectWrap" ${c.allow_charge_heat ? '' : 'hidden'}>
          <div class="field">
            <label>直驱供电模式</label>
            <select class="input" id="advDirectMode">
              <option value="0" ${Number(c.direct_mode || 0) === 0 ? 'selected' : ''}>关闭</option>
              <option value="1" ${Number(c.direct_mode || 0) === 1 ? 'selected' : ''}>轻耗电直驱（目标 0W，±0.5W，最高 1W）</option>
              <option value="2" ${Number(c.direct_mode || 0) === 2 ? 'selected' : ''}>慢充直驱（电池缓慢充电）</option>
            </select>
          </div>
          <div class="field" id="advDirectWField">
            <label>慢充直驱目标充电功率（1–15W，默认 5W）</label>
            <input class="input" id="advDirectW" type="number" min="1" max="15" step="1" value="${Number(c.direct_charge_w || 5)}">
          </div>
          <p class="hint">直驱只在已开启加热、温度未达到目标、正在充电时生效；温度达到目标后停止直驱，恢复普通充电。不是硬件旁路。</p>
        </div>

        <div class="field">
          <label>低压停止加热（mV）</label>
          <input class="input" id="advLowStop" type="number" min="4500" max="7500" step="50" value="${Number(c.low_stop_mv || 6300)}">
        </div>
        <div class="field">
          <label>低压禁止加热（mV）</label>
          <input class="input" id="advLowLock" type="number" min="4500" max="7500" step="50" value="${Number(c.low_lock_mv || 6100)}">
        </div>
        <div class="field">
          <label>低压关闭系统（mV）</label>
          <input class="input" id="advShutdown" type="number" min="4000" max="7000" step="50" value="${Number(c.shutdown_mv || 5800)}">
        </div>
        <p class="hint">必须满足：停止 ≥ 禁止 ≥ 关闭系统。设置过低可能损伤电池，设置过高会提前断电。</p>

        <div class="field">
          <label>DS18B20 采样精度/时间（1–10，默认 6）</label>
          <input class="input" id="advDsLevel" type="number" min="1" max="10" step="1" value="${Number(c.ds18b20_level || 6)}">
          <p class="hint">数值越高分辨率越高、采样越慢；异步采样，不影响主循环。</p>
        </div>
        <div class="row" style="margin-top:14px">
          <span class="label">调试模式</span>
          <label class="switch">
            <input type="checkbox" id="advDebug" ${(S && S.debug_mode) ? 'checked' : ''}>
            <span class="switch-track"><span class="switch-thumb"></span></span>
          </label>
        </div>
        <p class="hint">开启后故障只记录不锁定，仅用于调试。正式使用必须关闭。</p>

        <div class="actions">
          <button class="btn primary block" data-act="save-risk-settings">保存高级设置</button>
          <button class="btn block" data-act="reset-risk-settings">恢复高级默认</button>
          <button class="btn block" data-act="advanced-back">返回设置</button>
        </div>
      </section>
    `;
    const disable = $('#advChargeDisable');
    const directWrap = $('#advDirectWrap');
    const directMode = $('#advDirectMode');
    const directWField = $('#advDirectWField');
    const syncDirect = () => {
      if (!disable || !directWrap) return;
      directWrap.hidden = disable.checked;
      if (directWField && directMode) directWField.hidden = Number(directMode.value) !== 2;
    };
    if (disable) disable.addEventListener('change', syncDirect);
    if (directMode) directMode.addEventListener('change', syncDirect);
    syncDirect();
  }

  W.page('advanced', {
    render: renderAdvanced,
    actions: {
      'adv-agree'() {
        W.advUnlocked = true;
        W.render();
      },
      'advanced-back'() {
        W.advUnlocked = false;
        location.hash = '#/settings';
      },
      async 'reset-risk-settings'() {
        if (!W.advUnlocked) return;
        if (!confirm('恢复高级设置默认值？温度上限、电池加热上限、主控温度上限、边充边用、低压阈值、采样等级和调试模式都会恢复默认。')) return;
        const payload = {
          max_temp: 46,
          batt_max_c: 45,
          chip_max_c: 65,
          allow_charge_heat: false,
          direct_mode: 0,
          direct_charge_w: 5,
          low_stop_mv: 6300,
          low_lock_mv: 6100,
          shutdown_mv: 5800,
          ds18b20_level: 6,
          debug_mode: false,
        };
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify(payload) });
        if (r.ok) {
          Object.assign(W.C, payload);
          if (W.S) W.S.debug_mode = false;
          W.toast('高级设置已恢复默认');
          W.render();
        } else {
          W.toast('恢复失败');
        }
      },
      async 'save-risk-settings'() {
        if (!W.advUnlocked) {
          W.toast('请先阅读并同意风险提示');
          return;
        }
        const maxTemp = Math.max(30, Math.min(55, Number($('#advMaxTemp').value) || 46));
        const rawBattMax = $('#advBattMax').value;
        let battMax = rawBattMax === '' ? 45 : Number(rawBattMax);
        if (!Number.isFinite(battMax)) battMax = 45;
        battMax = Math.max(-15, Math.min(50, battMax));
        const rawChipMax = $('#advChipMax').value;
        let chipMax = rawChipMax === '' ? 65 : Number(rawChipMax);
        if (!Number.isFinite(chipMax)) chipMax = 65;
        chipMax = Math.max(40, Math.min(100, chipMax));
        let lowStop = Math.max(4500, Math.min(7500, Number($('#advLowStop').value) || 6300));
        let lowLock = Math.max(4500, Math.min(7500, Number($('#advLowLock').value) || 6100));
        let shutdown = Math.max(4000, Math.min(7000, Number($('#advShutdown').value) || 5800));
        if (lowLock > lowStop) lowLock = lowStop;
        if (shutdown > lowLock) shutdown = lowLock;
        const chargeDisabled = !!($('#advChargeDisable') && $('#advChargeDisable').checked);
        const payload = {
          max_temp: maxTemp,
          batt_max_c: battMax,
          chip_max_c: chipMax,
          allow_charge_heat: !chargeDisabled,
          direct_mode: chargeDisabled ? 0 : Math.max(0, Math.min(2, Number($('#advDirectMode').value) || 0)),
          direct_charge_w: Math.max(1, Math.min(15, Number($('#advDirectW').value) || 5)),
          ds18b20_level: Math.max(1, Math.min(10, Number($('#advDsLevel').value) || 6)),
          low_stop_mv: lowStop,
          low_lock_mv: lowLock,
          shutdown_mv: shutdown,
          debug_mode: !!($('#advDebug') && $('#advDebug').checked),
        };
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify(payload) });
        if (r.ok) {
          Object.assign(W.C, payload);
          if (W.S) W.S.debug_mode = payload.debug_mode;
          W.toast('高级设置已保存');
          W.render();
        } else {
          W.toast('保存失败');
        }
      },
    },
  });
})();
