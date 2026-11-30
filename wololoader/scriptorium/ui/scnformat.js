/**
 * Scriptorium: reader/writer for AoE2 HD 5.8 scenarios (.aoe2scenario .scx2 .scx) and campaigns (.aoe2campaign).
 *
 * Layout verified 2026-11-30 by parsing every scenario that ships with the game (41 inside the 8 DLC
 * campaigns, 49 .scx in drs/gamedata_x1|x2; body versions 1.21, 1.22, 1.23, 1.24, 1.26) to EOF with no
 * bytes left over; re-serializing the body gives the same bytes for all of them (tools/test_scnformat.js).
 * A file rewritten by this codec (other resources, painted water, new instructions) was loaded and played
 * by the game in the hidden test game. Field names marked "?" are unknown; such fields are kept as read.
 *
 * File = uncompressed header + raw deflate (no zlib header) of the body.
 *   header: char[4] "1.21"; u32 hl (0 in HD v3 files); u32 hv (3 when hl == 0, else 2); u32 timestamp;
 *           u32 n + n bytes instructions (usually "\0"); u32 0; u32 player_count;
 *           if hl == 0: u32 1000; u32 flag; u32 ndeps; u32 deps[ndeps]
 * One layout function per part is used for both reading and writing (Codec.rd tells the direction), so the
 * two can not drift apart. Strings are kept as Uint8Array (bytes as stored, usually with a trailing NUL);
 * use ScnFormat.text() / ScnFormat.bytes() to convert. The game's text is UTF-8.
 *
 * Main calls (all synchronous except the *File ones, which need raw deflate):
 *   ScnFormat.readFile(arrayBuffer)   -> Promise<{header, body}>
 *   ScnFormat.writeFile(scn)          -> Promise<Uint8Array>
 *   ScnFormat.parseBody(u8) / writeBody(body)
 *   ScnFormat.readCampaign(u8) / writeCampaign(camp)
 */
(function (root) {
  'use strict';

  const SEP = -99;
  const UNIT_SIZE = 29;     // f32 x, y, z; u32 id; u16 type; u8 state; f32 rotation; u16 frame; i32 garrison

  // Version thresholds seen in the game's files (no 1.25 sample exists, so bldg30 could start at 1.25).
  function flagsFor(v) {
    return { cinematics: v >= 1.22, res7: v >= 1.24, teamflags: v >= 1.23, mapextra: v >= 1.24, bldg30: v >= 1.26 };
  }

  class Codec {
    constructor(u8) {
      this.rd = !!u8;
      if (u8) { this.b = u8; this.dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength); }
      else { this.b = new Uint8Array(1 << 16); this.dv = new DataView(this.b.buffer); }
      this.p = 0;
    }
    need(n) {
      if (this.rd) { if (this.p + n > this.b.length) throw new Error('scenario file ends early (offset ' + this.p + ')'); return; }
      if (this.p + n <= this.b.length) return;
      let cap = this.b.length * 2; while (cap < this.p + n) cap *= 2;
      const nb = new Uint8Array(cap); nb.set(this.b.subarray(0, this.p));
      this.b = nb; this.dv = new DataView(nb.buffer);
    }
    out() { return this.b.slice(0, this.p); }
    // primitive with key k in object o
    prim(o, k, size, get, set) {
      this.need(size);
      if (this.rd) o[k] = get.call(this.dv, this.p, true);
      else set.call(this.dv, this.p, o[k], true);
      this.p += size;
      return o[k];
    }
    u8(o, k) { return this.prim(o, k, 1, DataView.prototype.getUint8, DataView.prototype.setUint8); }
    i8(o, k) { return this.prim(o, k, 1, DataView.prototype.getInt8, DataView.prototype.setInt8); }
    u16(o, k) { return this.prim(o, k, 2, DataView.prototype.getUint16, DataView.prototype.setUint16); }
    i16(o, k) { return this.prim(o, k, 2, DataView.prototype.getInt16, DataView.prototype.setInt16); }
    u32(o, k) { return this.prim(o, k, 4, DataView.prototype.getUint32, DataView.prototype.setUint32); }
    i32(o, k) { return this.prim(o, k, 4, DataView.prototype.getInt32, DataView.prototype.setInt32); }
    f32(o, k) { return this.prim(o, k, 4, DataView.prototype.getFloat32, DataView.prototype.setFloat32); }
    f64(o, k) { return this.prim(o, k, 8, DataView.prototype.getFloat64, DataView.prototype.setFloat64); }
    raw(o, k, n) {
      this.need(n);
      if (this.rd) o[k] = this.b.slice(this.p, this.p + n);
      else {
        if (o[k].length !== n) throw new Error(k + ': expected ' + n + ' bytes, have ' + o[k].length);
        this.b.set(o[k], this.p);
      }
      this.p += n;
      return o[k];
    }
    // u16 length + bytes
    s16(o, k) {
      const t = {}; if (!this.rd) t.n = o[k].length;
      this.u16(t, 'n'); return this.raw(o, k, t.n);
    }
    // u32 length + bytes
    s32(o, k) {
      const t = {}; if (!this.rd) t.n = o[k].length;
      this.u32(t, 'n'); return this.raw(o, k, t.n);
    }
    // count stored as u32 in front of a list (written from the list's length)
    count(o, k, listKey) {
      if (!this.rd) o[k] = o[listKey].length;
      return this.u32(o, k);
    }
    arr(o, k, n, size, get, set) {
      this.need(n * size);
      if (this.rd) {
        const a = new Array(n);
        for (let i = 0; i < n; i++) a[i] = get.call(this.dv, this.p + i * size, true);
        o[k] = a;
      } else {
        if (o[k].length !== n) throw new Error(k + ': expected ' + n + ' values, have ' + o[k].length);
        for (let i = 0; i < n; i++) set.call(this.dv, this.p + i * size, o[k][i], true);
      }
      this.p += n * size;
      return o[k];
    }
    i32a(o, k, n) { return this.arr(o, k, n, 4, DataView.prototype.getInt32, DataView.prototype.setInt32); }
    u32a(o, k, n) { return this.arr(o, k, n, 4, DataView.prototype.getUint32, DataView.prototype.setUint32); }
    u8a(o, k, n) { return this.arr(o, k, n, 1, DataView.prototype.getUint8, DataView.prototype.setUint8); }
    f32a(o, k, n) { return this.arr(o, k, n, 4, DataView.prototype.getFloat32, DataView.prototype.setFloat32); }
    rep(o, k, n, fn) {
      if (this.rd) { const a = []; for (let i = 0; i < n; i++) { const it = {}; fn(it); a.push(it); } o[k] = a; }
      else {
        if (o[k].length !== n) throw new Error(k + ': expected ' + n + ' items, have ' + o[k].length);
        for (const it of o[k]) fn(it);
      }
      return o[k];
    }
    sep(o, k) {
      if (!this.rd && o[k] === undefined) o[k] = SEP;
      this.i32(o, k);
      if (o[k] !== SEP) throw new Error('scenario layout mismatch at ' + k + ' (offset ' + (this.p - 4) + ')');
    }
  }

  // ---- body parts ----------------------------------------------------------------------------------

  function unit(c, u) {
    c.f32(u, 'x'); c.f32(u, 'y'); c.f32(u, 'z');
    c.u32(u, 'id'); c.u16(u, 'type'); c.u8(u, 'state');
    c.f32(u, 'rotation'); c.u16(u, 'frame'); c.i32(u, 'garrison');
  }

  // "Player data 3": one record per player 1..8 (camera, allied victory, diplomacy copy).
  function player3(c, p) {
    c.s16(p, 'constName');          // "Scenario Editor Phantom"
    c.f32(p, 'cameraX'); c.f32(p, 'cameraY');
    c.i16(p, 'cameraX16'); c.i16(p, 'cameraY16');
    c.u8(p, 'alliedVictory');
    const n = c.u16(p, 'ndiplo');
    c.u8a(p, 'diplo', n);
    c.u32(p, 'zero0');
    c.u32a(p, 'diplo2', n);         // ? diagonal is 1
    c.f32(p, 'two');                // ? always 2.0
    c.u32a(p, 'zero4', 4);
    c.u8(p, 'zero8');
    c.i32(p, 'minus1');
  }

  function effect(c, e) {
    c.i32(e, 'type');
    if (!c.rd) e.nfields = e.f.length;
    const n = c.i32(e, 'nfields');
    c.i32a(e, 'f', n);              // fields, see EFFECT_FIELDS
    c.s32(e, 'text'); c.s32(e, 'sound');
    c.i32a(e, 'selected', c.rd ? Math.max(e.f[4], 0) : e.selected.length);
  }
  function condition(c, e) {
    c.i32(e, 'type');
    if (!c.rd) e.nfields = e.f.length;
    const n = c.i32(e, 'nfields');
    c.i32a(e, 'f', n);              // fields, see CONDITION_FIELDS
  }
  function trigger(c, t) {
    c.u32(t, 'enabled'); c.u8(t, 'looping'); c.i32(t, 'descStrId');
    c.u8(t, 'isObjective'); c.u32(t, 'objectiveOrder'); c.u32(t, 'unk');
    c.s32(t, 'description'); c.s32(t, 'name');
    c.count(t, 'neffects', 'effects');
    c.rep(t, 'effects', t.neffects, (e) => effect(c, e));
    c.i32a(t, 'effectOrder', t.effects.length);
    c.count(t, 'nconditions', 'conditions');
    c.rep(t, 'conditions', t.nconditions, (e) => condition(c, e));
    c.i32a(t, 'conditionOrder', t.conditions.length);
  }

  function body(c, S) {
    c.u32(S, 'nextUnitId'); c.f32(S, 'version');
    const v = Math.round(S.version * 100) / 100;
    const F = flagsFor(v);
    c.raw(S, 'playerNames', 16 * 256);
    c.i32a(S, 'nameStrIds', 16);
    c.rep(S, 'players', 16, (p) => { c.u32(p, 'active'); c.u32(p, 'human'); c.u32(p, 'civ'); c.u32(p, 'unk4'); });
    c.u32(S, 'unk1'); c.u8(S, 'unk2'); c.f32(S, 'unk3');
    c.s16(S, 'origFilename');
    c.i32a(S, 'msgStrIds', 6);
    for (const k of MESSAGE_KEYS) c.s16(S, k);
    if (F.cinematics) { c.s16(S, 'pregameCin'); c.s16(S, 'victoryCin'); c.s16(S, 'lossCin'); }
    c.s16(S, 'bitmapName');
    c.u32(S, 'bmpIncluded'); c.u32(S, 'bmpW'); c.u32(S, 'bmpH'); c.i16(S, 'bmpFlag');
    if (S.bmpW > 0 && S.bmpH > 0) {
      // DIB: BITMAPINFOHEADER (40) + palette (biClrUsed * 4) + pixels (biSizeImage)
      let n;
      if (c.rd) {
        const bsz = c.dv.getUint32(c.p, true), img = c.dv.getUint32(c.p + 20, true), clr = c.dv.getUint32(c.p + 32, true);
        n = bsz + clr * 4 + img;
      } else n = S.bmpData.length;
      c.raw(S, 'bmpData', n);
    }
    c.rep(S, 'aiSet0', 16, (p) => c.s16(p, 's'));
    c.rep(S, 'aiSet1', 16, (p) => c.s16(p, 's'));
    c.rep(S, 'aiNames', 16, (p) => c.s16(p, 's'));   // "Promisory", "RandomGame" or a .ai file name
    c.rep(S, 'aiFiles', 16, (p) => {
      if (!c.rd) { p.la = p.a.length; p.lb = p.b.length; p.lc = p.c.length; }
      c.u32(p, 'la'); c.u32(p, 'lb'); c.u32(p, 'lc');
      c.raw(p, 'a', p.la); c.raw(p, 'b', p.lb); c.raw(p, 'c', p.lc);   // c = AI script text
    });
    c.u8a(S, 'aiTypes', 16);
    c.sep(S, 'sep1');
    c.rep(S, 'startRes', 16, (p) => {
      for (const k of ['gold', 'wood', 'food', 'stone', 'orex', 'goods']) c.i32(p, k);
      if (F.res7) c.i32(p, 'color');
    });
    c.sep(S, 'sep2');
    c.i32a(S, 'victory', 10);       // conquest, ruins, relics, discoveries, explored, gold, allCustom, mode, score, time
    c.u32a(S, 'diplomacy', 256);    // [player][other] stance, 16 x 16
    c.raw(S, 'indivVictory', 11520);
    c.sep(S, 'sep3');
    c.u32a(S, 'alliedVictory', 16);
    if (F.teamflags) c.u8a(S, 'teamFlags', 4);   // ? lock teams, choose teams, random start, max teams
    c.i32a(S, 'disTechN', 16); c.i32a(S, 'disTech', 16 * 30);
    c.i32a(S, 'disUnitN', 16); c.i32a(S, 'disUnit', 16 * 30);
    c.i32a(S, 'disBldgN', 16); c.i32a(S, 'disBldg', 16 * (F.bldg30 ? 30 : 20));
    c.u32a(S, 'disMisc', 3);
    c.i32a(S, 'startAge', 16);
    c.sep(S, 'sep4');
    c.i32(S, 'camY'); c.i32(S, 'camX'); c.i32(S, 'aiMapType');
    if (F.mapextra) c.u32a(S, 'mapExtra', 4);
    const w = c.u32(S, 'mapW'), h = c.u32(S, 'mapH');
    c.raw(S, 'tiles', w * h * 3);   // per tile {u8 terrain, u8 elevation, u8 0}, index (y * w + x) * 3
    c.count(S, 'unitSections', 'units');
    // per player 1..8: food, wood, gold, stone, orex, goods, pop limit (these are the resources the game uses)
    c.rep(S, 'playerRes', 8, (p) => c.f32a(p, 'f', 7));
    c.rep(S, 'units', S.unitSections, (sec) => {
      if (!c.rd) sec.n = sec.list.length;
      c.u32(sec, 'n');
      c.rep(sec, 'list', sec.n, (u) => unit(c, u));
    });
    // the file stores the record count + 1 (9 for players 1..8)
    if (!c.rd) S.nplayers3 = S.players3.length + 1;
    c.u32(S, 'nplayers3');
    c.rep(S, 'players3', S.nplayers3 - 1, (p) => player3(c, p));
    c.f64(S, 'triggerVersion'); c.i8(S, 'instructionStart');
    c.count(S, 'ntriggers', 'triggers');
    c.rep(S, 'triggers', S.ntriggers, (t) => trigger(c, t));
    c.i32a(S, 'triggerOrder', S.triggers.length);
    c.u32(S, 'filesFlag'); c.u32(S, 'filesKind');
    if (!S.filesFlag) return;
    if (S.filesKind === 1) { c.raw(S, 'filesBlob', 392); c.u32(S, 'filesFlag2'); }
    c.count(S, 'nfiles', 'files');
    c.rep(S, 'files', S.nfiles, (f) => { c.s32(f, 'name'); c.s32(f, 'text'); });
  }

  const MESSAGE_KEYS = ['instructions', 'hints', 'victoryText', 'lossText', 'history', 'scouts'];

  // ---- header ----------------------------------------------------------------------------------------

  function header(c, H) {
    c.raw(H, 'ver', 4);
    c.u32(H, 'hl'); c.u32(H, 'hv'); c.u32(H, 'timestamp');
    c.s32(H, 'instructions');
    c.u32(H, 'unk'); c.u32(H, 'playerCount');
    if (H.hl === 0) {
      c.u32(H, 'x1000'); c.u32(H, 'flag');
      c.count(H, 'ndeps', 'deps');
      c.u32a(H, 'deps', H.ndeps);
    }
  }

  // ---- deflate (browser: CompressionStream 'deflate-raw'; node: zlib) --------------------------------

  async function streamAll(u8, stream) {
    const out = new Response(new Blob([u8]).stream().pipeThrough(stream));
    return new Uint8Array(await out.arrayBuffer());
  }
  async function inflateRaw(u8) {
    if (typeof DecompressionStream !== 'undefined') return streamAll(u8, new DecompressionStream('deflate-raw'));
    return new Uint8Array(require('zlib').inflateRawSync(u8));
  }
  async function deflateRaw(u8) {
    if (typeof CompressionStream !== 'undefined') return streamAll(u8, new CompressionStream('deflate-raw'));
    return new Uint8Array(require('zlib').deflateRawSync(u8, { level: 9 }));
  }

  // ---- public ----------------------------------------------------------------------------------------

  function parseHeader(u8) {
    const c = new Codec(u8), H = {};
    header(c, H);
    return { header: H, end: c.p };
  }
  function writeHeader(H) { const c = new Codec(null); header(c, H); return c.out(); }
  function parseBody(u8) {
    const c = new Codec(u8), S = {};
    body(c, S);
    if (c.p !== u8.length) throw new Error('scenario body has ' + (u8.length - c.p) + ' unknown bytes at the end');
    return S;
  }
  function writeBody(S) { const c = new Codec(null); body(c, S); return c.out(); }

  async function readFile(buf) {
    const u8 = buf instanceof Uint8Array ? buf : new Uint8Array(buf);
    const { header: H, end } = parseHeader(u8);
    const raw = await inflateRaw(u8.subarray(end));
    return { header: H, body: parseBody(raw) };
  }
  async function writeFile(scn) {
    const h = writeHeader(scn.header);
    const z = await deflateRaw(writeBody(scn.body));
    const out = new Uint8Array(h.length + z.length);
    out.set(h); out.set(z, h.length);
    return out;
  }

  // ---- campaign (.aoe2campaign "2.00") ---------------------------------------------------------------
  // char[4] "2.00"; u32 ndeps; u32 deps[]; u8 name[256]; u32 n;
  // n x {u32 size; u32 offset (absolute); str name; str file}  (str = u16 len, u16 0x0A60, chars, no NUL)
  // then the scenario files back to back, the first right after the table.
  function cstr(c, o, k) {
    const t = {}; if (!c.rd) { t.n = o[k].length; t.m = 0x0a60; }
    c.u16(t, 'n'); c.u16(t, 'm');
    if (t.m !== 0x0a60) throw new Error('campaign: unexpected string marker');
    return c.raw(o, k, t.n);
  }
  function readCampaign(buf) {
    const u8 = buf instanceof Uint8Array ? buf : new Uint8Array(buf);
    const c = new Codec(u8), C = {};
    c.raw(C, 'ver', 4);
    if (text(C.ver) !== '2.00') throw new Error('not a 2.00 campaign file');
    c.count(C, 'ndeps', 'deps'); c.u32a(C, 'deps', C.ndeps);
    c.raw(C, 'name', 256);
    c.count(C, 'n', 'entries');
    c.rep(C, 'entries', C.n, (e) => { c.u32(e, 'size'); c.u32(e, 'offset'); cstr(c, e, 'name'); cstr(c, e, 'file'); });
    for (const e of C.entries) {
      if (e.offset + e.size > u8.length) throw new Error('campaign: scenario past the end of the file');
      e.data = u8.slice(e.offset, e.offset + e.size);
    }
    return C;
  }
  // camp = {deps:[..], name:Uint8Array(256) or string, entries:[{name, file, data}]}
  function writeCampaign(camp) {
    const C = {
      ver: bytes('2.00', false), deps: camp.deps,
      name: camp.name instanceof Uint8Array ? camp.name : padName(camp.name),
      entries: camp.entries.map((e) => ({
        size: e.data.length, offset: 0,
        name: e.name instanceof Uint8Array ? e.name : bytes(e.name, false),
        file: e.file instanceof Uint8Array ? e.file : bytes(e.file, false), data: e.data,
      })),
    };
    const layout = (c) => {
      c.raw(C, 'ver', 4); c.count(C, 'ndeps', 'deps'); c.u32a(C, 'deps', C.deps.length);
      c.raw(C, 'name', 256); c.count(C, 'n', 'entries');
      c.rep(C, 'entries', C.entries.length, (e) => { c.u32(e, 'size'); c.u32(e, 'offset'); cstr(c, e, 'name'); cstr(c, e, 'file'); });
    };
    let c = new Codec(null); layout(c);
    let off = c.p;
    for (const e of C.entries) { e.offset = off; off += e.size; }
    c = new Codec(null); layout(c);
    const out = new Uint8Array(off);
    out.set(c.out());
    for (const e of C.entries) out.set(e.data, e.offset);
    return out;
  }
  function padName(s) { const b = new Uint8Array(256); b.set(bytes(s, false).subarray(0, 255)); return b; }

  // ---- text helpers ----------------------------------------------------------------------------------
  function text(u8) {
    let n = u8.length; const z = u8.indexOf(0); if (z >= 0) n = z;
    return new TextDecoder('utf-8').decode(u8.subarray(0, n));
  }
  function bytes(s, nul = true) {
    const e = new TextEncoder().encode(s || '');
    if (!nul) return e;
    const out = new Uint8Array(e.length + 1); out.set(e); return out;
  }

  // ---- a new, empty scenario -----------------------------------------------------------------------
  // Values copied from a 1.26 file the game's own Scenario Editor saved (an empty 220x220 map with 8
  // players), except: no embedded AI text (the editor copies a default 1 KB script into every slot) and
  // standard starting resources. opts: {w, h, terrain, players (1..8), title}
  function blank(opts = {}) {
    const w = opts.w || 120, h = opts.h || w, np = Math.min(8, Math.max(1, opts.players || 2));
    const terrain = opts.terrain == null ? 0 : opts.terrain;
    const tiles = new Uint8Array(w * h * 3);
    for (let i = 0; i < w * h; i++) tiles[i * 3] = terrain;
    const fill = (n, v) => new Array(n).fill(v);
    const players3 = [];
    for (let p = 0; p < 8; p++) {
      const diplo = fill(9, 3); diplo[p + 1] = 0;
      const diplo2 = fill(9, 4); diplo2[p] = 1; diplo2[8] = p;          // [8] = colour index
      players3.push({ constName: bytes('Scenario Editor Phantom'), cameraX: w / 2, cameraY: h / 2,
        cameraX16: w >> 1, cameraY16: h >> 1, alliedVictory: 0, ndiplo: 9, diplo, zero0: 0, diplo2,
        two: 2, zero4: [0, 0, 0, 0], zero8: 0, minus1: -1 });
    }
    const empty = () => new Uint8Array(0);
    const body = {
      nextUnitId: 0, version: 1.26,
      playerNames: new Uint8Array(4096), nameStrIds: fill(16, -2),
      players: Array.from({ length: 16 }, (_, i) => ({ active: i < np ? 1 : 0, human: i === 0 ? 1 : 0, civ: 1 + (i % 31), unk4: 4 })),
      unk1: 1, unk2: 0, unk3: 0,
      origFilename: bytes((opts.title || 'New Scenario') + '.scx', false),
      msgStrIds: fill(6, -2),
      instructions: empty(), hints: empty(), victoryText: empty(), lossText: empty(), history: empty(), scouts: empty(),
      pregameCin: empty(), victoryCin: empty(), lossCin: empty(), bitmapName: empty(),
      bmpIncluded: 0, bmpW: 0, bmpH: 0, bmpFlag: 1,
      aiSet0: Array.from({ length: 16 }, () => ({ s: empty() })),
      aiSet1: Array.from({ length: 16 }, () => ({ s: empty() })),
      aiNames: Array.from({ length: 16 }, () => ({ s: bytes('RandomGame', false) })),
      aiFiles: Array.from({ length: 16 }, () => ({ la: 0, lb: 0, lc: 0, a: empty(), b: empty(), c: empty() })),
      aiTypes: fill(16, 1), sep1: SEP,
      startRes: Array.from({ length: 16 }, (_, i) => ({ gold: 100, wood: 200, food: 200, stone: 200, orex: 0, goods: 0, color: i })),
      sep2: SEP,
      victory: [1, 0, 0, 0, 0, 0, 0, 0, 900, 9000],
      diplomacy: fill(256, 3), indivVictory: new Uint8Array(11520), sep3: SEP,
      alliedVictory: fill(16, 0), teamFlags: [0, 1, 0, 4],
      disTechN: fill(16, 0), disTech: fill(480, -1), disUnitN: fill(16, 0), disUnit: fill(480, -1),
      disBldgN: fill(16, 0), disBldg: fill(480, -1), disMisc: [0, 0, 0],
      startAge: Array.from({ length: 16 }, (_, i) => (i < np ? 2 : 0)), sep4: SEP,
      camY: -1, camX: -1, aiMapType: -2, mapExtra: [0, 0, 0, 0],
      mapW: w, mapH: h, tiles,
      playerRes: Array.from({ length: 8 }, () => ({ f: [200, 200, 100, 200, 0, 0, 75] })),
      units: Array.from({ length: 9 }, () => ({ list: [] })),
      players3,
      triggerVersion: 1.6, instructionStart: 0, triggers: [], triggerOrder: [],
      filesFlag: 0, filesKind: 0,
    };
    const header = { ver: bytes('1.21', false), hl: 0, hv: 3, timestamp: Math.floor(Date.now() / 1000),
      instructions: new Uint8Array([0]), unk: 0, playerCount: np, x1000: 1000, flag: 0, deps: [0, 1] };
    return { header, body };
  }

  // Field meanings of trigger effects/conditions (index into .f), inferred from how the game's scenarios use them.
  const EFFECT_FIELDS = ['aiGoal', 'amount', 'resource', 'diplomacy', 'numSelected', 'locationUnit', 'unitType',
    'playerSource', 'playerTarget', 'technology', 'stringId', 'unknown11', 'displayTime', 'triggerIndex', 'locX', 'locY',
    'areaX1', 'areaY1', 'areaX2', 'areaY2', 'unitGroup', 'unitClass', 'instructionPanel', 'stance'];
  const CONDITION_FIELDS = ['amount', 'resource', 'unitObject', 'unitLocation', 'unitType', 'player', 'technology',
    'timer', 'unknown8', 'areaX1', 'areaY1', 'areaX2', 'areaY2', 'unitGroup', 'unitClass', 'aiSignal', 'inverted', 'unused17'];

  const api = {
    SEP, UNIT_SIZE, MESSAGE_KEYS, EFFECT_FIELDS, CONDITION_FIELDS, flagsFor,
    parseHeader, writeHeader, parseBody, writeBody, readFile, writeFile, inflateRaw, deflateRaw,
    readCampaign, writeCampaign, text, bytes, blank,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.ScnFormat = api;
})(typeof window !== 'undefined' ? window : globalThis);
