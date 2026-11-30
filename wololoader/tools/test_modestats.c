// Native test of src/modestats.c (Game.SetModeStats parsing) with the system gcc:
//   gcc -O1 -Wall -Wextra -std=c11 -Isrc -Ithird_party/lua/src -o $HOME/.cache/wl-test/test_modestats
//     tools/test_modestats.c src/modestats.c $HOME/.cache/wl-test/lua_obj/*.o -lm && $HOME/.cache/wl-test/test_modestats
// (lua_obj: see tools/test_script.c)
#include "modestats.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail = 1; } } while (0)

static void run(lua_State *L, const char *code) {
    if (luaL_dostring(L, code) != LUA_OK) { printf("lua error: %s\n", lua_tostring(L, -1)); g_fail = 1; lua_pop(L, 1); }
}

int main(void) {
    lua_State *L = luaL_newstate();
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, "string", luaopen_string, 1); lua_pop(L, 1);
    lua_pushcfunction(L, wl_modestats_lua_set);
    lua_setglobal(L, "SetModeStats");
    const WlModeStats *ms = wl_modestats_get();
    CHECK(!ms->set);

    run(L, "SetModeStats({ title = 'Last Stand', columns = { 'Kills', 'Points earned', 'Avg' },"
           " values = { [1] = { 12, 340, 2.25 }, [3] = { 3, 'MVP' } }, summary = 'Survived 14 rounds' })");
    CHECK(ms->set);
    CHECK(strcmp(ms->title, "Last Stand") == 0);
    CHECK(ms->ncols == 3);
    CHECK(strcmp(ms->cols[1], "Points earned") == 0);
    CHECK(ms->has_row[1] && !ms->has_row[2] && ms->has_row[3]);
    CHECK(strcmp(ms->cell[1][0], "12") == 0);
    CHECK(strcmp(ms->cell[1][2], "2.2") == 0 || strcmp(ms->cell[1][2], "2.3") == 0);
    CHECK(strcmp(ms->cell[3][1], "MVP") == 0);
    CHECK(ms->cell[3][2][0] == 0);
    CHECK(strcmp(ms->summary, "Survived 14 rounds") == 0);

    // floats that are whole numbers, too many columns, bad UTF-8, new lines
    run(L, "SetModeStats({ columns = { 'a','b','c','d','e','f','g','h','i' },"
           " values = { [2] = { 5.0, 'x\\ny', '\\xff ok', true } } })");
    CHECK(ms->ncols == 8);
    CHECK(strcmp(ms->title, "Mode") == 0);
    CHECK(strcmp(ms->cell[2][0], "5") == 0);
    CHECK(strcmp(ms->cell[2][1], "x y") == 0);
    CHECK(strcmp(ms->cell[2][2], "? ok") == 0);
    CHECK(strcmp(ms->cell[2][3], "Yes") == 0);

    // no column names: width of the widest row
    run(L, "SetModeStats({ title = 'T', values = { [1] = { 1, 2 }, [4] = { 1, 2, 3 } } })");
    CHECK(ms->ncols == 3);

    // a long UTF-8 string is cut on a character boundary
    run(L, "SetModeStats({ columns = { string.rep('\\xc3\\xa9', 40) } })");
    CHECK(strlen(ms->cols[0]) % 2 == 0 && strlen(ms->cols[0]) <= WL_MS_COL_LEN - 1);

    run(L, "SetModeStats(nil)");
    CHECK(!ms->set);
    CHECK(luaL_dostring(L, "SetModeStats(5)") != LUA_OK);   // not a table: Lua error
    lua_pop(L, 1);
    run(L, "SetModeStats({ title = 'x' })");
    wl_modestats_clear();
    CHECK(!ms->set);

    lua_close(L);
    printf(g_fail ? "test_modestats: FAILED\n" : "test_modestats: all passed\n");
    return g_fail;
}
