/**
 * Scriptorium: the scenario editor (phase 1: open, view, players, messages, save, test).
 *
 * A full-window workspace over the mod editor. It reads and writes the game's own scenario format
 * (ui/scnformat.js); a saved scenario was loaded and played by the game in the hidden test game
 * (opening it in the game's own Scenario Editor is not tested yet). Files live in <mod>/scenarios
 * (GET/PUT /api/scenario-file); Wololoader-only data goes to the sidecar "<name>.wl.json" (part=meta)
 * in later phases.
 *
 * Map view: the terrain is drawn once, top-down, into an offscreen canvas (one square per tile, filled
 * with the game's terrain texture from resources/_common/terrain/textures, shaded by elevation), then
 * drawn through an isometric transform. iso() / fromIso() are the only places that know the
 * orientation: tile (x, y) -> screen ((x + y) * HW, (y - x) * HH).
 *
 * Opened by ScScenarios (scenarios.js): ScnEditor.open(fileName), ScnEditor.openGame(fileName) (a copy
 * of a game scenario, saved into the mod), ScnEditor.create().
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  const F = window.ScnFormat;
  if (!S || !F) return;
  const esc = S.escapeHtml;

  const HW = 32, HH = 16;                 // half tile width / height on screen at zoom 1
  const PLAYER_COLORS = ['#2f5fe0', '#d8272b', '#2a9e3a', '#e2c62a', '#1fb5c3', '#9c3ec9', '#8b8b8b', '#ee8418'];
  const COLOR_NAMES = ['Blue', 'Red', 'Green', 'Yellow', 'Cyan', 'Purple', 'Grey', 'Orange'];
  const GAIA_COLOR = '#e9e2cf';
  // Starting age values as stored (seen in the game's scenarios: 2..6; 4 = Castle Age checked in game).
  const AGES = [[0, 'Default'], [2, 'Dark Age'], [3, 'Feudal Age'], [4, 'Castle Age'], [5, 'Imperial Age'], [6, 'Post-Imperial']];
  // Diplomacy stances as stored in the body's 16 x 16 table and in each player's record (0, 1, 3 seen).
  const STANCES = [[0, 'Ally'], [1, 'Neutral'], [3, 'Enemy']];
  const MESSAGES = [
    ['instructions', 'Instructions', 'Shown before the match starts and in the Objectives window.', 8],
    ['hints', 'Hints', '', 4],
    ['scouts', 'Scouting report', '', 4],
    ['history', 'History', '', 5],
    ['victoryText', 'Victory text', '', 3],
    ['lossText', 'Defeat text', '', 3],
  ];
  const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9 ._\-()',!+]*$/;   // api.c scenario_name_ok
  const EXT_RE = /\.(aoe2scenario|scx2|scx|scn)$/i;

  let ed = null;      // the open editor (one at a time)

  // ------------------------------------------------------------------ catalog lookups
  function catalog() { return (S.state && S.state.catalog) || {}; }
  let unitIndex = null;
  function unitInfo(type) {
    if (!unitIndex) {
      unitIndex = new Map();
      for (const u of catalog().units || []) unitIndex.set(u.id, u);
    }
    return unitIndex.get(type);
  }
  function terrains() { return catalog().terrains || []; }
  function terrainName(id) {
    const t = terrains()[id];
    return t && t.name ? t.name : 'Terrain ' + id;
  }
  // ------------------------------------------------------------------ open / close
  async function open(name) {
    return openWith(name, false);
  }
  async function openGame(name) {
    return openWith(name, true);
  }
  async function openWith(name, fromGame) {
    if (ed) { S.showToast('A scenario is already open', 'info'); return; }
    const folder = S.state.currentModFolder;
    try {
      const res = await S.api(`/api/scenario-file?folder=${encodeURIComponent(folder)}&name=${encodeURIComponent(name)}${fromGame ? '&game=1' : ''}`);
      const buf = await res.arrayBuffer();
      const scn = await F.readFile(buf);
      let meta = {};
      if (!fromGame) {
        try {
          const m = await S.api(`/api/scenario-file?folder=${encodeURIComponent(folder)}&name=${encodeURIComponent(name)}&part=meta`);
          meta = JSON.parse(await m.text());
        } catch (e) { meta = {}; }
      }
      mount({ folder, name, scn, meta, isNew: fromGame });
    } catch (e) {
      S.showToast('Could not open the scenario: ' + e.message, 'error', 8000);
    }
  }

  function create() {
    if (ed) { S.showToast('A scenario is already open', 'info'); return; }
    const sizes = [[120, 'Tiny (120)'], [144, 'Small (144)'], [168, 'Medium (168)'], [200, 'Normal (200)'], [220, 'Large (220)'], [240, 'Giant (240)']];
    const tlist = terrains().filter(t => t.enabled && t.texture && !/^(Reserved|Old )/.test(t.name));
    const html = `
      <div class="form-grid-2">
        <label class="form-group"><span class="form-label">File name</span>
          <input class="form-input" id="scne-new-name" value="New Scenario" maxlength="100"></label>
        <label class="form-group"><span class="form-label">Players</span>
          <select class="form-select" id="scne-new-players">${[1, 2, 3, 4, 5, 6, 7, 8].map(n => `<option value="${n}"${n === 2 ? ' selected' : ''}>${n}</option>`).join('')}</select></label>
        <label class="form-group"><span class="form-label">Map size</span>
          <select class="form-select" id="scne-new-size">${sizes.map(([v, l]) => `<option value="${v}"${v === 144 ? ' selected' : ''}>${l}</option>`).join('')}</select></label>
        <label class="form-group"><span class="form-label">Base terrain</span>
          <select class="form-select" id="scne-new-terrain">${tlist.map(t => `<option value="${t.id}"${t.id === 0 ? ' selected' : ''}>${esc(t.name)}</option>`).join('')}</select></label>
      </div>
      <p class="field-help">Letters, digits, spaces and . _ - ( ) ' , ! + only: the game shows this name in its scenario list.</p>`;
    const modal = document.getElementById('modal-container');
    modal.innerHTML = `
      <div class="modal-dialog dialog-md" role="dialog" aria-modal="true" aria-label="New scenario">
        <div class="modal-header"><h4 class="modal-title">New scenario</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body">${html}</div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          <button class="btn btn-ghost btn-sm" data-x="cancel">Cancel</button>
          <button class="btn btn-save btn-sm" data-x="ok">Create</button></div>
      </div>`;
    modal.style.display = 'flex';   // how app.js shows #modal-container (showConfirm)
    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = close;
    modal.querySelector('[data-x="cancel"]').onclick = close;
    const nameEl = modal.querySelector('#scne-new-name');
    nameEl.select();
    modal.querySelector('[data-x="ok"]').onclick = () => {
      const stem = nameEl.value.trim().replace(EXT_RE, '');
      if (!NAME_RE.test(stem)) { S.showToast('That name has characters the game cannot show', 'error'); return; }
      const name = stem + '.aoe2scenario';
      const size = Number(modal.querySelector('#scne-new-size').value);
      const scn = F.blank({ w: size, h: size, players: Number(modal.querySelector('#scne-new-players').value),
        terrain: Number(modal.querySelector('#scne-new-terrain').value), title: stem });
      close();
      mount({ folder: S.state.currentModFolder, name, scn, meta: {}, isNew: true });
    };
  }

  function mount(o) {
    const root = document.createElement('div');
    root.className = 'scne';
    root.innerHTML = `
      <header class="scne-top">
        <button type="button" class="scne-back" data-x="close" title="Back to the mod">&#8592; Scenarios</button>
        <div class="scne-title"><span class="scne-name"></span><span class="scne-dirty" title="Unsaved changes">&#9679;</span></div>
        <span class="scne-space"></span>
        <button type="button" class="scne-tb" data-x="undo" title="Undo (Ctrl+Z)">&#8630;</button>
        <button type="button" class="scne-tb" data-x="redo" title="Redo (Ctrl+Y)">&#8631;</button>
        <button type="button" class="btn btn-wood btn-sm" data-x="saveas">Save as...</button>
        <button type="button" class="btn btn-wood btn-sm" data-x="save" title="Ctrl+S">Save</button>
        <button type="button" class="btn btn-save btn-sm" data-x="test">&#9654; Test in game</button>
      </header>
      <div class="scne-body">
        <nav class="scne-rail" aria-label="Scenario parts">
          ${railBtn('map', 'Map', '<path d="M3 6l6-3 6 3 6-3v15l-6 3-6-3-6 3z"/><path d="M9 3v15M15 6v15"/>')}
          ${railBtn('players', 'Players', '<circle cx="9" cy="8" r="3"/><path d="M3 20c0-4 3-6 6-6s6 2 6 6"/><circle cx="17" cy="9" r="2.4"/><path d="M15.5 14.2c3 .2 5.5 2 5.5 5.8"/>')}
          ${railBtn('triggers', 'Triggers', '<path d="M13 2L4 14h7l-1 8 9-12h-7z"/>')}
          ${railBtn('victory', 'Victory', '<path d="M7 4h10v5a5 5 0 0 1-10 0z"/><path d="M7 6H4v2a3 3 0 0 0 3 3M17 6h3v2a3 3 0 0 1-3 3M12 14v4M8 21h8"/>')}
          ${railBtn('script', 'Script', '<path d="M8 6l-5 6 5 6M16 6l5 6-5 6M14 4l-4 16"/>')}
          ${railBtn('messages', 'Messages', '<path d="M5 4h14v12H9l-4 4z"/><path d="M8 8h8M8 12h5"/>')}
          ${railBtn('info', 'File', '<path d="M6 3h8l4 4v14H6z"/><path d="M14 3v4h4M9 12h6M9 16h6"/>')}
        </nav>
        <aside class="scne-panel"></aside>
        <section class="scne-stage">
          <canvas class="scne-canvas" tabindex="-1" data-tool="select"></canvas>
          <canvas class="scne-mini" width="220" height="112" title="Click to move the view"></canvas>
          <div class="scne-loading">Loading terrain...</div>
          <div class="scne-pickbar" hidden></div>
          <div class="scne-status"><span data-s="tile"></span><span data-s="unit"></span><span class="scne-space"></span><span data-s="zoom"></span></div>
        </section>
      </div>`;
    document.body.appendChild(root);
    document.body.classList.add('scne-open');

    ed = {
      root, folder: o.folder, name: o.name, scn: o.scn, meta: o.meta || {}, isNew: !!o.isNew,
      dirty: !!o.isNew, tab: 'map', undo: [], redo: [],
      view: { z: 1, ox: 0, oy: 0 }, base: null, baseT: 1, layers: { units: true, scenery: true, grid: false, shade: true },
      hover: null, textures: new Map(), pal: null,
    };
    ed.canvas = root.querySelector('.scne-canvas');
    ed.mini = root.querySelector('.scne-mini');
    ed.panel = root.querySelector('.scne-panel');

    root.addEventListener('click', onTopClick);
    root.querySelectorAll('.scne-rail [data-tab]').forEach(b => b.addEventListener('click', () => showTab(b.dataset.tab)));
    ScnMap.attach(ed, HOST);
    ScnTriggers.attach(ed, HOST);
    ScnScript.attach(ed, HOST);
    ed.keyHandler = onKey;
    window.addEventListener('keydown', ed.keyHandler, true);
    window.addEventListener('keyup', ed.keyHandler, true);
    ed.resizeObs = new ResizeObserver(() => { ScnMap.sizeCanvas(); ScnMap.draw(); ScnMap.drawMini(); });
    ed.resizeObs.observe(root.querySelector('.scne-stage'));
    ed.beforeUnload = (e) => { if (ed && ed.dirty) { e.preventDefault(); e.returnValue = ''; } };
    window.addEventListener('beforeunload', ed.beforeUnload);

    updateTitle();
    showTab('map');
    ScnMap.sizeCanvas();
    ScnMap.fitView();
    ScnMap.buildBase();
    ScnMap.draw(); ScnMap.drawMini();
    ScnMap.loadInitial();
  }

  function railBtn(tab, label, svg) {
    return `<button type="button" class="scne-rail-btn" data-tab="${tab}" title="${label}">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round">${svg}</svg>
      <span>${label}</span></button>`;
  }

  function close(force) {
    if (!ed) return;
    if (ed.dirty && !force) {
      S.showConfirm('Unsaved changes', `"${stemOf(ed.name)}" has changes that are not saved. Close it anyway?`, 'Close without saving', () => close(true));
      return;
    }
    window.removeEventListener('keydown', ed.keyHandler, true);
    window.removeEventListener('keyup', ed.keyHandler, true);
    window.removeEventListener('beforeunload', ed.beforeUnload);
    ed.resizeObs.disconnect();
    ed.root.remove();
    document.body.classList.remove('scne-open');
    ed = null;
    if (window.ScScenarios && ScScenarios.reload) ScScenarios.reload();
  }

  const stemOf = (n) => n.replace(EXT_RE, '');

  function updateTitle() {
    ed.root.querySelector('.scne-name').textContent = stemOf(ed.name) + (ed.isNew ? ' (not saved yet)' : '');
    ed.root.querySelector('.scne-dirty').style.visibility = ed.dirty ? 'visible' : 'hidden';
    ed.root.querySelector('[data-x="undo"]').disabled = !ed.undo.length;
    ed.root.querySelector('[data-x="redo"]').disabled = !ed.redo.length;
  }

  function onTopClick(e) {
    const b = e.target.closest('[data-x]');
    if (!b || !ed.root.contains(b)) return;
    const x = b.dataset.x;
    if (x === 'close') close(false);
    else if (x === 'save') save();
    else if (x === 'saveas') saveAs();
    else if (x === 'test') test();
    else if (x === 'undo') undo();
    else if (x === 'redo') redo();
  }

  function onKey(e) {
    if (!ed) return;
    const mod = e.ctrlKey || e.metaKey;
    const inField = /^(INPUT|TEXTAREA|SELECT)$/.test((e.target && e.target.tagName) || '');
    if (document.getElementById('modal-container').style.display === 'flex') return;
    if (e.type === 'keydown' && mod && e.key.toLowerCase() === 's') { e.preventDefault(); e.stopPropagation(); save(); return; }
    if (e.type === 'keydown' && mod && !inField && e.key.toLowerCase() === 'z' && !e.shiftKey) { e.preventDefault(); e.stopPropagation(); undo(); return; }
    if (e.type === 'keydown' && mod && !inField && (e.key.toLowerCase() === 'y' || (e.key.toLowerCase() === 'z' && e.shiftKey))) { e.preventDefault(); e.stopPropagation(); redo(); return; }
    if (ScnMap.onKey(e, inField)) { e.preventDefault(); e.stopPropagation(); return; }
    if (e.type === 'keyup') return;
    // keep the mod editor's own shortcuts (Alt+1..9, Ctrl+K, ?) from acting behind the editor
    if (mod || e.altKey || (!inField && e.key === '?')) e.stopPropagation();
  }

  // ------------------------------------------------------------------ undo
  // Every change goes through change(): it applies `apply`, remembers `revert`, marks the file dirty
  // and calls `after` (what has to be redrawn) both ways.
  function change(label, apply, revert, after) {
    apply();
    ed.undo.push({ label, apply, revert, after });
    if (ed.undo.length > 300) ed.undo.shift();
    ed.redo.length = 0;
    setDirty();
    if (after) after();
  }
  function undo() {
    const c = ed.undo.pop(); if (!c) return;
    c.revert(); ed.redo.push(c); setDirty(); if (c.after) c.after(); refreshPanel();
    S.showToast('Undid: ' + c.label, 'info', 1500);
  }
  function redo() {
    const c = ed.redo.pop(); if (!c) return;
    c.apply(); ed.undo.push(c); setDirty(); if (c.after) c.after(); refreshPanel();
  }
  function setDirty() { ed.dirty = true; updateTitle(); }

  // Change one property; consecutive edits of the same field within 1 s become one undo step.
  function setProp(label, obj, key, value, after) {
    const old = obj[key];
    if (old === value) return;
    const last = ed.undo[ed.undo.length - 1];
    const now = Date.now();
    if (last && last.obj === obj && last.key === key && now - last.t < 1000) {
      obj[key] = value;
      last.apply = () => { obj[key] = value; };
      last.t = now;
      setDirty();
      if (after) after();
      return;
    }
    change(label, () => { obj[key] = value; }, () => { obj[key] = old; }, after);
    Object.assign(ed.undo[ed.undo.length - 1], { obj, key, t: now });
  }

  // ------------------------------------------------------------------ save / test
  function scenarioBytesReady() {
    const B = ed.scn.body;
    // keep the header's player count and the duplicated starting resources consistent
    ed.scn.header.playerCount = B.players.slice(0, 8).filter(p => p.active).length;
    ed.scn.header.timestamp = Math.floor(Date.now() / 1000);
    let maxId = -1;
    for (const sec of B.units) for (const u of sec.list) if (u.id > maxId) maxId = u.id;
    if (B.nextUnitId <= maxId) B.nextUnitId = maxId + 1;
    return F.writeFile(ed.scn);
  }

  async function save(asName) {
    if (!ed) return false;
    const name = asName || ed.name;
    try {
      const bytes = await scenarioBytesReady();
      const q = `folder=${encodeURIComponent(ed.folder)}&name=${encodeURIComponent(name)}`;
      await S.api('/api/scenario-file?' + q, { method: 'PUT', body: bytes });
      if (ed.meta && Object.keys(ed.meta).length)
        await S.api('/api/scenario-file?' + q + '&part=meta', { method: 'PUT', body: new TextEncoder().encode(JSON.stringify(ed.meta, null, 2) + '\n') });
      ed.name = name; ed.isNew = false;
      await ScnScript.save();      // scripts/scenarios/<slug>.lua + require in main.lua, when it changed
      ed.dirty = false;
      updateTitle();
      S.showToast(`Saved scenarios/${name}`, 'success');
      if (window.ModSections) window.ModSections.reload();
      return true;
    } catch (e) {
      S.showToast('Could not save: ' + e.message, 'error', 8000);
      return false;
    }
  }

  function saveAs() {
    const modal = document.getElementById('modal-container');
    modal.innerHTML = `
      <div class="modal-dialog dialog-sm" role="dialog" aria-modal="true" aria-label="Save as">
        <div class="modal-header"><h4 class="modal-title">Save scenario as</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body"><label class="form-group"><span class="form-label">File name</span>
          <input class="form-input" id="scne-saveas" value="${esc(stemOf(ed.name))}" maxlength="100"></label>
          <p class="field-help">Saved into this mod's <code>scenarios</code> folder as .aoe2scenario.</p></div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          <button class="btn btn-ghost btn-sm" data-y="cancel">Cancel</button><button class="btn btn-save btn-sm" data-y="ok">Save</button></div>
      </div>`;
    modal.style.display = 'flex';   // how app.js shows #modal-container (showConfirm)
    const shut = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = shut;
    modal.querySelector('[data-y="cancel"]').onclick = shut;
    const inp = modal.querySelector('#scne-saveas'); inp.select();
    modal.querySelector('[data-y="ok"]').onclick = async () => {
      const stem = inp.value.trim().replace(EXT_RE, '');
      if (!NAME_RE.test(stem)) { S.showToast('That name has characters the game cannot show', 'error'); return; }
      shut();
      await save(stem + '.aoe2scenario');
    };
  }

  async function test() {
    if (ed.dirty || ed.isNew) { if (!(await save())) return; }
    // the Test dialog lists the mod's scenarios from the file tree: let it see this one
    if (window.ModSections) { try { await window.ModSections.reload(); } catch (e) { /* the dialog adds it anyway */ } }
    if (window.ScStudio && ScStudio.openTestDialog) ScStudio.openTestDialog({ scenario: ed.name });
  }

  // ------------------------------------------------------------------ panels
  function showTab(tab) {
    ed.tab = tab;
    ed.root.querySelectorAll('.scne-rail-btn').forEach(b => b.classList.toggle('active', b.dataset.tab === tab));
    ed.panel.scrollTop = 0;
    refreshPanel();
  }
  function refreshPanel() {
    if (!ed) return;
    const p = ed.panel;
    const scroll = p.scrollTop;
    p.classList.toggle('wide', ed.tab === 'triggers' || ed.tab === 'script');
    if (ed.tab === 'map') p.innerHTML = ScnMap.panelHtml();
    else if (ed.tab === 'triggers') p.innerHTML = ScnTriggers.panelHtml();
    else if (ed.tab === 'victory') p.innerHTML = ScnTriggers.victoryHtml();
    else if (ed.tab === 'script') p.innerHTML = ScnScript.panelHtml();
    else if (ed.tab === 'players') p.innerHTML = playersPanel();
    else if (ed.tab === 'messages') p.innerHTML = messagesPanel();
    else p.innerHTML = infoPanel();
    p.scrollTop = scroll;
    if (ed.tab === 'map') ScnMap.wirePanel(p);
    else if (ed.tab === 'triggers') ScnTriggers.wire(p);
    else if (ed.tab === 'victory') ScnTriggers.wireVictory(p);
    else if (ed.tab === 'script') ScnScript.wire(p);
    else wirePanel();
    ScnTriggers.overlay();
    if (window.GameData) GameData.hydrate(p);
  }

  function section(title, inner, meta) {
    return `<section class="scne-sec"><h3 class="scne-sec-title">${esc(title)}${meta ? `<span class="scne-sec-meta">${meta}</span>` : ''}</h3>${inner}</section>`;
  }

  function opt(list, cur) { return list.map(([v, l]) => `<option value="${v}"${v === cur ? ' selected' : ''}>${esc(l)}</option>`).join(''); }

  // Mod civilizations (35+) as the game numbered them at its last start (GET /api/mod-civs, from the DLL's
  // cache/civs.txt). A scenario stores the number, so it follows that numbering: checked in the hidden game
  // (civ 35 = Monklanians played as Monklanians in a scenario).
  let modCivs = null;
  function loadModCivs() {
    if (modCivs) return;
    modCivs = [];
    S.api('/api/mod-civs').then(r => { modCivs = Array.isArray(r) ? r : []; if (ed && ed.tab === 'players') refreshPanel(); }).catch(() => {});
  }
  function civOptions(cur) {
    loadModCivs();
    const civs = (catalog().civs || []).slice().sort((a, b) => a.name.localeCompare(b.name));
    let html = '<optgroup label="Game">' + civs.map(c => `<option value="${c.id}"${c.id === cur ? ' selected' : ''}>${esc(c.name)}</option>`).join('') + '</optgroup>';
    if (modCivs.length) html += '<optgroup label="Mods">' + modCivs.map(c => `<option value="${c.id}"${c.id === cur ? ' selected' : ''}>${esc(c.name)} (${esc(c.mod)})</option>`).join('') + '</optgroup>';
    if (!civs.some(c => c.id === cur) && !modCivs.some(c => c.id === cur)) html = `<option value="${cur}" selected>Civilization ${cur}</option>` + html;
    return html;
  }

  function playersPanel() {
    const B = ed.scn.body;
    const n = B.players.slice(0, 8).filter(p => p.active).length;
    let html = section('Players', `
      <label class="form-group scne-inline"><span class="form-label">Number of players</span>
        <select class="form-select" data-np>${[1, 2, 3, 4, 5, 6, 7, 8].map(k => `<option${k === n ? ' selected' : ''}>${k}</option>`).join('')}</select></label>
      <p class="field-help">Mod civilizations are numbered by the game at start, in the order of the mods: a scenario with one needs the same mods on.</p>`);
    for (let p = 0; p < n; p++) {
      const pl = B.players[p], res = B.playerRes[p].f, col = B.startRes[p].color;
      html += `<section class="scne-sec scne-player" style="--pc:${PLAYER_COLORS[col & 7]}">
        <h3 class="scne-sec-title"><span class="scne-pchip"></span>Player ${p + 1}</h3>
        <div class="form-grid-2">
          <label class="form-group"><span class="form-label">Controlled by</span>
            <select class="form-select" data-p="${p}" data-f="human">${opt([[1, 'Human'], [0, 'Computer']], pl.human ? 1 : 0)}</select></label>
          <label class="form-group"><span class="form-label">Civilization</span>
            <select class="form-select" data-p="${p}" data-f="civ">${civOptions(pl.civ)}</select></label>
          <label class="form-group"><span class="form-label">Colour</span>
            <select class="form-select" data-p="${p}" data-f="color">${opt(COLOR_NAMES.map((c, i) => [i, c]), col)}</select></label>
          <label class="form-group"><span class="form-label">Starting age</span>
            <select class="form-select" data-p="${p}" data-f="age">${opt(AGES, B.startAge[p])}</select></label>
        </div>
        <div class="scne-res">
          ${[['food', 0, 'Food'], ['wood', 1, 'Wood'], ['gold', 2, 'Gold'], ['stone', 3, 'Stone'], ['pop', 6, 'Pop. limit']].map(([k, i, l]) =>
            `<label class="form-group"><span class="form-label">${l}</span><input class="form-input" type="number" min="0" max="99999" step="1" data-p="${p}" data-res="${i}" value="${Math.round(res[i])}"></label>`).join('')}
        </div>
      </section>`;
    }
    if (n > 1) {
      let grid = '<table class="scne-diplo"><thead><tr><th></th>';
      for (let q = 0; q < n; q++) grid += `<th><span class="scne-pchip" style="--pc:${PLAYER_COLORS[B.startRes[q].color & 7]}"></span>${q + 1}</th>`;
      grid += '</tr></thead><tbody>';
      for (let p = 0; p < n; p++) {
        grid += `<tr><th><span class="scne-pchip" style="--pc:${PLAYER_COLORS[B.startRes[p].color & 7]}"></span>${p + 1}</th>`;
        for (let q = 0; q < n; q++) {
          if (p === q) { grid += '<td class="scne-self">&mdash;</td>'; continue; }
          grid += `<td><select class="scne-stance s${B.diplomacy[p * 16 + q]}" data-dp="${p}" data-dq="${q}">${opt(STANCES, B.diplomacy[p * 16 + q])}</select></td>`;
        }
        grid += '</tr>';
      }
      grid += '</tbody></table>';
      html += section('Diplomacy', grid + '<p class="field-help">Row player\'s stance towards the column player. Changing one cell sets both directions.</p>');
    }
    return html;
  }

  function messagesPanel() {
    const B = ed.scn.body;
    const title = F.text(B.origFilename).replace(EXT_RE, '');
    let html = section('Title', `<input class="form-input" data-title value="${esc(title)}" maxlength="100">
      <p class="field-help">Shown at the top of the instructions screen.</p>`);
    MESSAGES.forEach(([k, label, help, rows], i) => {
      const sid = B.msgStrIds[i];
      const note = sid >= 0 ? `<p class="field-help is-warn">The game shows its own text #${sid} here. <button type="button" class="btn btn-ghost btn-sm" data-own="${i}">Use this text instead</button></p>` : '';
      html += section(label, `<textarea class="form-input scne-text" rows="${rows}" data-msg="${k}">${esc(F.text(B[k]))}</textarea>${note}${help ? `<p class="field-help">${esc(help)}</p>` : ''}`);
    });
    return html;
  }

  function infoPanel() {
    const H = ed.scn.header, B = ed.scn.body;
    return section('File', `<dl class="scne-dl">
      <dt>File</dt><dd class="mono">scenarios/${esc(ed.name)}</dd>
      <dt>Format</dt><dd>scenario ${B.version.toFixed(2)}, header ${esc(F.text(H.ver))}</dd>
      <dt>Saved</dt><dd>${H.timestamp ? new Date(H.timestamp * 1000).toLocaleString() : '-'}</dd>
      <dt>Needs</dt><dd>${(H.deps || []).length ? esc((H.deps || []).join(', ')) : 'base game'}</dd>
      <dt>Embedded AI files</dt><dd>${(B.files || []).length}</dd>
    </dl>
    <p class="field-help">Saved in the game's own scenario format.</p>`);
  }

  function wirePanel() {
    const p = ed.panel, B = ed.scn.body;
    const np = p.querySelector('[data-np]');
    if (np) np.addEventListener('change', () => setPlayerCount(Number(np.value)));
    p.querySelectorAll('select[data-f]').forEach(el => el.addEventListener('change', () => {
      const i = Number(el.dataset.p), v = Number(el.value);
      if (el.dataset.f === 'human') setProp('Player control', B.players[i], 'human', v, refreshPanel);
      else if (el.dataset.f === 'civ') setProp('Civilization', B.players[i], 'civ', v);
      else if (el.dataset.f === 'age') setProp('Starting age', B.startAge, i, v);
      else if (el.dataset.f === 'color') setColor(i, v);
    }));
    p.querySelectorAll('input[data-res]').forEach(el => {
      // a click selects the number, so typing replaces it instead of adding digits to it
      el.addEventListener('focus', () => el.select());
      el.addEventListener('input', () => {
        const i = Number(el.dataset.p), k = Number(el.dataset.res);
        const v = Math.max(0, Math.min(99999, Math.round(Number(el.value) || 0)));
        setProp('Starting resources', B.playerRes[i].f, k, v, () => syncStartRes(i));
      });
      el.addEventListener('change', () => { el.value = Math.round(B.playerRes[Number(el.dataset.p)].f[Number(el.dataset.res)]); });
    });
    p.querySelectorAll('select[data-dp]').forEach(el => el.addEventListener('change', () => setStance(Number(el.dataset.dp), Number(el.dataset.dq), Number(el.value))));
    const t = p.querySelector('[data-title]');
    if (t) t.addEventListener('input', () => {
      const v = t.value.trim();
      setProp('Title', B, 'origFilename', F.bytes(v + '.scx', false));
    });
    p.querySelectorAll('textarea[data-msg]').forEach(el => el.addEventListener('input', () => {
      // stored with a closing NUL, CRLF line ends like the game's own editor writes
      const v = el.value.replace(/\r?\n/g, '\r\n');
      setProp('Message', B, el.dataset.msg, v ? F.bytes(v) : new Uint8Array(0));
    }));
    p.querySelectorAll('[data-own]').forEach(el => el.addEventListener('click', () => {
      const i = Number(el.dataset.own), old = B.msgStrIds[i];
      change('Own message text', () => { B.msgStrIds[i] = -2; }, () => { B.msgStrIds[i] = old; }, refreshPanel);
    }));
  }

  // The resources live twice in the file (the per-player floats the game uses, and the older integer
  // table); keep the integer copy equal.
  function syncStartRes(i) {
    const B = ed.scn.body, f = B.playerRes[i].f, r = B.startRes[i];
    r.food = f[0]; r.wood = f[1]; r.gold = f[2]; r.stone = f[3];
  }

  function setColor(p, c) {
    const B = ed.scn.body, r = B.startRes[p], p3 = B.players3[p];
    const old = r.color;
    change('Player colour', () => { r.color = c; if (p3) p3.diplo2[8] = c; }, () => { r.color = old; if (p3) p3.diplo2[8] = old; }, () => { refreshPanel(); ScnMap.draw(); ScnMap.drawMini(); });
  }

  function setStance(p, q, v) {
    const B = ed.scn.body;
    const old = [B.diplomacy[p * 16 + q], B.diplomacy[q * 16 + p], B.players3[p].diplo[q + 1], B.players3[q].diplo[p + 1]];
    change('Diplomacy', () => {
      B.diplomacy[p * 16 + q] = v; B.diplomacy[q * 16 + p] = v;
      B.players3[p].diplo[q + 1] = v; B.players3[q].diplo[p + 1] = v;
    }, () => {
      B.diplomacy[p * 16 + q] = old[0]; B.diplomacy[q * 16 + p] = old[1];
      B.players3[p].diplo[q + 1] = old[2]; B.players3[q].diplo[p + 1] = old[3];
    }, refreshPanel);
  }

  // Players must be active from player 1 up without gaps (the game refuses others), so the editor
  // only offers a count.
  function setPlayerCount(n) {
    const B = ed.scn.body;
    const old = B.players.map(p => p.active);
    change('Number of players', () => { B.players.forEach((p, i) => { if (i < 8) p.active = i < n ? 1 : 0; }); },
      () => { B.players.forEach((p, i) => { p.active = old[i]; }); }, () => { refreshPanel(); ScnMap.draw(); ScnMap.drawMini(); });
  }

  // What scnmap.js may use of the editor.
  const HOST = {
    change, setProp, refreshPanel, showTab, setDirtyFlag: () => setDirty(), section, unitInfo, terrains, terrainName, catalog,
    esc: (v) => esc(v), PLAYER_COLORS, GAIA_COLOR,
  };

  window.ScnEditor = { open, openGame, create, isOpen: () => !!ed, close: () => close(false),
    _state: () => ed };   // _state: for tests (headless checks of the open editor)
})();
