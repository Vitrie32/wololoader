// Saved-game state of mod scripts: serializer + the block in a saved game file.
// Used by script.c (Game.State, Game.OnSave / Game.OnLoad) and savegame.c (file
// side). No Windows or game code here: the native test builds it as is.
//
// VALUE ENCODING (all integers little-endian):
//   'n'                nil (only as the top value)
//   'F' / 'T'          false / true
//   'I' int64          integer
//   'D' double         float (IEEE 754 bits, NaN and inf kept)
//   'S' u32 len bytes  string (any bytes)
//   'H' u32 count      table: count key/value pairs follow (key, value, key, ...)
//   'R' u32 id         a table already written (id = 1 for the first 'H', 2 for the
//                      second, ...): shared and cyclic tables stay shared/cyclic
// Keys are written in a fixed order (false < true < numbers by value, integer
// before an equal float < strings bytewise), so the same data gives the same
// bytes on every machine (multiplayer saves are compared byte for byte by nobody,
// but a stable encoding keeps the per-machine files equal when the scripts agree).
//
// BLOCK appended to a saved game (savegame.c writes it after the game's own
// compressed stream; the game stops reading at the end of its stream):
//   "WLSTATE\1"  u32 format(1)  u32 world_time  u32 count
//   count x { u16 idlen id  u16 vlen mod_version  i32 state_version  u32 len data }
//   u32 crc32 (of everything above, from the magic on)
//   footer: u32 body_len (magic .. crc)  "WLSTEND\1"
#include "savestate.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "lua.h"
#include "lauxlib.h"

static const unsigned char k_magic[8] = { 'W', 'L', 'S', 'T', 'A', 'T', 'E', 1 };
static const unsigned char k_end[8]   = { 'W', 'L', 'S', 'T', 'E', 'N', 'D', 1 };
#define FOOTER_LEN 12u

// ---- growable buffer ----
void wl_buf_free(WlBuf *b) { free(b->p); b->p = NULL; b->n = b->cap = 0; b->oom = 0; }
void wl_buf_put(WlBuf *b, const void *data, size_t n) {
    if (b->oom) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->n + n) cap *= 2;
        unsigned char *p = (unsigned char *)realloc(b->p, cap);
        if (!p) { b->oom = 1; return; }
        b->p = p; b->cap = cap;
    }
    if (n) memcpy(b->p + b->n, data, n);
    b->n += n;
}
static void put_u8(WlBuf *b, unsigned v) { unsigned char c = (unsigned char)v; wl_buf_put(b, &c, 1); }
static void put_u16(WlBuf *b, unsigned v) { unsigned char c[2] = { (unsigned char)v, (unsigned char)(v >> 8) }; wl_buf_put(b, c, 2); }
static void put_u32(WlBuf *b, uint32_t v) {
    unsigned char c[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    wl_buf_put(b, c, 4);
}
static void put_u64(WlBuf *b, uint64_t v) { put_u32(b, (uint32_t)v); put_u32(b, (uint32_t)(v >> 32)); }
static uint32_t get_u32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t get_u64(const unsigned char *p) { return get_u32(p) | ((uint64_t)get_u32(p + 4) << 32); }

uint32_t wl_crc32(const unsigned char *p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// ---- encoder ----
typedef struct {
    WlBuf *out;
    size_t start, limit;
    char *err; size_t errcap;
    int seen;            // stack index of the table -> id map
    uint32_t ntables;
    char path[200];
    size_t plen;
} Enc;

typedef struct {
    int type;            // LUA_TBOOLEAN, LUA_TNUMBER, LUA_TSTRING
    int is_int, b;
    lua_Integer i;
    lua_Number d;
    const char *s; size_t len;
} Key;

static int key_cmp(const void *pa, const void *pb) {
    const Key *a = (const Key *)pa, *b = (const Key *)pb;
    static const int rank[] = { [LUA_TBOOLEAN] = 0, [LUA_TNUMBER] = 1, [LUA_TSTRING] = 2 };
    if (a->type != b->type) return rank[a->type] - rank[b->type];
    if (a->type == LUA_TBOOLEAN) return a->b - b->b;
    if (a->type == LUA_TNUMBER) {
        if (a->is_int && b->is_int) return a->i < b->i ? -1 : a->i > b->i;
        lua_Number x = a->is_int ? (lua_Number)a->i : a->d, y = b->is_int ? (lua_Number)b->i : b->d;
        if (x < y) return -1;
        if (x > y) return 1;
        return b->is_int - a->is_int;   // equal value: the integer first
    }
    size_t m = a->len < b->len ? a->len : b->len;
    int c = memcmp(a->s, b->s, m);
    if (c) return c;
    return a->len < b->len ? -1 : a->len > b->len;
}

static int enc_fail(lua_State *L, Enc *E, const char *what) {
    snprintf(E->err, E->errcap, "%s%s%s", E->path, E->plen ? ": " : "", what);
    lua_pushstring(L, E->err);
    return lua_error(L);
}

static void path_push_key(Enc *E, const Key *k) {
    char seg[80];
    if (k->type == LUA_TSTRING) {
        int ident = k->len > 0 && k->len < 40 && !(k->s[0] >= '0' && k->s[0] <= '9');
        for (size_t i = 0; ident && i < k->len; i++) {
            char c = k->s[i];
            ident = (c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'));
        }
        if (ident) snprintf(seg, sizeof seg, ".%.*s", (int)k->len, k->s);
        else snprintf(seg, sizeof seg, "[\"%.*s\"]", (int)(k->len < 30 ? k->len : 30), k->s);
    } else if (k->type == LUA_TNUMBER) {
        if (k->is_int) snprintf(seg, sizeof seg, "[%lld]", (long long)k->i);
        else snprintf(seg, sizeof seg, "[%.14g]", (double)k->d);
    } else snprintf(seg, sizeof seg, "[%s]", k->b ? "true" : "false");
    size_t sl = strlen(seg);
    if (E->plen + sl < sizeof E->path) { memcpy(E->path + E->plen, seg, sl + 1); E->plen += sl; }
}

static void enc_check_size(lua_State *L, Enc *E) {
    if (E->out->oom) enc_fail(L, E, "out of memory");
    if (E->out->n - E->start > E->limit) {
        char m[96];
        snprintf(m, sizeof m, "the state is larger than %u bytes", (unsigned)E->limit);
        E->plen = 0; E->path[0] = 0;
        enc_fail(L, E, m);
    }
}

static void enc_key(Enc *E, const Key *k) {
    if (k->type == LUA_TBOOLEAN) put_u8(E->out, k->b ? 'T' : 'F');
    else if (k->type == LUA_TNUMBER) {
        if (k->is_int) { put_u8(E->out, 'I'); put_u64(E->out, (uint64_t)k->i); }
        else { uint64_t bits; double d = (double)k->d; memcpy(&bits, &d, 8); put_u8(E->out, 'D'); put_u64(E->out, bits); }
    } else { put_u8(E->out, 'S'); put_u32(E->out, (uint32_t)k->len); wl_buf_put(E->out, k->s, k->len); }
}

static void enc_value(lua_State *L, Enc *E, int idx, int depth) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
    case LUA_TNIL: put_u8(E->out, 'n'); break;
    case LUA_TBOOLEAN: put_u8(E->out, lua_toboolean(L, idx) ? 'T' : 'F'); break;
    case LUA_TNUMBER: {
        Key k; memset(&k, 0, sizeof k);
        k.type = LUA_TNUMBER;
        k.is_int = lua_isinteger(L, idx);
        if (k.is_int) k.i = lua_tointeger(L, idx); else k.d = lua_tonumber(L, idx);
        enc_key(E, &k);
        break;
    }
    case LUA_TSTRING: {
        size_t len; const char *s = lua_tolstring(L, idx, &len);
        if (len > 0xffffffffu) enc_fail(L, E, "string too long");
        put_u8(E->out, 'S'); put_u32(E->out, (uint32_t)len); wl_buf_put(E->out, s, len);
        break;
    }
    case LUA_TTABLE: {
        if (lua_getmetatable(L, idx)) {
            lua_pop(L, 1);
            enc_fail(L, E, "a table with a metatable (a Unit or Player object?) cannot be saved; save its Id instead");
        }
        lua_pushvalue(L, idx);
        if (lua_rawget(L, E->seen) == LUA_TNUMBER) {      // already written: a reference
            put_u8(E->out, 'R'); put_u32(E->out, (uint32_t)lua_tointeger(L, -1));
            lua_pop(L, 1);
            break;
        }
        lua_pop(L, 1);
        if (depth >= WL_STATE_MAX_DEPTH) {
            char m[64]; snprintf(m, sizeof m, "tables nested deeper than %d levels", WL_STATE_MAX_DEPTH);
            enc_fail(L, E, m);
        }
        lua_pushvalue(L, idx);
        lua_pushinteger(L, (lua_Integer)++E->ntables);
        lua_rawset(L, E->seen);
        // keys: counted, copied to a GC-owned array, sorted
        size_t n = 0;
        lua_pushnil(L);
        while (lua_next(L, idx)) { n++; lua_pop(L, 1); }
        if (n > 0xffffffu) enc_fail(L, E, "table too large");
        Key *keys = (Key *)lua_newuserdatauv(L, (n ? n : 1) * sizeof(Key), 0);
        int keys_idx = lua_gettop(L);
        size_t k = 0;
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            lua_pop(L, 1);
            Key *kk = &keys[k];
            memset(kk, 0, sizeof *kk);
            int t = lua_type(L, -1);
            if (t == LUA_TBOOLEAN) { kk->type = t; kk->b = lua_toboolean(L, -1); }
            else if (t == LUA_TNUMBER) {
                kk->type = t; kk->is_int = lua_isinteger(L, -1);
                if (kk->is_int) kk->i = lua_tointeger(L, -1); else kk->d = lua_tonumber(L, -1);
            } else if (t == LUA_TSTRING) { kk->type = t; kk->s = lua_tolstring(L, -1, &kk->len); }
            else {
                char m[96]; snprintf(m, sizeof m, "a %s used as a table key cannot be saved (use strings or numbers)", lua_typename(L, t));
                enc_fail(L, E, m);
            }
            if (++k == n) { lua_pop(L, 1); break; }   // (a table changed while saving)
        }
        n = k;
        qsort(keys, n, sizeof *keys, key_cmp);
        put_u8(E->out, 'H'); put_u32(E->out, (uint32_t)n);
        luaL_checkstack(L, 4, "state");
        for (size_t i = 0; i < n; i++) {
            enc_key(E, &keys[i]);
            size_t saved = E->plen;
            path_push_key(E, &keys[i]);
            if (keys[i].type == LUA_TBOOLEAN) lua_pushboolean(L, keys[i].b);
            else if (keys[i].type == LUA_TNUMBER) { if (keys[i].is_int) lua_pushinteger(L, keys[i].i); else lua_pushnumber(L, keys[i].d); }
            else lua_pushlstring(L, keys[i].s, keys[i].len);
            lua_rawget(L, idx);
            enc_value(L, E, -1, depth + 1);
            lua_pop(L, 1);
            E->plen = saved; E->path[saved] = 0;
            enc_check_size(L, E);
        }
        lua_settop(L, keys_idx - 1);
        break;
    }
    default: {
        char m[96]; snprintf(m, sizeof m, "a %s cannot be saved (only tables, numbers, strings and booleans)", luaL_typename(L, idx));
        enc_fail(L, E, m);
    }
    }
    enc_check_size(L, E);
}

static int enc_protected(lua_State *L) {
    Enc *E = (Enc *)lua_touserdata(L, 1);
    lua_newtable(L);
    E->seen = lua_gettop(L);
    enc_value(L, E, 2, 0);
    return 0;
}

int wl_state_encode(lua_State *L, int idx, WlBuf *out, size_t limit, char *err, size_t errcap) {
    char dummy[8];
    if (!err || !errcap) { err = dummy; errcap = sizeof dummy; }
    err[0] = 0;
    idx = lua_absindex(L, idx);
    Enc E;
    memset(&E, 0, sizeof E);
    E.out = out; E.start = out->n; E.limit = limit; E.err = err; E.errcap = errcap;
    snprintf(E.path, sizeof E.path, "Game.State");
    E.plen = strlen(E.path);
    if (!lua_checkstack(L, 4)) { snprintf(err, errcap, "Lua stack full"); return 0; }
    lua_pushcfunction(L, enc_protected);
    lua_pushlightuserdata(L, &E);
    lua_pushvalue(L, idx);
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        if (!err[0]) snprintf(err, errcap, "%s", lua_tostring(L, -1) ? lua_tostring(L, -1) : "error");
        lua_pop(L, 1);
        out->n = E.start;
        out->oom = 0;
        return 0;
    }
    if (out->oom) { snprintf(err, errcap, "out of memory"); out->n = E.start; out->oom = 0; return 0; }
    return 1;
}

// ---- decoder ----
typedef struct {
    const unsigned char *p; size_t n, pos;
    char *err; size_t errcap;
    int refs;            // stack index of the id -> table array
    uint32_t ntables;
} Dec;

static int dec_fail(lua_State *L, Dec *D, const char *what) {
    snprintf(D->err, D->errcap, "bad saved state at byte %u: %s", (unsigned)D->pos, what);
    lua_pushstring(L, D->err);
    return lua_error(L);
}
static const unsigned char *dec_take(lua_State *L, Dec *D, size_t n) {
    if (D->n - D->pos < n) dec_fail(L, D, "truncated");
    const unsigned char *p = D->p + D->pos;
    D->pos += n;
    return p;
}

static void dec_value(lua_State *L, Dec *D, int depth, int is_key) {
    luaL_checkstack(L, 4, "state");
    int tag = *dec_take(L, D, 1);
    switch (tag) {
    case 'n': if (is_key) dec_fail(L, D, "nil key"); lua_pushnil(L); break;
    case 'F': lua_pushboolean(L, 0); break;
    case 'T': lua_pushboolean(L, 1); break;
    case 'I': lua_pushinteger(L, (lua_Integer)get_u64(dec_take(L, D, 8))); break;
    case 'D': {
        uint64_t bits = get_u64(dec_take(L, D, 8));
        double d; memcpy(&d, &bits, 8);
        if (is_key && d != d) dec_fail(L, D, "NaN key");
        lua_pushnumber(L, (lua_Number)d);
        break;
    }
    case 'S': {
        uint32_t len = get_u32(dec_take(L, D, 4));
        const unsigned char *s = dec_take(L, D, len);
        lua_pushlstring(L, (const char *)s, len);
        break;
    }
    case 'R': {
        if (is_key) dec_fail(L, D, "table key");
        uint32_t id = get_u32(dec_take(L, D, 4));
        if (id < 1 || id > D->ntables) dec_fail(L, D, "bad table reference");
        lua_rawgeti(L, D->refs, (lua_Integer)id);
        break;
    }
    case 'H': {
        if (is_key) dec_fail(L, D, "table key");
        if (depth >= WL_STATE_MAX_DEPTH) dec_fail(L, D, "nested too deep");
        uint32_t count = get_u32(dec_take(L, D, 4));
        if ((uint64_t)count * 2 > D->n - D->pos) dec_fail(L, D, "bad table size");
        lua_createtable(L, 0, (int)(count < 4096 ? count : 4096));
        int t = lua_gettop(L);
        lua_pushvalue(L, t);
        lua_rawseti(L, D->refs, (lua_Integer)++D->ntables);
        for (uint32_t i = 0; i < count; i++) {
            dec_value(L, D, depth + 1, 1);
            dec_value(L, D, depth + 1, 0);
            if (lua_isnil(L, -1)) dec_fail(L, D, "nil value");
            lua_rawset(L, t);
        }
        break;
    }
    default: dec_fail(L, D, "unknown tag");
    }
}

static int dec_protected(lua_State *L) {
    Dec *D = (Dec *)lua_touserdata(L, 1);
    lua_settop(L, 0);
    lua_newtable(L);
    D->refs = 1;
    dec_value(L, D, 0, 0);
    if (D->pos != D->n) dec_fail(L, D, "extra bytes after the value");
    return 1;
}

int wl_state_decode(lua_State *L, const unsigned char *p, size_t n, char *err, size_t errcap) {
    char dummy[8];
    if (!err || !errcap) { err = dummy; errcap = sizeof dummy; }
    err[0] = 0;
    Dec D;
    memset(&D, 0, sizeof D);
    D.p = p; D.n = n; D.err = err; D.errcap = errcap;
    if (!lua_checkstack(L, 3)) { snprintf(err, errcap, "Lua stack full"); return 0; }
    lua_pushcfunction(L, dec_protected);
    lua_pushlightuserdata(L, &D);
    if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
        if (!err[0]) snprintf(err, errcap, "%s", lua_tostring(L, -1) ? lua_tostring(L, -1) : "error");
        lua_pop(L, 1);
        return 0;
    }
    return 1;
}

// ---- the block in a saved game ----
void wl_stateblock_begin(WlBuf *b, uint32_t world_time) {
    b->n = 0; b->oom = 0;
    wl_buf_put(b, k_magic, sizeof k_magic);
    put_u32(b, 1);
    put_u32(b, world_time);
    put_u32(b, 0);              // count, patched by add
}

void wl_stateblock_add(WlBuf *b, const char *mod, const char *mod_version, int32_t state_version,
                       const unsigned char *data, size_t len) {
    if (b->oom || b->n < 20) return;
    size_t il = strlen(mod), vl = strlen(mod_version ? mod_version : "");
    if (il >= sizeof ((WlStateEntry *)0)->mod) il = sizeof ((WlStateEntry *)0)->mod - 1;
    if (vl >= sizeof ((WlStateEntry *)0)->mod_version) vl = sizeof ((WlStateEntry *)0)->mod_version - 1;
    uint32_t count = get_u32(b->p + 16);
    if (count >= WL_STATE_MAX_MODS) return;
    put_u16(b, (unsigned)il); wl_buf_put(b, mod, il);
    put_u16(b, (unsigned)vl); wl_buf_put(b, mod_version ? mod_version : "", vl);
    put_u32(b, (uint32_t)state_version);
    put_u32(b, (uint32_t)len); wl_buf_put(b, data, len);
    if (b->oom) return;
    count++;
    b->p[16] = (unsigned char)count; b->p[17] = (unsigned char)(count >> 8);
    b->p[18] = (unsigned char)(count >> 16); b->p[19] = (unsigned char)(count >> 24);
}

int wl_stateblock_finish(WlBuf *b) {
    if (b->oom || b->n < 20) return 0;
    put_u32(b, wl_crc32(b->p, b->n));
    uint32_t body = (uint32_t)b->n;
    put_u32(b, body);
    wl_buf_put(b, k_end, sizeof k_end);
    if (b->oom || b->n > WL_STATE_MAX_TOTAL) return 0;
    return 1;
}

uint32_t wl_stateblock_size_from_footer(const unsigned char *tail, size_t n) {
    if (n < FOOTER_LEN) return 0;
    const unsigned char *f = tail + n - FOOTER_LEN;
    if (memcmp(f + 4, k_end, sizeof k_end) != 0) return 0;
    uint32_t body = get_u32(f);
    if (body < 24 || body > WL_STATE_MAX_TOTAL) return 0;
    return body + FOOTER_LEN;
}

int wl_stateblock_parse(const unsigned char *p, size_t n, WlStateBlock *out, char *err, size_t errcap) {
    char dummy[8];
    if (!err || !errcap) { err = dummy; errcap = sizeof dummy; }
    memset(out, 0, sizeof *out);
    if (n < 24 + FOOTER_LEN || memcmp(p, k_magic, sizeof k_magic) != 0) { snprintf(err, errcap, "no state block"); return 0; }
    uint32_t body = wl_stateblock_size_from_footer(p, n);
    if (body != n) { snprintf(err, errcap, "bad block size"); return 0; }
    size_t blen = n - FOOTER_LEN;             // magic .. crc
    if (wl_crc32(p, blen - 4) != get_u32(p + blen - 4)) { snprintf(err, errcap, "checksum mismatch"); return 0; }
    if (get_u32(p + 8) != 1) { snprintf(err, errcap, "unknown format %u (made by a newer Wololoader?)", (unsigned)get_u32(p + 8)); return 0; }
    out->world_time = get_u32(p + 12);
    uint32_t count = get_u32(p + 16);
    size_t pos = 20, end = blen - 4;
    if (count > WL_STATE_MAX_MODS) { snprintf(err, errcap, "too many entries"); return 0; }
    for (uint32_t i = 0; i < count; i++) {
        WlStateEntry *e = &out->e[i];
        if (end - pos < 2) goto bad;
        unsigned il = p[pos] | (p[pos + 1] << 8); pos += 2;
        if (end - pos < il || il >= sizeof e->mod) goto bad;
        memcpy(e->mod, p + pos, il); e->mod[il] = 0; pos += il;
        if (end - pos < 2) goto bad;
        unsigned vl = p[pos] | (p[pos + 1] << 8); pos += 2;
        if (end - pos < vl || vl >= sizeof e->mod_version) goto bad;
        memcpy(e->mod_version, p + pos, vl); e->mod_version[vl] = 0; pos += vl;
        if (end - pos < 8) goto bad;
        e->state_version = (int32_t)get_u32(p + pos); pos += 4;
        uint32_t len = get_u32(p + pos); pos += 4;
        if (end - pos < len) goto bad;
        e->data = p + pos; e->len = len; pos += len;
    }
    if (pos != end) goto bad;
    out->count = (int)count;
    return 1;
bad:
    snprintf(err, errcap, "damaged entry");
    memset(out, 0, sizeof *out);
    return 0;
}
