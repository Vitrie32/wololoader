// Multiplayer anti-cheat: "Strict mods" (2026-11-30).
//
// Threat model: players run this Wololoader unchanged but may change mod files, settings files or
// scripts on their own machine, or run a mod that shows more than the fog of war allows. A player who
// changes Wololoader itself (or the game) can still send anything; see MODDING.md "Strict mods" for
// what stays open and re/FINDINGS.md "Anti-cheat" for the addresses.
//
// 1. Content check at match start. Every player sends its mod hashes (acheck.h: per enabled mod the
//    groups data / scripts / files / settings / loaded scripts; autobuild.c wl_content_mod_sums) as
//    marked lockstep packets (AC_K_CONTENT, through gamecmd.c's queue, so they leave after the 3 s
//    multiplayer hold). Every machine executes every report in the same turn and judges them alike
//    (acheck.c ac_judge_content: the largest group of equal reports is the reference). A difference
//    is named in the chat on every machine ("Player 3: LastStand (scripts)"). With Strict mods on, no
//    cheats, and a clear majority, the players that differ are defeated in that turn on every
//    machine (wl_exec_defeat_now), which removes them from the match. With a tie (1 against 1) nobody
//    is removed: there is no way to tell who is right, so everyone is told.
//    A hot reload (allowed in multiplayer only with cheats) sends a new report.
// 2. State check every AC_ROUND_MS of game time: the script host (lowest human player, like
//    gamecmd.c i_send_for) sends a round trigger; on that turn every machine hashes the game state
//    (every player's resources and object counts) and per mod its loaded code, settings and its own
//    custom resources, and sends the result. A difference is named in the chat ("state check 12:30:
//    Player 2 differs: LastStand, game state"). This also finds desyncs early. Nothing is removed for
//    it: a desync has no culprit.
// 3. Packet checks (gamecmd.c packet_valid) and the UI-handler rule (gamecmd.c local_refused).
// 4. Fog of war for UI handlers (wl_ac_hidden): see below.
// 5. Sender of commands (gamecmd.c next_hook / sender_gate, rules in acheck.c ac_sender_verdict): every
//    Wololoader command is judged against the peer it really came from (re/FINDINGS.md "Anti-cheat:
//    sender of a command"); refusals are logged and named once per player (wl_ac_reject).
//
// Single player is never touched (nothing here runs unless wl_is_multiplayer()). The multiplayer
// rehearsal (mp_rehearsal.txt) runs it all with one human; with wololoader\ac_selftest.txt as well, a
// fake second report with one changed group is judged too, to see the messages.
#include "wololoader.h"
#include "anticheat.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RDP(p, o) (*(void **)((char *)(p) + (o)))
#define RD32(p, o) (*(DWORD *)((char *)(p) + (o)))
typedef int (__thiscall *ChatAdd_t)(void *hist, const char *sender, const char *text, int player, int type, int a5, int a6);
typedef int (__thiscall *IsEnemy_t)(void *player, int id);

extern int wl_cheats_enabled(void);
extern int wl_is_multiplayer(void);

// ---- game access (offsets as in gamecmd.c / gameapi.c, verified there) ----
static void *world(void) {
    DWORD game = *(DWORD *)0xaf2c58;
    return game ? RDP((void *)game, 0xc8) : NULL;
}
static void *player_obj(void *w, int id, int *n_out) {
    char *tab = w ? (char *)RDP(w, 0x184) : NULL, *end = w ? (char *)RDP(w, 0x188) : NULL;
    int n = tab && end > tab ? (int)((end - tab) / 8) : 0;
    if (n_out) *n_out = n;
    return (id >= 0 && id < n) ? *(void **)(tab + id * 8) : NULL;
}
static int is_computer(void *p) { return p && RD32(p, 0x8) == 3; }   // 0x74e020
static int local_pid(void *w) { return w ? (int)RD32(w, 0x174) : -1; }
static int game_ms(void *w) { return w ? (int)RD32(w, 0x178) : 0; }

// Humans still in the match: player 1..n-1, not a computer, game status byte [player+0x35] == 0
// (0x750580 / 0x7558a0 test it before ending a player's game).
static void expected_humans(void *w, int exp[AC_MAX_PLAYERS]) {
    int n;
    memset(exp, 0, AC_MAX_PLAYERS * sizeof exp[0]);
    player_obj(w, 0, &n);
    for (int i = 1; i < n && i < AC_MAX_PLAYERS; i++) {
        void *p = player_obj(w, i, NULL);
        if (p && !is_computer(p) && *((unsigned char *)p + 0x35) == 0) exp[i] = 1;
    }
}
static int lowest_human(void *w) {
    int exp[AC_MAX_PLAYERS];
    expected_humans(w, exp);
    for (int i = 1; i < AC_MAX_PLAYERS; i++) if (exp[i]) return i;
    return -1;
}

// ---- match state ----
static void *g_world;                 // the match these reports belong to
static int g_strict;                  // this machine: Strict mods on for this match (UI rules, fog)
static int g_active;                  // multiplayer match: checks running
static AcContent g_rep[AC_MAX_PLAYERS];
static int g_rep_have[AC_MAX_PLAYERS];
static int g_content_judged;
static int g_defeated[AC_MAX_PLAYERS];
static int g_round = -1;              // round whose state reports are being collected
static int g_round_judged;
static AcState g_st[AC_MAX_PLAYERS];
static int g_st_have[AC_MAX_PLAYERS];
static int g_last_round_sent = 0;     // script host: last trigger sent
static uint32_t g_sent_total;         // our last content report
static uint32_t g_loaded_seen;        // hash of the loaded-scripts hashes (hot reload watch)
static DWORD g_next_watch;
static int g_selftest;
static AcIdent g_ident;               // do sender slots equal player ids? (acheck.h AcIdent)
static int g_warned[AC_MAX_PLAYERS];  // offenders already named in the chat
static int g_forged_sent;             // self test: forged packets queued
static int g_fake_a = 2, g_fake_b = 3;   // self test: the pretend players (never the mode's enemy)

// Chat lines made in the executor, shown from the frame (the chat panel belongs to the screen).
static char g_chat[8][240];
static int g_chat_n;
static void say(const char *fmt, ...) {
    char line[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    wl_log("anticheat: %s", line);
    if (g_chat_n < 8) snprintf(g_chat[g_chat_n++], sizeof g_chat[0], "Wololoader: %s", line);
}

static const char *mod_name(uint32_t id, char *buf, size_t cap) {
    for (int i = 0; i < g_wl.listed_count; i++)
        if (ac_mod_id(g_wl.mods[i].id) == id) { snprintf(buf, cap, "%s", g_wl.mods[i].name); return buf; }
    snprintf(buf, cap, "a mod you do not have (%08x)", (unsigned)id);
    return buf;
}

int wl_ac_strict(void) { return g_active && g_strict; }

// The match's cheats setting. A single-player game always has cheats on, so the rehearsal self test
// (ac_selftest.txt) treats it as off to reach the strict paths.
static int cheats_on(void) { return g_selftest ? 0 : wl_cheats_enabled(); }

// ---- sending ----
static void send_content(void) {
    static AcModSum sums[AC_MAX_MODS];
    static unsigned char pk[8][AC_PKT_MAX];
    int sz[8];
    uint32_t ver = 0;
    int n = wl_content_mod_sums(sums, AC_MAX_MODS, &ver);
    int flags = (wl_feature("strict_mods") ? AC_F_STRICT : 0) | (cheats_on() ? AC_F_CHEATS : 0);
    int np = ac_build_content(0, flags, ver, sums, n, pk, sz, 8);
    for (int i = 0; i < np; i++) wl_cmd_send_raw(pk[i], sz[i]);
    g_sent_total = ac_content_total(ver, sums, n);
    wl_log("anticheat: content report sent (%d mod(s), %d packet(s), total %08x, strict %d)",
           n, np, (unsigned)g_sent_total, (flags & AC_F_STRICT) != 0);
}

static uint32_t loaded_watch(void) { return wl_script_source_gen(); }

void wl_ac_match_start(void) {
    memset(g_rep, 0, sizeof g_rep); memset(g_rep_have, 0, sizeof g_rep_have);
    memset(g_st, 0, sizeof g_st); memset(g_st_have, 0, sizeof g_st_have);
    memset(g_defeated, 0, sizeof g_defeated);
    ac_ident_reset(&g_ident); memset(g_warned, 0, sizeof g_warned); g_forged_sent = 0;
    g_content_judged = 0; g_round = -1; g_round_judged = 0; g_last_round_sent = 0; g_chat_n = 0;
    g_world = world();
    g_active = wl_is_multiplayer() && g_world != NULL;
    if (!g_active) return;
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s\\ac_selftest.txt", g_wl.root);
    g_selftest = wl_mp_rehearsal() && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
    g_strict = wl_feature("strict_mods") && !cheats_on();
    wl_log("anticheat: multiplayer match, Strict mods %s%s%s", g_strict ? "on" : "off",
           cheats_on() ? " (cheats on: warnings only)" : "", g_selftest ? " [rehearsal self test]" : "");
    wl_content_checksum_invalidate();          // read the files again: what is on disk now counts
    send_content();
    g_loaded_seen = loaded_watch();
    g_next_watch = GetTickCount() + 1000;
}

// ---- verdicts (executor: every machine, same turn) ----
static int strict_verdict(void) {
    // Strict when any report asks for it and the match has no cheats (the same on every machine:
    // the reports are the same packets, the cheats setting is the match's).
    if (cheats_on()) return 0;
    for (int p = 1; p < AC_MAX_PLAYERS; p++) if (g_rep_have[p] && (g_rep[p].flags & AC_F_STRICT)) return 1;
    return 0;
}

static void judge_content(int final_call) {
    void *w = world();
    int exp[AC_MAX_PLAYERS], missing[AC_MAX_PLAYERS] = {0}, nmiss = 0, nhave = 0;
    expected_humans(w, exp);
    if (g_selftest) { exp[g_fake_a] |= g_rep_have[g_fake_a]; exp[g_fake_b] |= g_rep_have[g_fake_b]; }
    for (int p = 1; p < AC_MAX_PLAYERS; p++) {
        if (g_rep_have[p]) nhave++;
        else if (exp[p]) { missing[p] = 1; nmiss++; }
    }
    if (nmiss && !final_call) return;            // wait for the others (or the first state round)
    int first = !g_content_judged;
    g_content_judged = 1;
    for (int p = 1; p < AC_MAX_PLAYERS; p++)
        if (missing[p]) say("Player %d sent no mod check (an older Wololoader, or the check was removed).", p);
    AcVerdict v;
    int bad = ac_judge_content(g_rep, g_rep_have, &v);
    if (!bad) {
        if (first) say("mod check: %d player(s), the same mods.", nhave);
        return;
    }
    int strict = strict_verdict();
    for (int p = 1; p < AC_MAX_PLAYERS; p++) {
        if (!v.differ[p]) continue;
        char what[200] = "";
        size_t o = 0;
        for (int i = 0; i < v.nfind && o < sizeof what - 1; i++) {
            const AcFinding *f = &v.find[i];
            if (f->pid != p) continue;
            char nm[96], grp[64];
            if (f->what == AC_D_VERSION) snprintf(grp, sizeof grp, "another Wololoader version or mod list");
            if (f->what == AC_D_VERSION) o += snprintf(what + o, sizeof what - o, "%s%s", o ? "; " : "", grp);
            else if (f->what == AC_D_MISSING) o += snprintf(what + o, sizeof what - o, "%s%s is off", o ? "; " : "", mod_name(f->mod, nm, sizeof nm));
            else if (f->what == AC_D_EXTRA) o += snprintf(what + o, sizeof what - o, "%s%s is on", o ? "; " : "", mod_name(f->mod, nm, sizeof nm));
            else { ac_groups_text(f->what, grp, sizeof grp); o += snprintf(what + o, sizeof what - o, "%s%s (%s)", o ? "; " : "", mod_name(f->mod, nm, sizeof nm), grp); }
        }
        if (strict && v.majority && !g_defeated[p]) {
            say("Player %d's mods differ from Player %d's: %s. Removed from the match (Strict mods).", p, v.ref_pid, what);
            g_defeated[p] = 1;
            wl_exec_defeat_now(p);
        } else {
            say("Player %d's mods differ from Player %d's: %s.%s", p, v.ref_pid, what,
                v.majority ? "" : " No majority, nobody removed: compare Active Mods after the match.");
        }
    }
}

// Game state hash, computed in the executor of a round trigger: the same turn on every machine.
static uint32_t game_state_hash(void *w) {
    int n;
    uint32_t h = ac_hash32(0, "game", 5);
    player_obj(w, 0, &n);
    for (int i = 0; i < n && i < 16; i++) {
        void *p = player_obj(w, i, NULL);
        if (!p) continue;
        int cnt = (int)RD32(p, 0x38);
        float *res = (float *)RDP(p, 0x3c);
        if (res && cnt > 0 && cnt < 40000 && !IsBadReadPtr(res, (UINT_PTR)cnt * 4)) h = ac_hash32(h, res, (size_t)cnt * 4);
        char *l1 = (char *)RDP(p, 0x18), *l2 = (char *)RDP(p, 0x1c);
        int c1 = l1 && !IsBadReadPtr(l1, 12) ? (int)RD32(l1, 8) : -1;
        int c2 = l2 && !IsBadReadPtr(l2, 12) ? (int)RD32(l2, 8) : -1;
        h = ac_hash32(h, &c1, 4);
        h = ac_hash32(h, &c2, 4);
    }
    return h;
}
static int mod_states(void *w, AcModState *out, int max) {
    static AcModSum sums[AC_MAX_MODS];
    int n = wl_content_mod_sums(sums, AC_MAX_MODS, NULL), k = 0, rn = 0, np;
    const WlResourceDef *defs = wl_resources_list(&rn);
    player_obj(w, 0, &np);
    for (int i = 0; i < n && k < max; i++) {
        uint32_t h = ac_hash32(0, &sums[i].g[AC_G_LOADED], 4);
        h = ac_hash32(h, &sums[i].g[AC_G_SETTINGS], 4);
        for (int r = 0; defs && r < rn; r++) {
            if (ac_mod_id(defs[r].mod) != sums[i].id) continue;
            for (int pl = 0; pl < np && pl < 16; pl++) {
                void *p = player_obj(w, pl, NULL);
                float *res = p ? (float *)RDP(p, 0x3c) : NULL;
                if (res && defs[r].id < (int)RD32(p, 0x38)) h = ac_hash32(h, &res[defs[r].id], 4);
            }
        }
        out[k].id = sums[i].id;
        out[k].h = h;
        k++;
    }
    return k;
}

static void judge_state(int final_call) {
    void *w = world();
    int exp[AC_MAX_PLAYERS], nmiss = 0;
    expected_humans(w, exp);
    for (int p = 1; p < AC_MAX_PLAYERS; p++) if (exp[p] && !g_st_have[p] && !g_defeated[p]) nmiss++;
    if (nmiss && !final_call) return;
    if (g_round_judged) return;
    g_round_judged = 1;
    AcVerdict v;
    if (!ac_judge_state(g_st, g_st_have, &v)) {
        wl_log("anticheat: state check %d: same on every machine", g_round);
        return;
    }
    int secs = g_round * (AC_ROUND_MS / 1000);
    for (int p = 1; p < AC_MAX_PLAYERS; p++) {
        if (!v.differ[p]) continue;
        char what[200] = "";
        size_t o = 0;
        for (int i = 0; i < v.nfind && o < sizeof what - 1; i++) {
            const AcFinding *f = &v.find[i];
            if (f->pid != p) continue;
            char nm[96];
            if (f->what == AC_D_GAME) o += snprintf(what + o, sizeof what - o, "%sgame state", o ? ", " : "");
            else o += snprintf(what + o, sizeof what - o, "%s%s", o ? ", " : "", mod_name(f->mod, nm, sizeof nm));
        }
        say("state check %d:%02d: Player %d differs from Player %d: %s. The game may be out of sync.",
            secs / 60, secs % 60, p, v.ref_pid, what);
    }
}

// ---- sender of commands (gamecmd.c sender_gate) ----
int wl_ac_selftest_on(void) { return g_selftest; }
int wl_ac_round_host(void) { return lowest_human(world()); }
void wl_ac_ident_note(int sender, int claimed) {
    int was = ac_ident_ok(&g_ident);
    ac_ident_note(&g_ident, sender, claimed);
    if (sender != claimed)
        wl_log("anticheat: content report from slot %d names player %d (slot/player tally %d equal, %d different)",
               sender, claimed, g_ident.match, g_ident.mismatch);
    if (was && !ac_ident_ok(&g_ident))
        wl_log("anticheat: most reports come from another slot than the player they name: sender rules off (numbering differs)");
}
int wl_ac_ident_ok(void) { return ac_ident_ok(&g_ident); }
// A packet the gate refused. Decided from shared data, so every machine logs the same and shows the
// same warning (once per offender and match).
void wl_ac_reject(int sender, int claimed, int mark, const char *why) {
    static int logged;
    if (logged++ < 30)
        wl_log("anticheat: REFUSED %s: packet 0x%02x from player %d naming player %d", why, mark, sender, claimed);
    if (sender < 1 || sender >= AC_MAX_PLAYERS || g_warned[sender]) return;
    g_warned[sender] = 1;
    say("Player %d sent a Wololoader command that is not allowed (%s). It was refused. That player may be running a changed Wololoader.",
        sender, why);
}

int wl_ac_exec(const unsigned char *pkt) {
    void *w = world();
    if (!g_active || !w || w != g_world) return 1;
    if (!ac_packet_ok(pkt)) {
        static int logged;
        if (logged++ < 10) wl_log("anticheat: malformed report from player byte %d dropped", pkt[1]);
        return 1;
    }
    int pid = pkt[1];
    void *p = player_obj(w, pid, NULL);
    if (!p || is_computer(p)) return 1;           // only human players report
    if (pkt[2] == AC_K_CONTENT) {
        if (ac_absorb_content(&g_rep[pid], pkt)) {
            g_rep_have[pid] = 1;
            wl_log("anticheat: content report of player %d: %d mod(s), total %08x", pid, g_rep[pid].n, (unsigned)g_rep[pid].total);
            if (g_selftest && pid == local_pid(w)) {
                // rehearsal self test: player A reports the same as we do, player B has other
                // scripts in its first mod: a 2 to 1 majority, so B is removed (strict). A and B are
                // the first ids that are neither us nor the mode's enemy (removing Last Stand's Horde
                // would end the match).
                int k = 0, enemy = wl_gamemode_enemy_player();
                for (int i = 1; i < AC_MAX_PLAYERS && k < 2; i++)
                    if (i != pid && i != enemy) { if (k++ == 0) g_fake_a = i; else g_fake_b = i; }
                int A = g_fake_a, B = g_fake_b;
                g_rep[A] = g_rep[B] = g_rep[pid];
                if (g_rep[B].n > 0) {
                    g_rep[B].mods[0].g[AC_G_SCRIPTS] ^= 0x5a5a;
                    g_rep[B].total = ac_content_total(g_rep[B].version, g_rep[B].mods, g_rep[B].n);
                }
                g_rep_have[A] = g_rep_have[B] = 1;
            }
            judge_content(g_content_judged);      // after the first verdict, a new report is judged at once
        }
    } else if (pkt[2] == AC_K_ROUND) {
        int round = pkt[4] | (pkt[5] << 8);
        if (pid != lowest_human(w) || round <= g_round) return 1;   // only the script host, rounds go up
        if (g_round >= 0) judge_state(1);         // the last round: whoever did not answer
        if (!g_content_judged) judge_content(1);
        g_round = round;
        g_round_judged = 0;
        memset(g_st, 0, sizeof g_st); memset(g_st_have, 0, sizeof g_st_have);
        static AcModState ms[AC_MAX_MODS];
        static unsigned char pk[8][AC_PKT_MAX];
        int sz[8];
        int n = mod_states(w, ms, AC_MAX_MODS);
        int np = ac_build_state(0, round, game_state_hash(w), ms, n, pk, sz, 8);
        for (int i = 0; i < np; i++) wl_cmd_send_raw(pk[i], sz[i]);
    } else if (pkt[2] == AC_K_STATE) {
        int round = pkt[4] | (pkt[5] << 8);
        if (round != g_round) return 1;
        if (ac_absorb_state(&g_st[pid], pkt)) {
            g_st_have[pid] = 1;
            if (g_selftest && pid == local_pid(w) && round == 2) {
                // rehearsal self test, second round: player B's game state and first mod differ
                int A = g_fake_a, B = g_fake_b;
                g_st[A] = g_st[B] = g_st[pid];
                g_st[B].game ^= 1;
                if (g_st[B].n > 0) g_st[B].mods[0].h ^= 1;
                g_st_have[A] = g_st_have[B] = 1;
            }
            judge_state(0);
        }
    }
    return 1;
}

void wl_ac_frame(void) {
    void *w = world();
    if (!g_active) return;
    if (!w || w != g_world) { g_active = 0; g_strict = 0; return; }   // the match is over
    if (g_chat_n && *(void **)0xaeefb4) {
        for (int i = 0; i < g_chat_n; i++)
            ((ChatAdd_t)0x8037b0)(*(void **)0xaeefb4, NULL, g_chat[i], *(int *)0xaad300, 0, 0, 0);
        g_chat_n = 0;
    }
    // rehearsal self test: what the sender gate does with claims that do not fit the sender (this
    // machine is player `me` and, in the rehearsal, the script host). Packets go through the real
    // queue, so the sender comes out of the network layer's queue like in a real match.
    if (g_selftest && !g_forged_sent && game_ms(w) > 12000) {
        g_forged_sent = 1;
        int me2 = local_pid(w), enemy = wl_gamemode_enemy_player(), np2;
        player_obj(w, 0, &np2);
        unsigned char pk[AC_PKT_MAX];
        int sz[1];
        // 1. a state report in another player's name: refused
        static unsigned char rp[1][AC_PKT_MAX];
        if (ac_build_state(g_fake_a, 99, 0, NULL, 0, rp, sz, 1) == 1) wl_cmd_send_forged(rp[0], sz[0]);
        // 2. a command for a player that does not exist: refused
        memset(pk, 0, sizeof pk); pk[0] = 5; pk[1] = 15; pk[3] = AC_M_RES;
        wl_cmd_send_forged(pk, 8);
        // 3. a round trigger in another player's name: refused
        ac_build_round(g_fake_b, 98, pk);
        wl_cmd_send_forged(pk, 8);
        // 4. an enemy computer's resource from the script host (this machine): allowed
        if (enemy > 0) { memset(pk, 0, sizeof pk); pk[0] = 5; pk[1] = (unsigned char)enemy; pk[3] = AC_M_RES; wl_cmd_send_forged(pk, 8); }
        // 5. our own resource (0 gold added): allowed
        memset(pk, 0, sizeof pk); pk[0] = 5; pk[1] = (unsigned char)me2; pk[3] = AC_M_RES;
        wl_cmd_send_forged(pk, 8);
        // 6. a packet too short for its command: refused
        memset(pk, 0, sizeof pk); pk[0] = 5; pk[1] = (unsigned char)me2; pk[3] = AC_M_RES16;
        wl_cmd_send_forged(pk, 6);
        wl_log("anticheat: self test: 6 packets queued (expect 4 refused: report, missing player, round, short; 2 allowed)");
    }
    // the script host starts a state round every AC_ROUND_MS of game time
    int me = local_pid(w);
    int round = game_ms(w) / AC_ROUND_MS;
    if (round > g_last_round_sent && round < 0xffff && me == lowest_human(w)) {
        unsigned char pk[AC_PKT_MAX];
        int sz = ac_build_round(me, round, pk);
        if (wl_cmd_send_raw(pk, sz) > 0) g_last_round_sent = round;
    }
    // rehearsal self test: what the fog of war says about the first object of every player
    static void *fog_logged;
    if (g_selftest && fog_logged != w && game_ms(w) > 10000) {
        fog_logged = w;
        int np;
        player_obj(w, 0, &np);
        for (int i = 1; i < np && i < AC_MAX_PLAYERS; i++) {
            void *p = player_obj(w, i, NULL);
            char *l = p ? (char *)RDP(p, 0x18) : NULL;
            void **u = l ? (void **)RDP(l, 4) : NULL;
            if (!u || (int)RD32(l, 8) <= 0 || !u[0]) continue;
            float x = *(float *)((char *)u[0] + 0x3c), y = *(float *)((char *)u[0] + 0x40);
            int saved = g_strict;
            g_strict = 1;
            wl_cmd_set_local_ctx(1);
            int hidden = wl_ac_hidden(u[0]);
            wl_cmd_set_local_ctx(0);
            g_strict = saved;
            wl_log("anticheat: fog self test: player %d object at %.1f,%.1f: visible %d, explored %d, hidden from UI handlers %d",
                   i, x, y, wl_ac_tile_visible(me, x, y), wl_ac_tile_explored(me, x, y), hidden);
        }
    }
    // a hot reload (multiplayer: cheats only) changed what runs: tell everyone
    DWORD now = GetTickCount();
    if ((LONG)(now - g_next_watch) >= 0) {
        g_next_watch = now + 1000;
        uint32_t lw = loaded_watch();
        if (lw != g_loaded_seen) {
            g_loaded_seen = lw;
            // a module required for the first time changes nothing (the group compares main.lua and
            // the files); a main.lua (re)load is a hot reload: report again if the total changed
            static AcModSum sums[AC_MAX_MODS];
            uint32_t ver = 0;
            int n = wl_content_mod_sums(sums, AC_MAX_MODS, &ver);
            if (ac_content_total(ver, sums, n) != g_sent_total) {
                wl_log("anticheat: the loaded scripts changed (hot reload): new content report");
                send_content();
            }
        }
    }
}

// ---- fog of war ----
// The game's visibility map (verified in the disassembly 2026-11-30, re/FINDINGS.md "Anti-cheat"):
// row pointers at 0xde1198 indexed by tile y, one DWORD per tile x. Bit `pid` (0..8) = the tile is
// in sight of that player now, bit 16 + pid = explored. RGE_Combat_Object::update 0x5aa8a0 reads it
// for the Gaia capture: 0x5aa9ce `mov eax,[0xde1198+edx*4]` (edx = (int)y), 0x5aa9d5 `mov esi,
// [eax+ecx*4]` (ecx = (int)x), 0x5aa9de `and esi,0x1ff01ff`, then 0x5aaadf..0x5aaae3 `shl eax,cl;
// test eax,ebx` with cl = a human player id: the unit goes to a player who sees it NOW. The map
// view counts "Map Not Fog Tiles" from the same rows (0x83229a).
static DWORD tile_bits(float x, float y, int *ok) {
    void *w = world();
    char *map = w ? (char *)RDP(w, 0x84) : NULL;    // gameapi.c ga_terrain: width [map+8], height [map+0xc]
    *ok = 0;
    if (!map || !(x >= 0 && y >= 0)) return 0;
    int mw = (int)RD32(map, 8), mh = (int)RD32(map, 0xc), tx = (int)x, ty = (int)y;
    if (mw <= 0 || mh <= 0 || mw > 1024 || mh > 1024 || tx >= mw || ty >= mh) return 0;
    DWORD *row = ((DWORD **)0xde1198)[ty];
    if (!row || IsBadReadPtr(row + tx, 4)) return 0;
    *ok = 1;
    return row[tx];
}
int wl_ac_tile_visible(int pid, float x, float y) {
    int ok;
    DWORD b = tile_bits(x, y, &ok);
    if (pid < 0) pid = local_pid(world());
    return ok && pid >= 0 && pid <= 8 ? (int)((b >> pid) & 1) : -1;
}
int wl_ac_tile_explored(int pid, float x, float y) {
    int ok;
    DWORD b = tile_bits(x, y, &ok);
    if (pid < 0) pid = local_pid(world());
    return ok && pid >= 0 && pid <= 8 ? (int)((b >> (16 + pid)) & 1) : -1;
}

// UI handlers (click, building command, map click, group order) run on one machine only and only
// show or decide things for that player; in a strict match they do not see enemy objects that are
// not in the local player's sight now. Events, timers and console commands (the lockstep paths,
// which must see everything so the script host decides the same as everyone would) are not
// filtered, so this never changes what the scripts do on the other machines.
int wl_ac_hidden(void *unit) {
    if (!g_strict || !g_active || !wl_cmd_local_ctx() || !unit) return 0;
    void *w = world();
    void *own = RDP(unit, 0x10);
    if (!w || !own) return 0;
    int me = local_pid(w), opid = (int)RD32(own, 0x1adc);
    if (opid == me || opid <= 0) return 0;          // own objects and Gaia (trees, mines, animals)
    void *mp = player_obj(w, me, NULL);
    if (!mp || !((IsEnemy_t)0x74f320)(mp, opid)) return 0;   // allies: shared view
    int vis = wl_ac_tile_visible(me, *(float *)((char *)unit + 0x3c), *(float *)((char *)unit + 0x40));
    return vis == 0;
}
