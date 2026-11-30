/**
 * Scriptorium v2 — Mod Packs page
 * Pick Mod Hub mods, name the pack, share it as a short code or a .wlpack file.
 * Friends install it in the game: Mods > Install Pack. The code and the file are made by the
 * server (POST /api/pack/*), the same C code the game reads them with.
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  if (!S) return;
  const esc = S.escapeHtml;

  const st = {
    active: false,
    loading: false,
    error: '',
    hubMods: null,          // [{id, name, version, installed, ...}] from GET /api/hub/index
    name: '',
    picked: new Map(),      // id -> version ('' = any)
    pin: true,              // write the Mod Hub's current versions into the pack
    search: '',
    code: '',
    text: '',
    encodeError: '',
    encodeSeq: 0
  };

  function setTab(on) {
    st.active = on;
    const tab = document.getElementById('tab-mod-packs');
    const panel = document.getElementById('packs-home-panel');
    if (on) {
      // Leave the Mod Hub tab the usual way, then cover the mod list with this page.
      if (window.ModHub) window.ModHub.close();
      document.getElementById('tab-my-mods')?.classList.remove('active');
      const mods = document.getElementById('mods-home-panel');
      if (mods) mods.hidden = true;
    }
    if (tab) tab.classList.toggle('active', on);
    if (panel) panel.hidden = !on;
    if (on) {
      if (!st.hubMods && !st.loading) loadHub(false);
      else render();
    }
  }

  async function loadHub(refresh) {
    st.loading = true;
    st.error = '';
    render();
    try {
      const idx = await S.api('/api/hub/index' + (refresh ? '?refresh=1' : ''));
      st.hubMods = (idx && idx.mods) || [];
    } catch (err) {
      st.error = err.message || 'Could not reach the Mod Hub.';
    } finally {
      st.loading = false;
      render();
    }
  }

  function packObject() {
    const mods = [...st.picked.keys()].sort((a, b) => a.toLowerCase().localeCompare(b.toLowerCase())).map(id => {
      const v = st.pin ? (st.picked.get(id) || '') : '';
      return v ? { id, version: v } : { id };
    });
    return { wlpack: 1, name: st.name.trim(), mods };
  }

  async function encode() {
    const seq = ++st.encodeSeq;
    if (st.picked.size === 0) {
      st.code = '';
      st.text = '';
      st.encodeError = '';
      renderShare();
      return;
    }
    try {
      const r = await S.api('/api/pack/encode', { method: 'POST', body: packObject() });
      if (seq !== st.encodeSeq) return;
      st.code = r.code;
      st.text = r.text;
      st.encodeError = '';
    } catch (err) {
      if (seq !== st.encodeSeq) return;
      st.code = '';
      st.text = '';
      st.encodeError = err.message || 'Could not make the pack.';
    }
    renderShare();
  }

  function hubVersion(id) {
    const m = (st.hubMods || []).find(x => x.id === id);
    return m ? (m.version || '') : '';
  }

  function toggle(id, on) {
    if (on) st.picked.set(id, hubVersion(id));
    else st.picked.delete(id);
    updateCount();
    encode();
  }

  function updateCount() {
    const el = document.getElementById('packs-count');
    if (el) el.textContent = `${st.picked.size} mod${st.picked.size === 1 ? '' : 's'} in the pack`;
  }

  async function copyText(text) {
    try {
      await navigator.clipboard.writeText(text);
      return true;
    } catch (e) {
      const ta = document.createElement('textarea');
      ta.value = text;
      document.body.appendChild(ta);
      ta.select();
      let ok = false;
      try { ok = document.execCommand('copy'); } catch (e2) { ok = false; }
      ta.remove();
      return ok;
    }
  }

  function fileName() {
    const base = st.name.trim().replace(/[^A-Za-z0-9_\- ]/g, '_').trim() || 'pack';
    return base + '.wlpack';
  }

  function renderShare() {
    const box = document.getElementById('packs-share');
    if (!box) return;
    const has = !!st.code;
    box.innerHTML = `
      <div class="hub-section-heading">Share</div>
      ${st.encodeError ? `<div class="hub-error-banner">${esc(st.encodeError)}</div>` : ''}
      <p class="packs-help">${has
        ? 'Send this code to your friends. In the game they copy it, open <strong>Mods</strong> and press <strong>Install Pack</strong>: missing mods are downloaded from the Mod Hub and switched on.'
        : 'Tick the mods on the left: the share code appears here.'}</p>
      <textarea id="packs-code" class="form-textarea font-mono packs-code" rows="4" readonly placeholder="WLP1...">${esc(st.code)}</textarea>
      <div class="packs-actions">
        <button type="button" class="btn btn-save btn-sm" id="btn-pack-copy" ${has ? '' : 'disabled'}>Copy code</button>
        <button type="button" class="btn btn-wood btn-sm" id="btn-pack-download" ${has ? '' : 'disabled'} title="A .wlpack file to send; it goes into wololoader/packs">Download .wlpack</button>
        <button type="button" class="btn btn-wood btn-sm" id="btn-pack-save" ${has ? '' : 'disabled'} title="Write it into this game's wololoader/packs folder">Save to my game</button>
      </div>`;
    box.querySelector('#btn-pack-copy')?.addEventListener('click', async () => {
      S.showToast(await copyText(st.code) ? 'Pack code copied.' : 'Could not copy: select the code and press Ctrl+C.', 'success');
    });
    box.querySelector('#btn-pack-download')?.addEventListener('click', () => {
      const a = document.createElement('a');
      a.href = URL.createObjectURL(new Blob([st.text], { type: 'application/json' }));
      a.download = fileName();
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(a.href), 2000);
    });
    box.querySelector('#btn-pack-save')?.addEventListener('click', async () => {
      try {
        const r = await S.api('/api/pack/save', { method: 'POST', body: packObject() });
        S.showToast(`Saved wololoader/packs/${r.file}. In the game: Mods > Install Pack.`, 'success', 5000);
      } catch (err) {
        S.showToast('Could not save the pack: ' + err.message, 'error', 6000);
      }
    });
  }

  function renderList() {
    const list = document.getElementById('packs-list');
    if (!list) return;
    const q = st.search.toLowerCase().trim();
    const mods = (st.hubMods || []).filter(m => !q || [m.id, m.name, m.author].join(' ').toLowerCase().includes(q));
    // Mods of an opened pack that the Mod Hub does not have stay visible, so they can be taken out.
    const unknown = [...st.picked.keys()].filter(id => !(st.hubMods || []).some(m => m.id === id));
    const row = (id, name, ver, note, cls) => `
      <label class="packs-row ${cls}">
        <input type="checkbox" data-pack-id="${esc(id)}" ${st.picked.has(id) ? 'checked' : ''}>
        <span class="packs-row-name">${esc(name)}</span>
        <span class="packs-row-meta">${esc(id)}${ver ? ' · v' + esc(ver) : ''}</span>
        ${note}
      </label>`;
    list.innerHTML =
      unknown.map(id => row(id, id, st.picked.get(id), '<span class="hub-badge warn">Not on the Mod Hub</span>', 'is-unknown')).join('') +
      mods.map(m => row(m.id, m.name || m.id, m.version, m.installed ? '<span class="hub-badge installed">Installed</span>' : '', '')).join('') ||
      '<p class="mods-grid-note">No Mod Hub mods match.</p>';
    list.querySelectorAll('input[data-pack-id]').forEach(cb => {
      cb.addEventListener('change', () => toggle(cb.dataset.packId, cb.checked));
    });
  }

  function render() {
    const body = document.getElementById('packs-body');
    if (!body || !st.active) return;
    if (st.loading && !st.hubMods) {
      body.innerHTML = `
        <div class="hub-state-box">
          <div class="hub-state-title">Loading the Mod Hub list...</div>
          <div class="hub-progress-track"><div class="hub-progress-bar"></div></div>
        </div>`;
      return;
    }
    if (st.error && !st.hubMods) {
      body.innerHTML = `
        <div class="hub-state-box">
          <div class="hub-state-title">Could not load the Mod Hub</div>
          <p class="hub-state-text">${esc(st.error)}</p>
          <p class="hub-state-text">A pack is a list of Mod Hub mods, so the list is needed to make one.</p>
          <div class="hub-state-actions"><button type="button" class="btn btn-save btn-sm" id="btn-packs-retry">Retry</button></div>
        </div>`;
      body.querySelector('#btn-packs-retry')?.addEventListener('click', () => loadHub(true));
      return;
    }
    body.innerHTML = `
      <div class="packs-layout">
        <div class="packs-col">
          <div class="form-group">
            <label for="packs-name">Pack name</label>
            <input type="text" id="packs-name" class="form-input" maxlength="60" placeholder="e.g. Friday night" value="${esc(st.name)}">
          </div>
          <div class="hub-section-heading">Mods in the pack</div>
          <div id="packs-list" class="packs-list"></div>
          <label class="packs-pin">
            <input type="checkbox" id="packs-pin" ${st.pin ? 'checked' : ''}>
            <span>Ask for at least today's versions (friends with an older copy get the update)</span>
          </label>
        </div>
        <div class="packs-col">
          <div id="packs-share" class="packs-card"></div>
          <div class="packs-card">
            <div class="hub-section-heading">Open a pack</div>
            <p class="packs-help">Paste a pack code or the text of a .wlpack file to change it.</p>
            <textarea id="packs-open-text" class="form-textarea font-mono packs-code" rows="3" placeholder="WLP1... or { &quot;wlpack&quot;: 1, ... }"></textarea>
            <div class="packs-actions">
              <button type="button" class="btn btn-wood btn-sm" id="btn-pack-open">Open</button>
              <button type="button" class="btn btn-ghost btn-sm" id="btn-pack-folder" title="Open this game's wololoader/packs folder">Packs folder</button>
            </div>
          </div>
        </div>
      </div>`;
    body.querySelector('#packs-name')?.addEventListener('input', e => { st.name = e.target.value; encode(); });
    body.querySelector('#packs-pin')?.addEventListener('change', e => { st.pin = e.target.checked; encode(); });
    body.querySelector('#btn-pack-open')?.addEventListener('click', openPack);
    body.querySelector('#btn-pack-folder')?.addEventListener('click', () => {
      S.api('/api/pack/open-folder', { method: 'POST', body: {} }).catch(err => S.showToast(err.message, 'error'));
    });
    renderList();
    renderShare();
    updateCount();
  }

  async function openPack() {
    const text = (document.getElementById('packs-open-text')?.value || '').trim();
    if (!text) return;
    try {
      const r = await S.api('/api/pack/decode', { method: 'POST', body: { text } });
      st.name = r.pack.name || '';
      st.picked = new Map((r.pack.mods || []).map(m => [m.id, m.version || '']));
      st.pin = (r.pack.mods || []).some(m => m.version);
      st.code = r.code;
      st.text = r.text;
      st.encodeError = '';
      render();
      S.showToast(`Opened the pack: ${st.picked.size} mod${st.picked.size === 1 ? '' : 's'}.`, 'success');
    } catch (err) {
      S.showToast('Could not open the pack: ' + err.message, 'error', 6000);
    }
  }

  function fromMyMods() {
    const hub = st.hubMods || [];
    const on = (S.state.mods || []).filter(m => m.enabled).map(m => m.folder);
    const ids = on.filter(id => hub.some(h => h.id === id));
    st.picked = new Map(ids.map(id => [id, hubVersion(id)]));
    render();
    encode();
    const left = on.length - ids.length;
    S.showToast(`${ids.length} of your mods are on the Mod Hub and are in the pack` +
      (left > 0 ? `; ${left} are not on the Mod Hub and were left out.` : '.'), left > 0 ? 'info' : 'success', 5000);
  }

  function setup() {
    document.getElementById('tab-mod-packs')?.addEventListener('click', () => setTab(true));
    // The other two tabs are switched by hub.js (which also hides this page).
    document.getElementById('tab-my-mods')?.addEventListener('click', () => { st.active = false; });
    document.getElementById('tab-mod-hub')?.addEventListener('click', () => { st.active = false; });
    const search = document.getElementById('packs-search');
    search?.addEventListener('input', () => { st.search = search.value; renderList(); });
    document.getElementById('btn-packs-mine')?.addEventListener('click', fromMyMods);
    document.getElementById('btn-packs-clear')?.addEventListener('click', () => {
      st.picked = new Map();
      st.name = '';
      render();
      encode();
    });
    document.getElementById('btn-packs-refresh')?.addEventListener('click', () => loadHub(true));
  }

  window.ModPacks = { open() { setTab(true); } };
  document.addEventListener('DOMContentLoaded', setup);
})();
