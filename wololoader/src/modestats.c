// modestats: data behind Game.SetModeStats (see modestats.h). The screen part that shows it
// on the game's statistics screen is ui_stats.c.
//
//   Game.SetModeStats({ title = "Last Stand", columns = { "Kills", ... },
//                       values = { [playerId] = { 12, "MVP", ... } }, summary = "..." })
//   Game.SetModeStats(nil)   -- clears it
//
// Only a copy of the strings is kept (fixed buffers). Every machine runs the same Lua, so the
// table is the same everywhere; nothing here sends game commands.
#include "modestats.h"
#include "lua.h"
#include "lauxlib.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static WlModeStats g_ms;

const WlModeStats *wl_modestats_get(void) { return &g_ms; }

void wl_modestats_clear(void) { memset(&g_ms, 0, sizeof g_ms); }

// The game's text decoder (0x444e40) hangs its caller on invalid UTF-8 (civs.c), so every
// string is cut on a character boundary and bad bytes become '?'. Control characters
// (new lines, tabs) become spaces: a cell or a header is one line.
static void copy_text(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    while (*p && o + 1 < cap) {
        int n = (*p < 0x80) ? 1 : ((*p & 0xe0) == 0xc0 && *p >= 0xc2) ? 2
              : ((*p & 0xf0) == 0xe0) ? 3 : ((*p & 0xf8) == 0xf0 && *p <= 0xf4) ? 4 : 0;
        int ok = n > 0;
        for (int i = 1; ok && i < n; i++) ok = (p[i] & 0xc0) == 0x80;
        if (!ok) { dst[o++] = '?'; p++; continue; }
        if (o + n >= cap) break;               // do not split a character
        if (n == 1 && *p < 0x20) { dst[o++] = ' '; p++; continue; }
        memcpy(dst + o, p, n);
        o += n; p += n;
    }
    dst[o] = 0;
}

// A cell: number (integer, or one decimal), string, or boolean.
static void cell_text(lua_State *L, int idx, char *dst, size_t cap) {
    if (lua_isinteger(L, idx)) {
        snprintf(dst, cap, "%lld", (long long)lua_tointeger(L, idx));
    } else if (lua_type(L, idx) == LUA_TNUMBER) {
        double v = lua_tonumber(L, idx);
        if (!isfinite(v)) snprintf(dst, cap, "-");
        else if (v == floor(v) && fabs(v) < 1e15) snprintf(dst, cap, "%.0f", v);
        else snprintf(dst, cap, "%.1f", v);
    } else if (lua_type(L, idx) == LUA_TSTRING) {
        copy_text(dst, cap, lua_tostring(L, idx));
    } else if (lua_type(L, idx) == LUA_TBOOLEAN) {
        snprintf(dst, cap, "%s", lua_toboolean(L, idx) ? "Yes" : "No");
    } else {
        dst[0] = 0;
    }
}

int wl_modestats_lua_set(lua_State *L) {
    if (lua_isnoneornil(L, 1)) { wl_modestats_clear(); return 0; }
    luaL_checktype(L, 1, LUA_TTABLE);
    WlModeStats ms;
    memset(&ms, 0, sizeof ms);

    lua_getfield(L, 1, "title");
    copy_text(ms.title, sizeof ms.title, lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "Mode");
    lua_pop(L, 1);
    if (!ms.title[0]) snprintf(ms.title, sizeof ms.title, "Mode");

    lua_getfield(L, 1, "summary");
    if (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER)
        copy_text(ms.summary, sizeof ms.summary, lua_tostring(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 1, "columns");
    if (lua_istable(L, -1)) {
        for (int c = 0; c < WL_MS_MAX_COLS; c++) {
            lua_geti(L, -1, c + 1);
            int t = lua_type(L, -1);
            if (t == LUA_TNIL) { lua_pop(L, 1); break; }
            if (t == LUA_TSTRING || t == LUA_TNUMBER) copy_text(ms.cols[c], sizeof ms.cols[c], lua_tostring(L, -1));
            ms.ncols = c + 1;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "values");
    if (lua_istable(L, -1)) {
        for (int p = 1; p <= WL_MS_MAX_PLAYERS; p++) {
            lua_geti(L, -1, p);
            if (lua_istable(L, -1)) {
                ms.has_row[p] = 1;
                // Cells beyond the named columns are ignored (no header to show them under);
                // without any column names, up to 8 cells are shown under empty headers.
                int n = ms.ncols ? ms.ncols : WL_MS_MAX_COLS;
                for (int c = 0; c < n; c++) {
                    lua_geti(L, -1, c + 1);
                    cell_text(L, -1, ms.cell[p][c], sizeof ms.cell[p][c]);
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    if (!ms.ncols) {   // no column names: as many columns as the widest row
        for (int p = 1; p <= WL_MS_MAX_PLAYERS; p++)
            for (int c = 0; c < WL_MS_MAX_COLS; c++)
                if (ms.cell[p][c][0] && c + 1 > ms.ncols) ms.ncols = c + 1;
    }
    ms.set = 1;
    g_ms = ms;
    return 0;
}
