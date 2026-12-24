/* 高级设置子页面：高风险参数，需要先同意风险提示 */
(function () {
  const W = window.WZ;
  const $ = W.$;

  const escHtml = (value) => String(value ?? '').replace(/[&<>"']/g, ch => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[ch]));
  const escAttr = escHtml;

  function customSelect(id, title, options, value) {
    const current = String(value ?? options[0]?.value ?? '');
    const selected = options.find(o => String(o.value) === current) || options[0];
    const menuId = id + 'Menu';
    return `<div class="field custom-select" data-custom-select="${id}">
      <label id="${id}Label">${title}</label>
      <input type="hidden" id="${id}" value="${escAttr(current)}">
      <button type="button" class="input custom-select-trigger" data-custom-select-trigger="${id}" aria-haspopup="listbox" aria-expanded="false" aria-labelledby="${id}Label ${id}Value">
        <span id="${id}Value">${escHtml(selected?.label ?? current)}</span><span class="custom-select-chevron" aria-hidden="true">⌄</span>
      </button>
      <div class="custom-select-menu" id="${menuId}" role="listbox" aria-labelledby="${id}Label" hidden>
        ${options.map(o => `<button type="button" class="custom-select-option${String(o.value) === current ? ' selected' : ''}" role="option" aria-selected="${String(o.value) === current}" data-custom-select-option="${id}" data-value="${escAttr(o.value)}">${escHtml(o.label)}</button>`).join('')}
      </div>
    </div>`;
  }

  function numberField(id, title, value, min, max, unit, step = 1) {
    return `<div class="adv-field">
      <label for="${id}">${title}<small>${min} – ${max} ${unit}</small></label>
      <div class="adv-number"><input id="${id}" class="input" type="number" required
        min="${min}" max="${max}" step="${step}" value="${Number(value)}"><span>${unit}</span></div>
    </div>`;
  }

  async function saveAdvanced(payload, reset = false) {
    const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify(payload) });
    if (!r.ok) return W.toast(r.error || (reset ? '恢复失败' : '保存失败'));
    W.C = { ...W.C, ...payload };
    if (W.C.setpoint > payload.max_temp) W.C.setpoint = payload.max_temp;
    if (W.S) W.S.debug_mode = payload.debug_mode;
    W.toast(reset ? '高级设置已恢复默认' : '高级设置已保存');
    if (W.route === 'advanced') W.render();
  }

  function renderAdvanced() {
    const S = W.S;
    const c = W.C || {};
    if (!W.advUnlocked) {
      W.view.innerHTML = `
        <section class="card danger-card" id="advRiskGate">
          <div class="section-title" style="margin-top:0"><h2>高风险操作</h2><span>请先阅读并同意</span></div>
          <p class="hint" style="color:var(--danger);line-height:1.75">
            <strong>高级参数不是普通用户功能。</strong><br><br>
            修改温度上限、反转采样方向、异常灯光提示、允许充电时加热、改变电压保护阈值、调整采样精度，可能导致电池过热、热失控、器件损坏、保护逻辑失效，甚至引发烫伤、火灾或其他安全风险。<br><br>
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
      <section class="card adv-panel">
        <div class="section-title"><h2>温度保护</h2><span>高级设置</span></div>
        <div class="adv-fields">
          ${numberField('advMaxTemp', '目标温度上限', c.max_temp ?? 45, 30, 55, '℃')}
          ${numberField('advBattMax', '电池温度上限', c.batt_max_c ?? 45, -15, 50, '℃')}
          ${numberField('advChipMax', '主控温度上限', c.chip_max_c ?? 65, 40, 100, '℃')}
        </div>
        <p class="hint">电池超温立即停热（E11），低于上限 − 3℃ 才解除。主控超温持续 1 秒停热（E12），低于上限 − 5℃ 才解除。严重故障持续 15 秒会断电。</p>
        <p class="adv-note">主温度或电池温度超过 53℃ 持续 3 秒会断电，调高目标上限也会触发。</p>
      </section>
      <section class="card adv-panel">
        <div class="section-title"><h2>电压保护</h2><span>2S · 满电 8.40 V</span></div>
        <div class="adv-fields adv-voltage">
          ${numberField('advOvervoltage', '过压停热', c.overvoltage_mv ?? 8500, 8400, 8500, 'mV')}
          ${numberField('advLowStop', '低压停热', c.low_stop_mv ?? 6300, 6000, 7500, 'mV')}
          ${numberField('advLowLock', '禁止加热', c.low_lock_mv ?? 6100, 6000, 7500, 'mV')}
          ${numberField('advShutdown', '自动关机', c.shutdown_mv ?? 6000, 6000, 7000, 'mV')}
        </div>
        <p class="hint">超过过压线立即停热（E08），降到过压线以下 100 mV 时解除。低压停热线 ≥ 禁止线 ≥ 关机线。低于关机线时，开机也会断电。</p>
        <p class="adv-note" id="advVoltageHint"></p>
      </section>
      <section class="card adv-panel">
        <div class="section-title"><h2>Wi-Fi 发射功率</h2><span>热点与联网共用</span></div>
        ${customSelect('advWifiTx', 'Wi-Fi 发射功率', [20,18,15,11,5].map(dbm => ({value: dbm, label: dbm === 20 ? '100% · 20 dBm（默认）' : dbm + ' dBm'})), c.wifi_tx_dbm ?? 20)}
        <p class="hint">100% 对应最高发射档位。实际信号取决于距离、遮挡和天线。降档后连接距离可能缩短，低电时所有档位都暂停联网。</p>
      </section>
      <section class="card adv-panel">
        <div class="section-title"><h2>充电与供电</h2></div>
        <div class="row">
          <label class="label" for="advChargeDisable">充电时禁止加热</label>
          <label class="switch">
            <input type="checkbox" id="advChargeDisable" ${c.allow_charge_heat ? '' : 'checked'}>
            <span class="switch-track"><span class="switch-thumb"></span></span>
          </label>
        </div>
        <p class="hint">默认开启。关闭后可设置直驱供电，请先验证充电和温升表现。</p>
        <div id="advDirectWrap" ${c.allow_charge_heat ? '' : 'hidden'}>
          <div>
            ${customSelect('advDirectMode', '直驱供电模式', [{value: 0, label: '关闭'}, {value: 1, label: '轻耗电直驱（目标 0W，±0.5W，最高 1W）'}, {value: 2, label: '慢充直驱（电池缓慢充电）'}], c.direct_mode || 0)}
          </div>
          <div class="field" id="advDirectWField">
            <label>慢充直驱目标充电功率（1–15W，默认 5W）</label>
            <input class="input" id="advDirectW" type="number" min="1" max="15" step="1" value="${Number(c.direct_charge_w || 5)}">
          </div>
          <p class="hint">直驱只在已开启加热、温度未达到目标、正在充电时生效；温度达到目标后停止直驱，恢复普通充电。不是硬件旁路。</p>
        </div>

      </section>
      <section class="card adv-panel">
        <div class="section-title"><h2>异常灯光警示</h2><span>默认开启</span></div>
        <div class="row">
          <label class="label" for="advFaultFlash">异常时使用闪光灯</label>
          <label class="switch">
            <input type="checkbox" id="advFaultFlash" ${c.fault_flash_enabled === false ? '' : 'checked'}>
            <span class="switch-track"><span class="switch-thumb"></span></span>
          </label>
        </div>
        <div>
          ${customSelect('advFlashMode', '警示模式', [{value: 0, label: '交替闪烁（单灯按交替节奏）'}, {value: 1, label: '同步闪烁（亮 / 灭）'}, {value: 2, label: '呼吸闪烁（渐亮 / 渐暗）'}], c.flash_indicator_mode ?? 1)}
        </div>
        <p class="hint">故障持续约 300 ms、传感器警告持续约 3 秒后开始提示。低电压暂停期间不自动闪灯，手动照明仍可使用。当前硬件只有一个照明输出，交替模式表现为交替节奏。</p>
      </section>
      <section class="card adv-panel">
        <div class="section-title"><h2>采样与调试</h2></div>
        <div>
          ${customSelect('advCurrentReversed', '电流采样方向', [{value: 0, label: '正常（采样值不反向）'}, {value: 1, label: '反向（采样值取反）'}], c.current_reversed ? 1 : 0)}
          <p class="hint">请先停止加热。放电为正，充电为负。反向时先翻转电流，再加校准值。保存后请核对电压、电流和充电状态。</p>
        </div>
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
        <p class="hint">开启后会记录更完整的故障、各路电压、电流与电池相关日志，同时故障只记录不锁定，仅用于调试。正式使用必须关闭。</p>

      </section>
      <section class="card adv-panel">
        <div class="adv-buttons">
          <button class="btn primary block" data-act="save-risk-settings">保存高级设置</button>
          <button class="btn block" data-act="reset-risk-settings">恢复高级默认</button>
          <button class="btn block" data-act="advanced-back">返回设置</button>
        </div>
      </section>
    `;
    const formatVolts = mv => (mv / 1000).toFixed(3).replace(/0$/, '');
    const updateVoltageHint = () => {
      const limit = Math.max(6300, Number($('#advLowStop').value));
      $('#advVoltageHint').textContent = $('#advLowStop').checkValidity()
        ? `电压 ≤ ${formatVolts(limit)} V 暂停联网，回升至 ${formatVolts(limit + 100)} V 并保持 5 秒后恢复。`
        : '请填写有效的低压停热线。';
    };
    $('#advLowStop').addEventListener('input', updateVoltageHint);
    updateVoltageHint();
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
        if (!confirm('恢复高级设置默认值？温度上限、电池加热上限、主控温度上限、边充边用、电压阈值、Wi-Fi 发射功率、电流采样方向、采样等级和调试模式都会恢复默认。')) return;
        const payload = {
          current_reversed: false,
          fault_flash_enabled: true,
          flash_indicator_mode: 1,
          overvoltage_mv: 8500,
          wifi_tx_dbm: 20,
          max_temp: 45,
          batt_max_c: 45,
          chip_max_c: 65,
          allow_charge_heat: false,
          direct_mode: 0,
          direct_charge_w: 5,
          low_stop_mv: 6300,
          low_lock_mv: 6100,
          shutdown_mv: 6000,
          ds18b20_level: 6,
          debug_mode: false,
        };
        await saveAdvanced(payload, true);
      },
      async 'save-risk-settings'() {
        if (!W.advUnlocked) {
          W.toast('请先阅读并同意风险提示');
          return;
        }
        for (const field of W.view.querySelectorAll('input[type="number"]')) {
          if (!field.closest('[hidden]') && !field.reportValidity()) return;
        }
        const lowStop = Number($('#advLowStop').value);
        const lowLock = Number($('#advLowLock').value);
        const shutdown = Number($('#advShutdown').value);
        if (lowLock > lowStop || shutdown > lowLock) {
          W.toast('请保持停止线 ≥ 禁止线 ≥ 关机线');
          return;
        }
        const chargeDisabled = !!($('#advChargeDisable') && $('#advChargeDisable').checked);
        const payload = {
          current_reversed: $('#advCurrentReversed').value === '1',
          fault_flash_enabled: !!$('#advFaultFlash').checked,
          flash_indicator_mode: Number($('#advFlashMode').value),
          wifi_tx_dbm: Number($('#advWifiTx').value),
          overvoltage_mv: Number($('#advOvervoltage').value),
          max_temp: Number($('#advMaxTemp').value),
          batt_max_c: Number($('#advBattMax').value),
          chip_max_c: Number($('#advChipMax').value),
          allow_charge_heat: !chargeDisabled,
          direct_mode: chargeDisabled ? 0 : Math.max(0, Math.min(2, Number($('#advDirectMode').value) || 0)),
          direct_charge_w: Math.max(1, Math.min(15, Number($('#advDirectW').value) || 5)),
          ds18b20_level: Math.max(1, Math.min(10, Number($('#advDsLevel').value) || 6)),
          low_stop_mv: lowStop,
          low_lock_mv: lowLock,
          shutdown_mv: shutdown,
          debug_mode: !!($('#advDebug') && $('#advDebug').checked),
        };
        await saveAdvanced(payload);
      },
    },
  });
})();
