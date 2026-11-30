/**
 * Scriptorium: Sprite Studio - unit graphics from PNG sequences, sprite sheets, GIFs and game SLPs.
 *
 * A full-window workspace over the mod editor (like the scenario editor). Everything runs in the
 * page; the SLP codec and the picture conversion are in spritecodec.js (tested by
 * tools/test_spritecodec.js against tools/slpwrite.py and every SLP of the game).
 *
 *   1 Picture     drop PNG / JPG / WebP files (a sequence), one sprite sheet (columns = frames,
 *                 rows = directions), a GIF or an SLP. Optional: a player colour mask and a shadow
 *                 picture with the same layout.
 *   2 Angles      angle count and mirroring like the game's graphic: an 8-angle unit graphic keeps
 *                 5 directions in its SLP (south, south-west, west, north-west, north) and the game
 *                 mirrors the rest. Pictures are read direction by direction.
 *   3 Anchor      the hotspot (where the unit stands): click the stage; the guide is a game tile and
 *                 the unit's footprint ellipse.
 *   4 Colours     the game palette (spritecodec unit palette), dithering, player colour detection.
 *   5 Shadow      generated (projected + blurred silhouette), from the picture, or a separate one;
 *                 written with the 0x0B shadow command by default: in the hidden test game it is drawn
 *                 see-through like tree and building shadows, while palette 0 (what the game's own
 *                 unit sprites use) is drawn solid dark (2026-11-30, screenshots in the report);
 *                 outline for "behind a building" (the game's rule).
 *   6 Assign      unit + animation from the catalog; the SLP goes to
 *                 <mod>/resources/_common/drs/graphics/<id>.slp (free id from 15000) and the civ json
 *                 gets "graphics" (with frames / angles when they differ from the copied graphic,
 *                 checked against it: GET /api/unit-anims).
 *
 * Game graphics are read only (GET /api/game-file). Opened from the Sprites page, the sprite viewer
 * and Find (Ctrl+K): SpriteStudio.open(opts).
 */
(function () {
  'use strict';

  const S = window.Scriptorium;
  const C = window.SpriteCodec;
  if (!S || !C) return;
  const esc = S.escapeHtml;

  const ANIMS = [['standing', 'Standing'], ['walking', 'Walking'], ['attack', 'Attack'], ['dying', 'Dying'],
    ['decay', 'Decay (corpse)'], ['running', 'Running'], ['standing2', 'Standing 2']];
  const PLAYER_NAMES = ['Blue', 'Red', 'Green', 'Yellow', 'Cyan', 'Purple', 'Grey', 'Orange'];
  const GAME_DIRS = ['_common/drs/gamedata_x2', '_common/drs/gamedata_x1', '_common/drs/graphics'];   // the order the game looks
  const MOD_GFX_DIR = 'resources/_common/drs/graphics';
  const SRC_DIR = 'sprite-src';           // PNG exports saved into the mod (pictures to repaint)
  const TILE_W = 96, TILE_H = 48;         // one game tile on screen at zoom 1
  const FIRST_FREE_SLP = 15000;
  const IMG_RE = /\.(png|jpe?g|webp|bmp)$/i;

  let st = null;      // the open studio

  function defaults() {
    return {
      src: null,         // { kind: 'images'|'sheet'|'gif'|'slp', name, images: [{width,height,data}], sheet: {width,height,data} }
      grid: { cols: 1, rows: 1 },
      scale: 100, smooth: false,
      mask: null, shadowPic: null,   // same shape as src
      angles: 8, mirror: true, frameRate: 0.1, replayDelay: 0,
      anchor: null,      // { x, y } in picture coordinates (each frame)
      guide: 0.2,        // footprint radius in tiles
      opts: {
        dither: 'none', strength: 0.8, metric: 'lab',
        player: { mode: 'magenta', key: [0, 0, 255], tolerance: 60 },
        shadow: { mode: 'generate', style: 'command', angle: 225, length: 0.55, squash: 0.45, blur: 2, opacity: 0.5 },
        outline: true,
      },
      result: null,      // { frames, perDir, stored, error }
      vanilla: null,     // { graphic, frames } for the compare view
      template: null,    // { name, cols, rows, cellW, cellH, hx, hy } from "Use as template"
      view: { mode: 'single', zoom: 2, player: 0, angle: 0, playing: true, speed: 1.5, outline: false, grass: true },
      target: { civ: '', where: 'unit', unit: null, custom: 0, anim: 'walking', slp: null, anims: null },
      editingSlp: null,  // id of a mod SLP that was opened (Save writes back to it)
      busy: false, dirty: false,
    };
  }

  // ------------------------------------------------------------------ helpers
  function modData() { return S.state.currentModData; }
  function catalogUnits() { return (S.state.catalog && S.state.catalog.units) || []; }
  function unitById(id) { return catalogUnits().find(u => u.id === id) || null; }
  function unitLabel(u) { return u ? `${u.name || u.internal || 'Unit'} (${u.id})` : ''; }
  function toast(m, t) { S.showToast(m, t || 'info'); }
  function $(sel) { return st.root.querySelector(sel); }
  function $$(sel) { return Array.from(st.root.querySelectorAll(sel)); }
  function natural(a, b) { return a.localeCompare(b, 'en', { numeric: true, sensitivity: 'base' }); }
  function clamp(v, a, b) { return Math.max(a, Math.min(b, v)); }

  async function palette() { return window.GameData.palette(); }

  async function fileToImage(file) {
    const bmp = await createImageBitmap(file);
    const c = document.createElement('canvas');
    c.width = bmp.width; c.height = bmp.height;
    const ctx = c.getContext('2d', { willReadFrequently: true });
    ctx.drawImage(bmp, 0, 0);
    const d = ctx.getImageData(0, 0, c.width, c.height);
    return { width: c.width, height: c.height, data: d.data };
  }

  function imageCanvas(img) {
    const c = document.createElement('canvas');
    c.width = img.width; c.height = img.height;
    c.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(img.data), img.width, img.height), 0, 0);
    return c;
  }

  function scaled(img, pct, smooth) {
    if (pct === 100) return img;
    const w = Math.max(1, Math.round(img.width * pct / 100)), h = Math.max(1, Math.round(img.height * pct / 100));
    const c = document.createElement('canvas');
    c.width = w; c.height = h;
    const ctx = c.getContext('2d', { willReadFrequently: true });
    ctx.imageSmoothingEnabled = !!smooth;
    ctx.drawImage(imageCanvas(img), 0, 0, w, h);
    return { width: w, height: h, data: ctx.getImageData(0, 0, w, h).data };
  }

  function pngBlob(img) {
    return new Promise(res => imageCanvas(img).toBlob(res, 'image/png'));
  }

  function download(blob, name) {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = name;
    document.body.appendChild(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
  }

  async function gameSlpBytes(slp) {
    for (const dir of GAME_DIRS) {
      try {
        const res = await S.api('/api/game-file?path=' + encodeURIComponent(`${dir}/${slp}.slp`));
        return new Uint8Array(await res.arrayBuffer());
      } catch (_) { /* next folder */ }
    }
    throw new Error(`The game has no ${slp}.slp`);
  }

  async function modFileBytes(path) {
    const res = await S.api(`/api/file?folder=${encodeURIComponent(S.state.currentModFolder)}&path=${encodeURIComponent(path)}`);
    return new Uint8Array(await res.arrayBuffer());
  }

  async function putModFile(path, bytes) {
    await S.api(`/api/file?folder=${encodeURIComponent(S.state.currentModFolder)}&path=${encodeURIComponent(path)}`, { method: 'PUT', body: bytes });
  }

  // SLP ids in use: the game's graphics folders, this mod's sprites and the ids its civ files name.
  let gameIds = null;
  async function usedSlpIds() {
    const used = new Set();
    if (!gameIds) {
      gameIds = new Set();
      for (const dir of GAME_DIRS) {
        try {
          const r = await window.GameData.list(dir);
          for (const f of r.files) { const m = /^(\d+)\.slp$/i.exec(f.name); if (m) gameIds.add(Number(m[1])); }
        } catch (_) { /* folder missing */ }
      }
    }
    gameIds.forEach(i => used.add(i));
    try {
      const names = await S.api(`/api/files?folder=${encodeURIComponent(S.state.currentModFolder)}&dir=${encodeURIComponent(MOD_GFX_DIR)}`);
      for (const n of names) { const m = /^(\d+)\.slp$/i.exec(n); if (m) used.add(Number(m[1])); }
    } catch (_) { /* no folder yet */ }
    const scan = (o) => {
      if (!o || typeof o !== 'object') return;
      for (const [k, v] of Object.entries(o)) {
        if (k === 'slp' && Number.isInteger(v)) used.add(v);
        else if (Number.isInteger(v) && ANIMS.some(a => a[0] === k)) used.add(v);
        else if (typeof v === 'object') scan(v);
      }
    };
    Object.values((modData() || {}).civs || {}).forEach(scan);
    return used;
  }
  async function freeSlpId() {
    const used = await usedSlpIds();
    let n = FIRST_FREE_SLP;
    while (used.has(n)) n++;
    return n;
  }

  // ------------------------------------------------------------------ open / close
  async function open(opts) {
    opts = opts || {};
    if (st) { toast('Sprite Studio is already open'); return; }
    if (!modData()) { toast('Open a mod first', 'error'); return; }
    st = defaults();
    mount();
    try { st.palette = await palette(); renderSwatches(); } catch (e) { toast('Could not read the game palette: ' + e.message, 'error', 8000); }
    loadGrass();
    renderPanel();
    loop();
    if (opts.modSlp) await openModSlp(opts.modSlp);
    else if (opts.file) await importFiles([opts.file]);
  }

  function close() {
    if (!st) return;
    if (st.dirty && !confirm('Leave Sprite Studio? The sprite is not saved into the mod.')) return;
    cancelAnimationFrame(st.raf);
    document.removeEventListener('keydown', st.onKey);
    st.root.remove();
    document.body.classList.remove('sps-open');
    st = null;
  }

  function mount() {
    const root = document.createElement('div');
    root.className = 'sps';
    root.innerHTML = `
      <header class="sps-top">
        <button type="button" class="sps-back" data-x="close" title="Back to the mod">&#8592; Back</button>
        <div class="sps-title"><span class="sps-name">Sprite Studio</span><span class="sps-sub" data-r="subtitle">No picture yet</span></div>
        <span class="sps-space"></span>
        <button type="button" class="sps-tbtn" data-x="open-game" title="Look at a unit's sprite from the game, export it to PNG or use it as a template">Open game sprite...</button>
        <button type="button" class="sps-tbtn" data-x="open-mod" title="Open an SLP of this mod">Open mod sprite...</button>
        <button type="button" class="sps-tbtn" data-x="export" title="Save the frames as one PNG sheet to repaint (player colour as magenta, shadow as half-transparent black)">Export PNG</button>
        <button type="button" class="sps-tbtn sps-gold" data-x="save" title="Write the SLP into the mod and set the unit's graphics">Save to mod</button>
        <button type="button" class="sps-tbtn" data-x="test" title="Start a test match with this mod">&#9654; Test it</button>
      </header>
      <div class="sps-body">
        <aside class="sps-panel" data-r="panel"></aside>
        <main class="sps-main">
          <div class="sps-toolbar">
            <div class="sps-seg" role="group" aria-label="View">
              <button type="button" data-view="single" class="active" title="One direction, animated">Single</button>
              <button type="button" data-view="ring" title="Every angle around the unit, as the game turns it">All angles</button>
              <button type="button" data-view="sheet" title="Every frame of the SLP">Frames</button>
              <button type="button" data-view="compare" title="Next to the game's own graphic of the unit">Compare</button>
            </div>
            <button type="button" class="sps-ibtn" data-x="play" title="Play / pause (Space)">&#10074;&#10074;</button>
            <button type="button" class="sps-ibtn" data-x="prev-angle" title="Turn left">&#8630;</button>
            <span class="sps-angle" data-r="angle">S</span>
            <button type="button" class="sps-ibtn" data-x="next-angle" title="Turn right">&#8631;</button>
            <label class="sps-tl">Speed <select data-v="speed">
              <option value="1">Slow (1.0)</option><option value="1.5" selected>Normal (1.5)</option><option value="2">Fast (2.0)</option></select></label>
            <label class="sps-tl">Zoom <select data-v="zoom">${[1, 2, 3, 4, 6].map(z => `<option value="${z}"${z === 2 ? ' selected' : ''}>${z}x</option>`).join('')}</select></label>
            <div class="sps-swatches" data-r="swatches" title="Player colour"></div>
            <label class="sps-tl" title="Show the outline the game draws when the unit is behind a building"><input type="checkbox" data-v="outline-view"> Behind building</label>
            <label class="sps-tl"><input type="checkbox" data-v="grass" checked> Grass</label>
          </div>
          <div class="sps-stage" data-r="stage">
            <canvas data-r="canvas"></canvas>
            <div class="sps-empty" data-r="empty">
              <div class="sps-empty-card">
                <h3>Drop pictures here</h3>
                <p>PNG files (one per frame), one sprite sheet, an animated GIF or an SLP. Magenta (#FF00FF) parts become the player colour.</p>
                <p><button type="button" class="btn btn-save btn-sm" data-x="browse">Choose files...</button>
                  <button type="button" class="btn btn-wood btn-sm" data-x="open-game">Start from a game unit...</button></p>
              </div>
            </div>
            <div class="sps-busy" data-r="busy" hidden>Converting...</div>
          </div>
          <div class="sps-status" data-r="status" aria-live="polite"></div>
        </main>
      </div>
      <input type="file" data-r="file" multiple accept=".png,.jpg,.jpeg,.webp,.bmp,.gif,.slp" hidden>
      <input type="file" data-r="file-mask" multiple accept=".png,.jpg,.jpeg,.webp,.gif" hidden>
      <input type="file" data-r="file-shadow" multiple accept=".png,.jpg,.jpeg,.webp,.gif" hidden>`;
    document.body.appendChild(root);
    document.body.classList.add('sps-open');
    st.root = root;
    st.canvas = root.querySelector('[data-r="canvas"]');
    st.frameCache = new Map();

    root.addEventListener('click', onClick);
    root.addEventListener('change', onChange);
    root.addEventListener('input', onInput);
    const stage = root.querySelector('[data-r="stage"]');
    stage.addEventListener('dragover', e => { e.preventDefault(); stage.classList.add('drag'); });
    stage.addEventListener('dragleave', () => stage.classList.remove('drag'));
    stage.addEventListener('drop', e => {
      e.preventDefault();
      stage.classList.remove('drag');
      if (e.dataTransfer.files.length) importFiles(Array.from(e.dataTransfer.files));
    });
    st.canvas.addEventListener('mousedown', onStageDown);
    root.querySelector('[data-r="file"]').addEventListener('change', e => { if (e.target.files.length) importFiles(Array.from(e.target.files)); e.target.value = ''; });
    root.querySelector('[data-r="file-mask"]').addEventListener('change', e => { if (e.target.files.length) importLayer('mask', Array.from(e.target.files)); e.target.value = ''; });
    root.querySelector('[data-r="file-shadow"]').addEventListener('change', e => { if (e.target.files.length) importLayer('shadowPic', Array.from(e.target.files)); e.target.value = ''; });
    st.onKey = (e) => {
      if (!st || e.target.closest('input, select, textarea')) return;
      if (e.key === ' ') { e.preventDefault(); togglePlay(); }
      else if (e.key === 'ArrowLeft') turn(-1);
      else if (e.key === 'ArrowRight') turn(1);
      else if (e.key === 'Escape' && !document.querySelector('#modal-container[style*="flex"]')) close();
    };
    document.addEventListener('keydown', st.onKey);
    renderSwatches();
  }

  function renderSwatches() {
    const box = $('[data-r="swatches"]');
    const pal = st.palette;
    box.innerHTML = PLAYER_NAMES.map((n, p) => {
      const c = pal ? pal[C.PLAYER_BASE[p] + 5] : [128, 128, 128];
      return `<button type="button" class="sps-sw${p === st.view.player ? ' active' : ''}" data-player="${p}" title="Player ${p + 1}: ${n}" style="background:rgb(${c.join(',')})"></button>`;
    }).join('');
  }

  // ------------------------------------------------------------------ panel
  function sec(title, body, meta) {
    return `<section class="sps-sec"><h4 class="sps-sec-title">${title}${meta ? `<span class="sps-sec-meta">${meta}</span>` : ''}</h4>${body}</section>`;
  }
  function opt(v, label, cur) { return `<option value="${esc(String(v))}"${String(v) === String(cur) ? ' selected' : ''}>${esc(label)}</option>`; }
  function num(name, val, min, max, step, title) {
    return `<input type="number" class="form-input sps-num" data-v="${name}" value="${val}" min="${min}" max="${max}" step="${step || 1}"${title ? ` title="${esc(title)}"` : ''}>`;
  }

  function renderPanel() {
    const p = $('[data-r="panel"]');
    const scroll = p.scrollTop;
    const o = st.opts, sh = o.shadow, pl = o.player;
    const n = st.src ? st.src.images.length : 0;
    const stored = C.storedAngles(st.angles, st.mirror);
    const srcInfo = !st.src ? 'Nothing loaded'
      : st.src.kind === 'sheet' ? `Sheet ${st.src.sheet.width} x ${st.src.sheet.height}: ${n} cells`
        : st.src.kind === 'gif' ? `GIF: ${n} frames` : st.src.kind === 'slp' ? `SLP: ${n} frames` : `${n} picture${n === 1 ? '' : 's'}`;
    const res = st.result;
    let html = '';
    html += sec('1 &middot; Picture', `
      <div class="sps-drop" data-x="browse" title="Click to choose, or drop files on the stage">
        <b>Drop or choose files</b><span>PNG / JPG sequence, one sprite sheet, a GIF or an SLP</span>
      </div>
      <p class="sps-info">${esc(srcInfo)}${st.src && st.src.name ? ' &middot; ' + esc(st.src.name) : ''}</p>
      ${st.src && st.src.kind === 'sheet' ? `<div class="sps-row"><label>Sheet columns (frames) ${num('cols', st.grid.cols, 1, 1000)}</label>
        <label>rows (directions) ${num('rows', st.grid.rows, 1, 64)}</label></div>
        <p class="sps-hint">Cell ${Math.floor(st.src.sheet.width / st.grid.cols)} x ${Math.floor(st.src.sheet.height / st.grid.rows)} px. Rows are read top to bottom as directions, columns as frames.</p>` : ''}
      <div class="sps-row"><label>Scale ${num('scale', st.scale, 10, 400, 5)} %</label>
        <label class="sps-check"><input type="checkbox" data-v="smooth"${st.smooth ? ' checked' : ''}> Smooth</label></div>
      <div class="sps-row sps-layers">
        <button type="button" class="btn btn-wood btn-sm" data-x="pick-mask" title="Pictures with the same layout: their opaque pixels mark the player colour">Player colour mask${st.mask ? ' &#10003;' : '...'}</button>
        ${st.mask ? '<button type="button" class="btn btn-ghost btn-sm" data-x="clear-mask">Remove</button>' : ''}
        <button type="button" class="btn btn-wood btn-sm" data-x="pick-shadow" title="Pictures with the same layout: their opaque pixels are the shadow">Shadow picture${st.shadowPic ? ' &#10003;' : '...'}</button>
        ${st.shadowPic ? '<button type="button" class="btn btn-ghost btn-sm" data-x="clear-shadow">Remove</button>' : ''}
      </div>`, '');

    html += sec('2 &middot; Frames and angles', `
      <div class="sps-row">
        <label>Angles in the game <select class="form-select sps-sel" data-v="angles">${[1, 2, 4, 8, 16, 32].map(a => opt(a, a, st.angles)).join('')}</select></label>
        <label class="sps-check" title="The game draws the east side as a mirror image of the west side, as it does for its own units"><input type="checkbox" data-v="mirror"${st.mirror ? ' checked' : ''}> Mirrored</label>
      </div>
      <p class="sps-info">${n ? `${n} pictures = <b>${res && res.perDir ? res.perDir : '?'}</b> frames &times; <b>${stored}</b> direction${stored === 1 ? '' : 's'} in the SLP` : `The SLP holds ${stored} direction${stored === 1 ? '' : 's'}`}${st.mirror && st.angles > 1 ? ` (the game mirrors ${st.angles - stored})` : ''}.</p>
      <p class="sps-hint">Order of the directions: ${C.angleTable(st.angles, st.mirror).filter(a => !a.mirrored).map(a => compass(a.deg)).join(', ')}. Frames are read direction by direction.</p>
      <div class="sps-row"><label>Seconds per frame ${num('frame-rate', st.frameRate, 0.01, 5, 0.005)}</label>
        <label>Pause after loop ${num('replay', st.replayDelay, 0, 20, 0.1)}</label></div>`);

    html += sec('3 &middot; Anchor', `
      <div class="sps-row"><label>X ${num('ax', st.anchor ? st.anchor.x : 0, -2000, 4000)}</label>
        <label>Y ${num('ay', st.anchor ? st.anchor.y : 0, -2000, 4000)}</label>
        <button type="button" class="btn btn-wood btn-sm" data-x="auto-anchor" title="The middle of the feet: centre and bottom of the drawn pixels">Feet</button></div>
      <p class="sps-hint">The anchor is the point that stands on the ground at the unit's position. Click the stage (Single view) to put it there. The diamond is one game tile, the ellipse the unit's footprint.</p>
      <div class="sps-row"><label>Footprint radius ${num('guide', st.guide, 0, 3, 0.05)} tiles</label></div>`);

    html += sec('4 &middot; Colours', `
      <div class="sps-row"><label>Dithering <select class="form-select sps-sel" data-v="dither">
        ${opt('none', 'None (nearest colour)', o.dither)}${opt('fs', 'Floyd-Steinberg', o.dither)}${opt('atkinson', 'Atkinson (crisper)', o.dither)}${opt('ordered', 'Ordered (pattern)', o.dither)}</select></label></div>
      <div class="sps-row"><label>Strength <input type="range" data-v="strength" min="0" max="100" value="${Math.round(o.strength * 100)}"${o.dither === 'none' ? ' disabled' : ''}></label>
        <label>Match <select class="form-select sps-sel" data-v="metric">${opt('lab', 'By eye (Lab)', o.metric)}${opt('rgb', 'RGB', o.metric)}</select></label></div>
      <div class="sps-row"><label>Player colour <select class="form-select sps-sel" data-v="pmode">
        ${opt('magenta', 'Magenta parts', pl.mode)}${opt('blue', 'Player 1 blue parts', pl.mode)}${opt('key', 'A colour I pick', pl.mode)}${opt('mask', 'Mask picture', pl.mode)}${opt('none', 'None', pl.mode)}</select></label></div>
      ${pl.mode === 'key' ? `<div class="sps-row"><label>Colour <input type="color" data-v="pkey" value="${rgbHex(pl.key)}"></label>
        <label>Tolerance <input type="range" data-v="ptol" min="5" max="150" value="${pl.tolerance}"></label></div>` : ''}
      ${pl.mode === 'mask' && !st.mask ? '<p class="sps-warn">Load a player colour mask (section 1).</p>' : ''}
      <p class="sps-hint">${pl.mode === 'magenta' ? 'Shades of magenta (#FF00FF is the main shade; darker = darker, pinker = lighter) become the player colour.' : pl.mode === 'blue' ? 'Pixels closest to player 1\'s blue ramp of the game palette become the player colour.' : pl.mode === 'key' ? 'Pixels of that hue become the player colour; their lightness picks the shade.' : pl.mode === 'mask' ? 'Opaque pixels of the mask become the player colour; the picture\'s lightness picks the shade.' : 'No player colour: every player\'s unit looks the same.'}</p>
      ${res && res.stats ? `<p class="sps-info">${res.stats}</p>` : ''}`);

    html += sec('5 &middot; Shadow and outline', `
      <div class="sps-row"><label>Shadow <select class="form-select sps-sel" data-v="smode">
        ${opt('generate', 'Make one from the silhouette', sh.mode)}${opt('picture', 'From the picture (half-transparent black)', sh.mode)}${opt('separate', 'Separate shadow picture', sh.mode)}${opt('none', 'None', sh.mode)}</select></label></div>
      ${sh.mode === 'generate' ? `<div class="sps-row"><label>Direction <input type="range" data-v="sangle" min="0" max="359" value="${sh.angle}"></label>
        <label>Length <input type="range" data-v="slength" min="0" max="150" value="${Math.round(sh.length * 100)}"></label></div>
        <div class="sps-row"><label>Flatness <input type="range" data-v="ssquash" min="10" max="100" value="${Math.round(sh.squash * 100)}"></label>
        <label>Softness <input type="range" data-v="sblur" min="1" max="8" value="${sh.blur}"></label></div>
        <div class="sps-row"><label>Size <input type="range" data-v="sopacity" min="10" max="90" value="${Math.round(sh.opacity * 100)}"></label>
        <button type="button" class="btn btn-ghost btn-sm" data-x="shadow-game">Like the game's units</button></div>` : ''}
      ${sh.mode === 'separate' && !st.shadowPic ? '<p class="sps-warn">Load a shadow picture (section 1).</p>' : ''}
      <div class="sps-row"><label>Write as <select class="form-select sps-sel" data-v="sstyle">${opt('command', 'See-through (shadow command, like trees and buildings)', sh.style)}${opt('index0', 'Solid dark (palette 0, like the game\'s own units)', sh.style)}</select></label></div>
      <label class="sps-check"><input type="checkbox" data-v="outline"${o.outline ? ' checked' : ''}> Outline behind buildings (player colour silhouette, as the game's units have)</label>`);

    html += sec('6 &middot; Assign to a unit', assignHtml());
    p.innerHTML = html;
    p.scrollTop = scroll;
    updateHeader();
  }

  function compass(deg) {
    const names = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
    const i = Math.round(((deg % 360) + 360) % 360 / 45) % 8;
    return Number.isInteger(deg / 45) ? names[i] : Math.round(deg) + '°';
  }
  function rgbHex(c) { return '#' + c.map(v => v.toString(16).padStart(2, '0')).join(''); }

  // ------------------------------------------------------------------ assign
  function civFiles() { return Object.keys((modData() || {}).civs || {}).sort(natural); }
  function civLabel(f) {
    const c = modData().civs[f] || {};
    if (c.extend) {
      const g = ((S.state.catalog && S.state.catalog.civs) || []).find(x => x.id === c.extend);
      return `${f} (changes ${g ? g.name : 'civ ' + c.extend})`;
    }
    return `${f}${c.name ? ' (' + c.name + ')' : ''}`;
  }
  function targets(civ) {
    const out = [{ v: 'unit', label: 'A unit of the game' }];
    const c = (modData().civs || {})[civ] || {};
    (c.custom_units || []).forEach((cu, i) => out.push({ v: 'custom:' + i, label: `Custom unit: ${cu.name || cu.id}` }));
    if (c.unique_unit) {
      out.push({ v: 'unique', label: `Unique unit: ${c.unique_unit.name || 'castle unit'}` });
      out.push({ v: 'unique-elite', label: `Elite unique unit: ${c.unique_unit.elite_name || 'Elite ' + (c.unique_unit.name || '')}` });
    }
    return out;
  }
  // the unit whose graphic Wololoader copies for this target
  function templateUnit() {
    const t = st.target, c = (modData().civs || {})[t.civ] || {};
    if (t.where === 'unit') return t.unit;
    if (t.where.startsWith('custom:')) { const cu = (c.custom_units || [])[Number(t.where.slice(7))]; return cu ? cu.copy_from : null; }
    if (t.where === 'unique') return c.unique_unit ? c.unique_unit.copy_from : null;
    if (t.where === 'unique-elite') return c.unique_unit ? (c.unique_unit.elite_copy_from || c.unique_unit.copy_from) : null;
    return null;
  }

  function assignHtml() {
    const files = civFiles();
    const t = st.target;
    if (!files.length) {
      return `<p class="sps-hint">This mod has no civilization file yet. Add one on the Civilizations page (a new civilization, or one that changes a game civilization), then come back to set its unit graphics.</p>`;
    }
    if (!files.includes(t.civ)) t.civ = files[0];
    const tg = targets(t.civ);
    if (!tg.some(x => x.v === t.where)) t.where = 'unit';
    const tu = templateUnit();
    const u = unitById(tu);
    const g = t.anims && t.anims[t.anim];
    const v = validate();
    return `
      <div class="sps-row"><label>Civilization file <select class="form-select sps-sel" data-v="civ">${files.map(f => opt(f, civLabel(f), t.civ)).join('')}</select></label></div>
      <div class="sps-row"><label>For <select class="form-select sps-sel" data-v="where">${tg.map(x => opt(x.v, x.label, t.where)).join('')}</select></label></div>
      ${t.where === 'unit' ? `<div class="sps-row sps-unit-pick">
        <input type="search" class="form-input" data-v="unit-search" placeholder="Search units: archer, knight, 4..." value="${esc(st.unitQuery || '')}">
        <select class="form-select" data-v="unit" size="5">${unitOptions(t.unit)}</select></div>` : ''}
      <p class="sps-info">${u ? `Copies the graphics of <b>${esc(unitLabel(u))}</b>` : 'Pick a unit.'}</p>
      <div class="sps-row"><label>Animation <select class="form-select sps-sel" data-v="anim">${ANIMS.map(([k, l]) => {
        const has = t.anims ? !!t.anims[k] : true;
        return `<option value="${k}"${k === t.anim ? ' selected' : ''}${has ? '' : ' disabled'}>${esc(l)}${has ? '' : ' (unit has none)'}</option>`;
      }).join('')}</select></label>
        <label>SLP id ${num('slp', t.slp == null ? '' : t.slp, 1, 2147483647, 1, 'From 15000 up the game uses no ids')}</label></div>
      ${g ? `<p class="sps-info">Game graphic ${g.id} (${esc(g.name)}): SLP ${g.slp}, ${g.frames} frames &times; ${g.angles} angles${g.mirror ? ` (${g.stored_angles} in the SLP)` : ''}, ${g.frame_rate.toFixed(3)} s per frame.
        <button type="button" class="sps-link" data-x="use-game-layout">Use these numbers</button>
        <button type="button" class="sps-link" data-x="template-target">Open as template</button></p>` : ''}
      <p class="${v.level === 'error' ? 'sps-warn' : v.level === 'note' ? 'sps-note' : 'sps-ok'}">${v.text}</p>
      <div class="sps-row"><button type="button" class="btn btn-save btn-sm" data-x="save"${v.level === 'error' ? ' disabled' : ''}>Save to mod</button>
        <button type="button" class="btn btn-wood btn-sm" data-x="test">&#9654; Test it</button></div>`;
  }

  function unitOptions(cur) {
    const q = (st.unitQuery || '').trim().toLowerCase();
    let list = catalogUnits().filter(u => u.graphic >= 0 && (u.type >= 30 || u.type === 10 || u.type === 20 || u.type === 25));
    if (q) list = list.filter(u => String(u.id) === q || (u.name || '').toLowerCase().includes(q) || (u.internal || '').toLowerCase().includes(q));
    else list = list.filter(u => u.type === 70 && u.name && !u.hidden);
    list = list.slice(0, 300);
    if (cur != null && !list.some(u => u.id === cur)) { const cu = unitById(cur); if (cu) list.unshift(cu); }
    return list.map(u => opt(u.id, unitLabel(u), cur)).join('');
  }

  async function loadTargetAnims() {
    const id = templateUnit();
    st.target.anims = null;
    if (id == null) { renderPanel(); return; }
    const civ = (modData().civs || {})[st.target.civ] || {};
    const baseCiv = Number.isInteger(civ.extend) ? civ.extend : Number.isInteger(civ.base) ? civ.base : 0;
    try {
      let r;
      try { r = await S.api(`/api/unit-anims?unit=${id}&civ=${baseCiv}`); }
      catch (_) { r = await S.api(`/api/unit-anims?unit=${id}`); }
      if (!st) return;
      st.target.anims = r.anims;
      if (!r.anims[st.target.anim]) st.target.anim = (ANIMS.find(([k]) => r.anims[k]) || ['standing'])[0];
      const u = unitById(id);
      if (u && u.size) st.guide = Math.round(Math.max(0.1, u.size[0]) * 100) / 100;
      const g = r.anims[st.target.anim];
      if (g && !st.src) { st.angles = g.angles; st.mirror = !!g.mirror; st.frameRate = g.frame_rate || 0.1; st.replayDelay = g.replay_delay; }
      loadVanilla();
    } catch (e) {
      toast('Could not read the unit\'s graphics: ' + e.message, 'error');
    }
    renderPanel();
  }

  async function loadVanilla() {
    const g = st.target.anims && st.target.anims[st.target.anim];
    st.vanilla = null;
    if (!g || g.slp < 0) return;
    try {
      const bytes = await gameSlpBytes(g.slp);
      if (!st) return;
      st.vanilla = { graphic: g, frames: C.decode(bytes).frames };
      st.frameCache.clear();
    } catch (_) { /* the game graphic has no SLP file */ }
  }

  // What Save writes, and whether it fits the copied game graphic.
  function validate() {
    const t = st.target, res = st.result, g = t.anims && t.anims[t.anim];
    if (!res || !res.frames.length) return { level: 'error', text: 'Load a picture first.' };
    if (res.error) return { level: 'error', text: res.error };
    if (templateUnit() == null) return { level: 'error', text: 'Pick the unit.' };
    if (!t.anims) return { level: 'note', text: 'Reading the unit\'s graphics...' };
    if (!g) return { level: 'error', text: 'This unit has no such animation: Wololoader can only replace animations it has.' };
    if (!Number.isInteger(t.slp) || t.slp <= 0) return { level: 'error', text: 'Set an SLP id.' };
    const n = res.frames.length;
    const angles = st.angles;
    const stored = C.storedAngles(angles, g.mirror);
    if (stored !== res.stored) {
      return { level: 'error', text: `The game graphic ${g.mirror ? 'is' : 'is not'} mirrored: with ${angles} angles its SLP needs ${stored} directions, yours has ${res.stored}. ${g.mirror ? 'Tick' : 'Untick'} "Mirrored".` };
    }
    if (n % stored) return { level: 'error', text: `${n} frames do not split into ${stored} directions.` };
    const perDir = n / stored;
    const entry = graphicsEntry();
    if (perDir === g.frames && angles === g.angles) return { level: 'ok', text: `Fits the game graphic: ${perDir} frames &times; ${angles} angles. Saves "${t.anim}": ${t.slp}.` };
    return { level: 'note', text: `The game graphic has ${g.frames} frames &times; ${g.angles} angles, yours ${perDir} &times; ${angles}: Save writes ${esc(JSON.stringify(entry))} so the copy uses your counts.` };
  }

  function graphicsEntry() {
    const t = st.target, g = t.anims && t.anims[t.anim], res = st.result;
    if (!g || !res) return t.slp;
    const perDir = res.frames.length / Math.max(1, res.stored);
    if (perDir === g.frames && st.angles === g.angles) return t.slp;
    const e = { slp: t.slp };
    if (perDir !== g.frames) e.frames = perDir;
    if (st.angles !== g.angles) e.angles = st.angles;
    return e;
  }

  // the object in the civ json that holds "graphics" for the target (created when missing)
  function graphicsHolder(civ, create) {
    const t = st.target;
    let key = 'graphics', obj = null;
    if (t.where === 'unit') {
      if (!civ.units && create) civ.units = {};
      if (civ.units && !civ.units[t.unit] && create) civ.units[t.unit] = {};
      obj = civ.units ? civ.units[t.unit] : null;
    } else if (t.where.startsWith('custom:')) {
      obj = (civ.custom_units || [])[Number(t.where.slice(7))] || null;
    } else if (t.where === 'unique' || t.where === 'unique-elite') {
      obj = civ.unique_unit || null;
      if (t.where === 'unique-elite') key = 'elite_graphics';
    }
    if (!obj) return null;
    if (!obj[key] && create) obj[key] = {};
    return obj[key] ? { obj: obj[key], key } : null;
  }

  async function save() {
    if (!st || st.busy) return false;
    await convertNow();
    const v = validate();
    if (v.level === 'error') { toast(v.text.replace(/<[^>]+>/g, ''), 'error'); return false; }
    const t = st.target;
    const bytes = C.encode(st.result.frames, 'Wololoader Sprite Studio');
    const path = `${MOD_GFX_DIR}/${t.slp}.slp`;
    try {
      // a different sprite of this mod already has that id: ask before replacing it
      if (st.editingSlp !== t.slp) {
        const names = await S.api(`/api/files?folder=${encodeURIComponent(S.state.currentModFolder)}&dir=${encodeURIComponent(MOD_GFX_DIR)}`).catch(() => []);
        if (names.includes(`${t.slp}.slp`) && !confirm(`The mod already has ${t.slp}.slp. Replace it?`)) return false;
      }
      await putModFile(path, bytes);
      st.editingSlp = t.slp;
      const civ = modData().civs[t.civ];
      const h = graphicsHolder(civ, true);
      if (!h) throw new Error('could not find that unit in ' + t.civ);
      h.obj[t.anim] = graphicsEntry();
      S.setDirty(true);
      await S.saveAll();
      if (S.state.isDirty) throw new Error('saving the civilization file failed (see the message at the bottom)');
      if (S.refresh) S.refresh();
      st.dirty = false;
      status(`Saved ${path} (${bytes.length} bytes, ${st.result.frames.length} frames) and "${t.anim}" in ${t.civ}.`, 'ok');
      toast(`Saved ${t.slp}.slp and the ${t.anim} graphics`, 'success');
      renderPanel();
      return true;
    } catch (e) {
      status('Could not save: ' + e.message, 'error');
      toast('Could not save: ' + e.message, 'error');
      return false;
    }
  }

  async function testIt() {
    // an unsaved sprite is only saved when the modder says so (it may replace an assignment)
    if (st.dirty && st.result && st.result.frames.length && confirm('Save this sprite to the mod before the test?') && !(await save())) return;
    if (window.ScStudio && ScStudio.openTestDialog) {
      const files = civFiles();
      if (st.target.civ && files.includes(st.target.civ)) S.setPref('test.civ', 'file:' + st.target.civ);
      ScStudio.openTestDialog();
    }
  }

  // ------------------------------------------------------------------ import
  async function readAny(files) {
    files = files.slice().sort((a, b) => natural(a.name, b.name));
    const gif = files.find(f => /\.gif$/i.test(f.name));
    const slp = files.find(f => /\.slp$/i.test(f.name));
    if (slp) {
      const d = C.decode(new Uint8Array(await slp.arrayBuffer()));
      return { kind: 'slp', name: slp.name, decoded: d };
    }
    if (gif) {
      const frames = C.decodeGif(new Uint8Array(await gif.arrayBuffer()));
      return { kind: 'gif', name: gif.name, images: frames, delay: frames.reduce((a, f) => a + f.delay, 0) / frames.length };
    }
    const imgs = files.filter(f => IMG_RE.test(f.name) || /^image\//.test(f.type));
    if (!imgs.length) throw new Error('No pictures in what was dropped (PNG, JPG, WebP, GIF or SLP)');
    const images = [];
    for (const f of imgs) images.push(await fileToImage(f));
    if (images.length === 1) return { kind: 'sheet', name: imgs[0].name, sheet: images[0] };
    const w = images[0].width, h = images[0].height;
    if (images.some(i => i.width !== w || i.height !== h)) throw new Error('The pictures must all have the same size (the anchor is the same point in each)');
    return { kind: 'images', name: `${imgs[0].name} ... ${imgs[imgs.length - 1].name}`, images };
  }

  async function importFiles(files) {
    if (!st) return;
    try {
      const r = await readAny(files);
      if (r.kind === 'slp') { loadDecoded(r.decoded.frames, r.name, null); return; }
      if (r.kind === 'sheet') {
        st.src = { kind: 'sheet', name: r.name, sheet: r.sheet, images: [] };
        if (st.template && st.template.width === r.sheet.width && st.template.height === r.sheet.height) {
          // a repainted template sheet: same grid, anchor and shadow handling as the sprite it came from
          st.grid = { cols: st.template.cols, rows: st.template.rows };
          st.anchor = { x: st.template.hx, y: st.template.hy };
        } else {
          freshShadowOpts();
          // a sheet as wide as frames x stored directions of the target: guess that grid
          const g = st.target.anims && st.target.anims[st.target.anim];
          st.grid = g && r.sheet.width % g.frames === 0 && r.sheet.height % g.stored_angles === 0
            ? { cols: g.frames, rows: g.stored_angles } : { cols: 1, rows: 1 };
          st.anchor = null;
        }
        resliceSheet();
      } else {
        freshShadowOpts();
        st.src = { kind: r.kind, name: r.name, images: r.images };
        if (r.delay) st.frameRate = Math.round(r.delay) / 1000;
        st.anchor = null;
        if (r.kind === 'gif' && st.angles > 1 && r.images.length % C.storedAngles(st.angles, st.mirror)) { st.angles = 1; st.mirror = false; }
      }
      // a new picture is a new sprite: it gets its own free id (never the one saved a moment ago)
      st.editingSlp = null;
      if (civFiles().length) st.target.slp = await freeSlpId();
      if (!st.anchor) autoAnchor();
      st.dirty = true;
      await convertNow();
      renderPanel();
      status(`Loaded ${r.name}.`);
    } catch (e) {
      status('Could not read that: ' + e.message, 'error');
      toast('Could not read that: ' + e.message, 'error');
    }
  }

  // a new picture (not a repainted template) starts with the default shadow: generated, see-through
  function freshShadowOpts() {
    if (st.opts.shadow.mode === 'picture') st.opts.shadow.mode = 'generate';
    st.opts.shadow.style = 'command';
  }

  async function importLayer(which, files) {
    try {
      const r = await readAny(files);
      let images;
      if (r.kind === 'sheet') images = C.slice(r.sheet.data, r.sheet.width, r.sheet.height, st.grid.cols, st.grid.rows);
      else if (r.kind === 'slp') throw new Error('use a picture, not an SLP');
      else images = r.images;
      if (!st.src || images.length !== st.src.images.length) throw new Error(`it has ${images.length} frames, the picture ${st.src ? st.src.images.length : 0}`);
      st[which] = images;
      if (which === 'mask') st.opts.player.mode = 'mask';
      if (which === 'shadowPic') st.opts.shadow.mode = 'separate';
      await convertNow();
      renderPanel();
    } catch (e) { toast('Could not use that: ' + e.message, 'error'); }
  }

  function resliceSheet() {
    const s = st.src;
    if (!s || s.kind !== 'sheet') return;
    const cols = clamp(st.grid.cols | 0, 1, 1000), rows = clamp(st.grid.rows | 0, 1, 64);
    st.grid = { cols, rows };
    s.images = C.slice(s.sheet.data, s.sheet.width, s.sheet.height, cols, rows);
    if (st.angles > 1 && rows !== C.storedAngles(st.angles, st.mirror)) {
      // one row = one direction: pick the angle count that stores `rows` directions
      const fit = [1, 2, 4, 8, 16, 32].find(a => C.storedAngles(a, st.mirror) === rows) || [1, 2, 4, 8, 16, 32].find(a => C.storedAngles(a, false) === rows);
      if (fit) { if (C.storedAngles(fit, st.mirror) !== rows) st.mirror = false; st.angles = fit; }
    }
  }

  // Loads decoded SLP frames as the picture (rendered as a template sheet, so the conversion gives
  // the same pixels back) and keeps their anchors.
  function loadDecoded(frames, name, graphic) {
    const pal = st.palette;
    const stored = graphic ? graphic.stored_angles : C.storedAngles(st.angles, st.mirror);
    const perDir = frames.length % stored === 0 ? frames.length / stored : frames.length;
    const sh = C.sheet(frames, pal, perDir, { template: true });
    st.src = { kind: 'slp', name, sheet: { width: sh.width, height: sh.height, data: sh.data }, images: C.slice(sh.data, sh.width, sh.height, sh.cols, sh.rows).slice(0, frames.length) };
    st.grid = { cols: sh.cols, rows: sh.rows };
    st.anchor = { x: sh.hx, y: sh.hy };
    st.template = { name, cols: sh.cols, rows: sh.rows, width: sh.width, height: sh.height, hx: sh.hx, hy: sh.hy };
    if (graphic) { st.angles = graphic.angles; st.mirror = !!graphic.mirror; st.frameRate = graphic.frame_rate || 0.1; st.replayDelay = graphic.replay_delay; }
    st.opts.shadow.mode = 'picture';
    // keep the source's way of writing shadows, so an untouched sprite saves with the same pixels
    const idx0 = frames.some(f => f.kind.some((k, i) => k === C.COLOUR && f.value[i] === 0));
    const cmd = frames.some(f => f.kind.some(k => k === C.SHADOW));
    if (idx0 || cmd) st.opts.shadow.style = idx0 && !cmd ? 'index0' : 'command';
    st.opts.player.mode = 'magenta';
    st.opts.outline = frames.some(f => f.kind.some(k => k === C.OUTLINE1));
    st.opts.dither = 'none';
    st.dirty = true;
    convertNow().then(renderPanel);
    status(`Opened ${name}: ${frames.length} frames.`);
  }

  function autoAnchor() {
    const imgs = st.src ? st.src.images : [];
    if (!imgs.length) return;
    let x0 = Infinity, x1 = -1, y1 = -1;
    for (const im of imgs) {
      for (let y = 0; y < im.height; y++) for (let x = 0; x < im.width; x++) {
        const o = (y * im.width + x) * 4;
        if (im.data[o + 3] < 128) continue;
        if (x < x0) x0 = x; if (x > x1) x1 = x; if (y > y1) y1 = y;
      }
    }
    if (x1 < 0) { st.anchor = { x: Math.floor(imgs[0].width / 2), y: Math.floor(imgs[0].height * 0.85) }; return; }
    st.anchor = { x: Math.round((x0 + x1) / 2), y: Math.max(0, y1 - 2) };
  }

  // ------------------------------------------------------------------ convert
  let convTimer = null;
  function convertSoon() {
    clearTimeout(convTimer);
    convTimer = setTimeout(() => convertNow().then(() => { if (st) renderPanel(); }), 220);
  }

  async function convertNow() {
    clearTimeout(convTimer);
    if (!st || !st.src || !st.palette) return;
    const busy = $('[data-r="busy"]');
    busy.hidden = false;
    await new Promise(r => setTimeout(r, 15));   // let the "Converting" note show
    try {
      const pal = st.palette;
      const key = st.opts.metric;
      if (!st.quant || st.quantKey !== key) { st.quant = C.makeQuantizer(pal, C.unitPaletteIndices(), key); st.quantKey = key; }
      const k = st.scale / 100;
      const anchor = st.anchor || { x: 0, y: 0 };
      const opts = {
        palette: pal, quantize: st.quant, dither: st.opts.dither, ditherStrength: st.opts.strength,
        player: st.opts.player, shadow: Object.assign({}, st.opts.shadow), outline: st.opts.outline,
      };
      if (opts.shadow.mode === 'separate' && !st.shadowPic) opts.shadow.mode = 'none';
      const frames = st.src.images.map((im, i) => {
        const img = scaled(im, st.scale, st.smooth);
        const mask = st.mask && st.mask[i] ? scaled(st.mask[i], st.scale, st.smooth).data : null;
        const shadow = st.shadowPic && st.shadowPic[i] ? scaled(st.shadowPic[i], st.scale, st.smooth).data : null;
        return C.convertImage({ width: img.width, height: img.height, data: img.data, hotspotX: anchor.x * k, hotspotY: anchor.y * k, mask, shadow }, opts);
      });
      const stored = C.storedAngles(st.angles, st.mirror);
      const res = { frames, stored, perDir: frames.length % stored === 0 ? frames.length / stored : 0, error: null };
      if (!res.perDir) res.error = `${frames.length} frames do not split into ${stored} directions: change the angles or the number of pictures.`;
      let cp = 0, cc = 0, cs = 0;
      for (const f of frames) for (let i = 0; i < f.kind.length; i++) {
        const t = f.kind[i];
        if (t === C.PLAYER) cp++; else if (t === C.COLOUR && f.value[i]) cc++; else if (t === C.SHADOW || (t === C.COLOUR && !f.value[i])) cs++;
      }
      const tot = Math.max(1, cp + cc);
      res.stats = `${frames.length} frames &middot; player colour ${Math.round(cp * 100 / tot)}% of the drawn pixels &middot; ${cs ? 'with' : 'no'} shadow`;
      st.result = res;
      st.frameCache.clear();
      st.view.angle = Math.min(st.view.angle, Math.max(0, st.angles - 1));
    } catch (e) {
      st.result = { frames: [], stored: 1, perDir: 0, error: 'Conversion failed: ' + e.message };
    } finally {
      if (st) $('[data-r="busy"]').hidden = true;
    }
  }

  // ------------------------------------------------------------------ stage
  function loadGrass() {
    S.api('/api/game-file?path=' + encodeURIComponent('_common/terrain/textures/g_grs_00_color.png'))
      .then(r => r.blob()).then(b => createImageBitmap(b)).then(bmp => { if (st) st.grass = bmp; }).catch(() => {});
  }

  function frameCanvas(which, frame, player, outlineView) {
    const key = which + ':' + player + ':' + (outlineView ? 1 : 0) + ':' + frame;
    let c = st.frameCache.get(key);
    if (c) return c;
    const fr = which === 'v' ? st.vanilla.frames[frame] : st.result.frames[frame];
    if (!fr) return null;
    c = document.createElement('canvas');
    c.width = fr.width; c.height = fr.height;
    const px = C.render(fr, st.palette, { player, outline: outlineView });
    if (outlineView) {
      // behind a building only the outline shows
      for (let i = 0; i < fr.kind.length; i++) if (fr.kind[i] !== C.OUTLINE1 && fr.kind[i] !== C.OUTLINE2) px[i * 4 + 3] = Math.min(px[i * 4 + 3], 40);
    }
    c.getContext('2d').putImageData(new ImageData(px, fr.width, fr.height), 0, 0);
    c.hx = fr.hotspotX; c.hy = fr.hotspotY;
    st.frameCache.set(key, c);
    return c;
  }

  function drawGround(ctx, cx, cy, z, tiles) {
    const hw = TILE_W / 2 * z, hh = TILE_H / 2 * z;
    ctx.save();
    if (st.view.grass) {
      ctx.beginPath();
      ctx.moveTo(cx, cy - hh * tiles); ctx.lineTo(cx + hw * tiles, cy); ctx.lineTo(cx, cy + hh * tiles); ctx.lineTo(cx - hw * tiles, cy);
      ctx.closePath();
      if (st.grass) {
        const pat = ctx.createPattern(st.grass, 'repeat');
        const s = st.grass.width / 4;   // the texture repeats every 4 tiles (scnmap.js TEX_TILES)
        pat.setTransform(new DOMMatrix([hw / s, hh / s, -hw / s, hh / s, cx, cy - hh * tiles]));
        ctx.fillStyle = pat;
      } else ctx.fillStyle = '#5d7a32';
      ctx.fill();
      // tile grid, faint: `tiles` (odd) tiles along each axis, so the middle tile is the unit's
      ctx.strokeStyle = 'rgba(0,0,0,.14)';
      ctx.lineWidth = 1;
      const top = [cx, cy - hh * tiles], left = [cx - hw * tiles, cy], right = [cx + hw * tiles, cy], bottom = [cx, cy + hh * tiles];
      const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
      ctx.beginPath();
      for (let j = 1; j < tiles; j++) {
        const t = j / tiles;
        let p = lerp(top, left, t), q = lerp(right, bottom, t);
        ctx.moveTo(p[0], p[1]); ctx.lineTo(q[0], q[1]);
        p = lerp(top, right, t); q = lerp(left, bottom, t);
        ctx.moveTo(p[0], p[1]); ctx.lineTo(q[0], q[1]);
      }
      ctx.stroke();
    }
    // the unit's own tile
    ctx.beginPath();
    ctx.moveTo(cx, cy - hh); ctx.lineTo(cx + hw, cy); ctx.lineTo(cx, cy + hh); ctx.lineTo(cx - hw, cy); ctx.closePath();
    ctx.strokeStyle = 'rgba(255,255,255,.35)'; ctx.lineWidth = 1; ctx.stroke();
    // footprint ellipse: a circle of radius r tiles on the ground is an ellipse r*sqrt(2)*half-tile wide
    const r = st.guide;
    if (r > 0) {
      ctx.beginPath();
      ctx.ellipse(cx, cy, r * Math.SQRT2 * hw, r * Math.SQRT2 * hh, 0, 0, Math.PI * 2);
      ctx.strokeStyle = 'rgba(255,255,255,.85)'; ctx.lineWidth = Math.max(1, z * 0.75); ctx.stroke();
    }
    ctx.restore();
  }

  function drawSprite(ctx, which, frame, cx, cy, z, mirrored) {
    const c = frameCanvas(which, frame, st.view.player, st.view.outline);
    if (!c) return;
    ctx.save();
    ctx.imageSmoothingEnabled = false;
    if (mirrored) {
      ctx.translate(cx, cy); ctx.scale(-1, 1);
      ctx.drawImage(c, -c.hx * z, -c.hy * z, c.width * z, c.height * z);
    } else ctx.drawImage(c, cx - c.hx * z, cy - c.hy * z, c.width * z, c.height * z);
    ctx.restore();
  }

  function drawAnchor(ctx, cx, cy) {
    ctx.save();
    ctx.strokeStyle = '#ffe36b'; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(cx - 7, cy + .5); ctx.lineTo(cx + 8, cy + .5); ctx.moveTo(cx + .5, cy - 7); ctx.lineTo(cx + .5, cy + 8); ctx.stroke();
    ctx.restore();
  }

  // frame index (in the SLP) shown now for an animation with perDir frames per direction
  function animFrame(perDir, rate, delay, t) {
    if (perDir <= 1) return 0;
    const r = Math.max(0.01, rate) / st.view.speed;
    const loopT = perDir * r + Math.max(0, delay) / st.view.speed;
    const tt = t % loopT;
    return Math.min(perDir - 1, Math.floor(tt / r));
  }

  function loop() {
    if (!st) return;
    st.raf = requestAnimationFrame(loop);
    if (!st.t0) st.t0 = performance.now();
    if (st.view.playing) st.t = (performance.now() - st.t0) / 1000;
    draw();
  }

  function draw() {
    const cv = st.canvas, stage = $('[data-r="stage"]');
    const W = stage.clientWidth, H = stage.clientHeight;
    if (cv.width !== W || cv.height !== H) { cv.width = W; cv.height = H; }
    const ctx = cv.getContext('2d');
    ctx.clearRect(0, 0, W, H);
    const res = st.result;
    $('[data-r="empty"]').hidden = !!(st.src || st.vanilla);
    const z = st.view.zoom;
    const t = st.t || 0;
    const mode = st.view.mode;
    const table = C.angleTable(st.angles, st.mirror);
    const a = table[st.view.angle] || table[0];
    $('[data-r="angle"]').textContent = compass(a.deg);
    st.stageMap = null;
    if (mode === 'sheet') return drawSheet(ctx, W, H);
    if (mode === 'ring') return drawRing(ctx, W, H, table, t);
    const have = res && res.frames.length && res.perDir;
    if (mode === 'compare') {
      const half = W / 2;
      ctx.fillStyle = 'rgba(255,255,255,.08)'; ctx.fillRect(half - 1, 0, 2, H);
      label(ctx, 'Yours', half / 2, 22);
      label(ctx, st.vanilla ? `Game: ${st.vanilla.graphic.name} (SLP ${st.vanilla.graphic.slp})` : 'Game: pick a unit and animation (section 6)', half + half / 2, 22);
      const cy = H * 0.62;
      drawGround(ctx, half / 2, cy, z, 3);
      drawGround(ctx, half + half / 2, cy, z, 3);
      if (have) {
        const f = animFrame(res.perDir, st.frameRate, st.replayDelay, t);
        drawSprite(ctx, 'r', a.stored * res.perDir + f, half / 2, cy, z, a.mirrored);
      }
      if (st.vanilla) {
        const g = st.vanilla.graphic;
        const vt = C.angleTable(g.angles, g.mirror);
        // the same compass direction (nearest angle of the game graphic)
        let best = vt[0];
        for (const x of vt) if (angDist(x.deg, a.deg) < angDist(best.deg, a.deg)) best = x;
        const per = Math.max(1, Math.floor(st.vanilla.frames.length / Math.max(1, g.stored_angles)));
        const f = animFrame(Math.min(per, g.frames), g.frame_rate, g.replay_delay, t);
        drawSprite(ctx, 'v', best.stored * per + f, half + half / 2, cy, z, best.mirrored);
      }
      return;
    }
    const cx = W / 2, cy = H * 0.62;
    drawGround(ctx, cx, cy, z, 5);
    if (have) {
      const f = animFrame(res.perDir, st.frameRate, st.replayDelay, t);
      drawSprite(ctx, 'r', a.stored * res.perDir + f, cx, cy, z, a.mirrored);
      st.stageMap = { cx, cy, z, mirrored: a.mirrored };
    } else if (res && res.error) {
      label(ctx, res.error, W / 2, 30, '#ffb4a4');
    }
    drawAnchor(ctx, cx, cy);
  }

  function angDist(a, b) { const d = Math.abs(a - b) % 360; return d > 180 ? 360 - d : d; }

  function label(ctx, text, x, y, color) {
    ctx.save();
    ctx.font = '600 14px "EB Garamond", Georgia, serif';
    ctx.textAlign = 'center';
    ctx.fillStyle = 'rgba(0,0,0,.55)';
    const w = ctx.measureText(text).width + 16;
    ctx.fillRect(x - w / 2, y - 14, w, 20);
    ctx.fillStyle = color || '#f3e2b8';
    ctx.fillText(text, x, y + 1);
    ctx.restore();
  }

  function drawRing(ctx, W, H, table, t) {
    const res = st.result;
    if (!res || !res.perDir) { label(ctx, res && res.error ? res.error : 'Load a picture', W / 2, 30); return; }
    const z = Math.max(1, Math.floor(st.view.zoom / 2));
    const cx = W / 2, cy = H / 2 + 20;
    const rx = Math.min(W * 0.36, 360), ry = Math.min(H * 0.34, 220);
    drawGround(ctx, cx, cy, z, 7);
    ctx.save(); ctx.strokeStyle = 'rgba(255,255,255,.2)'; ctx.setLineDash([4, 6]);
    ctx.beginPath(); ctx.ellipse(cx, cy, rx, ry, 0, 0, Math.PI * 2); ctx.stroke(); ctx.restore();
    const f = animFrame(res.perDir, st.frameRate, st.replayDelay, t);
    // back row first so nearer units overlap farther ones
    const items = table.map((a, i) => {
      const rad = a.deg * Math.PI / 180;
      return { a, i, x: cx + Math.sin(rad) * rx, y: cy - Math.cos(rad) * ry };
    }).sort((p, q) => p.y - q.y);
    for (const it of items) {
      drawSprite(ctx, 'r', it.a.stored * res.perDir + f, it.x, it.y, z, it.a.mirrored);
      label(ctx, `${compass(it.a.deg)}${it.a.mirrored ? ' (mirror)' : ''}`, it.x, it.y + 26);
    }
  }

  function drawSheet(ctx, W, H) {
    const res = st.result;
    if (!res || !res.frames.length) { label(ctx, 'Load a picture', W / 2, 30); return; }
    const per = res.perDir || res.frames.length;
    let maxW = 0, maxH = 0;
    for (const f of res.frames) { maxW = Math.max(maxW, f.width); maxH = Math.max(maxH, f.height); }
    const cols = per, rows = Math.ceil(res.frames.length / per);
    const fit = Math.floor(Math.min((W - 40) / (cols * (maxW + 8)), (H - 50) / (rows * (maxH + 18))));
    const z = clamp(fit || 1, 1, st.view.zoom);
    const cw = (maxW + 8) * z, ch = (maxH + 18) * z;
    const scaleDown = Math.min(1, (W - 40) / (cols * cw), (H - 50) / (rows * ch));
    ctx.save();
    ctx.translate(20, 30);
    ctx.scale(scaleDown, scaleDown);
    res.frames.forEach((f, i) => {
      const c = frameCanvas('r', i, st.view.player, st.view.outline);
      const x = (i % cols) * cw, y = Math.floor(i / cols) * ch;
      ctx.fillStyle = 'rgba(255,255,255,.05)'; ctx.fillRect(x, y, cw - 4, ch - 4);
      ctx.imageSmoothingEnabled = false;
      ctx.drawImage(c, x + (cw - c.width * z) / 2, y + 4, c.width * z, c.height * z);
      ctx.fillStyle = 'rgba(243,226,184,.7)'; ctx.font = '11px sans-serif';
      ctx.fillText(String(i), x + 3, y + ch - 8);
    });
    ctx.restore();
    label(ctx, `${res.frames.length} frames: ${rows} direction${rows === 1 ? '' : 's'} (rows) x ${per} (columns)`, W / 2, 18);
  }

  function onStageDown(e) {
    if (!st.stageMap || st.view.mode !== 'single' || !st.anchor) return;
    const r = st.canvas.getBoundingClientRect();
    const px = e.clientX - r.left, py = e.clientY - r.top;
    const m = st.stageMap;
    let dx = (px - m.cx) / m.z, dy = (py - m.cy) / m.z;
    if (m.mirrored) dx = -dx;
    const k = 100 / st.scale;
    st.anchor = { x: Math.round(st.anchor.x + dx * k), y: Math.round(st.anchor.y + dy * k) };
    st.dirty = true;
    convertSoon();
    renderPanel();
  }

  // ------------------------------------------------------------------ dialogs
  async function openGameDialog(preset) {
    const modal = document.getElementById('modal-container');
    const t = st.target;
    let unit = preset && preset.unit != null ? preset.unit : (templateUnit() != null ? templateUnit() : 4);
    let anim = preset && preset.anim ? preset.anim : t.anim;
    let anims = null, decoded = null, graphic = null, slpNo = null, query = '';
    modal.innerHTML = `
      <div class="modal-dialog dialog-lg sps-dlg" role="dialog" aria-modal="true" aria-label="Open game sprite">
        <div class="modal-header"><h4 class="modal-title">Game sprite</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body">
          <div class="sps-dlg-grid">
            <div>
              <input type="search" class="form-input" data-d="q" placeholder="Search units: archer, knight, 4...">
              <select class="form-select" data-d="unit" size="9"></select>
              <label class="sps-dlg-l">Animation <select class="form-select" data-d="anim"></select></label>
              <label class="sps-dlg-l">or SLP number <input type="number" class="form-input" data-d="slp" min="1" placeholder="e.g. 12"></label>
              <p class="sps-hint" data-d="info"></p>
            </div>
            <div class="sps-dlg-view"><canvas data-d="cv"></canvas></div>
          </div>
        </div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          <button class="btn btn-ghost btn-sm" data-d="cancel">Close</button>
          <button class="btn btn-wood btn-sm" data-d="png" disabled title="Save all frames as one PNG sheet to repaint">Export PNG</button>
          <button class="btn btn-wood btn-sm" data-d="compare" disabled title="Show it next to yours in the Compare view">Compare with it</button>
          <button class="btn btn-save btn-sm" data-d="template" disabled title="Load it into the studio: same frames, angles and anchors; Save writes it to the mod">Use as template</button>
        </div>
      </div>`;
    modal.style.display = 'flex';
    const q = (s) => modal.querySelector(`[data-d="${s}"]`);
    const closeDlg = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = closeDlg;
    q('cancel').onclick = closeDlg;
    const fillUnits = () => {
      const qq = query.trim().toLowerCase();
      let list = catalogUnits().filter(u => u.graphic >= 0);
      if (qq) list = list.filter(u => String(u.id) === qq || (u.name || '').toLowerCase().includes(qq) || (u.internal || '').toLowerCase().includes(qq));
      else list = list.filter(u => u.type === 70 && u.name && !u.hidden);
      list = list.slice(0, 300);
      if (!list.some(u => u.id === unit)) { const cu = unitById(unit); if (cu) list.unshift(cu); }
      q('unit').innerHTML = list.map(u => opt(u.id, unitLabel(u), unit)).join('');
    };
    const show = () => {
      const cv = q('cv');
      const btns = ['png', 'compare', 'template'];
      btns.forEach(b => { q(b).disabled = !decoded; });
      if (!decoded) { cv.width = 10; cv.height = 10; return; }
      const per = graphic && decoded.frames.length % graphic.stored_angles === 0 ? decoded.frames.length / graphic.stored_angles : decoded.frames.length;
      const sh = C.sheet(decoded.frames, st.palette, per, { player: st.view.player });
      cv.width = sh.width; cv.height = sh.height;
      cv.getContext('2d').putImageData(new ImageData(sh.data, sh.width, sh.height), 0, 0);
      cv.style.width = Math.min(sh.width * 2, 1400) + 'px';
      q('info').innerHTML = `SLP ${slpNo}: ${decoded.frames.length} frames${graphic ? `, graphic ${graphic.id} ${esc(graphic.name)}: ${graphic.frames} frames &times; ${graphic.angles} angles${graphic.mirror ? ` (${graphic.stored_angles} in the SLP)` : ''}, ${graphic.frame_rate.toFixed(3)} s per frame` : ''}. Rows: directions, columns: frames.`;
    };
    const loadSlp = async (n, g) => {
      slpNo = n; graphic = g; decoded = null;
      q('info').textContent = 'Loading...';
      try {
        decoded = C.decode(await gameSlpBytes(n));
        if (!graphic) {
          const gs = await S.api('/api/graphic?slp=' + n).catch(() => []);
          graphic = Array.isArray(gs) && gs.length ? gs[0] : null;
        }
      } catch (e) { q('info').textContent = e.message; }
      show();
    };
    const loadUnit = async () => {
      try {
        anims = (await S.api(`/api/unit-anims?unit=${unit}`)).anims;
      } catch (e) { anims = null; }
      q('anim').innerHTML = ANIMS.map(([k, l]) => `<option value="${k}"${k === anim ? ' selected' : ''}${anims && anims[k] ? '' : ' disabled'}>${esc(l)}</option>`).join('');
      if (!anims || !anims[anim]) anim = (ANIMS.find(([k]) => anims && anims[k]) || ['standing'])[0];
      q('anim').value = anim;
      const g = anims && anims[anim];
      if (g && g.slp > 0) { q('slp').value = g.slp; await loadSlp(g.slp, g); }
      else { decoded = null; q('info').textContent = 'This unit has no such animation.'; show(); }
    };
    q('q').oninput = (e) => { query = e.target.value; fillUnits(); };
    q('unit').onchange = (e) => { unit = Number(e.target.value); loadUnit(); };
    q('anim').onchange = (e) => { anim = e.target.value; loadUnit(); };
    q('slp').onchange = (e) => { const n = Number(e.target.value); if (n > 0) loadSlp(n, null); };
    q('png').onclick = async () => {
      const per = graphic && decoded.frames.length % graphic.stored_angles === 0 ? decoded.frames.length / graphic.stored_angles : decoded.frames.length;
      await exportSheet(decoded.frames, per, `game_${slpNo}`);
    };
    q('compare').onclick = () => {
      if (!graphic) { toast('No game graphic uses that SLP', 'error'); return; }
      st.vanilla = { graphic, frames: decoded.frames };
      st.frameCache.clear();
      st.view.mode = 'compare';
      syncToolbar();
      closeDlg();
    };
    q('template').onclick = async () => {
      // the studio now targets this unit and animation and holds the game's frames as its picture
      if (anims && anims[anim] && graphic && graphic.slp === anims[anim].slp) {
        st.target.where = 'unit'; st.target.unit = unit; st.target.anim = anim; st.target.anims = anims;
        st.vanilla = { graphic, frames: decoded.frames };
        st.target.slp = await freeSlpId();
        st.editingSlp = null;
        const u = unitById(unit);
        if (u && u.size) st.guide = Math.round(Math.max(0.1, u.size[0]) * 100) / 100;
      }
      loadDecoded(decoded.frames, `game ${slpNo}.slp`, graphic);
      closeDlg();
    };
    fillUnits();
    await loadUnit();
  }

  async function openModDialog() {
    let names = [];
    try { names = (await S.api(`/api/files?folder=${encodeURIComponent(S.state.currentModFolder)}&dir=${encodeURIComponent(MOD_GFX_DIR)}`)).filter(n => /\.slp$/i.test(n)).sort(natural); }
    catch (_) { names = []; }
    if (!names.length) { toast('This mod has no sprites in ' + MOD_GFX_DIR, 'info'); return; }
    const modal = document.getElementById('modal-container');
    modal.innerHTML = `
      <div class="modal-dialog dialog-md" role="dialog" aria-modal="true" aria-label="Open mod sprite">
        <div class="modal-header"><h4 class="modal-title">Open a sprite of this mod</h4><button class="btn-modal-close" aria-label="Close">&times;</button></div>
        <div class="modal-body"><select class="form-select" size="10" data-d="list">${names.map(n => opt(n, n, names[0])).join('')}</select>
          <p class="sps-hint">Saving writes back to the same file unless you change the SLP id.</p></div>
        <div class="modal-footer"><span class="modal-footer-space"></span>
          <button class="btn btn-ghost btn-sm" data-d="cancel">Cancel</button><button class="btn btn-save btn-sm" data-d="ok">Open</button></div>
      </div>`;
    modal.style.display = 'flex';
    const closeDlg = () => { modal.style.display = 'none'; modal.innerHTML = ''; };
    modal.querySelector('.btn-modal-close').onclick = closeDlg;
    modal.querySelector('[data-d="cancel"]').onclick = closeDlg;
    modal.querySelector('[data-d="ok"]').onclick = () => { const n = modal.querySelector('[data-d="list"]').value; closeDlg(); openModSlp(n); };
  }

  async function openModSlp(name) {
    try {
      const bytes = await modFileBytes(`${MOD_GFX_DIR}/${name}`);
      const d = C.decode(bytes);
      const id = parseInt(name, 10);
      // find where the mod uses it, to preselect unit and animation
      for (const f of civFiles()) {
        const civ = modData().civs[f] || {};
        const hit = findUse(civ, id);
        if (hit) { st.target.civ = f; Object.assign(st.target, hit); break; }
      }
      st.target.slp = Number.isInteger(id) ? id : null;
      if (st.target.where && templateUnit() != null) await loadTargetAnims();
      const g = st.target.anims && st.target.anims[st.target.anim];
      loadDecoded(d.frames, name, g ? Object.assign({}, g, { stored_angles: g.stored_angles }) : null);
      st.editingSlp = st.target.slp;
      st.dirty = false;
    } catch (e) { toast('Could not open ' + name + ': ' + e.message, 'error'); }
  }

  function findUse(civ, id) {
    const inG = (g) => { if (!g) return null; for (const [k] of ANIMS) { const v = g[k]; if (v === id || (v && v.slp === id)) return k; } return null; };
    for (const [u, o] of Object.entries(civ.units || {})) { const a = inG(o && o.graphics); if (a) return { where: 'unit', unit: Number(u), anim: a }; }
    const cus = civ.custom_units || [];
    for (let i = 0; i < cus.length; i++) { const a = inG(cus[i].graphics); if (a) return { where: 'custom:' + i, anim: a }; }
    if (civ.unique_unit) {
      let a = inG(civ.unique_unit.graphics); if (a) return { where: 'unique', anim: a };
      a = inG(civ.unique_unit.elite_graphics); if (a) return { where: 'unique-elite', anim: a };
    }
    return null;
  }

  async function exportSheet(frames, perDir, stem) {
    const sh = C.sheet(frames, st.palette, perDir, { template: true });
    const img = { width: sh.width, height: sh.height, data: sh.data };
    const blob = await pngBlob(img);
    const name = `${stem}_${sh.cols}x${sh.rows}_anchor${sh.hx}x${sh.hy}.png`;
    let saved = '';
    try {
      await putModFile(`${SRC_DIR}/${name}`, new Uint8Array(await blob.arrayBuffer()));
      saved = ` and into the mod as ${SRC_DIR}/${name}`;
    } catch (_) { /* download only */ }
    download(blob, name);
    st.template = { name, cols: sh.cols, rows: sh.rows, width: sh.width, height: sh.height, hx: sh.hx, hy: sh.hy };
    status(`Exported ${name} (${sh.cols} frames x ${sh.rows} directions, cell ${sh.cellW}x${sh.cellH}, anchor ${sh.hx},${sh.hy})${saved}. Repaint it and drop it back: the grid and anchor are taken from it.`, 'ok');
  }

  // ------------------------------------------------------------------ events
  function status(text, kind) {
    const el = $('[data-r="status"]');
    el.textContent = text;
    el.className = 'sps-status' + (kind ? ' is-' + kind : '');
  }
  function updateHeader() {
    const sub = $('[data-r="subtitle"]');
    const t = st.target, u = unitById(templateUnit());
    sub.textContent = (st.src ? st.src.name : 'No picture yet') + (u ? ` → ${u.name || u.internal} ${t.anim}` : '');
  }
  function syncToolbar() {
    $$('[data-view]').forEach(b => b.classList.toggle('active', b.dataset.view === st.view.mode));
    $('[data-x="play"]').innerHTML = st.view.playing ? '&#10074;&#10074;' : '&#9654;';
    renderSwatches();
  }
  function togglePlay() {
    st.view.playing = !st.view.playing;
    if (st.view.playing) st.t0 = performance.now() - (st.t || 0) * 1000;
    syncToolbar();
  }
  function turn(d) {
    const n = Math.max(1, st.angles);
    st.view.angle = (st.view.angle + d + n) % n;
  }

  async function onClick(e) {
    const b = e.target.closest('[data-x], [data-view], [data-player]');
    if (!b || !st.root.contains(b)) return;
    if (b.dataset.view) { st.view.mode = b.dataset.view; syncToolbar(); return; }
    if (b.dataset.player) { st.view.player = Number(b.dataset.player); st.frameCache.clear(); syncToolbar(); return; }
    switch (b.dataset.x) {
      case 'close': close(); break;
      case 'browse': $('[data-r="file"]').click(); break;
      case 'pick-mask': if (!st.src) toast('Load the picture first', 'error'); else $('[data-r="file-mask"]').click(); break;
      case 'pick-shadow': if (!st.src) toast('Load the picture first', 'error'); else $('[data-r="file-shadow"]').click(); break;
      case 'clear-mask': st.mask = null; if (st.opts.player.mode === 'mask') st.opts.player.mode = 'magenta'; convertSoon(); renderPanel(); break;
      case 'clear-shadow': st.shadowPic = null; if (st.opts.shadow.mode === 'separate') st.opts.shadow.mode = 'generate'; convertSoon(); renderPanel(); break;
      case 'auto-anchor': autoAnchor(); st.dirty = true; convertSoon(); renderPanel(); break;
      case 'shadow-game': Object.assign(st.opts.shadow, { angle: 225, length: 0.55, squash: 0.45, blur: 2, opacity: 0.5 }); convertSoon(); renderPanel(); break;
      case 'play': togglePlay(); break;
      case 'prev-angle': turn(-1); break;
      case 'next-angle': turn(1); break;
      case 'open-game': openGameDialog(); break;
      case 'open-mod': openModDialog(); break;
      case 'template-target': openGameDialog({ unit: templateUnit(), anim: st.target.anim }); break;
      case 'use-game-layout': {
        const g = st.target.anims && st.target.anims[st.target.anim];
        if (g) { st.angles = g.angles; st.mirror = !!g.mirror; st.frameRate = g.frame_rate || 0.1; st.replayDelay = g.replay_delay; await convertNow(); renderPanel(); }
        break;
      }
      case 'export':
        if (!st.result || !st.result.frames.length) { toast('Nothing to export yet', 'error'); break; }
        await exportSheet(st.result.frames, st.result.perDir || st.result.frames.length, (st.target.slp || 'sprite') + '');
        break;
      case 'save':
        if (st.target.slp == null && civFiles().length) { st.target.slp = await freeSlpId(); renderPanel(); }
        await save();
        break;
      case 'test': testIt(); break;
      default: break;
    }
  }

  async function onChange(e) {
    const el = e.target, v = el.dataset && el.dataset.v;
    if (!v) return;
    const o = st.opts;
    const n = Number(el.value);
    switch (v) {
      case 'speed': st.view.speed = n; return;
      case 'zoom': st.view.zoom = n; return;
      case 'outline-view': st.view.outline = el.checked; st.frameCache.clear(); return;
      case 'grass': st.view.grass = el.checked; return;
      case 'cols': st.grid.cols = n; resliceSheet(); autoAnchorIfNone(); break;
      case 'rows': st.grid.rows = n; resliceSheet(); autoAnchorIfNone(); break;
      case 'scale': st.scale = clamp(n || 100, 10, 400); break;
      case 'smooth': st.smooth = el.checked; break;
      case 'angles': st.angles = n; break;
      case 'mirror': st.mirror = el.checked; break;
      case 'frame-rate': st.frameRate = clamp(n || 0.1, 0.01, 5); renderPanel(); return;
      case 'replay': st.replayDelay = clamp(n || 0, 0, 20); return;
      case 'ax': st.anchor = Object.assign(st.anchor || { x: 0, y: 0 }, { x: Math.round(n) }); break;
      case 'ay': st.anchor = Object.assign(st.anchor || { x: 0, y: 0 }, { y: Math.round(n) }); break;
      case 'guide': st.guide = clamp(n || 0, 0, 3); return;
      case 'dither': o.dither = el.value; break;
      case 'metric': o.metric = el.value; break;
      case 'pmode': o.player.mode = el.value; break;
      case 'pkey': o.player.key = [1, 3, 5].map(i => parseInt(el.value.slice(i, i + 2), 16)); break;
      case 'smode': o.shadow.mode = el.value; break;
      case 'sstyle': o.shadow.style = el.value; break;
      case 'outline': o.outline = el.checked; break;
      case 'civ': st.target.civ = el.value; st.target.where = 'unit'; await loadTargetAnims(); return;
      case 'where': st.target.where = el.value; await loadTargetAnims(); return;
      case 'unit': st.target.unit = n; await loadTargetAnims(); if (st.target.slp == null) { st.target.slp = await freeSlpId(); renderPanel(); } return;
      case 'anim': st.target.anim = el.value; loadVanilla(); renderPanel(); return;
      case 'slp': st.target.slp = n > 0 ? Math.floor(n) : null; renderPanel(); return;
      default: return;
    }
    st.dirty = true;
    await convertNow();
    renderPanel();
  }

  function autoAnchorIfNone() { if (!st.anchor) autoAnchor(); }

  function onInput(e) {
    const el = e.target, v = el.dataset && el.dataset.v;
    if (!v) return;
    const o = st.opts, n = Number(el.value);
    switch (v) {
      case 'strength': o.strength = n / 100; break;
      case 'ptol': o.player.tolerance = n; break;
      case 'sangle': o.shadow.angle = n; break;
      case 'slength': o.shadow.length = n / 100; break;
      case 'ssquash': o.shadow.squash = n / 100; break;
      case 'sblur': o.shadow.blur = n; break;
      case 'sopacity': o.shadow.opacity = n / 100; break;
      case 'unit-search': {
        st.unitQuery = el.value;
        const sel = $('[data-v="unit"]');
        if (sel) sel.innerHTML = unitOptions(st.target.unit);
        return;
      }
      default: return;
    }
    st.dirty = true;
    clearTimeout(convTimer);
    convTimer = setTimeout(() => convertNow(), 160);   // sliders: keep the panel, just convert
  }

  window.SpriteStudio = { open, close, isOpen: () => !!st, _state: () => st };
})();
