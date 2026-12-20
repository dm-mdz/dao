(() => {
  const $ = (id) => document.getElementById(id);

  let currentTheme = 'dark';
  let activeTab = 'daoCards';
  let hubConfig = null;
  const loadedFrames = new Set();

  if (window.parent && window.parent !== window) {
    document.documentElement.setAttribute('data-embed', '1');
  }

  function showToast(msg) {
    const toast = $('hub-toast');
    toast.textContent = msg;
    toast.classList.remove('hidden');
    window.clearTimeout(showToast._timer);
    showToast._timer = window.setTimeout(() => toast.classList.add('hidden'), 2600);
  }

  function applyTheme(theme) {
    currentTheme = theme === 'light' ? 'light' : 'dark';
    document.documentElement.setAttribute('data-theme', currentTheme);
    $('hub-theme-btn').textContent = currentTheme === 'dark' ? '浅色' : '深色';
    const daoFrame = $('frame-daoCards');
    const daoOrigin = hubConfig?.services?.daoCards?.origin;
    if (daoFrame?.contentWindow && daoOrigin) {
      daoFrame.contentWindow.postMessage(
        { type: 'bf:context:update', protocolVersion: 1, theme: currentTheme },
        daoOrigin,
      );
    }
  }

  function initTheme() {
    const prefersLight =
      window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches;
    applyTheme(prefersLight ? 'light' : 'dark');
  }

  async function apiJson(url, opts = {}) {
    const res = await fetch(url, {
      ...opts,
      headers: { 'Content-Type': 'application/json', ...(opts.headers || {}) },
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok || data.ok === false) {
      throw new Error(data.message || data.error || `HTTP ${res.status}`);
    }
    return data;
  }

  function syncToolUI(key) {
    const svc = hubConfig?.services?.[key];
    if (!svc) return;
    const dot = $(`dot-${key}`);
    if (dot) dot.classList.toggle('is-online', Boolean(svc.ready));
    const descEl = $(`desc-${key}`);
    if (descEl) descEl.textContent = svc.desc || '';
    const urlEl = $(`url-${key}`);
    if (urlEl) urlEl.textContent = svc.url || '';

    const frame = $(`frame-${key}`);
    const offline = $(`offline-${key}`);
    if (svc.ready) {
      offline?.classList.add('hidden');
      frame?.classList.remove('hidden');
      if (activeTab === key && !loadedFrames.has(key)) {
        loadedFrames.add(key);
        frame.src = svc.url;
      }
    } else {
      frame?.classList.add('hidden');
      offline?.classList.remove('hidden');
    }
  }

  async function refreshConfig() {
    hubConfig = await apiJson('/api/hub/config');
    for (const key of ['shijing', 'cutbuddy', 'tts']) {
      syncToolUI(key);
    }
  }

  async function switchTab(tabKey) {
    activeTab = tabKey;
    document.querySelectorAll('.hub-tab').forEach((btn) => {
      btn.classList.toggle('is-active', btn.dataset.tab === tabKey);
    });
    document.querySelectorAll('.hub-pane').forEach((pane) => {
      pane.classList.toggle('is-active', pane.id === `pane-${tabKey}`);
    });
    if (tabKey === 'daoCards') {
      const svc = hubConfig?.services?.daoCards;
      if (svc && !loadedFrames.has('daoCards')) {
        loadedFrames.add('daoCards');
        $('frame-daoCards').src = `${svc.url}&theme=${encodeURIComponent(currentTheme)}`;
      }
      return;
    }
    await refreshConfig();
  }

  async function launchTool(key, mode) {
    try {
      showToast(`正在启动 ${hubConfig?.services?.[key]?.name || key}...`);
      await apiJson(`/api/tools/${key}/${mode}`, { method: 'POST', body: '{}' });
      for (let i = 0; i < 12; i += 1) {
        await new Promise((r) => setTimeout(r, 1000));
        await refreshConfig();
        if (hubConfig?.services?.[key]?.ready) {
          showToast(`${hubConfig.services[key].name} 已就绪`);
          return;
        }
      }
      showToast('已触发启动，如服务初始化较慢请稍后点「重新检测」');
    } catch (err) {
      showToast(`启动失败: ${err.message}`);
    }
  }

  document.querySelectorAll('.hub-tab').forEach((btn) => {
    btn.addEventListener('click', () => void switchTab(btn.dataset.tab));
  });

  document.querySelectorAll('[data-launch]').forEach((btn) => {
    btn.addEventListener('click', () => void launchTool(btn.dataset.launch, btn.dataset.mode));
  });

  document.querySelectorAll('[data-recheck]').forEach((btn) => {
    btn.addEventListener('click', async () => {
      await refreshConfig();
      const k = btn.dataset.recheck;
      showToast(hubConfig?.services?.[k]?.ready ? '服务已在线' : '服务尚未就绪');
    });
  });

  $('hub-theme-btn').addEventListener('click', () => {
    applyTheme(currentTheme === 'dark' ? 'light' : 'dark');
  });

  $('hub-refresh-btn').addEventListener('click', async () => {
    await refreshConfig();
    const frame = $(`frame-${activeTab}`);
    if (activeTab === 'daoCards' && hubConfig?.services?.daoCards?.url) {
      frame.src = `${hubConfig.services.daoCards.url}&theme=${encodeURIComponent(currentTheme)}`;
    } else if (hubConfig?.services?.[activeTab]?.ready && frame) {
      frame.src = hubConfig.services[activeTab].url;
    }
  });

  window.addEventListener('message', (ev) => {
    const msg = ev.data;
    if (!msg || typeof msg !== 'object') return;
    if (ev.source === window.parent && msg.type === 'bf:context:update' && msg.protocolVersion === 1) {
      if (msg.theme === 'dark' || msg.theme === 'light') applyTheme(msg.theme);
    } else if (msg.type === 'bf:plugin:ready') {
      applyTheme(currentTheme);
    }
  });

  async function bootstrap() {
    initTheme();
    try {
      await refreshConfig();
      await switchTab('daoCards');
    } catch (err) {
      showToast(`初始化失败: ${err.message}`);
    }
    if (window.parent && window.parent !== window) {
      window.parent.postMessage({ type: 'bf:plugin:ready', protocolVersion: 1 }, '*');
    }
  }

  void bootstrap();
})();
