// Custom lobby game modes: relocate the game's fixed 12-slot GameMode table
// (0xaf28dc..0xaf290b) to our 64-slot g_mode_table[], append mod-declared
// Random-Map-like GameMode objects at IDs 12..63 in GameMode::init (0x608bf0),
// clamp invalid/removed mode IDs back to 0 (Random Map) in GameSettings::validate
// (0x60f2f0) and GameSettings::set_game_mode (0x6133c0), and append custom modes
// to the lobby dropdown via a 5-byte CALL patch at 0x64b659 right before the
// game's own tooltip loop (0x64b661..0x64b810).
//
// All 48 relocated instruction sites, hook prologues, ret N sizes, and callees
// were verified directly against AoK HD.exe 5.8 (re/FINDINGS.md, "Game mode table").
// Every site's original bytes are checked before writing a single byte; if any
// differs, all mode patches stay off.
//
// Startup order (AGENTS.md rule 5):
// - wl_install_gamemodes() runs in DllMain BEFORE AoK HD.exe's .CRT$XCU static
//   ctor 0x41e400. It only reads mod.json files (C stdio + json.c) and patches
//   code bytes; it never calls into game code or other DLLs.
// - .CRT$XCU (0x41e400) then initializes g_mode_table[0..WL_MODE_CAP-1].
// - WinMain -> 0x81b060 -> 0x608bf0 (GameMode::init) populates slots 0..11 and
//   our post-hook constructs custom GameMode objects into slots 12..12+N-1.
#include "wololoader.h"
#include "json.h"
#include "modsettings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADDR_GAME_NEW          0x8d47df  // __cdecl(size_t) -> void*
#define ADDR_GAME_MEMSET       0x8d62f0  // __cdecl(void*, int, size_t) -> void*
#define ADDR_EMPTY_STR_DESC    0xad0380  // static empty WlGameStr backing buffer
#define ADDR_GAME_PTR          0xaf2c58  // global Game*
#define ADDR_GAMEMODE_INIT     0x608bf0  // __cdecl(void *out) -> void*, plain ret
#define ADDR_GAMEMODE_CTOR     0x608a30  // __thiscall(this, 9 args) -> this, ret 0x24
#define ADDR_SETTINGS_VALIDATE 0x60f2f0  // __thiscall(settings), plain ret
#define ADDR_SET_GAME_MODE     0x6133c0  // __thiscall(settings, int mode), ret 4
#define ADDR_DROPDOWN_UNWRAP   0x426d40  // __cdecl(void *ref_ptr) -> Dropdown*, plain ret
#define ADDR_DROPDOWN_ADD_ITEM 0x47b690  // __thiscall(dd, const char *text, int id), ret 8
#define ADDR_DROPDOWN_CALLSITE 0x64b659  // call 0x426d40 right before tooltip loop in 0x64a670

typedef struct {
    char *data;
    int   len;
    int   cap;
} WlGameStr;

typedef struct {
    BYTE      is_localized;
    BYTE      pad[3];
    int       string_id;
    WlGameStr str;
} WlLocalizedStr;

typedef struct {
    int *begin;
    int *end;
    int *cap;
} WlVecInt;

// What a player keeps of the start the random map gives it (Town Center, villagers, scout), see
// wl_gamemode_clear_enemy_start. kind: WL_START_DEFAULT keeps everything, NO_TC removes the Town
// Center (and its annex parts), NOTHING removes every object, LIST removes objects of the unit ids.
enum { WL_START_DEFAULT = 0, WL_START_NO_TC, WL_START_NOTHING, WL_START_LIST };
#define WL_START_MAX_IDS 32
typedef struct {
    int   kind;
    int   n;
    short ids[WL_START_MAX_IDS];
} WlStartRule;

typedef struct {
    int  id;                // assigned engine mode ID (12..63)
    char mod[64];           // declaring mod folder ID
    char key[64];           // mod.json "id" (returned by Lua Game.Mode())
    char name[128];         // display name (UTF-8 sanitized)
    char description[512];  // lobby dropdown tooltip (UTF-8 sanitized)
    int  script_event;      // mod.json "script_event" flag
    int  one_team;          // mod.json "teams": "all" -> every player on one team (single player)
    int  enemy_player;      // mod.json "enemy_player": true -> an extra computer player on its own team
    int  enemy_no_start;    // the enemy's start rule is set (mod.json "enemy_start"), see start_player/start_enemy
    WlStartRule start_player; // mod.json "player_start": what every player keeps of the map start (see wl_gamemode_clear_enemy_start)
    WlStartRule start_enemy;  // mod.json "enemy_start" (with "enemy_player"): the same for the mode's enemy
    int  reveal_map;        // mod.json "reveal_map": true -> settings+0x9c (mVisibility, autostart.c) = 2 All Visible at start
    int  default_visibility; // mod.json "default_visibility": "normal"/"explored"/"all" -> set when the mode is picked (-1 = none)
    int  player_count;      // mod.json "player_count": 2..8 -> force exact player count in SP lobby (0 = unchanged)
    int  no_auto_defeat;    // mod.json "no_auto_defeat": true -> ignore engine defeat check (Lua p:Defeat still works)
    int  defeat_grace_ms;   // mod.json "defeat_grace" (seconds): the engine defeat check is ignored for this long after the start
    int  map_type;          // mod.json "map": {"base": ...}: built-in map forced at start (0 = none)
    char map_file[32];      // that map's script file name ("Arena.rms"), served from map_script
    char map_script[MAX_PATH]; // mod.json "map": {"script": ...}: the mod's .rms (full path)
    int  map_min_size;      // mod.json "map": {"min_size": ...}: smallest map size index (0 = Tiny .. 6), -1 = any
    int  map_lock;          // mod.json "map": {"lock": true} or "map_lock": true: hide map (and size if min_size set) in lobby
    char map_custom[64];    // that script's file name without ".rms": picked as a Custom map in the lobby
    // mod.json "music": the mode's own music, played at the start of its matches (wl_gamemode_music_start)
    int  music_n;
    char music[12][160];    // track paths relative to the mod folder
    int  music_shuffle;
    char music_setting[48]; // the mod's bool setting that switches it off ("" = always on)
} WlCustomMode;

typedef char (__thiscall *SetupStart_t)(void *screen);
#define ADDR_SETUP_START 0x655180   // GameSetupScreen::start_clicked, see hook_setup_start
static SetupStart_t g_orig_setup_start;
static char __fastcall hook_setup_start(void *screen, void *edx);
typedef void (__thiscall *ScreenChanged_t)(void *screen);
static ScreenChanged_t g_orig_screen_changed;
static void __fastcall hook_screen_changed(void *screen, void *edx);
static ScreenChanged_t g_orig_sp_lobby_ui;
static ScreenChanged_t g_orig_mp_lobby_ui;
static void __fastcall hook_mp_lobby_ui(void *screen, void *edx);
static void __fastcall hook_sp_lobby_ui(void *screen, void *edx);
typedef void (__thiscall *SetStatus_t)(void *player, int status);
static SetStatus_t g_orig_set_status;
static void __fastcall hook_set_status(void *player, void *edx, int status);

// Relocated backing table replacing AoK HD.exe's static RefPtr<GameMode>[12] at 0xaf28dc.
// Zero-initialized in DLL .bss; .CRT$XCU (0x41e400) constructs all 64 slots and
// 0x60a200 / 0x9a8450 tear down all 64 slots cleanly at shutdown.
static void *g_mode_table[WL_MODE_CAP];

static WlCustomMode g_modes[WL_MODE_MAX_CUSTOM];
static int g_mode_count;
static int g_modes_inited;
static int g_modes_installed;

typedef void *(__cdecl *GameNew_t)(size_t size);
typedef void *(__cdecl *GameMemset_t)(void *dst, int val, size_t size);
typedef void *(__cdecl *GameModeInit_t)(void *out);
typedef void *(__thiscall *GameModeCtor_t)(
    void *self, int id, int is_scenario, int field_40, int is_rm_like, int elo_type,
    const WlVecInt *sp_victories, const WlVecInt *mp_victories,
    const WlLocalizedStr *name, const WlLocalizedStr *tooltip);
typedef void (__thiscall *SettingsValidate_t)(void *settings);
typedef void (__thiscall *SetGameMode_t)(void *settings, int mode);
typedef void *(__cdecl *Unwrap_t)(void *ref_ptr);
typedef void (__thiscall *DropdownAddItem_t)(void *dd, const char *text, int id);
typedef void (__thiscall *DeleteThis_t)(void *obj);

static GameModeInit_t     g_orig_gamemode_init;
static SettingsValidate_t g_orig_settings_validate;
static SetGameMode_t      g_orig_set_game_mode;

// Replace any byte not part of a valid UTF-8 sequence with '?' so the game's
// UTF-8 decoder (0x444e40) never hangs on malformed text.
static void sanitize_utf8(char *s) {
    unsigned char *p = (unsigned char *)s;
    while (*p) {
        int n = (*p < 0x80) ? 1 : ((*p & 0xe0) == 0xc0 && *p >= 0xc2) ? 2
              : ((*p & 0xf0) == 0xe0) ? 3 : ((*p & 0xf8) == 0xf0 && *p <= 0xf4) ? 4 : 0;
        int ok = n > 0;
        for (int i = 1; ok && i < n; i++) ok = (p[i] & 0xc0) == 0x80;
        if (!ok) { *p++ = '?'; continue; }
        p += n;
    }
}

static int cmp_mod_ptr(const void *a, const void *b) {
    const WlMod *ma = *(const WlMod *const *)a;
    const WlMod *mb = *(const WlMod *const *)b;
    int r = _stricmp(ma->id, mb->id);
    return r ? r : strcmp(ma->id, mb->id);
}

// mod.json "player_start" / "enemy_start": true or "default" (keep the map start), false or
// "nothing" (remove all of it), "no_town_center" (only the Town Center), or a list of unit ids
// to remove ([83, 293, 448] = villagers and scout). Returns 1 when the rule removes anything.
static int parse_start_rule(const WlJsonVal *v, WlStartRule *r, const char *mod, const char *key,
                            const char *field) {
    memset(r, 0, sizeof *r);
    if (!v || v->type == WL_JSON_NULL) return 0;
    if (v->type == WL_JSON_BOOL) {
        r->kind = wl_json_is_true(v) ? WL_START_DEFAULT : WL_START_NOTHING;
    } else if (v->type == WL_JSON_STRING) {
        const char *s = wl_json_str(v, "");
        if (!_stricmp(s, "default") || !_stricmp(s, "all")) r->kind = WL_START_DEFAULT;
        else if (!_stricmp(s, "nothing") || !_stricmp(s, "none")) r->kind = WL_START_NOTHING;
        else if (!_stricmp(s, "no_town_center")) r->kind = WL_START_NO_TC;
        else wl_log("gamemodes: %s: '%s' \"%s\": unknown value '%s' (default, no_town_center, nothing "
                    "or a list of unit ids), the map start is kept", mod, key, field, s);
    } else if (v->type == WL_JSON_ARRAY) {
        size_t n = wl_json_len(v);
        for (size_t i = 0; i < n && r->n < WL_START_MAX_IDS; i++) {
            const WlJsonVal *e = wl_json_at(v, i);
            int id = e && e->type == WL_JSON_NUMBER ? (int)wl_json_num(e, -1) : -1;
            if (id >= 0 && id < 32768) r->ids[r->n++] = (short)id;
        }
        r->kind = r->n ? WL_START_LIST : WL_START_DEFAULT;
    }
    return r->kind != WL_START_DEFAULT;
}

// Scan enabled mods in deterministic sorted mod-folder order, then declaration
// order within each mod's mod.json "game_modes" array. Pure file/JSON I/O (safe
// inside DllMain, AGENTS.md rule 5).
static void scan_mod_game_modes(void) {
    g_mode_count = 0;
    const WlMod *enabled[WL_MAX_MODS];
    int n_en = 0;
    for (int i = 0; i < g_wl.listed_count; i++) {
        if (g_wl.mods[i].enabled) enabled[n_en++] = &g_wl.mods[i];
    }
    if (n_en > 1) qsort(enabled, (size_t)n_en, sizeof *enabled, cmp_mod_ptr);

    for (int mi = 0; mi < n_en; mi++) {
        const WlMod *m = enabled[mi];
        char path[MAX_PATH], err[128] = "";
        snprintf(path, sizeof path, "%s\\mod.json", m->dir);
        char *text = wl_read_file(path, NULL);
        if (!text) continue;
        WlJsonVal *root = wl_json_parse(text, err, sizeof err);
        free(text);
        if (!root) {
            wl_log("gamemodes: %s: JSON error: %s", path, err);
            continue;
        }
        const WlJsonVal *arr = wl_json_get(root, "game_modes");
        size_t len = wl_json_len(arr);
        for (size_t j = 0; j < len; j++) {
            const WlJsonVal *item = wl_json_at(arr, j);
            if (!item || item->type != WL_JSON_OBJECT) continue;
            const char *key = wl_json_str(wl_json_get(item, "id"), NULL);
            if (!key || !key[0]) {
                wl_log("gamemodes: %s: game_modes[%u] missing non-empty 'id', skipped", m->id, (unsigned)j);
                continue;
            }
            int dup = 0;
            for (int k = 0; k < g_mode_count; k++) {
                if (strcmp(g_modes[k].key, key) == 0) { dup = 1; break; }
            }
            if (dup) {
                wl_log("gamemodes: %s: duplicate game mode id '%s', skipped", m->id, key);
                continue;
            }
            if (g_mode_count >= WL_MODE_MAX_CUSTOM) {
                wl_log("gamemodes: limit %d reached, skipping '%s' from %s", WL_MODE_MAX_CUSTOM, key, m->id);
                break;
            }
            const char *name = wl_json_str(wl_json_get(item, "name"), NULL);
            if (!name || !name[0]) name = key;
            const char *desc = wl_json_str(wl_json_get(item, "description"), "");
            const WlJsonVal *se = wl_json_get(item, "script_event");
            int script_ev = se ? wl_json_is_true(se) : 1;

            WlCustomMode *cm = &g_modes[g_mode_count];
            memset(cm, 0, sizeof *cm);
            cm->id = WL_MODE_VANILLA_COUNT + g_mode_count;
            snprintf(cm->mod, sizeof cm->mod, "%s", m->id);
            snprintf(cm->key, sizeof cm->key, "%s", key);
            snprintf(cm->name, sizeof cm->name, "%s", name);
            snprintf(cm->description, sizeof cm->description, "%s", desc ? desc : "");
            sanitize_utf8(cm->name);
            sanitize_utf8(cm->description);
            cm->script_event = script_ev;
            const char *teams = wl_json_str(wl_json_get(item, "teams"), "");
            cm->one_team = teams && _stricmp(teams, "all") == 0;
            cm->enemy_player = wl_json_is_true(wl_json_get(item, "enemy_player"));
            {   // "player_start": what every player keeps of its map start (default: everything);
                // "enemy_start": the same for the enemy (false = nothing; left out = like the players)
                parse_start_rule(wl_json_get(item, "player_start"), &cm->start_player, m->id, key, "player_start");
                const WlJsonVal *es = wl_json_get(item, "enemy_start");
                cm->enemy_no_start = cm->enemy_player && es &&
                    parse_start_rule(es, &cm->start_enemy, m->id, key, "enemy_start");
            }
            cm->reveal_map = wl_json_is_true(wl_json_get(item, "reveal_map"));
            {   // Reveal Map ids 0 Normal (fog of war), 1 Explored, 2 All Visible (autostart.c, 0x64d890..)
                const char *dv = wl_json_str(wl_json_get(item, "default_visibility"), "");
                cm->default_visibility = !_stricmp(dv, "normal") ? 0 : !_stricmp(dv, "explored") ? 1 : !_stricmp(dv, "all") ? 2 : -1;
            }
            {   // "music": "a.mp3" | ["a.mp3", "b.mp3"] | { "tracks": ..., "shuffle": bool, "setting": "id" }
                const WlJsonVal *mu = wl_json_get(item, "music");
                const WlJsonVal *tr = mu;
                if (mu && mu->type == WL_JSON_OBJECT) {
                    tr = wl_json_get(mu, "tracks");
                    cm->music_shuffle = wl_json_is_true(wl_json_get(mu, "shuffle"));
                    snprintf(cm->music_setting, sizeof cm->music_setting, "%s", wl_json_str(wl_json_get(mu, "setting"), ""));
                }
                if (tr && tr->type == WL_JSON_STRING) {
                    snprintf(cm->music[0], sizeof cm->music[0], "%s", tr->u.str);
                    cm->music_n = 1;
                } else if (tr && tr->type == WL_JSON_ARRAY) {
                    for (size_t k = 0; k < wl_json_len(tr) && cm->music_n < 12; k++) {
                        const char *t = wl_json_str(wl_json_at(tr, k), NULL);
                        if (t && t[0] && !strstr(t, "..")) snprintf(cm->music[cm->music_n++], sizeof cm->music[0], "%s", t);
                    }
                }
                if (cm->music_n) wl_log("gamemodes: '%s': %d music track(s)%s", key, cm->music_n, cm->music_shuffle ? ", shuffled" : "");
            }
            int pc = (int)wl_json_num(wl_json_get(item, "player_count"), 0);
            cm->player_count = (pc >= 2 && pc <= 8) ? pc : 0;
            cm->no_auto_defeat = wl_json_is_true(wl_json_get(item, "no_auto_defeat"));
            { int dg = (int)wl_json_num(wl_json_get(item, "defeat_grace"), 0);
              cm->defeat_grace_ms = (dg > 0 && dg <= 120) ? dg * 1000 : 0; }

            // "map": {"base": "arena", "script": "maps/X.rms"}: the mode plays on its own random map.
            // A custom .rms cannot be picked by name yet (the settings field for it is not mapped,
            // re/research/custom_rms.md), so the mode forces a built-in map type and, while this
            // mode is the current one, the game's script file of that map is served from the mod.
            const WlJsonVal *mp = wl_json_get(item, "map");
            if (mp && mp->type == WL_JSON_OBJECT) {
                const char *base = wl_json_str(wl_json_get(mp, "base"), "");
                const char *script = wl_json_str(wl_json_get(mp, "script"), "");
                // Map size indices as in autostart.c (string id 0x2973 + size, 0x7d4540)
                static const char *k_sizes[] = { "tiny", "small", "medium", "normal", "large", "giant", "ludikris" };
                const char *ms = wl_json_str(wl_json_get(mp, "min_size"), "");
                cm->map_min_size = -1;
                for (int z = 0; z < 7; z++) if (ms && _stricmp(ms, k_sizes[z]) == 0) cm->map_min_size = z;
                // Map type ids: MAPTYPE_* static init 0x418de0..0x41a600 (same table as autostart.c);
                // file names: resources\_common\drs\gamedata_x2\*.rms of the game.
                static const struct { const char *name; int id; const char *file; } k_base[] = {
                    { "arabia", 9, "Arabia.rms" }, { "fortress", 16, "Fortress.rms" },
                    { "arena", 29, "Arena.rms" }, { "nomad", 33, "nomad.rms" },
                };
                for (size_t b = 0; b < sizeof k_base / sizeof *k_base; b++) {
                    if (base && _stricmp(base, k_base[b].name) == 0) {
                        cm->map_type = k_base[b].id;
                        snprintf(cm->map_file, sizeof cm->map_file, "%s", k_base[b].file);
                    }
                }
                if (script && script[0]) {
                    const char *b = strrchr(script, '/'), *b2 = strrchr(script, '\\');
                    if (b2 > b) b = b2;
                    snprintf(cm->map_custom, sizeof cm->map_custom, "%s", b ? b + 1 : script);
                    char *dot = strrchr(cm->map_custom, '.');
                    if (dot && _stricmp(dot, ".rms") == 0) *dot = 0;
                }
                if (script && script[0] && cm->map_type) {
                    snprintf(cm->map_script, sizeof cm->map_script, "%s\\%s", m->dir, script);
                    for (char *c = cm->map_script; *c; c++) if (*c == '/') *c = '\\';
                    if (GetFileAttributesA(cm->map_script) == INVALID_FILE_ATTRIBUTES) {
                        wl_log("gamemodes: '%s': map script %s not found", key, cm->map_script);
                        cm->map_script[0] = 0;
                    }
                } else if (!cm->map_type) {
                    wl_log("gamemodes: '%s': unknown map base '%s' (arabia, fortress, arena, nomad)", key, base ? base : "");
                }
                cm->map_lock = wl_json_is_true(wl_json_get(mp, "lock"));
            }
            if (wl_json_is_true(wl_json_get(item, "map_lock"))) cm->map_lock = 1;

            // Register display name & tooltip in civs.c's 0x448370 string hook.
            wl_civs_set_mode_string(g_mode_count * 2, cm->name);
            wl_civs_set_mode_string(g_mode_count * 2 + 1, cm->description);
            wl_log("gamemodes: id %d = '%s' (\"%s\", mod %s)", cm->id, cm->key, cm->name, cm->mod);
            g_mode_count++;
        }
        wl_json_free(root);
    }
}

// Mirrors 0x608bf0's RefPtr release before writing a slot.
static void release_mode_slot(int id) {
    if (id < 0 || id >= WL_MODE_CAP) return;
    void *old = g_mode_table[id];
    if (!old) return;
    g_mode_table[id] = NULL;
    int *rc = (int *)((char *)old + 4);
    if (--(*rc) == 0) {
        DeleteThis_t del = (DeleteThis_t)(*(void ***)old)[0];
        del(old);
    }
}

// Allocate and construct one Random-Map-like GameMode (0x5c bytes) on the game heap.
static void *create_custom_gamemode(int id, int name_sid, int tip_sid) {
    // Same victory types as Random Map (0): Standard(9), Conquest(1), Time(7), Score(8), LMS(11).
    static int rm_victories[5] = { 9, 1, 7, 8, 11 };
    WlVecInt vic = { rm_victories, rm_victories + 5, rm_victories + 5 };
    WlLocalizedStr name = { 1, {0, 0, 0}, name_sid, { (char *)ADDR_EMPTY_STR_DESC, 0, 0 } };
    WlLocalizedStr tip  = { 1, {0, 0, 0}, tip_sid,  { (char *)ADDR_EMPTY_STR_DESC, 0, 0 } };

    void *mem = ((GameNew_t)ADDR_GAME_NEW)(0x5c);
    if (!mem) return NULL;
    ((GameMemset_t)ADDR_GAME_MEMSET)(mem, 0, 0x5c);

    // Same flags as Random Map (0): is_scenario=0, field_40=1, is_rm_like=1, elo_type=1.
    // elo_type=1 ensures 0x7d34f0 returns "STAT_ELO_RM" (non-NULL) for Steam helpers;
    // modded games are already marked unranked by 0x5df660 before reading elo_type.
    void *obj = ((GameModeCtor_t)ADDR_GAMEMODE_CTOR)(mem, id, 0, 1, 1, 1, &vic, &vic, &name, &tip);
    if (obj) *(int *)((char *)obj + 4) = 1;  // initial RefPtr count for g_mode_table[id]
    return obj;
}

// Hook on GameMode::init (0x608bf0): __cdecl(void *out), returns out in eax.
static void *__cdecl hook_gamemode_init(void *out) {
    void *ret = g_orig_gamemode_init(out);
    g_modes_inited = 1;
    int built = 0;
    for (int i = 0; i < g_mode_count; i++) {
        int id = WL_MODE_VANILLA_COUNT + i;
        int name_sid = WL_MODE_SID_BASE + i * 2;
        int tip_sid  = WL_MODE_SID_BASE + i * 2 + 1;
        release_mode_slot(id);
        void *obj = create_custom_gamemode(id, name_sid, tip_sid);
        if (obj) {
            g_mode_table[id] = obj;
            built++;
        } else {
            wl_log("gamemodes: failed to allocate GameMode for id %d ('%s')", id, g_modes[i].key);
        }
    }
    wl_log("gamemodes: constructed %d/%d custom GameMode object(s)", built, g_mode_count);
    return ret;
}

// Hook on GameSettings::validate (0x60f2f0): __thiscall(settings), plain ret, void.
// Clamps out-of-range or unloaded mode IDs (e.g. saved in a profile after disabling
// a mod) back to 0 (Random Map) so 0x60f3a0 never dereferences a NULL slot.
static void __fastcall hook_settings_validate(void *settings, void *edx) {
    (void)edx;
    if (settings) {
        int *pm = (int *)((char *)settings + 0xac);
        int m = *pm;
        if (m < 0 || m >= WL_MODE_CAP || (g_modes_inited && !g_mode_table[m])) {
            wl_log("gamemodes: validate clamped mode %d -> 0", m);
            *pm = 0;
        }
    }
    g_orig_settings_validate(settings);
}

// Hook on GameSettings::set_game_mode (0x6133c0): __thiscall(settings, int mode), ret 4.
// Protects savegame/replay load (0x68df70) and network settings packets when a mod
// is no longer loaded.
static void __fastcall hook_set_game_mode(void *settings, void *edx, int mode) {
    (void)edx;
    if (mode < 0 || mode >= WL_MODE_CAP || (g_modes_inited && !g_mode_table[mode])) {
        wl_log("gamemodes: set_game_mode clamped mode %d -> 0", mode);
        mode = 0;
    }
    g_orig_set_game_mode(settings, mode);
}

// CALL patch at 0x64b659 (replaces `call 0x426d40` inside GameSetupScreen::init_controls
// 0x64a670, right after the last vanilla mode item and right before the tooltip loop
// at 0x64b661..0x64b810). Appends custom modes so the vanilla loop attaches their tooltips.
static void *__cdecl hook_append_dropdown_modes(void *ref_ptr) {
    void *dd = ((Unwrap_t)ADDR_DROPDOWN_UNWRAP)(ref_ptr);
    if (dd) {
        for (int i = 0; i < g_mode_count; i++) {
            int id = WL_MODE_VANILLA_COUNT + i;
            if (!g_mode_table[id]) continue;
            ((DropdownAddItem_t)ADDR_DROPDOWN_ADD_ITEM)(dd, g_modes[i].name, id);
        }
    }
    return dd;
}

// ---- Table relocation patch table (48 verified instructions) ---------------

enum {
    PATCH_IMM8_CAP,   // 1-byte signed imm8 count -> WL_MODE_CAP
    PATCH_IMM32_CAP,  // 4-byte imm32 count -> WL_MODE_CAP
    PATCH_ADDR_SLOT   // 4-byte address operand -> (DWORD)&g_mode_table[slot]
};

typedef struct {
    DWORD va;
    BYTE  len;
    BYTE  orig[8];
    BYTE  patch_off;
    BYTE  kind;
    BYTE  slot;       // for PATCH_ADDR_SLOT: slot index into g_mode_table
} ModePatch;

static const ModePatch k_table_patches[] = {
    // A. Static ctor (0x41e400), EH unwind (0x93ee70), atexit dtor (0x9a8450), shutdown (0x60a200)
    { 0x41e42c, 2, { 0x6a, 0x0c },                         1, PATCH_IMM8_CAP,  0 },
    { 0x41e430, 5, { 0x68, 0xdc, 0x28, 0xaf, 0x00 },       1, PATCH_ADDR_SLOT, 0 },
    { 0x93ee75, 2, { 0x6a, 0x0c },                         1, PATCH_IMM8_CAP,  0 },
    { 0x93ee79, 5, { 0x68, 0xdc, 0x28, 0xaf, 0x00 },       1, PATCH_ADDR_SLOT, 0 },
    { 0x9a847e, 2, { 0x6a, 0x0c },                         1, PATCH_IMM8_CAP,  0 },
    { 0x9a8482, 5, { 0x68, 0xdc, 0x28, 0xaf, 0x00 },       1, PATCH_ADDR_SLOT, 0 },
    { 0x60a243, 5, { 0xbf, 0x0c, 0x00, 0x00, 0x00 },       1, PATCH_IMM32_CAP, 0 },
    { 0x60a248, 5, { 0xbe, 0xdc, 0x28, 0xaf, 0x00 },       1, PATCH_ADDR_SLOT, 0 },

    // B. Per-mode slot read/write pairs in GameMode::init (0x608bf0), slots 0..11
    { 0x608d5c, 6, { 0x8b, 0x0d, 0xdc, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 0 },
    { 0x608d70, 6, { 0x89, 0x35, 0xdc, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 0 },
    { 0x608f1b, 6, { 0x8b, 0x0d, 0xe0, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 1 },
    { 0x608f2f, 6, { 0x89, 0x35, 0xe0, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 1 },
    { 0x60910e, 6, { 0x8b, 0x0d, 0xe4, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 2 },
    { 0x609122, 6, { 0x89, 0x35, 0xe4, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 2 },
    { 0x6092c1, 6, { 0x8b, 0x0d, 0xe8, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 3 },
    { 0x6092d5, 6, { 0x89, 0x35, 0xe8, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 3 },
    { 0x609470, 6, { 0x8b, 0x0d, 0xec, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 4 },
    { 0x609484, 6, { 0x89, 0x35, 0xec, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 4 },
    { 0x6095f0, 6, { 0x8b, 0x0d, 0xf0, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 5 },
    { 0x609604, 6, { 0x89, 0x35, 0xf0, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 5 },
    { 0x6097c7, 6, { 0x8b, 0x0d, 0xf4, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 6 },
    { 0x6097db, 6, { 0x89, 0x35, 0xf4, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 6 },
    { 0x609977, 6, { 0x8b, 0x0d, 0xf8, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 7 },
    { 0x60998b, 6, { 0x89, 0x35, 0xf8, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 7 },
    { 0x609b22, 6, { 0x8b, 0x0d, 0xfc, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 8 },
    { 0x609b36, 6, { 0x89, 0x35, 0xfc, 0x28, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 8 },
    { 0x609d18, 6, { 0x8b, 0x0d, 0x00, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 9 },
    { 0x609d2c, 6, { 0x89, 0x35, 0x00, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 9 },
    { 0x609ee4, 6, { 0x8b, 0x0d, 0x04, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 10 },
    { 0x609ef8, 6, { 0x89, 0x35, 0x04, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 10 },
    { 0x60a0f6, 6, { 0x8b, 0x0d, 0x08, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 11 },
    { 0x60a10a, 6, { 0x89, 0x35, 0x08, 0x29, 0xaf, 0x00 }, 2, PATCH_ADDR_SLOT, 11 },

    // C. All 15 indexed table reads + 1 direct slot-5 read (0x7311b9)
    { 0x522757, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x567281, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x5b6a90, 7, { 0x8b, 0x3c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x5df7e2, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x60d00d, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x60dddd, 7, { 0x8b, 0x04, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x60f0aa, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x60f3a0, 7, { 0x8b, 0x34, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x6133fe, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x64b6ab, 7, { 0x8b, 0x04, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x65b67d, 7, { 0x8b, 0x34, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x70252e, 7, { 0x8b, 0x04, 0x8d, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x7311b9, 6, { 0x8b, 0x0d, 0xf0, 0x28, 0xaf, 0x00 },       2, PATCH_ADDR_SLOT, 5 },
    { 0x76a75b, 7, { 0x8b, 0x3c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x7d347f, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
    { 0x7d3529, 7, { 0x8b, 0x0c, 0x85, 0xdc, 0x28, 0xaf, 0x00 }, 3, PATCH_ADDR_SLOT, 0 },
};

static int check_bytes(DWORD va, const BYTE *exp, size_t len, const char *label) {
    if (memcmp((const void *)va, exp, len) == 0) return 1;
    const BYTE *got = (const BYTE *)va;
    char ebuf[48] = "", gbuf[48] = "";
    for (size_t i = 0; i < len && i < 12; i++) {
        snprintf(ebuf + strlen(ebuf), sizeof ebuf - strlen(ebuf), "%s%02x", i ? " " : "", exp[i]);
        snprintf(gbuf + strlen(gbuf), sizeof gbuf - strlen(gbuf), "%s%02x", i ? " " : "", got[i]);
    }
    wl_log("gamemodes: byte mismatch at 0x%08lx (%s): expected [%s], got [%s]",
           (unsigned long)va, label, ebuf, gbuf);
    return 0;
}

static int verify_all_sites(void) {
    for (size_t i = 0; i < sizeof k_table_patches / sizeof k_table_patches[0]; i++) {
        const ModePatch *p = &k_table_patches[i];
        if (!check_bytes(p->va, p->orig, p->len, "table ref")) return 0;
    }
    static const BYTE b_init[]     = { 0x55, 0x8b, 0xec, 0x6a, 0xff };
    static const BYTE b_ctor[]     = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0xda, 0xed, 0x93, 0x00 };
    static const BYTE b_validate[] = { 0x55, 0x8b, 0xec, 0x6a, 0xff };
    static const BYTE b_setmode[]  = { 0x55, 0x8b, 0xec, 0x6a, 0xff };
    static const BYTE b_callsite[] = { 0xe8, 0xe2, 0xb6, 0xdd, 0xff };
    static const BYTE b_unwrap[]   = { 0x55, 0x8b, 0xec, 0x8b, 0x45, 0x08, 0x5d, 0xc3 };
    static const BYTE b_additem[]  = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x58, 0x06, 0x91, 0x00 };

    if (!check_bytes(ADDR_GAMEMODE_INIT, b_init, sizeof b_init, "GameMode::init")) return 0;
    if (!check_bytes(ADDR_GAMEMODE_CTOR, b_ctor, sizeof b_ctor, "GameMode::ctor")) return 0;
    if (!check_bytes(ADDR_SETTINGS_VALIDATE, b_validate, sizeof b_validate, "GameSettings::validate")) return 0;
    if (!check_bytes(ADDR_SET_GAME_MODE, b_setmode, sizeof b_setmode, "GameSettings::set_game_mode")) return 0;
    if (!check_bytes(ADDR_DROPDOWN_CALLSITE, b_callsite, sizeof b_callsite, "dropdown call 0x426d40")) return 0;
    if (!check_bytes(ADDR_DROPDOWN_UNWRAP, b_unwrap, sizeof b_unwrap, "RefPtr::unwrap")) return 0;
    if (!check_bytes(ADDR_DROPDOWN_ADD_ITEM, b_additem, sizeof b_additem, "Dropdown::add_item")) return 0;
    return 1;
}

static int apply_table_patches(void) {
    HANDLE proc = GetCurrentProcess();
    for (size_t i = 0; i < sizeof k_table_patches / sizeof k_table_patches[0]; i++) {
        const ModePatch *p = &k_table_patches[i];
        BYTE *dst = (BYTE *)(p->va + p->patch_off);
        size_t wlen = (p->kind == PATCH_IMM8_CAP) ? 1 : 4;
        DWORD old = 0;
        if (!VirtualProtect(dst, wlen, PAGE_EXECUTE_READWRITE, &old)) {
            wl_log("gamemodes: VirtualProtect failed at 0x%08lx", (unsigned long)p->va);
            return 0;
        }
        if (p->kind == PATCH_IMM8_CAP) {
            *dst = (BYTE)WL_MODE_CAP;
        } else if (p->kind == PATCH_IMM32_CAP) {
            DWORD v = (DWORD)WL_MODE_CAP;
            memcpy(dst, &v, 4);
        } else {
            DWORD v = (DWORD)&g_mode_table[p->slot];
            memcpy(dst, &v, 4);
        }
        VirtualProtect(dst, wlen, old, &old);
        FlushInstructionCache(proc, dst, wlen);
    }
    return 1;
}

void wl_install_gamemodes(void) {
    if (g_modes_installed) return;
    scan_mod_game_modes();

    // Verify every single patched instruction and callee before writing a byte.
    if (!verify_all_sites()) {
        wl_log("gamemodes: verification failed, all mode patches left off");
        g_mode_count = 0;
        return;
    }

    if (!apply_table_patches()) {
        wl_log("gamemodes: table relocation failed");
        g_mode_count = 0;
        return;
    }

    // 55 8b ec 6a ff = push ebp; mov ebp,esp; push -1 (5 bytes, no relocs)
    g_orig_gamemode_init = (GameModeInit_t)wl_hook(ADDR_GAMEMODE_INIT, hook_gamemode_init, 5);
    // 56 57 8b f9 be 01 00 00 00 = push esi; push edi; mov edi,ecx; mov esi,1 (9 bytes, no rel)
    g_orig_setup_start = (SetupStart_t)wl_hook(ADDR_SETUP_START, hook_setup_start, 9);
    {
        static const BYTE exp2[10] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0xae, 0xeb, 0x94, 0x00 };
        if (memcmp((void *)0x657af0, exp2, sizeof exp2) == 0)
            g_orig_screen_changed = (ScreenChanged_t)wl_hook(0x657af0, hook_screen_changed, 10);
        else
            wl_log("gamemodes: 0x657af0 bytes differ, mode maps are not locked in the lobby");
    }
    {
        static const BYTE exp3[10] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x29, 0xf9, 0x94, 0x00 };
        static const BYTE exp4[7] = { 0x55, 0x8b, 0xec, 0x51, 0x53, 0x8b, 0xd9 };
        static const BYTE exp5[8] = { 0x56, 0x8b, 0xf1, 0xe8, 0xc8, 0xed, 0xff, 0xff };
        if (memcmp((void *)0x65efb0, exp4, sizeof exp4) == 0 && memcmp((void *)0x656fa0, exp5, sizeof exp5) == 0)
            g_orig_mp_lobby_ui = (ScreenChanged_t)wl_hook(0x65efb0, hook_mp_lobby_ui, 7);
        else
            wl_log("gamemodes: 0x65efb0 / 0x656fa0 bytes differ, multiplayer lobby rules skipped");
        if (memcmp((void *)0x65a640, exp3, sizeof exp3) == 0)
            g_orig_sp_lobby_ui = (ScreenChanged_t)wl_hook(0x65a640, hook_sp_lobby_ui, 10);
        else
            wl_log("gamemodes: 0x65a640 bytes differ, map_lock UI hide skipped");
    }
    {
        static const BYTE exp[10] = { 0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0xe1, 0xbf, 0x96, 0x00 };
        if (memcmp((void *)0x748a40, exp, sizeof exp) == 0)
            g_orig_set_status = (SetStatus_t)wl_hook(0x748a40, hook_set_status, 10);
        else
            wl_log("gamemodes: set_game_status 0x748a40 bytes differ, enemy player not protected");
    }
    if (!g_orig_setup_start) wl_log("gamemodes: Start hook failed (one-team modes keep the lobby teams)");
    g_orig_settings_validate = (SettingsValidate_t)wl_hook(ADDR_SETTINGS_VALIDATE, hook_settings_validate, 5);
    g_orig_set_game_mode = (SetGameMode_t)wl_hook(ADDR_SET_GAME_MODE, hook_set_game_mode, 5);
    // e8 e2 b6 dd ff = call 0x426d40 (5 bytes)
    BOOL dd_ok = wl_patch_call(ADDR_DROPDOWN_CALLSITE, hook_append_dropdown_modes, 5);

    if (!g_orig_gamemode_init || !g_orig_settings_validate || !g_orig_set_game_mode || !dd_ok) {
        wl_log("gamemodes: one or more hooks failed (init=%p val=%p set=%p dd=%d)",
               (void *)g_orig_gamemode_init, (void *)g_orig_settings_validate,
               (void *)g_orig_set_game_mode, (int)dd_ok);
        return;
    }
    g_modes_installed = 1;
    wl_log("gamemodes: table relocated to %p (cap %d, %d custom mode(s))",
           (void *)g_mode_table, WL_MODE_CAP, g_mode_count);
}

const char *wl_gamemode_key_by_id(int mode_id) {
    if (!g_modes_installed) return NULL;
    int idx = mode_id - WL_MODE_VANILLA_COUNT;
    if (idx < 0 || idx >= g_mode_count) return NULL;
    if (!g_mode_table[mode_id]) return NULL;
    return g_modes[idx].key;
}

// Mode id (12..) of a custom mode key such as "last_stand", or -1.
int wl_gamemode_id_by_key(const char *key);

// ---- "teams": "all" ---------------------------------------------------------------------------
// GameSetupScreen::start_clicked 0x655180 (__thiscall(screen) -> BYTE, plain ret; the Start button
// and autostart.c call it). Before it validates and launches, a one-team mode puts every open
// player slot on team 1 (value 2): PlayerSlot = settings + 0xb0 + i*0x68, +0x00 team (0 = none),
// +0x54 status (2 human, 4 computer) (re/FINDINGS.md GameSettings fields). Single player only:
// in multiplayer the lobby syncs teams over the network, so a local change here would desync.
// ---- "map": the mode's own map as the only lobby map -------------------------------------------
// GameSetupScreen keeps the Custom map list (one entry per .rms of random-map-scripts, mod files
// included through files.c's listing hook) as a vector of entry pointers at screen+0x88c/+0x890.
// 0x658ab0 GameSetupScreen::set_map_style __thiscall(screen, int style), ret 4 (0x658ca3); style 2
// (Custom) takes the FIRST entry (0x658b0d mov edi,[edi]), sets map type 0x3b (0x658b16..0x658b1c)
// and copies the entry into the settings: entry+0x10 string -> settings+0x24, entry+0x24 string ->
// settings+0x38 (0x432970 = string copy, {char *data; int len; int cap}), then refreshes the screen
// (0x657af0). So: move our entry to the front, call it with 2, restore the order.
// 0x60e3a0 GameSettings::get_map_style __thiscall(settings) returns 2 while map type is 0x3b.
// UNVERIFIED in game until the log line below names the entries (2026-11-26).
typedef void (__thiscall *SetMapStyle_t)(void *screen, int style);
typedef int (__thiscall *GetMapStyle_t)(void *settings);
static int g_in_force_map;

static const char *gstr(const char *p) {      // game string {data, len, cap} at p
    const char *d = *(const char * const *)p;
    return (d && !IsBadReadPtr(d, 1)) ? d : "";
}
static int name_is(const char *have, const char *want) {   // "X" or "X.rms" (any folder)
    const char *b = strrchr(have, '\\'), *b2 = strrchr(have, '/');
    if (b2 > b) b = b2;
    if (b) have = b + 1;
    size_t n = strlen(want);
    return _strnicmp(have, want, n) == 0 && (have[n] == 0 || _stricmp(have + n, ".rms") == 0);
}

// 0x658a80 GameSetupScreen::set_map_size __thiscall(screen, int size), ret 4 (0x658a9f): writes
// settings+0x90 (mMapSize) through 0x655d70 and calls 0x657af0, like the Map Size dropdown.
typedef void (__thiscall *SetMapSize_t)(void *screen, int size);
static void force_mode_size(char *screen, char *settings, const WlCustomMode *cm) {
    if (cm->map_min_size < 0 || g_in_force_map) return;
    int size = *(int *)(settings + 0x90);
    if (cm->map_lock ? (size == cm->map_min_size) : (size >= cm->map_min_size && size <= 6)) return;
    g_in_force_map = 1;
    ((SetMapSize_t)0x658a80)(screen, cm->map_min_size);
    g_in_force_map = 0;
    wl_log("gamemodes: '%s': map size %d -> %d", cm->key, size, cm->map_min_size);
}

static void set_lobby_panel_visible(char *screen, int off, int show) {
    void *p = *(void **)(screen + off);
    if (!p || IsBadReadPtr(p, 4)) return;
    void **vt = *(void ***)p;
    if (!vt || IsBadReadPtr(vt, 20)) return;
    ((void (__thiscall *)(void *, int))vt[4])(p, show);
}

static int force_mode_map(char *screen, char *settings, const WlCustomMode *cm) {
    force_mode_size(screen, settings, cm);
    if (!cm->map_custom[0] || g_in_force_map) return 0;
    void **beg = *(void ***)(screen + 0x88c), **end = *(void ***)(screen + 0x890);
    if (!beg || end <= beg || end - beg > 4096) return 0;
    static int logged;
    if (!logged) {
        logged = 1;
        for (void **e = beg; e < end && e < beg + 40; e++)
            if (*e) wl_log("gamemodes: custom map %d: '%s' / '%s'", (int)(e - beg), gstr((char *)*e + 0x10), gstr((char *)*e + 0x24));
    }
    if (((GetMapStyle_t)0x60e3a0)(settings) == 2 &&
        (name_is(gstr(settings + 0x24), cm->map_custom) || name_is(gstr(settings + 0x38), cm->map_custom)))
        return 1;                                   // already ours
    void **ours = NULL;
    for (void **e = beg; e < end; e++) {
        if (*e && (name_is(gstr((char *)*e + 0x10), cm->map_custom) || name_is(gstr((char *)*e + 0x24), cm->map_custom))) { ours = e; break; }
    }
    if (!ours) {
        static int warned;
        if (!warned++) wl_log("gamemodes: '%s': custom map '%s' not in the lobby list", cm->key, cm->map_custom);
        return 0;
    }
    void *first = *beg;
    *beg = *ours; *ours = first;                     // ours to the front (pointer swap, no refcount change)
    g_in_force_map = 1;
    ((SetMapStyle_t)0x658ab0)(screen, 2);
    g_in_force_map = 0;
    *ours = *beg; *beg = first;                      // the list order back
    wl_log("gamemodes: '%s': map = Custom '%s'", cm->key, cm->map_custom);
    return 1;
}

static const WlCustomMode *mode_of_settings(char *settings) {
    int idx = settings ? *(int *)(settings + 0xac) - WL_MODE_VANILLA_COUNT : -1;
    return (g_modes_installed && idx >= 0 && idx < g_mode_count) ? &g_modes[idx] : NULL;
}

// ---- Multiplayer lobby ------------------------------------------------------------------------
// 0x657af0 (settings-changed handler) in a multiplayer lobby: if 0x656fa0 says "MP host"
// (__thiscall(screen) -> al: settings+0x408 == 1 and 0x57d900(comm [screen+0xbd8]) != 0;
// bytes 56 8b f1 e8 c8 ed ff ff) it calls 0x588840, which sends the host's GameSettings to
// every client, then 0x65efb0 (MP lobby UI update). So the host may edit GameSettings and call
// the original 0x657af0: the change reaches everyone exactly like a change made in the lobby UI.
// Clients never edit; they only hide controls (pure UI).
static int lobby_is_mp_host(void *screen) {
    if (wl_mp_rehearsal()) return 1;   // rehearsal: the single player is the "host"
    return ((BYTE (__thiscall *)(void *))0x656fa0)(screen) != 0;
}

// 0x615780 PlayerSlot::set_computer __thiscall(slot, GameString ai_name by value), ret 0xc
// (0x6157fa): resets the slot (0x614510), status +0x54 = 4, moves the string into slot+0x28..0x30.
// Called like 0x61351c..0x613553 (set_player_count): name = copy (0x432970) of the default AI
// name *(GameString **)0xadaa10 (0x4a42d0 returns it).
static void slot_make_computer(char *slot) {
    WlGameStr name = { (char *)0xad0380, 0, 0 };
    void *def = *(void **)0xadaa10;
    if (def) ((void (__thiscall *)(void *, void *))0x432970)(&name, def);
    ((void (__thiscall *)(void *, char *, int, int))0x615780)(slot, name.data, name.len, name.cap);
}

static int slot_used(int status) { return status == 2 || status == 3 || status == 4; }

// The MP host keeps a one-team mode's rules in the lobby settings (clients see them at once):
// every used slot on team 1 (value 2), teams locked, and for "enemy_player" one computer slot on
// team 2 (value 3) in the first free slot. Returns 1 if something changed (caller broadcasts).
static int mp_enforce_slots(char *settings, const WlCustomMode *cm) {
    int changed = 0, enemy = -1, free_slot = -1;
    if (cm->reveal_map && *(int *)(settings + 0x9c) != 2) { *(int *)(settings + 0x9c) = 2; changed = 1; }
    // one-team modes, and fixed-size modes with an enemy (Clash of Empires: humans attack, the
    // computer defends): humans on team 1 (value 2), the enemy computer on team 2 (value 3)
    if (!cm->one_team && !(cm->player_count && cm->enemy_player)) return changed;
    for (int i = 0; i < 8; i++) {
        char *slot = settings + 0xb0 + i * 0x68;
        int st = *(int *)(slot + 0x54);
        if (cm->enemy_player && enemy < 0 && st == 4 && *(int *)slot == 3) { enemy = i; continue; }
        if (slot_used(st)) { if (*(int *)slot != 2) { *(int *)slot = 2; changed = 1; } }
        else if (st != 6 && free_slot < 0) free_slot = i;
    }
    if (*(BYTE *)(settings + 0x405) != 1) { *(BYTE *)(settings + 0x405) = 1; changed = 1; }
    if (cm->enemy_player && enemy < 0 && free_slot >= 0) {
        // The player count +0x3f0 must include the new slot: slots at or above it are closed again
        // by the game on the next refresh (seen in the rehearsal: re-added 244 times with count 4).
        // 0x6134b0 set_player_count keeps used/open slots below it (status table 0x9c4420).
        if (*(int *)(settings + 0x3f0) <= free_slot) {
            typedef void (__thiscall *SetCount_t)(void *settings, int n);
            ((SetCount_t)0x6134b0)(settings, free_slot + 1);
        }
        char *slot = settings + 0xb0 + free_slot * 0x68;
        if (*(int *)(slot + 0x54) != 4) slot_make_computer(slot);
        if (*(int *)(slot + 0x54) == 4) {
            *(int *)slot = 3;
            changed = 1;
            wl_log("gamemodes: '%s': multiplayer enemy computer in slot %d", cm->key, free_slot);
        }
    }
    return changed;
}

static void apply_map_lock_ui(void *screen, const WlCustomMode *cm) {
    if (!cm->map_lock) return;
    char *sc = (char *)screen;
    set_lobby_panel_visible(sc, 0x70c, 0);  // Map Style label
    set_lobby_panel_visible(sc, 0x718, 0);  // Map Style dropdown
    set_lobby_panel_visible(sc, 0x724, 0);  // Location label
    set_lobby_panel_visible(sc, 0x730, 0);  // Location dropdown
    if (cm->map_min_size >= 0) {
        set_lobby_panel_visible(sc, 0x73c, 0); // Map Size label
        set_lobby_panel_visible(sc, 0x748, 0); // Map Size dropdown
    }
    static const WlCustomMode *logged_cm;
    if (logged_cm != cm) {
        logged_cm = cm;
        wl_log("gamemodes: '%s': map_lock hid map controls (min_size=%d)", cm->key, cm->map_min_size);
    }
}

// settings+0x408 isMultiPlayer, or the multiplayer rehearsal (luagame.c wl_mp_rehearsal)
static int settings_mp(const char *settings) {
    return *(const int *)(settings + 0x408) != 0 || wl_mp_rehearsal();
}

static const WlCustomMode *g_vis_done;   // the mode whose default_visibility was applied in this lobby
static int g_lobby_enemy_pid;              // multiplayer: the enemy seen in the lobby, kept for the match
static int enemy_pid_from_settings(char *settings, const WlCustomMode *cm);
static void apply_lobby_map_rules(void *screen) {
    if (g_in_force_map) return;
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    const WlCustomMode *cm = mode_of_settings(settings);
    if (!cm) { g_vis_done = NULL; return; }
    int mp = settings_mp(settings) != 0;
    // Settings are edited in single player and by the multiplayer host only (see above).
    if (!mp || lobby_is_mp_host(screen)) {
        // "default_visibility": set once when the mode is picked; the player may change it after
        if (g_vis_done != cm) {
            g_vis_done = cm;
            if (cm->default_visibility >= 0 && *(int *)(settings + 0x9c) != cm->default_visibility) {
                *(int *)(settings + 0x9c) = cm->default_visibility;
                g_in_force_map = 1;
                g_orig_screen_changed(screen);     // redraw the lobby (and send it, as MP host)
                g_in_force_map = 0;
                wl_log("gamemodes: '%s': Reveal Map set to %d", cm->key, cm->default_visibility);
            }
        }
        if (cm->map_custom[0]) force_mode_map(screen, settings, cm);
        else if (cm->map_min_size >= 0) force_mode_size(screen, settings, cm);
        if (mp && mp_enforce_slots(settings, cm)) {
            g_in_force_map = 1;
            g_orig_screen_changed(screen);   // host: send the settings to the clients, redraw the lobby
            g_in_force_map = 0;
        }
    }
    apply_map_lock_ui(screen, cm);          // every machine
    if (mp) {
        int e = enemy_pid_from_settings(settings, cm);
        if (e != g_lobby_enemy_pid) wl_log("gamemodes: '%s': enemy player %d (lobby)", cm->key, e);
        g_lobby_enemy_pid = e;
    }
}

// 0x65efb0 GameSetupScreen multiplayer lobby UI update __thiscall(screen), plain ret (0x65f046,
// 0x65f233); called from 0x657af0 in multiplayer. It shows the map controls again, so the lock
// is applied after it too. Stolen 7 bytes: 55 / 8b ec / 51 / 53 / 8b d9 (push ebp; mov ebp,esp;
// push ecx; push ebx; mov ebx,ecx).
static void __fastcall hook_mp_lobby_ui(void *screen, void *edx) {
    (void)edx;
    g_orig_mp_lobby_ui(screen);
    apply_lobby_map_rules(screen);
}

// 0x65a640 GameSetupScreen SP UI update __thiscall(screen): called from 0x6483ac (screen open),
// 0x656cc1, and 0x657af0 (0x657c8c). Hooking here ensures map_lock hides controls on initial open too.
static void __fastcall hook_sp_lobby_ui(void *screen, void *edx) {
    (void)edx;
    g_orig_sp_lobby_ui(screen);
    apply_lobby_map_rules(screen);
}

// 0x657af0 GameSetupScreen settings-changed handler __thiscall(screen), plain ret (0x657cda/0x657d97),
// called after every lobby change (35 call sites, also at the end of 0x658ab0). After it, a mode
// with its own map takes it back: picking another map snaps back, so the mode's map is the only one.
// Stolen 10 bytes: 55 8b ec / 6a ff / 68 ae eb 94 00.
static void __fastcall hook_screen_changed(void *screen, void *edx) {
    (void)edx;
    g_orig_screen_changed(screen);
    apply_lobby_map_rules(screen);
}

// ---- "enemy_player": true --------------------------------------------------------------------
// The mode's enemy (Last Stand's Horde) is a real computer player on its own team, so every unit
// fights it on sight (Gaia units are not enemies: nobody attacked them by themselves). It is added
// at start after the last used slot: 0x6134b0 GameSettings::set_player_count __thiscall(settings, n),
// ret 4 (0x6135a0): +0x3f0 = n; slots < n whose status (+0x54) is not 2/0/4/6 (table 0x9c4420)
// become Computer with the default AI (0x615780), slots >= n are closed (0x615800). The new slot
// gets team value 3 (team 2) while everyone else has 2. Its player id is slot + 1 (single player
// slot order). The mod script removes its starting units; set_game_status below keeps it alive.
static int g_enemy_pid;     // player id of the enemy player of the running match (0 = none)

static void add_enemy_slot(char *settings, const char *key) {
    int last = -1;
    for (int i = 0; i < 8; i++) {
        int status = *(int *)(settings + 0xb0 + i * 0x68 + 0x54);
        if (status == 2 || status == 4) last = i;
    }
    if (last < 0 || last >= 7) {
        wl_log("gamemodes: '%s': no free player slot for the enemy player (Gaia is used)", key);
        return;
    }
    typedef void (__thiscall *SetCount_t)(void *settings, int n);
    ((SetCount_t)0x6134b0)(settings, last + 2);
    char *slot = settings + 0xb0 + (last + 1) * 0x68;
    if (*(int *)(slot + 0x54) != 4) {
        wl_log("gamemodes: '%s': enemy slot %d did not become a computer (status %d)", key, last + 1, *(int *)(slot + 0x54));
        return;
    }
    *(int *)slot = 3;                  // team 2: an enemy of team 1 (value 2)
    *(int *)(slot + 0x4c) = last + 1;  // colour (+0x4c, autostart.c)
    g_enemy_pid = last + 2;
    wl_log("gamemodes: '%s': enemy player %d added (slot %d)", key, g_enemy_pid, last + 1);
}

// Multiplayer: only the host runs the lobby code, so every machine reads the enemy from the synced
// settings: the computer slot on team 2 (value 3) of a one-team mode; its player id is its rank
// among the used slots (= slot + 1 when the slots are contiguous, as in single player).
static int enemy_pid_from_settings(char *settings, const WlCustomMode *cm) {
    if (!cm || !cm->enemy_player || (!cm->one_team && !cm->player_count)) return 0;
    int rank = 0;
    for (int i = 0; i < 8; i++) {
        char *slot = settings + 0xb0 + i * 0x68;
        int st = *(int *)(slot + 0x54);
        if (!slot_used(st)) continue;
        rank++;
        if (st == 4 && *(int *)slot == 3) return rank;
    }
    return 0;
}

// Multiplayer: the enemy as seen in the lobby (every machine, apply_lobby_map_rules), kept for the
// match: after the launch the lobby settings may no longer be readable on a client, and without
// the enemy id its defeat is not blocked and the match ends in a victory at once (seen 2026-11-28).
int wl_gamemode_enemy_player(void) {
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (settings && g_modes_installed && settings_mp(settings)) {
        int pid = enemy_pid_from_settings(settings, mode_of_settings(settings));
        if (pid) return pid;
    }
    if (g_enemy_pid) return g_enemy_pid;
    return g_lobby_enemy_pid;
}

// ---- "player_start" / "enemy_start": the map start a mode keeps --------------------------------
// The random map gives every player, the mode's enemy too, a Town Center, villagers and a scout.
// A mode whose players or enemy must start without them (Last Stand's Horde, Clash of Empires'
// attacker and defender) used to delete them from Lua at game start: the delete command makes
// them die (collapsing Town Center, rubble, corpses), and in multiplayer the command runs a few
// seconds late, so players watched it. Instead they are removed here, in the game start hook
// (luagame.c, 0x62e790, before the game_start event and before the first frame), with the game's
// own silent removal (wl_remove_object_now, vtable +0x74).
// Multiplayer: no command is sent; every machine does this itself at the same point of the game
// (world time 0, before the first world update), from the same map (the random map is generated
// from the same seed on every machine) and the same enemy id (lobby settings), so every machine
// removes the same objects. Recorded games replay it the same way. A loaded savegame (time > 0)
// is left alone: its start was removed when that game began.
// Object type = master int16 at +0x10 (master = [obj+0xc], gameapi.c unit_info).
// Town Center: 109 (and the 71/141/142 age graphics) is built from annex objects 618, 619, 620,
// the head 621 and 890 (dat: annexes / head_unit of unit 109, read with tools/datfile.py).
static int is_town_center_part(int t) {
    return t == 109 || t == 71 || t == 141 || t == 142 || t == 618 || t == 619 || t == 620 ||
           t == 621 || t == 890;
}

static int start_rule_removes(const WlStartRule *r, int type) {
    switch (r->kind) {
    case WL_START_NOTHING: return 1;
    case WL_START_NO_TC:   return is_town_center_part(type);
    case WL_START_LIST:
        for (int i = 0; i < r->n; i++) {
            if (r->ids[i] == type) return 1;
            if (is_town_center_part(r->ids[i]) && is_town_center_part(type)) return 1;  // the whole TC
        }
        return 0;
    default: return 0;
    }
}

// Start positions: the Town Center (type 109 and its age forms) each player had before
// "player_start" removed it, so a mode can put its own start there (Game.StartPosition).
// Position floats [obj+0x3c]/[obj+0x40] (gameapi.c). Same on every machine (same map, same rule).
static float g_start_x[9], g_start_y[9];
static int g_start_known[9];
int wl_gamemode_start_pos(int pid, float *x, float *y) {
    if (pid < 1 || pid > 8 || !g_start_known[pid]) return 0;
    *x = g_start_x[pid]; *y = g_start_y[pid];
    return 1;
}

static int clear_player_start(char *p, const WlStartRule *r, int pid) {
    char *list = p ? *(char **)(p + 0x18) : NULL;   // player objects {?, objects @4, count @8} (gameapi.c)
    if (!list) return 0;
    void **objs = *(void ***)(list + 4);
    int count = *(int *)(list + 8);
    if (!objs || count <= 0 || count > 4096) return 0;
    // Copy first: a removed building may unlink itself from the list (0x8bc370 -> 0x88cb80).
    void **copy = (void **)malloc((size_t)count * sizeof *copy);
    if (!copy) return 0;
    memcpy(copy, objs, (size_t)count * sizeof *copy);
    int removed = 0;
    for (int i = count - 1; i >= 0; i--) {
        char *o = (char *)copy[i];
        if (!o || *(unsigned char *)(o + 0x4c) >= 7) continue;
        char *m = *(char **)(o + 0xc);
        int type = m ? *(short *)(m + 0x10) : -1;
        if (!start_rule_removes(r, type)) continue;
        if ((type == 109 || type == 71 || type == 141 || type == 142) && pid >= 1 && pid <= 8) {
            g_start_x[pid] = *(float *)(o + 0x3c);
            g_start_y[pid] = *(float *)(o + 0x40);
            g_start_known[pid] = 1;
        }
        wl_remove_object_now(o);
        removed++;
    }
    free(copy);
    return removed;
}

// Name kept from 0.7.5's first version ("enemy_start" only); now applies "player_start" too.
void wl_gamemode_clear_enemy_start(void) {
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    const WlCustomMode *cm = mode_of_settings(settings);
    memset(g_start_known, 0, sizeof g_start_known);   // a new match: no start positions yet
    if (!cm || (!cm->enemy_no_start && cm->start_player.kind == WL_START_DEFAULT)) return;
    char *w = game ? *(char **)((char *)game + 0xc8) : NULL;
    if (!w) return;
    DWORD now = *(DWORD *)(w + 0x178);              // world time in ms (gameapi.c ga_time)
    int pid = cm->enemy_player ? wl_gamemode_enemy_player() : 0;
    char *tab = *(char **)(w + 0x184), *end = *(char **)(w + 0x188);
    int n = tab && end > tab ? (int)((end - tab) / 8) : 0;
    if (now != 0) {
        wl_log("gamemodes: '%s': map start kept (time %lu ms: a loaded game)", cm->key, (unsigned long)now);
        return;
    }
    for (int id = 1; id < n && id <= 8; id++) {      // 0 = Gaia: never touched
        const WlStartRule *r = (id == pid && cm->enemy_no_start) ? &cm->start_enemy : &cm->start_player;
        if (r->kind == WL_START_DEFAULT) continue;
        int removed = clear_player_start(*(char **)(tab + id * 8), r, id);
        static const char *k_kind[] = { "default", "no_town_center", "nothing", "list" };
        wl_log("gamemodes: '%s': player %d%s start '%s': %d map start object(s) removed",
               cm->key, id, id == pid ? " (enemy)" : "", k_kind[r->kind], removed);
    }
}

// A loaded savegame does not go through the lobby start (hook_setup_start), so the script tells
// us again which player is the enemy (it keeps that in a saved resource). Only for the current
// mode with "enemy_player", and only player ids 1..8.
int wl_gamemode_set_enemy_player(int pid) {
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    const WlCustomMode *cm = mode_of_settings(settings);
    if (!cm || !cm->enemy_player || pid < 1 || pid > 8) return 0;
    if (g_enemy_pid != pid) wl_log("gamemodes: '%s': enemy player %d (restored by the script)", cm->key, pid);
    g_enemy_pid = pid;
    return 1;
}

// TRIBE_Player::set_game_status 0x748a40 __thiscall(player, int status), ret 4 (0x748d11); status 2 =
// lost (0x750580 loss_if_game_on calls it through vtable[1] with 2). The enemy player owns nothing
// between rounds, so the game's own defeat check would remove it and the match would end in a win.
// Its defeat is ignored until the game is over (world+0x78 = 1, set by 0x72be70 on a win).
// Stolen 10 bytes: 55 8b ec / 6a ff / 68 e1 bf 96 00 (push ebp; mov ebp,esp; push -1; push imm32).
static int g_no_auto_defeat;

// "defeat_grace": a mode that builds its start with script commands (player_start "nothing") has
// nothing on the map yet when the engine first checks for defeat (1 s into the match). In single
// player the script's creates run at once, but in multiplayer script commands wait MP_HOLD_MS
// (gamecmd.c) and then leave a few per frame, so the engine saw no units or buildings and defeated
// every player: "Game over" at once (Napoleonic Wars in the rehearsal, 2026-11-30). Until the
// game clock [world+0x178] (ms, the same on every machine) passes the grace, the defeat is ignored.
// The grace is read from the mode of the lobby settings (every machine, like the enemy id) and
// kept for when the settings can no longer be read.
static int g_grace_ms;
static int mode_defeat_grace_ms(void) {
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (settings && g_modes_installed) {
        const WlCustomMode *cm = mode_of_settings(settings);
        g_grace_ms = cm ? cm->defeat_grace_ms : 0;
    }
    return g_grace_ms;
}

static void __fastcall hook_set_status(void *player, void *edx, int status) {
    (void)edx;
    if (status == 2 && !wl_gamecmd_in_defeat() && player) {
        int pid = *(int *)((char *)player + 0x1adc);
        int enemy = wl_gamemode_enemy_player();
        DWORD game = *(DWORD *)0xaf2c58;
        char *w = game ? *(char **)((char *)game + 0xc8) : NULL;
        if (w && !*(int *)(w + 0x78)) {
            int grace = mode_defeat_grace_ms();
            if (grace > 0 && *(int *)(w + 0x178) < grace) {
                wl_log("gamemodes: engine defeat of player %d ignored (%d ms into the match, grace %d ms)", pid, *(int *)(w + 0x178), grace);
                return;
            }
        }
        if (g_no_auto_defeat || (enemy && pid == enemy)) {
            if (w && !*(int *)(w + 0x78)) return;
        }
    }
    g_orig_set_status(player, status);
}

static char __fastcall hook_setup_start(void *screen, void *edx) {
    (void)edx;
    g_vis_done = NULL;   // the next lobby applies the mode's default visibility again
    g_enemy_pid = 0;
    g_no_auto_defeat = 0;
    wl_script_clear_session();
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (settings && g_modes_installed && settings_mp(settings) && lobby_is_mp_host(screen))
        apply_lobby_map_rules(screen);   // multiplayer host (and the rehearsal): the lobby rules once more before launch
    if (settings && g_modes_installed) {
        int mode_id = *(int *)(settings + 0xac);
        int idx = mode_id - WL_MODE_VANILLA_COUNT;
        int custom_ok = (idx >= 0 && idx < g_mode_count) ? (!settings_mp(settings) && force_mode_map((char *)screen, settings, &g_modes[idx])) : 0;
        if (!custom_ok && idx >= 0 && idx < g_mode_count && g_modes[idx].map_type) {
            if (settings_mp(settings)) {
                wl_log("gamemodes: '%s' wants map %d; multiplayer keeps the lobby map", g_modes[idx].key, g_modes[idx].map_type);
            } else {
                // Same calls as autostart.c: 0x613650 sets +0x98 mUserChosenMapType, 0x6135b0(-3) makes
                // the game resolve the map type at launch (both __thiscall(settings, int), ret 4).
                typedef void (__thiscall *SetMap_t)(void *settings, int val);
                ((SetMap_t)0x613650)(settings, g_modes[idx].map_type);
                ((SetMap_t)0x6135b0)(settings, -3);
                wl_log("gamemodes: '%s': map type %d (%s)", g_modes[idx].key, g_modes[idx].map_type, g_modes[idx].map_file);
            }
        }
        if (idx >= 0 && idx < g_mode_count && g_modes[idx].reveal_map) {
            *(int *)(settings + 0x9c) = 2;   // All Visible: no fog of war (verified field, see autostart.c)
            wl_log("gamemodes: '%s': map revealed", g_modes[idx].key);
        }
        if (idx >= 0 && idx < g_mode_count) {
            g_no_auto_defeat = g_modes[idx].no_auto_defeat;
            if (g_modes[idx].player_count >= 2 && !settings_mp(settings)) {
                typedef void (__thiscall *SetCount_t)(void *settings, int n);
                ((SetCount_t)0x6134b0)(settings, g_modes[idx].player_count);
                if (g_modes[idx].player_count == 2 && g_modes[idx].enemy_player) {
                    *(int *)(settings + 0xb0 + 0 * 0x68) = 2;   // Player 1 = Team 1 (attacker)
                    *(int *)(settings + 0xb0 + 1 * 0x68) = 3;   // Player 2 = Team 2 (defender)
                    *(BYTE *)(settings + 0x405) = 1;            // Lock Teams
                    g_enemy_pid = 2;
                }
                wl_log("gamemodes: '%s': forced %d players (enemy=%d)", g_modes[idx].key,
                       g_modes[idx].player_count, g_enemy_pid);
            }
        }
        if (idx >= 0 && idx < g_mode_count && g_modes[idx].one_team && !g_modes[idx].player_count) {
            if (settings_mp(settings)) {
                wl_log("gamemodes: '%s' wants one team; multiplayer keeps the lobby teams", g_modes[idx].key);
            } else {
                int n = 0;
                for (int i = 0; i < 8; i++) {
                    char *slot = settings + 0xb0 + i * 0x68;
                    int status = *(int *)(slot + 0x54);
                    // Team field values: 1 = no team ("-"), 2..5 = teams 1..4 (as in recorded games);
                    // 1 left every player an enemy (seen in game 2026-11-26), so team 1 = value 2.
                    if (status == 2 || status == 4) { *(int *)slot = 2; n++; }
                }
                // Lock Teams: GameSettings serializer field "&mTeamsLocked" = settings + 0x405
                // (0x611bfa add $0x405,%eax; push $0x9ccc4c). Unlocked, computer players switched
                // to Enemy during the game (seen 2026-11-26).
                *(BYTE *)(settings + 0x405) = 1;
                wl_log("gamemodes: '%s': %d player(s) put on one team, teams locked", g_modes[idx].key, n);
                if (g_modes[idx].enemy_player) add_enemy_slot(settings, g_modes[idx].key);
            }
        }
    }
    return g_orig_setup_start(screen);
}

int wl_gamemode_id_by_key(const char *key) {
    if (!g_modes_installed || !key) return -1;
    for (int i = 0; i < g_mode_count; i++)
        if (_stricmp(g_modes[i].key, key) == 0 && g_mode_table[WL_MODE_VANILLA_COUNT + i])
            return WL_MODE_VANILLA_COUNT + i;
    return -1;
}

// files.c: the current mode's own map script for a game script file name ("Arena.rms"), or 0.
int wl_gamemode_map_script(const char *file_name, char *out, size_t out_size) {
    if (!g_modes_installed || !file_name) return 0;
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (!settings) return 0;
    int idx = *(int *)(settings + 0xac) - WL_MODE_VANILLA_COUNT;
    if (idx < 0 || idx >= g_mode_count || !g_modes[idx].map_script[0]) return 0;
    if (_stricmp(file_name, g_modes[idx].map_file) != 0) return 0;
    snprintf(out, out_size, "%s", g_modes[idx].map_script);
    return 1;
}

// Map side in tiles from the lobby map size (settings+0x90, index 0 Tiny .. 6 LudiKRIS, as in
// force_mode_size). Sizes as in the Last Stand map script comment. 0 = no game / unknown size.
int wl_gamemode_map_tiles(void) {
    static const int k_tiles[7] = { 120, 144, 168, 200, 220, 240, 480 };
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (!settings) return 0;
    int size = *(int *)(settings + 0x90);
    return (size >= 0 && size < 7) ? k_tiles[size] : 0;
}

// The running mode's music (mod.json "music"): from the match start hook (luagame.c), also for a
// loaded game. Off when the mod's setting named by "setting" is a bool that is off. Sound only.
// Returns 1 = playing, 0 = could not start yet (the caller retries), -1 = nothing to play
// (no custom mode, no "music", switched off by its setting).
int wl_gamemode_music_start(void) {
    // The mode comes from the match's GameSettings (+0xac), like the map-start removal
    // (wl_gamemode_clear_enemy_start), which works at this moment; wl_gamemode_current_key also
    // requires the mode table entry, and a player once got a match with no music and no log line.
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    void *comm = game ? *(void **)((char *)game + 0x98) : NULL;
    char *settings = comm ? *(char **)((char *)comm + 0xd54) : NULL;
    if (!settings) return 0;                                  // no settings yet: retry
    const WlCustomMode *cm = mode_of_settings(settings);
    if (!cm || !cm->music_n) return -1;                       // vanilla mode or no "music"
    const char *key = cm->key;
    const WlMod *mod = NULL;
    for (int i = 0; i < g_wl.listed_count; i++)   // mods[] also holds disabled mods (mod_count only counts enabled)
        if (g_wl.mods[i].enabled && !strcmp(g_wl.mods[i].id, cm->mod)) mod = &g_wl.mods[i];
    if (!mod) { wl_log("gamemodes: '%s': music: mod '%s' not loaded", key, cm->mod); return -1; }
    if (cm->music_setting[0]) {
        static WlSetting set[64];
        int n = wl_settings_load(mod, set, 64);
        for (int i = 0; i < n; i++)
            if (!strcmp(set[i].id, cm->music_setting) && set[i].type == WL_SET_BOOL && !set[i].on) {
                wl_log("gamemodes: '%s': music off (setting '%s')", cm->key, cm->music_setting);
                return -1;
            }
    }
    static char paths[12][MAX_PATH];
    const char *list[12];
    for (int i = 0; i < cm->music_n; i++) {
        snprintf(paths[i], sizeof paths[i], "%s\\%s", mod->dir, cm->music[i]);
        for (char *c = paths[i]; *c; c++) if (*c == '/') *c = '\\';
        list[i] = paths[i];
    }
    if (wl_music_play_list(list, cm->music_n, 1, cm->music_shuffle)) return 1;
    wl_log("gamemodes: '%s': music: could not start (%d track(s), first '%s'), will retry", cm->key, cm->music_n, paths[0]);
    return 0;
}

const char *wl_gamemode_current_key(void) {
    if (!g_modes_installed) return NULL;
    DWORD game = *(DWORD *)ADDR_GAME_PTR;
    if (!game) return NULL;
    void *comm = *(void **)((char *)game + 0x98);
    if (!comm) return NULL;
    void *settings = *(void **)((char *)comm + 0xd54);
    if (!settings) return NULL;
    int mode_id = *(int *)((char *)settings + 0xac);
    return wl_gamemode_key_by_id(mode_id);
}
