// Anti-cheat core (see acheck.h). Pure C: no Windows, no game memory, so tools/test_acheck.c
// runs it natively. Everything here must give the same answer on every machine for the same
// packets: no clocks, no pointers, no locale.
#include "acheck.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

uint32_t ac_hash32(uint32_t h, const void *data, size_t len) {
    const unsigned char *p = data;
    if (!h) h = 2166136261u;
    for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
uint32_t ac_hash_str(uint32_t h, const char *s) { return ac_hash32(h, s, strlen(s) + 1); }

uint32_t ac_mod_id(const char *mod_id) {
    uint32_t h = 2166136261u;
    for (const char *p = mod_id; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        h ^= c; h *= 16777619u;
    }
    return h ? h : 1;            // 0 is never an id
}

uint32_t ac_content_total(uint32_t version, const AcModSum *m, int n) {
    uint32_t h = ac_hash32(0, &version, 4);
    for (int i = 0; i < n; i++) h = ac_hash32(h, &m[i], sizeof m[i]);
    return h;
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

int ac_build_content(int pid, int flags, uint32_t version, const AcModSum *m, int n,
                     uint8_t out[][AC_PKT_MAX], int *sizes, int max) {
    if (n < 0 || n > AC_MAX_MODS) return 0;
    int parts = n ? (n + AC_CONTENT_PER_PKT - 1) / AC_CONTENT_PER_PKT : 1;
    if (parts > max || parts > 8) return 0;
    uint32_t total = ac_content_total(version, m, n);
    for (int p = 0; p < parts; p++) {
        uint8_t *k = out[p];
        int first = p * AC_CONTENT_PER_PKT, cnt = n - first;
        if (cnt > AC_CONTENT_PER_PKT) cnt = AC_CONTENT_PER_PKT;
        if (cnt < 0) cnt = 0;
        memset(k, 0, AC_PKT_MAX);
        k[0] = 0x05; k[1] = (uint8_t)pid; k[2] = AC_K_CONTENT; k[3] = AC_MARK;
        k[4] = (uint8_t)flags; k[5] = (uint8_t)n; k[6] = (uint8_t)p; k[7] = (uint8_t)parts;
        put32(k + 8, total); put32(k + 12, version);
        for (int i = 0; i < cnt; i++) {
            uint8_t *r = k + 16 + i * 24;
            put32(r, m[first + i].id);
            for (int g = 0; g < AC_GROUPS; g++) put32(r + 4 + g * 4, m[first + i].g[g]);
        }
        sizes[p] = 16 + cnt * 24;
    }
    return parts;
}

int ac_build_state(int pid, int round, uint32_t game, const AcModState *m, int n,
                   uint8_t out[][AC_PKT_MAX], int *sizes, int max) {
    if (n < 0 || n > AC_MAX_MODS) return 0;
    int parts = n ? (n + AC_STATE_PER_PKT - 1) / AC_STATE_PER_PKT : 1;
    if (parts > max || parts > 8) return 0;
    for (int p = 0; p < parts; p++) {
        uint8_t *k = out[p];
        int first = p * AC_STATE_PER_PKT, cnt = n - first;
        if (cnt > AC_STATE_PER_PKT) cnt = AC_STATE_PER_PKT;
        if (cnt < 0) cnt = 0;
        memset(k, 0, AC_PKT_MAX);
        k[0] = 0x05; k[1] = (uint8_t)pid; k[2] = AC_K_STATE; k[3] = AC_MARK;
        k[4] = (uint8_t)(round & 0xff); k[5] = (uint8_t)((round >> 8) & 0xff);
        k[6] = (uint8_t)p; k[7] = (uint8_t)parts;
        put32(k + 8, game);
        k[12] = (uint8_t)n; k[13] = (uint8_t)cnt;
        for (int i = 0; i < cnt; i++) {
            put32(k + 16 + i * 8, m[first + i].id);
            put32(k + 20 + i * 8, m[first + i].h);
        }
        sizes[p] = 16 + cnt * 8;
    }
    return parts;
}

int ac_build_round(int pid, int round, uint8_t out[AC_PKT_MAX]) {
    memset(out, 0, 8);
    out[0] = 0x05; out[1] = (uint8_t)pid; out[2] = AC_K_ROUND; out[3] = AC_MARK;
    out[4] = (uint8_t)(round & 0xff); out[5] = (uint8_t)((round >> 8) & 0xff);
    return 8;
}

int ac_packet_ok(const uint8_t *pkt) {
    if (!pkt || pkt[0] != 0x05 || pkt[3] != AC_MARK) return 0;
    if (pkt[1] < 1 || pkt[1] >= AC_MAX_PLAYERS) return 0;    // only players 1..8 report
    if (pkt[2] == AC_K_ROUND) return 1;
    if (pkt[2] == AC_K_CONTENT) {
        int n = pkt[5], part = pkt[6], parts = pkt[7];
        if (n > AC_MAX_MODS || parts < 1 || parts > 8 || part >= parts) return 0;
        if (parts != (n ? (n + AC_CONTENT_PER_PKT - 1) / AC_CONTENT_PER_PKT : 1)) return 0;
        return 1;
    }
    if (pkt[2] == AC_K_STATE) {
        int part = pkt[6], parts = pkt[7], n = pkt[12], cnt = pkt[13];
        if (n > AC_MAX_MODS || parts < 1 || parts > 8 || part >= parts) return 0;
        if (parts != (n ? (n + AC_STATE_PER_PKT - 1) / AC_STATE_PER_PKT : 1)) return 0;
        int want = n - part * AC_STATE_PER_PKT;
        if (want > AC_STATE_PER_PKT) want = AC_STATE_PER_PKT;
        if (want < 0) want = 0;
        return cnt == want;
    }
    return 0;
}

int ac_absorb_content(AcContent *r, const uint8_t *pkt) {
    if (!ac_packet_ok(pkt) || pkt[2] != AC_K_CONTENT) return 0;
    int n = pkt[5], part = pkt[6], parts = pkt[7];
    uint32_t total = get32(pkt + 8);
    // a new report (another total or count): start over; a repeated part changes nothing
    if (r->got || r->nparts != parts || r->n != n || r->total != total) {
        memset(r, 0, sizeof *r);
        r->nparts = parts; r->n = n; r->total = total;
    }
    r->version = get32(pkt + 12);
    r->flags = pkt[4];
    int first = part * AC_CONTENT_PER_PKT, cnt = n - first;
    if (cnt > AC_CONTENT_PER_PKT) cnt = AC_CONTENT_PER_PKT;
    for (int i = 0; i < cnt; i++) {
        const uint8_t *q = pkt + 16 + i * 24;
        r->mods[first + i].id = get32(q);
        for (int g = 0; g < AC_GROUPS; g++) r->mods[first + i].g[g] = get32(q + 4 + g * 4);
    }
    r->parts_seen |= 1 << part;
    if (r->parts_seen == (1 << parts) - 1) {
        // the total must match the records, or the report is forged / damaged: keep it out
        if (ac_content_total(r->version, r->mods, r->n) != r->total) { memset(r, 0, sizeof *r); return 0; }
        r->got = 1;
        return 1;
    }
    return 0;
}

int ac_absorb_state(AcState *r, const uint8_t *pkt) {
    if (!ac_packet_ok(pkt) || pkt[2] != AC_K_STATE) return 0;
    int round = pkt[4] | (pkt[5] << 8), part = pkt[6], parts = pkt[7], n = pkt[12], cnt = pkt[13];
    if (r->got || r->round != round || r->nparts != parts || r->n != n) {
        memset(r, 0, sizeof *r);
        r->round = round; r->nparts = parts; r->n = n;
    }
    r->game = get32(pkt + 8);
    int first = part * AC_STATE_PER_PKT;
    for (int i = 0; i < cnt; i++) {
        r->mods[first + i].id = get32(pkt + 16 + i * 8);
        r->mods[first + i].h = get32(pkt + 20 + i * 8);
    }
    r->parts_seen |= 1 << part;
    if (r->parts_seen == (1 << parts) - 1) { r->got = 1; return 1; }
    return 0;
}

// ---- verdicts ----
static void add_find(AcVerdict *v, int pid, uint32_t mod, int what) {
    if (v->nfind < (int)(sizeof v->find / sizeof v->find[0])) {
        v->find[v->nfind].pid = pid; v->find[v->nfind].mod = mod; v->find[v->nfind].what = what;
        v->nfind++;
    }
}

// Reference: the key shared by most players; a tie goes to the key of the lowest player id.
static int pick_ref(const uint32_t key[AC_MAX_PLAYERS], const int have[AC_MAX_PLAYERS], int *majority) {
    int best = -1, best_n = 0, reporting = 0;
    for (int p = 0; p < AC_MAX_PLAYERS; p++) {
        if (!have[p]) continue;
        reporting++;
        int n = 0;
        for (int q = 0; q < AC_MAX_PLAYERS; q++) if (have[q] && key[q] == key[p]) n++;
        if (n > best_n) { best = p; best_n = n; }     // p ascending: the lowest id wins a tie
    }
    *majority = best >= 0 && best_n * 2 > reporting;
    return best;
}

static const AcModSum *find_sum(const AcContent *r, uint32_t id) {
    for (int i = 0; i < r->n; i++) if (r->mods[i].id == id) return &r->mods[i];
    return NULL;
}

int ac_judge_content(const AcContent rep[AC_MAX_PLAYERS], const int have[AC_MAX_PLAYERS], AcVerdict *v) {
    uint32_t key[AC_MAX_PLAYERS] = {0};
    memset(v, 0, sizeof *v);
    v->ref_pid = -1;
    for (int p = 0; p < AC_MAX_PLAYERS; p++) if (have[p]) key[p] = rep[p].total;
    int ref = pick_ref(key, have, &v->majority);
    if (ref < 0) return 0;
    v->ref_pid = ref;
    const AcContent *R = &rep[ref];
    int count = 0;
    for (int p = 0; p < AC_MAX_PLAYERS; p++) {
        if (!have[p] || p == ref || rep[p].total == R->total) continue;
        const AcContent *P = &rep[p];
        v->differ[p] = 1;
        count++;
        int before = v->nfind;
        if (P->version != R->version) add_find(v, p, 0, AC_D_VERSION);
        for (int i = 0; i < R->n; i++) {
            const AcModSum *a = &R->mods[i], *b = find_sum(P, a->id);
            if (!b) { add_find(v, p, a->id, AC_D_MISSING); continue; }
            int what = 0;
            for (int g = 0; g < AC_GROUPS; g++) if (a->g[g] != b->g[g]) what |= 1 << g;
            if (what) add_find(v, p, a->id, what);
        }
        for (int i = 0; i < P->n; i++)
            if (!find_sum(R, P->mods[i].id)) add_find(v, p, P->mods[i].id, AC_D_EXTRA);
        if (v->nfind == before) add_find(v, p, 0, AC_D_VERSION);   // only the order differs: say so
    }
    return count;
}

int ac_judge_state(const AcState rep[AC_MAX_PLAYERS], const int have[AC_MAX_PLAYERS], AcVerdict *v) {
    uint32_t key[AC_MAX_PLAYERS] = {0};
    memset(v, 0, sizeof *v);
    v->ref_pid = -1;
    for (int p = 0; p < AC_MAX_PLAYERS; p++) {
        if (!have[p]) continue;
        uint32_t h = ac_hash32(0, &rep[p].game, 4);
        h = ac_hash32(h, rep[p].mods, (size_t)rep[p].n * sizeof rep[p].mods[0]);
        key[p] = h;
    }
    int ref = pick_ref(key, have, &v->majority);
    if (ref < 0) return 0;
    v->ref_pid = ref;
    const AcState *R = &rep[ref];
    int count = 0;
    for (int p = 0; p < AC_MAX_PLAYERS; p++) {
        if (!have[p] || p == ref || key[p] == key[ref]) continue;
        const AcState *P = &rep[p];
        v->differ[p] = 1;
        count++;
        if (P->game != R->game) add_find(v, p, 0, AC_D_GAME);
        for (int i = 0; i < R->n; i++) {
            int found = 0;
            for (int j = 0; j < P->n; j++)
                if (P->mods[j].id == R->mods[i].id) { found = 1; if (P->mods[j].h != R->mods[i].h) add_find(v, p, R->mods[i].id, 1); }
            if (!found) add_find(v, p, R->mods[i].id, AC_D_MISSING);
        }
        for (int j = 0; j < P->n; j++) {
            int found = 0;
            for (int i = 0; i < R->n; i++) if (P->mods[j].id == R->mods[i].id) found = 1;
            if (!found) add_find(v, p, P->mods[j].id, AC_D_EXTRA);
        }
    }
    return count;
}

const char *ac_group_name(int g) {
    static const char *const k[AC_GROUPS] = { "data", "scripts", "files", "settings", "loaded scripts" };
    return g >= 0 && g < AC_GROUPS ? k[g] : "?";
}

void ac_groups_text(int what, char *out, size_t cap) {
    size_t o = 0;
    if (cap) out[0] = 0;
    for (int g = 0; g < AC_GROUPS; g++) {
        if (!(what & (1 << g))) continue;
        int w = snprintf(out + o, cap > o ? cap - o : 0, "%s%s", o ? ", " : "", ac_group_name(g));
        if (w > 0) o += (size_t)w;
        if (o >= cap) { if (cap) out[cap - 1] = 0; return; }
    }
}

int ac_float_ok(float f, float limit) {
    return isfinite(f) && f <= limit && f >= -limit;
}

int ac_console_name_ok(const uint8_t name[32]) {
    int i;
    for (i = 0; i < 32 && name[i]; i++)
        if (name[i] < 0x20 || name[i] > 0x7e) return 0;   // printable ASCII only
    return i > 0;                // empty: no; 32 bytes without NUL: the reader adds one (gamecmd.c)
}

// ---- lobby lines (mpcheck.c) ----
// One record per mod: 8 hex digits of the id and 4 per group (the low 16 bits), then ','.
int ac_sums_text(const AcModSum *m, int n, char *out, size_t cap) {
    size_t o = 0;
    if (!cap) return -1;
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        if (o + AC_SUMS_REC + 1 > cap) return -1;
        o += (size_t)snprintf(out + o, cap - o, "%08x%04x%04x%04x%04x%04x,", (unsigned)m[i].id,
                              (unsigned)(m[i].g[0] & 0xffff), (unsigned)(m[i].g[1] & 0xffff), (unsigned)(m[i].g[2] & 0xffff),
                              (unsigned)(m[i].g[3] & 0xffff), (unsigned)(m[i].g[4] & 0xffff));
    }
    return (int)o;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int hexn(const char *s, int n, uint32_t *v) {
    uint32_t r = 0;
    for (int i = 0; i < n; i++) { int h = hexval(s[i]); if (h < 0) return 0; r = (r << 4) | (uint32_t)h; }
    *v = r;
    return 1;
}

int ac_sums_parse(const char *text, AcModSum *out, int max) {
    int n = 0;
    const char *p = text;
    while (*p) {
        if (n >= max) return -1;
        for (int i = 0; i < AC_SUMS_REC - 1; i++) if (!p[i]) return -1;
        if (p[AC_SUMS_REC - 1] != ',') return -1;
        if (!hexn(p, 8, &out[n].id)) return -1;
        for (int g = 0; g < AC_GROUPS; g++) if (!hexn(p + 8 + g * 4, 4, &out[n].g[g])) return -1;
        n++;
        p += AC_SUMS_REC;
    }
    return n;
}

int ac_sums_diff(const AcModSum *mine, int nm, const AcModSum *theirs, int nt, AcFinding *out, int max) {
    int k = 0;
    for (int i = 0; i < nm; i++) {
        const AcModSum *t = NULL;
        for (int j = 0; j < nt; j++) if (theirs[j].id == mine[i].id) t = &theirs[j];
        int what = 0;
        if (!t) what = AC_D_MISSING;
        else for (int g = 0; g < AC_GROUPS; g++) if ((t->g[g] & 0xffff) != (mine[i].g[g] & 0xffff)) what |= 1 << g;
        if (what && k < max) { out[k].pid = 0; out[k].mod = mine[i].id; out[k].what = what; k++; }
    }
    for (int j = 0; j < nt; j++) {
        int found = 0;
        for (int i = 0; i < nm; i++) if (theirs[j].id == mine[i].id) found = 1;
        if (!found && k < max) { out[k].pid = 0; out[k].mod = theirs[j].id; out[k].what = AC_D_EXTRA; k++; }
    }
    return k;
}

// ---- who sent a packet ----
// Sizes are what the builders in gamecmd.c send (wl_cmd_*): the reader must not look past them,
// because the packet comes from the network and its length is only known to the queue.
AcCmdInfo ac_cmd_info(const uint8_t *pkt, int size) {
    AcCmdInfo r = { AC_CL_NONE, 0, 0 };
    if (!pkt || size < 0) return r;
    if (pkt[0] == 0x04) {                           // the game's create command (Lua p:CreateUnit alone): 20 bytes
        r.cls = AC_CL_CHANGE;        // min_size stays 0: the game's own packet, exec_hook has always read it as is
        r.claimed = (size >= 5 || !size) ? pkt[4] : 0;
        return r;
    }
    if (pkt[0] != 0x05) return r;
    if (size && size < 4) { r.cls = AC_CL_OPEN; r.min_size = 4; return r; }   // too short to name its mark
    r.claimed = pkt[1];
    switch (pkt[3]) {
    case AC_M_RES:      r.cls = AC_CL_CHANGE; r.min_size = 8; break;
    case AC_M_TECH:     r.cls = AC_CL_CHANGE; r.min_size = 8; break;
    case AC_M_AGE:      r.cls = AC_CL_CHANGE; r.min_size = 8; break;
    case AC_M_SPAWN_NC: r.cls = AC_CL_CHANGE; r.min_size = 16; break;
    case AC_M_RES16:    r.cls = AC_CL_CHANGE; r.min_size = 12; break;
    case AC_M_SETRES16: r.cls = AC_CL_CHANGE; r.min_size = 12; break;
    case AC_M_ATTR:     r.cls = AC_CL_CHANGE; r.min_size = 12; break;
    case AC_M_SPAWN:    r.cls = AC_CL_CHANGE; r.min_size = 8 + ((size >= 5 || !size) ? 10 * pkt[4] : 0); break;   // 8 + 10 per record
    case AC_M_DEFEAT:   r.cls = AC_CL_OWNER;  r.min_size = 8; break;
    case AC_M_WIN:      r.cls = AC_CL_OWNER;  r.min_size = 8; break;
    case AC_M_REMOVE:   r.cls = AC_CL_OPEN;   r.min_size = 12; break;
    case AC_M_VANISH:   r.cls = AC_CL_OPEN;   r.min_size = 8; break;
    case AC_M_CONSOLE:  r.cls = AC_CL_HOST;   r.min_size = 40; break;
    case AC_MARK:
        r.min_size = 8;
        if (size && size < 8) { r.cls = AC_CL_OPEN; break; }
        r.cls = pkt[2] == AC_K_ROUND ? AC_CL_ROUND : AC_CL_REPORT;
        if (pkt[2] != AC_K_ROUND) r.min_size = 16;
        break;
    default: break;                                 // unmarked 0x05: the game's own cheat command
    }
    return r;
}

const char *ac_sender_verdict(const AcSenderQ *q) {
    if (q->sender < 1 || q->sender >= AC_MAX_PLAYERS) return NULL;     // sender unknown: nothing to judge
    switch (q->cls) {
    case AC_CL_REPORT:
        return q->claimed == q->sender ? NULL : "a report in another player's name";
    case AC_CL_ROUND:
        if (q->claimed != q->sender) return "a round trigger in another player's name";
        return q->sender == q->round_host ? NULL : "a round trigger from a player that is not the round host";
    case AC_CL_HOST:
        if (q->claimed != q->sender) return "a console command in another player's name";
        return q->sender == q->host ? NULL : "a console command from a player that is not the host";
    case AC_CL_OWNER:
        if (!q->claimed_exists) return "a defeat/win for a player that does not exist";
        if (q->claimed == q->sender) return NULL;
        if (q->claimed > 0 && !q->claimed_human && q->sender == q->host) return NULL;   // the script host decides for computers
        return "a defeat/win for another player";
    case AC_CL_CHANGE:
        if (!q->claimed_exists) return "a command for a player that does not exist";
        if (q->claimed == q->sender || q->claimed == 0) return NULL;   // yourself; Gaia (buttons may change it)
        if (!q->claimed_human && q->sender == q->host) return NULL;    // events: the script host acts for computers
        // everything else is a button handler's reach (gamecmd.c local_refused): allies and neutrals only
        return q->claimed_enemy ? "a change for an enemy player" : NULL;
    default:
        return NULL;
    }
}

void ac_ident_reset(AcIdent *s) { memset(s, 0, sizeof *s); }
void ac_ident_note(AcIdent *s, int sender, int claimed) {
    if (sender < 1 || sender >= AC_MAX_PLAYERS || s->seen[sender]) return;
    s->seen[sender] = 1;
    if (sender == claimed) s->match++; else s->mismatch++;
}
int ac_ident_ok(const AcIdent *s) { return s->mismatch <= s->match; }
