// modsync: making a player's mods equal to a wanted list (the lobby host's list or a mod pack).
// modlist.c holds the format and the comparison; this file is the game side: reading the mods
// folder, the lobby host's list, the worker thread that downloads from the Mod Hub and switches
// mods on/off, the clipboard and the packs folder. The screen is ui_sync.c.
#ifndef WL_MODSYNC_H
#define WL_MODSYNC_H

#include "wololoader.h"
#include "modlist.h"

// Every mod folder on disk (mod.json read again: what the next mod reload will load).
void wl_modsync_disk_list(MlList *out);

// ---- lobby host list (mpcheck.c) ----
// Host: the text of its own list (mods that are on; "h" = found on the Mod Hub in this version).
int wl_modsync_host_text(char *out, size_t cap);
// Joiner: one received "[WLS] @mods ..." line. -1 = not such a line, 0 = taken, 1 = the list is
// complete and differs from the one known before.
int wl_modsync_host_line(const char *line);
void wl_modsync_host_reset(void);
const MlList *wl_modsync_host_list(void);      // NULL until a full list has arrived

// ---- worker ----
typedef struct {
    int busy;            // the worker runs
    int done;            // a run has finished since the last start (result is valid)
    int changed;         // it installed or switched something
    int unsolved;        // mods it could not fix (not on the Mod Hub, ...)
    unsigned serial;     // changes whenever anything below changes (the screen redraws)
    char status[200];    // what the worker does right now
    char result[1200];   // after a run: what was done and what the player must do, "\n" lines
} WlSyncState;

// Starts the worker (1) unless one runs already (0). strict = lobby rules (modlist.h ml_diff).
int wl_modsync_start(const MlList *want, int strict);
void wl_modsync_state(WlSyncState *out);
// Mods were changed from a lobby and the game has not loaded them yet.
int wl_modsync_reload_pending(void);
// Main menu tick (menu.c): loads those mods as soon as the main menu allows a mod reload.
void wl_modsync_menu_tick(void);

// ---- pack sources ----
int wl_modsync_clipboard_get(char *out, size_t cap);   // text on the clipboard, 0 = none
int wl_modsync_clipboard_set(const char *text);

// ui_mods.c: the Mod Hub list fetched at the main menu (MlHubLookup; -1 = not fetched yet).
int wl_mods_hub_lookup(const char *id, char *version, size_t vcap, char *requires_wl, size_t rcap, void *user);

// ui_sync.c: the "Match Host" (lobby = 1) / "Install Pack" (lobby = 0) screen. Back returns to
// the Mods screen (wl_mods_return_from_hub).
void wl_sync_open(int lobby);

#endif
