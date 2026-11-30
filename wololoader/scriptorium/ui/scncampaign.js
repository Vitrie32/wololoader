/**
 * Scriptorium: the campaign builder (Scenarios page > Campaigns).
 *
 * A campaign is the game's own .aoe2campaign file (ui/scnformat.js writeCampaign): the mod's scenarios,
 * copied into it in order. The DLL serves <mod>/campaigns as resources\_common\campaign (files.c), so the
 * game lists it under Single Player > Campaign Menu > Community Campaigns; checked in the hidden game: listed,
 * the map screen shows the scenarios, the first one plays with its briefing, winning it opens the second.
 *
 * Files in <mod>/campaigns (GET/PUT /api/campaign-file):
 *   <Name>.aoe2campaign  what the game plays; rebuilt from the scenarios on every save
 *   <Name>.wlcamp        this builder's project (JSON): order, labels, rollover texts, briefings, positions
 *   <Name>.json          the game's map-screen file (resources/_packages/custom-campaign-fallback/
 *                        map_screen_data_info.md): ButtonPlacementInfo = button positions, names, rollover texts
 * Checked in the hidden game: names, positions and rollover texts are used. The picture keys of that JSON
 * (BackgroundImageFileName, MenuBannerFileName, Mouse*BorderImageFileName) are NOT: with all of them set the
 * game opened none of the files (no open seen by the file hooks) and kept its parchment map, so the builder
 * does not offer a picture.
 * A briefing and name written here go into the campaign's copy of the scenario only (instructions and the
 * title on the briefing scroll); the scenario file in <mod>/scenarios is not changed.
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  const F = window.ScnFormat;
  if (!S || !F) return;
  const esc = S.escapeHtml;
  const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9 ._\-()',!+]*$/;
  // ButtonPlacementInfo x, y in screen pixels of the 1366 x 768 test game: a button at 200, 560 showed its
  // flag pole foot at about 230, 640, so x, y is the top left of the button (about 60 x 90 px with the
  // label). Other resolutions not checked.
  const SCREEN_W = 1366, SCREEN_H = 768, FLAG_DX = 30, FLAG_DY = 80;

  let cb = null;     // the open builder

  function folder() { return S.state.currentModFolder; }
  const q = (path) => `/api/campaign-file?folder=${encodeURIComponent(folder())}&path=${encodeURIComponent(path)}`;

  async function list() {
    try { return (await S.api(`/api/campaigns?folder=${encodeURIComponent(folder())}`)).campaigns || []; }
    catch (e) { return []; }
  }

  // ------------------------------------------------------------------ the Campaigns block on the Scenarios page
  async function renderInto(el) {
    const camps = await list();
    const rows = camps.map(c => `
      <div class="list-row">
        <div class="list-main"><div class="list-title">${esc(c.name.replace(/\.aoe2campaign$/i, ''))}</div>
          <div class="list-sub mono">campaigns/${esc(c.name)}</div></div>
        <div class="row-actions">
          <button type="button" class="btn btn-save btn-sm" data-camp-edit="${esc(c.name)}">Edit</button>
          <button type="button" class="btn btn-ghost btn-sm" data-camp-rm="${esc(c.name)}">Remove...</button></div>
      </div>`).join('');
    el.innerHTML = `<div class="list-head"><span>Campaigns in <code>campaigns/</code></span>
        <button type="button" class="btn btn-save btn-sm" data-camp-new>New campaign</button></div>
      ${camps.length ? `<div class="list">${rows}</div>` : '<p class="list-note">No campaigns yet. A campaign strings the mod\'s scenarios together; the game lists it under Single Player &gt; Campaign Menu &gt; Community Campaigns.</p>'}`;
    el.querySelector('[data-camp-new]').addEventListener('click', createDialog);
    el.querySelectorAll('[data-camp-edit]').forEach(b => b.addEventListener('click', () => open(b.dataset.campEdit.replace(/\.aoe2campaign$/i, ''))));
    el.querySelectorAll('[data-camp-rm]').forEach(b => b.addEventListener('click', () => {
      const name = b.dataset.campRm;
      S.showConfirm('Remove campaign', `Move "${name}" (and its map screen and project files) to the mod's .trash folder?`, 'Remove', async () => {
        try { await S.api('/api/campaigns/remove', { method: 'POST', body: { folder: folder(), name } }); renderInto(el); }
        catch (e) { S.showToast('Could not remove it: ' + e.message, 'error'); }
      });
    }));
  }

  function createDialog() {
    const modal = document.getElementById('modal-container');
    modal.innerHTML = `
      <div class="modal-dialog dialog-sm" role="dialog" aria-modal="true" aria-label="New campaign">
        <div class="modal-header"><h4 class="modal-title">New campaign</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body"><label class="form-group"><span class="form-label">Name</span>
          <input class="form-input" id="camp-new-name" value="My Campaign" maxlength="80"></label>
          <p class="field-help">Shown in the game's list of campaigns. Letters, digits, spaces and . _ - ( ) ' , ! +</p></div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          <button class="btn btn-ghost btn-sm" data-y="cancel">Cancel</button><button class="btn btn-save btn-sm" data-y="ok">Create</button></div>
      </div>`;
    modal.style.display = 'flex';   // how app.js shows #modal-container (showConfirm)
    const shut = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = shut;
    modal.querySelector('[data-y="cancel"]').onclick = shut;
    const inp = modal.querySelector('#camp-new-name'); inp.select();
    modal.querySelector('[data-y="ok"]').onclick = () => {
      const name = inp.value.trim();
      if (!NAME_RE.test(name)) { S.showToast('That name has characters the game cannot show', 'error'); return; }
      shut();
      mount(name, { version: 1, name, scenarios: [] }, true);
    };
  }

  async function open(stem) {
    let proj = null;
    try { proj = JSON.parse(await (await S.api(q(stem + '.wlcamp'))).text()); } catch (e) { proj = null; }
    if (!proj) {
      // a campaign made elsewhere: start the project from the file's own list
      try {
        const C = F.readCampaign(new Uint8Array(await (await S.api(q(stem + '.aoe2campaign'))).arrayBuffer()));
        proj = { version: 1, name: F.text(C.name),
          scenarios: C.entries.map(e => ({ source: F.text(e.file), label: F.text(e.name).replace(/\.[^.]+$/, ''), rollover: '', briefing: '', x: null, y: null })) };
      } catch (e) { S.showToast('Could not open the campaign: ' + e.message, 'error'); return; }
    }
    mount(stem, proj, false);
  }

  // ------------------------------------------------------------------ builder window
  async function mount(stem, proj, isNew) {
    let scenarios = [];
    try { scenarios = ((await S.api(`/api/scenarios?folder=${encodeURIComponent(folder())}`)).mod || []).map(f => f.name); } catch (e) { scenarios = []; }
    const root = document.createElement('div');
    root.className = 'scne camp';
    document.body.appendChild(root);
    document.body.classList.add('scne-open');
    delete proj.background;   // older projects (pictures are not used by the game, see the top)
    cb = { root, stem, proj, isNew, dirty: isNew, sel: 0, scenarios };
    render();
  }

  function defaultPos(i, n) {
    // a gentle path from the bottom left to the top right, like the game's own campaign maps
    const t = n <= 1 ? 0.5 : i / (n - 1);
    return [Math.round(160 + t * (SCREEN_W - 420)), Math.round(SCREEN_H - 260 - t * (SCREEN_H - 420) + Math.sin(t * 6) * 40)];
  }

  function render() {
    const P = cb.proj, n = P.scenarios.length;
    if (cb.sel >= n) cb.sel = Math.max(0, n - 1);
    const items = P.scenarios.map((s, i) => `
      <li class="camp-item${i === cb.sel ? ' active' : ''}" data-i="${i}">
        <span class="camp-num">${i + 1}</span><span class="camp-label">${esc(s.label || s.source)}</span>
        <span class="camp-btns"><button type="button" data-up="${i}" ${i === 0 ? 'disabled' : ''} title="Earlier">&#9650;</button>
        <button type="button" data-down="${i}" ${i === n - 1 ? 'disabled' : ''} title="Later">&#9660;</button>
        <button type="button" data-del="${i}" title="Take out">&#10005;</button></span></li>`).join('');
    const avail = cb.scenarios.filter(f => /\.(aoe2scenario|scx2|scx)$/i.test(f));
    const cur = P.scenarios[cb.sel];
    const markers = P.scenarios.map((s, i) => {
      const [x, y] = s.x == null ? defaultPos(i, n) : [s.x, s.y];
      return `<div class="camp-marker${i === cb.sel ? ' active' : ''}" data-m="${i}" style="left:${(x + FLAG_DX) / SCREEN_W * 100}%;top:${(y + FLAG_DY) / SCREEN_H * 100}%">
        <span class="camp-flag"><b>${i + 1}</b></span><span class="camp-mlabel">${esc(s.label || s.source)}</span></div>`;
    }).join('');
    cb.root.innerHTML = `
      <header class="scne-top">
        <button type="button" class="scne-back" data-x="close">&#8592; Scenarios</button>
        <div class="scne-title"><span class="scne-name">${esc(P.name)}${cb.isNew ? ' (not saved yet)' : ''}</span><span class="scne-dirty" style="visibility:${cb.dirty ? 'visible' : 'hidden'}">&#9679;</span></div>
        <span class="scne-space"></span>
        <button type="button" class="btn btn-save btn-sm" data-x="save" title="Ctrl+S">Save campaign</button>
      </header>
      <div class="scne-body">
        <aside class="scne-panel camp-panel">
          <section class="scne-sec"><h3 class="scne-sec-title">Campaign</h3>
            <label class="form-group"><span class="form-label">Name in the game</span><input class="form-input" data-pname value="${esc(P.name)}" maxlength="200"></label>
            <p class="field-help">File: <code>campaigns/${esc(cb.stem)}.aoe2campaign</code></p></section>
          <section class="scne-sec"><h3 class="scne-sec-title">Scenarios<span class="scne-sec-meta">${n}</span></h3>
            <ol class="camp-items">${items || '<li class="scnt-empty">Add the mod\'s scenarios in the order they are played.</li>'}</ol>
            <div class="camp-add"><select class="form-select" data-add><option value="">+ Add a scenario...</option>${avail.map(f => `<option>${esc(f)}</option>`).join('')}</select></div>
            ${avail.length ? '' : '<p class="field-help is-warn">This mod has no scenarios yet: make them on the Scenarios page first.</p>'}</section>
          ${cur ? `<section class="scne-sec"><h3 class="scne-sec-title">Chapter ${cb.sel + 1}</h3>
            <label class="form-group"><span class="form-label">Name on the map</span><input class="form-input" data-f="label" value="${esc(cur.label || '')}" maxlength="120"></label>
            <label class="form-group"><span class="form-label">Text when the mouse is over it</span><textarea class="form-input scne-text" rows="2" data-f="rollover">${esc(cur.rollover || '')}</textarea></label>
            <label class="form-group"><span class="form-label">Briefing (the scroll before it starts)</span><textarea class="form-input scne-text" rows="6" data-f="briefing" placeholder="Empty: the scenario's own instructions">${esc(cur.briefing || '')}</textarea></label>
            <p class="field-help">From <code>scenarios/${esc(cur.source)}</code>. The briefing changes the campaign's copy only.</p></section>` : ''}
          <section class="scne-sec"><h3 class="scne-sec-title">Map screen</h3>
            <p class="field-help">Drag the flags to place the chapters on the game's parchment map (a 1366 x 768 screen). Untouched flags keep the game's own places.</p></section>
          <p class="field-help">In the game: Single Player &gt; Campaign Menu &gt; Community Campaigns (the mod must be on). Winning a chapter opens the next one.</p>
        </aside>
        <section class="scne-stage camp-stage">
          <div class="camp-screen">
            <div class="camp-screen-title">${esc(P.name)}</div>${markers}</div>
        </section>
      </div>`;
    wire();
  }

  function setDirty() { cb.dirty = true; const d = cb.root.querySelector('.scne-dirty'); if (d) d.style.visibility = 'visible'; }

  function wire() {
    const R = cb.root, P = cb.proj;
    R.querySelector('[data-x="close"]').addEventListener('click', () => close(false));
    R.querySelector('[data-x="save"]').addEventListener('click', save);
    R.querySelector('[data-pname]').addEventListener('input', (e) => { P.name = e.target.value; setDirty(); R.querySelector('.camp-screen-title').textContent = P.name; });
    R.querySelectorAll('.camp-item').forEach(li => li.addEventListener('click', (e) => { if (e.target.closest('button')) return; cb.sel = Number(li.dataset.i); render(); }));
    const swap = (a, b) => { [P.scenarios[a], P.scenarios[b]] = [P.scenarios[b], P.scenarios[a]]; cb.sel = b; setDirty(); render(); };
    R.querySelectorAll('[data-up]').forEach(b => b.addEventListener('click', () => swap(Number(b.dataset.up), Number(b.dataset.up) - 1)));
    R.querySelectorAll('[data-down]').forEach(b => b.addEventListener('click', () => swap(Number(b.dataset.down), Number(b.dataset.down) + 1)));
    R.querySelectorAll('[data-del]').forEach(b => b.addEventListener('click', () => { P.scenarios.splice(Number(b.dataset.del), 1); setDirty(); render(); }));
    R.querySelector('[data-add]').addEventListener('change', (e) => {
      const f = e.target.value; if (!f) return;
      P.scenarios.push({ source: f, label: f.replace(/\.[^.]+$/, ''), rollover: '', briefing: '', x: null, y: null });
      cb.sel = P.scenarios.length - 1; setDirty(); render();
    });
    R.querySelectorAll('[data-f]').forEach(el => el.addEventListener('input', () => {
      P.scenarios[cb.sel][el.dataset.f] = el.value; setDirty();
      if (el.dataset.f === 'label') {
        const li = R.querySelector(`.camp-item[data-i="${cb.sel}"] .camp-label`); if (li) li.textContent = el.value;
        const ml = R.querySelector(`.camp-marker[data-m="${cb.sel}"] .camp-mlabel`); if (ml) ml.textContent = el.value;
      }
    }));
    // dragging flags on the map screen
    const screen = R.querySelector('.camp-screen');
    R.querySelectorAll('.camp-marker').forEach(m => m.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      const i = Number(m.dataset.m), rect = screen.getBoundingClientRect();
      try { m.setPointerCapture(e.pointerId); } catch (err) { /* synthetic events */ }
      const move = (ev) => {
        const fx = Math.round(Math.min(1, Math.max(0, (ev.clientX - rect.left) / rect.width)) * SCREEN_W);
        const fy = Math.round(Math.min(1, Math.max(0, (ev.clientY - rect.top) / rect.height)) * SCREEN_H);
        P.scenarios[i].x = Math.max(0, fx - FLAG_DX); P.scenarios[i].y = Math.max(0, fy - FLAG_DY);
        m.style.left = (fx / SCREEN_W * 100) + '%'; m.style.top = (fy / SCREEN_H * 100) + '%';
        setDirty();
      };
      const up = () => { m.removeEventListener('pointermove', move); m.removeEventListener('pointerup', up); cb.sel = i; render(); };
      m.addEventListener('pointermove', move); m.addEventListener('pointerup', up);
    }));
    if (!cb.keys) {
      cb.keys = (e) => {
        if (!cb) return;
        if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') { e.preventDefault(); e.stopPropagation(); save(); }
        else if (e.ctrlKey || e.metaKey || e.altKey) e.stopPropagation();
      };
      window.addEventListener('keydown', cb.keys, true);
    }
  }

  // ------------------------------------------------------------------ save: project, campaign file, map screen
  async function save() {
    const P = cb.proj;
    if (!P.scenarios.length) { S.showToast('Add at least one scenario first (the game refuses an empty campaign)', 'error'); return; }
    try {
      const entries = [];
      for (const s of P.scenarios) {
        const res = await S.api(`/api/scenario-file?folder=${encodeURIComponent(folder())}&name=${encodeURIComponent(s.source)}`);
        let data = new Uint8Array(await res.arrayBuffer());
        const brief = s.briefing && s.briefing.trim();
        const label = (s.label || '').trim();
        if (brief || label) {
          const scn = await F.readFile(data);
          if (brief) { scn.body.instructions = F.bytes(s.briefing.replace(/\r?\n/g, '\r\n')); scn.body.msgStrIds[0] = -2; }
          if (label) scn.body.origFilename = F.bytes(label + '.scx', false);   // title on the briefing scroll
          data = await F.writeFile(scn);
        }
        entries.push({ name: s.source, file: s.source, data });
      }
      // The scenarios' own package list; a game-made scenario says [0, 1] (base game), DLC ones more.
      const deps = [0, 1];
      const camp = F.writeCampaign({ deps, name: P.name, entries });
      await S.api(q(cb.stem + '.aoe2campaign'), { method: 'PUT', body: camp });
      // the game's map-screen file: positions are only written when one was placed by hand or a picture
      // was chosen; otherwise the game draws its own map (and no .json is needed)
      const custom = P.scenarios.some(s => s.x != null || (s.label && s.label !== s.source.replace(/\.[^.]+$/, '')) || s.rollover);
      if (custom) {
        const screen = {
          ButtonPlacementInfo: P.scenarios.map((s, i) => {
            const [x, y] = s.x == null ? defaultPos(i, P.scenarios.length) : [s.x, s.y];
            return { ScenarioName: s.label || s.source, x, y, RolloverDetails: s.rollover || '' };
          }),
        };
        await S.api(q(cb.stem + '.json'), { method: 'PUT', body: new TextEncoder().encode(JSON.stringify(screen, null, 2)) });
      }
      await S.api(q(cb.stem + '.wlcamp'), { method: 'PUT', body: new TextEncoder().encode(JSON.stringify(P, null, 2) + '\n') });
      cb.dirty = false; cb.isNew = false;
      render();
      S.showToast(`Saved campaigns/${cb.stem}.aoe2campaign (${P.scenarios.length} chapter${P.scenarios.length === 1 ? '' : 's'})`, 'success');
    } catch (e) {
      S.showToast('Could not save the campaign: ' + e.message, 'error', 8000);
    }
  }

  function close(force) {
    if (!cb) return;
    if (cb.dirty && !force) { S.showConfirm('Unsaved changes', 'Close the campaign without saving?', 'Close without saving', () => close(true)); return; }
    window.removeEventListener('keydown', cb.keys, true);
    cb.root.remove(); document.body.classList.remove('scne-open'); cb = null;
    if (window.ScScenarios && ScScenarios.reload) ScScenarios.reload();
  }

  window.ScnCampaign = { renderInto, open, create: createDialog, isOpen: () => !!cb, _state: () => cb, save };
})();
