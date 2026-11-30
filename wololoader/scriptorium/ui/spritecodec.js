/**
 * SpriteCodec - the SLP 2.0N codec and picture conversion of Sprite Studio (spritestudio.js).
 *
 * Pure functions, no DOM: also loaded by tools/test_spritecodec.js under Node.
 *
 * File layout (little-endian): header 32 bytes ("2.0N", frame count i32, comment 24 bytes); frame
 * info 32 bytes each (command table offset, outline table offset, palette offset, properties,
 * width, height, hotspot x, hotspot y); per frame an outline table (left / right transparent
 * counts per row, u16 each, 0x8000 = empty row), a command table (u32 per row) and the row
 * commands. Commands, low nibble first (same list as slpdecode.js / tools/slpwrite.py):
 *   x0 lesser copy (n = cmd >> 2), x1 lesser skip, x2 greater copy ((cmd & 0xF0) << 4 | next),
 *   x3 greater skip, 06 player colour list, 07 colour fill, 0A player fill, 0B shadow run
 *   (n = high nibble or the next byte), 0F end of row, 0E extended:
 *     0x4E one outline-1 pixel, 0x5E n outline-1 pixels (n = next byte),
 *     0x6E one outline-2 pixel, 0x7E n outline-2 pixels; 0x0E..0x3E carry no pixels.
 *
 * What the game's own unit sprites look like (all 1768 files of resources/_common/drs/graphics
 * scanned, 2026-11-30):
 *   - Outline-1 pixels (the player-colour silhouette shown when a unit walks behind a building)
 *     are the transparent pixels OUTSIDE the sprite that touch it left, right, up or down; holes
 *     inside the sprite get none. A shadow counts as part of the sprite. This rule reproduces the
 *     outline of every game frame tested (103 of 103, ships with shadows included): outline().
 *   - Units carry their shadow as palette index 0 pixels; HD 5.8 draws them solid dark. The 0x0B
 *     shadow command (used by building and tree shadow sprites) is drawn see-through, also in a
 *     unit's SLP (both checked in the hidden test game, 2026-11-30).
 *   - Player colour values are shades 0..7 (0 darkest) of the player's ramp (PLAYER_BASE below
 *     + shade: blue 16..23, red 32..39, ...); a few files store 8 or 9.
 *   - Frame properties are 0x18 for sprites with an outline, 0x10 for the others (some 0).
 *   - A graphic with angle_count A and mirroring_mode != 0 stores A / 2 + 1 directions, the first
 *     facing the viewer (south), turning through west to north; the game mirrors the others.
 *     Frames are stored direction by direction.
 *
 * Kinds of a decoded cell (kind[] / value[] arrays of width * height):
 *   TRANSPARENT 0, COLOUR 1 (value = palette index), PLAYER 2 (value = shade), SHADOW 3 (0x0B),
 *   OUTLINE1 4, OUTLINE2 5. 0..3 are the numbers slpdecode.js uses.
 */
(function () {
  'use strict';

  const TRANSPARENT = 0, COLOUR = 1, PLAYER = 2, SHADOW = 3, OUTLINE1 = 4, OUTLINE2 = 5;
  const MAX_CELLS = 1 << 24;
  const PROPS_OUTLINED = 0x18, PROPS_PLAIN = 0x10;
  // Player colours 1..8 (blue, red, green, yellow, cyan, purple, grey, orange): first palette entry of
  // the ramp and the outline colour, from the dat's player colour table (player_color_base,
  // outline_color; read with tools/datfile.py on 2026-11-30). The ramps are not in player order.
  const PLAYER_BASE = [16, 32, 48, 64, 96, 112, 128, 80];
  const PLAYER_OUTLINE = [242, 36, 241, 243, 251, 252, 135, 244];

  function u16(u8, p) { return u8[p] | (u8[p + 1] << 8); }
  function u32(u8, p) { return (u8[p] | (u8[p + 1] << 8) | (u8[p + 2] << 16) | (u8[p + 3] << 24)) >>> 0; }
  function i32(u8, p) { return u8[p] | (u8[p + 1] << 8) | (u8[p + 2] << 16) | (u8[p + 3] << 24); }

  // ------------------------------------------------------------------ decode
  function decodeRow(u8, p, x, w, kind, value, base) {
    const len = u8.length;
    const need = (n) => { if (p + n > len) throw new Error('SLP data is truncated'); };
    const put = (k, v) => {
      if (x >= w) throw new Error('SLP row is wider than its frame');
      kind[base + x] = k; value[base + x] = v; x++;
    };
    for (;;) {
      need(1);
      const c = u8[p++];
      const lo = c & 0x0F;
      if (c === 0x0F) return;
      if (lo === 0x0E) {
        const hi = c >> 4;
        if (hi === 4) put(OUTLINE1, 0);
        else if (hi === 6) put(OUTLINE2, 0);
        else if (hi === 5 || hi === 7) {
          need(1);
          const n = u8[p++];
          for (let i = 0; i < n; i++) put(hi === 5 ? OUTLINE1 : OUTLINE2, 0);
        } else if (hi > 3) {
          throw new Error('SLP extended command 0x' + c.toString(16) + ' is not supported');
        }
        continue;   // 0x0E..0x3E: drawing hints, no pixels
      }
      if (lo === 0x06 || lo === 0x07 || lo === 0x0A || lo === 0x0B) {
        let n = c >> 4;
        if (n === 0) { need(1); n = u8[p++]; }
        if (lo === 0x06) { need(n); for (let i = 0; i < n; i++) put(PLAYER, u8[p++]); }
        else if (lo === 0x0B) { for (let i = 0; i < n; i++) put(SHADOW, 0); }
        else { need(1); const v = u8[p++]; for (let i = 0; i < n; i++) put(lo === 0x07 ? COLOUR : PLAYER, v); }
      } else if ((c & 0x03) === 0 || (c & 0x03) === 1) {
        let n = c >> 2;
        if (n === 0) { need(1); n = u8[p++]; }   // openage cmd_or_next; the game's files never use it
        if ((c & 0x03) === 0) { need(n); for (let i = 0; i < n; i++) put(COLOUR, u8[p++]); }
        else for (let i = 0; i < n; i++) put(TRANSPARENT, 0);
      } else {
        need(1);
        const n = ((c & 0xF0) << 4) | u8[p++];
        if (lo === 0x02) { need(n); for (let i = 0; i < n; i++) put(COLOUR, u8[p++]); }
        else for (let i = 0; i < n; i++) put(TRANSPARENT, 0);
      }
    }
  }

  /** Decodes an SLP 2.0N file: { comment, frames: [{ width, height, hotspotX, hotspotY, properties, kind, value }] } */
  function decode(input) {
    const u8 = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (u8.length < 32) throw new Error('Not an SLP file (too short)');
    const sig = String.fromCharCode(u8[0], u8[1], u8[2], u8[3]);
    if (sig !== '2.0N') throw new Error('Not an SLP 2.0N file (header "' + sig + '")');
    let comment = '';
    for (let i = 8; i < 32 && u8[i] !== 0; i++) comment += String.fromCharCode(u8[i]);
    const n = i32(u8, 4);
    if (n < 0 || 32 + 32 * n > u8.length) throw new Error('SLP frame table is truncated');
    const frames = [];
    for (let f = 0; f < n; f++) {
      const o = 32 + 32 * f;
      const cmdTab = u32(u8, o), outline = u32(u8, o + 4);
      const width = i32(u8, o + 16), height = i32(u8, o + 20);
      if (width <= 0 || height <= 0 || width * height > MAX_CELLS) throw new Error('SLP frame ' + f + ' has a bad size');
      if (outline + 4 * height > u8.length || cmdTab + 4 * height > u8.length) throw new Error('SLP frame ' + f + ' tables are outside the file');
      const kind = new Uint8Array(width * height), value = new Uint8Array(width * height);
      for (let y = 0; y < height; y++) {
        const left = u16(u8, outline + 4 * y), right = u16(u8, outline + 4 * y + 2);
        if ((left & 0x8000) || (right & 0x8000)) continue;
        const p = u32(u8, cmdTab + 4 * y);
        if (p >= u8.length) throw new Error('SLP frame ' + f + ' row ' + y + ' points outside the file');
        decodeRow(u8, p, left, width, kind, value, y * width);
      }
      frames.push({ width, height, hotspotX: i32(u8, o + 24), hotspotY: i32(u8, o + 28), properties: u32(u8, o + 12), kind, value });
    }
    return { comment, frames };
  }

  // ------------------------------------------------------------------ encode
  // The same runs and chunk sizes as tools/slpwrite.py (_runs / _encode_row), so frames without
  // outline pixels encode byte for byte like it and like SlpCreator.encode.
  function encodeRow(kind, value, base, w) {
    let left = 0;
    while (left < w && kind[base + left] === TRANSPARENT) left++;
    if (left === w) return { left: 0x8000, right: 0x8000, data: [0x0F] };
    let right = 0;
    while (kind[base + w - 1 - right] === TRANSPARENT) right++;
    const b = [];
    let x = left;
    const end = w - right;
    while (x < end) {
      const k = kind[base + x];
      let n = 1;
      while (x + n < end && kind[base + x + n] === k && n < 4095) n++;
      if (k === TRANSPARENT) {
        b.push(n < 64 ? (n << 2) | 1 : ((n >> 8) << 4) | 3);
        if (n >= 64) b.push(n & 0xFF);
      } else if (k === COLOUR) {
        b.push(n < 64 ? n << 2 : ((n >> 8) << 4) | 2);
        if (n >= 64) b.push(n & 0xFF);
        for (let i = 0; i < n; i++) b.push(value[base + x + i]);
      } else if (k === PLAYER || k === SHADOW) {
        const op = k === PLAYER ? 0x06 : 0x0B;
        for (let i = 0; i < n;) {
          const m = Math.min(n - i, 255);
          if (m < 16) b.push((m << 4) | op); else b.push(op, m);
          if (k === PLAYER) for (let j = 0; j < m; j++) b.push(value[base + x + i + j]);
          i += m;
        }
      } else if (k === OUTLINE1 || k === OUTLINE2) {
        const one = k === OUTLINE1 ? 0x4E : 0x6E, many = k === OUTLINE1 ? 0x5E : 0x7E;
        for (let i = 0; i < n;) {
          const m = Math.min(n - i, 255);
          if (m === 1) b.push(one); else b.push(many, m);
          i += m;
        }
      } else {
        throw new Error('unknown cell kind ' + k);
      }
      x += n;
    }
    b.push(0x0F);
    return { left, right, data: b };
  }

  /**
   * Encodes frames ({ width, height, hotspotX, hotspotY, properties?, kind, value }) to SLP 2.0N
   * bytes. Layout as slpwrite.py: per frame outline table, command table, row data.
   */
  function encode(frames, comment) {
    const cm = String(comment == null ? 'Wololoader' : comment).slice(0, 24);
    const parts = [];
    let total = 32 + 32 * frames.length;
    const infos = new Uint8Array(32 * frames.length);
    const iv = new DataView(infos.buffer);
    frames.forEach((fr, f) => {
      const w = fr.width, h = fr.height;
      const rows = [];
      for (let y = 0; y < h; y++) rows.push(encodeRow(fr.kind, fr.value, y * w, w));
      const outlineOff = total;
      const tab = new Uint8Array(8 * h);
      const tv = new DataView(tab.buffer);
      const cmdOff = total + 4 * h;
      let p = total + 8 * h;
      rows.forEach((r, y) => {
        tv.setUint16(4 * y, r.left, true);
        tv.setUint16(4 * y + 2, r.right, true);
        tv.setUint32(4 * h + 4 * y, p, true);
        p += r.data.length;
      });
      parts.push(tab);
      for (const r of rows) parts.push(Uint8Array.from(r.data));
      total = p;
      iv.setUint32(32 * f, cmdOff, true);
      iv.setUint32(32 * f + 4, outlineOff, true);
      iv.setUint32(32 * f + 8, 0, true);
      iv.setUint32(32 * f + 12, fr.properties >>> 0 || 0, true);
      iv.setInt32(32 * f + 16, w, true);
      iv.setInt32(32 * f + 20, h, true);
      iv.setInt32(32 * f + 24, fr.hotspotX | 0, true);
      iv.setInt32(32 * f + 28, fr.hotspotY | 0, true);
    });
    const out = new Uint8Array(total);
    out.set([0x32, 0x2E, 0x30, 0x4E], 0);   // "2.0N"
    new DataView(out.buffer).setInt32(4, frames.length, true);
    for (let i = 0; i < cm.length; i++) out[8 + i] = cm.charCodeAt(i) & 0x7F;
    out.set(infos, 32);
    let o = 32 + infos.length;
    for (const part of parts) { out.set(part, o); o += part.length; }
    return out;
  }

  // ------------------------------------------------------------------ frame helpers
  function blankFrame(w, h, hx, hy) {
    return { width: w, height: h, hotspotX: hx, hotspotY: hy, properties: 0, kind: new Uint8Array(w * h), value: new Uint8Array(w * h) };
  }

  /** Frame grown by `pad` transparent cells on every side (hotspot moves along). */
  function pad(fr, n) {
    const w = fr.width + 2 * n, h = fr.height + 2 * n;
    const out = blankFrame(w, h, fr.hotspotX + n, fr.hotspotY + n);
    out.properties = fr.properties;
    for (let y = 0; y < fr.height; y++) {
      out.kind.set(fr.kind.subarray(y * fr.width, (y + 1) * fr.width), (y + n) * w + n);
      out.value.set(fr.value.subarray(y * fr.width, (y + 1) * fr.width), (y + n) * w + n);
    }
    return out;
  }

  /** Frame cut to its non-transparent cells (a 1x1 transparent frame when empty). */
  function crop(fr) {
    const w = fr.width, h = fr.height;
    let x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      if (fr.kind[y * w + x] === TRANSPARENT) continue;
      if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
    }
    if (x1 < 0) { const e = blankFrame(1, 1, 0, 0); e.properties = fr.properties; return e; }
    const cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    const out = blankFrame(cw, ch, fr.hotspotX - x0, fr.hotspotY - y0);
    out.properties = fr.properties;
    for (let y = 0; y < ch; y++) {
      out.kind.set(fr.kind.subarray((y + y0) * w + x0, (y + y0) * w + x0 + cw), y * cw);
      out.value.set(fr.value.subarray((y + y0) * w + x0, (y + y0) * w + x0 + cw), y * cw);
    }
    return out;
  }

  /**
   * Adds the game's outline-1 cells (see the header) and returns a new, cropped frame.
   * Old outline cells are dropped first, so it can be run on any frame.
   */
  function outline(src) {
    const fr = pad(src, 1);
    const w = fr.width, h = fr.height, k = fr.kind;
    for (let i = 0; i < k.length; i++) if (k[i] === OUTLINE1 || k[i] === OUTLINE2) { k[i] = TRANSPARENT; fr.value[i] = 0; }
    const outside = new Uint8Array(w * h);
    const stack = [];
    const push = (x, y) => {
      const i = y * w + x;
      if (!outside[i] && k[i] === TRANSPARENT) { outside[i] = 1; stack.push(i); }
    };
    for (let x = 0; x < w; x++) { push(x, 0); push(x, h - 1); }
    for (let y = 0; y < h; y++) { push(0, y); push(w - 1, y); }
    while (stack.length) {
      const i = stack.pop(), x = i % w, y = (i - x) / w;
      if (x > 0) push(x - 1, y);
      if (x < w - 1) push(x + 1, y);
      if (y > 0) push(x, y - 1);
      if (y < h - 1) push(x, y + 1);
    }
    const solid = (i) => k[i] !== TRANSPARENT && k[i] !== OUTLINE1;
    const marks = [];
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const i = y * w + x;
      if (!outside[i]) continue;
      if ((x > 0 && solid(i - 1)) || (x < w - 1 && solid(i + 1)) || (y > 0 && solid(i - w)) || (y < h - 1 && solid(i + w))) marks.push(i);
    }
    for (const i of marks) k[i] = OUTLINE1;
    const out = crop(fr);
    out.properties = PROPS_OUTLINED;
    return out;
  }

  // ------------------------------------------------------------------ angles
  /** Directions stored in the SLP for a graphic with `angles` and `mirror` (see the header). */
  function storedAngles(angles, mirror) {
    angles = Math.max(1, angles | 0);
    return angles > 1 && mirror ? Math.floor(angles / 2) + 1 : angles;
  }

  /**
   * Screen direction of every angle 0..angles-1 of a graphic: { stored: index in the SLP,
   * mirrored: bool, deg: compass degrees on screen (0 = up/north, 90 = east, 180 = south) }.
   * Stored direction 0 faces south, then they turn through west to north.
   */
  function angleTable(angles, mirror) {
    angles = Math.max(1, angles | 0);
    const st = storedAngles(angles, mirror);
    const out = [];
    for (let a = 0; a < angles; a++) {
      const deg = (180 + a * 360 / angles) % 360;   // south, south-west, west, ...
      if (a < st) out.push({ stored: a, mirrored: false, deg });
      else out.push({ stored: angles - a, mirrored: true, deg });
    }
    return out;
  }

  // ------------------------------------------------------------------ colour
  function lin(v) { v /= 255; return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); }
  function lab(r, g, b) {
    const R = lin(r), G = lin(g), B = lin(b);
    const f = t => t > 0.008856 ? Math.cbrt(t) : 7.787 * t + 16 / 116;
    const X = f((0.4124 * R + 0.3576 * G + 0.1805 * B) / 0.95047);
    const Y = f(0.2126 * R + 0.7152 * G + 0.0722 * B);
    const Z = f((0.0193 * R + 0.1192 * G + 0.9505 * B) / 1.08883);
    return [116 * Y - 16, 500 * (X - Y), 200 * (Y - Z)];
  }

  // Palette entries the game's unit sprites never use for normal pixels (count of every colour
  // pixel in the outlined sprites of resources/_common/drs/graphics, 2026-11-30): 0 (the unit
  // shadow), the player-1 ramp 16..23, duplicates of black (10) and the special entries at the
  // end of the palette. Sprite Studio maps pictures onto the other 212 entries only.
  const UNIT_UNUSED = [0, 6, 7, 10, 12, 16, 17, 18, 19, 20, 21, 22, 23, 48, 111, 134, 142, 192, 199, 202, 207, 209,
    213, 214, 215, 219, 220, 221, 224, 225, 231, 240, 241, 242, 245, 246, 247, 248, 251, 252, 253, 254, 255];
  function unitPaletteIndices() {
    const skip = new Set(UNIT_UNUSED);
    const out = [];
    for (let i = 0; i < 256; i++) if (!skip.has(i)) out.push(i);
    return out;
  }

  /**
   * Nearest-colour lookup on `palette` (256 x [r, g, b]) restricted to `indices`.
   * metric 'lab' (CIE76, default) or 'rgb' (weighted "redmean"). Results are cached per 6-bit colour.
   */
  function makeQuantizer(palette, indices, metric) {
    const idx = indices || unitPaletteIndices();
    const useLab = metric !== 'rgb';
    const pc = idx.map(i => useLab ? lab(...palette[i]) : palette[i]);
    const cache = new Int16Array(1 << 18).fill(-1);
    function nearestExact(r, g, b) {
      const q = useLab ? lab(r, g, b) : [r, g, b];
      let best = 0, bd = Infinity;
      for (let j = 0; j < idx.length; j++) {
        const c = pc[j];
        let d;
        if (useLab) d = (c[0] - q[0]) ** 2 + (c[1] - q[1]) ** 2 + (c[2] - q[2]) ** 2;
        else {
          const rm = (c[0] + q[0]) / 2;
          d = (2 + rm / 256) * (c[0] - q[0]) ** 2 + 4 * (c[1] - q[1]) ** 2 + (2 + (255 - rm) / 256) * (c[2] - q[2]) ** 2;
        }
        if (d < bd) { bd = d; best = j; }
      }
      return idx[best];
    }
    const exact = new Map();
    for (const i of idx) { const c = palette[i]; const key = (c[0] << 16) | (c[1] << 8) | c[2]; if (!exact.has(key)) exact.set(key, i); }
    return function nearest(r, g, b) {
      r = r < 0 ? 0 : r > 255 ? 255 : r | 0;
      g = g < 0 ? 0 : g > 255 ? 255 : g | 0;
      b = b < 0 ? 0 : b > 255 ? 255 : b | 0;
      const e = exact.get((r << 16) | (g << 8) | b);   // a palette colour maps to itself
      if (e !== undefined) return e;
      const key = ((r >> 2) << 12) | ((g >> 2) << 6) | (b >> 2);
      let v = cache[key];
      if (v < 0) { v = nearestExact((r & ~3) + 2, (g & ~3) + 2, (b & ~3) + 2); cache[key] = v; }
      return v;
    };
  }

  // Player colour painted as magenta in a picture: shade s of 0..5 is (m, 0, m) with m = 255 * (s + 1) / 6,
  // shades 6 and 7 are lighter, (255, 85, 255) and (255, 170, 255). Pure #FF00FF is shade 5, about the
  // brightness of the game's main player colour. magentaOf / shadeOfMagenta are exact inverses.
  function magentaOf(s) {
    s = Math.max(0, Math.min(7, s | 0));
    if (s <= 5) { const m = Math.round(255 * (s + 1) / 6); return [m, 0, m]; }
    return s === 6 ? [255, 85, 255] : [255, 170, 255];
  }
  function isMagenta(r, g, b) {
    const hi = Math.max(r, b);
    return hi >= 30 && r > g + 40 && b > g + 40 && Math.abs(r - b) <= 0.35 * hi;
  }
  function shadeOfMagenta(r, g, b) {
    if (g > 42) return Math.min(7, 5 + Math.round(g / 85));
    return Math.max(0, Math.min(5, Math.round(Math.max(r, b) * 6 / 255) - 1));
  }

  // ------------------------------------------------------------------ conversion
  const BAYER4 = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];

  /**
   * Converts one RGBA picture to a frame.
   * img:  { width, height, data (RGBA), hotspotX, hotspotY, mask?: RGBA same size (player colour),
   *         shadow?: RGBA same size (separate shadow picture) }
   * opts: { palette, quantize (makeQuantizer result), dither: 'none'|'fs'|'atkinson'|'ordered',
   *         ditherStrength 0..1, alphaThreshold (default 128),
   *         player: { mode: 'magenta'|'blue'|'key'|'mask'|'none', key: [r,g,b], tolerance 0..255 },
   *         shadow: { mode: 'none'|'picture'|'generate'|'separate', style: 'index0'|'command',
   *                   angle (deg, direction it falls to on screen, default 225 = left-down),
   *                   length (0..2, shadow length per pixel of height), squash (0..1, how flat),
   *                   blur (px), opacity (0..1: where the blurred shadow becomes a shadow pixel) },
   *         outline: bool }
   */
  function convertImage(img, opts) {
    const pal = opts.palette;
    const W = img.width, H = img.height, src = img.data;
    const thr = opts.alphaThreshold == null ? 128 : opts.alphaThreshold;
    const pl = opts.player || { mode: 'magenta' };
    const sh = opts.shadow || { mode: 'none' };
    const shadowValue = sh.style === 'command' ? [SHADOW, 0] : [COLOUR, 0];
    // room for a generated shadow
    let P = 1;
    if (sh.mode === 'generate') P = Math.ceil(H * Math.max(0, sh.length == null ? 0.6 : sh.length)) + Math.ceil(sh.blur || 0) + 2;
    const w = W + 2 * P, h = H + 2 * P;
    const fr = blankFrame(w, h, Math.round(img.hotspotX) + P, Math.round(img.hotspotY) + P);
    const kind = fr.kind, value = fr.value;
    const isColour = new Uint8Array(w * h);
    const er = new Float32Array(w * h), eg = new Float32Array(w * h), eb = new Float32Array(w * h);
    const keyLab = pl.mode === 'key' && pl.key ? lab(...pl.key) : null;
    const tol = pl.tolerance == null ? 60 : pl.tolerance;
    // average lightness of shade s over the 8 player ramps, for 'key' and 'mask'
    const rampL = [];
    for (let s = 0; s < 8; s++) {
      let L = 0;
      for (let p = 0; p < 8; p++) L += lab(...pal[16 * (p + 1) + s])[0];
      rampL.push(L / 8);
    }
    const shadeOfL = (L) => { let best = 0, bd = Infinity; rampL.forEach((v, s) => { const d = Math.abs(v - L); if (d < bd) { bd = d; best = s; } }); return best; };
    const blueSet = (() => {
      if (pl.mode !== 'blue') return null;
      const all = []; for (let i = 1; i < 256; i++) if (i !== 10) all.push(i);
      return makeQuantizer(pal, all, 'lab');
    })();

    for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
      const s = (y * W + x) * 4, d = (y + P) * w + (x + P);
      const r = src[s], g = src[s + 1], b = src[s + 2], a = src[s + 3];
      // a see-through dark pixel is a shadow in 'picture' mode (what template sheets hold)
      if (sh.mode === 'picture' && a >= 40 && a < 230 && r < 70 && g < 70 && b < 70) { kind[d] = shadowValue[0]; value[d] = 0; continue; }
      if (a < thr) continue;
      let shade = -1;
      if (pl.mode === 'magenta' && isMagenta(r, g, b)) shade = shadeOfMagenta(r, g, b);
      else if (pl.mode === 'blue') { const n = blueSet(r, g, b); if (n >= 16 && n <= 23) shade = n - 16; }
      else if (pl.mode === 'key' && keyLab) {
        const q = lab(r, g, b);
        // hue match: compare chroma direction and size, ignore lightness (the shade comes from it)
        const dc = Math.hypot(q[1] - keyLab[1], q[2] - keyLab[2]);
        if (dc <= tol * 0.6) shade = shadeOfL(q[0]);
      } else if (pl.mode === 'mask' && img.mask && img.mask[s + 3] >= 128) shade = shadeOfL(lab(r, g, b)[0]);
      if (shade >= 0) { kind[d] = PLAYER; value[d] = shade; continue; }
      kind[d] = COLOUR; isColour[d] = 1;
      er[d] = r; eg[d] = g; eb[d] = b;
    }

    // colour pixels: nearest palette entry, with error diffusion over colour pixels only
    const q = opts.quantize;
    const dither = opts.dither || 'none';
    const k = opts.ditherStrength == null ? 1 : Math.max(0, Math.min(1, opts.ditherStrength));
    const spread = (i, x, y, dr, dg, db, list) => {
      for (const [dx, dy, f] of list) {
        const xx = x + dx, yy = y + dy;
        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
        const j = yy * w + xx;
        if (!isColour[j]) continue;
        er[j] += dr * f; eg[j] += dg * f; eb[j] += db * f;
      }
    };
    const FS = [[1, 0, 7 / 16], [-1, 1, 3 / 16], [0, 1, 5 / 16], [1, 1, 1 / 16]];
    const ATK = [[1, 0, 1 / 8], [2, 0, 1 / 8], [-1, 1, 1 / 8], [0, 1, 1 / 8], [1, 1, 1 / 8], [0, 2, 1 / 8]];
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const i = y * w + x;
      if (!isColour[i]) continue;
      let r = er[i], g = eg[i], b = eb[i];
      if (dither === 'ordered') {
        const t = (BAYER4[(y & 3) * 4 + (x & 3)] / 16 - 0.5) * 48 * k;
        r += t; g += t; b += t;
      }
      const n = q(r, g, b);
      value[i] = n;
      if (dither === 'fs' || dither === 'atkinson') {
        const c = pal[n];
        const clamp = v => v < 0 ? 0 : v > 255 ? 255 : v;
        spread(i, x, y, (clamp(r) - c[0]) * k, (clamp(g) - c[1]) * k, (clamp(b) - c[2]) * k, dither === 'fs' ? FS : ATK);
      }
    }

    // shadows
    if (sh.mode === 'separate' && img.shadow) {
      for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
        const s = (y * W + x) * 4, d = (y + P) * w + (x + P);
        if (kind[d] !== TRANSPARENT) continue;
        if (img.shadow[s + 3] >= thr) { kind[d] = shadowValue[0]; value[d] = 0; }
      }
    } else if (sh.mode === 'generate') {
      generateShadow(fr, sh, shadowValue);
    }
    let out = opts.outline ? outline(fr) : crop(fr);
    out.properties = opts.outline ? PROPS_OUTLINED : PROPS_PLAIN;
    return out;
  }

  /**
   * Projected shadow: every sprite cell at height t above the hotspot row (t = hotspotY - y) is
   * moved by t * length along `angle` (screen compass, 225 = to the lower left as the game's units
   * have it), squashed vertically, blurred, and cells over `opacity` become shadow cells where the
   * sprite is transparent.
   */
  function generateShadow(fr, sh, shadowValue) {
    const w = fr.width, h = fr.height, kind = fr.kind, value = fr.value;
    const len = sh.length == null ? 0.6 : sh.length;
    const ang = ((sh.angle == null ? 225 : sh.angle) - 90) * Math.PI / 180;   // compass -> screen x/y
    const squash = sh.squash == null ? 0.5 : sh.squash;
    const dx = Math.cos(ang) * len, dy = Math.sin(ang) * len * squash;
    const hy = fr.hotspotY;
    const acc = new Float32Array(w * h);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const k = kind[y * w + x];
      if (k !== COLOUR && k !== PLAYER) continue;
      const t = Math.max(0, hy - y);
      const yb = y > hy ? y : hy;   // parts below the feet stay where they are
      const sx = Math.round(x + t * dx), sy = Math.round(yb + t * dy);
      if (sx >= 0 && sy >= 0 && sx < w && sy < h) acc[sy * w + sx] = 1;
    }
    // close the gaps the rounding leaves, then blur (box blur, separable, twice)
    const r = Math.max(1, Math.round(sh.blur == null ? 2 : sh.blur));
    const tmp = new Float32Array(w * h);
    for (let pass = 0; pass < 2; pass++) {
      for (let y = 0; y < h; y++) {
        let s = 0;
        for (let x = -r; x <= r; x++) if (x >= 0 && x < w) s += acc[y * w + x];
        for (let x = 0; x < w; x++) {
          tmp[y * w + x] = s / (2 * r + 1);
          const a = x - r, b = x + r + 1;
          if (a >= 0) s -= acc[y * w + a];
          if (b < w) s += acc[y * w + b];
        }
      }
      for (let x = 0; x < w; x++) {
        let s = 0;
        for (let y = -r; y <= r; y++) if (y >= 0 && y < h) s += tmp[y * w + x];
        for (let y = 0; y < h; y++) {
          acc[y * w + x] = s / (2 * r + 1);
          const a = y - r, b = y + r + 1;
          if (a >= 0) s -= tmp[a * w + x];
          if (b < h) s += tmp[b * w + x];
        }
      }
    }
    const cut = 1 - Math.max(0.05, Math.min(0.95, sh.opacity == null ? 0.5 : sh.opacity));
    for (let i = 0; i < w * h; i++) {
      if (kind[i] !== TRANSPARENT || acc[i] < cut) continue;
      kind[i] = shadowValue[0]; value[i] = shadowValue[1];
    }
  }

  // ------------------------------------------------------------------ render / export
  /**
   * RGBA of a frame (Uint8ClampedArray, width * height * 4).
   * opts: { player 0..7, shadow: bool (default true; index-0 and 0x0B cells as see-through black),
   *         outline: bool (outline cells in player colour, as behind a building), template: bool
   *         (player colour as the magenta ramp, shadows as 50% black, no outline: the sheet
   *         Sprite Studio reads back) }
   */
  function render(fr, palette, opts) {
    opts = opts || {};
    const player = Math.max(0, Math.min(7, opts.player | 0));
    const base = PLAYER_BASE[player];
    const out = new Uint8ClampedArray(fr.width * fr.height * 4);
    const shadowA = opts.template ? 128 : 115;
    for (let i = 0; i < fr.kind.length; i++) {
      const k = fr.kind[i], o = i * 4;
      let c = null;
      if (k === COLOUR) {
        if (fr.value[i] === 0) { if (opts.shadow !== false || opts.template) out[o + 3] = shadowA; continue; }
        c = palette[fr.value[i]];
      } else if (k === PLAYER) {
        c = opts.template ? magentaOf(fr.value[i]) : palette[base + Math.min(7, fr.value[i])];
      } else if (k === SHADOW) {
        if (opts.shadow !== false || opts.template) out[o + 3] = shadowA;
        continue;
      } else if (k === OUTLINE1 || k === OUTLINE2) {
        if (!opts.outline || opts.template) continue;
        c = k === OUTLINE1 ? palette[PLAYER_OUTLINE[player]] : [0, 0, 0];
      } else continue;
      out[o] = c[0]; out[o + 1] = c[1]; out[o + 2] = c[2]; out[o + 3] = 255;
    }
    return out;
  }

  /**
   * Lays frames out as a sheet: columns = frames per direction, rows = directions. Every cell has
   * the same size and the hotspot at the same place (cell.hx, cell.hy), so a sheet painted over and
   * read back with that cell size and hotspot keeps the layout of the original.
   * Returns { width, height, cols, rows, cellW, cellH, hx, hy, data (RGBA) }.
   */
  function sheet(frames, palette, perDir, opts) {
    const n = frames.length;
    const cols = Math.max(1, Math.min(n, perDir || n)), rows = Math.ceil(n / cols);
    let L = 0, R = 0, U = 0, D = 0;
    for (const f of frames) {
      L = Math.max(L, f.hotspotX); R = Math.max(R, f.width - f.hotspotX);
      U = Math.max(U, f.hotspotY); D = Math.max(D, f.height - f.hotspotY);
    }
    const padding = 2;
    const cellW = L + R + 2 * padding, cellH = U + D + 2 * padding;
    const W = cellW * cols, H = cellH * rows;
    const data = new Uint8ClampedArray(W * H * 4);
    frames.forEach((f, i) => {
      const cx = (i % cols) * cellW + padding + L - f.hotspotX;
      const cy = Math.floor(i / cols) * cellH + padding + U - f.hotspotY;
      const px = render(f, palette, opts);
      for (let y = 0; y < f.height; y++) for (let x = 0; x < f.width; x++) {
        const s = (y * f.width + x) * 4;
        if (!px[s + 3]) continue;
        const d = ((cy + y) * W + cx + x) * 4;
        data[d] = px[s]; data[d + 1] = px[s + 1]; data[d + 2] = px[s + 2]; data[d + 3] = px[s + 3];
      }
    });
    return { width: W, height: H, cols, rows, cellW, cellH, hx: padding + L, hy: padding + U, data };
  }

  /** Cuts an RGBA sheet into cols x rows pictures (row by row). */
  function slice(data, W, H, cols, rows) {
    const cw = Math.floor(W / cols), ch = Math.floor(H / rows);
    const out = [];
    for (let r = 0; r < rows; r++) for (let c = 0; c < cols; c++) {
      const d = new Uint8ClampedArray(cw * ch * 4);
      for (let y = 0; y < ch; y++) {
        const s = ((r * ch + y) * W + c * cw) * 4;
        d.set(data.subarray(s, s + cw * 4), y * cw * 4);
      }
      out.push({ width: cw, height: ch, data: d });
    }
    return out;
  }

  // ------------------------------------------------------------------ GIF
  /**
   * Decodes an animated GIF to full-size RGBA frames: [{ width, height, data, delay (ms) }].
   * Handles global / local colour tables, transparency, interlacing and the disposal methods.
   */
  function decodeGif(input) {
    const u8 = input instanceof Uint8Array ? input : new Uint8Array(input);
    const sig = String.fromCharCode(...u8.subarray(0, 6));
    if (sig !== 'GIF87a' && sig !== 'GIF89a') throw new Error('Not a GIF file');
    const W = u16(u8, 6), H = u16(u8, 8);
    let p = 13;
    const readTable = (flags) => {
      const n = 2 << (flags & 7), t = [];
      for (let i = 0; i < n; i++) t.push([u8[p + 3 * i], u8[p + 3 * i + 1], u8[p + 3 * i + 2]]);
      p += 3 * n;
      return t;
    };
    const gct = (u8[10] & 0x80) ? readTable(u8[10]) : null;
    let canvas = new Uint8ClampedArray(W * H * 4);
    const frames = [];
    let gce = { delay: 100, transparent: -1, disposal: 0 };
    while (p < u8.length) {
      const b = u8[p++];
      if (b === 0x3B) break;
      if (b === 0x21) {
        const label = u8[p++];
        if (label === 0xF9) {
          const flags = u8[p + 1];
          gce = { disposal: (flags >> 2) & 7, delay: u16(u8, p + 2) * 10 || 100, transparent: (flags & 1) ? u8[p + 4] : -1 };
        }
        while (u8[p]) p += u8[p] + 1;   // sub-blocks
        p++;
        continue;
      }
      if (b !== 0x2C) throw new Error('GIF block 0x' + b.toString(16) + ' is not understood');
      const fx = u16(u8, p), fy = u16(u8, p + 2), fw = u16(u8, p + 4), fh = u16(u8, p + 6), flags = u8[p + 8];
      p += 9;
      const table = (flags & 0x80) ? readTable(flags) : gct;
      if (!table) throw new Error('GIF frame without colours');
      const interlaced = !!(flags & 0x40);
      const minCode = u8[p++];
      const chunks = [];
      let total = 0;
      while (u8[p]) { chunks.push(u8.subarray(p + 1, p + 1 + u8[p])); total += u8[p]; p += u8[p] + 1; }
      p++;
      const data = new Uint8Array(total);
      { let o = 0; for (const c of chunks) { data.set(c, o); o += c.length; } }
      const pixels = lzw(data, minCode, fw * fh);
      const before = gce.disposal === 3 ? canvas.slice() : null;
      // interlaced rows: 0, 8, ...; 4, 12, ...; 2, 6, ...; 1, 3, ...
      const order = [];
      if (interlaced) { for (const [s, st] of [[0, 8], [4, 8], [2, 4], [1, 2]]) for (let y = s; y < fh; y += st) order.push(y); }
      for (let i = 0; i < fh; i++) {
        const y = interlaced ? order[i] : i;
        for (let x = 0; x < fw; x++) {
          const ci = pixels[i * fw + x];
          if (ci === gce.transparent || ci === undefined) continue;
          const X = fx + x, Y = fy + y;
          if (X >= W || Y >= H) continue;
          const c = table[ci] || [0, 0, 0], o = (Y * W + X) * 4;
          canvas[o] = c[0]; canvas[o + 1] = c[1]; canvas[o + 2] = c[2]; canvas[o + 3] = 255;
        }
      }
      frames.push({ width: W, height: H, data: canvas.slice(), delay: gce.delay });
      if (gce.disposal === 2) {
        for (let y = fy; y < Math.min(H, fy + fh); y++) canvas.fill(0, (y * W + fx) * 4, (y * W + Math.min(W, fx + fw)) * 4);
      } else if (gce.disposal === 3 && before) canvas = before;
      gce = { delay: 100, transparent: -1, disposal: 0 };
    }
    if (!frames.length) throw new Error('The GIF has no frames');
    return frames;
  }

  function lzw(data, minCode, count) {
    const out = new Uint8Array(count);
    const clear = 1 << minCode, eoi = clear + 1;
    const prefix = new Int16Array(4096), suffix = new Uint8Array(4096), first = new Uint8Array(4096);
    let size = minCode + 1, next = eoi + 1, old = -1, o = 0, bits = 0, acc = 0, p = 0;
    for (let i = 0; i < clear; i++) { prefix[i] = -1; suffix[i] = i; first[i] = i; }
    const stack = new Uint8Array(4097);
    while (o < count) {
      while (bits < size) { if (p >= data.length) return out; acc |= data[p++] << bits; bits += 8; }
      const code = acc & ((1 << size) - 1);
      acc >>>= size; bits -= size;
      if (code === clear) { size = minCode + 1; next = eoi + 1; old = -1; continue; }
      if (code === eoi) break;
      let c = code, sp = 0;
      if (old < 0) { out[o++] = suffix[code]; old = code; continue; }
      if (code >= next) { stack[sp++] = first[old]; c = old; }
      while (c >= clear) { stack[sp++] = suffix[c]; c = prefix[c]; }
      stack[sp++] = c;
      const f = c;
      while (sp && o < count) out[o++] = stack[--sp];
      if (next < 4096) {
        prefix[next] = old; suffix[next] = f; first[next] = first[old]; next++;
        if (next === (1 << size) && size < 12) size++;
      }
      old = code;
    }
    return out;
  }

  const SpriteCodec = {
    TRANSPARENT, COLOUR, PLAYER, SHADOW, OUTLINE1, OUTLINE2, PROPS_OUTLINED, PROPS_PLAIN, UNIT_UNUSED,
    PLAYER_BASE, PLAYER_OUTLINE,
    decode, encode, blankFrame, pad, crop, outline, storedAngles, angleTable, lab, unitPaletteIndices,
    makeQuantizer, magentaOf, isMagenta, shadeOfMagenta, convertImage, generateShadow, render, sheet, slice,
    decodeGif,
  };
  if (typeof window !== 'undefined') window.SpriteCodec = SpriteCodec;
  if (typeof module !== 'undefined' && module.exports) module.exports = SpriteCodec;
})();
