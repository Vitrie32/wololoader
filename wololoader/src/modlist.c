// modlist: mod packs and the lobby host's mod list (see modlist.h). Pure C, tested natively.
#include "modlist.h"
#include "hubcore.h"   // hub_compare_versions, hub_stricmp
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE_MOD "WololoaderBase"
#define CODE_TAG "WLP1."

static void set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
}

// A mod id is a folder name: nothing that could leave the mods folder or break the text form.
static int id_ok(const char *id) {
    size_t n = strlen(id);
    if (n == 0 || n >= sizeof ((MlMod *)0)->id) return 0;
    if (strcmp(id, ".") == 0 || strcmp(id, "..") == 0) return 0;
    if (id[0] == ' ' || id[n - 1] == ' ' || id[n - 1] == '.') return 0;
    for (const unsigned char *p = (const unsigned char *)id; *p; p++)
        if (*p < 0x20 || strchr("\\/:*?\"<>|", *p)) return 0;
    return 1;
}

// Versions: visible ASCII without the separators, so both sides compare the same text.
static void clean_version(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    for (; src && *src && o + 1 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        if (c <= 0x20 || c >= 0x7f || c == '|' || c == ':' || c == '"' || c == '\\') continue;
        dst[o++] = (char)c;
    }
    dst[o] = 0;
}

// Names: UTF-8 without the separator and control bytes; broken bytes are dropped and the cut
// is on a character boundary.
static void clean_name(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    while (*p) {
        size_t n = *p < 0x80 ? 1 : (*p & 0xe0) == 0xc0 ? 2 : (*p & 0xf0) == 0xe0 ? 3 : (*p & 0xf8) == 0xf0 ? 4 : 0;
        int ok = n > 0;
        for (size_t k = 1; ok && k < n; k++) if ((p[k] & 0xc0) != 0x80) ok = 0;
        if (!ok || (n == 1 && (*p < 0x20 || *p == '|' || *p == 0x7f))) { p++; continue; }
        if (o + n >= cap) break;
        memcpy(dst + o, p, n);
        o += n;
        p += n;
    }
    dst[o] = 0;
}

static int add_mod(MlList *l, const char *id, const char *version, int off, int hub, char *err, size_t cap) {
    if (!id_ok(id)) { set_err(err, cap, "the list has a mod name that is not valid"); return -1; }
    if (l->count >= ML_MAX_MODS) { set_err(err, cap, "the list has more than 64 mods"); return -1; }
    MlMod *m = &l->mods[l->count++];
    memset(m, 0, sizeof *m);
    snprintf(m->id, sizeof m->id, "%s", id);
    clean_version(m->version, sizeof m->version, version);
    m->off = off ? 1 : 0;
    m->hub = hub ? 1 : 0;
    return 0;
}

static int cmp_mod(const void *a, const void *b) {
    const MlMod *x = a, *y = b;
    int c = hub_stricmp(x->id, y->id);
    return c ? c : strcmp(x->id, y->id);
}

void ml_normalize(MlList *l) {
    if (l->count > 1) qsort(l->mods, (size_t)l->count, sizeof l->mods[0], cmp_mod);
    int o = 0;
    for (int i = 0; i < l->count; i++) {
        if (o > 0 && hub_stricmp(l->mods[o - 1].id, l->mods[i].id) == 0) continue;
        if (o != i) l->mods[o] = l->mods[i];
        o++;
    }
    l->count = o;
}

const MlMod *ml_find(const MlList *l, const char *id) {
    for (int i = 0; i < l->count; i++)
        if (hub_stricmp(l->mods[i].id, id) == 0) return &l->mods[i];
    return NULL;
}

// ---------------------------------------------------------------- text

int ml_to_text(const MlList *l, char *out, size_t cap) {
    char name[sizeof l->name];
    clean_name(name, sizeof name, l->name);
    size_t o = 0;
    int n = snprintf(out, cap, "1|%s", name);
    if (n < 0 || (size_t)n >= cap) return -1;
    o = (size_t)n;
    for (int i = 0; i < l->count && i < ML_MAX_MODS; i++) {
        const MlMod *m = &l->mods[i];
        if (!id_ok(m->id)) return -1;
        char ver[sizeof m->version], flags[4] = "";
        clean_version(ver, sizeof ver, m->version);
        if (m->hub) strcat(flags, "h");
        if (m->off) strcat(flags, "x");
        if (flags[0]) n = snprintf(out + o, cap - o, "|%s:%s:%s", m->id, ver, flags);
        else if (ver[0]) n = snprintf(out + o, cap - o, "|%s:%s", m->id, ver);
        else n = snprintf(out + o, cap - o, "|%s", m->id);
        if (n < 0 || (size_t)n >= cap - o) return -1;
        o += (size_t)n;
    }
    if (o >= ML_TEXT_MAX) return -1;
    return (int)o;
}

int ml_from_text(const char *text, MlList *out, char *err, size_t err_cap) {
    memset(out, 0, sizeof *out);
    if (!text || strlen(text) >= ML_TEXT_MAX) { set_err(err, err_cap, "the list is too long"); return -1; }
    if (strncmp(text, "1|", 2) != 0) { set_err(err, err_cap, "this list is from a newer Wololoader"); return -1; }
    const char *p = text + 2, *bar = strchr(p, '|');
    size_t nl = bar ? (size_t)(bar - p) : strlen(p);
    char name[256];
    if (nl >= sizeof name) nl = sizeof name - 1;
    memcpy(name, p, nl);
    name[nl] = 0;
    clean_name(out->name, sizeof out->name, name);
    p = bar;
    while (p && *p == '|') {
        p++;
        const char *end = strchr(p, '|');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        char ent[160];
        if (len == 0 || len >= sizeof ent) { set_err(err, err_cap, "the list is damaged"); return -1; }
        memcpy(ent, p, len);
        ent[len] = 0;
        char *ver = strchr(ent, ':'), *flags = NULL;
        if (ver) { *ver++ = 0; flags = strchr(ver, ':'); if (flags) *flags++ = 0; }
        if (add_mod(out, ent, ver ? ver : "", flags && strchr(flags, 'x'), flags && strchr(flags, 'h'), err, err_cap) != 0) return -1;
        p = end;
    }
    ml_normalize(out);
    return 0;
}

// ---------------------------------------------------------------- share code

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static unsigned check16(const char *s, size_t n) {
    unsigned h = 2166136261u;                       // FNV-1a 32
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 16777619u; }
    return (h ^ (h >> 16)) & 0xffffu;
}

int ml_to_code(const MlList *l, char *out, size_t cap) {
    char text[ML_TEXT_MAX];
    int n = ml_to_text(l, text, sizeof text);
    if (n < 0) return -1;
    size_t need = strlen(CODE_TAG) + ((size_t)n + 2) / 3 * 4 + 1 + 4 + 1;
    if (need > cap) return -1;
    size_t o = (size_t)snprintf(out, cap, "%s", CODE_TAG);
    for (int i = 0; i < n; i += 3) {
        unsigned v = (unsigned char)text[i] << 16;
        if (i + 1 < n) v |= (unsigned char)text[i + 1] << 8;
        if (i + 2 < n) v |= (unsigned char)text[i + 2];
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        if (i + 1 < n) out[o++] = B64[(v >> 6) & 63];
        if (i + 2 < n) out[o++] = B64[v & 63];
    }
    o += (size_t)snprintf(out + o, cap - o, ".%04x", check16(text, (size_t)n));
    return (int)o;
}

static int b64_val(int c) {
    const char *p = c ? strchr(B64, c) : NULL;
    return p ? (int)(p - B64) : -1;
}

static int is_space(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

int ml_from_code(const char *text, MlList *out, char *err, size_t err_cap) {
    memset(out, 0, sizeof *out);
    const char *p = text ? strstr(text, CODE_TAG) : NULL;
    if (!p) { set_err(err, err_cap, "no pack code found (it starts with WLP1.)"); return -1; }
    p += strlen(CODE_TAG);
    char raw[ML_TEXT_MAX];
    size_t o = 0;
    unsigned acc = 0;
    int bits = 0;
    for (; *p && *p != '.'; p++) {
        if (is_space((unsigned char)*p)) continue;     // a messenger may wrap the code
        int v = b64_val((unsigned char)*p);
        if (v < 0) { set_err(err, err_cap, "the pack code is damaged (copy it again)"); return -1; }
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o + 1 >= sizeof raw) { set_err(err, err_cap, "the pack code is too long"); return -1; }
            raw[o++] = (char)((acc >> bits) & 0xff);
        }
    }
    raw[o] = 0;
    if (*p != '.') { set_err(err, err_cap, "the pack code is cut off (copy all of it)"); return -1; }
    p++;
    unsigned got = 0;
    for (int i = 0; i < 4; i++) {
        while (is_space((unsigned char)*p)) p++;
        int c = (unsigned char)*p++, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else { set_err(err, err_cap, "the pack code is cut off (copy all of it)"); return -1; }
        got = got * 16 + (unsigned)d;
    }
    if (strlen(raw) != o || got != check16(raw, o)) {
        set_err(err, err_cap, "the pack code is damaged (copy it again)");
        return -1;
    }
    return ml_from_text(raw, out, err, err_cap);
}

// ---------------------------------------------------------------- .wlpack JSON

static size_t put_json_str(char *out, size_t cap, size_t o, const char *s) {
    if (o + 1 < cap) out[o] = '"';
    o++;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20) continue;
        if (c == '"' || c == '\\') { if (o + 1 < cap) out[o] = '\\'; o++; }
        if (o + 1 < cap) out[o] = (char)c;
        o++;
    }
    if (o + 1 < cap) out[o] = '"';
    return o + 1;
}

static size_t put_raw(char *out, size_t cap, size_t o, const char *s) {
    for (; *s; s++, o++) if (o + 1 < cap) out[o] = *s;
    return o;
}

int ml_to_json(const MlList *l, char *out, size_t cap) {
    if (!cap) return -1;
    char name[sizeof l->name];
    clean_name(name, sizeof name, l->name);
    size_t o = put_raw(out, cap, 0, "{\n  \"wlpack\": 1,\n  \"name\": ");
    o = put_json_str(out, cap, o, name);
    o = put_raw(out, cap, o, ",\n  \"mods\": [");
    for (int i = 0; i < l->count; i++) {
        const MlMod *m = &l->mods[i];
        if (!id_ok(m->id)) return -1;
        o = put_raw(out, cap, o, i ? ",\n    { \"id\": " : "\n    { \"id\": ");
        o = put_json_str(out, cap, o, m->id);
        if (m->version[0]) {
            char ver[sizeof m->version];
            clean_version(ver, sizeof ver, m->version);
            o = put_raw(out, cap, o, ", \"version\": ");
            o = put_json_str(out, cap, o, ver);
        }
        if (m->off) o = put_raw(out, cap, o, ", \"enabled\": false");
        o = put_raw(out, cap, o, " }");
    }
    o = put_raw(out, cap, o, l->count ? "\n  ]\n}\n" : "]\n}\n");
    if (o >= cap) return -1;
    out[o] = 0;
    return (int)o;
}

int ml_from_json(const char *json, MlList *out, char *err, size_t err_cap) {
    memset(out, 0, sizeof *out);
    char jerr[128] = "";
    WlJsonVal *root = wl_json_parse(json ? json : "", jerr, sizeof jerr);
    if (!root || root->type != WL_JSON_OBJECT) {
        wl_json_free(root);
        set_err(err, err_cap, "the pack file is not valid JSON");
        return -1;
    }
    const WlJsonVal *ver = wl_json_get(root, "wlpack"), *mods = wl_json_get(root, "mods");
    int rc = 0;
    if (!ver || ver->type != WL_JSON_NUMBER || !mods || mods->type != WL_JSON_ARRAY) {
        set_err(err, err_cap, "this is not a mod pack (no \"wlpack\" and \"mods\")");
        rc = -1;
    } else if (wl_json_num(ver, 0) != 1) {
        set_err(err, err_cap, "this pack is from a newer Wololoader");
        rc = -1;
    }
    if (rc == 0) {
        clean_name(out->name, sizeof out->name, wl_json_str(wl_json_get(root, "name"), ""));
        for (size_t i = 0; i < wl_json_len(mods) && rc == 0; i++) {
            const WlJsonVal *m = wl_json_at(mods, i);
            const char *id = wl_json_str(m, NULL), *v = "";
            int off = 0;
            if (!id && m && m->type == WL_JSON_OBJECT) {
                id = wl_json_str(wl_json_get(m, "id"), NULL);
                v = wl_json_str(wl_json_get(m, "version"), "");
                const WlJsonVal *en = wl_json_get(m, "enabled");
                off = en && en->type == WL_JSON_BOOL && !en->u.bool_val;
            }
            if (!id) { set_err(err, err_cap, "a mod in the pack has no \"id\""); rc = -1; break; }
            rc = add_mod(out, id, v, off, 0, err, err_cap);
        }
    }
    wl_json_free(root);
    if (rc != 0) { memset(out, 0, sizeof *out); return -1; }
    ml_normalize(out);
    return 0;
}

int ml_parse_any(const char *text, MlList *out, char *err, size_t err_cap) {
    const char *p = text ? text : "";
    if ((unsigned char)p[0] == 0xef && (unsigned char)p[1] == 0xbb && (unsigned char)p[2] == 0xbf) p += 3;   // UTF-8 BOM
    while (is_space((unsigned char)*p)) p++;
    if (*p == '{') return ml_from_json(p, out, err, err_cap);
    return ml_from_code(p, out, err, err_cap);
}

// ---------------------------------------------------------------- lobby chunks

int ml_chunk_count(size_t text_len) {
    if (text_len == 0 || text_len >= ML_TEXT_MAX) return 0;
    return (int)((text_len + ML_CHUNK - 1) / ML_CHUNK);
}

int ml_chunk_line(const char *text, int part, int parts, char *line, size_t cap) {
    size_t len = strlen(text);
    if (parts != ml_chunk_count(len) || part < 1 || part > parts) return -1;
    // "|" before the chunk: the chunk may start with a space (same as the [WLS] settings lines).
    int n = snprintf(line, cap, ML_LINE_TAG "%d/%d|%.*s", part, parts, ML_CHUNK, text + (size_t)(part - 1) * ML_CHUNK);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int ml_rx_feed(MlRx *rx, const char *line) {
    size_t tl = strlen(ML_LINE_TAG);
    if (!line || strncmp(line, ML_LINE_TAG, tl) != 0) return -1;
    int part = 0, parts = 0;
    const char *bar = strchr(line + tl, '|');
    if (!bar || sscanf(line + tl, "%d/%d", &part, &parts) != 2) return 0;
    if (parts < 1 || parts > ML_TEXT_MAX / ML_CHUNK + 1 || part < 1 || part > parts) return 0;
    if (part == 1) { rx->parts = parts; rx->got = 0; rx->text[0] = 0; }
    if (parts != rx->parts || part != rx->got + 1) { rx->got = 0; rx->parts = 0; rx->text[0] = 0; return 0; }
    size_t cur = strlen(rx->text), add = strlen(bar + 1);
    if (add > ML_CHUNK || cur + add + 1 > sizeof rx->text) { rx->got = 0; rx->parts = 0; rx->text[0] = 0; return 0; }
    memcpy(rx->text + cur, bar + 1, add + 1);
    rx->got = part;
    if (part < parts) return 0;
    rx->got = 0;
    rx->parts = 0;
    return 1;
}

// ---------------------------------------------------------------- diff and plan

static MlDiffItem *diff_add(MlDiff *d, int kind, const char *id, const char *want, const char *have, int host_hub) {
    if (d->count >= (int)(sizeof d->items / sizeof d->items[0])) return NULL;
    MlDiffItem *it = &d->items[d->count++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    it->host_hub = host_hub;
    snprintf(it->id, sizeof it->id, "%s", id);
    snprintf(it->want, sizeof it->want, "%s", want);
    snprintf(it->have, sizeof it->have, "%s", have);
    if (kind == ML_MISSING) d->n_missing++;
    else if (kind == ML_VERSION) d->n_version++;
    else if (kind == ML_OFF) d->n_off++;
    else d->n_extra++;
    return it;
}

void ml_diff(const MlList *want, const MlList *local, int strict, MlDiff *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < want->count; i++) {
        const MlMod *w = &want->mods[i];
        if (w->off) continue;
        const MlMod *l = ml_find(local, w->id);
        if (!l) { diff_add(out, ML_MISSING, w->id, w->version, "", w->hub); continue; }
        int base = hub_stricmp(w->id, BASE_MOD) == 0, other;
        if (strict) other = hub_compare_versions(w->version, l->version) != 0;
        else other = w->version[0] && hub_compare_versions(l->version, w->version) < 0;
        // The local folder's own spelling of the id is used for everything done on disk.
        if (other && !base) diff_add(out, ML_VERSION, l->id, w->version, l->version, w->hub);
        else if (l->off) diff_add(out, ML_OFF, l->id, w->version, l->version, w->hub);
    }
    if (!strict) return;
    for (int i = 0; i < local->count; i++) {
        const MlMod *l = &local->mods[i];
        if (l->off) continue;
        const MlMod *w = ml_find(want, l->id);
        if (!w || w->off) diff_add(out, ML_EXTRA, l->id, "", l->version, 0);
    }
}

void ml_plan(MlDiff *d, MlHubLookup lookup, void *user, const char *wl_version, int strict) {
    for (int i = 0; i < d->count; i++) {
        MlDiffItem *it = &d->items[i];
        it->hub[0] = 0;
        if (it->kind == ML_OFF) { it->action = ML_ACT_ENABLE; continue; }
        if (it->kind == ML_EXTRA) { it->action = ML_ACT_DISABLE; continue; }
        char req[32] = "";
        int found = lookup ? lookup(it->id, it->hub, sizeof it->hub, req, sizeof req, user) : -1;
        if (found < 0) { it->action = ML_ACT_UNKNOWN; continue; }
        if (found == 0 || hub_stricmp(it->id, BASE_MOD) == 0) { it->action = ML_ACT_ASK; it->hub[0] = 0; continue; }
        int cmp = (it->want[0] || strict) ? hub_compare_versions(it->hub, it->want) : 0;
        if (strict ? cmp != 0 : cmp < 0) { it->action = ML_ACT_HUB_OTHER; continue; }
        if (req[0] && wl_version && hub_compare_versions(wl_version, req) < 0) { it->action = ML_ACT_NEEDS_WL; continue; }
        it->action = it->kind == ML_MISSING ? ML_ACT_INSTALL : ML_ACT_UPDATE;
    }
}

int ml_plan_unsolved(const MlDiff *d) {
    int n = 0;
    for (int i = 0; i < d->count; i++)
        if (d->items[i].action == ML_ACT_ASK || d->items[i].action == ML_ACT_HUB_OTHER ||
            d->items[i].action == ML_ACT_NEEDS_WL) n++;
    return n;
}

void ml_diff_summary(const MlDiff *d, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    const struct { int n; const char *text; } part[4] = {
        { d->n_missing, "missing" }, { d->n_version, d->n_version == 1 ? "other version" : "other versions" },
        { d->n_off, "to switch on" }, { d->n_extra, "to switch off" },
    };
    for (int i = 0; i < 4; i++) {
        if (!part[i].n) continue;
        size_t used = strlen(out);
        snprintf(out + used, cap - used, "%s%d %s", used ? ", " : "", part[i].n, part[i].text);
    }
}

void ml_item_text(const MlDiffItem *it, int strict, char *out, size_t cap) {
    const char *who = strict ? "the host" : "the pack";
    const char *ask = strict ? "ask the host for this mod" : "ask who made the pack for this mod";
    char want[48] = "";
    if (it->want[0]) snprintf(want, sizeof want, " %s", it->want);
    if (it->kind == ML_OFF) { snprintf(out, cap, "Off: will be switched on"); return; }
    if (it->kind == ML_EXTRA) { snprintf(out, cap, "On, but %s does not use it: will be switched off", who); return; }
    char head[128];
    if (it->kind == ML_MISSING) snprintf(head, sizeof head, "Missing");
    else if (strict) snprintf(head, sizeof head, "You have %s, the host has %s", it->have[0] ? it->have : "no version", it->want[0] ? it->want : "no version");
    else snprintf(head, sizeof head, "You have %s, the pack needs %s", it->have[0] ? it->have : "no version", it->want);
    switch (it->action) {
    case ML_ACT_INSTALL:
    case ML_ACT_UPDATE:
        snprintf(out, cap, "%s: version %s comes from the Mod Hub", head, it->hub[0] ? it->hub : "?");
        break;
    case ML_ACT_ASK:
        snprintf(out, cap, "%s, not on the Mod Hub: %s", head, ask);
        break;
    case ML_ACT_HUB_OTHER:
        if (strict && hub_compare_versions(it->hub, it->want) > 0)
            snprintf(out, cap, "%s: the Mod Hub has %s, the host must update to it", head, it->hub);
        else
            snprintf(out, cap, "%s: the Mod Hub only has %s, %s", head, it->hub, ask);
        break;
    case ML_ACT_NEEDS_WL:
        snprintf(out, cap, "%s: the Mod Hub's version needs a newer Wololoader", head);
        break;
    default:
        if (it->kind == ML_MISSING) snprintf(out, cap, "Missing%s%s: will be looked up in the Mod Hub", want[0] ? ": version" : "", want);
        else snprintf(out, cap, "%s: will be looked up in the Mod Hub", head);
        break;
    }
}
