/* 网络子页面：WiFi、云平台、天气、配网热点 */
(function () {
  const W = window.WZ;
  const $ = W.$;
  const esc = W.esc;

  function renderNetwork() {
    const tabs = [['wifi', 'WiFi'], ['cloud', '云平台'], ['weather', '天气'], ['hotspot', '热点']];
    W.view.innerHTML = `
      <div class="subtabs">
        ${tabs.map(([k, label]) => `<button data-net="${k}" class="${W.netTab === k ? 'active' : ''}">${label}</button>`).join('')}
      </div>
      <div id="netPanel"></div>
    `;
    $('.subtabs').addEventListener('click', (e) => {
      const b = e.target.closest('button[data-net]');
      if (!b) return;
      W.netTab = b.dataset.net;
      history.replaceState(null, '', '#/network/' + W.netTab);
      renderNetwork();
    });
    if (W.netTab === 'wifi') renderWifi();
    else if (W.netTab === 'cloud') renderCloud();
    else if (W.netTab === 'weather') renderWeather();
    else renderHotspot();
  }

  function renderWifi() {
    const S = W.S;
    const connected = S && S.wifi;
    $('#netPanel').innerHTML = `
      <section class="card">
        <div class="label">当前网络</div>
        <div class="row" style="margin-top:8px">
          <strong>${connected ? esc(S.ssid) : '未连接'}</strong>
          <span class="muted">${connected ? esc(S.ip) : '--'}</span>
        </div>
        <div class="muted" style="font-size:12px;margin-top:6px">${connected ? '信号 ' + S.rssi + ' dBm' : '选一个网络连上吧'}</div>
        <div class="actions">
          <button class="btn" data-act="wifi-scan">扫描网络</button>
          <button class="btn ghost" data-act="wifi-forget" ${connected ? '' : 'disabled'}>忘记全部网络</button>
        </div>
      </section>
      <section class="card">
        <div class="label">已保存的网络</div>
        <div id="savedWifi"><p class="hint">加载中…</p></div>
        <p class="hint">开机时会扫描这些网络，自动连接信号最强的一个。</p>
      </section>
      <section class="card" id="wifiListCard">
        <div class="label">附近的网络</div>
        <div id="wifiList"><p class="hint">点“扫描网络”看看周围有什么。</p></div>
      </section>
    `;
    loadWifiProfiles();
  }

  async function loadWifiProfiles() {
    const box = $('#savedWifi');
    if (!box) return;
    const r = await W.api('/wifi/profiles');
    if (!r.ok) {
      box.innerHTML = '<p class="hint">已保存网络读取失败</p>';
      return;
    }
    const items = (r.data && r.data.items) || [];
    if (!items.length) {
      box.innerHTML = '<p class="hint">还没有保存的网络</p>';
      return;
    }
    box.innerHTML = items.map((it) => `
      <div class="list-row">
        <span class="k">${esc(it.ssid)}</span>
        <span class="v">${it.current ? '<span class="chip ok">当前</span>' : '<span class="muted">已保存</span>'}
          <button class="link-btn" data-del-ssid="${esc(it.ssid)}">删除</button>
        </span>
      </div>
    `).join('');
    box.querySelectorAll('[data-del-ssid]').forEach((btn) => {
      btn.addEventListener('click', async () => {
        const ssid = btn.dataset.delSsid;
        if (!confirm('删除已保存的 ' + ssid + '？')) return;
        const r2 = await W.api('/wifi/profile/delete', { method: 'POST', body: JSON.stringify({ ssid }) });
        if (r2.ok) {
          W.toast('已删除 ' + ssid);
          loadWifiProfiles();
          if (W.S && W.S.ssid === ssid) W.refresh();
        } else {
          W.toast('删除失败');
        }
      });
    });
  }

  async function scanWifi() {
    const box = $('#wifiList');
    const button = $('[data-act="wifi-scan"]');
    if (button) button.disabled = true;
    if (box) box.innerHTML = '<p class="hint">正在扫描…</p>';
    try {
      const r = await W.api('/wifi/scan');
      if (!r.ok) {
        if (box) box.innerHTML = '<p class="hint">' + esc(r.error || '扫描失败，请稍后再试。') + '</p>';
        return;
      }
      const list = (r.data || []).sort((a, b) => b.rssi - a.rssi);
      if (!list.length) {
        if (box) box.innerHTML = '<p class="hint">附近没有发现网络。</p>';
        return;
      }
      if (!box) return;
      box.innerHTML = list.map((n) => `
        <div class="wifi-item" data-ssid="${esc(n.ssid)}">
          <div>
            <div class="ssid">${esc(n.ssid) || '(隐藏网络)'}</div>
            <div class="meta">${n.rssi} dBm · ${n.auth === 0 ? '开放' : '加密'}</div>
          </div>
          <span class="muted">连接</span>
        </div>
      `).join('');
      box.querySelectorAll('.wifi-item').forEach((el) => {
        el.addEventListener('click', () => {
          W.openWifiModal(el.dataset.ssid);
        });
      });
    } finally {
      if (button) button.disabled = false;
    }
  }

  function renderCloud() {
    const cfg = W.C || {};
    const S = W.S;
    const protocol = cfg.cloud_protocol != null ? cfg.cloud_protocol : 1;
    const uuid = S && S.cloud ? S.cloud.uuid : 'NSG-';
    const status = S && S.cloud ? S.cloud.text : '未配置';
    const msg = S && S.cloud ? S.cloud.message : '';

    $('#netPanel').innerHTML = `
      <section class="card">
        <div class="label" style="margin-bottom:10px">接入方式</div>
        <div class="seg" id="protoSeg">
          <button data-proto="0" class="${protocol === 0 ? 'active' : ''}">关闭</button>
          <button data-proto="1" class="${protocol === 1 ? 'active' : ''}">开源协议</button>
          <button data-proto="2" class="${protocol === 2 ? 'active' : ''}">官方协议</button>
        </div>
        <p class="hint">开源协议填 API Key；官方协议用固件内置口令，后台签发后自动完成。</p>
      </section>

      <section class="card">
        <div class="label">设备 UUID</div>
        <div class="uuid">
          <code id="uuidText">${esc(uuid)}</code>
          <button class="btn ghost" data-act="copy-uuid">复制</button>
        </div>
        <div class="row">
          <a class="link-btn" id="bindLink" href="https://xiaozhimcp.top/bind/${esc(uuid)}" target="_blank" rel="noopener">去绑定</a>
          <span class="muted" style="font-size:12px">NSG- 开头，4 位后缀</span>
        </div>
      </section>

      <section class="card">
        <div class="row"><span class="label">状态</span><strong id="cloudStatusText">${esc(status)}</strong></div>
        <div class="muted" id="cloudStatusMsg" style="font-size:12px;margin-top:6px">${esc(msg)}</div>
      </section>

      <section class="card">
        <div class="field" id="apiKeyField" style="${protocol === 1 ? '' : 'display:none'}">
          <label>API Key</label>
          <input class="input" id="apiKey" type="password" placeholder="${cfg.has_api_key ? '已设置，留空保持不变' : '填入 sh- 开头的 Key'}">
        </div>
        <div class="field" id="tokenField" style="${protocol === 2 ? '' : 'display:none'}">
          <label>官方接入</label>
          <p class="hint" style="margin:0">${cfg.has_token ? '使用固件内置口令，后台签发后自动领取密钥。' : '固件没有内置 ENROLL_TOKEN，请先在后端配置或重新烧录。'}</p>
        </div>
        <div class="actions">
          <button class="btn primary" data-act="cloud-save">保存并连接</button>
          <button class="btn" data-act="cloud-connect">立即重连</button>
        </div>
        <div class="actions">
          <button class="btn ghost" data-act="cloud-disconnect">断开</button>
          <button class="btn danger" data-act="cloud-clear">清除凭证</button>
        </div>
      </section>
    `;

    const seg = $('#protoSeg');
    seg.addEventListener('click', async (e) => {
      const b = e.target.closest('button[data-proto]');
      if (!b) return;
      const p = Number(b.dataset.proto);
      const r = await W.api('/cloud/config', { method: 'POST', body: JSON.stringify({ protocol: p }) });
      if (r.ok) {
        W.C.cloud_protocol = p;
        renderCloud();
        W.toast(p === 0 ? '云服务已关闭' : '接入方式已更新');
      }
    });
  }

  function renderWeather() {
    const cfg = W.C || {};
    const S = W.S;
    const w = (S && S.weather) || {};
    const status = w.valid ? w.text :
      (!S || !S.wifi ? '未联网，显示未知' :
        (w.status && w.status !== 200 ? '请求失败：HTTP ' + w.status : '未知'));
    $('#netPanel').innerHTML = `
      <section class="card list">
        <div class="list-row"><span class="k">设备时间</span><span class="v">${esc((S && S.time_text) || '未同步')}</span></div>
        <div class="list-row"><span class="k">天气</span><span class="v">${esc((S && S.weather && S.weather.valid) ? S.weather.text : status)}</span></div>
      </section>
      <section class="card">
        <div class="label">天气状态</div>
        <div class="row" style="margin-top:8px">
          <strong>${esc(status)}</strong>
          <span class="chip ${w.valid ? 'ok' : 'idle'}">${w.valid ? '已同步' : '未同步'}</span>
        </div>
        <p class="hint">不填 Key 使用 UAPI 免费额度；填了才发送 Bearer。</p>
      </section>
      <section class="card">
        <div class="field" style="margin-top:0">
          <label>天气位置</label>
          <input class="input" id="weatherCity" value="${esc(cfg.weather_city || '')}" placeholder="留空自动 IP 定位，例如：合肥市瑶海区">
          <p class="hint" style="margin:6px 0 0">可填「合肥」「合肥市」「安徽省合肥市」或「合肥市瑶海区」；留空按公网 IP 定位。</p>
        </div>
        <div class="field">
          <label>天气 API Key（可选）</label>
          <input class="input" id="weatherKey" type="password" placeholder="${cfg.has_uapi_key ? '已设置，留空保持不变' : '可留空，使用免费额度'}">
        </div>
        <div class="actions">
          <button class="btn primary" data-act="save-weather-key">保存并刷新</button>
        </div>
      </section>
    `;
  }

  function renderHotspot() {
    const ap = W.S && W.S.ap;
    $('#netPanel').innerHTML = `
      <section class="card">
        <div class="row">
          <div>
            <div class="label">配网热点</div>
            <div style="font-size:15px;margin-top:4px">${ap ? '已开启' : '未开启'}</div>
          </div>
          <button class="btn ${ap ? 'ghost' : 'primary'}" data-act="ap-toggle">${ap ? '关闭热点' : '开启热点'}</button>
        </div>
        <p class="hint">关闭后设备仍会按已保存的 WiFi 工作。</p>
      </section>

      <section class="card list">
        <div class="list-row"><span class="k">热点名称</span><span class="v">旺仔暖手罐 Pro</span></div>
        <div class="list-row"><span class="k">密码</span><span class="v">无（开放网络）</span></div>
        <div class="list-row"><span class="k">管理地址</span><span class="v">192.168.4.1</span></div>
      </section>

      <section class="card">
        <p class="hint" style="margin:0">手机连上热点后，打开 192.168.4.1 就能继续配置。</p>
      </section>
    `;
  }

  function onLive() {
    const S = W.S;
    if (!S || !$('#cloudStatusText')) return;
    const set = (id, v) => { const el = $('#' + id); if (el) el.textContent = v; };
    set('cloudStatusText', !S.wifi ? '网络离线' :
        (!S.cloud || S.cloud.protocol === 0 ? '云端未启用' : S.cloud.text));
    set('cloudStatusMsg', S.cloud && S.cloud.message ? S.cloud.message : '');
    set('uuidText', S.cloud && S.cloud.uuid ? S.cloud.uuid : 'NSG-');
    const link = $('#bindLink');
    if (link && S.cloud && S.cloud.uuid) {
      const url = 'https://xiaozhimcp.top/bind/' + S.cloud.uuid;
      link.href = url;
      link.textContent = '去绑定';
    }
  }

  W.page('network', {
    render: renderNetwork,
    onLive,
    actions: {
      'wifi-scan'() { return scanWifi(); },
      async 'wifi-forget'() {
        if (!confirm('忘记当前网络？设备会断开连接。')) return;
        const r = await W.api('/wifi/forget', { method: 'POST', body: '{}' });
        if (r.ok) {
          W.toast('已忘记全部网络');
          if (W.S) { W.S.wifi = false; W.S.ssid = ''; W.S.ip = ''; }
          loadWifiProfiles();
          W.refresh();
        }
      },
      async 'save-weather-key'() {
        const key = $('#weatherKey') ? $('#weatherKey').value.trim() : '';
        const city = $('#weatherCity') ? $('#weatherCity').value.trim() : '';
        const payload = { weather_city: city };
        if (key) payload.uapi_key = key;
        const r = await W.api('/config', { method: 'PATCH', body: JSON.stringify(payload) });
        if (r.ok) {
          W.C.weather_city = city;
          if (key) W.C.has_uapi_key = true;
          W.toast(city ? '天气位置已保存，正在刷新' : '已改为自动 IP 定位，正在刷新');
          W.refresh();
        }
      },
      async 'ap-toggle'() {
        const enable = !(W.S && W.S.ap);
        const r = await W.api('/ap', { method: 'POST', body: JSON.stringify({ enabled: enable }) });
        if (r.ok) {
          W.toast(enable ? '热点已开启' : '热点已关闭');
          setTimeout(W.refresh, 800);
        }
      },
      async 'cloud-save'() {
        const C = W.C;
        const protocol = C ? C.cloud_protocol : 1;
        const apiKey = $('#apiKey') ? $('#apiKey').value.trim() : '';
        const body = { protocol };
        if (protocol === 1) {
          if (apiKey) body.api_key = apiKey;
          if (!apiKey && !(C && C.has_api_key)) {
            W.toast('先填 API Key');
            return;
          }
        }
        if (protocol === 2 && !(C && C.has_token)) {
          W.toast('固件未内置官方口令');
          return;
        }
        await W.api('/cloud/config', { method: 'POST', body: JSON.stringify(body) });
        await W.api('/cloud/action', { method: 'POST', body: JSON.stringify({ action: 'connect' }) });
        W.toast('正在连接云端');
        setTimeout(W.refresh, 1500);
      },
      async 'cloud-connect'() {
        await W.api('/cloud/action', { method: 'POST', body: JSON.stringify({ action: 'reconnect' }) });
        W.toast('正在重连');
      },
      async 'cloud-disconnect'() {
        await W.api('/cloud/action', { method: 'POST', body: JSON.stringify({ action: 'disconnect' }) });
        W.toast('已断开云端');
        W.refresh();
      },
      async 'cloud-clear'() {
        if (!confirm('清除后会重新报名，确定吗？')) return;
        await W.api('/cloud/action', { method: 'POST', body: JSON.stringify({ action: 'clear_secret' }) });
        W.toast('凭证已清除');
        W.refresh();
      },
      async 'copy-uuid'() {
        const uuid = W.S && W.S.cloud ? W.S.cloud.uuid : '';
        if (!uuid) return;
        await W.copyText(uuid, 'UUID 已复制');
      },
    },
  });
})();
