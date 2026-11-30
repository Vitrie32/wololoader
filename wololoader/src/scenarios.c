// Custom scenarios shipped by mods: <mod>\scenarios\<name>.aoe2scenario (also .scx/.scx2/.scn).
//
// 1. Listing / loading: no hook of our own. files.c indexes every scenario file of an
//    enabled mod under the asset key "_common\scenario\<name>", i.e. as if it lived in the
//    game's own scenario folder <game>\resources\_common\scenario\. The game lists that
//    folder through FindFirstFileA (scenario catalog 0x5ea230, vtable 0x9ca71c, enumerate
//    0x5ea760 -> 0x823d60(pattern, folder id 0x17 = "resources\_common\scenario\", registered
//    in 0x8250b0) -> FindFirstFileA), which files.c already merges mod files into, and opens
//    the file through CreateFileA, which files.c redirects. So the scenario shows up in the
//    Scenario list of a Standard Game and in the Scenario Editor while the mod is enabled,
//    and is gone when the mod is disabled (the asset index only holds enabled mods).
//    A file of the same name in the game folder wins (the player's own scenario, or a copy
//    the Scenario Editor saved there), see files.c asset_override.
//
// 2. Which scenario is running (Lua Game.Scenario()): captured once at game start
//    (luagame.c hook on 0x62e790, before the game_start event) from the lobby settings
//    GameSettings* = [[[0xaf2c58]+0x98]+0xd54] (same chain as gamemodes.c / lobby.c):
//      +0xac  mGameMode; 3 = Scenario (GameSetupScreen::refresh 0x657af0 tests
//             "cmp [settings+0xac],3" at 0x657b29 before resolving the scenario)
//      +0x0c  scenario descriptor { int folder id (0x17 = scenario folder); GameString name
//             {char*,len,cap} @+0x10; int @+0x1c (derived from the name by 0x43a790) }
//             (0x657b45 "lea eax,[edi+0xc]" passes it to 0x659d30, which compares
//             desc+0 / desc+4 (name, 0x432a40 string equal) / desc+0x10 with the resolved info)
//      +0x430 refcounted resolved scenario info (set by 0x6135c0), its name string at +0xc.
//    Every machine reads the same lobby settings, so the value is the same everywhere
//    (multiplayer scripts may branch on it).
//
// 3. Autostart ("scenario" in autostart.json, autostart.c): sets mode 3 with
//    GameSettings::set_game_mode 0x6133c0, writes the descriptor name with the game's string
//    assign 0x432970 (__thiscall(dst, const GameString *src), ret 4, reads src->ptr/len only),
//    then after the GameSetupScreen exists calls its refresh 0x657af0 (__thiscall(screen),
//    plain ret at 0x657cda), which resolves the descriptor into +0x430 through 0x659d30 exactly
//    like the game does after a dropdown change (0x6585b0 calls it).
#include "wololoader.h"
#include <stdio.h>
#include <string.h>

#define ADDR_GAME_PTR        0xaf2c58   // TRIBE_Game* (gamemodes.c ADDR_GAME_PTR)
#define ADDR_SET_GAME_MODE   0x6133c0   // GameSettings::set_game_mode __thiscall(settings, int), ret 4
#define ADDR_STRING_COPY     0x432970   // GameString assign __thiscall(dst, const GameString *), ret 4
#define ADDR_SETUP_REFRESH   0x657af0   // GameSetupScreen::refresh __thiscall(screen), ret
#define MODE_SCENARIO        3
#define FOLDER_SCENARIO      0x17       // folder id of resources\_common\scenario\ (0x8250b0)

typedef struct { char *ptr; int len; int cap; } GameString;   // 12 bytes, see mpcheck.c

static const char *const k_exts[] = { ".aoe2scenario", ".scx", ".scx2", ".scn" };

int wl_is_scenario_file(const char *name) {
    size_t n = strlen(name);
    for (size_t i = 0; i < sizeof k_exts / sizeof *k_exts; i++) {
        size_t e = strlen(k_exts[i]);
        if (n > e && _stricmp(name + n - e, k_exts[i]) == 0) return 1;
    }
    return 0;
}

// Campaigns shipped by mods: <mod>\campaigns\*.aoe2campaign (.cpx2 .cpx .cpn). The game lists custom
// campaigns in resources\_common\campaign\ (folder id 0xb, registered next to the scenario folder in
// 0x8250b0: FUN_0043dac0("resources\\_common\\campaign\\") then FUN_00820060(&s, 0xb, ...), decompiled);
// files.c serves the mod's campaigns folder there (listing merge + redirect, like scenarios).
static const char *const k_camp_exts[] = { ".aoe2campaign", ".cpx2", ".cpx", ".cpn" };

int wl_is_campaign_file(const char *name) {
    size_t n = strlen(name);
    for (size_t i = 0; i < sizeof k_camp_exts / sizeof *k_camp_exts; i++) {
        size_t e = strlen(k_camp_exts[i]);
        if (n > e && _stricmp(name + n - e, k_camp_exts[i]) == 0) return 1;
    }
    return 0;
}

int wl_mod_campaign_count(const char *mod_dir) {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\campaigns\\*", mod_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wl_is_campaign_file(fd.cFileName)) n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

int wl_mod_scenario_count(const char *mod_dir) {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\scenarios\\*", mod_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wl_is_scenario_file(fd.cFileName)) n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

// The enabled mod that serves scenario file `name` (later mods win, like files.c), or NULL when
// the game folder has its own file of that name or no mod ships it.
static const WlMod *mod_of_scenario(const char *name) {
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s\\resources\\_common\\scenario\\%s", g_wl.game_dir, name);
    if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) return NULL;
    const WlMod *hit = NULL;
    for (int i = 0; i < g_wl.listed_count; i++) {
        const WlMod *m = &g_wl.mods[i];
        if (!m->enabled) continue;
        snprintf(p, sizeof p, "%s\\scenarios\\%s", m->dir, name);
        if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) hit = m;
    }
    return hit;
}

// ---- running scenario --------------------------------------------------------------------
static char g_cur[MAX_PATH];     // file name of the running scenario, "" = none
static char g_cur_mod[64];       // mod folder that ships it, "" = the game's own / unknown

static void *lobby_settings(void) {
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    return comm ? *(void **)((char *)comm + 0xd54) : NULL;
}

// Copy a GameString to `out` (file name part only); 0 when empty or implausible.
static int read_gstr(const GameString *s, char *out, size_t cap) {
    out[0] = 0;
    if (!s || !s->ptr || s->len <= 0 || s->len >= MAX_PATH) return 0;
    if (IsBadReadPtr(s->ptr, (UINT_PTR)s->len)) return 0;
    char tmp[MAX_PATH];
    memcpy(tmp, s->ptr, (size_t)s->len);
    tmp[s->len] = 0;
    const char *b = strrchr(tmp, '\\'), *b2 = strrchr(tmp, '/');
    if (b2 > b) b = b2;
    lstrcpynA(out, b ? b + 1 : tmp, (int)cap);
    return out[0] != 0;
}

void wl_scenario_on_game_start(void) {
    g_cur[0] = 0;
    g_cur_mod[0] = 0;
    char *st = (char *)lobby_settings();
    if (!st) return;
    int mode = *(int *)(st + 0xac);
    char *info = *(char **)(st + 0x430);
    char desc_name[MAX_PATH], info_name[MAX_PATH];
    read_gstr((const GameString *)(st + 0x10), desc_name, sizeof desc_name);
    info_name[0] = 0;
    if (info) read_gstr((const GameString *)(info + 0xc), info_name, sizeof info_name);
    if (mode != MODE_SCENARIO && !info) return;   // a random map / other mode: no scenario
    wl_log("scenario: game start mode=%d desc={%d, '%s', %d} info=%p {%d, '%s', %d}",
           mode, *(int *)(st + 0xc), desc_name, *(int *)(st + 0x1c), (void *)info,
           info ? *(int *)(info + 8) : 0, info_name, info ? *(int *)(info + 0x18) : 0);
    const char *name = info_name[0] ? info_name : desc_name;
    if (mode != MODE_SCENARIO || !name[0]) return;
    lstrcpynA(g_cur, name, sizeof g_cur);
    const WlMod *m = mod_of_scenario(g_cur);
    if (m) lstrcpynA(g_cur_mod, m->id, sizeof g_cur_mod);
    wl_log("scenario: running '%s' (%s)", g_cur, g_cur_mod[0] ? g_cur_mod : "not from a mod");
}

const char *wl_scenario_current(void) { return g_cur[0] ? g_cur : NULL; }
const char *wl_scenario_current_mod(void) { return g_cur_mod[0] ? g_cur_mod : NULL; }

// ---- autostart -----------------------------------------------------------------------------
// "Mod/Name.aoe2scenario", "Name.aoe2scenario" or "Name" (extension looked up) -> file name.
// Accepts only files a mod serves or the game folder has. Returns 1 on success.
int wl_scenario_resolve(const char *spec, char *out, size_t cap) {
    out[0] = 0;
    if (!spec || !spec[0]) return 0;
    char mod[64] = "";
    const char *file = spec;
    const char *sl = strpbrk(spec, "/\\");
    if (sl) {
        size_t n = (size_t)(sl - spec);
        if (n >= sizeof mod) return 0;
        memcpy(mod, spec, n);
        mod[n] = 0;
        file = sl + 1;
    }
    if (!file[0] || strpbrk(file, "/\\:")) return 0;
    for (int pass = 0; pass <= (int)(sizeof k_exts / sizeof *k_exts); pass++) {
        char cand[MAX_PATH];
        if (pass == 0) {
            if (!wl_is_scenario_file(file)) continue;
            lstrcpynA(cand, file, sizeof cand);
        } else {
            if (wl_is_scenario_file(file)) break;
            snprintf(cand, sizeof cand, "%s%s", file, k_exts[pass - 1]);
        }
        char p[MAX_PATH];
        if (mod[0]) {
            for (int i = 0; i < g_wl.listed_count; i++) {
                const WlMod *m = &g_wl.mods[i];
                if (!m->enabled || _stricmp(m->id, mod) != 0) continue;
                snprintf(p, sizeof p, "%s\\scenarios\\%s", m->dir, cand);
                if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) {
                    wl_files_add_mod_scenario(m->dir, cand);   // a file saved after the game started
                    lstrcpynA(out, cand, (int)cap);
                    return 1;
                }
            }
        } else {
            snprintf(p, sizeof p, "%s\\resources\\_common\\scenario\\%s", g_wl.game_dir, cand);
            if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES || mod_of_scenario(cand)) {
                lstrcpynA(out, cand, (int)cap);
                return 1;
            }
        }
    }
    return 0;
}

// The two game functions only autostart calls are checked before use (0x6133c0 is hooked by
// gamemodes.c, which checks it; 0x657af0 is hooked there too, so its JMP is accepted and the
// call goes through that hook like the game's own calls do). Bytes from the disassembly of AoK HD.exe 5.8.
static int autostart_bytes_ok(void) {
    static const BYTE b_copy[]    = { 0x55, 0x8b, 0xec, 0x53, 0x8b, 0x5d, 0x08, 0x56, 0x8b, 0xf1 };  // 0x432970
    static const BYTE b_refresh[] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0xae, 0xeb, 0x94, 0x00 };  // 0x657af0
    if (memcmp((const void *)ADDR_STRING_COPY, b_copy, sizeof b_copy) == 0 &&
        (memcmp((const void *)ADDR_SETUP_REFRESH, b_refresh, sizeof b_refresh) == 0 ||
         *(const BYTE *)ADDR_SETUP_REFRESH == 0xe9)) return 1;   // 0xe9: gamemodes.c's detour (wl_hook)
    wl_log("scenario: unexpected exe bytes at 0x432970 / 0x657af0, autostart scenario disabled");
    return 0;
}

// Before the GameSetupScreen is built: Scenario mode and the scenario's file name.
void wl_scenario_prepare_settings(void *settings, const char *file) {
    if (!autostart_bytes_ok()) return;
    typedef void (__thiscall *SetMode_t)(void *settings, int mode);
    typedef void *(__thiscall *StrCopy_t)(void *dst, const GameString *src);
    ((SetMode_t)ADDR_SET_GAME_MODE)(settings, MODE_SCENARIO);
    GameString src = { (char *)file, (int)strlen(file), (int)strlen(file) };
    ((StrCopy_t)ADDR_STRING_COPY)((char *)settings + 0x10, &src);
    // desc+0 is the folder id the file lives in: 0x17 = resources\_common\scenario\ (registered in
    // 0x8250b0; a scenario picked by hand in the game showed desc={23, name, <hash>}). desc+0x10 is
    // derived from the name by the refresh itself (0x657b6c calls 0x43a790 and writes the result
    // back at 0x657c0a); cleared here so a value left from the last scenario of the profile is
    // never taken for this one (seen in a hidden game: 0 -> recomputed by the refresh).
    *(int *)((char *)settings + 0xc) = FOLDER_SCENARIO;
    *(int *)((char *)settings + 0x1c) = 0;
    wl_log("scenario: autostart desc={%d, '%s', %d}", *(int *)((char *)settings + 0xc), file,
           *(int *)((char *)settings + 0x1c));
}

// After the GameSetupScreen exists: let it resolve the scenario (fills +0x430). 1 = resolved.
int wl_scenario_refresh_setup(void *screen, void *settings) {
    typedef void (__thiscall *Refresh_t)(void *screen);
    if (!autostart_bytes_ok()) return 0;
    ((Refresh_t)ADDR_SETUP_REFRESH)(screen);
    void *info = *(void **)((char *)settings + 0x430);
    wl_log("scenario: setup refresh -> info %p", info);
    return info != NULL;
}

// script.c backend (wl_script_set_scenario_fn): 0 = file name, 1 = mod folder; NULL = none.
const char *wl_scenario_info(int what) {
    return what == 1 ? wl_scenario_current_mod() : wl_scenario_current();
}
