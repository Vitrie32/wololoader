// "Match Host" / "Install Pack" screen: shows how the player's mods differ from a wanted list
// (the lobby host's list, or a mod pack from the clipboard / wololoader\packs) and fixes it with
// one button. Opened from the Mods screen (ui_mods.c): "Match Host" in the lobby's Active Mods
// view, "Install Pack" at the main menu.
//
// Same build as ui_hub.c: a ScreenPanel with a copied vtable (RTTI slot kept), every element a
// picture (uilook.c), clicks taken in the screen's mouse-down handler and acted on from its
// tick. The work itself runs on modsync.c's worker thread; the tick only reads its state.
// Addresses: AoK HD.exe 5.8, see re/FINDINGS.md ("Mods screen v2") and ui_mods.c; no new ones.
#include "wololoader.h"
#include "modsync.h"
#include "hubcore.h"
#include "uilook.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADDR_GAME_NEW             0x8d47df  // game's operator new (cdecl)
#define ADDR_SCREEN_CTOR          0x489d50  // ScreenPanel(this, const char *name), ret 4
#define SCREENPANEL_VTBL          0x9b24ac  // 59 slots
#define SCREENPANEL_SIZE          0x27c
#define VT_SLOTS                  59
#define VT_TICK                   17        // __thiscall(self)
#define VT_MOUSE_DOWN             27        // __thiscall(self, btn, x, y, a, b), ret 0x14
#define VT_MOUSE_MOVE             28        // __thiscall(self, x, y, a, b), ret 0x10
#define ADDR_SCREEN_MGR           0xada4b4  // [ptr] screen list
#define ADDR_SET_CURRENT          0x48a8e0  // thiscall(mgr, screen), ret 4
#define ADDR_SET_BACKGROUND       0x48a1c0  // thiscall(scr, name, id, 0), ret 0xc
#define ADDR_SET_REF_SIZE         0x491250  // thiscall(scr, int wh[2]), ret 4
#define REF_W                     1366
#define REF_H                     768

#define COL_L     250
#define ALL_W     870
#define ROWS_Y    130
#define ROW_STEP  46
#define ROW_H     42
#define FOOT_Y    652
#define MAX_SRC   16

typedef void *(__cdecl *New_t)(unsigned size);
typedef void *(__thiscall *ScreenCtor_t)(void *self, const char *name);
typedef void (__thiscall *SetCurrent_t)(void *mgr, void *screen);
typedef void (__thiscall *SetBg_t)(void *scr, const char *name, int id, int z);
typedef void (__thiscall *SetRef_t)(void *scr, int *wh);
typedef void (__thiscall *Tick_t)(void *self);
typedef int (__thiscall *MouseDown_t)(void *self, int btn, int x, int y, int a, int b);
typedef int (__thiscall *MouseMove_t)(void *self, int x, int y, int a, int b);
typedef void (__cdecl *Defer_t)(void *fn);
typedef void (__thiscall *FnDestroy_t)(void *fn, int free_it);

enum { SW_BACK = 1, SW_GO, SW_REFRESH, SW_FOLDER, SW_COPY, SW_SRC_PREV, SW_SRC_NEXT, SW_PREV, SW_NEXT };

// A wanted list and where it came from.
typedef struct {
    char label[120];
    int strict;         // lobby rules: equal versions, other mods switched off
    MlList list;
} Source;

static void *g_screen;
static void *g_vtable_block[VT_SLOTS + 1];   // [0] = RTTI slot (dynamic_cast reads vtable[-1])
#define g_vtable (g_vtable_block + 1)
static Tick_t g_orig_tick;
static MouseDown_t g_orig_mouse_down;
static MouseMove_t g_orig_mouse_move;
static volatile LONG g_pending_click;

static int g_lobby;                  // opened from the lobby (Match Host)
static Source g_src[MAX_SRC];
static int g_src_n, g_src_cur;
static char g_src_note[300];         // why a clipboard text or pack file was not taken
static char g_note[300];             // one-off message (copied, please wait, ...)
static int g_page;
static int g_ran;                    // a run was started on this screen: show its result
static int g_changed;                // some run changed mods: the Mods screen must rescan
static unsigned g_seen_serial;
static MlList g_disk;                // game thread only
static MlDiff g_diff;

static void *create_screen(void);

// Same deferred deletion as ui_mods.c / ui_hub.c (0x4382e0 queue, std::function vtbl 0x9d7e18).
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

static void rebuild(void) {
    void *old = g_screen;
    g_screen = create_screen();
    if (g_screen) ((SetCurrent_t)ADDR_SET_CURRENT)(*(void **)ADDR_SCREEN_MGR, g_screen);
    if (old) defer_delete_screen(old);
}

// ---------------------------------------------------------------- sources

static void packs_dir(char *out, size_t cap) {
    snprintf(out, cap, "%s\\packs", g_wl.root);
}

static void add_source(const char *label, int strict, const MlList *l) {
    if (g_src_n >= MAX_SRC) return;
    Source *s = &g_src[g_src_n++];
    snprintf(s->label, sizeof s->label, "%s", label);
    s->strict = strict;
    s->list = *l;
}

static void note_problem(const char *what, const char *err) {
    if (g_src_note[0]) return;        // the first one is enough for one line
    snprintf(g_src_note, sizeof g_src_note, "%s: %s", what, err);
}

static void add_pack_file(const char *path, const char *name, int strict) {
    static MlList l;
    char err[160] = "";
    size_t len = 0;
    char *text = wl_read_file(path, &len);
    if (!text) return;
    if (len > 256 * 1024) { free(text); note_problem(name, "the file is too big for a mod pack"); return; }
    if (ml_parse_any(text, &l, err, sizeof err) == 0) {
        char label[160];
        snprintf(label, sizeof label, "%s%s", strict ? "rehearsal host list " : "file ", name);
        add_source(label, strict, &l);
    } else {
        note_problem(name, err);
    }
    free(text);
}

// Lobby: the host's list. Main menu: a pack code on the clipboard, then every .wlpack file in
// wololoader\packs; in the multiplayer rehearsal also wololoader\mp_rehearsal_host.txt (a pack
// code or .wlpack text) as a pretend host, so "Match Host" can be tried alone.
static void gather_sources(void) {
    static MlList l;
    g_src_n = 0;
    g_src_note[0] = 0;
    if (g_lobby) {
        const MlList *host = wl_modsync_host_list();
        if (host) add_source("the host", 1, host);
    } else {
        static char clip[ML_CODE_MAX + 4096];
        char err[160] = "";
        if (wl_modsync_clipboard_get(clip, sizeof clip) && (strstr(clip, "WLP1.") || strstr(clip, "\"wlpack\""))) {
            if (ml_parse_any(clip, &l, err, sizeof err) == 0) add_source("the clipboard", 0, &l);
            else note_problem("Clipboard", err);
        }
        char dir[MAX_PATH], pat[MAX_PATH], path[MAX_PATH];
        packs_dir(dir, sizeof dir);
        CreateDirectoryA(dir, NULL);
        snprintf(pat, sizeof pat, "%s\\*.wlpack", dir);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
                add_pack_file(path, fd.cFileName, 0);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        if (wl_mp_rehearsal()) {
            snprintf(path, sizeof path, "%s\\mp_rehearsal_host.txt", g_wl.root);
            add_pack_file(path, "mp_rehearsal_host.txt", 1);
        }
    }
    if (g_src_cur >= g_src_n) g_src_cur = 0;
    g_page = 0;
}

// ---------------------------------------------------------------- pictures

static const char *pic_row(const MlDiffItem *it, int strict) {
    char text[256], key[520], *path = ul_slot();
    ml_item_text(it, strict, text, sizeof text);
    const char *badge;
    DWORD col;
    const DWORD green = UA_RGB(52, 110, 52), amber = UA_RGB(176, 106, 18), red = UA_RGB(150, 40, 28), grey = UA_RGB(110, 96, 74);
    switch (it->action) {
    case ML_ACT_INSTALL:   badge = "DOWNLOAD";   col = green; break;
    case ML_ACT_UPDATE:    badge = "UPDATE";     col = amber; break;
    case ML_ACT_ENABLE:    badge = "SWITCH ON";  col = green; break;
    case ML_ACT_DISABLE:   badge = "SWITCH OFF"; col = grey;  break;
    case ML_ACT_ASK:       badge = strict ? "ASK THE HOST" : "NOT ON HUB"; col = red; break;
    case ML_ACT_HUB_OTHER: badge = "VERSION";    col = red;   break;
    case ML_ACT_NEEDS_WL:  badge = "WOLOLOADER"; col = red;   break;
    default:               badge = it->kind == ML_MISSING ? "MISSING" : "VERSION"; col = amber; break;
    }
    snprintf(key, sizeof key, "syncrow|%s|%s|%08lx|%s", it->id, badge, (unsigned long)col, text);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(ALL_W, ROW_H);
    if (!c) return NULL;
    ua_round_rect(c, 0, 0, ALL_W, ROW_H, 5, UA_ARGB(80, 252, 240, 212), UA_ARGB(80, 240, 226, 190), UA_ARGB(90, 138, 106, 58), 1);
    ua_round_rect(c, 10, 12, 108, 18, 9, col, col, 0, 0);
    ua_text(c, UA_TITLE, 9, UA_RGB(255, 246, 224), 10, 12, 108, 18, UA_CENTER | UA_VCENTER, badge);
    ua_text(c, UA_BODY_BOLD, 18, UL_INK, 130, 8, 240, 26, UA_ELLIPSIS, it->id);
    ua_text(c, UA_ITALIC, 15, UL_INK_SOFT, 380, 11, ALL_W - 392, 22, UA_ELLIPSIS, text);
    ua_save(c, path);
    ua_free(c);
    return path;
}

// ---------------------------------------------------------------- actions

static int actionable(const MlDiff *d) {
    int n = 0;
    for (int i = 0; i < d->count; i++) {
        int a = d->items[i].action;
        if (a == ML_ACT_INSTALL || a == ML_ACT_UPDATE || a == ML_ACT_ENABLE || a == ML_ACT_DISABLE || a == ML_ACT_UNKNOWN) n++;
    }
    return n;
}

static void close_screen(void) {
    void *old = g_screen;
    g_screen = NULL;
    int changed = g_changed && !g_lobby;   // in the lobby the game keeps the mods it has loaded
    g_changed = 0;
    wl_log("sync: closing (lobby %d, changed %d)", g_lobby, changed);
    wl_mods_return_from_hub(changed);
    if (old) defer_delete_screen(old);
}

static void copy_my_mods(void) {
    static MlList mine;
    static char code[ML_CODE_MAX];
    memset(&mine, 0, sizeof mine);
    snprintf(mine.name, sizeof mine.name, "My mods");
    for (int i = 0; i < g_disk.count; i++) {
        const MlMod *m = &g_disk.mods[i];
        if (m->off || hub_stricmp(m->id, "WololoaderBase") == 0) continue;
        mine.mods[mine.count++] = *m;
    }
    if (!mine.count) snprintf(g_note, sizeof g_note, "No mod is switched on: nothing to copy.");
    else if (ml_to_code(&mine, code, sizeof code) > 0 && wl_modsync_clipboard_set(code))
        snprintf(g_note, sizeof g_note, "Pack code of your %d mod%s copied. Paste it to your friends: they press Install Pack.",
                 mine.count, mine.count == 1 ? "" : "s");
    else snprintf(g_note, sizeof g_note, "Could not copy the pack code to the clipboard.");
}

static void do_click(int id) {
    WlSyncState st;
    wl_modsync_state(&st);
    g_note[0] = 0;
    if (id == SW_BACK) {
        if (st.busy) { snprintf(g_note, sizeof g_note, "Please wait until the download has finished."); rebuild(); return; }
        close_screen();
        return;
    }
    if (id == SW_PREV || id == SW_NEXT) { g_page += id == SW_NEXT ? 1 : -1; rebuild(); return; }
    if (st.busy) return;
    if (id == SW_GO && g_src_cur < g_src_n) {
        if (wl_modsync_start(&g_src[g_src_cur].list, g_src[g_src_cur].strict)) { g_ran = 1; g_page = 0; }
        rebuild();
        return;
    }
    if (g_lobby) return;
    if (id == SW_REFRESH) { g_ran = 0; gather_sources(); rebuild(); return; }
    if (id == SW_SRC_PREV || id == SW_SRC_NEXT) {
        if (g_src_n > 0) g_src_cur = (g_src_cur + (id == SW_SRC_NEXT ? 1 : g_src_n - 1)) % g_src_n;
        g_page = 0;
        g_ran = 0;
        rebuild();
        return;
    }
    if (id == SW_FOLDER) {
        char dir[MAX_PATH];
        packs_dir(dir, sizeof dir);
        CreateDirectoryA(dir, NULL);
        wl_open_folder(dir);
        return;
    }
    if (id == SW_COPY) { copy_my_mods(); rebuild(); return; }
}

static void __fastcall on_tick(void *self, void *edx) {
    (void)edx;
    g_orig_tick(self);
    if (self != g_screen) return;
    LONG click = InterlockedExchange(&g_pending_click, 0);
    if (click) { do_click((int)click); if (self != g_screen) return; }
    WlSyncState st;
    wl_modsync_state(&st);
    if (st.serial != g_seen_serial) {       // the worker said something new
        if (st.done && st.changed) g_changed = 1;
        rebuild();
    }
}

static int __fastcall on_mouse_down(void *self, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx;
    if (btn == 1 && self == g_screen) {
        int id = ua_widget_at(self, x, y);
        if (id) {
            ul_snd_game(50301);
            InterlockedExchange(&g_pending_click, id);
            return 1;
        }
    }
    return g_orig_mouse_down(self, btn, x, y, a, b);
}

static int __fastcall on_mouse_move(void *self, void *edx, int x, int y, int a, int b) {
    (void)edx;
    if (self == g_screen && ua_widgets_hover(self, x, y)) ul_snd_game(50338);
    return g_orig_mouse_move(self, x, y, a, b);
}

// ---------------------------------------------------------------- the screen

static void *create_screen(void) {
    void *s = ((New_t)ADDR_GAME_NEW)(SCREENPANEL_SIZE);
    if (!s) return NULL;
    memset(s, 0, SCREENPANEL_SIZE);
    ((ScreenCtor_t)ADDR_SCREEN_CTOR)(s, "Wololoader Sync");

    memcpy(g_vtable_block, (void *)(SCREENPANEL_VTBL - 4), sizeof g_vtable_block);
    g_orig_tick = (Tick_t)g_vtable[VT_TICK];
    g_orig_mouse_down = (MouseDown_t)g_vtable[VT_MOUSE_DOWN];
    g_orig_mouse_move = (MouseMove_t)g_vtable[VT_MOUSE_MOVE];
    g_vtable[VT_TICK] = (void *)on_tick;
    g_vtable[VT_MOUSE_DOWN] = (void *)on_mouse_down;
    g_vtable[VT_MOUSE_MOVE] = (void *)on_mouse_move;
    *(void **)s = g_vtable;

    ((SetBg_t)ADDR_SET_BACKGROUND)(s, "scr2p", 0xc3a4, 0);
    int ref[2] = { REF_W, REF_H };
    ((SetRef_t)ADDR_SET_REF_SIZE)(s, ref);
    int cur_w = *(int *)((BYTE *)s + 0xc0);
    ua_set_scale(cur_w > 0 ? cur_w / (float)REF_W : 1.0f);
    ua_widgets_reset(s);
    InterlockedExchange(&g_pending_click, 0);

    WlSyncState st;
    wl_modsync_state(&st);
    g_seen_serial = st.serial;
    if (g_lobby && g_src_n > 0 && !wl_modsync_host_list()) g_src_n = 0;   // the lobby is gone
    const Source *src = g_src_cur < g_src_n ? &g_src[g_src_cur] : NULL;
    int strict = src ? src->strict : g_lobby;

    // What differs right now (the mods folder is read again on every build).
    wl_modsync_disk_list(&g_disk);
    memset(&g_diff, 0, sizeof g_diff);
    if (src) {
        ml_diff(&src->list, &g_disk, strict, &g_diff);
        ml_plan(&g_diff, wl_mods_hub_lookup, NULL, WOLOLOADER_VERSION, strict);
    }

    // ---- header ----
    char base_icon[MAX_PATH];
    snprintf(base_icon, sizeof base_icon, "%s\\mods\\WololoaderBase\\icon.png", g_wl.root);
    if (GetFileAttributesA(base_icon) != INVALID_FILE_ATTRIBUTES)
        ua_panel(s, wl_icon_scaled(base_icon, "WololoaderBase", (int)(50 * ua_scale() + 0.5f)), 262, 24, 50, 50, NULL);
    ul_add_text(s, UA_TITLE, 32, UL_INK_TITLE, 322, 18, 420, 42, 0, strict ? "Match Host" : "Install Pack");
    char sub[400];
    if (!src) snprintf(sub, sizeof sub, "%s", g_lobby ? "The host has not sent a mod list" : "No pack found");
    else if (strict) snprintf(sub, sizeof sub, "The mods of %s: %d switched on", src->label, src->list.count);
    else snprintf(sub, sizeof sub, "%s%s%s%d mod%s  " UL_DOT "  from %s", src->list.name[0] ? "\"" : "", src->list.name,
                  src->list.name[0] ? "\"  " UL_DOT "  " : "", src->list.count, src->list.count == 1 ? "" : "s", src->label);
    ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, 324, 58, 640, 24, UA_ELLIPSIS, sub);
    if (g_src_n > 1 && !st.busy) {
        char n[32];
        snprintf(n, sizeof n, "%d of %d", g_src_cur + 1, g_src_n);
        ul_add_button(s, SW_SRC_PREV, "<", 984, 30, 34, 34, UL_BROWN);
        ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, 1020, 36, 64, 24, UA_CENTER, n);
        ul_add_button(s, SW_SRC_NEXT, ">", 1086, 30, 34, 34, UL_BROWN);
    }
    ua_panel(s, ul_line(ALL_W), COL_L, 90, ALL_W, 2, NULL);

    // ---- summary ----
    int show_result = g_ran && st.done && st.result[0];
    int rows = show_result ? 4 : 8;
    char sum[300], parts[200];
    DWORD sum_col = UL_INK;
    ml_diff_summary(&g_diff, parts, sizeof parts);
    if (!src && g_lobby)
        snprintf(sum, sizeof sum, "The host's mod list has not arrived. The host needs Wololoader 0.8.0 or newer.");
    else if (!src)
        snprintf(sum, sizeof sum, "Copy a pack code (it starts with WLP1.) and press Refresh, or put a .wlpack file into wololoader\\packs.");
    else if (g_diff.count == 0 && strict && wl_modsync_reload_pending()) {
        snprintf(sum, sizeof sum, "Your mods folder has the host's mods. Leave the lobby and join again to load them.");
        sum_col = UL_INK_GREEN;
    } else if (g_diff.count == 0) {
        snprintf(sum, sizeof sum, strict ? "You have the same mods as the host, in the same versions."
                                         : "You have every mod of this pack, switched on.");
        sum_col = UL_INK_GREEN;
    } else {
        snprintf(sum, sizeof sum, "%d difference%s: %s", g_diff.count, g_diff.count == 1 ? "" : "s", parts);
    }
    ul_add_text(s, UA_BODY_BOLD, 17, sum_col, COL_L, 98, ALL_W - 190, 26, UA_ELLIPSIS, sum);

    // ---- rows ----
    int pages = g_diff.count > 0 ? (g_diff.count + rows - 1) / rows : 1;
    if (g_page >= pages) g_page = pages - 1;
    if (g_page < 0) g_page = 0;
    for (int r = 0; r < rows; r++) {
        int i = g_page * rows + r;
        if (i >= g_diff.count) break;
        ua_panel(s, pic_row(&g_diff.items[i], strict), COL_L, ROWS_Y + r * ROW_STEP, ALL_W, ROW_H, NULL);
    }
    if (pages > 1) {
        char pg[32];
        snprintf(pg, sizeof pg, "%d of %d", g_page + 1, pages);
        if (g_page > 0) ul_add_button(s, SW_PREV, "<", COL_L + ALL_W - 150, 94, 34, 30, UL_BROWN);
        ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, COL_L + ALL_W - 112, 98, 74, 24, UA_CENTER, pg);
        if (g_page < pages - 1) ul_add_button(s, SW_NEXT, ">", COL_L + ALL_W - 34, 94, 34, 30, UL_BROWN);
    }

    // ---- what happens / what happened ----
    int ry = ROWS_Y + rows * ROW_STEP + 6;
    if (show_result) {
        ul_add_text(s, UA_TITLE, 13, UL_INK_GOLD, COL_L, ry, ALL_W, 20, 0, "RESULT");
        ul_add_text(s, UA_BODY, 16, UL_INK, COL_L, ry + 22, ALL_W, 590 - (ry + 22), UA_WRAP | UA_ELLIPSIS, st.result);
    } else if (src && g_diff.count > 0 && !st.busy) {
        ul_add_text(s, UA_ITALIC, 15, UL_INK_SOFT, COL_L, ry, ALL_W, 44, UA_WRAP,
                    strict ? "Match Host downloads missing mods from the Mod Hub and switches mods on or off like the host's. "
                             "Nothing is deleted: mods the host does not use are only switched off, a replaced copy of your own goes to wololoader\\trash."
                           : "Install Pack downloads the missing mods from the Mod Hub and switches the pack's mods on. "
                             "Your other mods stay as they are; a replaced copy of your own goes to wololoader\\trash.");
    }

    // ---- status line ----
    const char *line = st.busy ? st.status : g_note[0] ? g_note : g_src_note;
    if (line[0])
        ua_panel(s, ul_text(UA_ITALIC, 15, !st.busy && !g_note[0] ? UL_INK_RED : UL_INK_GOLD, ALL_W, 22, UA_ELLIPSIS, line),
                 COL_L, 594, ALL_W, 22, NULL);

    // ---- bottom bar on the wood ----
    if (!st.busy) {
        if (!g_lobby) {
            ul_add_button(s, SW_FOLDER, "Packs Folder", 228, FOOT_Y, 150, 40, UL_BROWN);
            ul_add_button(s, SW_COPY, "Copy My Mods", 386, FOOT_Y, 170, 40, UL_BROWN);
            ul_add_button(s, SW_REFRESH, "Refresh", 716, FOOT_Y, 106, 40, UL_BROWN);
        }
        if (src && actionable(&g_diff))
            ul_add_button(s, SW_GO, strict ? "Match Host" : "Install Pack", 830, FOOT_Y, 170, 40, UL_GREEN);
    }
    ul_add_button(s, SW_BACK, "Back", 1010, FOOT_Y, 130, 40, UL_GOLD);
    wl_log("sync: screen %p (lobby %d, source %d of %d, %d differences, busy %d)", s, g_lobby, g_src_cur + 1, g_src_n, g_diff.count, st.busy);
    return s;
}

void wl_sync_open(int lobby) {
    g_lobby = lobby ? 1 : 0;
    g_src_cur = 0;
    g_ran = 0;
    g_changed = 0;
    g_note[0] = 0;
    gather_sources();
    rebuild();
    if (g_screen) wl_log("sync: opened (%s, %d source(s))", g_lobby ? "match host" : "install pack", g_src_n);
}
