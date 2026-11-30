// Anti-cheat core for multiplayer (pure logic: no Windows, no game memory, tested natively by
// tools/test_acheck.c). The game side is anticheat.c; the packets travel through gamecmd.c.
//
// What is compared:
//  * content: per enabled mod five hashes ("file groups"): data (mod.json meaning, civs/), scripts
//    (scripts/**), files (every other file of the mod), settings (effective values) and loaded
//    (the Lua sources this machine actually ran). Sent by every player at match start and after a
//    hot reload as lockstep packets (kind AC_K_CONTENT), so every machine sees every report in the
//    same turn and comes to the same verdict.
//  * state: every AC_ROUND_MS of game time the script host sends a trigger (AC_K_ROUND); on that
//    turn every machine hashes the game state (resources, object counts) and per mod its code,
//    settings and its custom resources, and sends the result (AC_K_STATE).
// Verdicts are made on every machine from the same packets, so they are deterministic.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define AC_MARK      0x63        // 'c': header byte 3 of a marked 0x05 packet (gamecmd.c)
#define AC_K_CONTENT 1
#define AC_K_STATE   2
#define AC_K_ROUND   3
#define AC_PKT_MAX   260         // no packet is larger (the game's own 60-unit order)
#define AC_MAX_MODS  64
#define AC_MAX_PLAYERS 9         // player ids 0..8 (0 = Gaia never reports)
#define AC_ROUND_MS  30000       // game time between state checks

enum { AC_G_DATA, AC_G_SCRIPTS, AC_G_FILES, AC_G_SETTINGS, AC_G_LOADED, AC_GROUPS };
#define AC_F_STRICT 1            // flags byte of a content report: sender has Strict mods on
#define AC_F_CHEATS 2            // sender's game has cheats on

typedef struct { uint32_t id; uint32_t g[AC_GROUPS]; } AcModSum;
typedef struct { uint32_t id; uint32_t h; } AcModState;

typedef struct {
    int got;                     // 1 = all parts arrived
    int parts_seen;              // bit per part
    int nparts;
    uint32_t version, total;
    int flags;
    int n;
    AcModSum mods[AC_MAX_MODS];
} AcContent;

typedef struct {
    int got;
    int parts_seen, nparts;
    int round;
    uint32_t game;
    int n;
    AcModState mods[AC_MAX_MODS];
} AcState;

uint32_t ac_hash32(uint32_t h, const void *data, size_t len);     // FNV-1a, h = 0 starts fresh
uint32_t ac_hash_str(uint32_t h, const char *s);
uint32_t ac_mod_id(const char *mod_id);                           // case-insensitive id hash
uint32_t ac_content_total(uint32_t version, const AcModSum *m, int n);

// Packets. All start {u8 5, u8 player, u8 kind, u8 AC_MARK}. Builders return the number of
// packets written to out[i] (sizes[i] bytes each), at most max.
//  content: +4 u8 flags, +5 u8 n total, +6 u8 part, +7 u8 parts, +8 u32 total, +12 u32 version,
//           +16 count = min(10, rest) records of 24 bytes {u32 id, u32 g[5]}
//  state:   +4 u16 round, +6 u8 part, +7 u8 parts, +8 u32 game, +12 u8 n total, +13 u8 count,
//           +14 2 pad, +16 count (<= 30) records {u32 id, u32 h}
//  round:   +4 u16 round, 8 bytes
#define AC_CONTENT_PER_PKT 10
#define AC_STATE_PER_PKT   30
int ac_build_content(int pid, int flags, uint32_t version, const AcModSum *m, int n,
                     uint8_t out[][AC_PKT_MAX], int *sizes, int max);
int ac_build_state(int pid, int round, uint32_t game, const AcModState *m, int n,
                   uint8_t out[][AC_PKT_MAX], int *sizes, int max);
int ac_build_round(int pid, int round, uint8_t out[AC_PKT_MAX]);

// Checks the header and counts of a received packet (a forged one must not make us read past
// the records we expect). 1 = well formed.
int ac_packet_ok(const uint8_t *pkt);
// Adds one part to a report; returns 1 when the report became complete with this part.
int ac_absorb_content(AcContent *r, const uint8_t *pkt);
int ac_absorb_state(AcState *r, const uint8_t *pkt);

// ---- verdicts ----
#define AC_D_VERSION  0x0100     // whole report: another Wololoader version
#define AC_D_MISSING  0x0200     // the reference has this mod switched on, the player not
#define AC_D_EXTRA    0x0400     // the player has this mod on, the reference not
#define AC_D_GAME     0x0800     // state: the game state (resources, objects) differs
// low bits: 1 << AC_G_* for a mod whose files differ (content) or 1 for its state (state)
typedef struct { int pid; uint32_t mod; int what; } AcFinding;

typedef struct {
    int ref_pid;                 // player whose report is the reference
    int majority;                // 1 = more than half of the reporting players agree with ref
    int differ[AC_MAX_PLAYERS];  // 1 = this player's report differs from the reference
    int nfind;
    AcFinding find[64];
} AcVerdict;

// Compares the complete reports (have[pid] != 0). Reference = the largest group of identical
// totals; a tie goes to the group holding the lowest player id. Returns the number of players
// that differ (0 = all agree).
int ac_judge_content(const AcContent rep[AC_MAX_PLAYERS], const int have[AC_MAX_PLAYERS], AcVerdict *v);
int ac_judge_state(const AcState rep[AC_MAX_PLAYERS], const int have[AC_MAX_PLAYERS], AcVerdict *v);

// Group names for messages: "data", "scripts", "files", "settings", "loaded scripts".
const char *ac_group_name(int g);
// "scripts, settings" for a finding's low bits.
void ac_groups_text(int what, char *out, size_t cap);

// ---- validation of Wololoader's other marked packets (gamecmd.c exec_wl, every machine) ----
// 1 = f is a finite number with |f| <= limit (NaN and infinities never reach the game).
int ac_float_ok(float f, float limit);
// 1 = a console command name: 1..32 printable ASCII bytes (Game.OnConsoleCommand names).
int ac_console_name_ok(const uint8_t name[32]);

// ---- lobby lines (mpcheck.c "[WLS] @sums <part>/<parts>|<text>") ----
// Text form of the per-mod groups: per mod "<8 hex id><5 x 4 hex: low 16 bits of each group>,".
#define AC_SUMS_REC 29
int ac_sums_text(const AcModSum *m, int n, char *out, size_t cap);    // length, -1 = too small
int ac_sums_parse(const char *text, AcModSum *out, int max);          // count, -1 = malformed
// Differences of their mods against mine (16-bit groups): AC_D_MISSING = mine is on, theirs not;
// AC_D_EXTRA = theirs is on, mine not; else group bits. pid is 0.
int ac_sums_diff(const AcModSum *mine, int nm, const AcModSum *theirs, int nt, AcFinding *out, int max);

// ---- who sent a packet (2026-11-30; gamecmd.c sender_gate, tested by tools/test_acheck.c) ----
// The network layer knows which peer a lockstep command came from (re/FINDINGS.md "Anti-cheat:
// sender of a command"); gamecmd.c reads it and hands (packet, sender) to these pure functions.
// `sender` and `claimed` are player ids 1..8 (claimed 0 = Gaia). Marks of Wololoader's 0x05 packets
// (byte 3) are listed here once; gamecmd.c asserts that its own constants agree.
#define AC_M_RES      0x57
#define AC_M_TECH     0x58
#define AC_M_AGE      0x59
#define AC_M_SPAWN_NC 0x5a
#define AC_M_RES16    0x5b
#define AC_M_SETRES16 0x5c
#define AC_M_DEFEAT   0x5d
#define AC_M_WIN      0x5e
#define AC_M_REMOVE   0x5f
#define AC_M_VANISH   0x60
#define AC_M_CONSOLE  0x61
#define AC_M_ATTR     0x62
#define AC_M_SPAWN    0x7a      // batch create (cmdq.h WL_SPAWN_MARK)

enum {
    AC_CL_NONE = 0,     // not a Wololoader command that has a sender rule (the game's own commands)
    AC_CL_OPEN,         // Wololoader command that any player may send for any claimed player (unit removal)
    AC_CL_CHANGE,       // changes a player's resources / techs / age / stats / units (strict match only)
    AC_CL_OWNER,        // defeat / win: the player itself, or the script host for a computer (strict only)
    AC_CL_HOST,         // console command: the script host, for itself
    AC_CL_REPORT,       // content / state report: always the sender's own
    AC_CL_ROUND         // state round trigger: the round host (lowest human still in the game), for itself
};
typedef struct { int cls; int claimed; int min_size; } AcCmdInfo;
// Classifies a command packet by its header. size = bytes of the packet (0 = unknown: the minimum
// size is then not checked). Returns AC_CL_NONE for anything that is not ours.
AcCmdInfo ac_cmd_info(const uint8_t *pkt, int size);

typedef struct {
    int cls, sender, claimed;
    int host;              // script host: lowest player that is not a computer (gamecmd.c i_send_for), -1 = none
    int round_host;        // lowest human still in the game (anticheat.c lowest_human), -1 = none
    int claimed_exists;    // claimed is a player of this match (Gaia counts)
    int claimed_human;     // claimed is a human player (not Gaia, not a computer)
    int claimed_enemy;     // the sender's player considers claimed an enemy (valid when claimed > 0)
} AcSenderQ;
// NULL = the packet may run, else a short reason (static text). Pure: the same inputs give the same
// answer on every machine, which is what keeps a refusal from causing a desync.
const char *ac_sender_verdict(const AcSenderQ *q);

// Is "sender id == game player id" true in this match? The queue's sender is the comm slot of the
// peer (1..8); every game seen so far numbers players like slots, but that is not proven for every
// lobby, so the first content report of every player is tallied: when most players' reports come
// from another slot than the player they name, the numbering differs and the sender rules switch
// themselves off (fail open) instead of refusing honest commands. Same packets on every machine.
typedef struct { uint8_t seen[AC_MAX_PLAYERS]; int match, mismatch; } AcIdent;
void ac_ident_reset(AcIdent *s);
// Counts the first content-report packet of `sender` (later ones of the same sender are ignored).
void ac_ident_note(AcIdent *s, int sender, int claimed);
// 1 = sender ids can be trusted as player ids (more reports match than mismatch, or none yet).
int ac_ident_ok(const AcIdent *s);
