/**
 * Scriptorium 0.7.5: the guided parts of the editor.
 *
 *   Overview page   the first page of a mod: details (name, version, author, description) with
 *                   inline checks, a live preview of the card the in-game Mods screen shows, what
 *                   the mod holds (with Add buttons), and the four steps Save / Check / Test in
 *                   game / Share.
 *   startKind       the first piece of a new mod, picked in the New mod wizard (app.js).
 *   Test in game    a dialog that starts the game into a match with this mod: any civ (the mod's
 *                   or the game's) and, for game mode mods, the mode (POST /api/testit game_mode).
 *   Undo / redo     a history of mod.json and civs/ states (Ctrl+Z, Ctrl+Y); typing is merged into
 *                   one step. Lua code and visual scripts keep their own undo.
 *   Find (Ctrl+K)   a command palette: pages, actions, mods, scripts.
 *   Shortcuts (?)   the list of keyboard shortcuts.
 *
 * Uses only the app.js bridge (window.Scriptorium), window.ModSections and window.BasicWorkspace.
 * Vanilla ES2020, no dependencies.
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  if (!S) return;
  const esc = S.escapeHtml;
  const $ = (id) => document.getElementById(id);
  const isMac = /Mac|iPhone|iPad/.test(navigator.platform || '');
  const MOD_KEY = isMac ? 'Cmd' : 'Ctrl';

  function modData() { return S.state.currentModData; }
  function mod() { return modData() ? modData().mod : null; }
  function sections() { return window.ModSections; }
  function go(id) { if (sections()) sections().show(id); }
  function act(name, dataset) { return sections() ? sections().act(name, dataset) : false; }
  function treeFiles() { return sections() && sections().tree ? sections().tree() : []; }
  function payloadJson() {
    const d = modData();
    if (!d) return '';
    return JSON.stringify({ mod: d.mod, civs: d.civs, deleted_civs: d.deleted_civs || [] });
  }

  // ==========================================================================
  // Mod files (the /api/file endpoint, as sections.js uses it)
  // ==========================================================================
  function fileUrl(path) {
    return `/api/file?folder=${encodeURIComponent(S.state.currentModFolder)}&path=${encodeURIComponent(path)}`;
  }
  async function writeText(path, text) {
    await S.api(fileUrl(path), { method: 'PUT', body: new TextEncoder().encode(text) });
  }

  // ==========================================================================
  // Starting pieces (New mod wizard, Overview "Add" buttons)
  // ==========================================================================
  // Building buttons: Game.AddCommand (MODDING.md "Building command buttons"). Button 4 of the
  // Town Center is always free; icon 32 is a frame of the game's command icon sheet 50721.slp.
  const BUTTONS_LUA = `-- Building buttons (MODDING.md, "Building command buttons").
-- Game.AddCommand puts a button on a building; Game.OnCommand runs when a player presses it.
-- building: 109 = Town Center, 84 = Market, 12 = Barracks ... (any building id)
-- button:   1..15 on the 3 x 5 grid (4 is always free on the Town Center)
-- icon:     a frame of the game's command icons (32), or "name" for icons/commands/name.png

Game.AddCommand({
    building = 109,
    button = 4,
    icon = 32,
    name = "Feast",
    text = "Feast",
    help = "Spend 100 food to get 50 gold.",
})

-- The button is greyed out while this returns false.
Game.CommandCondition("Feast", function(building)
    return building.Owner.Food >= 100
end)

Game.OnCommand("Feast", function(building)
    building.Owner:AddFood(-100)
    building.Owner:AddGold(50)
end)
`;

  async function addBuildingButtons() {
    if (!modData()) return;
    const files = treeFiles().map(f => f.path);
    try {
      if (!files.includes('scripts/main.lua')) {
        await writeText('scripts/main.lua', BUTTONS_LUA);
        await sections().reload();
        sections().openCode('scripts/main.lua');
      } else {
        if (!files.includes('scripts/buttons.lua')) {
          await writeText('scripts/buttons.lua', BUTTONS_LUA);
          await sections().reload();
        }
        // main.lua loads the module; addRequireToMain says so when it is already there
        act('lua-add-require', { name: 'buttons' });
        setTimeout(() => sections().openCode('scripts/buttons.lua'), 300);
      }
      S.showToast('Example button added to the Town Center. Change it, then Test in game.', 'success', 5000);
    } catch (err) {
      S.showToast('Could not write the script: ' + err.message, 'error');
    }
  }

  function addCivilization() {
    go('civs');
    if (window.BasicWorkspace && BasicWorkspace.promptNewElement) BasicWorkspace.promptNewElement('civilization');
    else if (window.BasicWorkspace) BasicWorkspace.newElement();
  }

  async function startKind(kind) {
    // the mod was just opened: its pages are drawn once its file list is read
    if (sections() && sections().whenLoaded) {
      try { await sections().whenLoaded(); } catch (_) { /* the page shows the error */ }
    }
    switch (kind) {
      case 'civ': addCivilization(); break;
      case 'game_mode':
        go('game_modes');
        S.showToast('Start from a ready-made mode below, or press Add game mode.', 'info', 5000);
        break;
      case 'buttons': addBuildingButtons(); break;
      case 'script': go('scripts'); act('visual-new'); break;
      case 'resource': go('resources'); act('res-add'); break;
      case 'scenario': go('scenarios'); act('scen', { op: 'import' }); break;
      case 'taunts': go('taunts'); act('taunt-add'); break;
      case 'files': go('files'); break;
      default: go('overview');
    }
  }

  // ==========================================================================
  // Overview page
  // ==========================================================================
  const ICONS = {
    civs: '<path d="M6 4h12v7c0 5-3 8-6 9-3-1-6-4-6-9z"/><path d="M9 9h6M12 6v9"/>',
    game_modes: '<path d="M5 21V4"/><path d="M5 4h12l-2.5 4.5L17 13H5"/>',
    buttons: '<rect x="4" y="4" width="7" height="7" rx="1"/><rect x="13" y="4" width="7" height="7" rx="1"/><rect x="4" y="13" width="7" height="7" rx="1"/><path d="M16.5 14v5M14 16.5h5"/>',
    scripts: '<path d="M8 7l-5 5 5 5M16 7l5 5-5 5M14 4l-4 16"/>',
    resources: '<path d="M12 2l8 7-8 13-8-13z"/><path d="M4 9h16"/>',
    scenarios: '<path d="M4 5c3-2 6 2 8 0s5-2 8 0v14c-3-2-6 2-8 0s-5-2-8 0z"/><path d="M12 5v14"/>',
    settings: '<path d="M4 6h4M13 6h7M4 12h10M19 12h1M4 18h2M11 18h9"/><circle cx="10.5" cy="6" r="2.5"/><circle cx="16.5" cy="12" r="2.5"/><circle cx="8.5" cy="18" r="2.5"/>',
    taunts: '<path d="M11 5L6 9H3v6h3l5 4z"/><path d="M15.5 8.5a5 5 0 010 7"/>',
    sprites: '<rect x="3" y="3" width="18" height="18" rx="3"/><circle cx="9" cy="9" r="2"/><path d="M21 15l-5-5-9 9"/>',
    files: '<path d="M4 7a2 2 0 012-2h4l2 2h6a2 2 0 012 2v8a2 2 0 01-2 2H6a2 2 0 01-2-2z"/>'
  };
  const svg = (inner, cls) => `<svg class="${cls || 'ov-ico'}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${inner}</svg>`;

  function counts() {
    const out = {};
    const secs = sections() ? sections().sections() : [];
    secs.forEach(s => { out[s.id] = s.count; });
    const files = treeFiles();
    // building buttons: scripts/buttons.lua (made here) or Game.AddCommand calls in main.lua
    const main = sections() && sections().mainText ? sections().mainText() || '' : '';
    out.buttons = (files.some(f => f.path === 'scripts/buttons.lua') ? 1 : 0) + ((main.match(/Game\.AddCommand\s*\(/g) || []).length);
    return out;
  }

  // The kinds of content, in the order a new modder meets them.
  const PARTS = [
    { id: 'civs', title: 'Civilizations', help: 'New civs or changes to the game\'s civs: bonuses, units, tech tree.', add: 'New civilization', run: addCivilization },
    { id: 'game_modes', title: 'Game modes', help: 'Entries in the lobby\'s Game Mode list, with rules in a script.', add: 'Add game mode', run: () => { go('game_modes'); act('mode-add'); } },
    { id: 'buttons', title: 'Building buttons', help: 'Buttons on buildings that run your Lua code (Game.AddCommand).', add: 'Add a button', run: addBuildingButtons,
      open: () => sections().openCode(treeFiles().some(f => f.path === 'scripts/buttons.lua') ? 'scripts/buttons.lua' : 'scripts/main.lua') },
    { id: 'scripts', title: 'Scripts', help: 'What happens during a game: visual scripts (nodes) and Lua.', add: 'New visual script', run: () => { go('scripts'); act('visual-new'); } },
    { id: 'scenarios', title: 'Scenarios', help: 'Maps with a story, made in the game\'s Scenario Editor, with Lua objectives.', add: 'Import a scenario', run: () => { go('scenarios'); act('scen', { op: 'import' }); } },
    { id: 'resources', title: 'Resources', help: 'New resources in the top bar, for costs, effects and scripts.', add: 'Add resource', run: () => { go('resources'); act('res-add'); } },
    { id: 'settings', title: 'Settings', help: 'Options players change on the in-game Mods screen.', add: 'Add setting', run: () => { go('settings'); act('setting-add'); } },
    { id: 'taunts', title: 'Taunts', help: 'Sounds that play when a player types their number in chat.', add: 'Add taunt', run: () => { go('taunts'); act('taunt-add'); } },
    { id: 'sprites', title: 'Sprites', help: 'Pictures of units and buildings (SLP): Sprite Studio makes unit graphics from PNG frames, sheets or GIFs.', add: 'Sprite Studio',
      run: () => { if (window.SpriteStudio) SpriteStudio.open(); else { go('sprites'); act('sprite-new'); } } },
    { id: 'files', title: 'Files', help: 'Every file of the mod: maps, AI, sounds, pictures, game file overrides.', add: 'Add file', run: () => { go('files'); act('file-add'); } }
  ];

  function detailProblems(m) {
    const p = {};
    if (!String(m.name || '').trim()) p.name = { level: 'error', text: 'A mod needs a name: the Mods screen shows it.' };
    else if (String(m.name).includes('&')) p.name = { level: 'warn', text: 'The game cannot show "&": write "and".' };
    const v = String(m.version || '').trim();
    if (!v) p.version = { level: 'warn', text: 'Add a version like 1.0: the Mod Hub and Mod Packs compare versions.' };
    else if (!/^\d+(\.\d+){0,3}$/.test(v)) p.version = { level: 'warn', text: 'Use numbers with dots, like 1.0 or 2.3.1, so updates are found.' };
    const d = String(m.description || '');
    if (!d.trim()) p.description = { level: 'warn', text: 'One or two sentences help players pick your mod.' };
    else if (d.includes('&')) p.description = { level: 'warn', text: 'The game cannot show "&": write "and" instead.' };
    else if (d.length > 400) p.description = { level: 'warn', text: `${d.length} characters: the Mods screen shows about 400.` };
    return p;
  }

  function contentChips() {
    const meta = S.state.mods.find(x => x.folder === S.state.currentModFolder) || {};
    const c = counts();
    const live = Object.assign({}, meta, {
      civs: Object.keys(modData().civs || {}),
      game_modes: c.game_modes || 0,
      resources: c.resources || 0,
      settings: c.settings || 0,
      has_scripts: treeFiles().some(f => f.path === 'scripts/main.lua'),
      has_taunts: (c.taunts || 0) > 0,
      has_files: treeFiles().some(f => /^resources\//i.test(f.path)),
      scenarios: c.scenarios || 0
    });
    return S.modKinds ? S.modKinds(live) : [];
  }

  function previewHtml() {
    const m = mod();
    const folder = S.state.currentModFolder;
    const meta = S.state.mods.find(x => x.folder === folder) || { folder, has_icon: false };
    const chips = contentChips();
    const enabled = m.enabled !== false;
    return `
      <div class="ingame-card">
        <div class="ingame-card-top">
          <div class="ingame-card-icon">${S.modIconHtml({ folder, name: m.name || folder, has_icon: meta.has_icon })}</div>
          <div>
            <div class="ingame-card-name">${esc(m.name || folder)}</div>
            <div class="ingame-card-meta">by ${esc(m.author || 'unknown')} &middot; version ${esc(m.version || '?')}</div>
          </div>
          <span class="seal ${enabled ? 'on' : 'off'}">${enabled ? 'On' : 'Off'}</span>
        </div>
        ${chips.length ? `<div class="ingame-card-chips">${chips.map(k => `<span class="kind-chip">${esc(k)}</span>`).join('')}</div>` : ''}
        <p class="ingame-card-desc${m.description ? '' : ' is-empty'}">${m.description ? esc(m.description) : 'No description yet.'}</p>
      </div>`;
  }

  function fieldHelp(problems, key, fallback) {
    const p = problems[key];
    if (!p) return `<p class="field-help" data-help="${key}">${fallback}</p>`;
    return `<p class="field-help is-${p.level}" data-help="${key}">${esc(p.text)}</p>`;
  }

  function checkState() {
    const r = S.state.lastCheck;
    if (!r || r.folder !== S.state.currentModFolder) return { cls: '', text: 'Not checked yet. Check builds the mod\'s civilizations into a test file and finds mistakes.' };
    const stale = r.state && r.state !== payloadJson();
    if (r.ok) {
      const what = r.civs ? `${r.civs} civilization${r.civs === 1 ? '' : 's'} built without errors` : 'mod.json and the civ files are fine';
      return { cls: stale ? 'is-stale' : 'is-ok', text: (stale ? 'Changed since the last check. ' : 'Passed: ') + what + '.' };
    }
    return { cls: 'is-error', text: (stale ? '(before your last changes) ' : '') + (r.error || 'The check failed.') };
  }

  function stepsHtml() {
    const dirty = S.state.isDirty;
    const chk = checkState();
    return `
      <ol class="ov-steps">
        <li class="ov-step ${dirty ? 'is-todo' : 'is-done'}" data-step="save">
          <span class="ov-step-num">1</span>
          <div class="ov-step-body">
            <div class="ov-step-title">Save</div>
            <p class="ov-step-text" data-role="save-text">${dirty ? 'You have unsaved changes.' : 'Everything is saved in the mod folder.'}</p>
          </div>
          <button type="button" class="btn btn-sm ${dirty ? 'btn-save' : 'btn-wood'}" data-ov="save"${dirty ? '' : ' disabled'}>Save <kbd class="kbd-hint">${MOD_KEY}+S</kbd></button>
        </li>
        <li class="ov-step ${chk.cls}" data-step="check">
          <span class="ov-step-num">2</span>
          <div class="ov-step-body">
            <div class="ov-step-title">Check</div>
            <p class="ov-step-text">${esc(chk.text)}</p>
          </div>
          <button type="button" class="btn btn-wood btn-sm" data-ov="check">Check</button>
        </li>
        <li class="ov-step" data-step="test">
          <span class="ov-step-num">3</span>
          <div class="ov-step-body">
            <div class="ov-step-title">Test in game</div>
            <p class="ov-step-text">Saves, switches the mod on and starts the game straight into a match. If the game is open, go back to its main menu.</p>
          </div>
          <button type="button" class="btn btn-wood btn-sm" data-ov="test">Test in game</button>
        </li>
        <li class="ov-step" data-step="share">
          <span class="ov-step-num">4</span>
          <div class="ov-step-body">
            <div class="ov-step-title">Share</div>
            <p class="ov-step-text">Your mod is the folder <code>mods/${esc(S.state.currentModFolder)}</code>: zip it and send it. Mods on the Mod Hub can be bundled into a Mod Pack code for friends.</p>
          </div>
          <div class="ov-step-actions">
            <button type="button" class="btn btn-wood btn-sm" data-ov="folder">Open folder</button>
            <button type="button" class="btn btn-ghost btn-sm" data-ov="packs">Mod Packs</button>
          </div>
        </li>
      </ol>`;
  }

  function partsHtml() {
    const c = counts();
    return PARTS.map(p => {
      const n = c[p.id] || 0;
      return `
        <div class="ov-part${n ? ' has-items' : ''}">
          <button type="button" class="ov-part-main" data-part-open="${p.id}" title="${n ? 'Open ' + esc(p.title) : esc(p.help)}">
            ${svg(ICONS[p.id] || ICONS.files)}
            <span class="ov-part-text">
              <span class="ov-part-title">${esc(p.title)} ${n ? `<span class="ov-part-count">${n}</span>` : ''}</span>
              <span class="ov-part-help">${esc(p.help)}</span>
            </span>
          </button>
          <button type="button" class="btn btn-ghost btn-xs ov-part-add" data-part-add="${p.id}">+ ${esc(p.add)}</button>
        </div>`;
    }).join('');
  }

  function renderOverview(body) {
    const m = mod();
    if (!m) return;
    const problems = detailProblems(m);
    body.innerHTML = `
      <div class="ov-grid">
        <div class="ov-col">
          <section class="ov-card">
            <header class="ov-card-head"><h3>Details</h3><span class="ov-card-note">mod.json</span></header>
            <div class="ov-details">
              <div class="ov-icon-cell">
                <button type="button" class="ov-icon" data-ov="icon" title="Change the mod's icon">
                  <span class="ov-icon-img" id="ov-icon-img"></span>
                  <span class="ov-icon-edit">Change</span>
                </button>
              </div>
              <div class="ov-fields">
                <div class="form-group">
                  <label for="ov-name">Name <span class="required">*</span></label>
                  <input type="text" id="ov-name" class="form-input" data-key="name" maxlength="60" value="${esc(m.name || '')}" placeholder="e.g. Roman Empire">
                  ${fieldHelp(problems, 'name', 'Shown on the Mods screen, in the Mod Hub and in Mod Packs.')}
                </div>
                <div class="ov-row2">
                  <div class="form-group">
                    <label for="ov-version">Version</label>
                    <input type="text" id="ov-version" class="form-input" data-key="version" maxlength="20" value="${esc(m.version || '')}" placeholder="1.0">
                    ${fieldHelp(problems, 'version', 'Raise it when you share a new version.')}
                  </div>
                  <div class="form-group">
                    <label for="ov-author">Author</label>
                    <input type="text" id="ov-author" class="form-input" data-key="author" maxlength="60" value="${esc(m.author || '')}" placeholder="Your name or nickname">
                    <p class="field-help">&nbsp;</p>
                  </div>
                </div>
              </div>
            </div>
            <div class="form-group">
              <label for="ov-description">Description</label>
              <textarea id="ov-description" class="form-textarea" data-key="description" rows="3" maxlength="1000" placeholder="One or two sentences: what does your mod add or change?">${esc(m.description || '')}</textarea>
              ${fieldHelp(problems, 'description', 'Shown on the Mods screen and in the Mod Hub.')}
            </div>
            <label class="ov-switch">
              <input type="checkbox" id="ov-enabled" ${m.enabled !== false ? 'checked' : ''}>
              <span class="ov-switch-track" aria-hidden="true"></span>
              <span><b>Switched on</b> &middot; the game loads mods that are on (Test in game switches it on for you).</span>
            </label>
          </section>

          <section class="ov-card">
            <header class="ov-card-head"><h3>What's in this mod</h3><span class="ov-card-note">add anything, in any mix</span></header>
            <div class="ov-parts" id="ov-parts">${partsHtml()}</div>
          </section>
        </div>

        <div class="ov-col ov-col-side">
          <section class="ov-card ov-card-preview">
            <header class="ov-card-head"><h3>On the Mods screen</h3><span class="ov-card-note">live preview</span></header>
            <div id="ov-preview">${previewHtml()}</div>
          </section>
          <section class="ov-card">
            <header class="ov-card-head"><h3>From idea to game</h3></header>
            <div id="ov-steps">${stepsHtml()}</div>
          </section>
          <p class="ov-tip">Tip: press <kbd>${MOD_KEY}+K</kbd> to find any page or action, <kbd>?</kbd> for all shortcuts.</p>
        </div>
      </div>`;

    // icon (blob URL through the token header)
    const iconEl = body.querySelector('#ov-icon-img');
    const meta = S.state.mods.find(x => x.folder === S.state.currentModFolder) || { has_icon: false };
    iconEl.innerHTML = S.modIconHtml({ folder: S.state.currentModFolder, name: m.name, has_icon: meta.has_icon });
    S.hydrateModIcons(iconEl);
    S.hydrateModIcons(body.querySelector('#ov-preview'));

    // details: every keystroke goes into mod.json (Save writes it), the preview and checks follow
    body.querySelectorAll('[data-key]').forEach(input => {
      input.addEventListener('input', () => {
        const d = modData();
        if (!d) return;
        d.mod[input.dataset.key] = input.value;
        S.checkDirty();
        S.renderModHeader();
        updateDetailHelp(body);
        updatePreview(body);
      });
    });
    body.querySelector('#ov-enabled').addEventListener('change', (e) => {
      const d = modData();
      if (!d) return;
      d.mod.enabled = e.target.checked;
      const tog = $('mod-enabled-toggle');
      if (tog) tog.checked = e.target.checked;
      const lbl = $('mod-enabled-label');
      if (lbl) lbl.textContent = e.target.checked ? 'Enabled' : 'Disabled';
      S.checkDirty();
      updatePreview(body);
    });

    body.addEventListener('click', (e) => {
      const ov = e.target.closest('[data-ov]');
      if (ov) {
        e.preventDefault();
        const what = ov.dataset.ov;
        if (what === 'save') S.saveAll();
        else if (what === 'check') runCheck();
        else if (what === 'test') openTestDialog();
        else if (what === 'icon') S.openChangeIconDialog();
        else if (what === 'folder') openModFolder();
        else if (what === 'packs') { S.goHome(); if (window.ModPacks) setTimeout(() => window.ModPacks.open(), 50); }
        return;
      }
      const open = e.target.closest('[data-part-open]');
      if (open) {
        const p = PARTS.find(x => x.id === open.dataset.partOpen);
        const n = counts()[p.id] || 0;
        if (p.open && n) p.open();
        else if (n || !p.run) go(p.id === 'buttons' ? 'scripts' : p.id);
        else p.run();
        return;
      }
      const add = e.target.closest('[data-part-add]');
      if (add) {
        const p = PARTS.find(x => x.id === add.dataset.partAdd);
        if (p && p.run) p.run();
      }
    });
  }

  function updateDetailHelp(body) {
    const m = mod();
    if (!m) return;
    const problems = detailProblems(m);
    const defaults = {
      name: 'Shown on the Mods screen, in the Mod Hub and in Mod Packs.',
      version: 'Raise it when you share a new version.',
      description: 'Shown on the Mods screen and in the Mod Hub.'
    };
    Object.keys(defaults).forEach(key => {
      const el = body.querySelector(`[data-help="${key}"]`);
      if (!el) return;
      const p = problems[key];
      el.className = 'field-help' + (p ? ' is-' + p.level : '');
      el.textContent = p ? p.text : defaults[key];
      const input = body.querySelector(`[data-key="${key}"]`);
      if (input) input.classList.toggle('is-invalid', !!(p && p.level === 'error'));
    });
  }

  function updatePreview(body) {
    const pv = (body || document).querySelector('#ov-preview');
    if (!pv || !mod()) return;
    pv.innerHTML = previewHtml();
    S.hydrateModIcons(pv);
  }

  function updateSteps() {
    const el = $('ov-steps');
    if (el && mod()) el.innerHTML = stepsHtml();
  }

  function onOverview() { return sections() && sections().current() === 'overview'; }

  function openModFolder() {
    if (!S.state.currentModFolder) return;
    S.api('/api/open-folder', { method: 'POST', body: { folder: S.state.currentModFolder } })
      .catch(err => S.showToast('Could not open the folder: ' + err.message, 'error'));
  }

  async function runCheck() {
    if (!modData()) return;
    await S.validateMod();
    updateSteps();
  }

  // ==========================================================================
  // Test in game
  // ==========================================================================
  const TESTIT_KEY = 'scriptorium.testit.opts';   // shared with basic.js (civ "Test it" options)
  function testOpts() {
    const o = { map: 'Arabia', size: 'tiny', ai: 1, ai_civ: 'random', difficulty: 'easiest', resources: 'standard', reveal_map: false, cheats: true };
    try {
      const raw = JSON.parse(localStorage.getItem(TESTIT_KEY) || 'null');
      if (raw && typeof raw === 'object') Object.assign(o, raw);
    } catch (_) { /* private mode */ }
    return o;
  }
  function saveTestOpts(o) {
    try { localStorage.setItem(TESTIT_KEY, JSON.stringify(o)); } catch (_) { /* ignore */ }
  }

  // opts.scenario: preselect one of the mod's scenarios (Scenarios page).
  function openTestDialog(opts) {
    opts = opts || {};
    const d = modData();
    if (!d) return;
    const modal = $('modal-container');
    const o = testOpts();
    const civFiles = Object.keys(d.civs || {});
    const modes = Array.isArray(d.mod.game_modes) ? d.mod.game_modes.filter(gm => gm && gm.id) : [];
    const gameCivs = (S.state.catalog.civs || []).filter(c => c.id >= 1 && c.id <= 31);
    const pick = S.getPref('test.civ', '');
    const civOptions = civFiles.map(f => {
      const c = d.civs[f] || {};
      const label = c.extend ? `${(gameCivs.find(g => g.id === c.extend) || {}).name || 'Civ ' + c.extend} (changed by this mod)` : (c.name || f);
      return `<option value="file:${esc(f)}"${pick === 'file:' + f ? ' selected' : ''}>${esc(label)}</option>`;
    }).join('');
    const gameOptions = gameCivs.map(c => `<option value="id:${c.id}"${pick === 'id:' + c.id ? ' selected' : ''}>${esc(c.name)}</option>`).join('');
    const scenarios = window.ScScenarios ? ScScenarios.names() : [];
    // a scenario saved a moment ago (scenario editor) may not be in the file tree yet: offer it anyway
    if (opts && opts.scenario && !scenarios.includes(opts.scenario)) scenarios.push(opts.scenario);
    const pickScen = opts.scenario && scenarios.includes(opts.scenario) ? opts.scenario : '';
    const MAPS = ['Arabia', 'Arena', 'Black Forest', 'Islands', 'Coastal', 'Continental', 'Fortress', 'Gold Rush', 'Highland', 'Mediterranean', 'Nomad', 'Oasis', 'Rivers', 'Yucatan'];
    const sel = (id, list, cur) => `<select id="${id}" class="form-select">${list.map(([v, l]) => `<option value="${esc(v)}"${String(cur) === String(v) ? ' selected' : ''}>${esc(l)}</option>`).join('')}</select>`;

    modal.innerHTML = `
      <div class="modal-dialog dialog-md" role="dialog" aria-modal="true" aria-label="Test in game">
        <div class="modal-header">
          <h4 class="modal-title">Test in game</h4>
          <button class="btn-modal-close" aria-label="Close">&times;</button>
        </div>
        <div class="modal-body">
          <p class="dialog-lead">Scriptorium saves your changes, switches <b>${esc(d.mod.name || d.folder)}</b> on and starts Age of Empires II HD straight into a single-player match.</p>
          ${scenarios.length ? `<div class="form-group">
            <label for="tg-play">Play</label>
            <select id="tg-play" class="form-select">
              <option value="">A random map match</option>
              ${scenarios.map(n => `<option value="${esc(n)}"${pickScen === n ? ' selected' : ''}>Scenario: ${esc(n.replace(/\.(aoe2scenario|scx2|scx|scn)$/i, ''))}</option>`).join('')}
            </select>
          </div>` : ''}
          <p class="field-help tg-scen-note" hidden>The scenario decides the map, players and civilizations. The game first shows its instructions: press OK.</p>
          <div class="form-grid-2 tg-match">
            <div class="form-group">
              <label for="tg-civ">Play as</label>
              <select id="tg-civ" class="form-select">
                ${civOptions ? `<optgroup label="This mod">${civOptions}</optgroup>` : ''}
                <optgroup label="Civilizations of the game">${gameOptions}</optgroup>
              </select>
            </div>
            <div class="form-group">
              <label for="tg-mode">Game mode</label>
              <select id="tg-mode" class="form-select">
                <option value="">Random Map</option>
                ${modes.map(gm => `<option value="${esc(gm.id)}"${(S.getPref('test.mode', '') === gm.id || (!S.getPref('test.mode', '') && modes.length && modes[0] === gm)) ? ' selected' : ''}>${esc(gm.name || gm.id)} (this mod)</option>`).join('')}
              </select>
            </div>
            <div class="form-group">
              <label for="tg-map">Map</label>
              ${sel('tg-map', MAPS.map(m => [m, m]), o.map)}
            </div>
            <div class="form-group">
              <label for="tg-ai">Computer players</label>
              ${sel('tg-ai', [0, 1, 2, 3, 4, 5, 6, 7].map(n => [n, n === 0 ? 'None' : String(n)]), o.ai)}
            </div>
            <div class="form-group">
              <label for="tg-diff">Difficulty</label>
              ${sel('tg-diff', [['easiest', 'Easiest'], ['standard', 'Standard'], ['moderate', 'Moderate'], ['hard', 'Hard'], ['hardest', 'Hardest']], o.difficulty)}
            </div>
            <div class="form-group">
              <label for="tg-size">Map size</label>
              ${sel('tg-size', [['tiny', 'Tiny'], ['small', 'Small'], ['medium', 'Medium'], ['normal', 'Normal'], ['large', 'Large'], ['giant', 'Giant']], o.size)}
            </div>
          </div>
          <div class="dialog-checks">
            <label><input type="checkbox" id="tg-reveal"${o.reveal_map ? ' checked' : ''}> Reveal map</label>
            <label><input type="checkbox" id="tg-cheats"${o.cheats ? ' checked' : ''}> Allow cheats</label>
          </div>
          ${modes.length ? '<p class="field-help">A game mode that is new to the game needs a game restart before it shows up (Wololoader reads game modes when the game starts).</p>' : ''}
          <p class="dialog-status" id="tg-status" aria-live="polite"></p>
        </div>
        <div class="modal-footer">
          <span class="modal-footer-space"></span>
          <button class="btn btn-secondary btn-sm" data-tg="cancel">Close</button>
          <button class="btn btn-gold btn-sm" data-tg="go">
            <svg class="btn-ico" viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><polygon points="4,2.5 13.5,8 4,13.5"/></svg>
            Start test match
          </button>
        </div>
      </div>`;
    modal.style.display = 'flex';
    const close = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = close;
    modal.querySelector('[data-tg="cancel"]').onclick = close;
    const status = modal.querySelector('#tg-status');
    const playSel = modal.querySelector('#tg-play');
    const syncPlay = () => {
      const scen = !!(playSel && playSel.value);
      modal.querySelector('.tg-match').hidden = scen;
      modal.querySelector('.tg-scen-note').hidden = !scen;
    };
    if (playSel) playSel.addEventListener('change', syncPlay);
    syncPlay();
    const goBtn = modal.querySelector('[data-tg="go"]');
    goBtn.onclick = async () => {
      const civSel = modal.querySelector('#tg-civ').value;
      const mode = modal.querySelector('#tg-mode').value;
      const next = Object.assign(testOpts(), {
        map: modal.querySelector('#tg-map').value,
        ai: Number(modal.querySelector('#tg-ai').value),
        difficulty: modal.querySelector('#tg-diff').value,
        size: modal.querySelector('#tg-size').value,
        reveal_map: modal.querySelector('#tg-reveal').checked,
        cheats: modal.querySelector('#tg-cheats').checked
      });
      saveTestOpts(next);
      S.setPref('test.civ', civSel);
      S.setPref('test.mode', mode);
      goBtn.disabled = true;
      status.className = 'dialog-status';
      try {
        if (S.state.isDirty) {
          status.textContent = 'Saving your changes...';
          await S.saveAll();
          if (S.state.isDirty) throw new Error('Saving failed: see the message at the bottom.');
        }
        status.textContent = 'Starting the game...';
        const body = {
          mod: S.state.currentModFolder,
          civ: civSel.startsWith('file:') ? civSel.slice(5) : Number(civSel.slice(3)),
          map: next.map, size: next.size, ai: next.ai,
          ai_civ: /^\d+$/.test(String(next.ai_civ)) ? Number(next.ai_civ) : next.ai_civ,
          difficulty: next.difficulty, resources: next.resources,
          reveal_map: !!next.reveal_map, cheats: !!next.cheats
        };
        const scen = playSel ? playSel.value : '';
        if (scen) body.scenario = scen;            // the scenario sets map, players and civs
        else if (mode) body.game_mode = mode;
        const res = await S.api('/api/testit', { method: 'POST', body });
        if (res && res.mod_was_enabled && modData()) {
          modData().mod.enabled = true;
          S.renderModHeader();
          S.refreshModsList();
        }
        status.className = 'dialog-status is-ok';
        status.textContent = (res && res.message) || (res && res.game_running
          ? 'The game is running: go back to its main menu and the match starts.'
          : 'The game is starting. The match begins as soon as the main menu is up.');
        goBtn.disabled = false;
      } catch (err) {
        status.className = 'dialog-status is-error';
        status.textContent = 'Could not start the test: ' + err.message;
        goBtn.disabled = false;
      }
    };
  }

  // ==========================================================================
  // Undo / redo of mod.json and civs/ (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z)
  // ==========================================================================
  const hist = { stack: [], idx: -1, lastAt: 0, applying: false };
  const MERGE_MS = 900;     // edits closer than this (typing) are one step
  const MAX_STEPS = 200;

  function resetHistory() {
    const cur = payloadJson();
    hist.stack = cur ? [cur] : [];
    hist.idx = hist.stack.length - 1;
    hist.lastAt = 0;
    updateUndoButtons();
  }

  S.onStateChange((json) => {
    if (onOverview() && document.querySelector('[data-role="save-text"]')) updateSteps();   // Save step follows the dirty state
    if (hist.applying || !modData()) return;
    if (hist.idx < 0) { hist.stack = [json]; hist.idx = 0; updateUndoButtons(); return; }
    if (hist.stack[hist.idx] === json) return;
    const now = Date.now();
    if (hist.idx > 0 && hist.idx === hist.stack.length - 1 && now - hist.lastAt < MERGE_MS) {
      hist.stack[hist.idx] = json;
    } else {
      hist.stack.splice(hist.idx + 1);
      hist.stack.push(json);
      if (hist.stack.length > MAX_STEPS) hist.stack.shift();
      hist.idx = hist.stack.length - 1;
    }
    hist.lastAt = now;
    updateUndoButtons();
  });

  function updateUndoButtons() {
    const u = $('btn-undo'), r = $('btn-redo');
    if (u) u.disabled = hist.idx <= 0;
    if (r) r.disabled = hist.idx < 0 || hist.idx >= hist.stack.length - 1;
  }

  function stepTo(idx) {
    if (idx < 0 || idx >= hist.stack.length || idx === hist.idx) return false;
    hist.idx = idx;
    // keep the user where they are: the open element editor or Lua file is opened again after
    // the restore (applyModState redraws the editors, which closes them), with its scroll
    const bw = window.BasicWorkspace;
    const el = bw && bw.currentElement ? bw.currentElement() : null;
    const code = sections() && sections().codePath ? sections().codePath() : null;
    if (el && el.type === 'script') return false;   // the visual script editor has its own undo
    const scroller = document.querySelector('.basic-editor-content, .sec-body');
    const scrollTop = scroller ? scroller.scrollTop : 0;
    hist.applying = true;
    try { S.applyModState(hist.stack[idx]); } finally { hist.applying = false; }
    if (el && bw.reopen) bw.reopen(el);
    else if (code) sections().openCode(code);
    setTimeout(() => {
      const sc = document.querySelector('.basic-editor-content, .sec-body');
      if (sc) sc.scrollTop = scrollTop;
    }, 60);
    hist.lastAt = 0;
    updateUndoButtons();
    return true;
  }
  function undo() { if (stepTo(hist.idx - 1)) S.showToast('Undone', 'info', 1200); }
  function redo() { if (stepTo(hist.idx + 1)) S.showToast('Redone', 'info', 1200); }

  // ==========================================================================
  // Find (Ctrl+K): pages, actions, mods, scripts
  // ==========================================================================
  function paletteItems() {
    const items = [];
    const add = (group, label, run, hint) => items.push({ group, label, run, hint: hint || '' });
    const inMod = !!modData();
    if (inMod) {
      (sections() ? sections().sections() : []).forEach((s, i) => add('Pages', s.label, () => go(s.id), i < 9 ? `Alt+${i + 1}` : ''));
      add('Actions', 'Save', () => S.saveAll(), `${MOD_KEY}+S`);
      add('Actions', 'Check the mod (build test)', runCheck);
      add('Actions', 'Test in game', openTestDialog);
      add('Actions', 'Undo', undo, `${MOD_KEY}+Z`);
      add('Actions', 'Redo', redo, `${MOD_KEY}+Y`);
      PARTS.forEach(p => add('Add', p.add + (p.id === 'buttons' ? ' (building button)' : ''), p.run));
      add('Actions', 'Change mod icon', S.openChangeIconDialog);
      add('Actions', 'Open mod folder', openModFolder);
      add('Actions', 'Back to all mods', S.goHome);
      treeFiles().filter(f => /^scripts\/.+\.lua$/i.test(f.path)).forEach(f => add('Scripts', f.path, () => sections().openCode(f.path)));
      treeFiles().filter(f => /^scripts\/graphs\/[^/]+\.json$/i.test(f.path)).forEach(f => {
        const file = f.path.slice('scripts/graphs/'.length);
        add('Scripts', 'Visual script: ' + file.replace(/\.json$/i, ''), () => { go('scripts'); if (window.BasicWorkspace) BasicWorkspace.openScript(file); });
      });
    }
    add('Go to', 'My Mods', () => { if (inMod) S.goHome(); else document.getElementById('tab-my-mods')?.click(); });
    add('Go to', 'Mod Hub', () => { if (inMod) S.goHome(); setTimeout(() => window.ModHub && window.ModHub.open(), 30); });
    add('Go to', 'Mod Packs', () => { if (inMod) S.goHome(); setTimeout(() => window.ModPacks && window.ModPacks.open(), 30); });
    add('Actions', 'Make a new mod...', () => S.openNewModModal());
    add('Actions', 'Keyboard shortcuts', openShortcuts, '?');
    (S.state.mods || []).filter(m => !m.broken && m.folder !== S.state.currentModFolder).forEach(m => {
      add('Mods', m.name || m.folder, () => {
        if (S.state.isDirty) {
          S.showConfirm('Unsaved changes', 'Discard the unsaved changes of this mod and open another one?', 'Discard and open', () => S.loadMod(m.folder));
        } else S.loadMod(m.folder);
      }, 'mod');
    });
    return items;
  }

  function score(label, q) {
    const l = label.toLowerCase();
    if (!q) return 1;
    const i = l.indexOf(q);
    if (i === 0) return 100 - l.length / 100;
    if (i > 0) return (l[i - 1] === ' ' || l[i - 1] === '/' ? 80 : 60) - i / 10;
    let pos = 0;                    // letters in order ("nvs" finds "New visual script")
    for (const ch of q) {
      pos = l.indexOf(ch, pos);
      if (pos < 0) return 0;
      pos++;
    }
    return 20 - l.length / 100;
  }

  let palette = null;
  function openPalette() {
    if (palette) { palette.input.focus(); return; }
    const wrap = document.createElement('div');
    wrap.className = 'palette-overlay';
    wrap.innerHTML = `
      <div class="palette" role="dialog" aria-modal="true" aria-label="Find">
        <input type="text" class="palette-input" placeholder="Find a page, an action, a mod or a script..." autocomplete="off" spellcheck="false" aria-label="Find">
        <div class="palette-list" role="listbox"></div>
        <div class="palette-foot"><span><kbd>&uarr;</kbd><kbd>&darr;</kbd> choose</span><span><kbd>Enter</kbd> open</span><span><kbd>Esc</kbd> close</span></div>
      </div>`;
    document.body.appendChild(wrap);
    const input = wrap.querySelector('.palette-input');
    const list = wrap.querySelector('.palette-list');
    const all = paletteItems();
    palette = { wrap, input, list, shown: [], sel: 0 };

    function draw() {
      const q = input.value.trim().toLowerCase();
      const scored = all.map(it => ({ it, s: score(it.label, q) || (q && it.group.toLowerCase().startsWith(q) ? 10 : 0) }))
        .filter(x => x.s > 0);
      if (q) scored.sort((a, b) => b.s - a.s);
      palette.shown = scored.slice(0, 60).map(x => x.it);
      if (palette.sel >= palette.shown.length) palette.sel = Math.max(0, palette.shown.length - 1);
      let lastGroup = '';
      list.innerHTML = palette.shown.length ? palette.shown.map((it, i) => {
        const head = (!q && it.group !== lastGroup) ? `<div class="palette-group">${esc(it.group)}</div>` : '';
        lastGroup = it.group;
        return `${head}<div class="palette-item${i === palette.sel ? ' sel' : ''}" role="option" data-i="${i}" aria-selected="${i === palette.sel}">
          <span class="palette-label">${esc(it.label)}</span>
          ${q ? `<span class="palette-kind">${esc(it.group)}</span>` : ''}
          ${it.hint && it.hint !== 'mod' ? `<kbd class="palette-hint">${esc(it.hint)}</kbd>` : ''}
        </div>`;
      }).join('') : '<div class="palette-empty">Nothing found.</div>';
      list.querySelector('.palette-item.sel')?.scrollIntoView({ block: 'nearest' });
    }
    function runSel(i) {
      const it = palette.shown[i];
      closePalette();
      if (it) setTimeout(() => it.run(), 0);
    }
    input.addEventListener('input', () => { palette.sel = 0; draw(); });
    input.addEventListener('keydown', (e) => {
      if (e.key === 'ArrowDown') { e.preventDefault(); palette.sel = Math.min(palette.shown.length - 1, palette.sel + 1); draw(); }
      else if (e.key === 'ArrowUp') { e.preventDefault(); palette.sel = Math.max(0, palette.sel - 1); draw(); }
      else if (e.key === 'Enter') { e.preventDefault(); runSel(palette.sel); }
      else if (e.key === 'Escape') { e.preventDefault(); e.stopPropagation(); closePalette(); }
    });
    list.addEventListener('mousedown', (e) => {
      const row = e.target.closest('.palette-item');
      if (row) { e.preventDefault(); runSel(Number(row.dataset.i)); }
    });
    wrap.addEventListener('mousedown', (e) => { if (e.target === wrap) closePalette(); });
    draw();
    input.focus();
  }
  function closePalette() {
    if (!palette) return;
    palette.wrap.remove();
    palette = null;
  }

  function openShortcuts() {
    const modal = $('modal-container');
    const rows = [
      [`${MOD_KEY}+K`, 'Find a page, an action, a mod or a script'],
      [`${MOD_KEY}+S`, 'Save the mod'],
      [`${MOD_KEY}+Z`, 'Undo a change to the mod (outside text boxes)'],
      [`${MOD_KEY}+Y`, `Redo (also ${MOD_KEY}+Shift+Z)`],
      ['Alt+1 ... Alt+9', 'Pages of the mod: Overview, Civilizations, Game modes...'],
      ['?', 'This list'],
      ['Esc', 'Close a dialog or menu'],
      ['In a visual script', `Space adds a node, ${MOD_KEY}+C / ${MOD_KEY}+V copy and paste, ${MOD_KEY}+Z undo, Delete removes`]
    ];
    modal.innerHTML = `
      <div class="modal-dialog dialog-md" role="dialog" aria-modal="true" aria-label="Keyboard shortcuts">
        <div class="modal-header">
          <h4 class="modal-title">Keyboard shortcuts</h4>
          <button class="btn-modal-close" aria-label="Close">&times;</button>
        </div>
        <div class="modal-body">
          <table class="shortcut-table">${rows.map(([k, t]) => `<tr><td><kbd>${esc(k)}</kbd></td><td>${esc(t)}</td></tr>`).join('')}</table>
        </div>
      </div>`;
    modal.style.display = 'flex';
    modal.querySelector('.btn-modal-close').onclick = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
  }

  // ==========================================================================
  // Wiring
  // ==========================================================================
  function typingIn(el) {
    if (!el) return false;
    if (el.isContentEditable) return true;
    const tag = el.tagName;
    if (tag === 'TEXTAREA') return true;
    if (tag === 'INPUT') return !/^(checkbox|radio|button|submit|range|color|file)$/i.test(el.type);
    return tag === 'SELECT';
  }
  function modalOpen() {
    const m = $('modal-container');
    return !!(m && m.style.display === 'flex');
  }

  window.addEventListener('keydown', (e) => {
    const mod = e.ctrlKey || e.metaKey;
    const k = e.key.toLowerCase();
    if (mod && k === 'k') { e.preventDefault(); if (palette) closePalette(); else openPalette(); return; }
    if (e.defaultPrevented || palette) return;
    if (mod && !e.altKey && (k === 'z' || k === 'y') && modData() && !typingIn(document.activeElement) && !modalOpen()) {
      // the visual script editor handles its own Ctrl+Z (it calls preventDefault first)
      e.preventDefault();
      if (k === 'y' || (k === 'z' && e.shiftKey)) redo(); else undo();
      return;
    }
    if (e.altKey && !mod && /^[1-9]$/.test(e.key) && modData() && !modalOpen()) {
      const list = sections() ? sections().sections() : [];
      const s = list[Number(e.key) - 1];
      if (s) { e.preventDefault(); go(s.id); }
      return;
    }
    if (e.key === '?' && !mod && !typingIn(document.activeElement) && !modalOpen()) {
      e.preventDefault();
      openShortcuts();
    }
  });

  document.addEventListener('click', (e) => {
    if (e.target.closest('[data-open-palette]')) { e.preventDefault(); openPalette(); }
    else if (e.target.closest('[data-open-shortcuts]')) { e.preventDefault(); openShortcuts(); }
  });

  function wireHeader() {
    $('btn-undo')?.addEventListener('click', undo);
    $('btn-redo')?.addEventListener('click', redo);
    $('btn-check')?.addEventListener('click', runCheck);
    $('btn-test-game')?.addEventListener('click', openTestDialog);
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', wireHeader);
  else wireHeader();

  S.onModLoaded(() => {
    closePalette();
    resetHistory();
    const crumb = $('editor-crumb');
    if (crumb) crumb.innerHTML = modData() ? `<span>mods/</span><b>${esc(S.state.currentModFolder)}</b>` : '';
  });
  S.onCheck(() => { if (onOverview()) updateSteps(); });
  S.onRefresh(() => { /* sections.js redraws the page; the history stays */ updateUndoButtons(); });

  window.ScStudio = { renderOverview, startKind, openTestDialog, openPalette, openShortcuts, undo, redo, addBuildingButtons };
})();
