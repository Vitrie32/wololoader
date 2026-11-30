/**
 * Scriptorium scenario editor: the map (view, tools, Map panel). Used by ui/scneditor.js, which owns the
 * window, the other panels, undo and saving; it calls ScnMap.attach(ed, host) once per open scenario.
 *
 * View: the terrain is drawn top-down into an offscreen canvas (T px per tile, the game's terrain textures
 * from resources/_common/terrain/textures, shaded by elevation) and shown through an isometric transform.
 * iso() / fromIso() hold the orientation: tile (x, y) -> screen ((x + y) * HW, (y - x) * HH), x towards the
 * top right. Checked in the hidden game (re/FINDINGS.md "Scenario and campaign files").
 *
 * Tools: Select (V), Terrain (T), Elevation (E), Units (U), Erase (X). Painting changes only the tiles under
 * the brush and redraws only that part of the offscreen canvas. Every stroke, placement, move or delete is one
 * undo step (host.change). Units keep their objects; ed.secOf maps a unit object to its owner section
 * (0 = Gaia, 1..8 = players).
 *
 * Unit values (from the game's own scenarios): units (type 70) face in radians, steps of pi/4; trees, mines
 * and other Gaia objects keep a small variant number in `rotation`; buildings 0. z = the tile's elevation
 * (the game's files hold 0..3.5; the game places objects on the ground itself, our files with z = 0 played).
 */
(function () {
  'use strict';

  const HW = 32, HH = 16;
  const MAX_ELEV = 7;
  const TEX_TILES = 4;            // a terrain texture repeats every 4 tiles
  let ed = null, host = null;

  // ------------------------------------------------------------------ catalog helpers
  function U(type) { return host.unitInfo(type); }
  function terrains() { return host.terrains(); }
  function footprint(info) {
    // half sizes in tiles; objects without a footprint (soldiers) get a small one for clicking
    const sx = info ? info.size[0] : 0.5, sy = info ? info.size[1] : 0.5;
    return [Math.max(0.2, sx || 0.2), Math.max(0.2, sy || 0.2)];
  }
  // Buildings and Gaia scenery/resources stand on whole tiles (the game's editor snaps them the same way).
  function isTileObject(info) { return !!info && (info.type === 80 || info.type === 10 || info.type === 20 || info.type === 30); }
  function isScenery(info) { return !!info && (info.class === 15 || /^(TREE|CLIFF|FOREST|ROCK)/i.test(info.internal || '')); }
  function category(info) {
    if (!info) return 'other';
    if (info.type === 80) return 'buildings';
    if (info.class === 15) return 'trees';
    if ([7, 8, 32, 33, 5].includes(info.class)) return 'resources';
    if ([9, 10, 11, 58].includes(info.class) && info.type >= 70) return 'animals';
    if (info.type === 70) return 'units';
    return 'other';
  }
  const CATEGORIES = [['units', 'Units'], ['buildings', 'Buildings'], ['resources', 'Resources'], ['trees', 'Trees'], ['animals', 'Animals'], ['other', 'Other']];

  // ------------------------------------------------------------------ attach
  function attach(theEd, theHost) {
    ed = theEd; host = theHost;
    ed.tool = 'select';
    ed.brush = { size: 3, round: false, terrain: 0, forest: true, elevMode: 'raise', level: 2, eraseAll: false };
    ed.place = { type: null, owner: 1, rot: 0, cat: 'units', search: '' };
    ed.sel = new Set();
    ed.secOf = new Map();
    const B = ed.scn.body;
    B.units.forEach((s, sec) => s.list.forEach(u => ed.secOf.set(u, sec)));
    let maxId = -1;
    for (const s of B.units) for (const u of s.list) if (u.id > maxId) maxId = u.id;
    if (B.nextUnitId <= maxId) B.nextUnitId = maxId + 1;
    ed.occDirty = true;
    wireCanvas();
  }

  function activePlayers() { return ed.scn.body.players.slice(0, 8).filter(p => p.active).length; }
  function tileIdx(x, y) { return (y * ed.scn.body.mapW + x) * 3; }
  function inMap(x, y) { const B = ed.scn.body; return x >= 0 && y >= 0 && x < B.mapW && y < B.mapH; }

  // ------------------------------------------------------------------ textures
  const texCache = new Map();
  function loadTexture(stem) {
    if (!texCache.has(stem)) {
      const p = (async () => {
        const res = await window.Scriptorium.api('/api/game-file?path=' + encodeURIComponent(`_common/terrain/textures/${stem}_00_color.png`));
        return createImageBitmap(await res.blob());
      })();
      p.catch(() => {});
      texCache.set(stem, p);
    }
    return texCache.get(stem);
  }
  function terrainTexture(id) {
    const list = terrains();
    for (let k = 0, t = list[id]; t && k < 4; k++) {
      if (t.texture) return t.texture;
      if (t.draw_as >= 0 && t.draw_as !== t.id) t = list[t.draw_as]; else break;
    }
    return '';
  }
  function swatchColor(t) {
    const tr = terrains()[t];
    if (ed && ed.pal && tr) { const c = ed.pal[tr.colors[1]] || ed.pal[tr.colors[0]]; if (c) return `rgb(${c[0]},${c[1]},${c[2]})`; }
    return '#7a8a4a';
  }
  // Loads the textures of `ids` (terrain ids); redraws the whole terrain when new ones arrived.
  async function ensureTextures(ids) {
    const stems = new Set();
    for (const t of ids) { const s = terrainTexture(t); if (s && !ed.textures.has(s)) stems.add(s); }
    if (!stems.size) return;
    const me = ed;
    await Promise.all([...stems].map(s => loadTexture(s).then(img => { me.textures.set(s, img); }).catch(() => {})));
    if (ed !== me) return;
    buildBase(); draw(); drawMini();
    if (ed.tab === 'map') host.refreshPanel();
  }
  async function loadInitial() {
    ed.pal = await (window.GameData ? GameData.palette().catch(() => null) : null);
    const B = ed.scn.body, ids = new Set();
    for (let i = 0; i < B.mapW * B.mapH; i++) ids.add(B.tiles[i * 3]);
    await ensureTextures(ids);
    if (!ed) return;
    const l = ed.root.querySelector('.scne-loading'); if (l) l.hidden = true;
    buildBase(); draw(); drawMini();
  }

  // ------------------------------------------------------------------ offscreen terrain
  function buildBase() {
    const B = ed.scn.body;
    const T = Math.max(2, Math.min(24, Math.floor(4096 / Math.max(B.mapW, B.mapH))));
    if (!ed.base || ed.baseT !== T || ed.base.width !== B.mapW * T) {
      ed.base = document.createElement('canvas');
      ed.base.width = B.mapW * T; ed.base.height = B.mapH * T;
      ed.baseT = T;
    }
    ed.patterns = new Map();
    drawTiles(0, 0, B.mapW - 1, B.mapH - 1);
  }
  function patternFor(c, t) {
    const stem = terrainTexture(t);
    const img = ed.textures.get(stem);
    if (!img) return swatchColor(t);
    let p = ed.patterns.get(stem);
    if (!p) {
      p = c.createPattern(img, 'repeat');
      p.setTransform(new DOMMatrix().scale(ed.baseT * TEX_TILES / img.width));
      ed.patterns.set(stem, p);
    }
    return p;
  }
  // Redraws tiles x0..x1, y0..y1 (inclusive, clipped) of the offscreen terrain.
  function drawTiles(x0, y0, x1, y1) {
    const B = ed.scn.body, w = B.mapW, T = ed.baseT, c = ed.base.getContext('2d');
    x0 = Math.max(0, x0); y0 = Math.max(0, y0); x1 = Math.min(w - 1, x1); y1 = Math.min(B.mapH - 1, y1);
    if (x1 < x0 || y1 < y0) return;
    const groups = new Map();
    for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) {
      const t = B.tiles[(y * w + x) * 3];
      let g = groups.get(t); if (!g) groups.set(t, g = []);
      g.push(x, y);
    }
    for (const [t, cells] of groups) {
      c.fillStyle = patternFor(c, t);
      for (let k = 0; k < cells.length; k += 2) c.fillRect(cells[k] * T, cells[k + 1] * T, T, T);
    }
    if (!ed.layers.shade) return;
    // light from the top of the screen: a tile higher than its neighbour towards the top (x + 1, y - 1)
    // is lit, lower is dark, plus a little per level
    for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) {
      const e = B.tiles[(y * w + x) * 3 + 1];
      const nx = Math.min(w - 1, x + 1), ny = Math.max(0, y - 1);
      const up = B.tiles[(ny * w + nx) * 3 + 1];
      const s = (e - up) * 0.16 + e * 0.035;
      if (Math.abs(s) < 0.01) continue;
      c.fillStyle = s > 0 ? `rgba(255,246,220,${Math.min(0.45, s)})` : `rgba(10,6,0,${Math.min(0.5, -s)})`;
      c.fillRect(x * T, y * T, T, T);
    }
  }

  // ------------------------------------------------------------------ view
  function sizeCanvas() {
    if (!ed) return;
    const r = ed.canvas.parentElement.getBoundingClientRect();
    const dpr = window.devicePixelRatio || 1;
    ed.canvas.width = Math.max(1, Math.round(r.width * dpr));
    ed.canvas.height = Math.max(1, Math.round(r.height * dpr));
    ed.canvas.style.width = r.width + 'px';
    ed.canvas.style.height = r.height + 'px';
    ed.dpr = dpr; ed.cw = r.width; ed.ch = r.height;
  }
  function fitView() {
    const B = ed.scn.body;
    const mw = (B.mapW + B.mapH) * HW, mh = (B.mapW + B.mapH) * HH;
    const z = Math.min(ed.cw / mw, ed.ch / mh) * 0.94;
    ed.view.z = z;
    ed.view.ox = (ed.cw - mw * z) / 2;
    ed.view.oy = ed.ch / 2 - (B.mapH - B.mapW) * HH * z / 2;
  }
  function iso(x, y) {
    const v = ed.view;
    return [(x + y) * HW * v.z + v.ox, (y - x) * HH * v.z + v.oy];
  }
  function fromIso(sx, sy) {
    const v = ed.view;
    const u = (sx - v.ox) / (HW * v.z), w = (sy - v.oy) / (HH * v.z);
    return [(u - w) / 2, (u + w) / 2];
  }
  function centerOn(x, y) {
    const [sx, sy] = iso(x, y);
    ed.view.ox += ed.cw / 2 - sx; ed.view.oy += ed.ch / 2 - sy;
  }

  // ------------------------------------------------------------------ drawing
  function unitColor(sec) {
    if (sec === 0) return host.GAIA_COLOR;
    return host.PLAYER_COLORS[ed.scn.body.startRes[sec - 1].color & 7];
  }

  function draw() {
    if (!ed || !ed.base) return;
    const c = ed.canvas.getContext('2d'), v = ed.view, B = ed.scn.body, T = ed.baseT, dpr = ed.dpr;
    c.setTransform(1, 0, 0, 1, 0, 0);
    c.fillStyle = '#120c07';
    c.fillRect(0, 0, ed.canvas.width, ed.canvas.height);
    c.setTransform(HW * v.z / T * dpr, -HH * v.z / T * dpr, HW * v.z / T * dpr, HH * v.z / T * dpr, v.ox * dpr, v.oy * dpr);
    c.imageSmoothingEnabled = v.z * HW / T < 2;
    c.drawImage(ed.base, 0, 0);
    if (ed.layers.grid && v.z > 0.3) {
      c.strokeStyle = 'rgba(0,0,0,.22)'; c.lineWidth = T / (HH * v.z) * 0.6;
      c.beginPath();
      for (let x = 0; x <= B.mapW; x++) { c.moveTo(x * T, 0); c.lineTo(x * T, B.mapH * T); }
      for (let y = 0; y <= B.mapH; y++) { c.moveTo(0, y * T); c.lineTo(B.mapW * T, y * T); }
      c.stroke();
    }
    c.setTransform(dpr, 0, 0, dpr, 0, 0);
    drawUnits(c);
    drawOverlay(c);
  }

  function diamondPath(c, x0, y0, x1, y1) {
    const p = [iso(x0, y0), iso(x1, y0), iso(x1, y1), iso(x0, y1)];
    c.beginPath(); c.moveTo(p[0][0], p[0][1]);
    for (let k = 1; k < 4; k++) c.lineTo(p[k][0], p[k][1]);
    c.closePath();
  }

  function drawUnits(c) {
    const B = ed.scn.body, z = ed.view.z, n = activePlayers();
    const r = Math.max(1.6, Math.min(9, 5 * z));
    for (let sec = 0; sec < B.units.length; sec++) {
      if (sec > n) continue;
      const col = unitColor(sec);
      for (const u of B.units[sec].list) {
        const info = U(u.type);
        const scenery = sec === 0 && isScenery(info);
        if (scenery ? !ed.layers.scenery : !ed.layers.units) continue;
        const [sx, sy] = iso(u.x, u.y);
        if (sx < -80 || sy < -80 || sx > ed.cw + 80 || sy > ed.ch + 80) continue;
        const selected = ed.sel.has(u);
        if (scenery) {
          // a tree crown: dark green disc with a lighter top, so forests read as forests
          const rr = Math.max(1.2, r * 0.75);
          c.beginPath(); c.arc(sx, sy - rr * 0.6, rr, 0, Math.PI * 2);
          c.fillStyle = selected ? '#fff4c8' : '#1d4316'; c.fill();
          if (rr > 2.5 && !selected) { c.beginPath(); c.arc(sx - rr * 0.3, sy - rr, rr * 0.45, 0, Math.PI * 2); c.fillStyle = '#3f7a2a'; c.fill(); }
          continue;
        }
        const building = info && info.type === 80;
        if (building) {
          const [fx, fy] = footprint(info);
          diamondPath(c, u.x - fx, u.y - fy, u.x + fx, u.y + fy);
          c.fillStyle = col; c.globalAlpha = 0.35; c.fill(); c.globalAlpha = 1;
          c.strokeStyle = selected ? '#fff4c8' : col; c.lineWidth = selected ? 2.5 : 1.5; c.stroke();
        }
        const icon = z >= 0.4 ? unitIcon(info) : null;
        if (icon) {
          const s = Math.round(Math.min(44, 30 * z) * (building ? 1.3 : 1));
          c.fillStyle = col; c.fillRect(sx - s / 2 - 2, sy - s / 2 - 2, s + 4, s + 4);
          c.drawImage(icon, sx - s / 2, sy - s / 2, s, s);
          c.strokeStyle = selected ? '#fff4c8' : 'rgba(0,0,0,.7)'; c.lineWidth = selected ? 2.5 : 1;
          c.strokeRect(sx - s / 2 - 2, sy - s / 2 - 2, s + 4, s + 4);
          continue;
        }
        if (building) continue;
        c.beginPath(); c.arc(sx, sy, r, 0, Math.PI * 2);
        c.fillStyle = col; c.fill();
        c.lineWidth = selected ? 2.5 : 1; c.strokeStyle = selected ? '#fff4c8' : 'rgba(0,0,0,.65)'; c.stroke();
      }
    }
  }

  // The open trigger's areas (diamonds), points (pins) and objects (rings), from scntriggers.js.
  function drawTriggerOverlay(c) {
    const o = ed.trigOverlay;
    if (!o) return;
    for (const [x1, y1, x2, y2, col] of o.areas) {
      diamondPath(c, Math.min(x1, x2), Math.min(y1, y2), Math.max(x1, x2) + 1, Math.max(y1, y2) + 1);
      c.fillStyle = col; c.globalAlpha = 0.18; c.fill(); c.globalAlpha = 1;
      c.strokeStyle = col; c.lineWidth = 2; c.setLineDash([6, 4]); c.stroke(); c.setLineDash([]);
    }
    for (const [x, y] of o.points) {
      const [sx, sy] = iso(x + 0.5, y + 0.5);
      c.beginPath(); c.moveTo(sx, sy); c.lineTo(sx - 7, sy - 18); c.lineTo(sx + 7, sy - 18); c.closePath();
      c.fillStyle = '#ffcf6e'; c.fill(); c.strokeStyle = '#3a2200'; c.lineWidth = 1.5; c.stroke();
    }
    if (o.ids.size) {
      for (const s of ed.scn.body.units) for (const u of s.list) {
        if (!o.ids.has(u.id)) continue;
        const [sx, sy] = iso(u.x, u.y);
        c.beginPath(); c.arc(sx, sy, Math.max(8, 14 * ed.view.z), 0, Math.PI * 2);
        c.strokeStyle = '#7ec8ff'; c.lineWidth = 2.5; c.stroke();
      }
    }
  }

  function drawOverlay(c) {
    drawTriggerOverlay(c);
    const h = ed.hover;
    if (ed.picking && h && h.tile) {
      if (ed.picking.kind === 'area' && ed.picking.start) {
        const [ax, ay] = ed.picking.start, [bx, by] = h.tile;
        diamondPath(c, Math.min(ax, bx), Math.min(ay, by), Math.max(ax, bx) + 1, Math.max(ay, by) + 1);
      } else diamondPath(c, h.tile[0], h.tile[1], h.tile[0] + 1, h.tile[1] + 1);
      c.fillStyle = 'rgba(255,207,110,.25)'; c.fill(); c.strokeStyle = '#ffcf6e'; c.lineWidth = 2; c.stroke();
      return;
    }
    if (ed.box) {
      const b = ed.box;
      c.strokeStyle = '#fff4c8'; c.lineWidth = 1; c.setLineDash([4, 3]);
      c.strokeRect(Math.min(b.x0, b.x1), Math.min(b.y0, b.y1), Math.abs(b.x1 - b.x0), Math.abs(b.y1 - b.y0));
      c.setLineDash([]);
    }
    if (!h || !h.pos) return;
    const [fx, fy] = h.pos;
    if (ed.tool === 'terrain' || ed.tool === 'elev' || ed.tool === 'erase') {
      const [x0, y0, x1, y1] = brushRect(fx, fy);
      diamondPath(c, x0, y0, x1 + 1, y1 + 1);
      c.strokeStyle = ed.tool === 'erase' ? '#ff8a7a' : '#fff4c8'; c.lineWidth = 1.5; c.stroke();
    } else if (ed.tool === 'units' && ed.place.type != null) {
      const g = ghost(fx, fy);
      if (!g) return;
      const info = U(ed.place.type), [hx, hy] = footprint(info);
      diamondPath(c, g.x - hx, g.y - hy, g.x + hx, g.y + hy);
      c.fillStyle = g.ok ? 'rgba(120,230,120,.35)' : 'rgba(240,80,60,.45)'; c.fill();
      c.strokeStyle = g.ok ? '#bff5b0' : '#ff9a8a'; c.lineWidth = 1.5; c.stroke();
      const icon = unitIcon(info);
      if (icon) {
        const [sx, sy] = iso(g.x, g.y), s = Math.round(Math.max(18, Math.min(44, 30 * ed.view.z)));
        c.globalAlpha = 0.85; c.drawImage(icon, sx - s / 2, sy - s / 2, s, s); c.globalAlpha = 1;
      }
    } else if (h.tile) {
      diamondPath(c, h.tile[0], h.tile[1], h.tile[0] + 1, h.tile[1] + 1);
      c.strokeStyle = 'rgba(255,240,190,.9)'; c.lineWidth = 1.5; c.stroke();
    }
  }

  const iconImgs = new Map();
  function unitIcon(info) {
    if (!info || !(info.icon >= 0) || !window.GameData) return null;
    const sheet = info.type === 80 ? GameData.BUILDING_SHEET : GameData.UNIT_SHEET;
    const key = sheet + ':' + info.icon;
    if (!iconImgs.has(key)) {
      iconImgs.set(key, null);
      GameData.interfaceFrameUrl(sheet, info.icon).then((url) => {
        if (!url) return;
        const img = new Image();
        img.onload = () => { iconImgs.set(key, img); if (ed) draw(); };
        img.src = url;
      });
    }
    return iconImgs.get(key);
  }

  function drawMini() {
    if (!ed || !ed.base) return;
    const m = ed.mini, c = m.getContext('2d'), B = ed.scn.body, T = ed.baseT;
    const mw = (B.mapW + B.mapH) * HW, mh = (B.mapW + B.mapH) * HH;
    const z = Math.min(m.width / mw, m.height / mh);
    const ox = (m.width - mw * z) / 2, oy = m.height / 2 - (B.mapH - B.mapW) * HH * z / 2;
    ed.miniView = { z, ox, oy };
    c.setTransform(1, 0, 0, 1, 0, 0);
    c.clearRect(0, 0, m.width, m.height);
    c.setTransform(HW * z / T, -HH * z / T, HW * z / T, HH * z / T, ox, oy);
    c.imageSmoothingEnabled = true;
    c.drawImage(ed.base, 0, 0);
    c.setTransform(1, 0, 0, 1, 0, 0);
    const n = activePlayers();
    for (let sec = 1; sec <= n && sec < B.units.length; sec++) {
      c.fillStyle = unitColor(sec);
      for (const u of B.units[sec].list) c.fillRect((u.x + u.y) * HW * z + ox - 1, (u.y - u.x) * HH * z + oy - 1, 2.5, 2.5);
    }
    const v = ed.view, k = z / v.z;
    c.strokeStyle = '#fff4c8'; c.lineWidth = 1;
    c.strokeRect(ox + (-v.ox) * k, oy + (-v.oy) * k, ed.cw * k, ed.ch * k);
  }

  // ------------------------------------------------------------------ occupancy (whole-tile objects)
  // Map tile -> objects standing on it (buildings and Gaia objects), rebuilt when units changed.
  function occupancy() {
    if (!ed.occDirty && ed.occ) return ed.occ;
    const B = ed.scn.body, occ = new Map();
    B.units.forEach((s) => s.list.forEach((u) => {
      const info = U(u.type);
      if (!isTileObject(info)) return;
      const [hx, hy] = footprint(info);
      for (let y = Math.floor(u.y - hy + 0.01); y < u.y + hy - 0.01; y++)
        for (let x = Math.floor(u.x - hx + 0.01); x < u.x + hx - 0.01; x++) {
          const k = y * B.mapW + x;
          const a = occ.get(k); if (a) a.push(u); else occ.set(k, [u]);
        }
    }));
    ed.occ = occ; ed.occDirty = false;
    return occ;
  }

  // Where a new object of the chosen type would go for the cursor at (fx, fy), and whether it fits.
  function ghost(fx, fy) {
    const info = U(ed.place.type);
    if (!info) return null;
    const B = ed.scn.body;
    let x = fx, y = fy;
    if (isTileObject(info)) {
      const [hx, hy] = footprint(info);
      const w = Math.max(1, Math.round(hx * 2)), h = Math.max(1, Math.round(hy * 2));
      x = (w % 2 ? Math.floor(fx) + 0.5 : Math.round(fx));
      y = (h % 2 ? Math.floor(fy) + 0.5 : Math.round(fy));
    } else { x = Math.round(fx * 20) / 20; y = Math.round(fy * 20) / 20; }
    return { x, y, ok: fits(info, x, y) };
  }
  function fits(info, x, y, ignore) {
    const B = ed.scn.body, [hx, hy] = footprint(info);
    if (x - hx < -0.01 || y - hy < -0.01 || x + hx > B.mapW + 0.01 || y + hy > B.mapH + 0.01) return false;
    if (!isTileObject(info)) return true;
    const occ = occupancy();
    for (let ty = Math.floor(y - hy + 0.01); ty < y + hy - 0.01; ty++)
      for (let tx = Math.floor(x - hx + 0.01); tx < x + hx - 0.01; tx++) {
        const a = occ.get(ty * B.mapW + tx);
        if (a && a.some(o => !ignore || !ignore.has(o))) return false;
      }
    return true;
  }

  // ------------------------------------------------------------------ unit changes (all undoable)
  function addUnit(u, sec) { ed.scn.body.units[sec].list.push(u); ed.secOf.set(u, sec); ed.occDirty = true; }
  function removeUnit(u) {
    const sec = ed.secOf.get(u), list = ed.scn.body.units[sec].list, i = list.indexOf(u);
    if (i >= 0) list.splice(i, 1);
    ed.sel.delete(u); ed.occDirty = true;
    return sec;
  }
  function newUnit(type, x, y, rot) {
    const B = ed.scn.body, info = U(type);
    const tx = Math.min(B.mapW - 1, Math.max(0, Math.floor(x))), ty = Math.min(B.mapH - 1, Math.max(0, Math.floor(y)));
    const elev = B.tiles[tileIdx(tx, ty) + 1];
    const variant = info && info.type < 70 && info.type !== 80;
    return { x, y, z: elev, id: B.nextUnitId++, type, state: 2,
      rotation: variant ? Math.floor(Math.random() * 4) : (rot || 0), frame: 0, garrison: -1 };
  }
  // One undo step: `adds` [{u, sec}], `removes` [u], `moves` [{u, x, y, sec?, rotation?}] (new values).
  function unitsChange(label, adds, removes, moves) {
    const rem = removes.map(u => ({ u, sec: ed.secOf.get(u) }));
    const mv = moves.map(m => ({ u: m.u, to: m, from: { x: m.u.x, y: m.u.y, sec: ed.secOf.get(m.u), rotation: m.u.rotation } }));
    const setTo = (u, s) => {
      u.x = s.x; u.y = s.y; if (s.rotation != null) u.rotation = s.rotation;
      if (s.sec != null && s.sec !== ed.secOf.get(u)) { removeUnit(u); addUnit(u, s.sec); }
      ed.occDirty = true;
    };
    host.change(label,
      () => { adds.forEach(a => addUnit(a.u, a.sec)); rem.forEach(r => removeUnit(r.u)); mv.forEach(m => setTo(m.u, m.to)); },
      () => { adds.forEach(a => removeUnit(a.u)); rem.forEach(r => addUnit(r.u, r.sec)); mv.forEach(m => setTo(m.u, m.from)); },
      () => { draw(); drawMini(); });
  }

  // ------------------------------------------------------------------ terrain and elevation strokes
  function brushRect(fx, fy) {
    const n = ed.brush.size, B = ed.scn.body;
    const x0 = Math.floor(fx) - Math.floor((n - 1) / 2), y0 = Math.floor(fy) - Math.floor((n - 1) / 2);
    return [Math.max(0, x0), Math.max(0, y0), Math.min(B.mapW - 1, x0 + n - 1), Math.min(B.mapH - 1, y0 + n - 1)];
  }
  function brushTiles(fx, fy) {
    const [x0, y0, x1, y1] = brushRect(fx, fy), out = [];
    const cx = (x0 + x1 + 1) / 2, cy = (y0 + y1 + 1) / 2, r = ed.brush.size / 2;
    for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) {
      if (ed.brush.round && ed.brush.size > 2 && (x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2 > r * r + 0.25) continue;
      out.push(x, y);
    }
    return out;
  }

  // A stroke collects every tile and unit it changed, so one drag is one undo step.
  function strokeBegin(label) {
    ed.stroke = { label, tiles: new Map(), adds: [], removes: [], touched: new Set(), bbox: [1e9, 1e9, -1, -1] };
  }
  function strokeTile(x, y, t, e) {
    const i = tileIdx(x, y), B = ed.scn.body, s = ed.stroke;
    if (!s.tiles.has(i)) s.tiles.set(i, [B.tiles[i], B.tiles[i + 1]]);
    if (t != null) B.tiles[i] = t;
    if (e != null) B.tiles[i + 1] = e;
    const b = s.bbox; if (x < b[0]) b[0] = x; if (y < b[1]) b[1] = y; if (x > b[2]) b[2] = x; if (y > b[3]) b[3] = y;
  }
  function strokeEnd() {
    const s = ed.stroke; ed.stroke = null;
    if (!s || (!s.tiles.size && !s.adds.length && !s.removes.length)) return;
    const B = ed.scn.body;
    const after = new Map();
    for (const i of s.tiles.keys()) after.set(i, [B.tiles[i], B.tiles[i + 1]]);
    const bb = s.bbox;
    const redraw = () => { if (bb[2] >= 0) drawTiles(bb[0] - 1, bb[1] - 1, bb[2] + 1, bb[3] + 1); draw(); drawMini(); };
    // already applied while painting: record it without applying again
    let first = true;
    host.change(s.label, () => {
      if (first) { first = false; return; }
      for (const [i, v] of after) { B.tiles[i] = v[0]; B.tiles[i + 1] = v[1]; }
      s.adds.forEach(a => addUnit(a.u, a.sec)); s.removes.forEach(r => removeUnit(r.u));
    }, () => {
      for (const [i, v] of s.tiles) { B.tiles[i] = v[0]; B.tiles[i + 1] = v[1]; }
      s.adds.forEach(a => removeUnit(a.u)); s.removes.forEach(r => addUnit(r.u, r.sec));
    }, redraw);
  }

  function paintTerrain(fx, fy) {
    const B = ed.scn.body, t = ed.brush.terrain, tr = terrains()[t];
    const forestTree = ed.brush.forest && tr && tr.tree > 0 && tr.tree_density >= 100 ? tr.tree : -1;
    const cells = brushTiles(fx, fy);
    const occ = occupancy();
    for (let k = 0; k < cells.length; k += 2) {
      const x = cells[k], y = cells[k + 1], i = tileIdx(x, y);
      if (B.tiles[i] === t) continue;
      strokeTile(x, y, t, null);
      // trees of the old forest go; a forest terrain gets one tree per tile (the game's editor does the same)
      const here = occ.get(y * B.mapW + x) || [];
      for (const u of here) {
        const info = U(u.type);
        if (info && info.class === 15 && ed.secOf.get(u) === 0) {
          ed.stroke.removes.push({ u, sec: 0 }); removeUnit(u);
        }
      }
      // a tile with anything else on it (a building, a mine) gets no tree
      const blocked = here.some(u => !(U(u.type) && U(u.type).class === 15 && ed.secOf.get(u) === 0));
      if (forestTree >= 0 && !blocked && Math.random() * 1000 < tr.tree_density) {
        const u = newUnit(forestTree, x + 0.5, y + 0.5); addUnit(u, 0); ed.stroke.adds.push({ u, sec: 0 });
      }
    }
    ensureTextures([t]);
    const [x0, y0, x1, y1] = brushRect(fx, fy);
    drawTiles(x0 - 1, y0 - 1, x1 + 1, y1 + 1);
  }

  // Elevation: raise / lower once per tile per stroke, set to a level, or smooth. Afterwards neighbours are
  // pulled along so no two touching tiles differ by more than 1 level (the game's editor keeps that rule).
  function paintElevation(fx, fy) {
    const B = ed.scn.body, cells = brushTiles(fx, fy), s = ed.stroke, changed = [];
    const mode = ed.brush.elevMode;
    for (let k = 0; k < cells.length; k += 2) {
      const x = cells[k], y = cells[k + 1], i = tileIdx(x, y), e = B.tiles[i + 1];
      let ne = e;
      if (mode === 'raise' || mode === 'lower') {
        if (s.touched.has(i)) continue;
        s.touched.add(i);
        ne = mode === 'raise' ? Math.min(MAX_ELEV, e + 1) : Math.max(0, e - 1);
      } else if (mode === 'level') ne = ed.brush.level;
      else if (mode === 'smooth') {
        let sum = 0, n = 0;
        for (let dy = -1; dy <= 1; dy++) for (let dx = -1; dx <= 1; dx++) {
          if (!inMap(x + dx, y + dy)) continue;
          sum += B.tiles[tileIdx(x + dx, y + dy) + 1]; n++;
        }
        ne = Math.round(sum / n);
      }
      if (ne !== e) { strokeTile(x, y, null, ne); changed.push(x, y); }
    }
    const bb = settleSlopes(changed);
    const [x0, y0, x1, y1] = brushRect(fx, fy);
    drawTiles(Math.min(x0, bb[0]) - 1, Math.min(y0, bb[1]) - 1, Math.max(x1, bb[2]) + 1, Math.max(y1, bb[3]) + 1);
  }
  function settleSlopes(seed) {
    const B = ed.scn.body, queue = seed.slice(), bb = [1e9, 1e9, -1, -1];
    let guard = 0;
    while (queue.length && guard++ < 200000) {
      const y = queue.pop(), x = queue.pop();
      const e = B.tiles[tileIdx(x, y) + 1];
      for (let dy = -1; dy <= 1; dy++) for (let dx = -1; dx <= 1; dx++) {
        const nx = x + dx, ny = y + dy;
        if ((!dx && !dy) || !inMap(nx, ny)) continue;
        const ni = tileIdx(nx, ny), ne = B.tiles[ni + 1];
        let want = ne;
        if (ne > e + 1) want = e + 1; else if (ne < e - 1) want = e - 1;
        if (want === ne) continue;
        strokeTile(nx, ny, null, want);
        queue.push(nx, ny);
        if (nx < bb[0]) bb[0] = nx; if (ny < bb[1]) bb[1] = ny; if (nx > bb[2]) bb[2] = nx; if (ny > bb[3]) bb[3] = ny;
      }
    }
    return bb;
  }

  function eraseAt(fx, fy) {
    const B = ed.scn.body, [x0, y0, x1, y1] = brushRect(fx, fy), s = ed.stroke;
    for (let sec = 0; sec < B.units.length; sec++) {
      if (sec > 0 && !ed.brush.eraseAll) continue;
      for (const u of B.units[sec].list.slice()) {
        if (u.x < x0 || u.x > x1 + 1 || u.y < y0 || u.y > y1 + 1) continue;
        s.removes.push({ u, sec }); removeUnit(u);
      }
    }
  }

  // ------------------------------------------------------------------ pointer
  function wireCanvas() {
    const cv = ed.canvas;
    let drag = null;
    cv.addEventListener('contextmenu', e => e.preventDefault());
    cv.addEventListener('pointerdown', (e) => {
      try { cv.setPointerCapture(e.pointerId); } catch (err) { /* synthetic events (tests) have no active pointer */ }
      cv.focus({ preventScroll: true });
      const [fx, fy] = fromIso(e.offsetX, e.offsetY);
      const pan = e.button === 1 || e.button === 2 || ed.spaceDown;
      drag = { x: e.offsetX, y: e.offsetY, ox: ed.view.ox, oy: ed.view.oy, moved: false, pan, fx, fy, mode: pan ? 'pan' : null };
      if (pan) return;
      if (e.button !== 0) return;
      if (ed.picking) {
        const tx = Math.floor(fx), ty = Math.floor(fy);
        if (!inMap(tx, ty)) return;
        if (ed.picking.kind === 'point') { finishPick([tx, ty]); return; }
        ed.picking.start = [tx, ty]; drag.mode = 'pickarea'; return;
      }
      if (ed.tool === 'terrain') { strokeBegin('Paint terrain'); paintTerrain(fx, fy); drag.mode = 'stroke'; draw(); }
      else if (ed.tool === 'elev') { strokeBegin('Change elevation'); paintElevation(fx, fy); drag.mode = 'stroke'; draw(); }
      else if (ed.tool === 'erase') { strokeBegin('Erase objects'); eraseAt(fx, fy); drag.mode = 'stroke'; draw(); }
      else if (ed.tool === 'units') { placeAt(fx, fy); drag.mode = 'place'; }
      else {
        const hit = unitAt(e.offsetX, e.offsetY, fx, fy);
        if (hit && ed.sel.has(hit) && !e.shiftKey) drag.mode = 'move';
        else if (hit) {
          if (e.shiftKey) { if (ed.sel.has(hit)) ed.sel.delete(hit); else ed.sel.add(hit); }
          else { ed.sel.clear(); ed.sel.add(hit); }
          drag.mode = 'move'; selectionChanged();
        } else {
          if (!e.shiftKey) { ed.sel.clear(); selectionChanged(); }
          drag.mode = 'box'; ed.box = { x0: e.offsetX, y0: e.offsetY, x1: e.offsetX, y1: e.offsetY };
        }
      }
    });
    cv.addEventListener('pointermove', (e) => {
      const [fx, fy] = fromIso(e.offsetX, e.offsetY);
      hover(e.offsetX, e.offsetY, fx, fy);
      if (!drag) return;
      const dx = e.offsetX - drag.x, dy = e.offsetY - drag.y;
      if (Math.abs(dx) + Math.abs(dy) > 3) drag.moved = true;
      if (drag.mode === 'pan') {
        if (drag.moved) { ed.view.ox = drag.ox + dx; ed.view.oy = drag.oy + dy; draw(); drawMini(); }
      } else if (drag.mode === 'stroke') {
        // fill the gap since the last event so a fast drag paints a line, not dots
        const lx = drag.lx == null ? drag.fx : drag.lx, ly = drag.ly == null ? drag.fy : drag.ly;
        const dist = Math.hypot(fx - lx, fy - ly), step = Math.max(0.5, ed.brush.size / 3);
        const n = Math.max(1, Math.ceil(dist / step));
        for (let k = 1; k <= n; k++) {
          const px = lx + (fx - lx) * k / n, py = ly + (fy - ly) * k / n;
          if (ed.tool === 'terrain') paintTerrain(px, py);
          else if (ed.tool === 'elev') paintElevation(px, py);
          else eraseAt(px, py);
        }
        drag.lx = fx; drag.ly = fy;
        draw();
      } else if (drag.mode === 'box') {
        ed.box.x1 = e.offsetX; ed.box.y1 = e.offsetY; draw();
      } else if (drag.mode === 'move' && drag.moved) {
        drag.dxT = fx - drag.fx; drag.dyT = fy - drag.fy;
        previewMove(drag);
      } else if (drag.mode === 'place' && drag.moved && e.shiftKey) {
        placeAt(fx, fy, true);    // Shift + drag: a line of objects
      }
    });
    const end = (e) => {
      const d = drag; drag = null;
      if (!d) return;
      if (d.mode === 'pickarea' && ed.picking) {
        const [fx, fy] = fromIso(e.offsetX, e.offsetY), B = ed.scn.body;
        const bx = Math.min(B.mapW - 1, Math.max(0, Math.floor(fx))), by = Math.min(B.mapH - 1, Math.max(0, Math.floor(fy)));
        const [ax, ay] = ed.picking.start;
        finishPick([Math.min(ax, bx), Math.min(ay, by), Math.max(ax, bx), Math.max(ay, by)]);
        return;
      }
      if (d.mode === 'stroke') { strokeEnd(); drawMini(); }
      else if (d.mode === 'box') {
        const b = ed.box; ed.box = null;
        if (d.moved) boxSelect(b, e.shiftKey);
        draw();
      } else if (d.mode === 'move') {
        if (d.moved) commitMove(d); else draw();
      }
    };
    cv.addEventListener('pointerup', end);
    cv.addEventListener('pointercancel', end);
    cv.addEventListener('pointerleave', () => { if (!drag) { ed.hover = null; draw(); status(); } });
    cv.addEventListener('wheel', (e) => {
      e.preventDefault();
      const f = Math.exp(-e.deltaY * 0.0015);
      const z = Math.max(0.05, Math.min(4, ed.view.z * f));
      const k = z / ed.view.z;
      ed.view.ox = e.offsetX - (e.offsetX - ed.view.ox) * k;
      ed.view.oy = e.offsetY - (e.offsetY - ed.view.oy) * k;
      ed.view.z = z;
      draw(); drawMini(); status();
    }, { passive: false });
    ed.mini.addEventListener('pointerdown', (e) => {
      const mv = ed.miniView; if (!mv) return;
      const u = (e.offsetX - mv.ox) / (HW * mv.z), w = (e.offsetY - mv.oy) / (HH * mv.z);
      centerOn((u - w) / 2, (u + w) / 2);
      draw(); drawMini();
    });
  }

  function unitAt(sx, sy, fx, fy) {
    const B = ed.scn.body, n = activePlayers();
    let best = null, bd = 14 * 14;
    for (let sec = 0; sec < B.units.length; sec++) {
      if (sec > n) continue;
      for (const u of B.units[sec].list) {
        const info = U(u.type);
        const scenery = sec === 0 && isScenery(info);
        if (scenery ? !ed.layers.scenery : !ed.layers.units) continue;
        if (info && info.type === 80) {
          const [hx, hy] = footprint(info);
          if (Math.abs(fx - u.x) <= hx && Math.abs(fy - u.y) <= hy) return u;
          continue;
        }
        const [ux, uy] = iso(u.x, u.y);
        const d = (ux - sx) ** 2 + (uy - sy) ** 2 + (scenery ? 60 : 0);
        if (d < bd) { bd = d; best = u; }
      }
    }
    return best;
  }

  function boxSelect(b, add) {
    if (!add) ed.sel.clear();
    const x0 = Math.min(b.x0, b.x1), x1 = Math.max(b.x0, b.x1), y0 = Math.min(b.y0, b.y1), y1 = Math.max(b.y0, b.y1);
    const B = ed.scn.body, n = activePlayers();
    // a box over players' objects ignores Gaia scenery, so trees are not swept up with an army
    let gotPlayers = false;
    const hits = [];
    for (let sec = 0; sec < B.units.length; sec++) {
      if (sec > n) continue;
      for (const u of B.units[sec].list) {
        const info = U(u.type);
        const scenery = sec === 0 && isScenery(info);
        if (scenery ? !ed.layers.scenery : !ed.layers.units) continue;
        const [sx, sy] = iso(u.x, u.y);
        if (sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1) { hits.push([u, sec]); if (sec) gotPlayers = true; }
      }
    }
    for (const [u, sec] of hits) if (!gotPlayers || sec) ed.sel.add(u);
    selectionChanged();
  }

  function moveDelta(d) {
    // whole tiles when a building or Gaia object moves, so footprints stay on the grid
    const tileSnap = [...ed.sel].some(u => isTileObject(U(u.type)));
    return tileSnap ? [Math.round(d.dxT || 0), Math.round(d.dyT || 0)] : [Math.round((d.dxT || 0) * 20) / 20, Math.round((d.dyT || 0) * 20) / 20];
  }
  function previewMove(d) {
    const [dx, dy] = moveDelta(d);
    if (!d.orig) d.orig = new Map([...ed.sel].map(u => [u, [u.x, u.y]]));
    for (const [u, [x, y]] of d.orig) { u.x = x + dx; u.y = y + dy; }
    draw();
  }
  function commitMove(d) {
    if (!d.orig) return;
    const [dx, dy] = moveDelta(d);
    const B = ed.scn.body;
    // put them back, then move as one undo step (refused when an object would leave the map or overlap)
    for (const [u, [x, y]] of d.orig) { u.x = x; u.y = y; }
    ed.occDirty = true;
    const ok = [...d.orig.keys()].every(u => {
      const info = U(u.type), nx = u.x + dx, ny = u.y + dy, [hx, hy] = footprint(info);
      if (nx - hx < -0.01 || ny - hy < -0.01 || nx + hx > B.mapW + 0.01 || ny + hy > B.mapH + 0.01) return false;
      return !isTileObject(info) || fits(info, nx, ny, ed.sel);
    });
    if (!ok) { window.Scriptorium.showToast('Does not fit there', 'error', 1500); draw(); return; }
    if (!dx && !dy) { draw(); return; }
    unitsChange('Move', [], [], [...d.orig.keys()].map(u => ({ u, x: u.x + dx, y: u.y + dy })));
  }

  function placeAt(fx, fy, line) {
    if (ed.place.type == null) { window.Scriptorium.showToast('Pick a unit or building in the list first', 'info', 2000); return; }
    const g = ghost(fx, fy);
    if (!g || !g.ok) return;
    if (line && ed.lastPlace && Math.abs(ed.lastPlace[0] - g.x) < 0.9 && Math.abs(ed.lastPlace[1] - g.y) < 0.9) return;
    const owner = Math.min(ed.place.owner, activePlayers());
    const u = newUnit(ed.place.type, g.x, g.y, ed.place.rot);
    unitsChange('Place ' + (U(ed.place.type).name || 'object'), [{ u, sec: owner }], [], []);
    ed.lastPlace = [g.x, g.y];
  }

  function hover(sx, sy, fx, fy) {
    const B = ed.scn.body;
    const tx = Math.floor(fx), ty = Math.floor(fy);
    ed.hover = { pos: [fx, fy], tile: inMap(tx, ty) ? [tx, ty] : null, unit: ed.tool === 'select' ? unitAt(sx, sy, fx, fy) : null };
    draw(); status();
  }

  function status() {
    if (!ed) return;
    const st = (k) => ed.root.querySelector(`[data-s="${k}"]`);
    const B = ed.scn.body, h = ed.hover;
    if (h && h.tile) {
      const [x, y] = h.tile, i = tileIdx(x, y);
      st('tile').textContent = `${x}, ${y} · ${host.terrainName(B.tiles[i])} · elevation ${B.tiles[i + 1]}`;
    } else st('tile').textContent = '';
    if (h && h.unit) {
      const u = h.unit, info = U(u.type), sec = ed.secOf.get(u);
      st('unit').textContent = `${info ? info.name || info.internal : 'unit ' + u.type} (${sec ? 'player ' + sec : 'Gaia'})`;
    } else st('unit').textContent = '';
    st('zoom').textContent = Math.round(ed.view.z * 100) + '%';
  }

  function selectionChanged() { draw(); if (ed.tab === 'map') host.refreshPanel(); }

  // ------------------------------------------------------------------ keys (return true when used)
  function onKey(e, inField) {
    if (inField) return false;
    const k = e.key.toLowerCase();
    if (e.type === 'keyup') { if (e.key === ' ') ed.spaceDown = false; return false; }
    if (e.key === ' ') { ed.spaceDown = true; return true; }
    if ((e.ctrlKey || e.metaKey || e.altKey) && !/^Bracket/.test(e.code)) return false;
    const tools = { v: 'select', t: 'terrain', e: 'elev', u: 'units', x: 'erase' };
    if (tools[k]) { setTool(tools[k]); return true; }
    if ((e.key === 'Delete' || e.key === 'Backspace') && ed.sel.size) { deleteSelection(); return true; }
    if (k === 'r') { rotate(e.shiftKey ? -1 : 1); return true; }
    // [ and ] (also by key position, for keyboards where they need AltGr)
    const smaller = e.key === '[' || e.code === 'BracketLeft', bigger = e.key === ']' || e.code === 'BracketRight';
    if (smaller || bigger) {
      ed.brush.size = Math.max(1, Math.min(25, ed.brush.size + (bigger ? 1 : -1)));
      host.refreshPanel(); draw(); return true;
    }
    if (e.key === 'Escape') {
      if (ed.picking) { cancelPick(); return true; }
      if (ed.sel.size) { ed.sel.clear(); selectionChanged(); return true; }
      if (ed.tool !== 'select') { setTool('select'); return true; }
      return false;
    }
    return false;
  }

  function setTool(t) {
    ed.tool = t;
    ed.root.querySelectorAll('.scne-tool').forEach(b => b.classList.toggle('active', b.dataset.tool === t));
    ed.canvas.dataset.tool = t;
    if (ed.tab !== 'map') host.showTab('map'); else host.refreshPanel();
    draw();
  }

  function deleteSelection() {
    const list = [...ed.sel];
    if (!list.length) return;
    unitsChange(`Delete ${list.length} object${list.length === 1 ? '' : 's'}`, [], list, []);
    ed.sel.clear(); selectionChanged();
  }
  function rotate(dir) {
    if (ed.tool === 'units') { ed.place.rot = ((ed.place.rot || 0) + dir * Math.PI / 4 + Math.PI * 2) % (Math.PI * 2); return; }
    const list = [...ed.sel].filter(u => { const i = U(u.type); return i && i.type >= 70 && i.type !== 80; });
    if (!list.length) return;
    unitsChange('Turn', [], [], list.map(u => ({ u, x: u.x, y: u.y, rotation: Math.round(((u.rotation + dir * Math.PI / 4) % (Math.PI * 2) + Math.PI * 2) % (Math.PI * 2) * 100) / 100 })));
  }
  function setOwner(sec) {
    const list = [...ed.sel];
    if (!list.length) return;
    unitsChange('Change owner', [], [], list.map(u => ({ u, x: u.x, y: u.y, sec })));
    host.refreshPanel();
  }

  // ------------------------------------------------------------------ Map panel
  const TOOL_LIST = [
    ['select', 'Select', 'V', '<path d="M5 3l12 9-5 1 3 6-2 1-3-6-4 4z"/>'],
    ['terrain', 'Terrain', 'T', '<path d="M4 19c4-1 5-6 9-8s5-6 7-8"/><path d="M14 4l6 6"/><circle cx="6" cy="18" r="2"/>'],
    ['elev', 'Hills', 'E', '<path d="M2 19l6-9 4 5 3-4 7 8z"/>'],
    ['units', 'Units', 'U', '<circle cx="12" cy="7" r="3"/><path d="M6 20c0-4 2.5-7 6-7s6 3 6 7"/><path d="M19 3v6M16 6h6"/>'],
    ['erase', 'Erase', 'X', '<path d="M4 15l8-8 7 7-6 6H8z"/><path d="M9 20h11"/>'],
  ];
  function toolbarHtml() {
    return `<div class="scne-tools" role="toolbar" aria-label="Map tools">${TOOL_LIST.map(([id, l, key, svg]) =>
      `<button type="button" class="scne-tool${ed.tool === id ? ' active' : ''}" data-tool="${id}" title="${l} (${key})">
        <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round">${svg}</svg><span>${l}</span></button>`).join('')}</div>`;
  }

  function panelHtml() {
    const sec = host.section;
    let html = toolbarHtml();
    if (ed.tool === 'terrain') html += terrainPanel();
    else if (ed.tool === 'elev') html += elevPanel();
    else if (ed.tool === 'units') html += unitsPanel();
    else if (ed.tool === 'erase') html += sec('Erase', `${sizeRow()}
      <label class="scne-check"><input type="checkbox" data-b="eraseAll"${ed.brush.eraseAll ? ' checked' : ''}> Players' units and buildings too</label>
      <p class="field-help">Without it only Gaia objects (trees, mines, animals) go.</p>`);
    else html += selectPanel();
    html += layersHtml();
    return html;
  }

  function sizeRow() {
    return `<label class="form-group scne-inline"><span class="form-label">Brush</span>
      <input type="range" min="1" max="25" value="${ed.brush.size}" data-b="size"><span class="scne-num" data-bsize>${ed.brush.size}</span></label>
      <label class="scne-check"><input type="checkbox" data-b="round"${ed.brush.round ? ' checked' : ''}> Round brush</label>`;
  }

  function terrainPanel() {
    const list = terrains().filter(t => t.enabled && terrainTexture(t.id) && !/^(Reserved|Old |Farm|RFarm|Foundation|Snow Foundat|Water Bridge|Black)/.test(t.name));
    ensureTextures(list.map(t => t.id));
    const items = list.map(t => {
      const img = ed.textures.get(terrainTexture(t.id));
      const style = img ? `background-image:url(${thumb(terrainTexture(t.id), img)})` : `background:${swatchColor(t.id)}`;
      return `<button type="button" class="scne-terr${ed.brush.terrain === t.id ? ' active' : ''}" data-terr="${t.id}" title="${host.esc(t.name)} (${t.id})">
        <span class="scne-terr-sw" style="${style}"></span><span class="scne-terr-name">${host.esc(t.name)}</span></button>`;
    }).join('');
    return host.section('Paint terrain', `${sizeRow()}
      <label class="scne-check"><input type="checkbox" data-b="forest"${ed.brush.forest ? ' checked' : ''}> Forests get their trees</label>
      <div class="scne-terrs">${items}</div>
      <p class="field-help">[ and ] change the brush size. Right-drag or Space-drag moves the map.</p>`);
  }
  const thumbs = new Map();
  function thumb(stem, img) {
    if (!thumbs.has(stem)) {
      const c = document.createElement('canvas'); c.width = c.height = 40;
      c.getContext('2d').drawImage(img, 0, 0, img.width / 4, img.height / 4, 0, 0, 40, 40);
      thumbs.set(stem, c.toDataURL('image/jpeg', 0.8));
    }
    return thumbs.get(stem);
  }

  function elevPanel() {
    const modes = [['raise', 'Raise'], ['lower', 'Lower'], ['level', 'Set level'], ['smooth', 'Smooth']];
    return host.section('Hills', `${sizeRow()}
      <div class="scne-seg">${modes.map(([m, l]) => `<button type="button" class="${ed.brush.elevMode === m ? 'active' : ''}" data-elev="${m}">${l}</button>`).join('')}</div>
      ${ed.brush.elevMode === 'level' ? `<label class="form-group scne-inline"><span class="form-label">Level</span>
        <input type="range" min="0" max="${MAX_ELEV}" value="${ed.brush.level}" data-b="level"><span class="scne-num" data-blevel>${ed.brush.level}</span></label>` : ''}
      <p class="field-help">Raise and Lower change each tile once per drag. Slopes around are adjusted so touching tiles differ by one level at most, as the game needs.</p>`);
  }

  function unitsPanel() {
    const n = activePlayers();
    const owners = [[0, 'Gaia']].concat(Array.from({ length: n }, (_, i) => [i + 1, 'Player ' + (i + 1)]));
    const all = (host.catalog().units || []).filter(u => u.name && !u.hidden);
    const q = ed.place.search.trim().toLowerCase();
    let list = q ? all.filter(u => u.name.toLowerCase().includes(q) || String(u.id) === q || (u.internal || '').toLowerCase().includes(q))
      : all.filter(u => category(u) === ed.place.cat);
    list = list.slice().sort((a, b) => a.name.localeCompare(b.name));
    const shown = list.slice(0, 160);
    const items = shown.map(u => `<button type="button" class="scne-unitbtn${ed.place.type === u.id ? ' active' : ''}" data-ut="${u.id}" title="${host.esc(u.name)} (${u.id})">
      ${window.GameIcons ? GameIcons.unitMarkup(u, 30) : ''}<span>${host.esc(u.name)}</span></button>`).join('');
    return host.section('Place units', `
      <div class="scne-ownerrow">
        <label class="form-group"><span class="form-label">Owner</span>
          <select class="form-select" data-owner>${owners.map(([v, l]) => `<option value="${v}"${v === ed.place.owner ? ' selected' : ''}>${l}</option>`).join('')}</select></label>
        <label class="form-group"><span class="form-label">Search</span>
          <input class="form-input" data-usearch value="${host.esc(ed.place.search)}" placeholder="Name or id"></label>
      </div>
      ${q ? '' : `<div class="scne-chips">${CATEGORIES.map(([c, l]) => `<button type="button" class="${ed.place.cat === c ? 'active' : ''}" data-cat="${c}">${l}</button>`).join('')}</div>`}
      <div class="scne-units">${items || '<p class="field-help">Nothing found.</p>'}</div>
      ${list.length > shown.length ? `<p class="field-help">${list.length - shown.length} more: search to narrow the list.</p>` : ''}
      <p class="field-help">Click the map to place, Shift+drag for a row. R turns soldiers. Red means it does not fit there.</p>`);
  }

  function selectPanel() {
    const B = ed.scn.body;
    const counts = new Map();
    for (let i = 0; i < B.mapW * B.mapH; i++) { const t = B.tiles[i * 3]; counts.set(t, (counts.get(t) || 0) + 1); }
    const nUnits = B.units.reduce((a, s, i) => a + (i ? s.list.length : 0), 0);
    let html = host.section('Map', `<dl class="scne-dl">
        <dt>Size</dt><dd>${B.mapW} &times; ${B.mapH} tiles</dd>
        <dt>Players' objects</dt><dd>${nUnits}</dd>
        <dt>Gaia objects</dt><dd>${B.units[0].list.length}</dd>
        <dt>Triggers</dt><dd>${B.triggers.length}</dd>
      </dl>`);
    if (ed.sel.size) {
      const byType = new Map();
      for (const u of ed.sel) byType.set(u.type, (byType.get(u.type) || 0) + 1);
      const owners = new Set([...ed.sel].map(u => ed.secOf.get(u)));
      const n = activePlayers();
      const ownerOpts = [[0, 'Gaia']].concat(Array.from({ length: n }, (_, i) => [i + 1, 'Player ' + (i + 1)]));
      const one = ed.sel.size === 1 ? [...ed.sel][0] : null;
      const rows = [...byType.entries()].sort((a, b) => b[1] - a[1]).slice(0, 12).map(([t, c]) => {
        const info = U(t);
        return `<li>${info && window.GameIcons ? GameIcons.unitMarkup(info, 26) : ''}<span>${host.esc(info ? info.name || info.internal : 'Unit ' + t)}</span><span class="scne-num">&times;${c}</span></li>`;
      }).join('');
      html += host.section(`Selected`, `<ul class="scne-sellist">${rows}</ul>
        ${one ? `<dl class="scne-dl"><dt>Position</dt><dd>${one.x.toFixed(2)}, ${one.y.toFixed(2)}</dd><dt>Id</dt><dd>${one.id}</dd>${one.garrison >= 0 ? `<dt>Inside</dt><dd>unit ${one.garrison}</dd>` : ''}</dl>` : ''}
        <label class="form-group scne-inline"><span class="form-label">Owner</span>
          <select class="form-select" data-setowner>${owners.size > 1 ? '<option value="" selected>(several)</option>' : ''}${ownerOpts.map(([v, l]) => `<option value="${v}"${owners.size === 1 && owners.has(v) ? ' selected' : ''}>${l}</option>`).join('')}</select></label>
        <div class="scne-row"><button type="button" class="btn btn-wood btn-sm" data-act-rot>Turn (R)</button>
          <button type="button" class="btn btn-ghost btn-sm" data-act-del>Delete (Del)</button></div>`, `${ed.sel.size}`);
    } else {
      html += host.section('Select', `<p class="field-help">Click an object, Shift+click to add, drag a box over several. Drag selected objects to move them; Delete removes them.</p>`);
    }
    const used = [...counts.entries()].sort((a, b) => b[1] - a[1]).slice(0, 10), total = B.mapW * B.mapH;
    html += host.section('Terrain on this map', `<ul class="scne-legend">${used.map(([t, c]) =>
      `<li><span class="scne-swatch" style="background:${swatchColor(t)}"></span>${host.esc(host.terrainName(t))}<span class="scne-num">${Math.max(0.1, Math.round(c / total * 1000) / 10)}%</span></li>`).join('')}</ul>`);
    return html;
  }

  function layersHtml() {
    const layers = [['units', 'Units and buildings'], ['scenery', 'Trees, mines, scenery'], ['shade', 'Elevation shading'], ['grid', 'Tile grid']];
    return host.section('Show', `<div class="scne-checks">${layers.map(([k, l]) =>
      `<label class="scne-check"><input type="checkbox" data-layer="${k}"${ed.layers[k] ? ' checked' : ''}> ${l}</label>`).join('')}</div>`);
  }

  function wirePanel(p) {
    p.querySelectorAll('[data-tool]').forEach(b => b.addEventListener('click', () => setTool(b.dataset.tool)));
    p.querySelectorAll('[data-layer]').forEach(el => el.addEventListener('change', () => {
      ed.layers[el.dataset.layer] = el.checked;
      if (el.dataset.layer === 'shade') buildBase();
      draw();
    }));
    p.querySelectorAll('input[data-b]').forEach(el => el.addEventListener('input', () => {
      const k = el.dataset.b;
      if (el.type === 'checkbox') ed.brush[k] = el.checked;
      else {
        ed.brush[k] = Number(el.value);
        const lab = p.querySelector(k === 'size' ? '[data-bsize]' : '[data-blevel]');
        if (lab) lab.textContent = el.value;
      }
    }));
    p.querySelectorAll('[data-terr]').forEach(b => b.addEventListener('click', () => {
      ed.brush.terrain = Number(b.dataset.terr);
      p.querySelectorAll('[data-terr]').forEach(x => x.classList.toggle('active', x === b));
    }));
    p.querySelectorAll('[data-elev]').forEach(b => b.addEventListener('click', () => { ed.brush.elevMode = b.dataset.elev; host.refreshPanel(); }));
    const ow = p.querySelector('[data-owner]');
    if (ow) ow.addEventListener('change', () => { ed.place.owner = Number(ow.value); });
    const srch = p.querySelector('[data-usearch]');
    if (srch) srch.addEventListener('input', () => {
      ed.place.search = srch.value;
      const pos = srch.selectionStart;
      host.refreshPanel();
      const again = ed.panel.querySelector('[data-usearch]');
      if (again) { again.focus(); again.setSelectionRange(pos, pos); }
    });
    p.querySelectorAll('[data-cat]').forEach(b => b.addEventListener('click', () => { ed.place.cat = b.dataset.cat; host.refreshPanel(); }));
    p.querySelectorAll('[data-ut]').forEach(b => b.addEventListener('click', () => {
      ed.place.type = Number(b.dataset.ut);
      const info = U(ed.place.type), cat = category(info);
      // Gaia things default to Gaia, everything else to the last player picked (player 1 at first)
      if (['trees', 'resources', 'animals', 'other'].includes(cat)) { if (ed.place.owner) ed.place.lastPlayer = ed.place.owner; ed.place.owner = 0; }
      else if (ed.place.owner === 0) ed.place.owner = ed.place.lastPlayer || 1;
      host.refreshPanel();
    }));
    const so = p.querySelector('[data-setowner]');
    if (so) so.addEventListener('change', () => { if (so.value !== '') setOwner(Number(so.value)); });
    const rot = p.querySelector('[data-act-rot]'); if (rot) rot.addEventListener('click', () => rotate(1));
    const del = p.querySelector('[data-act-del]'); if (del) del.addEventListener('click', deleteSelection);
  }

  // ------------------------------------------------------------------ for the trigger editor
  // pick('point' | 'area', cb): the next click (point) or drag (area) on the map gives tile coordinates
  // ([x, y] or [x1, y1, x2, y2], inclusive) to cb. Esc cancels.
  function pick(kind, cb) {
    ed.picking = { kind, cb, start: null };
    ed.canvas.dataset.tool = 'pick';
    const bar = ed.root.querySelector('.scne-pickbar');
    bar.textContent = kind === 'point' ? 'Click a tile on the map (Esc cancels)' : 'Drag over the area on the map (Esc cancels)';
    bar.hidden = false;
  }
  function finishPick(r) { const p = ed.picking; cancelPick(); p.cb(r); draw(); }
  function cancelPick() {
    ed.picking = null; ed.canvas.dataset.tool = ed.tool;
    const bar = ed.root.querySelector('.scne-pickbar'); if (bar) bar.hidden = true;
    draw();
  }
  function selection() { return [...ed.sel]; }
  function selectIds(ids, center) {
    const want = new Set(ids); ed.sel.clear();
    let first = null;
    for (const s of ed.scn.body.units) for (const u of s.list) if (want.has(u.id)) { ed.sel.add(u); if (!first) first = u; }
    if (center && first) { if (ed.view.z < 0.4) ed.view.z = 0.6; centerOn(first.x, first.y); }
    draw(); drawMini();
  }
  function setOverlay(o) { ed.trigOverlay = o; draw(); }

  // Called by the editor after an undo/redo or any change made outside the map (player count, colours).
  function refresh() { ed.occDirty = true; buildBase(); draw(); drawMini(); }

  window.ScnMap = { attach, loadInitial, sizeCanvas, fitView, draw, drawMini, buildBase, refresh, panelHtml, wirePanel, onKey, setTool,
    swatchColor, iso, fromIso, centerOn, pick, cancelPick, selection, selectIds, setOverlay };
})();
