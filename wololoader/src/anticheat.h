// Multiplayer anti-cheat ("Strict mods"): declarations shared by anticheat.c, autobuild.c,
// gamecmd.c, gameapi.c and script.c. The design is in anticheat.c; the pure logic in acheck.h.
#pragma once
#include "acheck.h"

// autobuild.c: per-mod hashes of the enabled mods (sorted by id) for the content check. The disk
// part is cached until wl_content_checksum_invalidate(); "settings" and "loaded" are read live.
// Returns the number of mods; *version gets the hash of the Wololoader version + builder revision.
int wl_content_mod_sums(AcModSum *out, int max, uint32_t *version);

// script.c: the "loaded scripts" group of a mod: hash of the main.lua bytes it ran, changed when a
// module it required now differs from its file on disk (reads those files). No paths: the same
// value on every machine with the same code, whatever modules it loaded in earlier matches.
uint32_t wl_script_source_hash(const char *mod_id);
unsigned wl_script_source_gen(void);     // counts loads (main.lua and modules): cheap change watch

// anticheat.c
int  wl_ac_strict(void);                 // Strict mods active: multiplayer, setting on, no cheats
void wl_ac_match_start(void);            // luagame.c: a match started (after game_start)
void wl_ac_frame(void);                  // luagame.c: game screen frame
int  wl_ac_exec(const unsigned char *pkt);   // gamecmd.c executor: an AC_MARK packet (every machine)
// Sender of commands (gamecmd.c sender_gate; rules in acheck.h):
void wl_ac_ident_note(int sender, int claimed);   // first content-report packet of a sender
int  wl_ac_ident_ok(void);               // 1 = a sender's slot id is trusted as its player id
int  wl_ac_round_host(void);             // lowest human still in the game, -1 = none
void wl_ac_reject(int sender, int claimed, int mark, const char *why);   // log + one chat warning per sender
int  wl_ac_selftest_on(void);            // rehearsal self test (ac_selftest.txt)
// gameapi.c / script.c: in a local context (UI handler) of a strict match, 1 = this unit must not
// be shown to the script (an enemy's object the local player cannot see).
int  wl_ac_hidden(void *unit);
// Fog of war of the local player (or `pid`): 1 = the tile is in sight now, 0 = not, -1 = unknown.
int  wl_ac_tile_visible(int pid, float x, float y);
int  wl_ac_tile_explored(int pid, float x, float y);

// gamecmd.c
int  wl_cmd_local_ctx(void);             // 1 while a UI handler runs (only this machine runs it)
int  wl_cmd_send_raw(const unsigned char *pkt, int size);   // queue a marked packet as the local player
int  wl_cmd_send_forged(const unsigned char *pkt, int size); // rehearsal self test only: keeps the player byte
void wl_exec_defeat_now(int pid);        // executor context only: defeat on every machine this turn
