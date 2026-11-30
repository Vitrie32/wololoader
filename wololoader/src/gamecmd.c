// Lua game commands: change the game through the game's own command packets, so
// every machine in a multiplayer game executes them on the same turn (no desync).
//
// Who sends: every machine runs the same Lua scripts, so each command must be sent
// by exactly ONE machine, or it would happen once per player. A command for player
// P is sent by P's own machine; a command for a computer player or Gaia is sent by
// the machine of the lowest-numbered human player (the "script host"). Every other
// machine skips it (the Lua call returns false there). In single player the local
// machine sends everything.
//
// Verified in the disassembly (2026-11-15; research re/research/lua_commands.md, whose
// executor quotes were partly wrong and are corrected here):
// - command object = [world+0xc0] (WorldPlayer::create_unit 0x74dd90: mov 0x4(%edi),%ecx = world;
//   mov 0xc0(%ecx),%ecx; call 0x809220).
// - send 0x80ef70 __thiscall(cmd, packet, size, player id), ret 0xc; the packet is allocated
//   with the game calloc 0x8ea479 and owned by the command object afterwards (freed by the
//   next send, 0x80efd1..0x80efe1).
// - executor 0x813460 __thiscall(proc, packet), ret 4: hooked here (8 stolen bytes
//   `55 8b ec a1 b8 ef ae 00` = push ebp; mov ebp,esp; mov 0xaeefb8,%eax). overflow.c uses the
//   same hook through wl_overflow_exec.
// - 0x04 create unit: packet {u8 4, u8 0, i16 type, u8 player, 3 pad, f32 x, f32 y, f32 z},
//   20 bytes (builder 0x809220); executor 0x8161d0 calls player vtable +0x98
//   create_unit(type, x, y, z, 1) WITHOUT checking the type: so we check it before sending
//   (masters array [player+0x14], count int [player+0x10]: 0x740301 cmp 0x10(%ecx),%edx;
//   mov 0x14(%ecx),%eax; mov (%eax,%edx,4)).
// - 0x6a delete: packet {u8 0x6a, 3 pad, i32 unit id, i32 owner player id}, 12 bytes
//   (builder 0x812670); executor 0x8140d0 deletes when [owner+0x1adc] == packet player id and
//   master type >= 70. Player id of a player object: [player+0x1adc].
// - 0x05 resource cheat: packet {u8 5, u8 player, u8 res, u8 pad, f32 amount}, 8 bytes
//   (builder 0x808c40). The game executor 0x80a1b0 ignores it unless cheats are on, so our
//   packets carry WL_MARK in the pad byte and the executor hook runs them itself:
//   add_resource = player vtable +0x64, __thiscall(player, int res, float amount, int 0)
//   (0x80a288..0x80a295). Unmarked 0x05 packets (real cheats) go to the game unchanged.
// - instant research: also a marked 0x05 packet (pad byte WL_MARK_TECH, tech id i16 at +4);
//   the hook calls complete_tech 0x84d300 __thiscall(tech_tree [player+0x1ae8], short tech),
//   ret 4 (call site 0x8bfd8b..0x8bfd95). It checks the id range (0x84d33b) and skips techs
//   already researched (status >= 3, 0x84d3d1).
// - 0x74e020 player is_computer: `cmpl $0x3,0x8(%ecx); sete %al` (the cheat executor lets
//   these players cheat, 0x80a202). Gaia is player 0.
// All players need this Wololoader (marked packets mean nothing to a vanilla game); the lobby
// CRC check already keeps players with different mods/data apart.
#include "wololoader.h"
#include "cmdq.h"
#include "anticheat.h"
#include <stdio.h>

#define RDP(p, o) (*(void **)((char *)(p) + (o)))
#define RD32(p, o) (*(DWORD *)((char *)(p) + (o)))
#define WL_MARK 0x57        /* 'W': add vanilla resource (8-byte packet, res 0..3) */
#define WL_MARK_TECH 0x58   /* 'X': complete tech */
#define WL_MARK_AGE 0x59    /* 'Y': set age */
#define WL_MARK_SPAWN_NC 0x5a  /* 'Z': create a unit that is never captured (see wl_cmd_spawn_neutral) */
#define WL_MARK_RES16 0x5b     /* '[': add int16 resource (12-byte packet: i16 res @+4, f32 amount @+8) */
#define WL_MARK_SETRES16 0x5c  /* '\': set int16 resource (12-byte packet: i16 res @+4, f32 val @+8) */
#define WL_MARK_DEFEAT 0x5d    /* ']': defeat player via RGE_Player::loss_if_game_on (0x750580) */
#define WL_MARK_WIN 0x5e       /* '^': win player via 0x7558a0 (solo) or 0x7558b0 (team) */
#define WL_MARK_REMOVE 0x5f    /* '_': remove an object the game's delete (0x6a) skips (master type < 70) */
#define WL_MARK_ATTR 0x62      /* 'b': change a unit type's attribute for one player (12 bytes, see wl_cmd_attr) */
#define WL_MARK_CONSOLE 0x61   /* 'a': console command for mods: name[32] @+4, i32 arg @+0x24 (40 bytes) */
#define WL_MARK_VANISH 0x60    /* '`': remove any object at once: no dying, no rubble, no sound (see wl_remove_object_now) */
/* AC_MARK 0x63 'c' (acheck.h): multiplayer anti-cheat reports, run by anticheat.c wl_ac_exec */
#define WL_AMOUNT_MAX 1e7f     /* largest resource amount / stat value a script may send (no NaN/inf) */
#define WL_COORD_MAX 1024.0f   /* map coordinates: the largest map is 480 tiles; NaN/inf never reach the game */

typedef void *(__cdecl *Calloc_t)(size_t n, size_t size);
typedef int (__thiscall *Send_t)(void *cmd, BYTE *pkt, int size, int player);
typedef void (__thiscall *Exec_t)(void *proc, BYTE *pkt);
typedef void (__thiscall *AddRes_t)(void *player, int res, float amount, int flag);
// WorldPlayer::new_attribute_num (vtable +0x60, 0x744400, ret 0x8; verified via objdump)
typedef void (__thiscall *SetRes_t)(void *player, int res, float val);
typedef void (__thiscall *CompleteTech_t)(void *tech_tree, short tech);
typedef void *(__thiscall *GetObj_t)(void *world, int id);
// Verified in AoK HD.exe 5.8 disassembly (2026-11-25, re/FINDINGS.md):
// - 0x750580 RGE_Player::loss_if_game_on: __thiscall(player), plain ret
// - 0x7558a0 RGE_Player::win_game_now: __thiscall(player), plain ret
// - 0x7558b0 TRIBE_Player::win_game_now_team: __thiscall(player), plain ret
typedef void (__thiscall *VoidPlayer_t)(void *player);

static Exec_t o_exec;
static int g_win_defeat_ok;
static int g_sent_this_second;
static DWORD g_second;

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
static int is_computer(void *p) { return p && RD32(p, 0x8) == 3; }

static int g_local_ctx;   // set while UI click handlers run: only this machine runs them
static int g_dev_ctx;     // set while DevPanel / console runs a command
extern int wl_is_multiplayer(void);
extern int wl_cheats_enabled(void);
void wl_cmd_set_local_ctx(int on) { g_local_ctx = on; }
void wl_cmd_set_dev_ctx(int on) { g_dev_ctx = on; }
int wl_cmd_local_ctx(void) { return g_local_ctx; }

// Strict mods (anticheat.c): a UI handler (click, building command, map click) runs on ONE machine
// only, at that player's will. Its unit orders and removals stay allowed (Age of Miracles' Plague
// deletes enemy villagers from a button), and so do changes for the clicking player, its allies
// (Last Stand's Scout Network sets a resource of every ally) and Gaia. Refused (-1, logged) in a
// strict match: resources, techs, age, unit stats and new units of an ENEMY player, a defeat of
// anyone but the local player (that one is a resign), and any Win. Commands from the lockstep paths
// (events, timers, console commands) are not affected.
typedef int (__thiscall *IsEnemy_t)(void *player, int id);   // 0x74f320, as gameapi.c ga_is_enemy
static int local_refused(int pid, const char *what) {
    if (!g_local_ctx || !wl_ac_strict()) return 0;
    void *w = world();
    int me = w ? (int)RD32(w, 0x174) : -1;
    void *mp = player_obj(w, me, NULL);
    int refuse;
    if (strcmp(what, "Win") == 0) refuse = 1;
    else if (strcmp(what, "a defeat") == 0) refuse = pid != me;
    else refuse = pid != me && pid != 0 && mp && ((IsEnemy_t)0x74f320)(mp, pid) != 0;
    if (!refuse) return 0;
    static int logged;
    if (logged++ < 20)
        wl_log("strict mods: a UI handler asked for %s of player %d (local player %d): refused, "
               "only the lockstep events may do that in multiplayer", what, pid, me);
    return 1;
}
// 1: this machine sends commands for player `pid`, 0: another machine does.
static int i_send_for(void *w, int pid) {
    int n, me = (int)RD32(w, 0x174);
    if (g_local_ctx) return player_obj(w, pid, NULL) != NULL;
    void *p = player_obj(w, pid, &n);
    if (!p) return 0;
    if (pid == me) return 1;
    if (pid != 0 && !is_computer(p)) return 0;          // another human: their machine sends
    for (int i = 1; i < n; i++) {                       // computer/Gaia: lowest human sends
        void *q = player_obj(w, i, NULL);
        if (q && !is_computer(q)) return i == me;
    }
    return 0;
}

// Common checks; returns the packet buffer (game calloc) or NULL with *why set.
static BYTE *begin(int pid, int size, void **w_out, int *rc) {
    void *w = world();
    *rc = -1;
    if (g_dev_ctx && wl_is_multiplayer() && !wl_cheats_enabled()) return NULL;
    if (!w || !RDP(w, 0xc0) || !player_obj(w, pid, NULL)) return NULL;
    if (!i_send_for(w, pid)) { *rc = 0; return NULL; }
    BYTE *pkt = ((Calloc_t)0x8ea479)(1, (size_t)size);
    if (!pkt) return NULL;
    *w_out = w;
    return pkt;
}
// ---- The command queue: batching and pacing (2026-11-28) ------------------------------------------
//
// Every Lua command waits in one FIFO queue (cmdq.c, pure logic, tested by tools/test_fastq.c) and
// is sent from the game screen's frame (wl_gamecmd_frame; luagame.c also calls it right after the
// game_start event). While they wait, commands that can share a packet are merged:
//  * attack / move orders for many units: ONE packet of the game's own order command with up to 60
//    unit ids, instead of one packet per unit;
//  * unit creates in a row for one player: ONE marked packet with up to 25 units.
// A 1000-unit round is about 40 create packets and a few dozen orders instead of 2000 packets.
//
// Verified in the disassembly of AoK HD.exe 5.8 (2026-11-28; re/FINDINGS.md "Batched Lua commands"):
//  * Order packets (type 0 attack -> executor 0x80c650, type 3 move -> 0x80bdd0): count byte at +8
//    (0x80c65f lea esi,[eax+8]), ids from +0x14 (0x80c65c push 0x14), read by the unit list reader
//    0x80dad0 (__thiscall(proc, player, &count, packet, 0x14), ret 0x10 at 0x80df71).
//  * Maximum 60 ids: 0x7d61e0 (called by both executors with the id list) clamps the count with
//    min(count, 60) (0x7d625e mov [ebp-0x128],0x3c; call 0x451610 = min) and works on a 60-entry
//    stack array; 0x80dad0 copies the ids into a 60-id (0xf0 byte) slot per human player
//    (0x80dbfc imul eax,eax,0xf0; base +0x12c) without a check. For player byte 0 (Gaia and computer
//    players, as the game's own builder writes it) it reads the ids straight from the packet
//    (0x80db3d test eax,eax; je 0x80dc94, "Units defined inside command").
//  * 0x7d61e0 gives up when the FIRST id is not a living object (0x7d6225 push [esi]; call 0x733bf0;
//    test eax,eax; je 0x7d6c93): with one packet per unit that loses one order, with 60 ids it would
//    lose 60. So a batch carries WL_ORDER_MARK in header byte 2 (padding the executors never read;
//    overflow.c uses the same byte for its clones) and exec_batch below first drops the ids that
//    are gone. That runs in the executor, on every machine, on the same game state: the packet all
//    machines pass to the game is the same.
//  * 0x7d61e0 clusters the units of an order into formations unless the owner's formation switch
//    [player+0x1a90] is 0 (0x7d6446 mov eax,[ebp-0x130] (= owner of the first unit, 0x7d623a);
//    0x7d644c cmp dword [eax+0x1a90],0; jne 0x7d6490). Lua batches are run with the switch at 0 and
//    it is restored afterwards (the same thing overflow.c does for its clones, confirmed in game
//    there): every unit gets its own order, like the one-unit packets before.
//  * Create: the game's executor 0x8161d0 (ret 4) reads type i16 +2, player u8 +4, x +8, y +0xc and
//    calls player vtable +0x98 (type, x, y, z, 1) with z = 9.0 when the master's byte +0x70 is 1
//    (0x8161f5 cmp byte [eax+0x70],1; 0x816203 mov [edx+0x10],0x41100000), else the packet's z
//    (ours: 0). exec_batch does exactly that per record, in the order of the Lua calls.
//  * The game frees packets with 0x8ea484 (0x80efd9 call 0x8ea484; it is `jmp 0x8f5610` = CRT free:
//    HeapFree([0xde3028], 0, p)), the partner of the calloc 0x8ea479 the packets come from. The
//    queue uses the same pair, so a merged or dropped packet is given back properly.
//  * After an explicit id list for a HUMAN player the executors' "last commanded units" of that
//    player are our list (0x80dbe8..0x80dc21). The game's order builder sends "same units as last
//    time" (count 0xff) when its own sender cache [cmd+0x28] (count) / +0x2c / +0x30.. matches
//    (0x80ebfc movzx eax,word [esi+0x28]; test ax,ax; jle 0x80ec4d), which would then mean OUR list.
//    So after such a packet the sender cache count is zeroed and the player's next own order
//    carries its ids again (the fix overflow.c uses, confirmed in game there).
//
// Why this stays in sync in multiplayer: nothing here changes the game directly. A command is
// sent by exactly one machine (i_send_for) as a packet; the game gives it a turn and EVERY machine
// runs the same bytes through the same executor code on the same game state (all players run this
// Wololoader version: the lobby checks it). Merging and pacing only decide which bytes that one
// machine sends and when, like a player clicking earlier or later: local timing (GetTickCount)
// never reaches the game state except through the packets.
//
// Pacing: at most CMD_RATE packets a second (real time), now packets of up to 60 units. More wait
// in the queue (WL_CMDQ_CAP packets; beyond that commands are refused and logged).
#define CMD_RATE 100
static WlCmdQ g_cq;
static int g_qdropped;
static void *g_qworld;
static void *q_alloc(size_t size) { return ((Calloc_t)0x8ea479)(1, size); }
static void q_release(void *p) { ((void (__cdecl *)(void *))0x8ea484)(p); }

// sender < 0: the local player (most commands). The move builder 0x8097d0 passes the units' owner
// instead (0x8098c6 mov 0x1adc(%eax)), so wl_cmd_move sends as the owner (Gaia = 0).
static void send_now_as(void *w, BYTE *pkt, int size, int sender) {
    ((Send_t)0x80ef70)(RDP(w, 0xc0), pkt, size, sender >= 0 ? sender : (int)RD32(w, 0x174));
}
static int rate_ok(void) {
    DWORD sec = GetTickCount() / 1000;
    if (sec != g_second) { g_second = sec; g_sent_this_second = 0; }
    return g_sent_this_second < CMD_RATE;
}
// Multiplayer: commands sent in the first moments of a match never execute (seen 2026-11-28 as
// MP host: 25 packets sent at game start were all lost, the same kinds sent 2.7 s later ran one
// turn later; the network turns have not started yet). So in multiplayer packets wait in the queue
// until the game clock [world+0x178] (ms, gameapi.c ga_time) has passed MP_HOLD_MS, and then
// leave at most one every MP_GAP_MS for the next 10 s, so a start-up burst is spread over the turns.
// With batching the burst is small (a start with 300 creates is 12 packets, out in 0.4 s).
#define MP_HOLD_MS 3000
#define MP_GAP_MS 30
static DWORD g_mp_last_send;
static int mp_wait(void *w) {
    if (!wl_is_multiplayer()) return 0;
    int t = (int)RD32(w, 0x178);
    if (t < MP_HOLD_MS) return 1;
    if (t > MP_HOLD_MS + 10000) return 0;            // the start-up burst is out: normal rate (100/s)
    return GetTickCount() - g_mp_last_send < MP_GAP_MS;
}
static int send_cmd_as(void *w, BYTE *pkt, int size, int sender);
static int send_cmd(void *w, BYTE *pkt, int size) { return send_cmd_as(w, pkt, size, -1); }
// Puts a finished packet in the queue (it may be merged into a waiting one). 1 = accepted,
// -1 = the queue is full. Nothing is sent here: the frame does it (wl_gamecmd_frame), so the
// commands of one Lua callback can share packets.
static int send_cmd_as(void *w, BYTE *pkt, int size, int sender) {
    if (!g_cq.alloc) { g_cq.alloc = q_alloc; g_cq.release = q_release; }
    if (g_qworld != w) { wl_cmdq_clear(&g_cq); g_qworld = w; }
    int r = wl_cmdq_push(&g_cq, pkt, size, sender);
    if (r < 0 && g_qdropped++ == 0) wl_log("gamecmd: %d packets waiting, more commands are dropped", WL_CMDQ_CAP);
    return r;
}
// From the game screen's frame (luagame.c): sends waiting commands within the rate.
void wl_gamecmd_frame(void) {
    if (!g_cq.len) return;
    void *w = world();
    if (!w || w != g_qworld || !RDP(w, 0xc0)) { wl_cmdq_clear(&g_cq); g_qworld = NULL; return; }
    WlQItem *it;
    int packets = 0, pushed = g_cq.pushed;
    while ((it = wl_cmdq_front(&g_cq)) != NULL && rate_ok() && !mp_wait(w)) {
        wl_cmdq_finish(it);
        // an explicit unit list for a human player: see "sender cache" above
        int reset_cache = (it->pkt[0] == 0 || it->pkt[0] == 3) && it->pkt[1] != 0;
        g_sent_this_second++;
        g_mp_last_send = GetTickCount();
        send_now_as(w, it->pkt, it->size, it->sender);
        if (reset_cache) *(short *)((BYTE *)RDP(w, 0xc0) + 0x28) = 0;
        wl_cmdq_pop(&g_cq);
        packets++;
    }
    if (!g_cq.len) {
        g_qdropped = 0;
        if (pushed >= 20) {            // a big burst is worth one log line
            static int logged;
            if (logged++ < 40) wl_log("gamecmd: %d commands queued, %d of them merged into shared packets", pushed, g_cq.merged);
        }
        g_cq.pushed = g_cq.merged = 0;
    }
    (void)packets;
}

int wl_cmd_add_resource(int pid, int res, float amount) {
    void *w; int rc;
    if (res < 0 || res > WL_CUSTOM_RES_MAX || !ac_float_ok(amount, WL_AMOUNT_MAX)) return -1;
    if (local_refused(pid, "a resource change")) return -1;
    if (res <= 3) {
        BYTE *pkt = begin(pid, 8, &w, &rc);
        if (!pkt) return rc;
        pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = (BYTE)res; pkt[3] = WL_MARK;
        memcpy(pkt + 4, &amount, 4);
        return send_cmd(w, pkt, 8);
    }
    // Custom / extended resource ids (4..32766): validate against live [player+0x38]
    // and transmit a 12-byte marked 0x05 packet with int16 resource id at +4.
    void *w0 = world();
    void *p = player_obj(w0, pid, NULL);
    if (!p || res >= (int)RD32(p, 0x38)) return -1;
    BYTE *pkt = begin(pid, 12, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_RES16;
    *(short *)(pkt + 4) = (short)res;
    memcpy(pkt + 8, &amount, 4);
    return send_cmd(w, pkt, 12);
}

int wl_cmd_set_resource(int pid, int res, float amount) {
    void *w0 = world();
    void *p = player_obj(w0, pid, NULL);
    if (!p || res < 0 || res > WL_CUSTOM_RES_MAX || res >= (int)RD32(p, 0x38)) return -1;
    if (!ac_float_ok(amount, WL_AMOUNT_MAX) || local_refused(pid, "a resource change")) return -1;
    void *w; int rc;
    BYTE *pkt = begin(pid, 12, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_SETRES16;
    *(short *)(pkt + 4) = (short)res;
    memcpy(pkt + 8, &amount, 4);
    return send_cmd(w, pkt, 12);
}

int wl_cmd_research(int pid, int tech) {
    void *w; int rc;
    if (tech < 0 || tech > 0x7fff || local_refused(pid, "a technology")) return -1;
    BYTE *pkt = begin(pid, 8, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_TECH;
    *(short *)(pkt + 4) = (short)tech;
    return send_cmd(w, pkt, 8);
}

// Set the age (0 Dark .. 3 Imperial). Up: the missing age techs (101 Feudal, 102 Castle,
// 103 Imperial) are completed like Research. Down: the age value (resource 6) is set and the
// age techs above it become researchable again (next one status 1 = can research, the ones after
// it 0), so the player can age up again. Effects of techs already researched (units, buildings,
// bonuses) stay: the game has no way to undo them.
// Tech tree [player+0x1ae8]: entries = [tt], 16 bytes each, status int16 at +4 (complete_tech
// 0x84d3b1..0x84d3ea: shl $4, 0x4(%eax,%edx,1), 3 = researched); count int16 at [tt+4]
// (0x84d33b cmp 0x4(%edi),%bx); research needs status 1 (executor 0x815c81 cmpw $0x1).
int wl_cmd_set_age(int pid, int age) {
    void *w; int rc;
    if (age < 0 || age > 3 || local_refused(pid, "an age change")) return -1;
    BYTE *pkt = begin(pid, 8, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = (BYTE)age; pkt[3] = WL_MARK_AGE;
    return send_cmd(w, pkt, 8);
}

// Defeat player `pid` (1..8) deterministically on every machine via lockstep 0x05 packet.
// Calls RGE_Player::loss_if_game_on (0x750580) in exec_wl.
int wl_cmd_defeat(int pid) {
    void *w; int rc;
    if (!g_win_defeat_ok || pid <= 0 || local_refused(pid, "a defeat")) return -1;
    BYTE *pkt = begin(pid, 8, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_DEFEAT;
    return send_cmd(w, pkt, 8);
}

// Mark player `pid` (1..8) as winner deterministically via lockstep 0x05 packet.
// team == 0: RGE_Player::win_game_now (0x7558a0); team != 0: TRIBE_Player::win_game_now_team (0x7558b0).
int wl_cmd_win(int pid, int team) {
    void *w; int rc;
    if (!g_win_defeat_ok || pid <= 0 || local_refused(pid, "Win")) return -1;
    BYTE *pkt = begin(pid, 8, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = (BYTE)(team ? 1 : 0); pkt[3] = WL_MARK_WIN;
    return send_cmd(w, pkt, 8);
}

static void exec_set_age(void *p, int age) {
    void *tt = RDP(p, 0x1ae8);
    if (!tt) return;
    BYTE *ent = (BYTE *)RDP(tt, 0);
    int count = *(short *)((BYTE *)tt + 4);
    for (int k = 1; k <= 3; k++) {
        int id = 100 + k;
        if (!ent || id >= count) continue;
        short *status = (short *)(ent + id * 16 + 4);
        if (k <= age) {
            if (*status != 3) ((CompleteTech_t)0x84d300)(tt, (short)id);
        } else {
            *status = (short)(k == age + 1 ? 1 : 0);
        }
    }
    float *res = (float *)RDP(p, 0x3c);
    if (res && res[6] != (float)age) {
        AddRes_t add = (AddRes_t)(*(void ***)p)[0x64 / 4];
        add(p, 6, (float)age - res[6], 0);
    }
}

int wl_cmd_spawn(int pid, int type, float x, float y) {
    void *w0 = world();
    void *p = player_obj(w0, pid, NULL);
    if (!p || type < 0 || type >= (int)RD32(p, 0x10)) return -1;
    void **masters = (void **)RDP(p, 0x14);
    if (!masters || !masters[type]) return -1;          // no such unit in this civ's data
    if (local_refused(pid, "new units")) return -1;
    void *w; int rc;
    BYTE *pkt = begin(pid, 20, &w, &rc);
    if (!pkt) return rc;
    float z = 0.0f;
    pkt[0] = 0x04; *(short *)(pkt + 2) = (short)type; pkt[4] = (BYTE)pid;
    memcpy(pkt + 8, &x, 4); memcpy(pkt + 12, &y, 4); memcpy(pkt + 16, &z, 4);
    return send_cmd(w, pkt, 20);
}

int wl_cmd_delete(int unit_id) {
    void *w0 = world();
    void *u = w0 ? ((GetObj_t)0x733bf0)(w0, unit_id) : NULL;
    void *owner = u ? RDP(u, 0x10) : NULL;
    if (!owner) return -1;
    int pid = (int)RD32(owner, 0x1adc);
    void *w; int rc;
    void *m = RDP(u, 0xc);
    if (m && *(BYTE *)((char *)m + 4) < 70) {
        // The game's delete executor 0x8140d0 ignores master types below 70 (0x8140ec cmpb $0x46),
        // e.g. 837 REVEAL (type 20) or flags (10): those go through our marked packet instead.
        BYTE *pk = begin(pid, 12, &w, &rc);
        if (!pk) return rc;
        pk[0] = 0x05; pk[1] = (BYTE)pid; pk[2] = 0; pk[3] = WL_MARK_REMOVE;
        *(int *)(pk + 4) = unit_id;
        return send_cmd(w, pk, 12);
    }
    BYTE *pkt = begin(pid, 12, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x6a;
    *(int *)(pkt + 4) = unit_id;
    *(int *)(pkt + 8) = pid;
    return send_cmd(w, pkt, 12);
}

// Remove an object at once, the way the game removes objects itself when no death is wanted:
// vtable slot 29 (+0x74). Verified in AoK HD.exe 5.8 (2026-11-28, re/FINDINGS.md "Removing objects"):
// RGE_Static_Object 0x8b2c90 (__thiscall(obj), plain ret) logs "Object flagged for deletion",
// releases map/LOS state, sets hp [obj+0x34] = 0 and calls set_object_state (vtable +0x68,
// 0x8b7570) with 7: the object leaves the world on the next update WITHOUT the dying sprite,
// rubble, corpse or sound (states 3..6 are the dying/dead path; the kill slot +0x78 = 0x8b2e10 /
// 0x8c56a0 only sets hp = 0 and so the object dies normally). Overrides: RGE_Action/Combat
// 0x4b03a0 (stops the action list 0x4ad280, then 0x8b2c90); TRIBE_Building 0x8bc370 (finishes
// building bookkeeping, then 0x4b03a0). The game uses this slot itself, e.g. the random map
// generator removing placed objects (0x839690). It does nothing for an object already in state >= 7.
// Must run on every machine at the same point of the game (a command executor, or game start
// before the first update: see wl_gamemode_clear_enemy_start).
void wl_remove_object_now(void *obj) {
    if (!obj || *(unsigned char *)((char *)obj + 0x4c) >= 7) return;
    ((void (__thiscall *)(void *))(*(void ***)obj)[0x74 / 4])(obj);
}

// Lua Unit:Remove(): a marked 0x05 packet {u8 5, u8 owner, u8 0, u8 '`', i32 unit id}, 8 bytes,
// sent by the machine that sends for the owner; every machine removes the object in the same turn.
// Console command for mods (Game.ConsoleCommand): sent by the local player; who may send is
// checked by the caller (script.c: single player, or the multiplayer host with cheats on).
int wl_cmd_console(const char *name, int arg) {
    void *w0 = world();
    if (!w0 || !name || !name[0]) return -1;
    int me = (int)RD32(w0, 0x174);   // local player id: [world+0x174], as i_send_for
    if (me <= 0 || me > 8) return -1;
    void *w; int rc;
    BYTE *pkt = begin(me, 40, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)me; pkt[2] = 0; pkt[3] = WL_MARK_CONSOLE;
    strncpy((char *)pkt + 4, name, 32);
    *(int *)(pkt + 0x24) = arg;
    return send_cmd(w, pkt, 40);
}

// p:ModifyAttribute(type, attr, value, op): {u8 5, u8 player, u8 op (0 set, 1 add, 2 multiply),
// u8 'b', i16 unit type, u16 attribute, f32 value}, 12 bytes; every machine applies it in the same
// turn (exec_wl), like a technology. A mode can change its units' stats for one match only.
int wl_cmd_attr(int pid, int type, int attr, float value, int op) {
    void *w0 = world();
    void *p = player_obj(w0, pid, NULL);
    if (!p || type < 0 || type >= (int)RD32(p, 0x10) || op < 0 || op > 2 || attr < 0 || attr > 0xffff) return -1;
    void **masters = (void **)RDP(p, 0x14);
    if (!masters || !masters[type] || !ac_float_ok(value, WL_AMOUNT_MAX)) return -1;
    if (local_refused(pid, "a unit stat change")) return -1;
    void *w; int rc;
    BYTE *pkt = begin(pid, 12, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = (BYTE)op; pkt[3] = WL_MARK_ATTR;
    *(short *)(pkt + 4) = (short)type;
    *(unsigned short *)(pkt + 6) = (unsigned short)attr;
    memcpy(pkt + 8, &value, 4);
    return send_cmd(w, pkt, 12);
}

int wl_cmd_remove(int unit_id) {
    void *w0 = world();
    void *u = w0 ? ((GetObj_t)0x733bf0)(w0, unit_id) : NULL;
    void *owner = u ? RDP(u, 0x10) : NULL;
    if (!owner) return -1;
    int pid = (int)RD32(owner, 0x1adc);
    void *w; int rc;
    BYTE *pkt = begin(pid, 8, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_VANISH;
    *(int *)(pkt + 4) = unit_id;
    return send_cmd(w, pkt, 8);
}

// Move: the game's own command 3 (builder 0x8097d0, executor 0x80bdd0 via 0x809fe0 case 3):
// {u8 3, u8 player, 2 pad, i32 target id (-1 = none), u8 unit count, 3 pad, f32 x, f32 y,
//  i32 unit ids[count]}, 0x14 + 4 * count bytes. The builder writes player 0 for a computer
// player's units (0x8098a5..: is_computer -> puVar3[1] = 0); the unit list reader 0x80dad0
// then takes the ids from the packet (log "Units defined inside command"), and does the same
// for Gaia (player 0). Human players' units carry their player id (the reader also caches
// them as that player's last commanded units). Sent by the machine that sends for the owner.
int wl_cmd_move(int unit_id, float x, float y) {
    void *w0 = world();
    void *u = w0 ? ((GetObj_t)0x733bf0)(w0, unit_id) : NULL;
    void *owner = u ? RDP(u, 0x10) : NULL;
    if (!owner || x < 0 || y < 0 || x > 1000 || y > 1000) return -1;
    int pid = (int)RD32(owner, 0x1adc);
    void *w; int rc;
    BYTE *pkt = begin(pid, 0x18, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 3;
    pkt[1] = (BYTE)(pid == 0 || is_computer(owner) ? 0 : pid);
    *(int *)(pkt + 4) = -1;
    pkt[8] = 1;
    memcpy(pkt + 0xc, &x, 4);
    memcpy(pkt + 0x10, &y, 4);
    *(int *)(pkt + 0x14) = unit_id;
    return send_cmd_as(w, pkt, 0x18, pid);   // as the owner, like the builder (see send_now_as)
}

// A unit that stays its owner's (Gaia) when players see it. Gaia combat units get
// [unit+0x194] = 1 when they are set up (TRIBE_Combat_Object::setup 0x8c9c20: 0x8c9ced / 0x8c9d09,
// owner [+0x1adc] == 0 and master class [+0x16] not in an exempt list); RGE_Combat_Object::update
// 0x5aa8a0 then gives the unit to the first human player who sees it (0x5aaaa2 cmpb $0x0,0x194;
// 0x5aab57 call *0x50 changes the owner; 0x5aabbe clears the flag). Our marked packet creates the
// unit on every machine in the same turn, exactly like the game's create executor 0x8161d0
// (player vtable +0x98, __thiscall(type, x, y, z, 1), 0x816240), and clears the flag at once.
// Packet {u8 5, u8 player, u8 0, u8 'Z', i16 type, 2 pad, f32 x, f32 y}, 16 bytes.
int wl_cmd_spawn_neutral(int pid, int type, float x, float y) {
    void *w0 = world();
    void *p = player_obj(w0, pid, NULL);
    if (!p || type < 0 || type >= (int)RD32(p, 0x10)) return -1;
    void **masters = (void **)RDP(p, 0x14);
    if (!masters || !masters[type]) return -1;
    if (local_refused(pid, "new units")) return -1;
    void *w; int rc;
    BYTE *pkt = begin(pid, 16, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0x05; pkt[1] = (BYTE)pid; pkt[2] = 0; pkt[3] = WL_MARK_SPAWN_NC;
    *(short *)(pkt + 4) = (short)type;
    memcpy(pkt + 8, &x, 4);
    memcpy(pkt + 12, &y, 4);
    return send_cmd(w, pkt, 16);
}

typedef void (__thiscall *CreateUnit_t)(void *player, int type, float x, float y, float z, int one);
static void exec_spawn_neutral(void *p, int type, float x, float y) {
    if (type < 0 || type >= (int)RD32(p, 0x10)) return;
    void **masters = (void **)RDP(p, 0x14);
    if (!masters || !masters[type]) return;
    wl_spawn_spot(masters[type], x, y, &x, &y);              // a free tile it can stand on (gameapi.c)
    ((CreateUnit_t)(*(void ***)p)[0x98 / 4])(p, type, x, y, 0.0f, 1);
    // The new unit is the newest of that type at that spot: player unit list [player+0x18],
    // array [list+4], count [list+8] (gameapi.c ga_units).
    char *list = (char *)RDP(p, 0x18);
    if (!list) return;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    for (int i = count - 1; i >= 0 && i >= count - 64; i--) {
        char *x0 = (char *)u[i];
        void *m = x0 ? RDP(x0, 0xc) : NULL;
        if (!m || *(short *)((char *)m + 0x10) != type) continue;
        float ux = *(float *)(x0 + 0x3c), uy = *(float *)(x0 + 0x40);
        if (ux - x > 2 || x - ux > 2 || uy - y > 2 || y - uy > 2) continue;
        if (x0[0x194]) { x0[0x194] = 0; wl_log("gamecmd: unit %d (type %d) will not be captured", (int)RD32(x0, 8), type); }
        break;
    }
}

// Attack ("order"): the game's command 0, same layout as move (builder 0x809900: 0x80999e movb $0x0,
// target id = [target+8] at +4 (0x80998d..0x809998), count +8, x +0xc, y +0x10, ids +0x14; executor
// 0x809fe0 case 0 -> 0x80c650). x/y = the target's position. Sent as the owner like move.
int wl_cmd_attack(int unit_id, int target_id) {
    void *w0 = world();
    void *u = w0 ? ((GetObj_t)0x733bf0)(w0, unit_id) : NULL;
    void *t = w0 ? ((GetObj_t)0x733bf0)(w0, target_id) : NULL;
    void *owner = u ? RDP(u, 0x10) : NULL;
    if (!owner || !t) return -1;
    int pid = (int)RD32(owner, 0x1adc);
    float x = *(float *)((char *)t + 0x3c), y = *(float *)((char *)t + 0x40);
    void *w; int rc;
    BYTE *pkt = begin(pid, 0x18, &w, &rc);
    if (!pkt) return rc;
    pkt[0] = 0;
    pkt[1] = (BYTE)(pid == 0 || is_computer(owner) ? 0 : pid);
    *(int *)(pkt + 4) = target_id;
    pkt[8] = 1;
    memcpy(pkt + 0xc, &x, 4);
    memcpy(pkt + 0x10, &y, 4);
    *(int *)(pkt + 0x14) = unit_id;
    return send_cmd_as(w, pkt, 0x18, pid);
}

// ---- Checks of incoming Wololoader packets (2026-11-30, Strict mods) -----------------------------
// exec_wl runs on EVERY machine for every marked packet, whoever sent it. A packet made by hand
// (or by a changed Wololoader) must not crash the game or bend the rules, so before it runs:
//  * values: finite floats within WL_AMOUNT_MAX, vanilla resources 0..3, age 0..3, tech ids >= 0,
//    attribute op 0..2, console names printable, win/defeat only for players 1..8;
//  * console commands (Game.ConsoleCommand) only when the match has cheats on (or in the rehearsal,
//    which is single player): the sending side already allows them only to the host with cheats on
//    (script.c api_raw_con_send), and the cheats setting is the same on every machine, so every
//    machine drops the same packets;
//  * at most AC_PKT_PER_SEC marked packets per player byte and game second: a flood is dropped.
//    A machine sends at most CMD_RATE (100) packets per real second, which at the slowest game
//    speed is 200 per game second.
// Every decision reads only the packet and the game state, so all machines decide alike.
// Who sent a packet is checked in sender_gate (below), from the sender the network layer recorded.
// See MODDING.md "Strict mods" for what that leaves open.
#define AC_PKT_PER_SEC 400
static int g_rate_sec = -1, g_rate_n[16];
static int packet_valid(const BYTE *pkt, void *p) {
    const char *why = NULL;
    float f;
    void *w = world();
    int sec = w ? (int)(RD32(w, 0x178) / 1000) : 0;
    if (sec != g_rate_sec) { g_rate_sec = sec; memset(g_rate_n, 0, sizeof g_rate_n); }
    if (++g_rate_n[pkt[1] & 15] > AC_PKT_PER_SEC) why = "too many packets this second";
    else switch (pkt[3]) {
    case WL_MARK:
        memcpy(&f, pkt + 4, 4);
        if (pkt[2] > 3 || !ac_float_ok(f, WL_AMOUNT_MAX)) why = "bad resource amount";
        break;
    case WL_MARK_RES16: case WL_MARK_SETRES16:
        memcpy(&f, pkt + 8, 4);
        if (*(short *)(pkt + 4) < 0 || !ac_float_ok(f, WL_AMOUNT_MAX)) why = "bad resource amount";
        break;
    case WL_MARK_TECH:
        if (*(short *)(pkt + 4) < 0) why = "bad tech id";
        break;
    case WL_MARK_AGE:
        if (pkt[2] > 3) why = "bad age";
        break;
    case WL_MARK_ATTR:
        memcpy(&f, pkt + 8, 4);
        if (pkt[2] > 2 || !ac_float_ok(f, WL_AMOUNT_MAX)) why = "bad attribute value";
        break;
    case WL_MARK_SPAWN_NC: {
        float y;
        memcpy(&f, pkt + 8, 4); memcpy(&y, pkt + 12, 4);
        if (!ac_float_ok(f, WL_COORD_MAX) || !ac_float_ok(y, WL_COORD_MAX)) why = "bad position";
        break;
    }
    case WL_MARK_WIN: case WL_MARK_DEFEAT:
        if (pkt[1] < 1 || pkt[1] > 8) why = "bad player";
        break;
    case WL_MARK_CONSOLE:
        if (!ac_console_name_ok(pkt + 4)) why = "bad console command name";
        else if (wl_is_multiplayer() && !wl_mp_rehearsal() && !wl_cheats_enabled())
            why = "console command in a multiplayer match without cheats";
        break;
    }
    (void)p;
    if (!why) return 1;
    static int logged;
    if (logged++ < 30) wl_log("gamecmd: packet mark 0x%02x for player %d dropped: %s", pkt[3], pkt[1], why);
    return 0;
}

// Runs on EVERY machine when the turn executes the packet.
static int exec_wl(BYTE *pkt) {
    if (pkt[0] == 0x05 && pkt[3] == AC_MARK) { wl_ac_exec(pkt); return 1; }
    if (pkt[0] != 0x05 || (pkt[3] != WL_MARK && pkt[3] != WL_MARK_TECH && pkt[3] != WL_MARK_AGE &&
                           pkt[3] != WL_MARK_SPAWN_NC && pkt[3] != WL_MARK_RES16 && pkt[3] != WL_MARK_SETRES16 &&
                           pkt[3] != WL_MARK_DEFEAT && pkt[3] != WL_MARK_WIN && pkt[3] != WL_MARK_REMOVE &&
                           pkt[3] != WL_MARK_VANISH && pkt[3] != WL_MARK_CONSOLE && pkt[3] != WL_MARK_ATTR))
        return 0;
    void *p = player_obj(world(), pkt[1], NULL);
    if (!p) return 1;
    if (!packet_valid(pkt, p)) return 1;              // a forged or broken packet: dropped (logged)
    if (pkt[3] == WL_MARK) {
        float amount;
        memcpy(&amount, pkt + 4, 4);
        AddRes_t add = (AddRes_t)(*(void ***)p)[0x64 / 4];
        add(p, pkt[2], amount, 0);
    } else if (pkt[3] == WL_MARK_RES16) {
        short res = *(short *)(pkt + 4);
        int count = (int)RD32(p, 0x38);
        if (res >= 0 && res < count) {
            float amount;
            memcpy(&amount, pkt + 8, 4);
            AddRes_t add = (AddRes_t)(*(void ***)p)[0x64 / 4];
            add(p, (int)res, amount, 0);
        }
    } else if (pkt[3] == WL_MARK_SETRES16) {
        short res = *(short *)(pkt + 4);
        int count = (int)RD32(p, 0x38);
        if (res >= 0 && res < count) {
            float val;
            memcpy(&val, pkt + 8, 4);
            if (res >= WL_CUSTOM_RES_FIRST) {
                const WlResourceDef *def = wl_resource_by_id(res);
                if (def && def->max > 0.0f && val > def->max) val = def->max;
            }
            SetRes_t set = (SetRes_t)(*(void ***)p)[0x60 / 4];
            set(p, (int)res, val);
        }
    } else if (pkt[3] == WL_MARK_SPAWN_NC) {
        float x, y;
        memcpy(&x, pkt + 8, 4);
        memcpy(&y, pkt + 12, 4);
        exec_spawn_neutral(p, *(short *)(pkt + 4), x, y);
    } else if (pkt[3] == WL_MARK_REMOVE) {
        // vtable slot 30 (+0x78) of every object class: RGE_Static_Object (vtable 0x9eab30) and
        // RGE_Animated_Object (0x9e7328) both point to 0x8b2e10 (plain ret, __thiscall(obj)): it
        // releases the object's map/LOS state (0x755540 / 0x8b7670) and sets hp [obj+0x34] = 0, so
        // the object goes. TRIBE_Combat's delete slot 0x8c47b0 ends in the same jmp [vtable+0x78].
        void *o = ((GetObj_t)0x733bf0)(world(), *(int *)(pkt + 4));
        void *own = o ? RDP(o, 0x10) : NULL;
        void *m = o ? RDP(o, 0xc) : NULL;
        if (own && m && (int)RD32(own, 0x1adc) == pkt[1] && *(BYTE *)((char *)m + 4) < 70)
            ((void (__thiscall *)(void *))(*(void ***)o)[0x78 / 4])(o);
    } else if (pkt[3] == WL_MARK_CONSOLE) {
        // A mod's console command (Game.ConsoleCommand): run its handlers on every machine in
        // this turn, so a command that changes the mode's state keeps everyone in sync.
        char name[33];
        memcpy(name, pkt + 4, 32);
        name[32] = 0;
        wl_script_console_command(name, *(int *)(pkt + 0x24), pkt[1]);
    } else if (pkt[3] == WL_MARK_VANISH) {
        // Unit:Remove(): only the owner's object (same check as the game's delete executor 0x8140d0)
        void *o = ((GetObj_t)0x733bf0)(world(), *(int *)(pkt + 4));
        void *own = o ? RDP(o, 0x10) : NULL;
        if (own && (int)RD32(own, 0x1adc) == pkt[1]) wl_remove_object_now(o);
    } else if (pkt[3] == WL_MARK_ATTR) {
        // A unit type's attribute for this player, the way a technology's effect changes it: the
        // player's master of that type ([[player+0x14]+type*4]) gets vtable slot 2 / 3 / 4
        // (+8 set, +0xc add, +0x10 multiply), __thiscall(master, float value, uint attr), ret 8.
        // RGE_Master_Combat_Object vtable 0x9e7b50: 0x890850 / 0x8909b0 / 0x890bb0 (attr 12 = max
        // range at +0x154, 1 = line of sight via the base 0x88de10 ... -> +0x2c); RTTI-checked,
        // re/FINDINGS.md "Unit attributes". Units read their master, so existing units change too.
        int type = *(short *)(pkt + 4), op = pkt[2];
        void **masters = (void **)RDP(p, 0x14);
        if (op <= 2 && type >= 0 && type < (int)RD32(p, 0x10) && masters && masters[type]) {
            float val;
            memcpy(&val, pkt + 8, 4);
            typedef void (__thiscall *Attr_t)(void *master, float value, unsigned attr);
            ((Attr_t)(*(void ***)masters[type])[2 + op])(masters[type], val, (unsigned)*(unsigned short *)(pkt + 6));
        }
    } else if (pkt[3] == WL_MARK_AGE) {
        exec_set_age(p, pkt[2]);
    } else if (pkt[3] == WL_MARK_DEFEAT) {
        if (g_win_defeat_ok && pkt[1] > 0) {
            extern int g_wl_in_defeat_flag;
            g_wl_in_defeat_flag = 1;
            ((VoidPlayer_t)0x750580)(p);
            g_wl_in_defeat_flag = 0;
        }
    } else if (pkt[3] == WL_MARK_WIN) {
        if (g_win_defeat_ok && pkt[1] > 0) {
            if (pkt[2]) ((VoidPlayer_t)0x7558b0)(p);
            else ((VoidPlayer_t)0x7558a0)(p);
        }
    } else {
        void *tt = RDP(p, 0x1ae8);
        if (tt) ((CompleteTech_t)0x84d300)(tt, *(short *)(pkt + 4));
    }
    return 1;
}

// ---- Batched Lua commands, executor side (runs on EVERY machine; layouts in cmdq.h, evidence at
// the command queue above) ----
static void run_game_exec(void *proc, BYTE *pkt) {
    if (wl_overflow_exec((void *)o_exec, proc, pkt)) return;
    o_exec(proc, pkt);
}
// An id the order can still use: a living object with an owner (what 0x7d61e0 asks of the first id).
static int order_alive(int id, void *w) {
    void *u = ((GetObj_t)0x733bf0)(w, id);
    return u && RDP(u, 0x10);
}
static int exec_batch(void *proc, BYTE *pkt) {
    if ((pkt[0] == 0x00 || pkt[0] == 0x03) && pkt[2] == WL_ORDER_MARK) {
        void *w = world();
        if (!w) return 1;
        int n = wl_order_compact(pkt, order_alive, w);     // ids of units that are gone: dropped
        if (n < 0) return 0;                               // not our layout: the game's business
        if (n == 0) return 1;                              // nobody left to order
        void *u = ((GetObj_t)0x733bf0)(w, *(int *)(pkt + WL_ORDER_HDR));
        BYTE *owner = (BYTE *)RDP(u, 0x10);
        int saved = *(int *)(owner + 0x1a90);              // formation switch: every unit on its own
        *(int *)(owner + 0x1a90) = 0;
        run_game_exec(proc, pkt);
        *(int *)(owner + 0x1a90) = saved;
        return 1;
    }
    if (pkt[0] == 0x05 && pkt[3] == WL_SPAWN_MARK) {
        void *p = player_obj(world(), pkt[1], NULL);
        int n = wl_spawn_count(pkt);
        if (!p) return 1;
        // No creation sound per unit: a new object plays its master's sound [master+0x44] through
        // RGE_Sound::play 0x604790 from 0x8b876e (object init 0x8b8580) when the owner is the local
        // player, so 30 units made at once were 30 sounds on top of each other. RGE_Sound::play
        // returns at once while the counter [0xaf2740] is above 0 (0x6047be `cmp [0xaf2740],0;
        // ja 0x6049e4`); the game raises and lowers it itself around its own bulk work (inc/dec
        // pairs at 0x67c574/0x67c7ce, 0x72f39f/0x72f79d, 0x732bfa/0x733814, 0x88bae3/0x88bb32).
        // Sound only: nothing of the game state depends on it (re/FINDINGS.md "Creation sound").
        // The mod plays one cue of its own if it wants one.
        (*(volatile int *)0xaf2740)++;
        for (int i = 0; i < n; i++) {
            int type; float x, y;
            wl_spawn_get(pkt, i, &type, &x, &y);
            if (!ac_float_ok(x, WL_COORD_MAX) || !ac_float_ok(y, WL_COORD_MAX)) continue;   // forged record
            if (pkt[2] & 1) { exec_spawn_neutral(p, type, x, y); continue; }
            if (type < 0 || type >= (int)RD32(p, 0x10)) continue;
            void **masters = (void **)RDP(p, 0x14);
            if (!masters || !masters[type]) continue;
            // as the game's create executor 0x8161d0: z = 9.0 for masters with byte +0x70 == 1
            float z = *(BYTE *)((char *)masters[type] + 0x70) == 1 ? 9.0f : 0.0f;
            wl_spawn_spot(masters[type], x, y, &x, &y);      // a free tile it can stand on (gameapi.c)
            ((CreateUnit_t)(*(void ***)p)[0x98 / 4])(p, type, x, y, z, 1);
        }
        (*(volatile int *)0xaf2740)--;
        return 1;
    }
    return 0;
}

// ---- Who sent it (2026-11-30, re/FINDINGS.md "Anti-cheat: sender of a command") ----------------------
// The command executor gets only the packet bytes. The loop that feeds it (0x80d9d0) asks the
// CommHandler for the next command (0x583760, __thiscall(comm), plain ret, returns the data
// pointer) and calls the executor with it at once. The comm handler's queue (comm + 0xf0) keeps for
// every command the player slot of the PEER it came from (entry + 0x10, 1-based, set from the
// connection by the PLAYERCOMMAND handler 0x5849a0, not from the packet; our own commands carry our
// slot, 0x57e300) next to the data pointer (+0xc) and its length (+0x14). So the hook below lets the
// original pick the command, then looks for the consumed entry that owns that data pointer and
// remembers {data, sender, size}; exec_hook compares its packet pointer with it. A packet that did
// not come out of this queue (recorded games, clones of overflow.c) has no entry: sender unknown,
// nothing is judged.
// Deterministic: every machine sees the command arrive from the same peer, so every machine reads the
// same sender, claims the same game state (host, diplomacy: lockstep state) and refuses the same
// packets (acheck.c ac_sender_verdict is pure). A peer that sends different bytes to different
// machines desyncs the match with or without this check.
_Static_assert(WL_MARK == AC_M_RES && WL_MARK_TECH == AC_M_TECH && WL_MARK_AGE == AC_M_AGE &&
               WL_MARK_SPAWN_NC == AC_M_SPAWN_NC && WL_MARK_RES16 == AC_M_RES16 && WL_MARK_SETRES16 == AC_M_SETRES16 &&
               WL_MARK_DEFEAT == AC_M_DEFEAT && WL_MARK_WIN == AC_M_WIN && WL_MARK_REMOVE == AC_M_REMOVE &&
               WL_MARK_VANISH == AC_M_VANISH && WL_MARK_CONSOLE == AC_M_CONSOLE && WL_MARK_ATTR == AC_M_ATTR &&
               WL_SPAWN_MARK == AC_M_SPAWN, "acheck.h marks must match gamecmd.c / cmdq.h");
typedef void *(__thiscall *NextCmd_t)(void *comm);
static NextCmd_t o_next;
static const BYTE *g_cur_data;
static int g_cur_sender = -1, g_cur_size;
static int g_gate_ok_logged;

static void *__fastcall next_hook(void *comm, void *edx) {
    (void)edx;
    void *d = o_next(comm);
    g_cur_data = d; g_cur_sender = -1; g_cur_size = 0;
    if (!d || !comm) return d;
    char *q = (char *)comm + 0xf0;                       // CommandQueue (0x5ab180 / 0x5ab5d0 / 0x5ab240)
    int last = (int)RD32(q, 4);                          // highest entry index (0x5ab5d6: loops 0..[q+4])
    char *ents = (char *)RDP(q, 0x10c);                  // entries of 0x24 bytes
    if (!ents || last < 0 || last > 100000 || IsBadReadPtr(ents, ((size_t)last + 1) * 0x24)) return d;
    for (int i = 0; i <= last; i++) {
        char *e = ents + (size_t)i * 0x24;
        // consumed by 0x5ab240 (+0x1c = 1), same data pointer, not freed (0x5ab080 zeroes +0xc/+0x14)
        if (RDP(e, 0xc) == d && RD32(e, 0x14) != 0 && RD32(e, 0x1c) == 1) {
            g_cur_sender = (int)RD32(e, 0x10);
            g_cur_size = (int)RD32(e, 0x14);
            break;
        }
    }
    return d;
}

// Script host: the lowest player that is not a computer (the same rule as i_send_for).
static int script_host(void *w) {
    int n;
    player_obj(w, 0, &n);
    for (int i = 1; i < n; i++) {
        void *q = player_obj(w, i, NULL);
        if (q && !is_computer(q)) return i;
    }
    return -1;
}
extern int wl_cheats_enabled(void);
// 1 = run the packet, 0 = refuse it (logged, and one chat warning per offender: anticheat.c).
static int sender_gate(const BYTE *pkt) {
    if (pkt != g_cur_data) return 1;
    int sender = g_cur_sender, size = g_cur_size;
    AcCmdInfo ci = ac_cmd_info(pkt, size);
    if (ci.cls == AC_CL_NONE) return 1;
    const char *why = NULL;
    void *w = world();
    if (size && size < ci.min_size) why = "packet shorter than its command";
    else if (w && wl_is_multiplayer() && sender >= 1 && sender < AC_MAX_PLAYERS) {
        if (ci.cls == AC_CL_REPORT && pkt[2] == AC_K_CONTENT) wl_ac_ident_note(sender, ci.claimed);
        int enforce = wl_ac_ident_ok();
        if ((ci.cls == AC_CL_CHANGE || ci.cls == AC_CL_OWNER) && !wl_ac_strict()) enforce = 0;   // cheats on / setting off: warnings only
        if (enforce) {
            AcSenderQ q;
            memset(&q, 0, sizeof q);
            q.cls = ci.cls; q.sender = sender; q.claimed = ci.claimed;
            q.host = script_host(w);
            q.round_host = wl_ac_round_host();
            void *cp = player_obj(w, ci.claimed, NULL), *sp = player_obj(w, sender, NULL);
            q.claimed_exists = cp != NULL;
            q.claimed_human = ci.claimed > 0 && cp && !is_computer(cp);
            q.claimed_enemy = (ci.claimed > 0 && ci.claimed != sender && sp && cp) ? ((IsEnemy_t)0x74f320)(sp, ci.claimed) != 0 : 0;
            if (!sp && (ci.cls == AC_CL_CHANGE || ci.cls == AC_CL_OWNER)) why = "the sender is not a player of this match";
            else why = ac_sender_verdict(&q);
            if (!why && wl_ac_selftest_on() && g_gate_ok_logged++ < 12)
                wl_log("sender gate: mark 0x%02x for player %d from player %d (script host %d): allowed", pkt[0] == 5 ? pkt[3] : pkt[0], ci.claimed, sender, q.host);
        }
    }
    if (!why) return 1;
    wl_ac_reject(sender, ci.claimed, pkt[0] == 5 ? pkt[3] : pkt[0], why);
    return 0;
}

static void __fastcall exec_hook(void *proc, void *edx, BYTE *pkt) {
    (void)edx;
    if (pkt && !sender_gate(pkt)) return;   // forged sender or too short: dropped on every machine alike
    // A game mode's enemy computer (Last Stand's Horde) must not resign: the resign command is
    // type 0x0b ("RGE_COMMAND_RESIGN", registered at 0x805785 push 0xb; dispatcher 0x809fe0
    // case 0xb -> 0x80a052), player id at +1 (describe function 0x808720 reads +1 pId, +2 commId,
    // +3 dropped). Dropped here, on every machine alike, while the match runs (the computer AI
    // resigned when it owned nothing, and the match ended in a victory, 2026-11-28).
    if (pkt && pkt[0] == 0x0b && pkt[1] && pkt[1] == wl_gamemode_enemy_player() && !pkt[3]) {
        static int logged;
        if (logged++ < 3) wl_log("gamecmd: enemy player %d tried to resign, ignored", pkt[1]);
        return;
    }
    if (pkt && pkt[0] == 0x04) {
        // The game's create command (Lua p:CreateUnit alone in its moment, gamecmd.c wl_cmd_spawn;
        // the cheat units too): layout type int16 +2, player +4, x/y/z floats +8/+0xc/+0x10, run by
        // 0x8161d0 (re/FINDINGS.md "Batched Lua commands"). The unit goes to a free tile it can
        // stand on (wl_spawn_spot), decided here on every machine in the same turn.
        void *pl = player_obj(world(), pkt[4], NULL);
        int type = *(short *)(pkt + 2);
        void **masters = pl ? (void **)RDP(pl, 0x14) : NULL;
        if (masters && type >= 0 && type < (int)RD32(pl, 0x10) && masters[type])
            wl_spawn_spot(masters[type], *(float *)(pkt + 8), *(float *)(pkt + 0xc), (float *)(pkt + 8), (float *)(pkt + 0xc));
    }
    if (pkt && exec_batch(proc, pkt)) return;   // Lua batches (orders for many units, creates)
    if (pkt && exec_wl(pkt)) return;
    if (wl_overflow_exec((void *)o_exec, proc, pkt)) return;
    o_exec(proc, pkt);
}

void wl_install_gamecmd(void) {
    static const BYTE b_exec[] = { 0x55, 0x8b, 0xec, 0xa1, 0xb8, 0xef, 0xae, 0x00 };
    static const BYTE b_loss[] = { 0x80, 0x79, 0x35, 0x00, 0x75, 0x07, 0x8b, 0x01, 0x6a, 0x02, 0xff, 0x50, 0x04, 0xc3 };
    static const BYTE b_win[]  = { 0x80, 0x79, 0x35, 0x00, 0x75, 0x07, 0x8b, 0x01, 0x6a, 0x01, 0xff, 0x50, 0x04, 0xc3 };
    static const BYTE b_wint[] = { 0x55, 0x8b, 0xec, 0x51, 0x53, 0x56, 0x57, 0x8b, 0xd9, 0xe8, 0xe2, 0xff, 0xff, 0xff };
    if (memcmp((const void *)0x813460, b_exec, sizeof b_exec) != 0) {
        wl_log("gamecmd: unexpected bytes at 0x813460, game commands off");
        return;
    }
    g_win_defeat_ok = (memcmp((const void *)0x750580, b_loss, sizeof b_loss) == 0 &&
                       memcmp((const void *)0x7558a0, b_win,  sizeof b_win)  == 0 &&
                       memcmp((const void *)0x7558b0, b_wint, sizeof b_wint) == 0);
    if (!g_win_defeat_ok) wl_log("gamecmd: unexpected bytes at 0x750580/0x7558a0/0x7558b0, Win/Defeat off");
    o_exec = (Exec_t)wl_hook(0x813460, exec_hook, 8);
    // Next-command getter 0x583760 (sender of a command, see sender_gate). Prologue push ebp; mov ebp,esp;
    // push -1; push 0x92c7d0 (SEH); the first 5 bytes are whole instructions without relative operands.
    static const BYTE b_next[] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0xd0, 0xc7, 0x92, 0x00 };
    // OPT-IN until it has run in a real two-machine match (only the single-player/rehearsal path is
    // tested): the hook is installed only when <game>\\wololoader\\sender_gate.txt exists. Without
    // it g_cur_data stays NULL, sender_gate lets everything through and the build behaves as before.
    char gate_flag[MAX_PATH];
    snprintf(gate_flag, sizeof gate_flag, "%s\\sender_gate.txt", g_wl.root);
    int gate_on = GetFileAttributesA(gate_flag) != INVALID_FILE_ATTRIBUTES;
    if (!gate_on) wl_log("gamecmd: sender gate off (create wololoader\\sender_gate.txt to try it)");
    else if (memcmp((const void *)0x583760, b_next, sizeof b_next) == 0)
        o_next = (NextCmd_t)wl_hook(0x583760, next_hook, 5);
    else wl_log("gamecmd: unexpected bytes at 0x583760, sender of commands unknown (sender checks off)");
    wl_log("gamecmd: next-command hook (command sender) %s", o_next ? "installed" : "off");
    wl_log("gamecmd: command executor hook %s (win/defeat %s)",
           o_exec ? "installed" : "FAILED", g_win_defeat_ok ? "ok" : "off");
}

int g_wl_in_defeat_flag;
int wl_gamecmd_in_defeat(void) { return g_wl_in_defeat_flag; }


// ---- for anticheat.c ----
// Queue a finished marked packet (AC_MARK reports) as the local player; it leaves with the other
// Lua commands (pacing, the 3 s multiplayer hold). 1 = queued.
int wl_cmd_send_raw(const unsigned char *data, int size) {
    void *w = world();
    if (!w || !RDP(w, 0xc0) || size <= 0 || size > 260) return -1;
    int me = (int)RD32(w, 0x174);
    if (!player_obj(w, me, NULL)) return -1;
    BYTE *pkt = ((Calloc_t)0x8ea479)(1, (size_t)size);
    if (!pkt) return -1;
    memcpy(pkt, data, (size_t)size);
    pkt[1] = (BYTE)me;
    return send_cmd(w, pkt, size);
}
// Rehearsal self test only (anticheat.c): queue a packet WITHOUT setting the player byte to the local
// player, to see the sender gate refuse a forged claim. 1 = queued.
int wl_cmd_send_forged(const unsigned char *data, int size) {
    void *w = world();
    if (!w || !RDP(w, 0xc0) || size <= 0 || size > 260) return -1;
    BYTE *pkt = ((Calloc_t)0x8ea479)(1, (size_t)size);
    if (!pkt) return -1;
    memcpy(pkt, data, (size_t)size);
    return send_cmd(w, pkt, size);
}
// Executor context only (every machine, the same turn): defeat a player the way WL_MARK_DEFEAT does
// (RGE_Player::loss_if_game_on 0x750580, verified bytes in wl_install_gamecmd).
void wl_exec_defeat_now(int pid) {
    void *p = player_obj(world(), pid, NULL);
    if (!p || !g_win_defeat_ok || pid <= 0) return;
    g_wl_in_defeat_flag = 1;
    ((VoidPlayer_t)0x750580)(p);
    g_wl_in_defeat_flag = 0;
}
