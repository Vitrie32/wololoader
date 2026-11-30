#!/usr/bin/env node
/**
 * test_spritecodec.js - tests of Sprite Studio's SLP codec (scriptorium/ui/spritecodec.js).
 *
 *  1. Encoder = tools/slpwrite.py, byte for byte, on random frames with every kind of pixel
 *     (outline pixels included), and = SlpCreator.encode on frames without outline pixels.
 *  2. Game round trip: every SLP of the game's resources/_common/drs/{graphics,gamedata_x1,gamedata_x2}
 *     is decoded, encoded and decoded again: every pixel (kind and value), size, hotspot and
 *     properties must match. The game folder is only read.
 *  3. The outline rule: stripping a game frame's outline and running outline() gives the game's
 *     outline back (at least 95% of the frames: some expansion sprites clip it at the frame border).
 *  4. Picture round trip: a game sprite rendered as a template sheet (player colour as magenta,
 *     shadow as 50% black) and converted back gives the same pixels.
 *  5. GIF decoder against a GIF written by Python's Pillow (skipped when Pillow is missing).
 *
 * Run: node tools/test_spritecodec.js [<game folder>]   (default: WL_GAME or the user's game path)
 */
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');
const C = require('../scriptorium/ui/spritecodec.js');
const SlpCreator = require('../scriptorium/ui/slpcreator.js');

const GAME = process.argv[2] || process.env.WL_GAME || '<game dir>';
let failures = 0, checks = 0;
function check(cond, what) { checks++; if (!cond) { failures++; if (failures < 30) console.error('FAIL ' + what); } }

function rng(seed) {
  let s = seed >>> 0 || 1;
  return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; };
}

// ---------------------------------------------------------------- 1. slpwrite.py parity
function randomFrame(r, withOutline) {
  const w = 1 + Math.floor(r() * 300), h = 1 + Math.floor(r() * 12);
  const f = C.blankFrame(w, h, Math.floor(r() * w), Math.floor(r() * h));
  const kinds = withOutline ? [0, 1, 2, 3, 4, 5] : [0, 1, 2, 3];
  for (let i = 0; i < w * h;) {
    const k = kinds[Math.floor(r() * kinds.length)];
    const n = Math.min(w * h - i, 1 + Math.floor(r() * (r() < 0.2 ? 400 : 20)));
    for (let j = 0; j < n; j++, i++) {
      f.kind[i] = k;
      f.value[i] = k === 1 ? Math.floor(r() * 256) : k === 2 ? Math.floor(r() * 8) : 0;
    }
  }
  return f;
}
function toPyRows(f) {
  const rows = [];
  for (let y = 0; y < f.height; y++) {
    const row = [];
    for (let x = 0; x < f.width; x++) {
      const i = y * f.width + x, k = f.kind[i];
      row.push(k === 0 ? null : [['', 'c', 'p', 's', 'o1', 'o2'][k], f.value[i]]);
    }
    rows.push(row);
  }
  return rows;
}
function pythonEncode(frames) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'spritecodec-'));
  const inFile = path.join(dir, 'frames.json');
  fs.writeFileSync(inFile, JSON.stringify(frames.map(f => [toPyRows(f), f.hotspotX, f.hotspotY])));
  const script = 'import sys, json\nsys.path.insert(0, sys.argv[1])\nfrom slpwrite import encode\n' +
    'fr = json.load(open(sys.argv[2]))\n' +
    'fr = [([[None if p is None else (p[0], p[1]) for p in row] for row in rows], hx, hy) for rows, hx, hy in fr]\n' +
    'sys.stdout.buffer.write(encode(fr, b"Wololoader"))\n';
  try {
    return new Uint8Array(execFileSync('python3', ['-I', '-c', script, __dirname, inFile], { maxBuffer: 1 << 28 }));
  } finally { fs.rmSync(dir, { recursive: true, force: true }); }
}
function sameBytes(a, b) {
  if (a.length !== b.length) return 'length ' + a.length + ' != ' + b.length;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return 'byte ' + i + ': ' + a[i] + ' != ' + b[i];
  return null;
}
{
  const r = rng(1234);
  for (let t = 0; t < 6; t++) {
    const frames = [];
    for (let i = 0; i < 1 + t; i++) frames.push(randomFrame(r, t % 2 === 1));
    const js = C.encode(frames, 'Wololoader');
    const diff = sameBytes(js, pythonEncode(frames));
    check(!diff, `slpwrite.py parity, set ${t}: ${diff}`);
    if (t % 2 === 0) {
      const sc = SlpCreator.encode(frames.map(f => ({ rows: toPyRows(f), hx: f.hotspotX, hy: f.hotspotY })), 'Wololoader');
      const d2 = sameBytes(js, sc);
      check(!d2, `SlpCreator.encode parity, set ${t}: ${d2}`);
    }
    const back = C.decode(js);
    let bad = 0;
    frames.forEach((f, i) => {
      const g = back.frames[i];
      for (let j = 0; j < f.kind.length; j++) if (f.kind[j] !== g.kind[j] || f.value[j] !== g.value[j]) bad++;
    });
    check(bad === 0, `random set ${t}: ${bad} cells differ after encode / decode`);
  }
  console.log('1. encoder parity with slpwrite.py / SlpCreator: done');
}

// ---------------------------------------------------------------- 2. game round trip
const palPath = path.join(GAME, 'resources/_common/drs/interface/50500.bina');
const haveGame = fs.existsSync(palPath);
let palette = null;
const gameFiles = [];
if (!haveGame) {
  console.log('2-4. skipped: no game folder at ' + GAME);
} else {
  palette = fs.readFileSync(palPath, 'latin1').split(/\r?\n/).slice(3, 259).map(l => l.trim().split(/\s+/).map(Number));
  for (const sub of ['graphics', 'gamedata_x1', 'gamedata_x2']) {
    const dir = path.join(GAME, 'resources/_common/drs', sub);
    if (!fs.existsSync(dir)) continue;
    for (const n of fs.readdirSync(dir)) if (/\.slp$/i.test(n)) gameFiles.push(path.join(dir, n));
  }
  let frames = 0, pixels = 0, files = 0, skipped = 0, byteSame = 0;
  for (const file of gameFiles) {
    const bytes = fs.readFileSync(file);
    let a;
    try { a = C.decode(bytes); } catch (e) { skipped++; console.log('   not decoded: ' + path.basename(file) + ': ' + e.message); continue; }
    files++;
    const enc = C.encode(a.frames, a.comment);
    const b = C.decode(enc);
    check(b.frames.length === a.frames.length, `${file}: frame count`);
    if (!sameBytes(enc, bytes)) byteSame++;
    a.frames.forEach((f, i) => {
      const g = b.frames[i];
      frames++;
      check(g.width === f.width && g.height === f.height && g.hotspotX === f.hotspotX && g.hotspotY === f.hotspotY && g.properties === f.properties,
        `${path.basename(file)} frame ${i}: header`);
      let bad = 0;
      for (let j = 0; j < f.kind.length; j++) if (f.kind[j] !== g.kind[j] || f.value[j] !== g.value[j]) bad++;
      pixels += f.kind.length;
      check(bad === 0, `${path.basename(file)} frame ${i}: ${bad} pixels differ`);
    });
  }
  console.log(`2. game round trip: ${files} files, ${frames} frames, ${pixels} pixels identical after decode / encode / decode` +
    ` (${byteSame} files also byte-identical to the game's own file; ${skipped} not decoded)`);

  // ---------------------------------------------------------------- 3. outline rule
  let tested = 0, same = 0;
  for (const file of gameFiles.filter((_, i) => i % 7 === 0)) {
    let a;
    try { a = C.decode(fs.readFileSync(file)); } catch (e) { continue; }
    for (const f of a.frames.slice(0, 3)) {
      if (!f.kind.some(k => k === C.OUTLINE1) || f.kind.some(k => k === C.OUTLINE2)) continue;
      tested++;
      const stripped = C.crop(Object.assign({}, f, { kind: f.kind.map(k => k === C.OUTLINE1 ? 0 : k), value: f.value.slice() }));
      const o = C.outline(stripped);
      const want = C.crop(f);
      let ok = o.width === want.width && o.height === want.height && o.hotspotX === want.hotspotX && o.hotspotY === want.hotspotY;
      for (let j = 0; ok && j < o.kind.length; j++) ok = o.kind[j] === want.kind[j] && o.value[j] === want.value[j];
      if (ok) same++;
    }
  }
  // The misses (19 of 492 on 2026-11-30) are expansion sprites (ids 5900+ and 852) whose outline is
  // clipped at the frame border, or which also outline a few inner gaps; every classic unit matches.
  check(tested > 50 && same >= 0.95 * tested, `outline rule: ${same} of ${tested} game frames`);
  console.log(`3. outline rule: ${same} of ${tested} game frames get exactly the game's outline`);

  // ---------------------------------------------------------------- 4. picture round trip
  const q = C.makeQuantizer(palette, C.unitPaletteIndices(), 'lab');
  let pics = 0, picsSame = 0;
  for (const slp of ['12', '669', '774', '993']) {
    const file = path.join(GAME, 'resources/_common/drs/graphics', slp + '.slp');
    if (!fs.existsSync(file)) continue;
    const a = C.decode(fs.readFileSync(file));
    const sh = C.sheet(a.frames, palette, 10, { template: true });
    const cells = C.slice(sh.data, sh.width, sh.height, sh.cols, sh.rows);
    a.frames.forEach((f, i) => {
      const img = Object.assign(cells[i], { hotspotX: sh.hx, hotspotY: sh.hy });
      const g = C.convertImage(img, { palette, quantize: q, dither: 'none', player: { mode: 'magenta' },
        shadow: { mode: 'picture', style: 'index0' }, outline: true });
      pics++;
      let ok = g.width === f.width && g.height === f.height && g.hotspotX === f.hotspotX && g.hotspotY === f.hotspotY;
      let bad = 0;
      // colours that are not in the unit palette (UNIT_UNUSED) may map to a twin; count real changes
      for (let j = 0; ok && j < f.kind.length; j++) {
        if (f.kind[j] !== g.kind[j]) { bad++; continue; }
        if (f.value[j] !== g.value[j]) {
          const c1 = palette[f.value[j]], c2 = palette[g.value[j]];
          if (f.kind[j] !== C.COLOUR || C.UNIT_UNUSED.indexOf(f.value[j]) < 0 || Math.abs(c1[0] - c2[0]) + Math.abs(c1[1] - c2[1]) + Math.abs(c1[2] - c2[2]) > 60) bad++;
        }
      }
      if (ok && bad === 0) picsSame++;
    });
  }
  check(pics > 0 && picsSame === pics, `template round trip: ${picsSame} of ${pics} frames`);
  console.log(`4. template sheet round trip: ${picsSame} of ${pics} frames come back with the same pixels`);
}

// ---------------------------------------------------------------- 5. GIF
{
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'spritecodec-gif-'));
  const gif = path.join(dir, 't.gif');
  const script = 'import sys\nfrom PIL import Image\nfr=[]\n' +
    'for i in range(3):\n  im=Image.new("RGBA",(37,21),(0,0,0,0))\n' +
    '  for y in range(21):\n    for x in range(37):\n      if (x*7+y*3+i*5)%4: im.putpixel((x,y),((x*20+i*60)%256,(y*12)%256,(i*90)%256,255))\n' +
    '  fr.append(im)\nfr[0].save(sys.argv[1],save_all=True,append_images=fr[1:],duration=[70,80,90],loop=0,disposal=2,optimize=False)\n' +
    'for i,f in enumerate(fr):\n  f.save(sys.argv[1]+"%d.png"%i)\n';
  let ok = true;
  try { execFileSync('python3', ['-I', '-c', script, gif]); } catch (e) { ok = false; console.log('5. skipped (Pillow not available)'); }
  if (ok) {
    const frames = C.decodeGif(fs.readFileSync(gif));
    check(frames.length === 3, 'GIF frame count ' + frames.length);
    // compare against Pillow's own reading of the GIF (palette conversion may change colours slightly)
    const script2 = 'import sys,json\nfrom PIL import Image\nim=Image.open(sys.argv[1]);out=[]\n' +
      'for i in range(im.n_frames):\n  im.seek(i);out.append(list(im.convert("RGBA").tobytes()))\nprint(json.dumps(out))\n';
    const ref = JSON.parse(execFileSync('python3', ['-I', '-c', script2, gif]).toString());
    let bad = 0;
    frames.forEach((f, i) => {
      for (let p = 0; p < 37 * 21; p++) {
        const o = p * 4, a = ref[i].slice(o, o + 4);
        if (a[3] === 0 && f.data[o + 3] === 0) continue;
        if (a[0] !== f.data[o] || a[1] !== f.data[o + 1] || a[2] !== f.data[o + 2] || a[3] !== f.data[o + 3]) bad++;
      }
    });
    check(bad === 0, `GIF pixels: ${bad} differ from Pillow`);
    check(frames[1].delay === 80, 'GIF delay ' + frames[1].delay);
    console.log('5. GIF decoder: 3 frames match Pillow');
  }
  fs.rmSync(dir, { recursive: true, force: true });
}

console.log(failures ? `FAILED: ${failures} of ${checks} checks` : `OK: ${checks} checks passed`);
process.exit(failures ? 1 : 0);
