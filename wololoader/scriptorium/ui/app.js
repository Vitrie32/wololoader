/**
 * Scriptorium v2 — Front End Application
 * Vanilla ES2020, zero dependencies, offline-first.
 */

// Error logging into hidden DOM element for headless chrome verification
window.onerror = function(message, source, lineno, colno, error) {
  const errDiv = document.getElementById('errors');
  if (errDiv) {
    const p = document.createElement('p');
    p.textContent = `[${new Date().toISOString()}] ${message} at ${source}:${lineno}:${colno}`;
    errDiv.appendChild(p);
  }
  console.error("Scriptorium Error:", message, source, lineno, colno, error);
};

(function() {
  'use strict';

  // ==========================================================================
  // Application State
  // ==========================================================================
  const state = {
    token: '',
    info: { game_dir: '', mods_dir: '', version: '2.0' },
    catalog: {
      civs: [],
      units: [],
      techs: [],
      stats: []
    },
    mods: [],
    currentModFolder: null,
    currentModData: null,      // { folder, mod: {...}, civs: { ... }, deleted_civs: [] }
    snapshot: '',              // JSON string of saved state
    isDirty: false,
    pane: 'main',              // editor pane: 'main' (the Basic workspace) or 'sprites'
    pingInterval: null,
    lastPingSuccess: true
  };

  // ==========================================================================
  // UI Preferences (localStorage wrapped in try/catch) & Progressive Disclosure
  // ==========================================================================
  function getPref(key, fallback) {
    try {
      const raw = window.localStorage.getItem('scriptorium.' + key);
      if (raw === null) return fallback;
      return JSON.parse(raw);
    } catch (e) {
      return fallback;
    }
  }

  function setPref(key, value) {
    try {
      window.localStorage.setItem('scriptorium.' + key, JSON.stringify(value));
    } catch (e) {
      // ignore storage failures (private mode / quota)
    }
  }

  function wireDisclosures(rootEl) {
    if (!rootEl || !rootEl.querySelectorAll) return;
    rootEl.querySelectorAll('details[data-pref-key]').forEach(el => {
      const key = el.dataset.prefKey;
      if (!key) return;
      const saved = getPref('sec.' + key, null);
      if (typeof saved === 'boolean') el.open = saved;
      if (!el.dataset.prefBound) {
        el.dataset.prefBound = '1';
        el.addEventListener('toggle', () => setPref('sec.' + key, el.open));
      }
    });
  }

  function closeAllMoreMenus(exceptMenu) {
    document.querySelectorAll('.sc-more-menu:not([hidden])').forEach(menu => {
      if (menu === exceptMenu) return;
      menu.hidden = true;
      const toggle = menu.parentElement?.querySelector('[data-more-toggle]');
      if (toggle) toggle.setAttribute('aria-expanded', 'false');
    });
  }

  // ==========================================================================
  // Utility & Security Functions
  // ==========================================================================
  function escapeHtml(str) {
    if (str === null || str === undefined) return '';
    return String(str)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;')
      .replace(/'/g, '&#039;');
  }

  function showToast(message, type = 'info', duration = 3500) {
    const container = document.getElementById('toast-container');
    if (!container) return;
    const toast = document.createElement('div');
    toast.className = `toast toast-${type}`;
    toast.innerHTML = `
      <span>${escapeHtml(message)}</span>
      <button class="btn-toast-close" title="Close">&times;</button>
    `;
    const closeBtn = toast.querySelector('.btn-toast-close');
    closeBtn.addEventListener('click', () => toast.remove());
    container.appendChild(toast);
    setTimeout(() => {
      if (toast.parentNode) {
        toast.style.transition = 'opacity 200ms ease, transform 200ms ease';
        toast.style.opacity = '0';
        toast.style.transform = 'translateY(10px)';
        setTimeout(() => toast.remove(), 200);
      }
    }, duration);
  }

  function showConfirm(title, message, confirmText = 'Confirm', onConfirm = null) {
    const modal = document.getElementById('modal-container');
    if (!modal) return;
    modal.innerHTML = `
      <div class="modal-dialog">
        <div class="modal-header">
          <h4 class="modal-title">${escapeHtml(title)}</h4>
          <button class="btn-modal-close" id="modal-btn-close">&times;</button>
        </div>
        <div class="modal-body">
          <p>${escapeHtml(message)}</p>
        </div>
        <div class="modal-footer">
          <button class="btn btn-secondary btn-sm" id="modal-btn-cancel">Cancel</button>
          <button class="btn btn-gold btn-sm" id="modal-btn-confirm">${escapeHtml(confirmText)}</button>
        </div>
      </div>
    `;
    modal.style.display = 'flex';

    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('#modal-btn-close').onclick = close;
    modal.querySelector('#modal-btn-cancel').onclick = close;
    modal.querySelector('#modal-btn-confirm').onclick = () => {
      close();
      if (onConfirm) onConfirm();
    };
  }

  function parseHashAndParams() {
    const params = new URLSearchParams(window.location.search);
    const hash = window.location.hash.replace(/^#/, '');
    if (hash) {
      const hashParams = new URLSearchParams(hash);
      for (const [k, v] of hashParams.entries()) {
        params.set(k, v);
      }
    }
    return params;
  }

  function updateUrlState() {
    const params = new URLSearchParams();
    if (state.token) params.set('token', state.token);
    if (state.currentModFolder) params.set('mod', state.currentModFolder);
    history.replaceState(null, '', '#' + params.toString());
  }

  // ==========================================================================
  // HTTP / API Client
  // ==========================================================================
  async function api(path, options = {}) {
    const headers = options.headers || {};
    if (state.token) {
      headers['X-Scriptorium-Token'] = state.token;
    }

    // binary bodies (ArrayBuffer, Uint8Array and other views, Blob) go as they are; objects as JSON
    const b = options.body;
    if (b && typeof b === 'object' && !(b instanceof ArrayBuffer || ArrayBuffer.isView(b) || b instanceof Blob)) {
      headers['Content-Type'] = 'application/json';
      options.body = JSON.stringify(options.body);
    }

    options.headers = headers;
    const res = await fetch(path, options);
    if (!res.ok) {
      let errText = `HTTP ${res.status}`;
      try {
        const data = await res.json();
        if (data && data.error) errText = data.error;
      } catch (e) {
        // ignore json parse error
      }
      throw new Error(errText);
    }

    const contentType = res.headers.get('content-type');
    if (contentType && contentType.includes('application/json')) {
      return await res.json();
    }
    return res;
  }

  // Heartbeat ping every 2 seconds
  // The status dot and text appear on the home header and in the editor top bar (class ping-dot / ping-text).
  function setConnection(ok) {
    document.querySelectorAll('.ping-dot').forEach(el => { el.className = 'status-dot ' + (ok ? 'connected' : 'disconnected'); });
    document.querySelectorAll('.ping-text').forEach(el => { el.textContent = ok ? 'Connected' : 'Disconnected'; });
  }

  function startPing() {
    if (state.pingInterval) clearInterval(state.pingInterval);
    state.pingInterval = setInterval(async () => {
      try {
        await api('/api/ping', { method: 'POST' });
        if (!state.lastPingSuccess) {
          state.lastPingSuccess = true;
          setConnection(true);
        }
      } catch (err) {
        if (state.lastPingSuccess) {
          state.lastPingSuccess = false;
          setConnection(false);
        }
      }
    }, 2000);
  }

  // ==========================================================================
  // Mod State Management (Direct Mutation & Dirty Checking)
  // ==========================================================================
  function takeSnapshot() {
    if (!state.currentModData) {
      state.snapshot = '';
      setDirty(false);
      return;
    }
    state.snapshot = JSON.stringify({
      mod: state.currentModData.mod,
      civs: state.currentModData.civs,
      deleted_civs: state.currentModData.deleted_civs || []
    });
    updateDirty();
  }

  // Unsaved edits that are not part of mod.json or civs/ (a Lua file in the code editor, a visual
  // script): their owners call setExtraDirty(key, true) and clear it when they save.
  const extraDirty = new Set();
  function setExtraDirty(key, on) {
    if (on) extraDirty.add(key);
    else extraDirty.delete(key);
    updateDirty();
  }

  function updateDirty() {
    if (!state.currentModData) {
      setDirty(false);
      return;
    }
    const current = JSON.stringify({
      mod: state.currentModData.mod,
      civs: state.currentModData.civs,
      deleted_civs: state.currentModData.deleted_civs || []
    });
    setDirty(extraDirty.size > 0 || current !== state.snapshot);
    stateListeners.forEach(fn => { try { fn(current); } catch (e) { console.error(e); } });
  }
  // studio.js keeps the undo history from these: fn(json of { mod, civs, deleted_civs }) after
  // every change check (editors call checkDirty() after each edit).
  const stateListeners = [];

  // Puts a state from the undo history back (studio.js). Same path as Revert: the objects are
  // replaced and the open editors redraw from them.
  function applyModState(json) {
    if (!state.currentModData) return;
    const r = JSON.parse(json);
    state.currentModData.mod = r.mod || {};
    state.currentModData.civs = r.civs || {};
    state.currentModData.deleted_civs = r.deleted_civs || [];
    refreshEditor();
  }

  function checkDirty() {
    updateDirty();
  }

  // Save and revert hooks: the other editors register what they save (or drop) with the mod.
  // Save hooks run in `order` (lowest first) before mod.json and civs/ are written.
  const saveHooks = [];
  const revertHooks = [];
  function onSave(fn, order = 50) {
    saveHooks.push({ fn, order });
    saveHooks.sort((a, b) => a.order - b.order);
  }
  function onRevert(fn) {
    revertHooks.push(fn);
  }

  function setDirty(isDirty) {
    state.isDirty = isDirty;
    const badge = document.getElementById('unsaved-badge');
    const revertBtn = document.getElementById('btn-revert');
    if (badge) badge.style.display = isDirty ? 'inline-flex' : 'none';
    if (revertBtn) revertBtn.disabled = !isDirty;
  }

  // ==========================================================================
  // Catalog & Initial Loading
  // ==========================================================================
  async function init() {
    const params = parseHashAndParams();
    state.token = params.get('token') || '';

    try {
      // 1. Fetch backend info
      try {
        state.info = await api('/api/info');
        if (state.info.version) {
          const vEl = document.getElementById('app-version');
          if (vEl) vEl.textContent = 'v' + state.info.version;
        }
      } catch (e) {
        console.warn('api/info failed, continuing...', e);
      }

      // 2. Fetch catalog
      state.catalog = await api('/api/catalog');

      // 3. Fetch mods list
      await refreshModsList();

      // 4. Deep-linking: a mod named in the URL opens its editor; otherwise the mod list is the start page
      const reqMod = params.get('mod');
      if (reqMod && state.mods.some(m => m.folder === reqMod)) {
        await loadMod(reqMod);
      } else {
        showHome();
      }

      const reqModal = params.get('modal');
      if (reqModal === 'new-mod') openNewModModal();
      if (params.get('hub') === '1' && window.ModHub) {
        showHome();
        window.ModHub.open();
      }

      // 5. Start ping heartbeat
      startPing();
    } catch (err) {
      showToast('Initialization error: ' + err.message, 'error', 6000);
      console.error(err);
    }
  }

  async function refreshModsList() {
    state.mods = await api('/api/mods');
    renderModCards();
  }

  function formatDate(unixSeconds) {
    return new Date(unixSeconds * 1000).toLocaleString(undefined, {
      year: 'numeric', month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit'
    });
  }

  // "3 days ago" style (the mod cards); falls back to the date for old changes.
  function timeAgo(unixSeconds) {
    if (!unixSeconds) return '';
    const sec = Math.max(0, Date.now() / 1000 - unixSeconds);
    if (sec < 60) return 'just now';
    const min = Math.floor(sec / 60);
    if (min < 60) return `${min} min ago`;
    const h = Math.floor(min / 60);
    if (h < 24) return `${h} hour${h === 1 ? '' : 's'} ago`;
    const d = Math.floor(h / 24);
    if (d < 30) return `${d} day${d === 1 ? '' : 's'} ago`;
    return new Date(unixSeconds * 1000).toLocaleDateString(undefined, { year: 'numeric', month: 'short', day: 'numeric' });
  }

  // What a mod holds, as short labels for its card (from the /api/mods fields, 0.7.5).
  function modKinds(m) {
    const out = [];
    const civs = (m.civs || []).length;
    if (civs) out.push(civs === 1 ? 'Civilization' : `${civs} civilizations`);
    if (m.game_modes) out.push(m.game_modes === 1 ? 'Game mode' : `${m.game_modes} game modes`);
    if (m.scenarios) out.push(m.scenarios === 1 ? '1 scenario' : `${m.scenarios} scenarios`);
    if (m.has_scripts) out.push('Scripts');
    if (m.resources) out.push(m.resources === 1 ? 'Resource' : `${m.resources} resources`);
    if (m.settings) out.push(m.settings === 1 ? '1 setting' : `${m.settings} settings`);
    if (m.has_taunts) out.push('Taunts');
    if (m.has_files) out.push('Game files');
    return out;
  }

  function modCardHtml(m) {
    if (m.broken) {
      return `
      <div class="mod-tile is-broken" data-broken-folder="${escapeHtml(m.folder)}">
        <div class="mod-tile-top">
          <div class="mod-tile-icon is-generated">${generatedIconSvg(m.folder, m.name)}</div>
          <div class="mod-tile-head">
            <div class="mod-tile-name">${escapeHtml(m.name)}</div>
            <div class="mod-tile-meta">mods/${escapeHtml(m.folder)}</div>
          </div>
        </div>
        <p class="mod-tile-broken"><b>mod.json cannot be read.</b> ${escapeHtml(m.broken)}</p>
        <div class="mod-tile-foot">
          <button type="button" class="btn btn-wood btn-xs" data-open-broken="${escapeHtml(m.folder)}">Open folder</button>
          <span class="mod-tile-hint">Fix the file in a text editor, then press Refresh.</span>
        </div>
      </div>`;
    }
    const enabled = m.enabled !== false;
    const changed = m.modified ? formatDate(m.modified) : '';
    const kinds = modKinds(m);
    const tooltip = [`mods/${m.folder}`, changed ? `Last changed ${changed}` : ''].filter(Boolean).join(' · ');
    return `
      <div class="mod-tile${enabled ? '' : ' is-off'}" role="button" tabindex="0" data-folder="${escapeHtml(m.folder)}" title="${escapeHtml(tooltip)}">
        <div class="mod-tile-top">
          <div class="mod-tile-icon${m.has_icon ? '' : ' is-generated'}">${modIconHtml(m)}</div>
          <div class="mod-tile-head">
            <div class="mod-tile-name">${escapeHtml(m.name)}</div>
            <div class="mod-tile-meta">v${escapeHtml(m.version || '0.1')}${m.author ? ' &middot; by ' + escapeHtml(m.author) : ''}</div>
          </div>
          <span class="seal ${enabled ? 'on' : 'off'}" title="${enabled ? 'Switched on: the game loads it' : 'Switched off: the game skips it'}">${enabled ? 'On' : 'Off'}</span>
        </div>
        <p class="mod-tile-desc${m.description ? '' : ' is-empty'}">${m.description ? escapeHtml(m.description) : 'No description yet.'}</p>
        <div class="mod-tile-foot">
          <div class="mod-tile-kinds">${kinds.length ? kinds.map(k => `<span class="kind-chip">${escapeHtml(k)}</span>`).join('') : '<span class="kind-chip is-empty">Empty</span>'}</div>
          ${m.modified ? `<span class="mod-tile-changed">${escapeHtml(timeAgo(m.modified))}</span>` : ''}
        </div>
      </div>`;
  }

  // Home screen: one card per mod, or an empty state prompting to create the first mod.
  // (The server leaves WololoaderBase out of /api/mods.) Filter (All / On / Off) and sort order
  // are remembered in localStorage.
  const homeView = { filter: getPref('home.filter', 'all'), sort: getPref('home.sort', 'recent') };

  function renderHomeFilters() {
    const bar = document.getElementById('home-filters');
    if (!bar) return;
    const good = state.mods.filter(m => !m.broken);
    const on = good.filter(m => m.enabled !== false).length;
    const counts = { all: state.mods.length, on, off: good.length - on };
    bar.querySelectorAll('[data-filter]').forEach(btn => {
      const f = btn.dataset.filter;
      btn.classList.toggle('active', homeView.filter === f);
      btn.setAttribute('aria-pressed', homeView.filter === f ? 'true' : 'false');
      const c = btn.querySelector('.filter-count');
      if (c) c.textContent = counts[f];
    });
    const sortSel = document.getElementById('home-sort');
    if (sortSel) sortSel.value = homeView.sort;
  }

  function renderModCards() {
    const grid = document.getElementById('mods-grid');
    if (!grid) return;

    const searchTerm = (document.getElementById('mod-search')?.value || '').toLowerCase().trim();
    let filtered = state.mods.filter(m =>
      (m.name || '').toLowerCase().includes(searchTerm) || m.folder.toLowerCase().includes(searchTerm) ||
      (m.description || '').toLowerCase().includes(searchTerm) || (m.author || '').toLowerCase().includes(searchTerm)
    );
    if (homeView.filter === 'on') filtered = filtered.filter(m => !m.broken && m.enabled !== false);
    if (homeView.filter === 'off') filtered = filtered.filter(m => !m.broken && m.enabled === false);
    filtered.sort((a, b) => {
      if (!!a.broken !== !!b.broken) return a.broken ? -1 : 1;
      if (homeView.sort === 'recent' && (b.modified || 0) !== (a.modified || 0)) return (b.modified || 0) - (a.modified || 0);
      return (a.name || a.folder).localeCompare(b.name || b.folder);
    });

    const countEl = document.getElementById('home-count');
    if (countEl) countEl.textContent = `${state.mods.length} in your mods folder`;
    renderHomeFilters();

    if (state.mods.length === 0) {
      grid.innerHTML = `
        <div class="empty-card" style="grid-column: 1 / -1;">
          <h3 class="empty-card-title">Your scriptorium is empty</h3>
          <p class="empty-card-text">Make your first mod: a new civilization, a game mode, buttons on buildings, a script... Scriptorium walks you through it.</p>
          <div class="empty-card-actions">
            <button type="button" class="btn btn-save btn-sm" id="btn-empty-new-mod">Make a mod</button>
            <button type="button" class="btn btn-wood btn-sm" id="btn-empty-open-hub">Browse the Mod Hub</button>
          </div>
        </div>`;
      grid.querySelector('#btn-empty-new-mod')?.addEventListener('click', openNewModModal);
      grid.querySelector('#btn-empty-open-hub')?.addEventListener('click', () => window.ModHub?.open());
      return;
    }

    const newTile = !searchTerm && homeView.filter === 'all'
      ? `<button type="button" class="mod-tile mod-tile-new" id="tile-new-mod">
           <span class="mod-tile-plus" aria-hidden="true">+</span>
           <span class="mod-tile-new-title">Make a new mod</span>
           <span class="mod-tile-new-sub">Civilization, game mode, buttons, scripts...</span>
         </button>`
      : '';

    if (filtered.length === 0) {
      grid.innerHTML = `<p class="mods-grid-note">No mods match${searchTerm ? ` "${escapeHtml(searchTerm)}"` : ' this filter'}.</p>`;
      return;
    }

    grid.innerHTML = newTile + filtered.map(modCardHtml).join('');
    hydrateModIcons(grid);
    grid.querySelector('#tile-new-mod')?.addEventListener('click', openNewModModal);

    grid.querySelectorAll('.mod-tile[data-folder]').forEach(el => {
      const open = () => loadMod(el.dataset.folder);
      el.addEventListener('click', open);
      el.addEventListener('keydown', (e) => {
        if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); open(); }
      });
    });
    grid.querySelectorAll('[data-open-broken]').forEach(btn => {
      btn.addEventListener('click', () => {
        api('/api/open-folder', { method: 'POST', body: { folder: btn.dataset.openBroken } })
          .catch(err => showToast('Could not open the folder: ' + err.message, 'error'));
      });
    });
  }

  function showEditor() {
    document.getElementById('home-view').hidden = true;
    document.getElementById('editor-view').hidden = false;
  }

  // Back to the mod list. Leaving the editor with unsaved changes asks first.
  function goHome() {
    if (state.isDirty) {
      showConfirm(
        'Unsaved Changes',
        'You have unsaved changes in this mod. Discard them and go back to the mod list?',
        'Discard & Go Back',
        showHome
      );
    } else {
      showHome();
    }
  }

  function showHome() {
    state.currentModFolder = null;
    state.currentModData = null;
    state.snapshot = '';
    extraDirty.clear();
    setDirty(false);
    showPane('main');
    document.getElementById('editor-view').hidden = true;
    document.getElementById('home-view').hidden = false;
    // the editors (Basic workspace, script graphs, Sprites) drop the state of the mod they had open
    if (window.Scriptorium) window.Scriptorium._modLoaded();
    renderModCards();
    updateUrlState();
  }

  // The editor shows either the Basic workspace ('main') or the mod's Sprites.
  function showPane(pane) {
    state.pane = pane === 'sprites' ? 'sprites' : 'main';
    const ws = document.getElementById('mod-workspace');
    const spritesView = document.getElementById('sprites-view');
    if (ws) ws.classList.toggle('pane-sprites', state.pane === 'sprites');
    if (spritesView) spritesView.hidden = state.pane !== 'sprites';
    if (window.SlpViewer) {
      if (state.pane === 'sprites') window.SlpViewer.show();
      else window.SlpViewer.hide();
    }
  }

  async function loadMod(folder) {
    try {
      const data = await api(`/api/mod/${encodeURIComponent(folder)}`);
      state.currentModFolder = folder;
      state.currentModData = {
        folder: data.folder,
        mod: data.mod || {},
        civs: data.civs || {},
        deleted_civs: []
      };

      extraDirty.clear();
      takeSnapshot();
      const params = parseHashAndParams();
      if (params.get('dirty') === '1') {
        state.isDirty = true;
        setDirty(true);
      }

      showEditor();
      showPane('main');
      renderModHeader();
      if (window.Scriptorium) window.Scriptorium._modLoaded();
      updateUrlState();
    } catch (err) {
      showToast('Failed to load mod: ' + err.message, 'error');
    }
  }

  // ==========================================================================
  // Mod Icons
  // ==========================================================================
  // The icon endpoint needs the session token header, and <img src> cannot send it. So the icon
  // is fetched through api() and shown as a blob URL, cached per mod folder. A mod without
  // icon.png gets a generated shield (generatedIconSvg): its colour comes from the folder id, so
  // it is stable. New mods get it written as icon.png so the in-game Mods screen shows it too.
  const ICON_SIZE = 256;
  const iconUrlCache = new Map();   // folder -> Promise<blob URL | null>

  function loadModIconUrl(folder) {
    if (!iconUrlCache.has(folder)) {
      const p = api(`/api/icon/${encodeURIComponent(folder)}`)
        .then(res => res.blob())
        .then(blob => URL.createObjectURL(blob))
        .catch(() => null);
      iconUrlCache.set(folder, p);
    }
    return iconUrlCache.get(folder);
  }

  // After a new icon.png is written: the next view fetches it again.
  function forgetModIcon(folder) {
    const p = iconUrlCache.get(folder);
    iconUrlCache.delete(folder);
    if (p) p.then(url => { if (url) URL.revokeObjectURL(url); });
  }

  function hashString(str) {
    let h = 5381;
    for (let i = 0; i < str.length; i++) h = ((h * 33) ^ str.charCodeAt(i)) >>> 0;
    return h;
  }

  // "Roman Empire" -> "RE", "Monklanians" -> "M"
  function modInitials(name) {
    const words = String(name || '').trim().split(/[\s_\-]+/).filter(Boolean);
    if (words.length === 0) return 'M';
    if (words.length === 1) return Array.from(words[0])[0].toUpperCase();
    return (Array.from(words[0])[0] + Array.from(words[1])[0]).toUpperCase();
  }

  // The generated default: a shield on the dark theme, muted colour from the folder hash.
  function generatedIconSvg(folder, name) {
    const hue = hashString(folder || name || 'mod') % 360;
    const initials = modInitials(name || folder);
    const fontSize = initials.length > 1 ? 20 : 25;
    return `<svg class="mod-icon-generated" viewBox="0 0 64 64" aria-hidden="true" focusable="false">` +
      `<path d="M32 3 L56 11 V30 C56 46 46 56 32 61 C18 56 8 46 8 30 V11 Z" fill="hsl(${hue} 40% 28%)" stroke="hsl(${hue} 50% 50%)" stroke-width="2.5" stroke-linejoin="round"/>` +
      `<path d="M32 9 L50 15 V30 C50 42 43 50 32 54.5 C21 50 14 42 14 30 V15 Z" fill="none" stroke="rgba(255,255,255,0.14)" stroke-width="1.5"/>` +
      `<text x="32" y="40" text-anchor="middle" font-family="Georgia, 'Times New Roman', serif" font-size="${fontSize}" font-weight="700" fill="#f1e6c8">${escapeHtml(initials)}</text>` +
      `</svg>`;
  }

  // Markup of a mod's icon: an <img> for a custom icon.png (filled in by hydrateModIcons), else the
  // generated shield. m = { folder, name, has_icon }.
  function modIconHtml(m) {
    if (m.has_icon) {
      return `<img data-mod-icon="${escapeHtml(m.folder)}" data-mod-name="${escapeHtml(m.name || '')}" alt="">`;
    }
    return generatedIconSvg(m.folder, m.name);
  }

  // Fills the <img data-mod-icon> elements under root. A fetch that fails falls back to the generated icon.
  function hydrateModIcons(root) {
    if (!root) return;
    root.querySelectorAll('img[data-mod-icon]').forEach(img => {
      const folder = img.dataset.modIcon;
      const name = img.dataset.modName || '';
      loadModIconUrl(folder).then(url => {
        if (url) { img.src = url; return; }
        const tmp = document.createElement('div');
        tmp.innerHTML = generatedIconSvg(folder, name);
        if (img.parentNode) img.replaceWith(tmp.firstElementChild);
      });
    });
  }

  // Reads a PNG/JPG (any browser-decodable image) and returns a 256 x 256 PNG Blob: the largest
  // centred square, scaled with smoothing. Rejects when the file is not an image.
  function imageFileToIconBlob(file) {
    return new Promise((resolve, reject) => {
      const isImage = file && (/^image\//.test(file.type) || /\.(png|jpe?g|gif|bmp|webp)$/i.test(file.name || ''));
      if (!isImage) { reject(new Error('Choose an image file (PNG or JPG)')); return; }
      const url = URL.createObjectURL(file);
      const img = new Image();
      img.onload = () => {
        URL.revokeObjectURL(url);
        const side = Math.min(img.naturalWidth, img.naturalHeight);
        if (!side) { reject(new Error('The image is empty')); return; }
        const canvas = document.createElement('canvas');
        canvas.width = ICON_SIZE;
        canvas.height = ICON_SIZE;
        const ctx = canvas.getContext('2d');
        ctx.imageSmoothingEnabled = true;
        ctx.imageSmoothingQuality = 'high';
        const sx = (img.naturalWidth - side) / 2;
        const sy = (img.naturalHeight - side) / 2;
        ctx.drawImage(img, sx, sy, side, side, 0, 0, ICON_SIZE, ICON_SIZE);
        canvas.toBlob(blob => (blob ? resolve(blob) : reject(new Error('Could not encode the PNG'))), 'image/png');
      };
      img.onerror = () => { URL.revokeObjectURL(url); reject(new Error('Could not read this image')); };
      img.src = url;
    });
  }

  // The generated shield as a 256x256 PNG blob (same look as tools/make_default_icon.py).
  function generatedIconPng(folder, name) {
    const svg = generatedIconSvg(folder, name).replace('<svg ', '<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" ');
    return new Promise((resolve, reject) => {
      const img = new Image();
      img.onload = () => {
        const c = document.createElement('canvas');
        c.width = c.height = 256;
        c.getContext('2d').drawImage(img, 0, 0, 256, 256);
        c.toBlob(b => b ? resolve(b) : reject(new Error('PNG encoding failed')), 'image/png');
      };
      img.onerror = () => reject(new Error('icon render failed'));
      img.src = 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(svg);
    });
  }

  // Writes icon.png into the mod folder through the upload endpoint (the file API has no root files).
  async function saveModIcon(folder, pngBlob) {
    await api(`/api/upload?folder=${encodeURIComponent(folder)}&name=icon.png`, {
      method: 'POST',
      headers: { 'Content-Type': 'image/png' },
      body: pngBlob
    });
    forgetModIcon(folder);
  }

  // The picker shared by the icon dialog and the New mod dialog. onPicked(blob | null) runs when
  // the user chooses a file (null when it cannot be read).
  function iconPickerHtml(previewHtml) {
    return `
      <div class="icon-picker">
        <div class="icon-picker-preview" id="icon-picker-preview">${previewHtml}</div>
        <div class="icon-picker-side">
          <label class="btn btn-wood btn-sm btn-upload">Choose image...
            <input type="file" id="icon-picker-file" accept="image/png,image/jpeg,image/gif,image/bmp,image/webp" style="display:none;">
          </label>
          <button type="button" class="btn btn-wood btn-sm" id="icon-picker-lib" style="margin-top:6px;">Pick from library...</button>
          <p class="icon-picker-hint">PNG or JPG. The centre square is used and saved as a 256 x 256 PNG.</p>
          <p class="icon-picker-error" id="icon-picker-error"></p>
        </div>
      </div>`;
  }

  function bindIconPicker(modal, onPicked) {
    const input = modal.querySelector('#icon-picker-file');
    if (!input) return;
    let previewUrl = null;
    // Library icons are 64 x 64 PNGs: scaled up to the 256 x 256 icon like any chosen picture.
    const libBtn = modal.querySelector('#icon-picker-lib');
    if (libBtn) libBtn.addEventListener('click', () => {
      if (!window.ScIconLib) return;
      window.ScIconLib.pick({
        title: 'Pick a mod icon',
        onPicked: async (entry, info) => {
          const errEl = modal.querySelector('#icon-picker-error');
          try {
            const blob = await imageFileToIconBlob(info.blob);
            if (previewUrl) URL.revokeObjectURL(previewUrl);
            previewUrl = URL.createObjectURL(blob);
            modal.querySelector('#icon-picker-preview').innerHTML = `<img src="${previewUrl}" alt="">`;
            if (errEl) errEl.textContent = '';
            onPicked(blob);
          } catch (err) {
            if (errEl) errEl.textContent = err.message;
            onPicked(null);
          }
        }
      });
    });
    input.addEventListener('change', async () => {
      const file = input.files[0];
      input.value = '';
      if (!file) return;
      const errEl = modal.querySelector('#icon-picker-error');
      try {
        const blob = await imageFileToIconBlob(file);
        if (previewUrl) URL.revokeObjectURL(previewUrl);
        previewUrl = URL.createObjectURL(blob);
        modal.querySelector('#icon-picker-preview').innerHTML = `<img src="${previewUrl}" alt="">`;
        if (errEl) errEl.textContent = '';
        onPicked(blob);
      } catch (err) {
        if (errEl) errEl.textContent = err.message;
        onPicked(null);
      }
    });
  }

  // "Change icon" in the editor header.
  function openChangeIconDialog() {
    if (!state.currentModData) return;
    const folder = state.currentModFolder;
    const modal = document.getElementById('modal-container');
    if (!modal) return;
    const meta = state.mods.find(m => m.folder === folder) || { folder, name: state.currentModData.mod.name, has_icon: false };
    let picked = null;

    modal.innerHTML = `
      <div class="modal-dialog">
        <div class="modal-header">
          <h4 class="modal-title">Mod icon</h4>
          <button class="btn-modal-close" id="modal-btn-close">&times;</button>
        </div>
        <div class="modal-body">${iconPickerHtml(modIconHtml(meta))}</div>
        <div class="modal-footer">
          <button class="btn btn-secondary btn-sm" id="modal-btn-cancel">Cancel</button>
          <button class="btn btn-gold btn-sm" id="modal-btn-save" disabled>Save icon</button>
        </div>
      </div>`;
    modal.style.display = 'flex';
    hydrateModIcons(modal);

    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('#modal-btn-close').onclick = close;
    modal.querySelector('#modal-btn-cancel').onclick = close;
    const saveBtn = modal.querySelector('#modal-btn-save');
    bindIconPicker(modal, blob => { picked = blob; saveBtn.disabled = !blob; });

    saveBtn.onclick = async () => {
      if (!picked) return;
      saveBtn.disabled = true;
      try {
        await saveModIcon(folder, picked);
        close();
        showToast('Mod icon saved.');
        await refreshModsList();
        renderModHeader();
      } catch (err) {
        saveBtn.disabled = false;
        showToast('Could not save the icon: ' + err.message, 'error');
      }
    };
  }

  // Mod details (name, version, author, description) are in mod.json. Edits apply at once and Save
  // writes them, like every other change.
  function openDetailsDialog() {
    if (!state.currentModData) return;
    const modal = document.getElementById('modal-container');
    if (!modal) return;
    const mod = state.currentModData.mod;
    modal.innerHTML = `
      <div class="modal-dialog">
        <div class="modal-header">
          <h4 class="modal-title">Mod details</h4>
          <button class="btn-modal-close" id="modal-btn-close">&times;</button>
        </div>
        <div class="modal-body">
          <div class="form-grid-3">
            <div class="form-group">
              <label for="mod-input-name">Mod Name</label>
              <input type="text" id="mod-input-name" class="form-input" placeholder="e.g. Monklanians" value="${escapeHtml(mod.name || '')}">
            </div>
            <div class="form-group">
              <label for="mod-input-version">Version</label>
              <input type="text" id="mod-input-version" class="form-input" placeholder="0.1" value="${escapeHtml(mod.version || '')}">
            </div>
            <div class="form-group">
              <label for="mod-input-author">Author</label>
              <input type="text" id="mod-input-author" class="form-input" placeholder="Your name or handle" value="${escapeHtml(mod.author || '')}">
            </div>
          </div>
          <div class="form-group mt-3">
            <label for="mod-input-description">Mod Description</label>
            <textarea id="mod-input-description" class="form-textarea" rows="3" placeholder="Describe the mod and its changes...">${escapeHtml(mod.description || '')}</textarea>
          </div>
        </div>
        <div class="modal-footer">
          <button class="btn btn-gold btn-sm" id="modal-btn-done">Done</button>
        </div>
      </div>`;
    modal.style.display = 'flex';

    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('#modal-btn-close').onclick = close;
    modal.querySelector('#modal-btn-done').onclick = () => { close(); refreshEditor(); };

    const field = (id, key) => {
      modal.querySelector(id).addEventListener('input', (e) => {
        if (!state.currentModData) return;
        state.currentModData.mod[key] = e.target.value;
        renderModHeader();
        checkDirty();
      });
    };
    field('#mod-input-name', 'name');
    field('#mod-input-version', 'version');
    field('#mod-input-author', 'author');
    field('#mod-input-description', 'description');
  }

  // ==========================================================================
  // Mod Header
  // ==========================================================================
  function renderModHeader() {
    const mod = state.currentModData.mod;
    const folder = state.currentModFolder;
    const nameEl = document.getElementById('mod-header-name');
    const versionEl = document.getElementById('mod-header-version');
    const authorEl = document.getElementById('mod-header-author');
    const enabledToggle = document.getElementById('mod-enabled-toggle');
    const iconEl = document.getElementById('mod-header-icon');

    if (nameEl) nameEl.textContent = mod.name || folder;
    if (versionEl) versionEl.textContent = 'v' + (mod.version || '0.1');
    if (authorEl) authorEl.textContent = mod.author ? `by ${mod.author}` : 'No author specified';
    if (enabledToggle) enabledToggle.checked = mod.enabled !== false;

    if (iconEl) {
      const meta = state.mods.find(m => m.folder === folder) || { folder, has_icon: false };
      iconEl.innerHTML = modIconHtml({ folder, name: mod.name || folder, has_icon: meta.has_icon });
      hydrateModIcons(iconEl);
    }
  }

  // Re-renders the header and the open editor (Basic workspace) after the mod data changed.
  function refreshEditor() {
    if (!state.currentModData) return;
    renderModHeader();
    checkDirty();
    refreshListeners.forEach(fn => { try { fn(state.currentModData); } catch (e) { console.error(e); } });
  }

  // ==========================================================================
  // Modals & New Mod
  // ==========================================================================
  // The kinds of mod the New mod wizard offers. studio.js (ScStudio.startKind) adds the first
  // piece of each after the mod is created; every kind can be mixed with the others later.
  const MOD_KINDS = [
    { id: 'civ', title: 'Civilization', text: 'A new civ with its own name, bonuses, units and tech tree, or changes to a civ of the game.',
      icon: '<path d="M6 4h12v7c0 5-3 8-6 9-3-1-6-4-6-9z"/><path d="M9 9h6M12 6v9"/>' },
    { id: 'game_mode', title: 'Game mode', text: 'A new entry in the lobby\'s Game Mode list, with its own rules in a script.',
      icon: '<path d="M5 21V4"/><path d="M5 4h12l-2.5 4.5L17 13H5"/>' },
    { id: 'buttons', title: 'Building buttons', text: 'New buttons on the Town Center, Market or any building that run your code.',
      icon: '<rect x="4" y="4" width="7" height="7" rx="1"/><rect x="13" y="4" width="7" height="7" rx="1"/><rect x="4" y="13" width="7" height="7" rx="1"/><path d="M16.5 14v5M14 16.5h5"/>' },
    { id: 'script', title: 'Script', text: 'Things that happen during the game: events, messages, gifts, waves. With nodes or Lua.',
      icon: '<path d="M8 7l-5 5 5 5M16 7l5 5-5 5M14 4l-4 16"/>' },
    { id: 'scenario', title: 'Scenario', text: 'A map with its own story, made in the game\'s Scenario Editor, with objectives in a script.',
      icon: '<path d="M4 5c3-2 6 2 8 0s5-2 8 0v14c-3-2-6 2-8 0s-5-2-8 0z"/><path d="M12 5v14"/>' },
    { id: 'resource', title: 'Resource', text: 'A new resource like Faith or Honor, shown in the top bar and used in costs and scripts.',
      icon: '<path d="M12 2l8 7-8 13-8-13z"/><path d="M4 9h16"/>' },
    { id: 'taunts', title: 'Taunts and sounds', text: 'New chat taunts (type a number to play them) and sounds.',
      icon: '<path d="M11 5L6 9H3v6h3l5 4z"/><path d="M15.5 8.5a5 5 0 010 7M18.5 5.5a9 9 0 010 13"/>' },
    { id: 'files', title: 'Replace game files', text: 'Your own pictures, maps, AI scripts or sounds in place of the game\'s, or new ones.',
      icon: '<path d="M4 7a2 2 0 012-2h4l2 2h6a2 2 0 012 2v8a2 2 0 01-2 2H6a2 2 0 01-2-2z"/><path d="M12 11v5M9.5 13.5h5"/>' },
    { id: 'empty', title: 'Start empty', text: 'Just the mod folder. Add anything later from the mod\'s Overview.',
      icon: '<path d="M5 3h11l3 3v15H5z"/>' }
  ];

  // Folder the server makes from a name (api.c handle_post_mods): letters, digits, _ - and spaces.
  function folderFromName(name) {
    return String(name || '').replace(/[^A-Za-z0-9_\- ]/g, '').replace(/ +$/, '') || 'Mod';
  }

  // Guided New mod: 1) what to make, 2) name, author, description and icon with a live preview of
  // the card the in-game Mods screen will show. Then the mod is created and opened, and its first
  // piece is started (studio.js). preset: { kind } skips step 1.
  function openNewModModal(preset) {
    const modal = document.getElementById('modal-container');
    if (!modal) return;
    const wiz = { step: preset && preset.kind ? 2 : 1, kind: (preset && preset.kind) || 'civ', picked: null, busy: false };
    const draft = { name: '', author: getPref('author', ''), description: '' };
    const previewIcon = () => generatedIconSvg(folderFromName(draft.name.trim()), draft.name.trim() || 'New mod');
    let pickedUrl = null;

    const kindTiles = () => MOD_KINDS.map(k => `
      <button type="button" class="kind-tile${wiz.kind === k.id ? ' selected' : ''}" data-kind="${k.id}" aria-pressed="${wiz.kind === k.id}">
        <svg class="kind-tile-icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${k.icon}</svg>
        <span class="kind-tile-title">${escapeHtml(k.title)}</span>
        <span class="kind-tile-text">${escapeHtml(k.text)}</span>
      </button>`).join('');

    function nameProblem() {
      const name = draft.name.trim();
      if (!name) return 'Give your mod a name.';
      if (!/[A-Za-z0-9]/.test(name)) return 'Use at least one letter or digit (the folder name is made from them).';
      if (name.length > 60) return 'Keep the name under 60 characters.';
      const folder = folderFromName(name).toLowerCase();
      if (state.mods.some(m => m.folder.toLowerCase() === folder)) return `A mod folder "${folderFromName(name)}" already exists. Pick another name.`;
      return '';
    }

    function previewCard() {
      const kind = MOD_KINDS.find(k => k.id === wiz.kind);
      return `
        <div class="ingame-card">
          <div class="ingame-card-top">
            <div class="ingame-card-icon">${pickedUrl ? `<img src="${pickedUrl}" alt="">` : previewIcon()}</div>
            <div>
              <div class="ingame-card-name">${escapeHtml(draft.name.trim() || 'Your mod')}</div>
              <div class="ingame-card-meta">by ${escapeHtml(draft.author.trim() || 'you')} &middot; version 0.1${kind && kind.id !== 'empty' ? ' &middot; ' + escapeHtml(kind.title.toLowerCase()) : ''}</div>
            </div>
            <span class="seal on">On</span>
          </div>
          <p class="ingame-card-desc">${escapeHtml(draft.description.trim() || 'Your description shows here, on the Mods screen of the game.')}</p>
        </div>`;
    }

    function render() {
      const kind = MOD_KINDS.find(k => k.id === wiz.kind) || MOD_KINDS[0];
      const steps = `<ol class="wizard-steps"><li class="${wiz.step === 1 ? 'current' : 'done'}">What to make</li><li class="${wiz.step === 2 ? 'current' : ''}">Name and look</li></ol>`;
      let body;
      if (wiz.step === 1) {
        body = `<p class="wizard-lead">What would you like to make? You can add the other kinds to the same mod later.</p>
          <div class="kind-grid">${kindTiles()}</div>`;
      } else {
        const problem = draft.name ? nameProblem() : '';
        body = `
          <div class="wizard-two">
            <div class="wizard-form">
              <div class="form-group">
                <label for="new-mod-name-input">Name <span class="required">*</span></label>
                <input type="text" id="new-mod-name-input" class="form-input${problem ? ' is-invalid' : ''}" maxlength="60" placeholder="e.g. Roman Empire" value="${escapeHtml(draft.name)}" autocomplete="off">
                <p class="field-help${problem ? ' is-error' : ''}" id="new-mod-name-help">${problem ? escapeHtml(problem) : `Folder: <code>mods/${escapeHtml(folderFromName(draft.name.trim() || 'My Mod'))}</code>`}</p>
              </div>
              <div class="form-group">
                <label for="new-mod-author-input">Author</label>
                <input type="text" id="new-mod-author-input" class="form-input" maxlength="60" placeholder="Your name or nickname" value="${escapeHtml(draft.author)}" autocomplete="off">
              </div>
              <div class="form-group">
                <label for="new-mod-desc-input">Short description</label>
                <textarea id="new-mod-desc-input" class="form-textarea" rows="3" maxlength="400" placeholder="One or two sentences: what does your mod add?">${escapeHtml(draft.description)}</textarea>
                <p class="field-help" id="new-mod-desc-help">Shown on the in-game Mods screen and in the Mod Hub.</p>
              </div>
              <details class="sc-advanced">
                <summary>Icon (optional: a coat of arms is made from the name)</summary>
                <div class="sc-advanced-body">${iconPickerHtml(previewIcon())}</div>
              </details>
            </div>
            <aside class="wizard-preview">
              <div class="wizard-preview-label">On the Mods screen</div>
              <div id="wizard-preview-card">${previewCard()}</div>
              <div class="wizard-next">
                <div class="wizard-preview-label">Next</div>
                <p>${escapeHtml(KIND_NEXT[kind.id] || '')}</p>
              </div>
            </aside>
          </div>`;
      }
      modal.innerHTML = `
        <div class="modal-dialog dialog-wizard" role="dialog" aria-modal="true" aria-label="Make a new mod">
          <div class="modal-header">
            <h4 class="modal-title">Make a new mod</h4>
            ${steps}
            <button class="btn-modal-close" id="modal-btn-close" aria-label="Close">&times;</button>
          </div>
          <div class="modal-body">${body}</div>
          <div class="modal-footer">
            ${wiz.step === 2 && !(preset && preset.kind) ? '<button class="btn btn-ghost btn-sm" id="wiz-back">&lsaquo; Back</button>' : ''}
            <span class="modal-footer-space"></span>
            <button class="btn btn-secondary btn-sm" id="modal-btn-cancel">Cancel</button>
            ${wiz.step === 1
              ? '<button class="btn btn-gold btn-sm" id="wiz-next">Next &rsaquo;</button>'
              : `<button class="btn btn-gold btn-sm" id="modal-btn-create"${wiz.busy ? ' disabled' : ''}>${wiz.busy ? 'Creating...' : 'Create mod'}</button>`}
          </div>
        </div>`;
      modal.style.display = 'flex';
      bind();
    }

    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; if (pickedUrl) URL.revokeObjectURL(pickedUrl); };

    function refreshPreview() {
      const card = modal.querySelector('#wizard-preview-card');
      if (card) card.innerHTML = previewCard();
      const help = modal.querySelector('#new-mod-name-help');
      const input = modal.querySelector('#new-mod-name-input');
      const problem = draft.name ? nameProblem() : '';
      if (help) {
        help.classList.toggle('is-error', !!problem);
        help.innerHTML = problem ? escapeHtml(problem) : `Folder: <code>mods/${escapeHtml(folderFromName(draft.name.trim() || 'My Mod'))}</code>`;
      }
      if (input) input.classList.toggle('is-invalid', !!problem);
      if (!wiz.picked) {
        const pv = modal.querySelector('#icon-picker-preview');
        if (pv) pv.innerHTML = previewIcon();
      }
    }

    function bind() {
      modal.querySelector('#modal-btn-close').onclick = close;
      modal.querySelector('#modal-btn-cancel').onclick = close;
      modal.querySelector('#wiz-back')?.addEventListener('click', () => { wiz.step = 1; render(); });
      modal.querySelector('#wiz-next')?.addEventListener('click', () => { wiz.step = 2; render(); modal.querySelector('#new-mod-name-input')?.focus(); });
      modal.querySelectorAll('.kind-tile').forEach(tile => {
        tile.addEventListener('click', () => {
          wiz.kind = tile.dataset.kind;
          modal.querySelectorAll('.kind-tile').forEach(t => {
            t.classList.toggle('selected', t === tile);
            t.setAttribute('aria-pressed', t === tile ? 'true' : 'false');
          });
        });
        tile.addEventListener('dblclick', () => { wiz.kind = tile.dataset.kind; wiz.step = 2; render(); modal.querySelector('#new-mod-name-input')?.focus(); });
      });
      if (wiz.step !== 2) { modal.querySelector('.kind-tile.selected')?.focus(); return; }
      const nameIn = modal.querySelector('#new-mod-name-input');
      nameIn.addEventListener('input', () => { draft.name = nameIn.value; refreshPreview(); });
      modal.querySelector('#new-mod-author-input').addEventListener('input', (e) => { draft.author = e.target.value; refreshPreview(); });
      modal.querySelector('#new-mod-desc-input').addEventListener('input', (e) => {
        draft.description = e.target.value;
        const help = modal.querySelector('#new-mod-desc-help');
        const amp = draft.description.includes('&');
        help.classList.toggle('is-warn', amp);
        help.textContent = amp ? 'The game cannot show "&": write "and" instead.' : 'Shown on the in-game Mods screen and in the Mod Hub.';
        refreshPreview();
      });
      [nameIn, modal.querySelector('#new-mod-author-input')].forEach(el => el.addEventListener('keydown', (e) => {
        if (e.key === 'Enter') { e.preventDefault(); create(); }
      }));
      bindIconPicker(modal, blob => {
        wiz.picked = blob;
        if (pickedUrl) URL.revokeObjectURL(pickedUrl);
        pickedUrl = blob ? URL.createObjectURL(blob) : null;
        refreshPreview();
      });
      modal.querySelector('#modal-btn-create').onclick = create;
    }

    async function create() {
      if (wiz.busy) return;
      draft.name = (modal.querySelector('#new-mod-name-input')?.value || draft.name);
      const problem = nameProblem();
      if (problem) {
        refreshPreview();
        const help = modal.querySelector('#new-mod-name-help');
        if (help) { help.classList.add('is-error'); help.textContent = problem; }
        modal.querySelector('#new-mod-name-input')?.focus();
        return;
      }
      const name = draft.name.trim();
      wiz.busy = true;
      const btn = modal.querySelector('#modal-btn-create');
      if (btn) { btn.disabled = true; btn.textContent = 'Creating...'; }
      try {
        const res = await api('/api/mods', { method: 'POST', body: { name } });
        try {
          // No pick: save the generated shield, so the in-game Mods screen shows it too.
          await saveModIcon(res.folder, wiz.picked || await generatedIconPng(res.folder, name));
        } catch (err) {
          showToast('Mod created, but the icon could not be saved: ' + err.message, 'error', 6000);
        }
        if (draft.author.trim()) setPref('author', draft.author.trim());
        close();
        await refreshModsList();
        await loadMod(res.folder);
        // author and description go into mod.json like any other edit, then saved at once
        if (state.currentModData && (draft.author.trim() || draft.description.trim())) {
          state.currentModData.mod.author = draft.author.trim();
          state.currentModData.mod.description = draft.description.trim();
          await saveMod({ silent: true });
          renderModHeader();
        }
        showToast(`"${name}" is ready in mods/${res.folder}`, 'success');
        if (window.ScStudio) window.ScStudio.startKind(wiz.kind);
      } catch (err) {
        wiz.busy = false;
        if (btn) { btn.disabled = false; btn.textContent = 'Create mod'; }
        showToast('Could not create the mod: ' + err.message, 'error', 6000);
      }
    }

    render();
    if (wiz.step === 2) modal.querySelector('#new-mod-name-input')?.focus();
  }

  const KIND_NEXT = {
    civ: 'Scriptorium opens the new civilization: pick the civ it is based on, then add bonuses, units and a unique unit.',
    game_mode: 'You pick a ready-made game mode to start from (Co-op Survival, Clash Attack, Custom Rules) or an empty one.',
    buttons: 'A script with one example button on the Town Center opens. Change its text and what it does, then test it.',
    script: 'A visual script opens: connect an event (like "game starts") to actions (like "give gold").',
    scenario: 'You pick a scenario you saved in the game\'s Scenario Editor; Scriptorium copies it into the mod. Then test it and add objectives.',
    resource: 'You name the new resource and pick its icon; it then shows in the top bar of the game.',
    taunts: 'You add your first sound file and choose the number players type in chat to play it.',
    files: 'The Files page opens: add pictures, maps or sounds; files with the game\'s paths replace the game\'s own.',
    empty: 'The mod\'s Overview opens, where you can add anything.'
  };

  // ==========================================================================
  // Save, Validate, Revert Actions
  // ==========================================================================
  async function saveMod(opts = {}) {
    if (!state.currentModFolder || !state.currentModData) return false;

    try {
      const folder = state.currentModFolder;
      const payload = {
        mod: state.currentModData.mod,
        civs: state.currentModData.civs,
        deleted_civs: state.currentModData.deleted_civs || []
      };

      await api(`/api/mod/${encodeURIComponent(folder)}`, {
        method: 'PUT',
        body: payload
      });

      state.currentModData.deleted_civs = [];
      takeSnapshot();
      const params = parseHashAndParams();
      if (params.get('dirty') === '1') {
        state.isDirty = true;
        setDirty(true);
      }
      await refreshModsList();
      if (!opts.silent) showToast('Mod saved successfully!', 'success');
      return true;
    } catch (err) {
      showToast('Save failed: ' + err.message, 'error');
      return false;
    }
  }

  // Save everything: the registered hooks (code, visual scripts), then mod.json and civs/.
  async function saveAll() {
    if (!state.currentModFolder || !state.currentModData) return;
    try {
      for (const h of saveHooks) await h.fn();
    } catch (err) {
      showToast('Save failed: ' + err.message, 'error');
      return;
    }
    if (await saveMod({ silent: true })) showToast('All changes saved', 'success');
  }

  // "Check": builds the mod's civs into a dat in a temp folder (POST /api/validate) without
  // touching the mod. The result stays on the Overview (state.lastCheck) until the next change.
  async function validateMod() {
    if (!state.currentModFolder || !state.currentModData) return null;

    const valBtn = document.getElementById('btn-validate');
    if (valBtn) {
      valBtn.disabled = true;
      valBtn.querySelector('span').textContent = 'Checking...';
    }
    const chkBtn = document.getElementById('btn-check');
    if (chkBtn) chkBtn.classList.add('is-busy');
    let result = null;

    try {
      const payload = {
        folder: state.currentModFolder,
        mod: state.currentModData.mod,
        civs: state.currentModData.civs,
        deleted_civs: state.currentModData.deleted_civs || []
      };

      const res = await api('/api/validate', {
        method: 'POST',
        body: payload
      });

      result = { folder: state.currentModFolder, ok: !!res.ok, error: res.error || '', civs: res.civs_built || 0, at: Date.now(), state: JSON.stringify({ mod: payload.mod, civs: payload.civs, deleted_civs: payload.deleted_civs }) };
      if (res.ok) {
        const n = res.civs_built || 0;
        showToast(n ? `Check passed: ${n} civilization${n === 1 ? '' : 's'} built without errors.` : 'Check passed: mod.json and the civilization files are fine.', 'success', 5000);
      } else {
        showToast(`Check found a problem: ${res.error || 'unknown error'}`, 'error', 8000);
      }
    } catch (err) {
      result = { folder: state.currentModFolder, ok: false, error: err.message, civs: 0, at: Date.now(), state: '' };
      showToast('Check could not run: ' + err.message, 'error');
    } finally {
      if (valBtn) {
        valBtn.disabled = false;
        valBtn.querySelector('span').textContent = 'Check (build test)';
      }
      if (chkBtn) chkBtn.classList.remove('is-busy');
    }
    state.lastCheck = result;
    checkListeners.forEach(fn => { try { fn(result); } catch (e) { console.error(e); } });
    return result;
  }
  const checkListeners = [];

  function revertMod() {
    if (!state.isDirty || !state.snapshot) return;

    showConfirm(
      'Revert Changes',
      'Are you sure you want to discard all unsaved changes and reload the last saved state?',
      'Revert',
      () => {
        try {
          const restored = JSON.parse(state.snapshot);
          state.currentModData.mod = restored.mod;
          state.currentModData.civs = restored.civs;
          state.currentModData.deleted_civs = restored.deleted_civs || [];
          revertHooks.forEach(fn => { try { fn(); } catch (e) { console.error(e); } });
          extraDirty.clear();
          refreshEditor();
          showToast('Changes reverted.');
        } catch (e) {
          showToast('Failed to revert: ' + e.message, 'error');
        }
      }
    );
  }

  // ==========================================================================
  // Event Listeners Setup
  // ==========================================================================
  function setupEventListeners() {
    // Editor top bar & Home primary CTA
    document.getElementById('btn-back-mods')?.addEventListener('click', goHome);
    document.getElementById('btn-new-mod')?.addEventListener('click', () => openNewModModal());
    // Home filters (All / On / Off) and sort order
    document.querySelectorAll('#home-filters [data-filter]').forEach(btn => {
      btn.addEventListener('click', () => {
        homeView.filter = btn.dataset.filter;
        setPref('home.filter', homeView.filter);
        renderModCards();
      });
    });
    document.getElementById('home-sort')?.addEventListener('change', (e) => {
      homeView.sort = e.target.value === 'name' ? 'name' : 'recent';
      setPref('home.sort', homeView.sort);
      renderModCards();
    });
    document.getElementById('btn-home-refresh')?.addEventListener('click', () => {
      refreshModsList().catch(err => showToast('Could not read the mods folder: ' + err.message, 'error'));
    });

    // Dropdown "More" menus across the app
    document.addEventListener('click', (e) => {
      const toggle = e.target.closest('[data-more-toggle]');
      if (toggle) {
        e.preventDefault();
        e.stopPropagation();
        const wrap = toggle.closest('.sc-more-wrap');
        const menu = wrap?.querySelector('.sc-more-menu');
        if (!menu) return;
        const willOpen = menu.hidden;
        closeAllMoreMenus(menu);
        menu.hidden = !willOpen;
        toggle.setAttribute('aria-expanded', willOpen ? 'true' : 'false');
        return;
      }
      const item = e.target.closest('.sc-more-item');
      if (item && !item.disabled && !item.hasAttribute('data-keep-open')) {
        closeAllMoreMenus();
        return;
      }
      if (!e.target.closest('.sc-more-wrap')) {
        closeAllMoreMenus();
      }
    });

    const openModsDir = () => api('/api/open-folder', { method: 'POST', body: {} });
    document.getElementById('btn-open-mods-dir')?.addEventListener('click', openModsDir);

    document.getElementById('btn-open-mod-folder')?.addEventListener('click', () => {
      if (state.currentModFolder) {
        api('/api/open-folder', { method: 'POST', body: { folder: state.currentModFolder } });
      }
    });

    // Mod Search
    const modSearch = document.getElementById('mod-search');
    const modSearchClear = document.getElementById('mod-search-clear');
    if (modSearch) {
      modSearch.addEventListener('input', () => {
        if (modSearchClear) modSearchClear.style.display = modSearch.value ? 'block' : 'none';
        renderModCards();
      });
    }
    if (modSearchClear) {
      modSearchClear.addEventListener('click', () => {
        if (modSearch) modSearch.value = '';
        modSearchClear.style.display = 'none';
        renderModCards();
      });
    }

    // Mod Header Actions
    document.getElementById('btn-save')?.addEventListener('click', saveAll);
    document.getElementById('btn-validate')?.addEventListener('click', validateMod);
    document.getElementById('btn-revert')?.addEventListener('click', revertMod);
    document.getElementById('btn-change-icon')?.addEventListener('click', openChangeIconDialog);
    document.getElementById('btn-mod-details')?.addEventListener('click', openDetailsDialog);

    // Mod Enabled Toggle
    document.getElementById('mod-enabled-toggle')?.addEventListener('change', (e) => {
      if (state.currentModData && state.currentModData.mod) {
        state.currentModData.mod.enabled = e.target.checked;
        document.getElementById('mod-enabled-label').textContent = e.target.checked ? 'Enabled' : 'Disabled';
        checkDirty();
      }
    });

    // Global Keyboard Shortcuts (Ctrl+S / Cmd+S)
    window.addEventListener('keydown', (e) => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') {
        e.preventDefault();
        saveAll();
      }
      if (e.key === 'Escape') {
        closeAllMoreMenus();
        const modal = document.getElementById('modal-container');
        if (modal && modal.style.display === 'flex') {
          modal.style.display = 'none';
          modal.innerHTML = '';
        }
      }
    });

    // Confirm navigation / close if unsaved changes
    window.addEventListener('beforeunload', (e) => {
      if (state.isDirty) {
        e.preventDefault();
        e.returnValue = '';
      }
    });
  }

  // Bridge for the other modules (basic.js: the Basic workspace, graph.js: script graphs).
  // They edit the same state.currentModData objects and call refresh() after a change.
  const listeners = [];
  const refreshListeners = [];
  window.Scriptorium = {
    state, api, loadMod, saveMod, refreshModsList, showToast, showConfirm,
    escapeHtml, generatedIconSvg,
    // basic.js marks edits with setDirty(true): the undo history (studio.js) hears those too
    setDirty(isDirty) {
      setDirty(isDirty);
      if (!state.currentModData || !stateListeners.length) return;
      const current = JSON.stringify({ mod: state.currentModData.mod, civs: state.currentModData.civs, deleted_civs: state.currentModData.deleted_civs || [] });
      stateListeners.forEach(fn => { try { fn(current); } catch (e) { console.error(e); } });
    },
    checkDirty, showPane, goHome, showHome,
    setExtraDirty, onSave, onRevert, saveAll,
    // 0.7.5 (studio.js): wizard, checks, undo history, icons
    openNewModModal, validateMod, openChangeIconDialog, openDetailsDialog, renderModHeader,
    modIconHtml, hydrateModIcons, applyModState, timeAgo, modKinds, MOD_KINDS,
    onStateChange(fn) { stateListeners.push(fn); },
    onCheck(fn) { checkListeners.push(fn); },
    getPref, setPref, wireDisclosures,
    refresh: refreshEditor,
    onModLoaded(fn) { listeners.push(fn); },
    onRefresh(fn) { refreshListeners.push(fn); },
    _modLoaded() { listeners.forEach(fn => { try { fn(state.currentModData); } catch (e) { console.error(e); } }); },
  };

  // DOM Content Loaded entry point
  document.addEventListener('DOMContentLoaded', () => {
    setupEventListeners();
    init();
  });
})();
