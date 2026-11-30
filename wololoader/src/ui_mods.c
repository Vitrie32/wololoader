// In-game "Mods" screen, opened from the main menu's Steam Workshop button.
// Layout (v0.5): filter tabs + paged mod list on the left, a detail pane on the
// right (header with icon, name, Enable/Disable; civ names, contents, source,
// description; per-mod Open Folder / Edit in Scriptorium), one row of
// screen-wide buttons at the bottom.
//
// The screen is drawn from static state (filter, page, selected mod). Changing
// the filter or page rebuilds the whole screen (rebuild_screen), the same path
// Reload Mods and the Mod Hub return already use, so only the current page's
// icons are ever loaded.
// Addresses: AoK HD.exe 5.8, see re/FINDINGS.md ("Mods screen v2").
#include "wololoader.h"
#include "hubcore.h"
#include "modsettings.h"
#include "datbuild.h"
#include "uilook.h"
#include "modsync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADDR_MODMGR_HANDLER       0x6e9380  // __fastcall(MainMenuScreen*): opens ModManagerScreen
#define ADDR_GAME_NEW             0x8d47df  // game's operator new (cdecl)
#define ADDR_SCREEN_CTOR          0x489d50  // ScreenPanel(this, const char *name), ret 4
#define SCREENPANEL_VTBL          0x9b24ac  // 59 slots
#define SCREENPANEL_SIZE          0x27c
#define VT_SLOTS                  59
#define VT_EVENT                  49        // +0xc4: (panel, code, a, b), ret 0x10
#define ADDR_SCREEN_MGR           0xada4b4  // [ptr] screen list
#define ADDR_SET_CURRENT          0x48a8e0  // thiscall(mgr, screen), ret 4
#define ADDR_SET_CURRENT_BY_NAME  0x48a930  // thiscall(mgr, const char*), ret 4
#define ADDR_SET_BACKGROUND       0x48a1c0  // thiscall(scr, name, id, 0), ret 0xc
#define ADDR_SET_REF_SIZE         0x491250  // thiscall(scr, int wh[2]), ret 4
#define ADDR_ADD_BUTTON           0x48df30  // thiscall, ret 0x28
#define ADDR_ADD_LABEL            0x48fe60  // thiscall, ret 0x2c
#define ADDR_SET_TEXT_STYLE       0x48d390
#define ADDR_SET_TEXT_FLAG        0x48d3c0
#define ADDR_APPLY_STYLE          0x48d550
#define ADDR_STYLE_PAIR           0xada500

#define ADDR_BUTTON_SET_TEXT      0x479ce0  // thiscall(btn, int slot, const char *text), ret 8
#define ADDR_LOAD_PNG             0x49f1f0  // thiscall(chain, &out, path), ret 8
#define ADDR_LOADER_CHAIN         0xada9f4  // [ptr] ui::ImageFileDrawableLoader
#define ADDR_SCALE_RECT           0x491190  // thiscall(scr, out[4], in[4]), ret 8
#define ADDR_DRAWABLE_PANEL_CTOR  0x47a5d0  // thiscall(mem, parent, rect[4], drawable), ret 0xc
#define DRAWABLE_PANEL_SIZE       0x134

#define EV_LEFT_CLICK             3
#define REF_W                     1366
#define REF_H                     768

// Layout inside the parchment of the scr2p background (reference units).
// The parchment's usable area is about x 225..1140, y 15..600.
#define LIST_X      225
#define LIST_W      340
#define TABS_Y      72
#define TAB_W       108
#define TAB_H       32
#define ROWS_Y      114
#define ROW_STEP    50
#define ROW_H       44
#define PAGE_SIZE   7
#define PAGER_Y     (ROWS_Y + PAGE_SIZE * ROW_STEP + 4)   // 518
#define STATUS_Y    560

#define DET_X       610
#define DET_W       530
#define HEAD_Y      72      // detail icon top
#define TEXT_X      (DET_X + 112)
#define TEXT_W      (DET_W - 112)
#define INFO_Y      196
#define INFO_STEP   24
#define INFO_LINES  6
#define DESC_Y      (INFO_Y + INFO_LINES * INFO_STEP + 12)  // 352
#define SET_ROWS    7       // settings view: rows per page
#define SET_STEP    42
#define ACTIONS_Y   518
#define DESC_CHARS  96      // font 0xa is about 5 reference units per character
#define INFO_CHARS  100

#define BAR_Y       654     // bottom button row (below the parchment)
#define BAR_H       40

enum { FILTER_ALL, FILTER_ON, FILTER_OFF, FILTER_UPD, FILTER_COUNT };

typedef void *(__cdecl *New_t)(unsigned size);
typedef void *(__thiscall *ScreenCtor_t)(void *self, const char *name);
typedef void (__thiscall *SetCurrent_t)(void *mgr, void *screen);
typedef void (__thiscall *SetCurrentByName_t)(void *mgr, const char *name);
typedef void (__thiscall *SetBg_t)(void *scr, const char *name, int id, int z);
typedef void (__thiscall *SetRef_t)(void *scr, int *wh);
typedef void *(__thiscall *AddButton_t)(void *scr, void *parent, const char *text, const char *text2,
                                         int x, int y, int w, int h, int a, int b, int c);
typedef char (__thiscall *AddLabel_t)(void *scr, void *parent, void **out, const char *text,
                                       int x, int y, int w, int h, int font, int f24, int f28, int f2c);
typedef void (__thiscall *SetTextStyle_t)(void *scr, DWORD *a, DWORD *b);
typedef void (__thiscall *SetTextFlag_t)(void *scr, int flag);
typedef void (__thiscall *ApplyStyle_t)(void *scr, void *panel);
typedef int (__thiscall *Event_t)(void *self, void *panel, int code, int a, int b);

typedef void (__thiscall *ButtonSetText_t)(void *btn, int slot, const char *text);
typedef void (__thiscall *TextPanelSetText_t)(void *panel, const char *text, int z0, int z1, int z2);
typedef void (__thiscall *LoadPng_t)(void *chain, void **out, const char *path);
typedef void (__thiscall *DrawableSetFit_t)(void *drawable, const int *mode);
typedef void *(__thiscall *DrawablePanelCtor_t)(void *mem, void *parent, const int rect[4], void *drawable);
typedef void *(__thiscall *ScaleRect_t)(void *screen, int out[4], const int in[4]);

static void *g_screen;
static int g_screen_ro;              // g_screen was built as the read-only lobby view
// [0] = RTTI CompleteObjectLocator (dynamic_cast reads vtable[-1]), then slots.
static void *g_vtable_block[VT_SLOTS + 1];
#define g_vtable (g_vtable_block + 1)
static Event_t g_orig_event;

// ---- state that survives rebuilds ----
static int g_filter = FILTER_ALL;
static int g_page;
static int g_selected_mod = -1;      // index into g_wl.mods
static int g_mods_dirty;             // 1 when mods changed on this screen or in Mod Hub
static void *g_return_screen;        // set while the read-only lobby view is open
static char g_note[600];             // message line under the detail pane
static int g_settings_mode;          // detail pane shows the selected mod's settings
static int g_set_page;

// Settings of the selected mod (modsettings.c), loaded on every rebuild.
static WlSetting g_set[WL_MAX_SETTINGS];
static int g_set_count;

// Conflicts between enabled mods, computed on every rebuild (compute_conflicts).
static int g_conf_files[WL_MAX_MODS];    // resources\ files another enabled mod also ships
static int g_conf_partner[WL_MAX_MODS];  // one of those other mods (mod index), -1 = none
static int g_conf_extend[WL_MAX_MODS];   // base civ (1..31) that another mod also extends, 0 = none
static int g_conf_extend_partner[WL_MAX_MODS];

// ---- the current screen's panels ----
static int g_view[WL_MAX_MODS];      // mod indices that pass the filter
static int g_view_count;
static int g_row_mod[PAGE_SIZE];     // mod index of each visible card, -1 = none
static int g_set_row[SET_ROWS];      // setting index of each settings row, -1 = none
static int g_keep_mod = -1;          // just switched on/off: stays listed until filter/page change

static char g_d_name[256], g_d_ver_author[256], g_d_state[96];
static char g_d_info[INFO_LINES][512];
static char g_d_desc[1024];

static void *create_screen(void);
static void rebuild_screen(void);

// Cuts s to max chars, ending in "..." when cut.
static void clip(char *s, size_t max) {
    if (strlen(s) > max && max > 3) strcpy(s + max - 3, "...");
}

static int has_scriptorium(void) {
    char exe[MAX_PATH];
    snprintf(exe, MAX_PATH, "%s\\Scriptorium.exe", g_wl.root);
    return GetFileAttributesA(exe) != INVALID_FILE_ATTRIBUTES;
}

static int enabled_count(void) {
    int n = 0;
    for (int i = 0; i < g_wl.listed_count; i++) if (g_wl.mods[i].enabled) n++;
    return n;
}

// ---------------------------------------------------------------------------
// Mod contents (read from disk for the selected mod only)

// Files under dir, recursively; stops counting at 9999.
static int count_files(const char *dir, int depth) {
    if (depth > 12) return 0;
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (fd.cFileName[0] == '.') continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            char sub[MAX_PATH];
            snprintf(sub, sizeof sub, "%s\\%s", dir, fd.cFileName);
            n += count_files(sub, depth + 1);
        } else {
            n++;
        }
    } while (n < 9999 && FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

static int count_glob(const char *dir, const char *pattern) {
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\%s", dir, pattern);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) n++; } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

// "Woodlanders, Monklanians" from civs\*.json "name"; units = custom_units entries.
static void read_civs(const WlMod *m, char *names, size_t cap, int *units) {
    names[0] = 0;
    *units = 0;
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\civs\\*.json", m->dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\civs\\%s", m->dir, fd.cFileName);
        size_t len = 0;
        char *text = wl_read_file(path, &len);
        if (!text) continue;
        char err[128];
        WlJsonVal *root = wl_json_parse(text, err, sizeof err);
        free(text);
        char base[MAX_PATH];
        snprintf(base, sizeof base, "%s", fd.cFileName);
        char *dot = strrchr(base, '.');
        if (dot) *dot = 0;
        const char *name = root ? wl_json_str(wl_json_get(root, "name"), base) : base;
        size_t used = strlen(names);
        snprintf(names + used, cap - used, "%s%s", used ? ", " : "", name);
        if (root) {
            *units += (int)wl_json_len(wl_json_get(root, "custom_units"));
            wl_json_free(root);
        }
    } while (strlen(names) + 2 < cap && FindNextFileA(h, &fd));
    FindClose(h);
}

static void append_part(char *out, size_t cap, const char *part) {
    size_t used = strlen(out);
    snprintf(out + used, cap - used, "%s%s", used ? ", " : "", part);
}

// "Last Town Standing, Battle Royale" from mod.json "game_modes" array.
static void read_game_modes(const WlMod *m, char *names, size_t cap) {
    names[0] = 0;
    char path[MAX_PATH], err[64] = "";
    snprintf(path, sizeof path, "%s\\mod.json", m->dir);
    char *text = wl_read_file(path, NULL);
    if (!text) return;
    WlJsonVal *root = wl_json_parse(text, err, sizeof err);
    free(text);
    if (!root) return;
    const WlJsonVal *arr = wl_json_get(root, "game_modes");
    size_t n = wl_json_len(arr);
    for (size_t i = 0; i < n; i++) {
        const WlJsonVal *it = wl_json_at(arr, i);
        const char *name = wl_json_str(wl_json_get(it, "name"), NULL);
        if (!name || !name[0]) name = wl_json_str(wl_json_get(it, "id"), NULL);
        if (name && name[0]) append_part(names, cap, name);
    }
    wl_json_free(root);
}

// ---------------------------------------------------------------------------
// Update badges: the Mod Hub index is fetched once in the background (started from the
// main menu, wl_mods_check_updates) and compared with the installed versions.

typedef struct { char id[64]; char version[32]; char requires[32]; } HubVer;
static HubVer g_hubver[256];
static volatile LONG g_hubver_n = -1;      // -1 not fetched yet, >= 0 entries available
static volatile LONG g_hubver_busy;

static DWORD WINAPI hubver_worker(LPVOID arg) {
    (void)arg;
    char url[HUB_PATH_CAP] = "", cfg[HUB_PATH_CAP] = "", err[256] = "";
    int env = 0;
    hub_resolve_index_url(g_wl.game_dir, url, sizeof url, cfg, sizeof cfg, &env);
    WlJsonVal *root = hub_fetch_and_parse_index(url, err, sizeof err);
    if (root) {
        const WlJsonVal *mods = wl_json_get(root, "mods");
        LONG n = 0;
        for (size_t i = 0; mods && i < wl_json_len(mods) && n < 256; i++) {
            const WlJsonVal *m = wl_json_at(mods, i);
            const char *id = wl_json_str(wl_json_get(m, "id"), NULL);
            if (!id) continue;
            snprintf(g_hubver[n].id, sizeof g_hubver[n].id, "%s", id);
            snprintf(g_hubver[n].version, sizeof g_hubver[n].version, "%s", wl_json_str(wl_json_get(m, "version"), ""));
            snprintf(g_hubver[n].requires, sizeof g_hubver[n].requires, "%s", wl_json_str(wl_json_get(m, "requires_wololoader"), ""));
            n++;
        }
        wl_json_free(root);
        InterlockedExchange(&g_hubver_n, n);
        wl_log("mods: update check: %ld mods in the Mod Hub", (long)n);
    } else {
        wl_log("mods: update check failed: %s", err);
    }
    InterlockedExchange(&g_hubver_busy, 0);
    return 0;
}

void wl_mods_check_updates(void) {
    if (g_wl_vanilla || g_hubver_n >= 0 || InterlockedExchange(&g_hubver_busy, 1)) return;
    HANDLE h = CreateThread(NULL, 0, hubver_worker, NULL, 0, NULL);
    if (h) CloseHandle(h); else InterlockedExchange(&g_hubver_busy, 0);
}

// The Hub's newer version of this mod that this Wololoader can install, or NULL.
static const char *update_for(const WlMod *m) {
    LONG n = g_hubver_n;
    for (LONG i = 0; i < n; i++) {
        if (_stricmp(g_hubver[i].id, m->id) != 0) continue;
        if (hub_compare_versions(g_hubver[i].version, m->version) <= 0) return NULL;
        if (g_hubver[i].requires[0] && hub_compare_versions(WOLOLOADER_VERSION, g_hubver[i].requires) < 0) return NULL;
        return g_hubver[i].version;
    }
    return NULL;
}

// The same list for modsync.c (MlHubLookup: host list flags, the Match Host / Install Pack
// preview). 1 = on the Mod Hub (version, requires_wololoader filled), 0 = not there, -1 = the
// list has not been fetched yet. The table is written before g_hubver_n is set, never after.
int wl_mods_hub_lookup(const char *id, char *version, size_t vcap, char *requires_wl, size_t rcap, void *user) {
    (void)user;
    LONG n = g_hubver_n;
    if (n < 0) return -1;
    for (LONG i = 0; i < n; i++) {
        if (_stricmp(g_hubver[i].id, id) != 0) continue;
        snprintf(version, vcap, "%s", g_hubver[i].version);
        snprintf(requires_wl, rcap, "%s", g_hubver[i].requires);
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Conflicts between enabled mods: the same file under resources\ (only one mod's
// copy is used) or the same game civilization changed with "extend".

typedef struct { unsigned long long h; int mod; } ConfEntry;
static ConfEntry *g_conf;
static int g_conf_n, g_conf_cap;

static void conf_add(unsigned long long h, int mod) {
    if (g_conf_n == g_conf_cap) {
        int cap = g_conf_cap ? g_conf_cap * 2 : 1024;
        ConfEntry *n = realloc(g_conf, (size_t)cap * sizeof *n);
        if (!n) return;
        g_conf = n;
        g_conf_cap = cap;
    }
    g_conf[g_conf_n].h = h;
    g_conf[g_conf_n].mod = mod;
    g_conf_n++;
}

// FNV-1a 64 of the lower-case path relative to the mod's resources folder.
static unsigned long long path_hash(unsigned long long h, const char *s) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c == '/') c = '\\';
        h = (h ^ c) * 1099511628211ULL;
    }
    return h;
}

// Sprites the loader renumbers itself (wl_slp_remap_compute): not a conflict.
static WlSlpRemap *g_conf_remap;
static size_t g_conf_remap_n;

static int conf_renumbered(int mod, const char *rel, const char *name) {
    if (_stricmp(rel, "_common\\drs\\graphics") != 0) return 0;
    char *end;
    long n = strtol(name, &end, 10);
    if (end == name || _stricmp(end, ".slp") != 0) return 0;
    for (size_t i = 0; i < g_conf_remap_n; i++)
        if (g_conf_remap[i].from == n && _stricmp(g_conf_remap[i].mod, g_wl.mods[mod].id) == 0) return 1;
    return 0;
}

static void conf_walk(const char *dir, const char *rel, unsigned long long prefix, int mod, int depth, int *budget) {
    if (depth > 12 || *budget <= 0) return;
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.') continue;
        unsigned long long ph = path_hash(prefix, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            char sub[MAX_PATH];
            snprintf(sub, sizeof sub, "%s\\%s", dir, fd.cFileName);
            char subrel[MAX_PATH];
            snprintf(subrel, sizeof subrel, "%s%s%s", rel, rel[0] ? "\\" : "", fd.cFileName);
            conf_walk(sub, subrel, path_hash(ph, "\\"), mod, depth + 1, budget);
        } else if (conf_renumbered(mod, rel, fd.cFileName)) {
            continue;
        } else if ((*budget)-- > 0) {
            conf_add(ph, mod);
        }
    } while (*budget > 0 && FindNextFileA(h, &fd));
    FindClose(h);
}

static int cmp_conf(const void *a, const void *b) {
    const ConfEntry *x = a, *y = b;
    if (x->h != y->h) return x->h < y->h ? -1 : 1;
    return x->mod - y->mod;
}

// Walking every mod's files on each row click would be slow under Wine, so the
// result is kept until mods change (toggle, Mod Hub, Reload Mods, a new open).
static int g_conf_valid;

static void compute_conflicts(void) {
    if (g_conf_valid) return;
    g_conf_valid = 1;
    g_conf_n = 0;
    {
        char drs[MAX_PATH], mdir[MAX_PATH];
        snprintf(drs, sizeof drs, "%s\\resources\\_common\\drs", g_wl.game_dir);
        snprintf(mdir, sizeof mdir, "%s\\mods", g_wl.root);
        free(g_conf_remap);
        g_conf_remap = NULL;
        g_conf_remap_n = 0;
        if (wl_slp_remap_compute(drs, mdir, &g_conf_remap, &g_conf_remap_n) != 0) { g_conf_remap = NULL; g_conf_remap_n = 0; }
    }
    int extend_by[32];                // base civ -> first enabled mod that extends it
    for (int c = 0; c < 32; c++) extend_by[c] = -1;
    for (int i = 0; i < g_wl.listed_count; i++) {
        g_conf_files[i] = 0;
        g_conf_partner[i] = -1;
        g_conf_extend[i] = 0;
        g_conf_extend_partner[i] = -1;
    }
    for (int i = 0; i < g_wl.listed_count; i++) {
        const WlMod *m = &g_wl.mods[i];
        if (!m->enabled) continue;
        char dir[MAX_PATH];
        snprintf(dir, sizeof dir, "%s\\resources", m->dir);
        int budget = 20000;           // files per mod; a bigger mod is only partly checked
        conf_walk(dir, "", 14695981039346656037ULL, i, 0, &budget);

        snprintf(dir, sizeof dir, "%s\\civs\\*.json", m->dir);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(dir, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            char path[MAX_PATH];
            snprintf(path, sizeof path, "%s\\civs\\%s", m->dir, fd.cFileName);
            size_t len = 0;
            char *text = wl_read_file(path, &len);
            if (!text) continue;
            char err[64];
            WlJsonVal *root = wl_json_parse(text, err, sizeof err);
            free(text);
            int base = root ? (int)wl_json_num(wl_json_get(root, "extend"), 0) : 0;
            if (root) wl_json_free(root);
            if (base < 1 || base > 31) continue;
            int other = extend_by[base];
            if (other < 0) { extend_by[base] = i; continue; }
            if (other == i) continue;
            g_conf_extend[i] = base;       g_conf_extend_partner[i] = other;
            g_conf_extend[other] = base;   if (g_conf_extend_partner[other] < 0) g_conf_extend_partner[other] = i;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (g_conf_n > 1) qsort(g_conf, (size_t)g_conf_n, sizeof *g_conf, cmp_conf);
    for (int a = 0; a < g_conf_n;) {
        int b = a + 1;
        while (b < g_conf_n && g_conf[b].h == g_conf[a].h) b++;
        if (b - a > 1) {
            for (int k = a; k < b; k++) {
                int mod = g_conf[k].mod;
                if (k > a && g_conf[k - 1].mod == mod) continue;   // same mod twice: not a conflict
                int other = -1;
                for (int j = a; j < b && other < 0; j++) if (g_conf[j].mod != mod) other = g_conf[j].mod;
                if (other < 0) continue;
                g_conf_files[mod]++;
                if (g_conf_partner[mod] < 0) g_conf_partner[mod] = other;
            }
        }
        a = b;
    }
}

static void format_details(int idx) {
    for (int i = 0; i < INFO_LINES; i++) g_d_info[i][0] = 0;
    if (idx < 0 || idx >= g_wl.listed_count) {
        snprintf(g_d_name, sizeof g_d_name, "%s", g_wl.listed_count ? "No mods in this list" : "No mods installed");
        g_d_ver_author[0] = 0;
        g_d_state[0] = 0;
        snprintf(g_d_desc, sizeof g_d_desc, "%s",
                 g_wl.listed_count ? "Pick another filter above the list."
                                   : "Get mods from the Mod Hub, or put mod folders into wololoader\\mods.");
        return;
    }
    const WlMod *m = &g_wl.mods[idx];
    snprintf(g_d_name, sizeof g_d_name, "%s", m->name);
    clip(g_d_name, 34);

    const char *ver = m->version;
    if ((ver[0] == 'v' || ver[0] == 'V') && ver[1] >= '0' && ver[1] <= '9') ver++;
    if (ver[0] && m->author[0])
        snprintf(g_d_ver_author, sizeof g_d_ver_author, "Version %s  -  by %s", ver, m->author);
    else if (ver[0])
        snprintf(g_d_ver_author, sizeof g_d_ver_author, "Version %s", ver);
    else if (m->author[0])
        snprintf(g_d_ver_author, sizeof g_d_ver_author, "by %s", m->author);
    else
        g_d_ver_author[0] = 0;

    if (_stricmp(m->id, "WololoaderBase") == 0)
        snprintf(g_d_state, sizeof g_d_state, "%s", m->enabled ? "On: core features and scripts" : "Off");
    else
        snprintf(g_d_state, sizeof g_d_state, "%s", m->enabled ? "On: loads in every game" : "Off: not loaded");

    // Civilizations & Game modes
    int line = 0;
    char civs[400];
    int units = 0;
    read_civs(m, civs, sizeof civs, &units);
    if (civs[0]) snprintf(g_d_info[line], sizeof g_d_info[0], "Civilizations: %s", civs);
    else snprintf(g_d_info[line], sizeof g_d_info[0], "Civilizations: none");
    clip(g_d_info[line], INFO_CHARS);
    line++;

    char modes[400];
    read_game_modes(m, modes, sizeof modes);
    if (modes[0] && line < INFO_LINES) {
        snprintf(g_d_info[line], sizeof g_d_info[0], "Game modes: %s", modes);
        clip(g_d_info[line], INFO_CHARS);
        line++;
    }

    // Contents
    char sub[MAX_PATH], part[64], contents[256] = "";
    if (units) { snprintf(part, sizeof part, "%d custom unit%s", units, units == 1 ? "" : "s"); append_part(contents, sizeof contents, part); }
    snprintf(sub, sizeof sub, "%s\\scripts", m->dir);
    int scripts = count_glob(sub, "*.lua");
    if (scripts) { snprintf(part, sizeof part, "%d Lua script%s", scripts, scripts == 1 ? "" : "s"); append_part(contents, sizeof contents, part); }
    snprintf(sub, sizeof sub, "%s\\resources", m->dir);
    int res = count_files(sub, 0);
    if (res) { snprintf(part, sizeof part, "%d game file%s replaced", res, res == 1 ? "" : "s"); append_part(contents, sizeof contents, part); }
    snprintf(sub, sizeof sub, "%s\\history", m->dir);
    if (count_files(sub, 0)) append_part(contents, sizeof contents, "history pages");
    snprintf(g_d_info[line], sizeof g_d_info[0], "Contents: %s", contents[0] ? contents : "settings only");
    clip(g_d_info[line], INFO_CHARS);
    line++;

    // Source: Mod Hub (.hub.json in the mod folder) or a local folder
    char mods_dir[MAX_PATH];
    snprintf(mods_dir, sizeof mods_dir, "%s\\mods", g_wl.root);
    HubLocalState st;
    memset(&st, 0, sizeof st);
    hub_inspect_local_mod(mods_dir, m->id, &st);
    const char *upd = update_for(m);
    if (upd)
        snprintf(g_d_info[line], sizeof g_d_info[0], "Update: version %s is in the Mod Hub (press Update)", upd);
    else if (st.hub_managed)
        snprintf(g_d_info[line], sizeof g_d_info[0], "Source: Mod Hub (up to date)");
    else
        snprintf(g_d_info[line], sizeof g_d_info[0], "Source: local folder");
    line++;

    snprintf(g_d_info[line], sizeof g_d_info[0], "Folder: wololoader\\mods\\%s", m->id);
    clip(g_d_info[line], INFO_CHARS);
    line++;

    // Conflicts with other enabled mods (compute_conflicts). For files the mod that
    // comes later in the list wins (files.c tbl_put); the list is sorted by folder.
    char conf[400] = "";
    if (m->enabled && g_conf_files[idx] > 0 && g_conf_partner[idx] >= 0) {
        int p = g_conf_partner[idx];
        snprintf(part, sizeof part, "%d file%s", g_conf_files[idx], g_conf_files[idx] == 1 ? "" : "s");
        size_t used = strlen(conf);
        snprintf(conf + used, sizeof conf - used, "%s also in %s (%s wins)", part, g_wl.mods[p].name,
                 p > idx ? g_wl.mods[p].name : m->name);
    }
    if (m->enabled && g_conf_extend[idx] > 0 && g_conf_extend_partner[idx] >= 0) {
        size_t used = strlen(conf);
        snprintf(conf + used, sizeof conf - used, "%scivilization %d also changed by %s",
                 used ? "; " : "", g_conf_extend[idx], g_wl.mods[g_conf_extend_partner[idx]].name);
    }
    if (conf[0]) snprintf(g_d_info[line], sizeof g_d_info[0], "Conflicts: %s", conf);
    else snprintf(g_d_info[line], sizeof g_d_info[0], "Conflicts: none");
    clip(g_d_info[line], INFO_CHARS);

    // WlMod.description holds 255 bytes; the detail pane reads the whole text from mod.json.
    g_d_desc[0] = 0;
    char jpath[MAX_PATH], jerr[64] = "";
    snprintf(jpath, sizeof jpath, "%s\\mod.json", m->dir);
    char *jtext = wl_read_file(jpath, NULL);
    if (jtext) {
        WlJsonVal *jroot = wl_json_parse(jtext, jerr, sizeof jerr);
        free(jtext);
        const char *d = jroot ? wl_json_str(wl_json_get(jroot, "description"), NULL) : NULL;
        if (d) snprintf(g_d_desc, sizeof g_d_desc, "%s", d);
        if (jroot) wl_json_free(jroot);
    }
    if (!g_d_desc[0]) snprintf(g_d_desc, sizeof g_d_desc, "%s", m->description[0] ? m->description : "No description.");
}

// ---------------------------------------------------------------------------
// Look (0.7.5 "Codex"): every visible element is a picture drawn by uiart.c in Wololoader's
// own fonts (Cinzel, EB Garamond) and shown as an image panel. Clicks and hover are taken
// from the screen's own mouse handlers (ScreenPanel vtable copy: slot 27 mouse down
// 0x4907c0 thiscall(btn, x, y, a, b) ret 0x14, slot 28 mouse move 0x490800 thiscall(x, y,
// a, b) ret 0x10; both get pixel coordinates, the same space as ScaleRect's output, checked
// with the main menu label 2026-11-28) and acted on from the screen tick (slot 17).

static void *mod_icon(void *s, const WlMod *m, int x, int y, int size) {
    int own = m->icon[0] && GetFileAttributesA(m->icon) != INVALID_FILE_ATTRIBUTES;
    int px = (int)(size * ua_scale() + 0.5f);
    const char *path = own ? wl_icon_scaled(m->icon, m->id, px) : ul_shield(m->id, m->name, size);
    void *p = path ? ua_panel(s, path, x, y, size, size, NULL) : NULL;
    if (!p && own) p = ua_panel(s, ul_shield(m->id, m->name, size), x, y, size, size, NULL);
    return p;
}

// "Civilization", "Game mode", "Scripts" or "Mod" and the first sentence of the description.
static void mod_kind(const WlMod *m, char *kind, size_t cap) {
    char civs[256], modes[256], sub[MAX_PATH];
    int units = 0;
    read_civs(m, civs, sizeof civs, &units);
    read_game_modes(m, modes, sizeof modes);
    snprintf(sub, sizeof sub, "%s\\scripts", m->dir);
    if (civs[0]) snprintf(kind, cap, "Civilization");
    else if (modes[0]) snprintf(kind, cap, "Game mode");
    else if (wl_mod_campaign_count(m->dir)) snprintf(kind, cap, "Campaign");    // scenarios.c
    else if (wl_mod_scenario_count(m->dir)) snprintf(kind, cap, "Scenarios");   // scenarios.c
    else if (count_glob(sub, "*.lua")) snprintf(kind, cap, "Scripts");
    else snprintf(kind, cap, "Mod");
}

static void tagline(const WlMod *m, char *out, size_t cap) {
    char kind[32];
    mod_kind(m, kind, sizeof kind);
    char first[200] = "";
    const char *d = m->description;
    size_t n = 0;
    while (d[n] && d[n] != '.' && d[n] != ':' && d[n] != '\n' && n + 1 < sizeof first) n++;
    memcpy(first, d, n);
    first[n] = 0;
    if (_stricmp(m->id, "WololoaderBase") == 0) snprintf(out, cap, "Core features and scripts");
    else if (first[0]) snprintf(out, cap, "%s " UL_DOT " %s", kind, first);
    else snprintf(out, cap, "%s", kind);
}

#define CARD_W UL_CARD_W
#define CARD_H UL_CARD_H

// List card for a mod: badge UPDATE / CONFLICT, faded when off.
static const char *pic_card(int mod_idx, int selected, int hover) {
    const WlMod *m = &g_wl.mods[mod_idx];
    char tag[256];
    tagline(m, tag, sizeof tag);
    int conflict = m->enabled && (g_conf_files[mod_idx] > 0 || g_conf_extend[mod_idx] > 0);
    const char *upd = update_for(m);
    return ul_card(m->name, upd ? "UPDATE" : conflict ? "CONFLICT" : NULL,
                   upd ? UA_RGB(176, 106, 18) : UA_RGB(150, 40, 28), tag, !m->enabled, selected, hover);
}

// Vanilla Mode switch for the wood under the parchment: seal, name, what it does.
static const char *pic_vanilla(int on, int hover) {
    char key[64], *path = ul_slot();
    snprintf(key, sizeof key, "vanilla|%d|%d", on, hover);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(300, 42);
    if (!c) return NULL;
    if (hover) ua_round_rect(c, 0, 0, 300, 42, 5, UA_ARGB(70, 255, 230, 170), UA_ARGB(40, 255, 230, 170), UA_ARGB(150, 240, 208, 138), 1);
    if (on) ua_circle(c, 21, 21, 15, UA_RGB(214, 76, 62), UA_RGB(132, 26, 20), UA_RGB(104, 18, 14), 1.5f);
    else ua_circle(c, 21, 21, 15, UA_RGB(196, 184, 156), UA_RGB(120, 108, 86), UA_RGB(90, 80, 62), 1.5f);
    ua_text(c, UA_TITLE, 9, UA_RGB(255, 243, 214), 6, 6, 30, 30, UA_CENTER | UA_VCENTER | UA_SHADOW, on ? "ON" : "OFF");
    ua_text(c, UA_TITLE, 15, hover ? UA_RGB(255, 236, 190) : UL_ON_WOOD, 44, 1, 250, 22, UA_SHADOW, "Vanilla Mode");
    ua_text(c, UA_ITALIC, 14, UA_RGB(226, 206, 160), 44, 21, 250, 20, UA_SHADOW | UA_ELLIPSIS,
            on ? "next start: no mods (for online games)" : "off: mods load as usual");
    ua_save(c, path);
    ua_free(c);
    return path;
}

// ---------------------------------------------------------------------------
// Screen state for clicks

enum {
    W_TAB_HUB = 1, W_TAB_CREATE,
    W_FILTER = 10,                      // + filter
    W_CARD = 20,                        // + row
    W_SEAL = 40,                        // + row
    W_PREV = 60, W_NEXT,
    W_TOGGLE = 70, W_SEAL_DETAIL, W_SETTINGS, W_FOLDER, W_EDIT, W_UPDATE,
    W_SET_DONE = 80, W_SET_DEF, W_SET_PREV, W_SET_NEXT,
    W_SET_VAL = 90,                     // + row: bool / choice / "+"
    W_SET_MINUS = 110,                  // + row
    W_VANILLA = 130, W_RELOAD, W_OPENMODS, W_BACK,
    W_MATCH = 140,                      // lobby view: make my mods equal to the host's (ui_sync.c)
    W_PACK,                             // install a mod pack from the clipboard / packs folder
};

static volatile LONG g_pending_click;
static int g_mouse_x = -1, g_mouse_y = -1;
typedef int (__thiscall *MouseDown_t)(void *self, int btn, int x, int y, int a, int b);
typedef int (__thiscall *MouseMove_t)(void *self, int x, int y, int a, int b);
typedef void (__thiscall *Tick_t)(void *self);
static MouseDown_t g_orig_mouse_down;
static MouseMove_t g_orig_mouse_move;
static Tick_t g_orig_tick;
#define VT_TICK        17
#define VT_MOUSE_DOWN  27
#define VT_MOUSE_MOVE  28

static void *g_note_panel;

static void set_note(const char *text) {
    snprintf(g_note, sizeof g_note, "%s", text ? text : "");
    // The note is a picture: show the new one by building the screen again.
    if (g_screen) rebuild_screen();
}

// ---------------------------------------------------------------------------
// Screen lifetime

// Delete a screen safely from inside its own click handler: the game's ModManager
// "Close" path (0x6f181b..0x6f1868) builds a std::function on the stack ({vtbl
// 0x9d7e18, [4] = screen, [0x24] = &itself}, 0x28 bytes; its call slot 0x6a5390 runs
// screen->vtbl[0](1)), hands it to the deferred queue 0x4382e0 (cdecl, 1 arg) and then
// destroys the local copy with vtbl slot 4 (0x428c80, __thiscall(fn, free_it), arg =
// (impl != &local)). Deleting a screen that is not current just removes it.
typedef void (__cdecl *Defer_t)(void *fn);
typedef void (__thiscall *FnDestroy_t)(void *fn, int free_it);
static void defer_delete_screen(void *screen) {
    DWORD f[10];
    memset(f, 0, sizeof f);
    f[0] = 0x9d7e18;
    f[1] = (DWORD)screen;
    f[9] = (DWORD)f;
    ((Defer_t)0x4382e0)(f);
    void *impl = (void *)f[9];
    if (impl) ((FnDestroy_t)(*(void ***)impl)[4])(impl, impl != (void *)f);
}

static void show_screen(void) {
    ((SetCurrent_t)ADDR_SET_CURRENT)(*(void **)ADDR_SCREEN_MGR, g_screen);
}

// Builds a fresh screen from the current state and shows it; the old one is
// deleted through the game's deferred queue.
static void rebuild_screen(void) {
    void *old = g_screen;
    g_screen = create_screen();
    if (g_screen) show_screen();
    if (old) defer_delete_screen(old);
}

int wl_mods_is_readonly_open(void) {
    return g_return_screen != NULL;
}

// ---------------------------------------------------------------------------
// Actions

static void toggle_selected(void) {
    if (g_selected_mod < 0 || g_selected_mod >= g_wl.listed_count) return;
    WlMod *m = &g_wl.mods[g_selected_mod];
    BOOL new_state = !m->enabled;
    if (!wl_set_mod_enabled(m->dir, new_state)) {
        wl_log("mods: failed to update mod.json for '%s'", m->id);
        set_note("Could not save the change (mod.json is not writable).");
        return;
    }
    m->enabled = new_state;
    g_mods_dirty = 1;
    g_conf_valid = 0;
    g_wl.mod_count = enabled_count();
    g_keep_mod = g_selected_mod;   // stays in the list until the filter or page changes
    wl_log("mods: mod '%s' %s", m->id, new_state ? "enabled" : "disabled");
    ul_snd_own(new_state ? "seal_on" : "seal_off");
    if (g_wl_vanilla)
        set_note("Saved. Restart required (Vanilla Mode is on).");
    else if (_stricmp(m->id, "WololoaderBase") == 0)
        set_note("Saved. Binary patches need a restart; Back reloads the scripts.");
    else
        set_note("Saved. Back or Reload applies it, no restart needed.");
}

// Writes the selected mod's settings; Back / Reload then restarts its scripts.
static void save_settings(void) {
    if (g_selected_mod < 0) return;
    const WlMod *m = &g_wl.mods[g_selected_mod];
    if (wl_settings_save(m, g_set, g_set_count)) {
        g_mods_dirty = 1;
        wl_content_checksum_invalidate();   // settings are part of the multiplayer check
        snprintf(g_note, sizeof g_note, "Saved. Back or Reload applies it.");
        wl_log("mods: settings of '%s' saved", m->id);
    } else {
        snprintf(g_note, sizeof g_note, "Could not save the settings (wololoader\\settings).");
    }
}

static void go_back(void) {
    if (g_return_screen) {                      // opened read-only from the lobby
        void *back = g_return_screen;
        g_return_screen = NULL;
        ((SetCurrent_t)ADDR_SET_CURRENT)(*(void **)ADDR_SCREEN_MGR, back);
        // Remove the Mods screen from the screen list: left below the lobby, it was
        // shown again when the lobby closed (Cancel/Back, seen in game 2026-11-15).
        defer_delete_screen(g_screen);
        g_screen = NULL;
        return;
    }
    if (g_mods_dirty || wl_hotreload_mods_changed()) {
        char msg[512] = "";
        wl_hotreload_run(0, msg, sizeof msg);
        g_mods_dirty = 0;
    }
    // Rebuilt on the next open so counts and new mods show the current state.
    void *old = g_screen;
    g_screen = NULL;
    g_note[0] = 0;
    g_settings_mode = 0;
    g_conf_valid = 0;
    g_keep_mod = -1;
    ((SetCurrentByName_t)ADDR_SET_CURRENT_BY_NAME)(*(void **)ADDR_SCREEN_MGR, "Main Menu");
    if (old) defer_delete_screen(old);
}

static void do_click(int id) {
    int ro = g_return_screen != NULL;
    if (id == W_BACK) { go_back(); return; }
    if (id >= W_FILTER && id < W_FILTER + FILTER_COUNT) {
        int f = id - W_FILTER;
        if (g_filter != f) { g_filter = f; g_page = 0; g_selected_mod = -1; g_settings_mode = 0; g_keep_mod = -1; rebuild_screen(); }
        return;
    }
    if (id == W_PREV || id == W_NEXT) {
        int pages = g_view_count > 0 ? (g_view_count + PAGE_SIZE - 1) / PAGE_SIZE : 1;
        int np = g_page + (id == W_NEXT ? 1 : -1);
        if (np >= 0 && np < pages) { g_page = np; g_selected_mod = -1; g_settings_mode = 0; g_keep_mod = -1; rebuild_screen(); }
        return;
    }
    if (id >= W_CARD && id < W_CARD + PAGE_SIZE) {
        int mi = g_row_mod[id - W_CARD];
        if (mi >= 0 && mi != g_selected_mod) { g_selected_mod = mi; g_settings_mode = 0; rebuild_screen(); }
        return;
    }
    // Lobby view: the one thing that may change mods there, on its own screen (ui_sync.c).
    if (id == W_MATCH) { if (ro) wl_sync_open(1); return; }
    if (ro) return;   // nothing below changes mods; hidden in the lobby view anyway
    if (id == W_PACK) { wl_sync_open(0); return; }
    if (id >= W_SEAL && id < W_SEAL + PAGE_SIZE) {
        int mi = g_row_mod[id - W_SEAL];
        if (mi >= 0) { g_selected_mod = mi; g_settings_mode = 0; toggle_selected(); }
        return;
    }
    if (id == W_TOGGLE || id == W_SEAL_DETAIL) { toggle_selected(); return; }
    if (id == W_SETTINGS) { g_settings_mode = 1; g_set_page = 0; rebuild_screen(); return; }
    if (id == W_SET_DONE) { g_settings_mode = 0; rebuild_screen(); return; }
    if (id == W_SET_PREV || id == W_SET_NEXT) { g_set_page += id == W_SET_NEXT ? 1 : -1; rebuild_screen(); return; }
    if (id == W_SET_DEF) {
        for (int i = 0; i < g_set_count; i++) {
            g_set[i].on = g_set[i].def_on;
            g_set[i].num = g_set[i].def_num;
            g_set[i].choice = g_set[i].def_choice;
        }
        save_settings();
        rebuild_screen();
        return;
    }
    if ((id >= W_SET_VAL && id < W_SET_VAL + SET_ROWS) || (id >= W_SET_MINUS && id < W_SET_MINUS + SET_ROWS)) {
        int r = id >= W_SET_MINUS ? id - W_SET_MINUS : id - W_SET_VAL;
        int si = g_set_row[r];
        if (si < 0) return;
        wl_setting_step(&g_set[si], id >= W_SET_MINUS ? -1 : 1);
        save_settings();
        rebuild_screen();
        return;
    }
    if (id == W_FOLDER && g_selected_mod >= 0) { wl_open_folder(g_wl.mods[g_selected_mod].dir); return; }
    if (id == W_EDIT && g_selected_mod >= 0) {
        char args[96];
        snprintf(args, sizeof args, "--mod %s", g_wl.mods[g_selected_mod].id);
        set_note(wl_launch_scriptorium_args(args) ? "Scriptorium opened on this mod. Press Reload after saving."
                                                  : "Scriptorium.exe not found in the wololoader folder.");
        return;
    }
    if (id == W_VANILLA) {
        BOOL on = !wl_vanilla_flag_exists();
        if (wl_vanilla_set(on)) {
            g_mods_dirty = 1;
            wl_log("Vanilla Mode set to %s (next start)", on ? "on" : "off");
            ul_snd_own(on ? "seal_on" : "seal_off");
            set_note(on ? "Vanilla Mode on next start: no mods, no patches (for online games)."
                        : "Vanilla Mode off: mods load again on next start.");
        }
        return;
    }
    if (id == W_RELOAD) {
        char msg[512] = "";
        wl_hotreload_run(1, msg, sizeof msg);
        g_mods_dirty = 0;
        g_conf_valid = 0;
        set_note(msg);
        return;
    }
    if (id == W_TAB_HUB || id == W_UPDATE) { wl_hub_open(g_screen, 0); return; }
    if (id == W_TAB_CREATE) {
        set_note(wl_launch_scriptorium() ? "Scriptorium opened. Press Reload after saving."
                                         : "Scriptorium.exe not found in the wololoader folder.");
        return;
    }
    if (id == W_OPENMODS) {
        char dir[MAX_PATH];
        snprintf(dir, MAX_PATH, "%s\\mods", g_wl.root);
        wl_open_folder(dir);
        return;
    }
}

static int __fastcall on_mouse_down(void *self, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx;
    if (btn == 1 && self == g_screen) {
        int id = ua_widget_at(self, x, y);
        if (id) {
            // Seals and switches get Wololoader's own sound when they change (toggle_selected).
            int seal = (id >= W_SEAL && id < W_SEAL + PAGE_SIZE) || id == W_SEAL_DETAIL || id == W_TOGGLE || id == W_VANILLA;
            if (!seal) ul_snd_game(50301);
            InterlockedExchange(&g_pending_click, id);
            return 1;
        }
    }
    return g_orig_mouse_down(self, btn, x, y, a, b);
}

static int __fastcall on_mouse_move(void *self, void *edx, int x, int y, int a, int b) {
    (void)edx;
    if (self == g_screen) {
        g_mouse_x = x;
        g_mouse_y = y;
        if (ua_widgets_hover(self, x, y)) ul_snd_game(50338);
    }
    return g_orig_mouse_move(self, x, y, a, b);
}

static void __fastcall on_tick(void *self, void *edx) {
    (void)edx;
    g_orig_tick(self);
    if (self != g_screen) return;
    LONG id = InterlockedExchange(&g_pending_click, 0);
    if (id) do_click((int)id);
}

static int __fastcall on_event(void *self, void *edx, void *panel, int code, int a, int b) {
    (void)edx;
    return g_orig_event(self, panel, code, a, b);
}

// ---------------------------------------------------------------------------
// Building the screen

// Fills g_view from the filter and makes page / selection valid.
static void build_view(void) {
    g_view_count = 0;
    for (int i = 0; i < g_wl.listed_count; i++) {
        int on = g_wl.mods[i].enabled ? 1 : 0, pass;
        if (g_filter == FILTER_UPD) pass = update_for(&g_wl.mods[i]) != NULL;
        else pass = g_filter == FILTER_ALL || (g_filter == FILTER_ON) == on;
        if (pass || i == g_keep_mod) g_view[g_view_count++] = i;
    }
    int pages = g_view_count > 0 ? (g_view_count + PAGE_SIZE - 1) / PAGE_SIZE : 1;
    if (g_page >= pages) g_page = pages - 1;
    if (g_page < 0) g_page = 0;
    int start = g_page * PAGE_SIZE, end = start + PAGE_SIZE;
    if (end > g_view_count) end = g_view_count;
    int found = 0;
    for (int v = start; v < end; v++) if (g_view[v] == g_selected_mod) found = 1;
    if (!found) {
        for (int v = 0; v < g_view_count && !found; v++)
            if (g_view[v] == g_selected_mod) { g_page = v / PAGE_SIZE; found = 1; }
    }
    if (!found) g_selected_mod = start < end ? g_view[start] : -1;
}

// Layout (reference units, scr2p background: parchment about x 225..1140, y 15..620,
// with the dragon ornaments in its top corners).
#define COL_L       250
#define COL_R       670
#define COL_R_W     450
#define CARDS_Y     128
#define CARD_STEP   58
#define ACT_Y       548
#define FOOT_Y      652

static void build_detail(void *s, int ro, int creator) {
    format_details(g_selected_mod);
    if (g_selected_mod < 0) {
        ul_add_text(s, UA_TITLE, 24, UL_INK_TITLE, COL_R, 104, COL_R_W, 40, UA_ELLIPSIS, g_d_name);
        ul_add_text(s, UA_BODY, 17, UL_INK, COL_R, 150, COL_R_W, 120, UA_WRAP, g_d_desc);
        return;
    }
    const WlMod *m = &g_wl.mods[g_selected_mod];
    const char *upd = update_for(m);
    mod_icon(s, m, COL_R, 98, 96);
    ul_add_text(s, UA_TITLE, 26, UL_INK_TITLE, COL_R + 110, 100, COL_R_W - 110, 40, UA_ELLIPSIS, g_d_name);
    char kind[32], meta[320];
    mod_kind(m, kind, sizeof kind);
    snprintf(meta, sizeof meta, "%s%s%s", g_d_ver_author, g_d_ver_author[0] ? "  " UL_DOT "  " : "", kind);
    ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, COL_R + 110, 140, COL_R_W - 110, 24, UA_ELLIPSIS, meta);

    // State line: seal (toggles), "Enabled" / "Disabled", update note, Disable / Enable button.
    int pix[4];
    if (!ro) {
        void *n = ua_panel(s, ul_seal(m->enabled, 26, 0), COL_R + 110, 168, 26, 26, pix);
        void *hv = ua_panel(s, ul_seal(m->enabled, 26, 1), COL_R + 110, 168, 26, 26, NULL);
        if (n) ua_widget_add(W_SEAL_DETAIL, n, hv, pix);
    } else {
        ua_panel(s, ul_seal(m->enabled, 26, 0), COL_R + 110, 168, 26, 26, NULL);
    }
    char state[160];
    if (upd) snprintf(state, sizeof state, "%s  " UL_DOT "  update %s ready", m->enabled ? "Enabled" : "Disabled", upd);
    else snprintf(state, sizeof state, "%s", m->enabled ? "Enabled" : "Disabled");
    ul_add_text(s, UA_BODY_BOLD, 16, m->enabled ? UL_INK_GREEN : UL_INK_SOFT, COL_R + 144, 170, 200, 24, UA_ELLIPSIS, state);
    if (!ro) ul_add_button(s, W_TOGGLE, m->enabled ? "Disable" : "Enable", COL_R + COL_R_W - 96, 166, 96, 30, m->enabled ? UL_RED : UL_GREEN);
    ua_panel(s, ul_line(COL_R_W), COL_R, 210, COL_R_W, 2, NULL);

    g_set_count = wl_settings_load(m, g_set, WL_MAX_SETTINGS);
    if (ro || g_set_count == 0) g_settings_mode = 0;
    for (int r = 0; r < SET_ROWS; r++) g_set_row[r] = -1;

    if (g_settings_mode) {
        int pages = (g_set_count + SET_ROWS - 1) / SET_ROWS;
        if (g_set_page >= pages) g_set_page = pages - 1;
        if (g_set_page < 0) g_set_page = 0;
        char title[96];
        if (pages > 1) snprintf(title, sizeof title, "SETTINGS  " UL_DOT "  PAGE %d OF %d", g_set_page + 1, pages);
        else snprintf(title, sizeof title, "SETTINGS");
        ul_add_text(s, UA_TITLE, 14, UL_INK_GOLD, COL_R, 222, COL_R_W, 22, 0, title);
        ul_add_text(s, UA_ITALIC, 14, UL_INK_SOFT, COL_R, 242, COL_R_W, 20, 0, "Saved at once; Back or Reload applies them.");
        for (int r = 0; r < SET_ROWS; r++) {
            int si = g_set_page * SET_ROWS + r;
            if (si >= g_set_count) break;
            g_set_row[r] = si;
            int y = 268 + r * 38;
            char val[64];
            wl_setting_text(&g_set[si], val, sizeof val);
            ul_add_text(s, UA_BODY, 17, UL_INK, COL_R, y, 250, 32, UA_VCENTER | UA_ELLIPSIS, g_set[si].name);
            if (g_set[si].type == WL_SET_NUMBER) {
                ul_add_button(s, W_SET_MINUS + r, "-", COL_R + 262, y, 34, 32, UL_BROWN);
                ul_add_text(s, UA_BODY_BOLD, 17, UL_INK_GOLD, COL_R + 300, y, 110, 32, UA_CENTER | UA_VCENTER, val);
                ul_add_button(s, W_SET_VAL + r, "+", COL_R + 416, y, 34, 32, UL_BROWN);
            } else {
                ul_add_button(s, W_SET_VAL + r, val, COL_R + 262, y, 188, 32, UL_BROWN);
            }
        }
        ul_add_button(s, W_SET_DONE, "Done", COL_R, ACT_Y, 110, 36, UL_GOLD);
        ul_add_button(s, W_SET_DEF, "Defaults", COL_R + 120, ACT_Y, 120, 36, UL_BROWN);
        if (pages > 1) {
            ul_add_button(s, W_SET_PREV, "<", COL_R + COL_R_W - 84, ACT_Y, 40, 36, UL_BROWN);
            ul_add_button(s, W_SET_NEXT, ">", COL_R + COL_R_W - 40, ACT_Y, 40, 36, UL_BROWN);
        }
        return;
    }

    // Chips: what the mod brings.
    const char *chips[8];
    char cbuf[6][96];
    int nc = 0;
    char civs[256], modes[256], sub[MAX_PATH];
    int units = 0;
    read_civs(m, civs, sizeof civs, &units);
    read_game_modes(m, modes, sizeof modes);
    if (civs[0]) { snprintf(cbuf[nc], sizeof cbuf[0], "Civilization: %s", civs); chips[nc] = cbuf[nc]; nc++; }
    if (modes[0]) { snprintf(cbuf[nc], sizeof cbuf[0], "Game mode: %s", modes); chips[nc] = cbuf[nc]; nc++; }
    if (units) { snprintf(cbuf[nc], sizeof cbuf[0], "%d unit%s", units, units == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    int scens = wl_mod_scenario_count(m->dir);   // <mod>\scenarios\*.aoe2scenario (scenarios.c)
    if (scens) { snprintf(cbuf[nc], sizeof cbuf[0], "%d scenario%s", scens, scens == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    int camps = wl_mod_campaign_count(m->dir);   // <mod>\campaigns\*.aoe2campaign (scenarios.c)
    if (camps) { snprintf(cbuf[nc], sizeof cbuf[0], "%d campaign%s", camps, camps == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    snprintf(sub, sizeof sub, "%s\\scripts", m->dir);
    int scripts = count_glob(sub, "*.lua");
    if (scripts) { snprintf(cbuf[nc], sizeof cbuf[0], "%d Lua script%s", scripts, scripts == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    snprintf(sub, sizeof sub, "%s\\resources", m->dir);
    int res = count_files(sub, 0);
    if (res && nc < 6) { snprintf(cbuf[nc], sizeof cbuf[0], "%d game file%s", res, res == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    if (g_set_count && nc < 6) { snprintf(cbuf[nc], sizeof cbuf[0], "%d setting%s", g_set_count, g_set_count == 1 ? "" : "s"); chips[nc] = cbuf[nc]; nc++; }
    if (nc) ua_panel(s, ul_chips(chips, nc, COL_R_W), COL_R, 220, COL_R_W, 26, NULL);

    ul_add_text(s, UA_BODY, 17, UL_INK, COL_R, 256, COL_R_W, 132, UA_WRAP | UA_ELLIPSIS, g_d_desc);

    // Source / update, folder and conflicts (format_details' info lines; their order varies).
    char small[1600] = "";
    for (int i = 0; i < INFO_LINES; i++) {
        const char *l = g_d_info[i];
        if (!l[0] || !strncmp(l, "Civilizations:", 14) || !strncmp(l, "Game modes:", 11) ||
            !strncmp(l, "Contents:", 9) || !strcmp(l, "Conflicts: none")) continue;
        size_t used = strlen(small);
        snprintf(small + used, sizeof small - used, "%s%s", used ? "\n" : "", l);
    }
    ul_add_text(s, UA_ITALIC, 14, UL_INK_SOFT, COL_R, 394, COL_R_W, 62, UA_WRAP, small);

    // Settings preview: the first two.
    if (g_set_count > 0) {
        ul_add_text(s, UA_TITLE, 13, UL_INK_GOLD, COL_R, 462, COL_R_W, 20, 0, "SETTINGS");
        for (int i = 0; i < g_set_count && i < 2; i++) {
            char val[64];
            wl_setting_text(&g_set[i], val, sizeof val);
            ua_panel(s, ul_setting_row(g_set[i].name, val, COL_R_W), COL_R, 484 + i * 26, COL_R_W, 24, NULL);
        }
    }

    if (ro) return;
    int x = COL_R;
    if (g_set_count > 0) { ul_add_button(s, W_SETTINGS, "Settings", x, ACT_Y, 104, 36, UL_BROWN); x += 114; }
    ul_add_button(s, W_FOLDER, "Folder", x, ACT_Y, 96, 36, UL_BROWN);
    x += 106;
    if (creator) { ul_add_button(s, W_EDIT, "Scriptorium", x, ACT_Y, 128, 36, UL_BROWN); x += 138; }
    if (upd && x + 96 <= COL_R + COL_R_W) ul_add_button(s, W_UPDATE, "Update", x, ACT_Y, 96, 36, UL_GOLD);
}

static void *create_screen(void) {
    wl_log("mods: create");
    // A mod folder deleted outside the game (file manager) is still in the list: read the mods
    // folder again so the screen only shows what is there. Leaving the Mods screen then runs the
    // usual main-menu reload, which takes the deleted mod out of the game data.
    for (int i = 0; i < g_wl.listed_count; i++) {
        if (GetFileAttributesA(g_wl.mods[i].dir) == INVALID_FILE_ATTRIBUTES) {
            wl_log("mods: '%s' was removed from the mods folder, reading the folder again", g_wl.mods[i].id);
            wl_scan_mods();
            wl_basemod_reload();
            g_conf_valid = 0;
            g_keep_mod = -1;
            if (g_selected_mod >= g_wl.listed_count) g_selected_mod = g_wl.listed_count ? 0 : -1;
            break;
        }
    }
    wl_civs_ensure();  // so a build error can be shown
    void *s = ((New_t)ADDR_GAME_NEW)(SCREENPANEL_SIZE);
    if (!s) return NULL;
    memset(s, 0, SCREENPANEL_SIZE);
    ((ScreenCtor_t)ADDR_SCREEN_CTOR)(s, "Wololoader Mods");

    memcpy(g_vtable_block, (void *)(SCREENPANEL_VTBL - 4), sizeof g_vtable_block);
    g_orig_event = (Event_t)g_vtable[VT_EVENT];
    g_orig_tick = (Tick_t)g_vtable[VT_TICK];
    g_orig_mouse_down = (MouseDown_t)g_vtable[VT_MOUSE_DOWN];
    g_orig_mouse_move = (MouseMove_t)g_vtable[VT_MOUSE_MOVE];
    g_vtable[VT_EVENT] = (void *)on_event;
    g_vtable[VT_TICK] = (void *)on_tick;
    g_vtable[VT_MOUSE_DOWN] = (void *)on_mouse_down;
    g_vtable[VT_MOUSE_MOVE] = (void *)on_mouse_move;
    *(void **)s = g_vtable;

    ((SetBg_t)ADDR_SET_BACKGROUND)(s, "scr2p", 0xc3a4, 0);
    int ref[2] = { REF_W, REF_H };
    ((SetRef_t)ADDR_SET_REF_SIZE)(s, ref);
    // Pictures are drawn for the real screen size: the panels are stretched to it, the
    // pictures are shown at their own size.
    int cur_w = *(int *)((BYTE *)s + 0xc0);
    ua_set_scale(cur_w > 0 ? cur_w / (float)REF_W : 1.0f);
    ua_widgets_reset(s);
    InterlockedExchange(&g_pending_click, 0);

    build_view();
    compute_conflicts();
    wl_mods_check_updates();
    int ro = g_return_screen != NULL;
    g_screen_ro = ro;
    int creator = has_scriptorium();
    int on = enabled_count();
    DWORD t0 = GetTickCount();

    // ---- header ----
    char base_icon[MAX_PATH];
    snprintf(base_icon, sizeof base_icon, "%s\\mods\\WololoaderBase\\icon.png", g_wl.root);
    if (GetFileAttributesA(base_icon) != INVALID_FILE_ATTRIBUTES)
        ua_panel(s, wl_icon_scaled(base_icon, "WololoaderBase", (int)(50 * ua_scale() + 0.5f)), 262, 24, 50, 50, NULL);
    ul_add_text(s, UA_TITLE, 32, UL_INK_TITLE, 322, 18, 360, 42, 0, ro ? "Mods in this game" : "Mods");
    char sub[160];
    snprintf(sub, sizeof sub, "%d of %d mods on  " UL_DOT "  Wololoader %s", on, g_wl.listed_count, WOLOLOADER_VERSION);
    ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, 324, 58, 400, 24, 0, sub);
    if (!ro) {
        int pix[4];
        ua_panel(s, ul_button("Installed", 118, 34, UL_GOLD, 0), 750, 30, 118, 34, pix);
        ul_add_button(s, W_TAB_HUB, "Mod Hub", 876, 30, 112, 34, UL_BROWN);
        if (creator) ul_add_button(s, W_TAB_CREATE, "Create", 996, 30, 104, 34, UL_BROWN);
    }
    ua_panel(s, ul_line(870), COL_L, 90, 870, 2, NULL);

    // ---- left: filters, cards, pager ----
    int updates = 0;
    for (int i = 0; i < g_wl.listed_count; i++) if (update_for(&g_wl.mods[i])) updates++;
    int fx = COL_L;
    for (int f = 0; f < FILTER_COUNT; f++) {
        if (f == FILTER_UPD && !updates && g_filter != FILTER_UPD) continue;
        char label[32];
        int n = f == FILTER_ALL ? g_wl.listed_count : f == FILTER_ON ? on : f == FILTER_OFF ? g_wl.listed_count - on : updates;
        snprintf(label, sizeof label, "%s %d", f == FILTER_ALL ? "All" : f == FILTER_ON ? "On" : f == FILTER_OFF ? "Off" : "Updates", n);
        int w = ua_text_width(UA_BODY_BOLD, 17, label) + 8;
        int pix[4];
        void *nrm = ua_panel(s, ul_filter(label, g_filter == f, 0, w), fx, 98, w, 26, pix);
        void *hv = g_filter == f ? NULL : ua_panel(s, ul_filter(label, 0, 1, w), fx, 98, w, 26, NULL);
        if (nrm) ua_widget_add(W_FILTER + f, nrm, hv, pix);
        fx += w + 16;
    }

    for (int r = 0; r < PAGE_SIZE; r++) {
        int v = g_page * PAGE_SIZE + r;
        g_row_mod[r] = v < g_view_count ? g_view[v] : -1;
        if (g_row_mod[r] < 0) continue;
        int mi = g_row_mod[r], y = CARDS_Y + r * CARD_STEP, pix[4];
        int sel = mi == g_selected_mod;
        void *nrm = ua_panel(s, pic_card(mi, sel, 0), COL_L, y, CARD_W, CARD_H, pix);
        void *hv = sel ? NULL : ua_panel(s, pic_card(mi, 0, 1), COL_L, y, CARD_W, CARD_H, NULL);
        if (nrm) ua_widget_add(W_CARD + r, nrm, hv, pix);
        mod_icon(s, &g_wl.mods[mi], COL_L + 8, y + 5, 42);
        int on_mod = g_wl.mods[mi].enabled;
        void *sn = ua_panel(s, ul_seal(on_mod, 30, 0), COL_L + CARD_W - 42, y + 11, 30, 30, pix);
        if (!ro) {
            void *sh = ua_panel(s, ul_seal(on_mod, 30, 1), COL_L + CARD_W - 42, y + 11, 30, 30, NULL);
            if (sn) ua_widget_add(W_SEAL + r, sn, sh, pix);
        }
    }
    if (g_view_count == 0)
        ul_add_text(s, UA_ITALIC, 17, UL_INK_SOFT, COL_L, CARDS_Y + 14, CARD_W, 30, UA_CENTER,
                 g_filter == FILTER_OFF ? "Every mod is on." : g_filter == FILTER_ON ? "No mod is on." :
                 g_filter == FILTER_UPD ? "Every mod is up to date." : "No mods installed yet.");

    int pages = g_view_count > 0 ? (g_view_count + PAGE_SIZE - 1) / PAGE_SIZE : 1;
    if (pages > 1) {
        int cx = COL_L + CARD_W / 2;
        char pg[32];
        snprintf(pg, sizeof pg, "Page %d of %d", g_page + 1, pages);
        if (g_page > 0) ul_add_button(s, W_PREV, "<", cx - 110, 542, 34, 30, UL_BROWN);
        ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, cx - 70, 545, 140, 24, UA_CENTER, pg);
        if (g_page < pages - 1) ul_add_button(s, W_NEXT, ">", cx + 76, 542, 34, 30, UL_BROWN);
    }

    // ---- right: detail ----
    build_detail(s, ro, creator);

    // ---- note line ----
    const char *last_hr = wl_hotreload_last_message();
    if (g_wl_build_error[0])
        snprintf(g_note, sizeof g_note, "Build error: %s", g_wl_build_error);
    else if (!g_note[0] && last_hr && last_hr[0])
        snprintf(g_note, sizeof g_note, "%s", last_hr);
    g_note_panel = NULL;
    // Lobby view: how my mods folder compares with the host's list (mpcheck.c receives it).
    const MlList *host = ro ? wl_modsync_host_list() : NULL;
    if (host && !g_wl_build_error[0]) {       // always fresh: Match Host may just have run
        static MlList disk;
        static MlDiff diff;
        char parts[200];
        wl_modsync_disk_list(&disk);
        ml_diff(host, &disk, 1, &diff);
        ml_diff_summary(&diff, parts, sizeof parts);
        if (diff.count) snprintf(g_note, sizeof g_note, "Your mods differ from the host's (%s). Press Match Host.", parts);
        else if (wl_modsync_reload_pending()) snprintf(g_note, sizeof g_note, "Your mods folder has the host's mods. Leave the lobby and join again to load them.");
        else snprintf(g_note, sizeof g_note, "You have the same mods as the host.");
    }
    if (g_note[0]) {
        ua_panel(s, ul_text(UA_ITALIC, 15, g_wl_build_error[0] ? UL_INK_RED : UL_INK_GOLD, 870, 22, UA_ELLIPSIS, g_note),
                 COL_L, 594, 870, 22, NULL);
    }

    // ---- bottom bar on the wood ----
    if (!ro) {
        // Vanilla Mode is a switch (a setting for the next start), not an action: it sits on its
        // own at the left; the actions are grouped next to Back.
        int vo = wl_vanilla_flag_exists(), pix[4];
        void *vn = ua_panel(s, pic_vanilla(vo, 0), 228, FOOT_Y - 1, 300, 42, pix);
        void *vh = ua_panel(s, pic_vanilla(vo, 1), 228, FOOT_Y - 1, 300, 42, NULL);
        if (vn) ua_widget_add(W_VANILLA, vn, vh, pix);
        ul_add_button(s, W_PACK, "Install Pack", 558, FOOT_Y, 150, 40, UL_BROWN);
        ul_add_button(s, W_OPENMODS, "Mods Folder", 716, FOOT_Y, 150, 40, UL_BROWN);
        ul_add_button(s, W_RELOAD, "Reload", 874, FOOT_Y, 126, 40, UL_BROWN);
    }
    if (host) ul_add_button(s, W_MATCH, "Match Host", 830, FOOT_Y, 170, 40, UL_GREEN);
    ul_add_button(s, W_BACK, "Back", 1010, FOOT_Y, 130, 40, UL_GOLD);

    wl_log("mods: screen %p (filter %d, page %d, %d shown, selected %d, %lu ms)",
           s, g_filter, g_page, g_view_count, g_selected_mod, GetTickCount() - t0);
    return s;
}

// Replaces the main menu's Steam Workshop handler. Never calls the original.
static void __fastcall hook_modmgr_button(void *main_menu) {
    (void)main_menu;
    if (g_screen && g_screen_ro) { rebuild_screen(); return; }   // left over from the lobby view
    if (!g_screen) g_screen = create_screen();
    if (g_screen) show_screen();
}

// Game start while the read-only view is open (lobby countdown): forget the
// lobby screen (it is being replaced by the game). The screen itself may still be
// current here, so it is not deleted; the next open from the main menu rebuilds it
// (g_screen_ro).
void wl_mods_readonly_reset(void) {
    if (!g_return_screen) return;
    g_return_screen = NULL;
    wl_log("mods: read-only view reset (game started)");
}

// Read-only view for the multiplayer lobby ("Active Mods" button, lobby.c).
void wl_mods_open_readonly(void *return_screen) {
    g_return_screen = return_screen;
    g_conf_valid = 0;
    g_filter = FILTER_ON;   // the lobby cares about what is loaded
    g_page = 0;
    g_note[0] = 0;
    rebuild_screen();
    if (!g_screen) g_return_screen = NULL;
    else wl_log("mods: shown read-only (return to %p)", return_screen);
}

void wl_mods_return_from_hub(int mods_changed) {
    if (mods_changed) {
        g_mods_dirty = 1;
        g_conf_valid = 0;
        wl_scan_mods();
        snprintf(g_note, sizeof g_note, "Mod Hub changes saved. Press Back or Reload Mods to apply.");
        rebuild_screen();
        wl_log("mods: returned from Mod Hub (rescanned: %d mods)", g_wl.listed_count);
    } else {
        // Always a fresh screen: the click / hover list (uiart.c) now belongs to the Hub's
        // screen, and pictures may have changed (Hub icons, update badges).
        rebuild_screen();
    }
}

void wl_install_mods_screen(void) {
    // 55 8b ec 6a ff = push ebp; mov ebp,esp; push -1
    if (!wl_hook(ADDR_MODMGR_HANDLER, hook_modmgr_button, 5)) wl_log("Mods screen hook FAILED");
}
