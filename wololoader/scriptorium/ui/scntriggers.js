/**
 * Scriptorium scenario editor: the Triggers and Victory panels (used by ui/scneditor.js).
 *
 * Triggers are the game's own (stored in the scenario file, run by the game without Wololoader).
 * Field layout per condition / effect (index into .f) and the defaults of new items come from the game's own
 * scenarios: 2720 triggers in the 41 scenarios of the DLC campaigns were counted per type (which fields each
 * type fills, which stay -1). Type names are the game's (strings 10500 + type and 10550 + type).
 *   trigger: name and description end with NUL (an empty description is "\0"), descStrId 0, unk 0;
 *            an objective has isObjective 1 and its description is the text in the Objectives window.
 *   effect:  24 fields (scenario 1.26; 23 in 1.22), all -1 when unused, text and sound "" (no NUL).
 *   condition: 18 fields, -1 when unused, except [16] which is 0 in most of the game's conditions.
 * B.triggers[i] keeps its index: Activate/Deactivate Trigger refer to it (effect field 13). The list order
 * the game's editor shows is B.triggerOrder (indices); moving a trigger only changes that.
 */
(function () {
  'use strict';

  // field kinds -> editor widget. Field index lists follow scnformat.js EFFECT_FIELDS / CONDITION_FIELDS.
  // Condition fields: 0 amount, 1 resource, 2 unit object, 3 unit location, 4 unit type, 5 player,
  // 6 technology, 7 timer, 9..12 area, 13 unit class, 14 object type, 15 AI signal, 16 (0/1, kept)
  const COND = {
    1: ['Bring Object to Area', [[2, 'unit1', 'Object'], [9, 'area', 'Area']]],
    2: ['Bring Object to Object', [[2, 'unit1', 'Object'], [3, 'unit1', 'To object']]],
    3: ['Own Objects', [[5, 'player', 'Player'], [0, 'amount', 'At least'], [4, 'utype', 'Unit type'], [13, 'class', 'Class'], [14, 'otype', 'Type']]],
    4: ['Own Fewer Objects', [[5, 'player', 'Player'], [0, 'amount', 'At most'], [4, 'utype', 'Unit type'], [13, 'class', 'Class'], [14, 'otype', 'Type'], [9, 'area', 'Area']]],
    5: ['Objects in Area', [[5, 'player', 'Player'], [0, 'amount', 'At least'], [4, 'utype', 'Unit type'], [13, 'class', 'Class'], [14, 'otype', 'Type'], [9, 'area', 'Area']]],
    6: ['Destroy Object', [[2, 'unit1', 'Object']]],
    7: ['Capture Object', [[2, 'unit1', 'Object'], [5, 'player', 'By player']]],
    8: ['Accumulate Attribute', [[5, 'player', 'Player'], [1, 'resource', 'Resource'], [0, 'amount', 'At least']]],
    9: ['Research Technology', [[5, 'player', 'Player'], [6, 'tech', 'Technology']]],
    10: ['Timer', [[7, 'seconds', 'Seconds']]],
    11: ['Object Selected', [[2, 'unit1', 'Object']]],
    12: ['AI Signal', [[15, 'number', 'Signal']]],
    13: ['Player Defeated', [[5, 'player', 'Player']]],
    14: ['Object Has Target', [[2, 'unit1', 'Object'], [3, 'unit1', 'Target']]],
    15: ['Object Visible', [[2, 'unit1', 'Object']]],
    16: ['Object Not Visible', [[2, 'unit1', 'Object']]],
    17: ['Researching Tech', [[5, 'player', 'Player'], [6, 'tech', 'Technology']]],
    18: ['Units Garrisoned', [[2, 'unit1', 'Building or ship'], [0, 'amount', 'At least']]],
    19: ['Difficulty Level', [[0, 'difficulty', 'Difficulty']]],
    20: ['Chance', [[0, 'percent', 'Chance %']]],
  };
  // Effect fields: 0 AI goal, 1 amount, 2 resource, 3 diplomacy, 4 number selected, 5 location object,
  // 6 unit type, 7 source player, 8 target player, 9 technology, 10 string id, 12 display time,
  // 13 trigger, 14/15 location x/y, 16..19 area, 20 class, 21 object type, 22 panel, 23 stance.
  // 'objects' = which objects it acts on: the selected ones, or every object of the source player in the
  // area matching unit type / class / type (the game's editor offers the same two ways).
  const OBJ = [[4, 'objects', 'Objects'], [16, 'area', 'Area'], [6, 'utype', 'Unit type'], [20, 'class', 'Class'], [21, 'otype', 'Type']];
  const EFF = {
    1: ['Change Diplomacy', [[7, 'player', 'Player'], [8, 'player', 'Towards'], [3, 'stance', 'Stance']]],
    2: ['Research Technology', [[7, 'player', 'Player'], [9, 'tech', 'Technology']]],
    3: ['Send Chat', [[7, 'player', 'To player'], ['text', 'text', 'Message'], ['sound', 'sound', 'Sound']]],
    4: ['Play Sound', [[7, 'player', 'For player'], ['sound', 'sound', 'Sound']]],
    5: ['Tribute', [[7, 'player', 'From'], [8, 'player', 'To'], [2, 'resource', 'Resource'], [1, 'amount', 'Amount']]],
    6: ['Unlock Gate', [[4, 'objects', 'Gates']]],
    7: ['Lock Gate', [[4, 'objects', 'Gates']]],
    8: ['Activate Trigger', [[13, 'trigger', 'Trigger']]],
    9: ['Deactivate Trigger', [[13, 'trigger', 'Trigger']]],
    10: ['AI Script Goal', [[7, 'player', 'Player'], [0, 'number', 'Goal']]],
    11: ['Create Object', [[7, 'player', 'Player'], [6, 'utype', 'Unit type'], [14, 'point', 'Where']]],
    12: ['Task Object', [[7, 'player', 'Player']].concat(OBJ, [[14, 'point', 'Go to'], [5, 'unit1', 'Or to object']])],
    13: ['Declare Victory', [[7, 'player', 'Winner']]],
    14: ['Kill Object', [[7, 'player', 'Player']].concat(OBJ)],
    15: ['Remove Object', [[7, 'player', 'Player']].concat(OBJ)],
    16: ['Change View', [[7, 'player', 'For player'], [14, 'point', 'Look at']]],
    17: ['Unload', [[7, 'player', 'Player']].concat(OBJ, [[14, 'point', 'Unload at']])],
    18: ['Change Ownership', [[7, 'player', 'From'], [8, 'player', 'To']].concat(OBJ)],
    19: ['Patrol', [[7, 'player', 'Player']].concat(OBJ, [[14, 'point', 'Patrol to']])],
    20: ['Display Instructions', [['text', 'text', 'Text'], [12, 'seconds', 'Show for (s)'], [22, 'panel', 'Line'], ['sound', 'sound', 'Sound'], [7, 'player', 'For player']]],
    21: ['Clear Instructions', [[22, 'panel', 'Line']]],
    22: ['Freeze Unit', [[7, 'player', 'Player']].concat(OBJ)],
    23: ['Use Advanced Buttons', []],
    24: ['Damage Object', [[7, 'player', 'Player'], [1, 'amount', 'Damage']].concat(OBJ)],
    25: ['Place Foundation', [[7, 'player', 'Player'], [6, 'utype', 'Building'], [14, 'point', 'Where']]],
    26: ['Change Object Name', [[7, 'player', 'Player'], ['text', 'text', 'New name']].concat(OBJ)],
    27: ['Change Object HP', [[7, 'player', 'Player'], [1, 'amount', 'Change by']].concat(OBJ)],
    28: ['Change Object Attack', [[7, 'player', 'Player'], [1, 'amount', 'Change by']].concat(OBJ)],
    29: ['Stop Unit', [[7, 'player', 'Player']].concat(OBJ)],
    30: ['Attack-Move', [[7, 'player', 'Player']].concat(OBJ, [[14, 'point', 'Attack-move to']])],
    31: ['Change Unit Armor', [[7, 'player', 'Player'], [1, 'amount', 'Change by']].concat(OBJ)],
    32: ['Change Unit Range', [[7, 'player', 'Player'], [1, 'amount', 'Change by']].concat(OBJ)],
    33: ['Change Unit Speed', [[7, 'player', 'Player'], [1, 'amount', 'Change by']].concat(OBJ)],
    34: ['Heal Object', [[7, 'player', 'Player'], [1, 'amount', 'Heal by']].concat(OBJ)],
    35: ['Teleport Object', [[7, 'player', 'Player']].concat(OBJ, [[14, 'point', 'To']])],
    36: ['Change Unit Stance', [[7, 'player', 'Player'], [23, 'ustance', 'Stance']].concat(OBJ)],
  };
  // what an item needs before the game can do anything with it (shown as a warning, never blocks saving)
  const NEEDS_C = { 1: [2, 9], 2: [2, 3], 3: [5], 4: [5], 5: [5, 9], 6: [2], 7: [2], 8: [5, 1], 9: [5, 6], 10: [7], 11: [2], 13: [5], 17: [5, 6], 18: [2] };
  const NEEDS_E = { 1: [7, 8, 3], 2: [7, 9], 5: [7, 8, 2], 8: [13], 9: [13], 11: [7, 6, 14], 13: [7], 16: [7, 14], 25: [7, 6, 14] };

  const RESOURCES = [[0, 'Food'], [1, 'Wood'], [2, 'Stone'], [3, 'Gold'], [4, 'Population headroom'], [6, 'Current age'], [7, 'Relics'], [11, 'Current population'], [20, 'Units killed'], [22, 'Technologies researched'], [27, 'Military population'], [29, 'Units lost'], [32, 'Buildings razed'], [43, 'Villager population']];
  const STANCES = [[0, 'Ally'], [1, 'Neutral'], [3, 'Enemy']];
  const USTANCES = [[0, 'Aggressive'], [1, 'Defensive'], [2, 'Stand ground'], [3, 'No attack']];
  const OTYPES = [[-1, 'Any'], [1, 'Other'], [2, 'Building'], [3, 'Civilian'], [4, 'Military']];
  const PANELS = [[0, 'Top'], [1, 'Middle'], [2, 'Bottom']];
  const DIFFICULTY = [[0, 'Hardest'], [1, 'Hard'], [2, 'Moderate'], [3, 'Standard'], [4, 'Easiest']];
  // Victory: body.victory[7] (values seen in the game's files 0, 1, 3, 4; AoC numbering), [8] score, [9] time
  const VICTORY_MODES = [[0, 'Standard'], [1, 'Conquest'], [2, 'Score'], [3, 'Time limit'], [4, 'Custom']];

  let ed = null, host = null, F = null;
  let cur = 0;               // index into B.triggers of the trigger being edited (-1 none)
  let search = '';

  function B() { return ed.scn.body; }
  function T() { return B().triggers[cur]; }
  function esc(s) { return host.esc(s); }
  function txt(u8) { return F.text(u8); }
  function nfields(kind) {
    // use what the file already has, else the 1.26 layout (scnformat.js EFFECT_FIELDS / CONDITION_FIELDS)
    for (const t of B().triggers) for (const x of (kind === 'e' ? t.effects : t.conditions)) return x.f.length;
    if (kind === 'e') return B().version >= 1.255 ? 24 : 23;
    return 18;
  }

  // ------------------------------------------------------------------ new items
  function newTrigger(name) {
    return { enabled: 1, looping: 0, descStrId: 0, isObjective: 0, objectiveOrder: 0, unk: 0,
      description: new Uint8Array([0]), name: F.bytes(name), effects: [], effectOrder: [], conditions: [], conditionOrder: [] };
  }
  function newEffect(type) {
    const f = new Array(nfields('e')).fill(-1);
    if (type === 20) { f[12] = 10; f[22] = 0; f[7] = 1; }
    if (type === 11 || type === 16 || type === 13 || type === 2) f[7] = 1;
    return { type, f, text: new Uint8Array(0), sound: new Uint8Array(0), selected: [] };
  }
  function newCondition(type) {
    const f = new Array(nfields('c')).fill(-1);
    if (f.length > 16) f[16] = 0;
    if (type === 10) f[7] = 10;
    if (type === 3 || type === 5 || type === 4 || type === 8 || type === 9 || type === 13 || type === 17) f[5] = 1;
    if (type === 3 || type === 5) f[0] = 1;
    return { type, f };
  }

  // ------------------------------------------------------------------ attach / panel
  function attach(theEd, theHost) {
    ed = theEd; host = theHost; F = window.ScnFormat;
    cur = B().triggers.length ? B().triggerOrder[0] : -1;
    search = '';
  }

  function order() {
    // display order; repair a broken table (each index once)
    const n = B().triggers.length, seen = new Set(), out = [];
    for (const i of B().triggerOrder) if (i >= 0 && i < n && !seen.has(i)) { seen.add(i); out.push(i); }
    for (let i = 0; i < n; i++) if (!seen.has(i)) out.push(i);
    return out;
  }

  function warnings(t) {
    const w = [];
    if (!t.conditions.length && t.enabled) w.push('no conditions: runs at once');
    for (const c of t.conditions) for (const i of NEEDS_C[c.type] || []) if (c.f[i] === -1 || c.f[i] === undefined) { w.push((COND[c.type] || ['?'])[0] + ' is missing a value'); break; }
    for (const e of t.effects) {
      const need = NEEDS_E[e.type] || [];
      if (need.some(i => e.f[i] === -1)) w.push((EFF[e.type] || ['?'])[0] + ' is missing a value');
      if (e.f[13] >= B().triggers.length) w.push('refers to a trigger that is gone');
    }
    return w;
  }

  function panelHtml() {
    const ord = order(), q = search.trim().toLowerCase();
    const rows = ord.map((i) => {
      const t = B().triggers[i], name = txt(t.name) || '(no name)';
      if (q && !name.toLowerCase().includes(q) && !t.effects.some(e => txt(e.text).toLowerCase().includes(q))) return '';
      const w = warnings(t);
      return `<li class="scnt-item${i === cur ? ' active' : ''}${t.enabled ? '' : ' off'}" data-ti="${i}" draggable="true">
        <span class="scnt-flags">${t.isObjective ? '<span title="Objective">&#9733;</span>' : ''}${t.looping ? '<span title="Loops">&#8635;</span>' : ''}${w.length ? `<span class="scnt-warn" title="${esc(w.join('; '))}">!</span>` : ''}</span>
        <span class="scnt-name">${esc(name)}</span><span class="scnt-id">#${i}</span></li>`;
    }).join('');
    const list = `<div class="scnt-list">
      <div class="scnt-listbar"><input class="form-input" data-tsearch placeholder="Search triggers" value="${esc(search)}">
        <button type="button" class="btn btn-save btn-sm" data-tnew title="New trigger">+ New</button></div>
      <ol class="scnt-items">${rows || '<li class="scnt-empty">No triggers yet.</li>'}</ol>
      <p class="field-help">Drag to reorder. Triggers run in the game itself; Wololoader is not needed to play them.</p></div>`;
    return `<div class="scnt">${list}<div class="scnt-edit">${cur >= 0 && T() ? editorHtml() : '<p class="field-help">Pick a trigger, or make a new one.</p>'}</div></div>`;
  }

  function editorHtml() {
    const t = T();
    const conds = t.conditionOrder.map((ci, k) => itemHtml('c', t.conditions[ci], ci, k, t.conditions.length)).join('');
    const effs = t.effectOrder.map((ei, k) => itemHtml('e', t.effects[ei], ei, k, t.effects.length)).join('');
    const w = warnings(t);
    return `
      <div class="scnt-head">
        <input class="form-input scnt-title" data-tf="name" value="${esc(txt(t.name))}" placeholder="Trigger name">
        <div class="scnt-headbtns">
          <button type="button" class="btn btn-ghost btn-sm" data-tdup title="Copy this trigger">Duplicate</button>
          <button type="button" class="btn btn-ghost btn-sm" data-tdel title="Delete this trigger">Delete</button></div>
      </div>
      <div class="scnt-opts">
        <label class="scne-check"><input type="checkbox" data-tf="enabled"${t.enabled ? ' checked' : ''}> On at start</label>
        <label class="scne-check"><input type="checkbox" data-tf="looping"${t.looping ? ' checked' : ''}> Loop</label>
        <label class="scne-check"><input type="checkbox" data-tf="isObjective"${t.isObjective ? ' checked' : ''}> Objective</label>
      </div>
      ${t.isObjective ? `<label class="form-group"><span class="form-label">Objective text (Objectives window)</span>
        <textarea class="form-input scne-text" rows="2" data-tf="description">${esc(txt(t.description))}</textarea></label>
        <label class="form-group scne-inline"><span class="form-label">Order in the list</span><input class="form-input scnt-num" type="number" data-tf="objectiveOrder" value="${t.objectiveOrder}"></label>` : ''}
      ${w.length ? `<p class="field-help is-warn">${esc(w.join(' · '))}</p>` : ''}
      <h4 class="scnt-sub">When <span class="scnt-hint">(all of these)</span></h4>
      <div class="scnt-group">${conds || '<p class="field-help">No conditions: the effects run as soon as the trigger is on.</p>'}</div>
      ${typePicker('c')}
      <h4 class="scnt-sub">Then</h4>
      <div class="scnt-group">${effs || '<p class="field-help">No effects yet.</p>'}</div>
      ${typePicker('e')}`;
  }

  function typePicker(kind) {
    const table = kind === 'c' ? COND : EFF;
    const opts = Object.entries(table).sort((a, b) => a[1][0].localeCompare(b[1][0]))
      .map(([id, [name]]) => `<option value="${id}">${esc(name)}</option>`).join('');
    return `<div class="scnt-add"><select class="form-select" data-addtype="${kind}"><option value="">${kind === 'c' ? '+ Add a condition...' : '+ Add an effect...'}</option>${opts}</select></div>`;
  }

  function itemHtml(kind, it, idx, pos, count) {
    const table = kind === 'c' ? COND : EFF;
    const def = table[it.type] || ['Type ' + it.type, null];
    let body = '';
    if (def[1]) body = def[1].map(([fi, k, label]) => fieldHtml(kind, it, idx, fi, k, label)).join('');
    else body = rawFields(kind, it, idx);
    return `<div class="scnt-card ${kind === 'c' ? 'is-cond' : 'is-eff'}" data-kind="${kind}" data-idx="${idx}">
      <div class="scnt-card-head"><span class="scnt-card-title">${esc(def[0])}</span>
        <span class="scnt-card-btns">
          <button type="button" title="Up" data-mv="-1"${pos === 0 ? ' disabled' : ''}>&#9650;</button>
          <button type="button" title="Down" data-mv="1"${pos === count - 1 ? ' disabled' : ''}>&#9660;</button>
          <button type="button" title="Remove" data-rm>&#10005;</button></span></div>
      <div class="scnt-fields">${body}</div></div>`;
  }

  function rawFields(kind, it, idx) {
    return `<p class="field-help">Not a type this editor knows; its fields as numbers:</p>` +
      it.f.map((v, i) => `<label class="form-group"><span class="form-label">${i}</span><input class="form-input scnt-num" type="number" data-fi="${i}" value="${v}"></label>`).join('');
  }

  function optionList(list, v, none) {
    let h = none ? `<option value="-1"${v === -1 ? ' selected' : ''}>${none}</option>` : '';
    if (!list.some(([k]) => k === v) && v !== -1) h += `<option value="${v}" selected>${v}</option>`;
    return h + list.map(([k, l]) => `<option value="${k}"${k === v ? ' selected' : ''}>${esc(l)}</option>`).join('');
  }
  function playerList() {
    const n = B().players.slice(0, 8).filter(p => p.active).length;
    return [[0, 'Gaia']].concat(Array.from({ length: n }, (_, i) => [i + 1, 'Player ' + (i + 1)]));
  }
  function unitLabel(id) { const u = host.unitInfo(id); return u ? `${u.name || u.internal} (${id})` : (id >= 0 ? String(id) : ''); }
  function techLabel(id) { const t = (host.catalog().techs || []).find(x => x.id === id); return t ? `${t.name || t.internal} (${id})` : (id >= 0 ? String(id) : ''); }
  function triggerList(v) {
    return order().map(i => [i, `#${i} ${txt(B().triggers[i].name)}`]);
  }

  function fieldHtml(kind, it, idx, fi, k, label) {
    const lab = `<span class="form-label">${esc(label)}</span>`;
    const v = typeof fi === 'number' ? it.f[fi] : null;
    const sel = (list, none) => `<label class="form-group">${lab}<select class="form-select" data-fi="${fi}">${optionList(list, v, none)}</select></label>`;
    switch (k) {
      case 'player': return sel(playerList(), 'None');
      case 'stance': return sel(STANCES, 'Pick');
      case 'ustance': return sel(USTANCES, 'Pick');
      case 'otype': return sel(OTYPES.slice(1), 'Any');
      case 'panel': return sel(PANELS);
      case 'difficulty': return sel(DIFFICULTY, 'Pick');
      case 'resource': return sel(RESOURCES, 'Pick');
      case 'trigger': return sel(triggerList(v), 'Pick');
      case 'amount': case 'number': case 'class':
        return `<label class="form-group">${lab}<input class="form-input scnt-num" type="number" data-fi="${fi}" value="${v === -1 && k !== 'amount' ? '' : v}" placeholder="${k === 'class' ? 'any' : ''}"></label>`;
      case 'seconds': case 'percent':
        return `<label class="form-group">${lab}<input class="form-input scnt-num" type="number" min="0" data-fi="${fi}" value="${v < 0 ? '' : v}"></label>`;
      case 'utype':
        return `<label class="form-group scnt-wide">${lab}<input class="form-input" list="scnt-units" data-fi="${fi}" data-lookup="unit" value="${esc(unitLabel(v))}" placeholder="any (type a name)"></label>`;
      case 'tech':
        return `<label class="form-group scnt-wide">${lab}<input class="form-input" list="scnt-techs" data-fi="${fi}" data-lookup="tech" value="${esc(techLabel(v))}" placeholder="type a name"></label>`;
      case 'text':
        return `<label class="form-group scnt-wide">${lab}<textarea class="form-input scne-text" rows="2" data-ft="text">${esc(txt(it.text))}</textarea></label>`;
      case 'sound':
        return `<label class="form-group">${lab}<input class="form-input" data-ft="sound" value="${esc(txt(it.sound))}" placeholder="none"></label>`;
      case 'point': {
        const x = it.f[fi], y = it.f[fi + 1];
        return `<div class="form-group scnt-wide">${lab}<div class="scnt-pick"><span class="mono">${x >= 0 ? `${x}, ${y}` : 'not set'}</span>
          <button type="button" class="btn btn-wood btn-sm" data-pick="point" data-fi="${fi}">Pick on map</button>${x >= 0 ? `<button type="button" class="btn btn-ghost btn-sm" data-clear="point" data-fi="${fi}">Clear</button>` : ''}</div></div>`;
      }
      case 'area': {
        const a = it.f.slice(fi, fi + 4);
        return `<div class="form-group scnt-wide">${lab}<div class="scnt-pick"><span class="mono">${a[0] >= 0 ? `${a[0]}, ${a[1]} to ${a[2]}, ${a[3]}` : 'whole map'}</span>
          <button type="button" class="btn btn-wood btn-sm" data-pick="area" data-fi="${fi}">Drag on map</button>${a[0] >= 0 ? `<button type="button" class="btn btn-ghost btn-sm" data-clear="area" data-fi="${fi}">Whole map</button>` : ''}</div></div>`;
      }
      case 'objects': {
        const n = (it.selected || []).length;
        return `<div class="form-group scnt-wide">${lab}<div class="scnt-pick"><span>${n ? `${n} picked` : 'none picked (uses area / type below)'}</span>
          <button type="button" class="btn btn-wood btn-sm" data-pick="objects" title="Takes the objects selected on the map (Select tool)">Use selection</button>
          ${n ? `<button type="button" class="btn btn-ghost btn-sm" data-show="objects">Show</button><button type="button" class="btn btn-ghost btn-sm" data-clear="objects">Clear</button>` : ''}</div></div>`;
      }
      case 'unit1': {
        const id = v, u = id >= 0 ? findUnit(id) : null;
        return `<div class="form-group scnt-wide">${lab}<div class="scnt-pick"><span>${u ? esc(unitLabel(u.type)) + ` #${id}` : (id >= 0 ? `#${id} (not on the map)` : 'not set')}</span>
          <button type="button" class="btn btn-wood btn-sm" data-pick="unit1" data-fi="${fi}" title="Takes the object selected on the map (Select tool)">Use selection</button>
          ${u ? `<button type="button" class="btn btn-ghost btn-sm" data-show="unit1" data-fi="${fi}">Show</button>` : ''}</div></div>`;
      }
    }
    return '';
  }
  function findUnit(id) {
    for (const s of B().units) for (const u of s.list) if (u.id === id) return u;
    return null;
  }

  // datalists for unit and tech names, once per page
  function ensureLists() {
    if (document.getElementById('scnt-units')) return;
    const mk = (id, items) => {
      const dl = document.createElement('datalist'); dl.id = id;
      dl.innerHTML = items.map(s => `<option value="${esc(s)}">`).join('');
      document.body.appendChild(dl);
    };
    mk('scnt-units', (host.catalog().units || []).filter(u => u.name && !u.hidden).map(u => `${u.name} (${u.id})`));
    mk('scnt-techs', (host.catalog().techs || []).filter(t => t.name).map(t => `${t.name} (${t.id})`));
  }

  // ------------------------------------------------------------------ editing (undoable)
  function redraw() { host.refreshPanel(); overlay(); }
  function setField(kind, idx, fi, value, label) {
    const t = T(), it = (kind === 'c' ? t.conditions : t.effects)[idx];
    host.setProp(label || 'Trigger field', it.f, fi, value, overlay);
  }
  function setRange(kind, idx, fi, values, label) {
    const it = (kind === 'c' ? T().conditions : T().effects)[idx], old = it.f.slice(fi, fi + values.length);
    host.change(label, () => values.forEach((v, k) => { it.f[fi + k] = v; }), () => old.forEach((v, k) => { it.f[fi + k] = v; }), redraw);
  }
  function setSelected(idx, ids) {
    const it = T().effects[idx], old = it.selected, oldN = it.f[4];
    host.change('Pick objects', () => { it.selected = ids; it.f[4] = ids.length ? ids.length : -1; },
      () => { it.selected = old; it.f[4] = oldN; }, redraw);
  }

  function addItem(kind, type) {
    const t = T(), it = kind === 'c' ? newCondition(type) : newEffect(type);
    const list = kind === 'c' ? t.conditions : t.effects, ord = kind === 'c' ? 'conditionOrder' : 'effectOrder';
    host.change('Add ' + (kind === 'c' ? 'condition' : 'effect'),
      () => { list.push(it); t[ord].push(list.length - 1); },
      () => { list.pop(); t[ord] = t[ord].filter(i => i !== list.length); }, redraw);
  }
  function removeItem(kind, idx) {
    const t = T(), listKey = kind === 'c' ? 'conditions' : 'effects', ord = kind === 'c' ? 'conditionOrder' : 'effectOrder';
    const oldList = t[listKey].slice(), oldOrd = t[ord].slice();
    host.change('Remove ' + (kind === 'c' ? 'condition' : 'effect'), () => {
      t[listKey] = oldList.filter((_, i) => i !== idx);
      t[ord] = oldOrd.filter(i => i !== idx).map(i => (i > idx ? i - 1 : i));
    }, () => { t[listKey] = oldList.slice(); t[ord] = oldOrd.slice(); }, redraw);
  }
  function moveItem(kind, idx, dir) {
    const t = T(), ord = kind === 'c' ? 'conditionOrder' : 'effectOrder', old = t[ord].slice();
    const p = old.indexOf(idx), q = p + dir;
    if (p < 0 || q < 0 || q >= old.length) return;
    const nw = old.slice(); [nw[p], nw[q]] = [nw[q], nw[p]];
    host.change('Reorder', () => { t[ord] = nw.slice(); }, () => { t[ord] = old.slice(); }, redraw);
  }

  function addTrigger(copyOf) {
    const Bd = B();
    const name = copyOf ? txt(copyOf.name) + ' (copy)' : 'Trigger ' + (Bd.triggers.length + 1);
    const t = copyOf ? cloneTrigger(copyOf, name) : newTrigger(name);
    const oldOrder = Bd.triggerOrder.slice(), oldCur = cur;
    host.change('New trigger', () => {
      Bd.triggers.push(t); const i = Bd.triggers.length - 1;
      const ord = order().filter(k => k !== i); const at = copyOf ? ord.indexOf(oldCur) + 1 : ord.length;
      ord.splice(at, 0, i); Bd.triggerOrder = ord; cur = i;
    }, () => { Bd.triggers.pop(); Bd.triggerOrder = oldOrder.slice(); cur = oldCur; }, redraw);
  }
  function cloneTrigger(t, name) {
    const c = JSON.parse(JSON.stringify(t, (k, v) => (v instanceof Uint8Array ? { __u8: [...v] } : v)),
      (k, v) => (v && v.__u8 ? new Uint8Array(v.__u8) : v));
    c.name = F.bytes(name);
    return c;
  }
  // Deleting shifts the indices after it: Activate / Deactivate Trigger fields are renumbered, and ones
  // that pointed at the deleted trigger become "none" (-1).
  function deleteTrigger() {
    const Bd = B(), i = cur, old = Bd.triggers.slice(), oldOrder = Bd.triggerOrder.slice();
    const refs = [];
    old.forEach(t => t.effects.forEach(e => { if ((e.type === 8 || e.type === 9) && e.f[13] >= i) refs.push([e, e.f[13]]); }));
    host.change('Delete trigger', () => {
      Bd.triggers = old.filter((_, k) => k !== i);
      Bd.triggerOrder = oldOrder.filter(k => k !== i).map(k => (k > i ? k - 1 : k));
      refs.forEach(([e, v]) => { e.f[13] = v === i ? -1 : v - 1; });
      cur = Bd.triggers.length ? Bd.triggerOrder[0] : -1;
    }, () => {
      Bd.triggers = old.slice(); Bd.triggerOrder = oldOrder.slice();
      refs.forEach(([e, v]) => { e.f[13] = v; }); cur = i;
    }, redraw);
  }
  function moveTrigger(from, to) {
    const Bd = B(), old = order();
    const nw = old.filter(k => k !== from); nw.splice(Math.max(0, nw.indexOf(to) + (old.indexOf(to) > old.indexOf(from) ? 1 : 0)), 0, from);
    host.change('Reorder triggers', () => { Bd.triggerOrder = nw.slice(); }, () => { Bd.triggerOrder = old.slice(); }, redraw);
  }

  // ------------------------------------------------------------------ wiring
  function wire(p) {
    ensureLists();
    const ts = p.querySelector('[data-tsearch]');
    if (ts) ts.addEventListener('input', () => {
      search = ts.value; const pos = ts.selectionStart; host.refreshPanel();
      const again = ed.panel.querySelector('[data-tsearch]'); if (again) { again.focus(); again.setSelectionRange(pos, pos); }
    });
    const nb = p.querySelector('[data-tnew]'); if (nb) nb.addEventListener('click', () => addTrigger(null));
    let dragFrom = null;
    p.querySelectorAll('.scnt-item[data-ti]').forEach(li => {
      li.addEventListener('click', () => { cur = Number(li.dataset.ti); redraw(); });
      li.addEventListener('dragstart', (e) => { dragFrom = Number(li.dataset.ti); e.dataTransfer.effectAllowed = 'move'; });
      li.addEventListener('dragover', (e) => { e.preventDefault(); li.classList.add('dragover'); });
      li.addEventListener('dragleave', () => li.classList.remove('dragover'));
      li.addEventListener('drop', (e) => { e.preventDefault(); const to = Number(li.dataset.ti); if (dragFrom != null && dragFrom !== to) moveTrigger(dragFrom, to); dragFrom = null; });
    });
    if (cur < 0 || !T()) return;
    const t = T();
    p.querySelectorAll('[data-tf]').forEach(el => {
      const k = el.dataset.tf;
      el.addEventListener(el.type === 'checkbox' ? 'change' : 'input', () => {
        if (el.type === 'checkbox') host.setProp(k, t, k, el.checked ? 1 : 0, k === 'isObjective' ? redraw : () => { refreshList(); });
        else if (k === 'objectiveOrder') host.setProp('Objective order', t, k, Math.round(Number(el.value) || 0));
        else if (k === 'name') host.setProp('Trigger name', t, 'name', F.bytes(el.value), refreshList);
        else host.setProp('Objective text', t, 'description', F.bytes(el.value.replace(/\r?\n/g, '\r\n')));
      });
    });
    const dup = p.querySelector('[data-tdup]'); if (dup) dup.addEventListener('click', () => addTrigger(t));
    const del = p.querySelector('[data-tdel]');
    if (del) del.addEventListener('click', () => window.Scriptorium.showConfirm('Delete trigger', `Delete "${txt(t.name)}"? Undo brings it back.`, 'Delete', deleteTrigger));
    p.querySelectorAll('[data-addtype]').forEach(s => s.addEventListener('change', () => { if (s.value) addItem(s.dataset.addtype, Number(s.value)); }));
    p.querySelectorAll('.scnt-card').forEach(card => {
      const kind = card.dataset.kind, idx = Number(card.dataset.idx);
      const it = (kind === 'c' ? t.conditions : t.effects)[idx];
      card.querySelectorAll('[data-mv]').forEach(b => b.addEventListener('click', () => moveItem(kind, idx, Number(b.dataset.mv))));
      card.querySelector('[data-rm]').addEventListener('click', () => removeItem(kind, idx));
      card.querySelectorAll('select[data-fi]').forEach(el => el.addEventListener('change', () => setField(kind, idx, Number(el.dataset.fi), Number(el.value))));
      card.querySelectorAll('input[data-fi]:not([data-lookup])').forEach(el => el.addEventListener('input', () => {
        const v = el.value.trim() === '' ? -1 : Math.round(Number(el.value));
        if (!Number.isNaN(v)) setField(kind, idx, Number(el.dataset.fi), v);
      }));
      card.querySelectorAll('input[data-lookup]').forEach(el => el.addEventListener('change', () => {
        // "Archer (4)" or "4"; empty = any
        const m = /\((\d+)\)\s*$/.exec(el.value) || /^\s*(\d+)\s*$/.exec(el.value);
        const v = el.value.trim() === '' ? -1 : (m ? Number(m[1]) : null);
        if (v === null) { window.Scriptorium.showToast('Pick a name from the list', 'error', 2000); return; }
        setField(kind, idx, Number(el.dataset.fi), v, el.dataset.lookup === 'unit' ? 'Unit type' : 'Technology');
        el.value = el.dataset.lookup === 'unit' ? unitLabel(v) : techLabel(v);
      }));
      card.querySelectorAll('[data-ft]').forEach(el => el.addEventListener('input', () => {
        const k = el.dataset.ft, v = el.value.replace(/\r?\n/g, '\r\n');
        // effect text and sound: no closing NUL when empty (as the game writes them)
        host.setProp(k === 'text' ? 'Effect text' : 'Sound', it, k, v ? F.bytes(v) : new Uint8Array(0));
      }));
      card.querySelectorAll('[data-pick]').forEach(b => b.addEventListener('click', () => pick(kind, idx, b.dataset.pick, Number(b.dataset.fi))));
      card.querySelectorAll('[data-clear]').forEach(b => b.addEventListener('click', () => {
        const fi = Number(b.dataset.fi), what = b.dataset.clear;
        if (what === 'point') setRange(kind, idx, fi, [-1, -1], 'Clear point');
        else if (what === 'area') setRange(kind, idx, fi, [-1, -1, -1, -1], 'Clear area');
        else setSelected(idx, []);
      }));
      card.querySelectorAll('[data-show]').forEach(b => b.addEventListener('click', () => {
        const ids = b.dataset.show === 'objects' ? it.selected : [it.f[Number(b.dataset.fi)]];
        window.ScnMap.selectIds(ids, true);
      }));
    });
  }
  function refreshList() {
    // the name or flags changed: redraw only the list rows (the editor keeps focus)
    const p = ed.panel, ol = p.querySelector('.scnt-items');
    if (!ol) return;
    const tmp = document.createElement('div'); tmp.innerHTML = panelHtml();
    ol.replaceWith(tmp.querySelector('.scnt-items'));
    p.querySelectorAll('.scnt-item[data-ti]').forEach(li => li.addEventListener('click', () => { cur = Number(li.dataset.ti); redraw(); }));
  }

  function pick(kind, idx, what, fi) {
    const M = window.ScnMap;
    if (what === 'objects' || what === 'unit1') {
      const sel = M.selection();
      if (!sel.length) { window.Scriptorium.showToast('Select objects on the map first (Select tool, V)', 'info', 3000); return; }
      if (what === 'objects') setSelected(idx, sel.map(u => u.id));
      else setField(kind, idx, fi, sel[0].id, 'Pick object');
      host.refreshPanel(); overlay();
      return;
    }
    M.pick(what, (r) => {
      if (what === 'point') setRange(kind, idx, fi, [r[0], r[1]], 'Pick point');
      else setRange(kind, idx, fi, [r[0], r[1], r[2], r[3]], 'Pick area');
    });
  }

  // Areas, points and objects of the open trigger, drawn on the map by scnmap.js.
  function overlay() {
    const o = { areas: [], points: [], ids: new Set() };
    const t = cur >= 0 ? T() : null;
    if (t && ed.tab === 'triggers') {
      for (const c of t.conditions) {
        if (c.f[9] >= 0) o.areas.push([c.f[9], c.f[10], c.f[11], c.f[12], '#7ec8ff']);
        if (c.f[2] >= 0) o.ids.add(c.f[2]);
        if (c.f[3] >= 0) o.ids.add(c.f[3]);
      }
      for (const e of t.effects) {
        if (e.f[16] >= 0) o.areas.push([e.f[16], e.f[17], e.f[18], e.f[19], '#ffcf6e']);
        if (e.f[14] >= 0) o.points.push([e.f[14], e.f[15]]);
        (e.selected || []).forEach(id => o.ids.add(id));
        if (e.f[5] >= 0) o.ids.add(e.f[5]);
      }
    }
    window.ScnMap.setOverlay(o);
  }

  // ------------------------------------------------------------------ Victory panel
  function victoryHtml() {
    const v = B().victory, mode = v[7];
    const num = (i, label, help) => `<label class="form-group scne-inline"><span class="form-label">${label}</span>
      <input class="form-input scnt-num" type="number" min="0" data-vi="${i}" value="${v[i] < 0 ? '' : v[i]}">${help ? `<span class="scnt-hint">${help}</span>` : ''}</label>`;
    let body = `<label class="form-group scne-inline"><span class="form-label">Victory</span>
      <select class="form-select" data-vmode>${optionList(VICTORY_MODES, mode)}</select></label>`;
    if (mode === 2) body += num(8, 'Score to reach');
    if (mode === 3) body += num(9, 'Time limit', 'in tenths of a year (9000 = 900 years)');
    if (mode === 4) {
      body += `<label class="scne-check"><input type="checkbox" data-vc="0"${v[0] ? ' checked' : ''}> Conquest</label>
        ${num(2, 'Relics to collect')}${num(4, 'Map explored %')}${num(5, 'Gold to collect')}
        <label class="scne-check"><input type="checkbox" data-vc="6"${v[6] ? ' checked' : ''}> All of these are needed (else any one)</label>`;
    }
    const help = { 0: 'Destroy all enemy units and buildings, or win by wonder or relics as usual.',
      1: 'Destroy all enemy units and buildings.', 2: 'The first player to reach the score wins.',
      3: 'When the time is up, the highest score wins.', 4: 'Only the goals below and Declare Victory effects of triggers end the game.' };
    return host.section('Victory', body + `<p class="field-help">${esc(help[mode] || '')} Declare Victory in a trigger ends the game in every mode.</p>`) +
      host.section('Objectives', `<p class="field-help">Triggers marked Objective show in the game's Objectives window with their objective text; ${B().triggers.filter(t => t.isObjective).length} trigger(s) are marked.</p>`);
  }
  function wireVictory(p) {
    const v = B().victory;
    const m = p.querySelector('[data-vmode]');
    if (m) m.addEventListener('change', () => host.setProp('Victory mode', v, 7, Number(m.value), host.refreshPanel));
    p.querySelectorAll('[data-vi]').forEach(el => el.addEventListener('input', () => {
      host.setProp('Victory setting', v, Number(el.dataset.vi), el.value.trim() === '' ? 0 : Math.max(0, Math.round(Number(el.value) || 0)));
    }));
    p.querySelectorAll('[data-vc]').forEach(el => el.addEventListener('change', () => host.setProp('Victory setting', v, Number(el.dataset.vc), el.checked ? 1 : 0)));
  }

  window.ScnTriggers = { attach, panelHtml, wire, overlay, victoryHtml, wireVictory, COND, EFF,
    newTrigger, newEffect, newCondition };
})();
