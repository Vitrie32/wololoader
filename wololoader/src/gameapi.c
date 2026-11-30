// Read-only game state for the Lua API (script.c reaches it through the
// WlGameApi table, so the native test can run without the game). Reading only:
// nothing here changes the game, so it is multiplayer safe.
//
// Verified addresses (2026-11-15, see monk.c and re/research/monk_autoconvert.md):
// - world = [[0xaf2c58]+0xc8]; players: [world+0x184]..[world+0x188], 8 bytes each,
//   player pointer first; local player id [world+0x174] (0x540c90).
// - player units: list [player+0x18], units [list+4], count [list+8].
// - player resources: float array at [player+0x3c] (0x748055: mov 0x3c(%edi),%eax;
//   0x748060: movss 0x80(%eax) = resource 32). Ids: 0 food, 1 wood, 2 stone, 3 gold,
//   4 population headroom, 6 current age, 11 current population, 32 bonus pop cap.
// - is_enemy 0x74f320 __thiscall(player, id) ret 4.
// - unit: id [unit+8], owner [unit+0x10], master [unit+0xc] (class int16 +0x16, type byte
//   +4: 80 = building), position floats [unit+0x3c]/[unit+0x40], alive [unit+0x4c] < 7
//   and [unit+0x24] == 0.
#include "wololoader.h"
#include "anticheat.h"
#include "uniticon.h"

#define RDP(p, o) (*(void **)((char *)(p) + (o)))
#define RD32(p, o) (*(DWORD *)((char *)(p) + (o)))
typedef int (__thiscall *IsEnemy_t)(void *player, int id);

static char *ptab(int *n) {
    DWORD game = *(DWORD *)0xaf2c58;
    void *world = game ? RDP((void *)game, 0xc8) : NULL;
    char *tab = world ? (char *)RDP(world, 0x184) : NULL, *end = world ? (char *)RDP(world, 0x188) : NULL;
    *n = tab && end > tab ? (int)((end - tab) / 8) : 0;
    return tab;
}

static void *player(int id) {
    int n;
    char *tab = ptab(&n);
    return (tab && id >= 0 && id < n) ? *(void **)(tab + id * 8) : NULL;
}

static int ga_local(void) {
    DWORD game = *(DWORD *)0xaf2c58;
    void *world = game ? RDP((void *)game, 0xc8) : NULL;
    return world ? (int)RD32(world, 0x174) : -1;
}

static int ga_count(void) { int n; ptab(&n); return n; }

static int ga_resource(int pid, int res, float *out) {
    void *p = player(pid);
    float *arr = p ? (float *)RDP(p, 0x3c) : NULL;
    // [player+0x38] = live num_attributes (WorldPlayerBase::ctor 0x74c420,
    // verified in re/out/decompiled.c). Supports all custom resources 211..32766.
    int count = p ? (int)RD32(p, 0x38) : 0;
    if (!arr || res < 0 || res >= count) return 0;
    *out = arr[res];
    return 1;
}

static int ga_is_enemy(int a, int b) {
    void *p = player(a);
    return (p && b > 0 && b < ga_count()) ? ((IsEnemy_t)0x74f320)(p, b) != 0 : 0;
}

// One unit's info; FALSE for dead/removed units. Unit type id = master int16 at +0x10 (the
// index into the player's masters array [player+0x14], 0x8c48af..0x8c48b9); owner id =
// [[unit+0x10]+0x1adc] (player id, 0x812695..0x8126a1).
static int unit_info(void *x, WlUnitInfo *o) {
    if (!x || *(unsigned char *)((char *)x + 0x4c) >= 7 || RD32(x, 0x24) != 0) return 0;
    if (wl_ac_hidden(x)) return 0;      // strict multiplayer, UI handler: an enemy in the fog (anticheat.c)
    void *m = RDP(x, 0xc), *own = RDP(x, 0x10);
    o->id = (int)RD32(x, 8);
    o->x = *(float *)((char *)x + 0x3c);
    o->y = *(float *)((char *)x + 0x40);
    o->cls = m ? *(short *)((char *)m + 0x16) : -1;
    o->building = m ? *(unsigned char *)((char *)m + 4) == 80 : 0;
    o->type = m ? *(short *)((char *)m + 0x10) : -1;
    o->owner = own ? (int)RD32(own, 0x1adc) : -1;
    o->state = *(unsigned char *)((char *)x + 0x4c);   // 2 = ready; a building below 2 is still a foundation
    return 1;
}

static int ga_units(int pid, WlUnitInfo *out, int max) {
    void *p = player(pid);
    char *list = p ? (char *)RDP(p, 0x18) : NULL;
    if (!list) return 0;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8), n = 0;
    for (int i = 0; i < count && n < max; i++)
        if (unit_info(u[i], &out[n])) n++;
    return n;
}

// Like ga_units but only units of one type, looking at the whole list (Gaia has thousands of
// trees and mines, so the first 2048 of ga_units may not reach a unit created later).
// Player object lists {?, void **objects @4, int count @8}: +0x18 = the normal objects; +0x1c holds
// objects the game keeps apart (Genie RGE_Player "sleeping" objects: flags, the 837 REVEAL map
// revealer, ...; seen 2026-11-26: revealers created by Last Stand were not in +0x18 and so never
// deleted). UnitsOfType scans both so a script can find what it created.
static int scan_list(char *list, int type, WlUnitInfo *out, int n, int max) {
    if (!list || IsBadReadPtr(list, 12)) return n;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    if (!u || count <= 0 || count > 200000 || IsBadReadPtr(u, (UINT_PTR)count * 4)) return n;
    WlUnitInfo tmp;
    for (int i = 0; i < count && n < max; i++)
        if (unit_info(u[i], &tmp) && tmp.type == type) out[n++] = tmp;
    return n;
}
static int ga_units_of_type(int pid, int type, WlUnitInfo *out, int max) {
    void *p = player(pid);
    if (!p) return 0;
    int n = scan_list((char *)RDP(p, 0x18), type, out, 0, max);
    int before = n;
    n = scan_list((char *)RDP(p, 0x1c), type, out, n, max);
    static int logged;
    if (n > before && !logged) { logged = 1; wl_log("gameapi: %d unit(s) of type %d in player %d list +0x1c", n - before, type, pid); }
    return n;
}

// Selection of the local player: player+0x160 selected[60] unit pointers, count int at +0x254
// (overflow.c PLAYER_SEL / PLAYER_CNT; the units beyond 60 of selection_250 are not included).
static int ga_selected(WlUnitInfo *out, int max) {
    void *p = player(ga_local());
    if (!p) return 0;
    int cnt = (int)RD32(p, 0x254), n = 0;
    void **sel = (void **)((char *)p + 0x160);
    for (int i = 0; i < cnt && i < 60 && n < max; i++)
        if (unit_info(sel[i], &out[n])) n++;
    return n;
}

// Game time: [world+0x178] in ms (see luagame.c game_clock).
static double ga_time(void) {
    DWORD game = *(DWORD *)0xaf2c58;
    void *world = game ? RDP((void *)game, 0xc8) : NULL;
    return world ? RD32(world, 0x178) / 1000.0 : -1.0;
}

// Researched techs: tech tree [player+0x1ae8], entries [tt] 16 bytes each with status int16 at +4
// (3 = researched), count int16 at [tt+4] (complete_tech 0x84d300, see gamecmd.c).
static int ga_researched(int pid, short *out, int max) {
    void *p = player(pid);
    void *tt = p ? RDP(p, 0x1ae8) : NULL;
    BYTE *ent = tt ? (BYTE *)RDP(tt, 0) : NULL;
    if (!ent) return 0;
    int count = *(short *)((BYTE *)tt + 4), n = 0;
    for (int i = 0; i < count && n < max; i++)
        if (*(short *)(ent + i * 16 + 4) == 3) out[n++] = (short)i;
    return n;
}

static const char *ga_mode(void) {
    return wl_gamemode_current_key();
}

// Civ id: [[player+0x1ae4]+8] (the civ object of the player; buildpage.c get_player_civ reads it
// for the command panel, where the mod buttons per civ are verified in game).
static int ga_player_civ(int pid) {
    void *p = player(pid);
    BYTE *civ = p ? (BYTE *)RDP(p, 0x1ae4) : NULL;
    return civ ? *(int *)(civ + 8) : -1;
}

// Nearest map tile to (x, y) that no tree, mine, rock, cliff or building covers, within `radius`
// tiles. Scans every player's two object lists ([player+0x18] and +0x1c, see ga_units_of_type),
// all of them: Gaia has thousands of trees, more than a Lua unit list holds (2048). Gaia animals
// (class 58 livestock, 9 prey animal, 7 predator) do not block. Returns 1 and the tile centre.
#define FS_MAX 24
static unsigned char g_fs[2 * FS_MAX + 1][2 * FS_MAX + 1];
static void fs_mark_list(char *list, int cx, int cy, int r, int gaia) {
    if (!list || IsBadReadPtr(list, 12)) return;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    if (!u || count <= 0 || count > 400000 || IsBadReadPtr(u, (UINT_PTR)count * 4)) return;
    for (int i = 0; i < count; i++) {
        char *x = (char *)u[i];
        if (!x || *(unsigned char *)(x + 0x4c) >= 7 || RD32(x, 0x24) != 0) continue;
        char *m = (char *)RDP(x, 0xc);
        if (!m) continue;
        int type = *(unsigned char *)(m + 4), cls = *(short *)(m + 0x16);
        if (gaia) { if (cls == 58 || cls == 9 || cls == 7) continue; }
        else if (type != 80) continue;                     // players: only buildings block
        int tx = (int)*(float *)(x + 0x3c) - cx + r, ty = (int)*(float *)(x + 0x40) - cy + r;
        int pad = (type == 80) ? 2 : 0;                    // buildings cover more than one tile
        for (int dx = -pad; dx <= pad; dx++)
            for (int dy = -pad; dy <= pad; dy++) {
                int a = tx + dx, b = ty + dy;
                if (a >= 0 && b >= 0 && a <= 2 * r && b <= 2 * r) g_fs[a][b] = 1;
            }
    }
}
static int ga_free_spot(float fx, float fy, int r, float *ox, float *oy) {
    int n = ga_count();
    if (n <= 0) return 0;
    if (r < 1) r = 1;
    if (r > FS_MAX) r = FS_MAX;
    int cx = (int)fx, cy = (int)fy;
    memset(g_fs, 0, sizeof g_fs);
    for (int pid = 0; pid < n; pid++) {
        void *p = player(pid);
        if (!p) continue;
        fs_mark_list((char *)RDP(p, 0x18), cx, cy, r, pid == 0);
        fs_mark_list((char *)RDP(p, 0x1c), cx, cy, r, pid == 0);
    }
    for (int d = 0; d <= r; d++)
        for (int dx = -d; dx <= d; dx++)
            for (int dy = -d; dy <= d; dy++) {
                if (dx != -d && dx != d && dy != -d && dy != d) continue;
                int a = dx + r, b = dy + r;
                if (cx + dx < 2 || cy + dy < 2) continue;
                // a free tile with free neighbours, so a group of units fits
                int ok = !g_fs[a][b];
                for (int k = -1; ok && k <= 1; k++)
                    for (int l = -1; ok && l <= 1; l++) {
                        int aa = a + k, bb = b + l;
                        if (aa >= 0 && bb >= 0 && aa <= 2 * r && bb <= 2 * r && g_fs[aa][bb]) ok = 0;
                    }
                if (ok) { *ox = cx + dx + 0.5f; *oy = cy + dy + 0.5f; return 1; }
            }
    return 0;
}

// ---- Where a created unit may stand (gamecmd.c, every create command, 2026-11-29) ---------------
// A unit made by a script (p:CreateUnit / CreateUnits, the game's create command 0x04) used to be
// put exactly at the asked point, also inside a wood, a building or another unit. wl_spawn_spot
// is called by the command executors on every machine in the same turn, so the answer comes from
// the same game state everywhere (multiplayer safe), and it sees the units the same batch already
// made (they are in the lists as soon as the create call returns).
// A tile is blocked for a new unit when: it is outside the map (1 tile border); its terrain is
// water (land units) or not water (ships: master class 20 transport, 21 fishing, 22 war ship);
// a tree, mine, rock, cliff or other non-animal Gaia object stands on it, or a building of anyone
// covers it (the FreeSpot rule, wl_occ_pad: 2 tiles around a building's centre); or a living unit
// (master type 70, any player, Gaia animals excepted) already stands on it, so a batch does not
// stack its units. Terrain: Game.TerrainGrid's tile (+9, re/FINDINGS.md "Map tiles"); water ids =
// the terrains the land units' terrain restriction refuses (1, 15, 22, 23, 47, 57, 58, 95..99).
// The asked point is kept when its tile is free (formations keep their exact slots); else the
// nearest free tile centre, ring by ring up to 16 tiles; none: the asked point.
#define SP_R 16
static unsigned char g_sp[2 * SP_R + 1][2 * SP_R + 1];
static int sp_water(int t) {
    return t == 1 || t == 15 || t == 22 || t == 23 || t == 47 || t == 57 || t == 58 || (t >= 95 && t <= 99);
}
static void sp_mark_list(char *list, int cx, int cy, int gaia, int units) {
    if (!list || IsBadReadPtr(list, 12)) return;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    if (!u || count <= 0 || count > 400000 || IsBadReadPtr(u, (UINT_PTR)count * 4)) return;
    for (int i = 0; i < count; i++) {
        char *x = (char *)u[i];
        if (!x || *(unsigned char *)(x + 0x4c) >= 7 || RD32(x, 0x24) != 0) continue;
        char *m = (char *)RDP(x, 0xc);
        if (!m) continue;
        int type = *(unsigned char *)(m + 4), cls = *(short *)(m + 0x16);
        int pad = wl_occ_pad(gaia, type, cls);
        if (pad < 0 && units && type == 70 && !(gaia && (cls == 58 || cls == 9 || cls == 7))) pad = 0;
        if (pad < 0) continue;
        int tx = (int)*(float *)(x + 0x3c) - cx + SP_R, ty = (int)*(float *)(x + 0x40) - cy + SP_R;
        for (int dx = -pad; dx <= pad; dx++)
            for (int dy = -pad; dy <= pad; dy++) {
                int a = tx + dx, b = ty + dy;
                if (a >= 0 && b >= 0 && a <= 2 * SP_R && b <= 2 * SP_R) g_sp[a][b] = 1;
            }
    }
}
int wl_spawn_spot(void *master, float x, float y, float *ox, float *oy) {
    *ox = x; *oy = y;
    if (!master || *(unsigned char *)((char *)master + 4) != 70) return 0;   // units only
    int cls = *(short *)((char *)master + 0x16);
    int ship = cls == 20 || cls == 21 || cls == 22;
    DWORD game = *(DWORD *)0xaf2c58;
    char *world = game ? (char *)RDP((void *)game, 0xc8) : NULL;
    char *map = world ? (char *)RDP(world, 0x84) : NULL;
    if (!map) return 0;
    int mw = (int)RD32(map, 8), mh = (int)RD32(map, 0xc);
    char **rows = (char **)RDP(map, 0x5a8c);
    if (mw <= 2 || mh <= 2 || mw > 1024 || mh > 1024 || !rows) return 0;
    int cx = (int)x, cy = (int)y;
    memset(g_sp, 0, sizeof g_sp);
    int n = ga_count();
    for (int pid = 0; pid < n; pid++) {
        void *p = player(pid);
        if (!p) continue;
        sp_mark_list((char *)RDP(p, 0x18), cx, cy, pid == 0, 1);
        sp_mark_list((char *)RDP(p, 0x1c), cx, cy, pid == 0, 0);
    }
    for (int d = 0; d <= SP_R; d++)
        for (int dy = -d; dy <= d; dy++)
            for (int dx = -d; dx <= d; dx++) {
                if (dx != -d && dx != d && dy != -d && dy != d) continue;
                int tx = cx + dx, ty = cy + dy;
                if (tx < 1 || ty < 1 || tx >= mw - 1 || ty >= mh - 1) continue;
                if (g_sp[dx + SP_R][dy + SP_R]) continue;
                const char *row = rows[ty];
                if (!row) continue;
                int water = sp_water((unsigned char)row[tx * 0x24 + 9]);
                if (water != ship) continue;
                if (d > 0) { *ox = tx + 0.5f; *oy = ty + 0.5f; }
                return d > 0;
            }
    return 0;
}

// ---- Fast queries (2026-11-28; pure logic in fastq.c, tested by tools/test_fastq.c) -------------
//
// ga_scan: every living object of a player as WlUnitRec, in object-list order, no cap. Same
// fields and offsets as unit_info above, plus hit points: float [unit+0x34] (the destroy slot
// 0x8b2c90 zeroes it, re/FINDINGS.md "Removing objects without a death"; the unit panel shows it).
// Reading only. The list order is game state (objects are added and removed by the simulation,
// which runs the same on every machine), so results are the same for every player at the same
// game time.
static int scan_recs(char *list, int which, WlUnitRec *out, int n, int max) {
    if (!list || IsBadReadPtr(list, 12)) return n;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    if (!u || count <= 0 || count > 400000 || IsBadReadPtr(u, (UINT_PTR)count * 4)) return n;
    for (int i = 0; i < count; i++) {
        char *x = (char *)u[i];
        if (!x || *(unsigned char *)(x + 0x4c) >= 7 || RD32(x, 0x24) != 0) continue;
        if (wl_ac_hidden(x)) continue;  // strict multiplayer, UI handler: an enemy in the fog (anticheat.c)
        if (n < max) {
            WlUnitRec *o = &out[n];
            char *m = (char *)RDP(x, 0xc), *own = (char *)RDP(x, 0x10);
            o->id = (int)RD32(x, 8);
            o->x = *(float *)(x + 0x3c);
            o->y = *(float *)(x + 0x40);
            o->hp = *(float *)(x + 0x34);
            o->type = m ? *(short *)(m + 0x10) : -1;
            o->cls = m ? *(short *)(m + 0x16) : -1;
            o->owner = own ? (unsigned char)RD32(own, 0x1adc) : 0xff;
            o->building = m ? *(unsigned char *)(m + 4) == 80 : 0;
            o->state = *(unsigned char *)(x + 0x4c);
            o->list = (unsigned char)which;
        }
        n++;
    }
    return n;
}
static int ga_scan(int pid, int lists, WlUnitRec *out, int max) {
    void *p = player(pid);
    int n = 0;
    if (!p) return 0;
    if (lists & 1) n = scan_recs((char *)RDP(p, 0x18), 0, out, n, max);
    if (lists & 2) n = scan_recs((char *)RDP(p, 0x1c), 1, out, n, max);
    return n;
}

// Game.FreeSpot without a scan of every object per call: the blocked tiles of the whole map are
// kept in one snapshot (WlOcc, fastq.c) and looked up there. The snapshot is rebuilt when the game
// state may have changed: another world, another game time ([world+0x178], ms: objects are only
// created, moved and removed by the simulation, which advances that clock), another number of
// objects, or a new game (wl_gameapi_new_game). So a script that asks for many spots in one go
// (a round's spawn points) pays for one scan, and every answer is the one the old code gave
// (ga_free_spot above; fastq.c wl_occ_free_spot keeps its window rule). The first calls of every
// game are checked against the old code and a difference is logged.
static WlOcc g_occ;
static void *g_occ_world;
static DWORD g_occ_time;
static int g_occ_sum, g_occ_gen = -1, g_game_gen, g_occ_check;
void wl_gameapi_new_game(void) { g_game_gen++; g_occ_check = 48; }
static int list_count(char *list) { return (list && !IsBadReadPtr(list, 12)) ? (int)RD32(list, 8) : 0; }
static void occ_mark_list(char *list, int gaia) {
    if (!list || IsBadReadPtr(list, 12)) return;
    void **u = (void **)RDP(list, 4);
    int count = (int)RD32(list, 8);
    if (!u || count <= 0 || count > 400000 || IsBadReadPtr(u, (UINT_PTR)count * 4)) return;
    for (int i = 0; i < count; i++) {
        char *x = (char *)u[i];
        if (!x || *(unsigned char *)(x + 0x4c) >= 7 || RD32(x, 0x24) != 0) continue;
        char *m = (char *)RDP(x, 0xc);
        if (!m) continue;
        int pad = wl_occ_pad(gaia, *(unsigned char *)(m + 4), *(short *)(m + 0x16));
        if (pad >= 0) wl_occ_mark(&g_occ, *(float *)(x + 0x3c), *(float *)(x + 0x40), pad);
    }
}
static int ga_free_spot_fast(float fx, float fy, int r, float *ox, float *oy) {
    int n = ga_count();
    if (n <= 0) return 0;
    void *world = RDP((void *)*(DWORD *)0xaf2c58, 0xc8);   // not NULL: ga_count() > 0
    DWORD t = RD32(world, 0x178);
    int sum = 0;
    for (int pid = 0; pid < n; pid++) {
        void *p = player(pid);
        if (p) sum += list_count((char *)RDP(p, 0x18)) + list_count((char *)RDP(p, 0x1c));
    }
    if (world != g_occ_world || t != g_occ_time || sum != g_occ_sum || g_occ_gen != g_game_gen) {
        wl_occ_clear(&g_occ);
        for (int pid = 0; pid < n; pid++) {
            void *p = player(pid);
            if (!p) continue;
            occ_mark_list((char *)RDP(p, 0x18), pid == 0);
            occ_mark_list((char *)RDP(p, 0x1c), pid == 0);
        }
        g_occ_world = world; g_occ_time = t; g_occ_sum = sum; g_occ_gen = g_game_gen;
    }
    int ok = wl_occ_free_spot(&g_occ, fx, fy, r, ox, oy);
    if (g_occ_check > 0) {
        float rx = 0, ry = 0;
        int rok = ga_free_spot(fx, fy, r, &rx, &ry);
        g_occ_check--;
        if (rok != ok || (ok && (rx != *ox || ry != *oy))) {
            wl_log("gameapi: FreeSpot(%.1f, %.1f, %d): snapshot says %d (%.1f, %.1f), full scan %d (%.1f, %.1f): using the scan",
                   fx, fy, r, ok, ok ? *ox : 0.0f, ok ? *oy : 0.0f, rok, rx, ry);
            if (rok) { *ox = rx; *oy = ry; }
            ok = rok;
        }
    }
    return ok;
}

// Map tiles for Game.TerrainGrid (re/FINDINGS.md "Map tiles", verified 2026-11-29):
// map = [world+0x84], width int [map+8], height int [map+0xc] (bounds test 0x5a7cc7..0x5a7ce5:
// `mov edx,[eax+0x84]; movd xmm0,[edx+8]` x < width, `[edx+0xc]` y < height), row pointers
// [map+0x5a8c] indexed by y, tile = row + x * 0x24; terrain id byte +9 (0x50fcd8..0x50fce1
// `mov ecx,[ecx+0x5a8c]; mov ecx,[eax+ecx]; mov cl,[ecx+ebx+9]` with eax = y*4, ebx = x*0x24,
// then compared with the forest terrains 10, 19, 13, 20 ... at 0x50fda9), elevation byte +0xa
// (0x5a7ce7..0x5a7cfe: `mov edx,[edx+0x5a8c]; lea ecx,[eax+eax*8]; mov eax,[edx+esi*4];
// movzx eax,byte [eax+ecx*4+0xa]` with eax = (int)x, esi = (int)y: the height of a point).
// Reading only (multiplayer safe): every machine has the same map.
static int ga_terrain(unsigned char *terr, unsigned char *elev, int max, int *w, int *h) {
    DWORD game = *(DWORD *)0xaf2c58;
    char *world = game ? (char *)RDP((void *)game, 0xc8) : NULL;
    char *map = world ? (char *)RDP(world, 0x84) : NULL;
    if (!map) return 0;
    int mw = (int)RD32(map, 8), mh = (int)RD32(map, 0xc);
    char **rows = (char **)RDP(map, 0x5a8c);
    if (mw <= 0 || mh <= 0 || mw > 1024 || mh > 1024 || !rows) return 0;
    *w = mw; *h = mh;
    if (mw * mh > max) return mw * mh;
    for (int y = 0; y < mh; y++) {
        const char *row = rows[y];
        if (!row) return 0;
        for (int x = 0; x < mw; x++) {
            terr[y * mw + x] = (unsigned char)row[x * 0x24 + 9];
            if (elev) elev[y * mw + x] = (unsigned char)row[x * 0x24 + 0xa];
        }
    }
    return mw * mh;
}

// Player::is_computer 0x74e020: `cmpl $0x3,0x8(%ecx); sete %al` (gamecmd.c uses the same test).
static int ga_is_computer(int pid) {
    void *p = pid > 0 ? player(pid) : NULL;
    return p && RD32(p, 0x8) == 3;
}

// Camera and diplomacy, as the game's own trigger effects do them (effect executor 0x867b60, __thiscall(effect,
// world), ret 4; jump table 0x868c68 by effect type; found by a static pass 2026-11-30, see re/FINDINGS.md).
// - Change View (case 0x8681d6) calls 0x74d150 __thiscall(player, float x, float y), ret 8 (0x74d25b),
//   prologue 55 8b ec f3 0f 10 55 08 0f 57 db: clamps to the map and starts a smooth scroll of that player's
//   own camera fields ([player+0x110/0x114], read by the map view of the local player). Calling it for a
//   player that is not the local one changes nothing on screen, so it is safe on every machine.
// - Change Diplomacy (case 0x867c22) calls player vtable slot 5 = 0x748980 __thiscall(player, target, stance),
//   ret 8 (0x7489a3), prologue 55 8b ec ff 75 0c 8b 81 dc 1a 00 00 (vtable 0x9dbc7c + 5*4 holds 0x748980):
//   it sends command 0x67 through 0x812bf0, executed on every machine (0x814610), which sets that player's
//   stance towards `target` only (one direction) and does nothing when it is already so. The game's
//   triggers call it on every machine at the same tick; a repeat is harmless. 0x812bf0 sends nothing while
//   [[cmdproc+4]+8] != 0; the effect executor saves [world+8] (0x867bb1), sets it to 0 (0x867be9) and puts it
//   back afterwards (0x868c44), so this does the same around the call (cmdproc = [[player+4]+0xc0], its
//   world [cmdproc+4]). Without that the call was refused in the hidden game (the flag is not 0 in a match).
typedef void (__thiscall *LookAt_t)(void *player, float x, float y);
typedef void (__thiscall *SetDiplo_t)(void *player, int target, int stance);
static int ga_look_at(int pid, float x, float y) {
    void *p = player(pid);
    if (!p) return -1;
    ((LookAt_t)0x74d150)(p, x, y);
    return 1;
}
static int ga_set_diplomacy(int pid, int target, int stance) {
    void *p = player(pid);
    if (!p || pid <= 0 || target < 0 || target > 8 || target == pid || !(stance == 0 || stance == 1 || stance == 3)) return -1;
    if (!player(target)) return -1;
    void *pw = RDP(p, 4);
    void *cmd = pw ? RDP(pw, 0xc0) : NULL;
    void *world = cmd ? RDP(cmd, 4) : NULL;
    if (!world) return -1;
    void **vt = *(void ***)p;
    if (!vt || (DWORD)vt[5] != 0x748980) { wl_log("diplomacy: player vtable slot 5 is %p, not 0x748980", vt ? vt[5] : NULL); return -1; }
    DWORD saved = RD32(world, 8);
    *(DWORD *)((char *)world + 8) = 0;
    ((SetDiplo_t)vt[5])(p, target, stance);
    *(DWORD *)((char *)world + 8) = saved;
    return 1;
}

static const WlGameApi k_api = { ga_local, ga_count, ga_resource, ga_is_enemy, ga_units,
    wl_cmd_add_resource, wl_cmd_research, wl_cmd_spawn, wl_cmd_delete, ga_selected, ga_time, wl_cmd_set_age, ga_researched, wl_cmd_move, ga_units_of_type, wl_cmd_spawn_neutral,
    wl_cmd_set_resource, wl_resources_list, wl_resource_resolve, ga_mode, wl_cmd_win, wl_cmd_defeat, ga_player_civ, wl_cmd_attack, wl_gather_by_key,
    ga_free_spot_fast, wl_cmd_remove, ga_scan, wl_unit_icon, ga_terrain, wl_gamemode_start_pos, ga_is_computer, wl_cmd_attr,
    ga_look_at, ga_set_diplomacy };
const WlGameApi *wl_game_api(void) { return &k_api; }
