/**
 * Scriptorium scenario editor: the Script panel (used by ui/scneditor.js).
 *
 * A scenario's Lua script is scripts/scenarios/<slug>.lua of the mod, required from scripts/main.lua
 * (the same file and name rule as the Scenarios page's "Objectives script", scenarios.js). Scripts run in every
 * game, so the starter switches itself on with Game.OnScenario(name) (MODDING.md "Scripting a scenario").
 * The panel edits that file in place, inserts map data picked in the editor (areas, points, object ids) and
 * saves it together with the scenario. Lua helpers used by the starter: Game.Area / Game.OnAreaEnter /
 * Game.CountInArea and UI.Objective / UI.CompleteObjective (script.c prelude, "Scenario helpers").
 */
(function () {
  'use strict';

  let ed = null, host = null;
  const S = () => window.Scriptorium;

  function slug(name) {
    return name.replace(/\.(aoe2scenario|scx2|scx|scn)$/i, '').toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 40) || 'scenario';
  }
  function paths() {
    const sl = slug(ed.name);
    return { path: `scripts/scenarios/${sl}.lua`, module: `scenarios.${sl}` };
  }
  const fileUrl = (p) => `/api/file?folder=${encodeURIComponent(ed.folder)}&path=${encodeURIComponent(p)}`;

  function attach(theEd, theHost) {
    ed = theEd; host = theHost;
    ed.script = { loaded: false, exists: false, text: '', saved: '', dirty: false, path: null };
  }

  async function load() {
    const sc = ed.script, { path } = paths();
    sc.path = path;
    try {
      const res = await S().api(fileUrl(path));
      sc.text = sc.saved = await res.text();
      sc.exists = true;
    } catch (e) { sc.exists = false; sc.text = sc.saved = ''; }
    sc.loaded = true;
    if (ed.tab === 'script') host.refreshPanel();
  }

  function luaString(s) { return '"' + String(s).replace(/\\/g, '\\\\').replace(/"/g, '\\"') + '"'; }

  // A starter that fits the scenario: its objective triggers become objective lines, the first area found in
  // its triggers becomes an example area.
  function starter() {
    const B = ed.scn.body, F = window.ScnFormat;
    const stem = ed.name.replace(/\.(aoe2scenario|scx2|scx|scn)$/i, '');
    const objs = B.triggers.filter(t => t.isObjective).map(t => F.text(t.description) || F.text(t.name)).filter(Boolean).slice(0, 6);
    let area = null;
    for (const t of B.triggers) {
      for (const c of t.conditions) if (c.f[9] >= 0) { area = [c.f[9], c.f[10], c.f[11], c.f[12]]; break; }
      if (area) break;
    }
    const lines = objs.length ? objs.map((o, i) => `    UI.Objective("goal${i + 1}", ${luaString(o.replace(/\s+/g, ' ').trim())})`).join('\n')
      : '    UI.Objective("goal1", "Win the scenario")';
    return `-- Script of the scenario "${stem}" (Scriptorium). It runs next to the scenario's own triggers.
-- Scripts run in every game: handlers are registered once, here, and act only while this scenario runs.
-- Helpers: Game.Area, Game.OnAreaEnter, Game.CountInArea, UI.Objective, UI.CompleteObjective (MODDING.md).

local SCENARIO = ${luaString(stem)}
local active = false

Game.OnStart(function() active = false end)

Game.OnScenario(SCENARIO, function()
    active = true
${lines}
end)

-- Example: a message the first time a unit of player 1 reaches an area.
-- Pick another area on the map with "Insert area".
local SPOT = Game.Area(${area ? area.join(', ') : '10, 10, 20, 20'})
local reached = false
Game.OnAreaEnter(1, SPOT, function(id, owner, unitType)
    if not active or reached then return end
    reached = true
    UI.Message("You reached the spot!")
    UI.CompleteObjective("goal1")
end)
`;
  }

  async function ensureRequire(module) {
    const api = S().api;
    let main = null;
    try { main = await (await api(fileUrl('scripts/main.lua'))).text(); } catch (e) { main = null; }
    let next;
    if (main == null) next = `-- scripts/main.lua: runs once when the game starts (MODDING.md, section 14).\nrequire("${module}")\n`;
    else if (window.ScGraph && ScGraph.addRequire) next = ScGraph.addRequire(main, module);
    else next = main.includes(`require("${module}")`) ? main : main.replace(/\s*$/, '\n') + `require("${module}")\n`;
    if (next !== main) await api(fileUrl('scripts/main.lua'), { method: 'PUT', body: new TextEncoder().encode(next) });
  }

  // Called by the editor's Save: writes the script when it changed.
  async function save() {
    const sc = ed.script;
    if (!sc.loaded || !sc.dirty) return;
    const { path, module } = paths();
    await S().api(fileUrl(path), { method: 'PUT', body: new TextEncoder().encode(sc.text) });
    await ensureRequire(module);
    sc.saved = sc.text; sc.dirty = false; sc.exists = true;
  }

  function panelHtml() {
    const sc = ed.script, esc = host.esc;
    if (!sc.loaded) { load(); return host.section('Script', '<p class="field-help">Reading the script...</p>'); }
    const { path } = paths();
    if (!sc.exists && !sc.dirty) {
      return host.section('Script', `<p class="field-help">No Lua script for this scenario yet. A script can do what triggers cannot:
        counters and an objectives list on screen, custom buttons, the mod's own resources, reactions to areas, timers in
        Lua. It is saved as <code>${esc(path)}</code> and started by <code>main.lua</code>.</p>
        <button type="button" class="btn btn-save btn-sm" data-scr-new>Write a starter script</button>`);
    }
    return `<section class="scne-sec scr-sec"><h3 class="scne-sec-title">Script<span class="scne-sec-meta mono">${esc(path)}</span></h3>
      <div class="scr-tools">
        <button type="button" class="btn btn-wood btn-sm" data-ins="area" title="Drag on the map, then Game.Area(...) is put at the cursor">Insert area</button>
        <button type="button" class="btn btn-wood btn-sm" data-ins="point" title="Click a tile, then x, y is put at the cursor">Insert point</button>
        <button type="button" class="btn btn-wood btn-sm" data-ins="ids" title="Ids of the objects selected on the map (Map > Select)">Insert selected ids</button>
        <button type="button" class="btn btn-ghost btn-sm" data-ins="obj">+ Objective line</button>
      </div>
      <textarea class="scr-code" spellcheck="false" data-scr>${esc(sc.text)}</textarea>
      <p class="field-help">Saved with the scenario (Ctrl+S). Lua reference: MODDING.md, "Lua scripting" and "Scripting a scenario".
      ${sc.dirty ? '<b>Not saved yet.</b>' : ''}</p></section>`;
  }

  function insertAtCursor(ta, text) {
    const a = ta.selectionStart, b = ta.selectionEnd;
    ta.value = ta.value.slice(0, a) + text + ta.value.slice(b);
    ta.selectionStart = ta.selectionEnd = a + text.length;
    ta.dispatchEvent(new Event('input', { bubbles: true }));
    ta.focus();
  }

  function wire(p) {
    const sc = ed.script;
    const nb = p.querySelector('[data-scr-new]');
    if (nb) nb.addEventListener('click', () => { sc.text = starter(); sc.dirty = true; host.setDirtyFlag(); host.refreshPanel(); });
    const ta = p.querySelector('[data-scr]');
    if (!ta) return;
    ta.addEventListener('input', () => { sc.text = ta.value; if (!sc.dirty) { sc.dirty = true; host.setDirtyFlag(); } });
    ta.addEventListener('keydown', (e) => {
      if (e.key === 'Tab') { e.preventDefault(); insertAtCursor(ta, '    '); }
    });
    p.querySelectorAll('[data-ins]').forEach(b => b.addEventListener('click', () => {
      const what = b.dataset.ins, pos = ta.selectionStart;
      const put = (t) => { ta.focus(); ta.setSelectionRange(pos, pos); insertAtCursor(ta, t); };
      if (what === 'area') window.ScnMap.pick('area', (r) => put(`Game.Area(${r.join(', ')})`));
      else if (what === 'point') window.ScnMap.pick('point', (r) => put(`${r[0]}, ${r[1]}`));
      else if (what === 'ids') {
        const sel = window.ScnMap.selection();
        if (!sel.length) { S().showToast('Select objects on the map first (Map > Select)', 'info', 3000); return; }
        put(sel.length === 1 ? String(sel[0].id) : `{ ${sel.map(u => u.id).join(', ')} }`);
      } else if (what === 'obj') {
        const n = (sc.text.match(/UI\.Objective\("goal\d+"/g) || []).length + 1;
        put(`UI.Objective("goal${n}", "New objective")\n`);
      }
    }));
  }

  window.ScnScript = { attach, panelHtml, wire, save, slug };
})();
