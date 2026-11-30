// modestats: a game mode's own end-of-game numbers (Lua Game.SetModeStats), shown as an
// extra tab on the game's statistics screen (ui_stats.c).
// modestats.c has no game addresses and no Windows calls, so the native tests can link it.
#ifndef WL_MODESTATS_H
#define WL_MODESTATS_H

#define WL_MS_MAX_COLS     8    // the statistics screen has 8 cell columns per row
#define WL_MS_MAX_PLAYERS  8
#define WL_MS_TITLE_LEN    64
#define WL_MS_COL_LEN      48
#define WL_MS_CELL_LEN     32
#define WL_MS_SUMMARY_LEN  256

typedef struct {
    int set;                                              // 0 = nothing to show
    char title[WL_MS_TITLE_LEN];
    int ncols;
    char cols[WL_MS_MAX_COLS][WL_MS_COL_LEN];
    int has_row[WL_MS_MAX_PLAYERS + 1];                   // index = player id 1..8
    char cell[WL_MS_MAX_PLAYERS + 1][WL_MS_MAX_COLS][WL_MS_CELL_LEN];
    char summary[WL_MS_SUMMARY_LEN];
} WlModeStats;

// The current table (never NULL). Lua and the screens run on the game thread, so no lock.
const WlModeStats *wl_modestats_get(void);
void wl_modestats_clear(void);   // new match

struct lua_State;
// Game.SetModeStats(t | nil) (wl.raw_mode_stats): stores a copy of the table.
int wl_modestats_lua_set(struct lua_State *L);

#endif
