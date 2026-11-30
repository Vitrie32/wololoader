/**
 * Scriptorium 0.7.5: the Scenarios page of a mod (sections.js draws the frame and calls render).
 *
 * A mod ships scenarios in <mod>/scenarios/<name>.aoe2scenario (.scx .scx2 .scn); while the mod
 * is on, the game lists them under Standard Game > Scenario and in the Map Editor (src/scenarios.c,
 * MODDING.md "Scenarios"). Players make them in the game's Scenario Editor, which saves into
 * <game>/resources/_common/scenario; this page copies such a file into the mod (the game's file
 * stays where it is), renames and removes them (removed files go to <mod>/.trash), starts a test
 * match of one (autostart "scenario") and writes a Lua objectives script for one.
 * Server: GET /api/scenarios, POST /api/scenarios/import|rename|remove (API.md).
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  if (!S) return;
  const esc = S.escapeHtml;
  const EXT_RE = /\.(aoe2scenario|scx2|scx|scn)$/i;
  const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9 ._\-()',!+]*$/;   // same rule as api.c scenario_name_ok

  const st = { folder: null, list: null, loading: false, error: '' };

  function folder() { return S.state.currentModFolder; }
  const stem = (name) => name.replace(EXT_RE, '');
  const ext = (name) => (EXT_RE.exec(name) || ['.aoe2scenario'])[0];

  function fmtSize(n) {
    if (!n) return '0 KB';
    if (n < 1024 * 1024) return Math.max(1, Math.round(n / 1024)) + ' KB';
    return (n / 1048576).toFixed(1) + ' MB';
  }
  function fmtDate(sec) {
    if (!sec) return '';
    return new Date(sec * 1000).toLocaleString(undefined, { year: 'numeric', month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit' });
  }

  async function fetchList(withGame) {
    return S.api(`/api/scenarios?folder=${encodeURIComponent(folder())}${withGame ? '&game=1' : ''}`);
  }

  async function reloadAll() {
    st.list = null;
    if (window.ModSections) await window.ModSections.reload();   // counts, then this page again
  }

  // Scenario names of the open mod without extension (node editor picker, Test in game).
  function names() {
    const tree = window.ModSections ? window.ModSections.tree() : [];
    return tree.filter(f => /^scenarios\/[^/]+$/i.test(f.path) && EXT_RE.test(f.path))
      .map(f => f.path.slice('scenarios/'.length));
  }

  const HOWTO = `
    <details class="sc-section scen-howto" data-pref-key="scen-howto" open>
      <summary class="sc-section-summary">
        <svg class="sc-chev" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polyline points="6 3 11 8 6 13"/></svg>
        <span class="sc-section-title">How to make a scenario</span>
        <span class="sc-section-meta">3 steps</span>
      </summary>
      <div class="sc-section-body">
        <ol class="scen-steps">
          <li><b>Make it in the game.</b> Main menu &gt; Map Editor &gt; Create Scenario: paint the map, place units, set players, victory and triggers. Save it; the game keeps it in its own scenario folder.</li>
          <li><b>Import it here.</b> <i>Import from the game</i> copies the file into this mod's <code>scenarios</code> folder. The game's copy stays where it is (if both exist, the game's copy is the one that loads, so delete it in the game once you are done editing).</li>
          <li><b>Play and script it.</b> While the mod is on, the scenario is in Standard Game &gt; Scenario. <i>Test in game</i> starts it straight away; <i>Objectives script</i> writes a Lua starter for goals, counters, victory and defeat.</li>
        </ol>
        <p class="list-note">The file name is what players see and what scripts test: make it unique, for example start it with your mod's name.</p>
      </div>
    </details>`;

  function render(body) {
    if (st.folder !== folder()) { st.folder = folder(); st.list = null; }
    if (!st.list) {
      body.innerHTML = HOWTO + '<p class="basic-editor-loading">Reading the scenarios folder...</p>';
      if (!st.loading) {
        st.loading = true;
        fetchList(false).then(r => { st.list = r.mod || []; st.error = ''; })
          .catch(e => { st.list = []; st.error = e.message; })
          .finally(() => {
            st.loading = false;
            if (window.ModSections && window.ModSections.current() === 'scenarios') window.ModSections.refresh();
          });
      }
      return;
    }
    const list = st.list.slice().sort((a, b) => a.name.localeCompare(b.name));
    const rows = list.map(f => `
      <div class="list-row scen-row">
        <div class="list-glyph scen-glyph" aria-hidden="true">
          <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M4 5c3-2 6 2 8 0s5-2 8 0v14c-3-2-6 2-8 0s-5-2-8 0z"/><path d="M12 5v14"/></svg>
        </div>
        <div class="list-main">
          <div class="list-title">${esc(stem(f.name))}</div>
          <div class="list-sub mono">scenarios/${esc(f.name)} &middot; ${esc(fmtSize(f.size))}${f.modified ? ' &middot; ' + esc(fmtDate(f.modified)) : ''}</div>
        </div>
        <div class="row-actions">
          ${/\.(aoe2scenario|scx2|scx)$/i.test(f.name) ? `<button type="button" class="btn btn-save btn-sm" data-act="scen" data-op="edit" data-name="${esc(f.name)}" title="Open in the scenario editor">Edit</button>` : ''}
          <button type="button" class="btn btn-wood btn-sm" data-act="scen" data-op="test" data-name="${esc(f.name)}" title="Start the game straight into this scenario">&#9654; Test in game</button>
          <button type="button" class="btn btn-wood btn-sm" data-act="scen" data-op="script" data-name="${esc(f.name)}" title="Write a Lua starter with objectives for this scenario">Objectives script</button>
          <div class="sc-more-wrap">
            <button type="button" class="btn btn-ghost btn-sm" data-more-toggle aria-haspopup="true" aria-expanded="false" title="More actions">&#8943;</button>
            <div class="sc-more-menu" hidden>
              <button type="button" class="sc-more-item" data-act="scen" data-op="rename" data-name="${esc(f.name)}">Rename...</button>
              <div class="sc-more-sep"></div>
              <button type="button" class="sc-more-item danger" data-act="scen" data-op="remove" data-name="${esc(f.name)}">Remove...</button>
            </div>
          </div>
        </div>
      </div>`).join('');
    body.innerHTML = (st.error ? `<p class="field-help is-error">Could not read the scenarios folder: ${esc(st.error)}</p>` : '') +
      (list.length ? HOWTO.replace(' open>', '>') : HOWTO) +
      (list.length
        ? `<div class="list-head"><span>${list.length} scenario${list.length === 1 ? '' : 's'} in <code>scenarios/</code></span></div><div class="list">${rows}</div>`
        : `<div class="empty-card">
             <h3 class="empty-card-title">No scenarios yet</h3>
             <p class="empty-card-text">Make a new one here, or import one you saved in the game's Scenario Editor.</p>
             <div class="empty-card-actions">
               <button type="button" class="btn btn-save btn-sm" data-act="scen" data-op="new">New scenario</button>
               <button type="button" class="btn btn-save btn-sm" data-act="scen" data-op="import">Import from the game</button>
               <button type="button" class="btn btn-wood btn-sm" data-act="scen" data-op="folder">Open folder</button>
             </div>
           </div>`);
    // campaigns of this mod (scncampaign.js), under the scenarios
    body.insertAdjacentHTML('beforeend', '<div class="camp-block"></div>');
    if (window.ScnCampaign) window.ScnCampaign.renderInto(body.querySelector('.camp-block'));
    if (S.wireDisclosures) S.wireDisclosures(body);
  }

  function headerActions() {
    return '<button type="button" class="btn btn-save btn-sm" data-act="scen" data-op="new">New scenario</button>' +
      '<button type="button" class="btn btn-wood btn-sm" data-act="scen" data-op="import">Import from the game</button>' +
      '<button type="button" class="btn btn-wood btn-sm" data-act="scen" data-op="folder">Open folder</button>';
  }

  // ------------------------------------------------------------------ dialogs
  function dialog(title, bodyHtml, buttons, onOpen, width) {
    const modal = document.getElementById('modal-container');
    modal.innerHTML = `
      <div class="modal-dialog dialog-${width || 'md'}" role="dialog" aria-modal="true" aria-label="${esc(title)}">
        <div class="modal-header"><h4 class="modal-title">${esc(title)}</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body">${bodyHtml}</div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          ${buttons.map((b, i) => `<button type="button" class="btn btn-sm ${b.primary ? 'btn-gold' : 'btn-secondary'}" data-i="${i}">${esc(b.label)}</button>`).join('')}
        </div>
      </div>`;
    modal.style.display = 'flex';
    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = close;
    modal.querySelectorAll('[data-i]').forEach(btn => {
      btn.onclick = async () => {
        const b = buttons[Number(btn.dataset.i)];
        const keep = b.run ? await b.run(modal, close) : false;
        if (!keep) close();
      };
    });
    if (onOpen) onOpen(modal, close);
    return close;
  }

  async function importDialog() {
    let data;
    try { data = await fetchList(true); } catch (e) { S.showToast('Could not read the scenario folders: ' + e.message, 'error'); return; }
    const mine = new Set((data.mod || []).map(f => f.name.toLowerCase()));
    const game = (data.game || []).slice().sort((a, b) => (b.modified || 0) - (a.modified || 0));
    let picked = null;
    const rowsHtml = (q) => {
      const shown = game.filter(f => !q || f.name.toLowerCase().includes(q));
      if (!shown.length) return `<p class="scen-pick-empty">${game.length ? 'No scenario matches.' : 'The game\'s scenario folder has no scenarios yet. Save one in Map Editor > Create Scenario first.'}</p>`;
      return shown.map(f => `
        <label class="scen-pick${picked === f.name ? ' sel' : ''}">
          <input type="radio" name="scen-pick" value="${esc(f.name)}"${picked === f.name ? ' checked' : ''}>
          <span class="scen-pick-main"><b>${esc(stem(f.name))}</b><span>${esc(f.name)} &middot; ${esc(fmtSize(f.size))} &middot; ${esc(fmtDate(f.modified))}</span></span>
          ${mine.has(f.name.toLowerCase()) ? '<span class="pill muted">in this mod</span>' : ''}
        </label>`).join('');
    };
    dialog('Import a scenario from the game', `
      <p class="dialog-lead">Scenarios saved by the game's Scenario Editor (<code>resources/_common/scenario</code>). The chosen file is <b>copied</b> into this mod's <code>scenarios</code> folder; the game's file is not changed. Newest first.</p>
      <input type="text" class="form-input scen-search" placeholder="Search by name..." autocomplete="off" spellcheck="false">
      <div class="scen-pick-list">${rowsHtml('')}</div>
      <p class="field-help">Only names with English letters, digits, spaces and . _ - ( ) ' , ! + are listed (other names cannot be passed on safely). Rename the file in the game folder if yours is missing.</p>`,
      [
        { label: 'Cancel' },
        { label: 'Import', primary: true, run: async (modal) => {
          if (!picked) { S.showToast('Pick a scenario first.', 'error'); return true; }
          const send = (overwrite) => S.api('/api/scenarios/import', { method: 'POST', body: { folder: folder(), name: picked, overwrite } });
          try {
            await send(false);
          } catch (e) {
            if (!/already has/.test(e.message)) { S.showToast('Import failed: ' + e.message, 'error', 6000); return true; }
            if (!window.confirm(`This mod already has "${picked}". Replace it with the game's copy?`)) return true;
            try { await send(true); } catch (e2) { S.showToast('Import failed: ' + e2.message, 'error', 6000); return true; }
          }
          S.showToast(`Imported "${stem(picked)}" into scenarios/`, 'success');
          await reloadAll();
          return false;
        } }
      ],
      (modal) => {
        const list = modal.querySelector('.scen-pick-list');
        const search = modal.querySelector('.scen-search');
        const bind = () => list.querySelectorAll('input[name="scen-pick"]').forEach(r => r.addEventListener('change', () => {
          picked = r.value;
          list.querySelectorAll('.scen-pick').forEach(l => l.classList.toggle('sel', l.contains(r)));
        }));
        search.addEventListener('input', () => { list.innerHTML = rowsHtml(search.value.trim().toLowerCase()); bind(); });
        bind();
        search.focus();
      }, 'lg');
  }

  function renameDialog(name) {
    dialog('Rename scenario', `
      <div class="form-group">
        <label for="scen-new-name">New name</label>
        <input type="text" id="scen-new-name" class="form-input" maxlength="100" value="${esc(stem(name))}" autocomplete="off" spellcheck="false">
        <p class="field-help" id="scen-name-help">Players see this name in the game. Scripts that test the old name (Game.IsScenario, "When scenario X starts") need the new one too.</p>
      </div>`,
      [
        { label: 'Cancel' },
        { label: 'Rename', primary: true, run: async (modal) => {
          const v = modal.querySelector('#scen-new-name').value.trim();
          const help = modal.querySelector('#scen-name-help');
          if (!NAME_RE.test(v) || v.includes('..')) {
            help.className = 'field-help is-error';
            help.textContent = 'Use English letters, digits, spaces and . _ - ( ) \' , ! + (start with a letter or digit).';
            return true;
          }
          try {
            await S.api('/api/scenarios/rename', { method: 'POST', body: { folder: folder(), from: name, to: v + ext(name) } });
          } catch (e) { help.className = 'field-help is-error'; help.textContent = e.message; return true; }
          S.showToast('Scenario renamed', 'success');
          await reloadAll();
          return false;
        } }
      ], (modal) => modal.querySelector('#scen-new-name').select());
  }

  function removeScenario(name) {
    S.showConfirm('Remove scenario', `Remove "${stem(name)}" from this mod? The file is moved to the mod's .trash folder (not deleted), so you can bring it back from there.`, 'Remove', async () => {
      try {
        await S.api('/api/scenarios/remove', { method: 'POST', body: { folder: folder(), name } });
        S.showToast('Moved to .trash', 'success');
        await reloadAll();
      } catch (e) { S.showToast('Could not remove it: ' + e.message, 'error'); }
    });
  }

  // ------------------------------------------------------------------ objectives script
  function slug(name) {
    return stem(name).toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 40) || 'scenario';
  }

  function objectivesLua(name) {
    const n = stem(name).replace(/\\/g, '\\\\').replace(/"/g, '\\"');
    return `-- Objectives for the scenario "${n}" (MODDING.md, "Scenarios").
-- Scripts run in every game: everything here only acts while that scenario is played.
-- Handlers are registered once, here; Game.OnScenario only starts the objectives of a match.
-- Change the goals below, then Test in game (Scenarios page).

local SCENARIO = "${n}"
local VILLAGER_GOAL = 15          -- step 1: grow to this many villagers
local HOLD_SECONDS = 5 * 60       -- step 3: hold out this long

local active, step, hold_until, counter = false, 0, 0, nil

local function objective(text)
    UI.Message(text)
    Sound.Play("Objective")
end

Game.OnStart(function()
    active = false
    if counter then counter:Destroy(); counter = nil end
end)

Game.OnScenario(SCENARIO, function()
    active, step = true, 1
    counter = UI:CreateCounter("")
    objective("Grow your village to " .. VILLAGER_GOAL .. " villagers.")
end)

Game.OnSecond(function()
    if not active then return end
    local me = Game.Player(1)
    if not me then return end
    if step == 1 then
        local n = #me:Units("Villager")
        counter:SetText("Villagers: " .. n .. " / " .. VILLAGER_GOAL)
        if n >= VILLAGER_GOAL then
            step = 2
            objective("Well done. Now advance to the Feudal Age.")
        end
    elseif step == 2 then
        counter:SetText("Advance to the Feudal Age")
        if me.Age >= 1 then
            step, hold_until = 3, Game.Time + HOLD_SECONDS
            objective("Hold out for " .. (HOLD_SECONDS // 60) .. " minutes!")
        end
    elseif step == 3 then
        local left = math.max(0, math.floor(hold_until - Game.Time))
        counter:SetText(string.format("Hold out: %d:%02d", left // 60, left % 60))
        if left <= 0 then
            active = false
            counter:SetText("Victory!")
            me:Win()
        end
    end
end)
`;
  }

  async function writeScript(name) {
    const mod = `scenarios.${slug(name)}`;
    const path = `scripts/scenarios/${slug(name)}.lua`;
    const tree = window.ModSections ? window.ModSections.tree().map(f => f.path) : [];
    const put = (p, text) => S.api(`/api/file?folder=${encodeURIComponent(folder())}&path=${encodeURIComponent(p)}`, { method: 'PUT', body: new TextEncoder().encode(text) });
    try {
      if (!tree.includes(path)) await put(path, objectivesLua(name));
      if (!tree.includes('scripts/main.lua')) {
        await put('scripts/main.lua', `-- scripts/main.lua: runs once when the game starts (MODDING.md, section 14).\n-- The objectives of the scenario "${stem(name)}":\nrequire("${mod}")\n`);
        await window.ModSections.reload();
      } else {
        await window.ModSections.reload();
        window.ModSections.act('lua-add-require', { name: mod });
      }
      setTimeout(() => window.ModSections.openCode(path), 250);
      S.showToast(tree.includes(path) ? `Opened ${path}` : `Wrote ${path}: change the goals, then test`, 'success', 5000);
    } catch (e) {
      S.showToast('Could not write the script: ' + e.message, 'error');
    }
  }

  // ------------------------------------------------------------------ actions
  function act(op, ds) {
    const name = ds && ds.name;
    if (op === 'new' && window.ScnEditor) window.ScnEditor.create();
    else if (op === 'edit' && name && window.ScnEditor) window.ScnEditor.open(name);
    else if (op === 'import') importDialog();
    else if (op === 'folder') {
      S.api('/api/open-folder', { method: 'POST', body: { folder: folder() } })
        .catch(e => S.showToast('Could not open the folder: ' + e.message, 'error'));
    } else if (op === 'rename' && name) renameDialog(name);
    else if (op === 'remove' && name) removeScenario(name);
    else if (op === 'script' && name) writeScript(name);
    else if (op === 'test' && name && window.ScStudio) window.ScStudio.openTestDialog({ scenario: name });
  }

  S.onModLoaded(() => { st.list = null; st.folder = null; });

  window.ScScenarios = { render, headerActions, act, names, importDialog, stem, reload: reloadAll };
})();
