// In-game Mod Hub screen, opened from the Mods screen's "Mod Hub" button.
// Built on the same ScreenPanel / ButtonDrawableControlPanel / TextPanel /
// DrawablePanel pattern as ui_mods.c, with a worker thread for HTTPS/HTTP
// index & archive fetching so the game UI thread never blocks.
// Addresses: AoK HD.exe 5.8, see re/FINDINGS.md ("Mods screen v2") & ui_mods.c.
#include "wololoader.h"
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
#define VT_TICK                   17        // +0x44: 0x490890, __thiscall(self), plain ret
#define VT_EVENT                  49        // +0xc4: 0x48d430, (panel, code, a, b), ret 0x10
#define ADDR_SCREEN_MGR           0xada4b4  // [ptr] screen list
#define ADDR_SET_CURRENT          0x48a8e0  // thiscall(mgr, screen), ret 4
#define ADDR_SET_BACKGROUND       0x48a1c0  // thiscall(scr, name, id, 0), ret 0xc
#define ADDR_SET_REF_SIZE         0x491250  // thiscall(scr, int wh[2]), ret 4
#define ADDR_ADD_BUTTON           0x48df30  // thiscall, ret 0x28
#define ADDR_ADD_LABEL            0x48fe60  // thiscall, ret 0x2c
#define ADDR_SET_TEXT_STYLE       0x48d390
#define ADDR_SET_TEXT_FLAG        0x48d3c0
#define ADDR_APPLY_STYLE          0x48d550
#define ADDR_STYLE_PAIR           0xada500

#define ADDR_BUTTON_SET_CHECKED   0x477450  // thiscall(btn, char checked), ret 4
#define ADDR_BUTTON_SET_TEXT      0x479ce0  // thiscall(btn, int slot, const char *text), ret 8
#define ADDR_BUTTON_SET_ENABLED   0x479840  // vtable[7]: thiscall(btn, char enabled), ret 4
#define ADDR_LOAD_PNG             0x49f1f0  // thiscall(chain, &out, path), ret 8
#define ADDR_LOADER_CHAIN         0xada9f4  // [ptr] ui::ImageFileDrawableLoader
#define ADDR_SCALE_RECT           0x491190  // thiscall(scr, out[4], in[4]), ret 8
#define ADDR_DRAWABLE_PANEL_CTOR  0x47a5d0  // thiscall(mem, parent, rect[4], drawable), ret 0xc
#define DRAWABLE_PANEL_SIZE       0x134

#define EV_LEFT_CLICK             3
#define REF_W                     1366
#define REF_H                     768
#define HUB_PAGE_SIZE             7
#define LIST_X                    225
#define LIST_W                    340
#define LIST_Y                    85
#define DET_X                     610
#define DET_W                     530
#define BOTTOM_Y                  588
#define DESC_CHARS                96
#define STATUS_CHARS              96

typedef void *(__cdecl *New_t)(unsigned size);
typedef void *(__thiscall *ScreenCtor_t)(void *self, const char *name);
typedef void (__thiscall *SetCurrent_t)(void *mgr, void *screen);
typedef void (__thiscall *SetBg_t)(void *scr, const char *name, int id, int z);
typedef void (__thiscall *SetRef_t)(void *scr, int *wh);
typedef void *(__thiscall *AddButton_t)(void *scr, void *parent, const char *text, const char *text2,
                                         int x, int y, int w, int h, int a, int b, int c);
typedef char (__thiscall *AddLabel_t)(void *scr, void *parent, void **out, const char *text,
                                      int x, int y, int w, int h, int font, int f24, int f28, int f2c);
typedef void (__thiscall *SetTextStyle_t)(void *scr, DWORD *a, DWORD *b);
typedef void (__thiscall *SetTextFlag_t)(void *scr, int flag);
typedef void (__thiscall *ApplyStyle_t)(void *scr, void *panel);
typedef void (__thiscall *Tick_t)(void *self);
typedef int (__thiscall *Event_t)(void *self, void *panel, int code, int a, int b);

typedef void (__thiscall *ButtonSetChecked_t)(void *btn, char checked);
typedef void (__thiscall *ButtonSetText_t)(void *btn, int slot, const char *text);
typedef void (__thiscall *ButtonSetEnabled_t)(void *btn, char enabled);
typedef void (__thiscall *PanelSetVisible_t)(void *panel, int visible);
typedef void (__thiscall *TextPanelSetText_t)(void *panel, const char *text, int z0, int z1, int z2);
typedef void (__thiscall *LoadPng_t)(void *chain, void **out, const char *path);
typedef void (__thiscall *DrawableSetFit_t)(void *drawable, const int *mode);
typedef void *(__thiscall *DrawablePanelCtor_t)(void *mem, void *parent, const int rect[4], void *drawable);
typedef void *(__thiscall *ScaleRect_t)(void *screen, int out[4], const int in[4]);
typedef void (__cdecl *Defer_t)(void *fn);
typedef void (__thiscall *FnDestroy_t)(void *fn, int free_it);
typedef void (__thiscall *DrawableDtor_t)(void *drawable);

typedef struct {
    char    id[128];
    char    name[128];
    char    version[32];
    char    author[64];
    char    description[1024];
    char    tags[256];
    char    depends[256];
    char    icon_raw[HUB_PATH_CAP];
    char    req_wl[32];
    int64_t size_bytes;

    int     installed;
    int     hub_managed;
    int     installed_enabled;
    int     update_available;
    int     compatible;
    char    installed_version[64];
    int     icon_loaded; // 1 once local hub_icons/<id>.png has been checked/applied
} HubUiMod;

enum {
    HUB_IDLE = 0,
    HUB_BUSY_INDEX = 1,
    HUB_BUSY_INSTALL = 2,
    HUB_BUSY_UNINSTALL = 3
};

static void *g_hub_screen;
static void *g_return_mods_screen;
static int   g_readonly;
static int   g_mods_dirty;

static void *g_vtable_block[VT_SLOTS + 1];
#define g_vtable (g_vtable_block + 1)
static Tick_t  g_orig_tick;
static Event_t g_orig_event;

// Controls
// UI state (main thread only)
static WlJsonVal *g_index_root;
static char       g_index_url[HUB_PATH_CAP];
static HubUiMod  *g_mods;
static int        g_mod_count;
static int        g_page;
static int        g_selected = -1;
static char       g_default_icon[MAX_PATH];

// Static text buffers outliving calls
static void set_status_text(const char *msg);
static void refresh_list_ui(void);
static void update_buttons_state(void);
static char g_status_now[512];

// Shared worker -> UI state
static CRITICAL_SECTION g_cs;
static int              g_cs_init;
static unsigned int     g_index_gen;
static struct {
    int        busy;
    unsigned int op_gen;
    int        status_dirty;
    char       status_text[512];

    int        index_ready;
    int        index_ok;
    WlJsonVal *index_root;
    char       index_url[HUB_PATH_CAP];
    char       index_err[512];

    int        op_done;
    int        op_ok;
    char       op_msg[512];

    int        icons_dirty;
} g_async;

static void ensure_cs(void) {
    if (!g_cs_init) {
        InitializeCriticalSection(&g_cs);
        g_cs_init = 1;
    }
}

// Game's UTF-8 decoder (0x444e40) loops infinitely on malformed bytes, and '&'
// is consumed as a mnemonic prefix. Clean untrusted remote strings before display.
static void sanitize_text(char *out, size_t cap, const char *in) {
    if (!out || cap == 0) return;
    if (!in) { out[0] = '\0'; return; }
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && o + 4 < cap) {
        unsigned char c = *p;
        if (c == '&') {
            out[o++] = '+';
            p++;
        } else if (c < 0x80) {
            if (c == '\r') { p++; continue; }
            if (c < 0x20 && c != '\n' && c != '\t') out[o++] = ' ';
            else out[o++] = (char)c;
            p++;
        } else if ((c & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80 && c >= 0xc2) {
            out[o++] = (char)p[0]; out[o++] = (char)p[1];
            p += 2;
        } else if ((c & 0xf0) == 0xe0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
            out[o++] = (char)p[0]; out[o++] = (char)p[1]; out[o++] = (char)p[2];
            p += 3;
        } else if ((c & 0xf8) == 0xf0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80) {
            out[o++] = (char)p[0]; out[o++] = (char)p[1]; out[o++] = (char)p[2]; out[o++] = (char)p[3];
            p += 4;
        } else {
            out[o++] = '?';
            p++;
        }
    }
    out[o] = '\0';
}

static void *load_png(const char *path) {
    void *chain = *(void **)ADDR_LOADER_CHAIN;
    if (!chain || !path || !path[0]) return NULL;
    void *drawable = NULL;
    ((LoadPng_t)ADDR_LOAD_PNG)(chain, &drawable, path);
    return drawable;
}

static void drawable_set_fit(void *drawable) {
    if (!drawable) return;
    int mode3[3] = { 1, 1, 1 };
    ((DrawableSetFit_t)(*(void ***)drawable)[3])(drawable, mode3);
}

// Swap [panel+0x130] (DrawablePanel::m_drawable) in-place so z-order under
// row badges stays intact. Refcount semantics verified in 0x47a6e0.
static void update_drawable_slot(void *panel, const char *path) {
    if (!panel) return;
    void *new_d = (path && path[0]) ? load_png(path) : NULL;
    if (!new_d && g_default_icon[0] && (!path || strcmp(path, g_default_icon) != 0)) {
        new_d = load_png(g_default_icon);
    }
    if (new_d) drawable_set_fit(new_d);

    void *old_d = *(void **)((char *)panel + 0x130);
    if (old_d) {
        LONG *rc = (LONG *)((char *)old_d + 4);
        if (--(*rc) == 0) {
            ((DrawableDtor_t)(*(void ***)old_d)[0])(old_d);
        }
    }
    *(void **)((char *)panel + 0x130) = new_d;
    *(int *)((char *)panel + 0x28) = 1;
}

// Same deferred deletion helper used by ui_mods.c (verified 0x4382e0 / 0x9d7e18).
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

static void hub_icon_cache_path(const char *id, char *out, size_t cap) {
    snprintf(out, cap, "%s\\cache\\hub_icons\\%s.png", g_wl.root, id);
}

static void refresh_local_states(void) {
    char mods_dir[MAX_PATH];
    snprintf(mods_dir, sizeof(mods_dir), "%s\\mods", g_wl.root);
    for (int i = 0; i < g_mod_count; i++) {
        HubUiMod *m = &g_mods[i];
        HubLocalState st;
        hub_inspect_local_mod(mods_dir, m->id, &st);
        m->installed = st.installed;
        m->hub_managed = st.hub_managed;
        m->installed_enabled = st.enabled;
        snprintf(m->installed_version, sizeof(m->installed_version), "%s", st.version);
        m->update_available = st.installed && (hub_compare_versions(m->version, st.version) > 0);
        m->compatible = (!m->req_wl[0] || hub_compare_versions(WOLOLOADER_VERSION, m->req_wl) >= 0);
    }
}

static void format_size(int64_t bytes, char *out, size_t cap) {
    if (bytes >= 1024 * 1024) {
        snprintf(out, cap, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024) {
        snprintf(out, cap, "%.1f KB", (double)bytes / 1024.0);
    } else {
        snprintf(out, cap, "%lld B", (long long)bytes);
    }
}

// ---- Worker threads -------------------------------------------------------

typedef struct {
    unsigned int gen;
    int          force_icons;
    int          count;
    struct {
        char id[128];
        char url[HUB_PATH_CAP];
    } items[];
} IconJob;

static DWORD WINAPI icon_worker_proc(LPVOID arg) {
    IconJob *job = (IconJob *)arg;
    char dir[HUB_PATH_CAP];
    snprintf(dir, sizeof(dir), "%s\\cache", g_wl.root);
    hub_mkdir_p(dir);
    snprintf(dir, sizeof(dir), "%s\\cache\\hub_icons", g_wl.root);
    hub_mkdir_p(dir);

    for (int i = 0; i < job->count; i++) {
        EnterCriticalSection(&g_cs);
        unsigned int cur_gen = g_index_gen;
        LeaveCriticalSection(&g_cs);
        if (cur_gen != job->gen) break;

        if (!job->items[i].url[0]) continue;
        char dst[HUB_PATH_CAP];
        hub_icon_cache_path(job->items[i].id, dst, sizeof(dst));
        if (!job->force_icons && hub_file_exists(dst)) continue;

        char *data = NULL;
        size_t len = 0;
        char err[256] = "";
        if (hub_fetch_stream(job->items[i].url, HUB_MAX_ICON_BYTES, NULL, &data, &len,
                             NULL, NULL, NULL, err, sizeof(err)) == 0 && data && len > 0) {
            if (hub_atomic_write_file(dst, data, len, err, sizeof(err)) == 0) {
                wl_log("hub: icon cached for '%s' (%zu bytes)", job->items[i].id, len);
                EnterCriticalSection(&g_cs);
                if (g_index_gen == job->gen) g_async.icons_dirty = 1;
                LeaveCriticalSection(&g_cs);
            } else {
                wl_log("hub: icon save failed for '%s': %s", job->items[i].id, err);
            }
        } else {
            wl_log("hub: icon fetch failed for '%s': %s", job->items[i].id, err);
        }
        free(data);
    }
    free(job);
    return 0;
}

typedef struct {
    unsigned int gen;
    int          force_refresh;
} FetchIndexJob;

static DWORD WINAPI fetch_index_worker(LPVOID arg) {
    FetchIndexJob *job = (FetchIndexJob *)arg;
    char eff_url[HUB_PATH_CAP] = "";
    char cfg_url[HUB_PATH_CAP] = "";
    int env_override = 0;
    hub_resolve_index_url(g_wl.game_dir, eff_url, sizeof(eff_url), cfg_url, sizeof(cfg_url), &env_override);

    wl_log("hub: fetching index from %s", eff_url);
    char err[512] = "";
    WlJsonVal *root = hub_fetch_and_parse_index(eff_url, err, sizeof(err));

    int ok_flag = (root != NULL);
    EnterCriticalSection(&g_cs);
    if (job->gen == g_index_gen) {
        g_async.busy = HUB_IDLE;
        g_async.index_ready = 1;
        g_async.index_ok = ok_flag;
        if (root) {
            wl_json_free(g_async.index_root);
            g_async.index_root = root;
            snprintf(g_async.index_url, sizeof(g_async.index_url), "%s", eff_url);
            g_async.index_err[0] = '\0';
            root = NULL;
        } else {
            snprintf(g_async.index_err, sizeof(g_async.index_err), "%s", err);
        }
    }
    LeaveCriticalSection(&g_cs);

    if (root) wl_json_free(root);
    if (!ok_flag && err[0]) wl_log("hub: index fetch failed: %s", err);
    else wl_log("hub: index fetched ok");
    free(job);
    return 0;
}

static void start_index_fetch(int force_refresh) {
    EnterCriticalSection(&g_cs);
    if (g_async.busy != HUB_IDLE && g_async.busy != HUB_BUSY_INDEX) {
        LeaveCriticalSection(&g_cs);
        return;
    }
    unsigned int gen = ++g_index_gen;
    g_async.busy = HUB_BUSY_INDEX;
    g_async.op_gen = gen;
    g_async.index_ready = 0;
    snprintf(g_async.status_text, sizeof(g_async.status_text), "Fetching Mod Hub index...");
    g_async.status_dirty = 1;
    LeaveCriticalSection(&g_cs);

    update_buttons_state();
    set_status_text("Fetching Mod Hub index...");

    FetchIndexJob *job = malloc(sizeof(FetchIndexJob));
    if (!job) return;
    job->gen = gen;
    job->force_refresh = force_refresh;
    HANDLE h = CreateThread(NULL, 0, fetch_index_worker, job, 0, NULL);
    if (h) CloseHandle(h);
    else free(job);
}

static int dll_inflate_cb(const unsigned char *in, size_t in_len, size_t max_out,
                          unsigned char **out, size_t *out_len, void *user) {
    (void)user;
    return wl_game_inflate_raw_bounded(in, in_len, max_out, out, out_len);
}

static void dll_progress_cb(const char *stage, const char *mod_id,
                            size_t done_bytes, size_t total_bytes, void *user) {
    (void)user;
    char msg[512];
    const char *label = mod_id ? mod_id : "mod";
    if (strcmp(stage, "downloading") == 0) {
        if (total_bytes > 0) {
            int pct = (int)((done_bytes * 100ULL) / total_bytes);
            if (pct > 100) pct = 100;
            snprintf(msg, sizeof(msg), "Downloading %s (%d%%)...", label, pct);
        } else {
            snprintf(msg, sizeof(msg), "Downloading %s (%zu KB)...", label, done_bytes / 1024u);
        }
    } else if (strcmp(stage, "verifying") == 0) {
        snprintf(msg, sizeof(msg), "Verifying %s...", label);
    } else if (strcmp(stage, "extracting") == 0) {
        snprintf(msg, sizeof(msg), "Extracting %s...", label);
    } else {
        snprintf(msg, sizeof(msg), "Installing %s...", label);
    }

    EnterCriticalSection(&g_cs);
    snprintf(g_async.status_text, sizeof(g_async.status_text), "%s", msg);
    g_async.status_dirty = 1;
    LeaveCriticalSection(&g_cs);
}

static void dll_log_cb(const char *msg, void *user) {
    (void)user;
    wl_log("%s", msg);
}

typedef struct {
    char       id[128];
    char       name[128];
    int        is_uninstall;
    char       index_url[HUB_PATH_CAP];
} OpJob;

static DWORD WINAPI op_worker_proc(LPVOID arg) {
    OpJob *job = (OpJob *)arg;
    char mods_dir[MAX_PATH];
    snprintf(mods_dir, sizeof(mods_dir), "%s\\mods", g_wl.root);

    int ok = 0;
    char msg[512] = "";

    if (job->is_uninstall) {
        wl_log("hub: uninstalling '%s'", job->id);
        char trash_dir[HUB_PATH_CAP] = "";
        char err[256] = "";
        int status = 0;
        if (hub_uninstall_mod(g_wl.game_dir, mods_dir, job->id, trash_dir, sizeof(trash_dir),
                              &status, err, sizeof(err)) == 0) {
            ok = 1;
            snprintf(msg, sizeof(msg),
                     "Uninstalled %s (moved to trash). Return to Main Menu to apply.", job->name);
            wl_log("hub: uninstalled '%s' -> %s", job->id, trash_dir);
        } else {
            snprintf(msg, sizeof(msg), "Uninstall failed: %s", err);
            wl_log("hub: uninstall failed for '%s': %s", job->id, err);
        }
    } else {
        HubInstallResult ir;
        EnterCriticalSection(&g_cs);
        WlJsonVal *root = g_index_root;
        LeaveCriticalSection(&g_cs);

        // Updating a local copy (e.g. an example mod from the setup): keep it in the trash
        // and remember whether it was on, then install the Hub version in its place.
        HubLocalState before;
        hub_inspect_local_mod(mods_dir, job->id, &before);
        int was_local = before.installed && !before.hub_managed;
        if (was_local) {
            char src[MAX_PATH], trash[MAX_PATH], dst[MAX_PATH];
            SYSTEMTIME t;
            GetLocalTime(&t);
            snprintf(src, sizeof src, "%s\\%s", mods_dir, job->id);
            snprintf(trash, sizeof trash, "%s\\trash", g_wl.root);
            CreateDirectoryA(trash, NULL);
            snprintf(dst, sizeof dst, "%s\\%s-local-%04d%02d%02d-%02d%02d%02d", trash, job->id,
                     t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            if (!MoveFileA(src, dst)) {
                wl_log("hub: could not move local '%s' to the trash (%lu)", job->id, GetLastError());
                was_local = -1;
            } else {
                wl_log("hub: local '%s' v%s kept in %s", job->id, before.version, dst);
            }
        }

        if (was_local == -1) {
            snprintf(msg, sizeof(msg), "Update failed: the local folder could not be moved to wololoader\\trash (in use?)");
        } else if (hub_install_mod(g_wl.game_dir, mods_dir, root, job->index_url, job->id, 0,
                            WOLOLOADER_VERSION, dll_inflate_cb, NULL,
                            dll_progress_cb, NULL, dll_log_cb, NULL, &ir) == 0) {
            ok = 1;
            if (was_local == 1 && before.has_enabled && !before.enabled) {
                char mdir[MAX_PATH];
                snprintf(mdir, sizeof mdir, "%s\\%s", mods_dir, job->id);
                wl_set_mod_enabled(mdir, FALSE);   // it was off before the update
            }
            if (ir.installed_dep_count > 0) {
                snprintf(msg, sizeof(msg),
                         "%s %s v%s (+%d dep%s). Return to Main Menu to apply.",
                         ir.updated ? "Updated" : "Installed",
                         job->name, ir.version,
                         ir.installed_dep_count, ir.installed_dep_count == 1 ? "" : "s");
            } else {
                snprintf(msg, sizeof(msg),
                         "%s %s v%s. Return to Main Menu to apply.",
                         ir.updated ? "Updated" : "Installed",
                         job->name, ir.version);
            }
            hub_install_result_free(&ir);
        } else {
            snprintf(msg, sizeof(msg), "Install failed: %s", ir.err);
            wl_log("hub: install failed for '%s': %s", job->id, ir.err);
        }
    }

    EnterCriticalSection(&g_cs);
    g_async.busy = HUB_IDLE;
    g_async.op_done = 1;
    g_async.op_ok = ok;
    snprintf(g_async.op_msg, sizeof(g_async.op_msg), "%s", msg);
    LeaveCriticalSection(&g_cs);

    free(job);
    return 0;
}

static void start_install_or_uninstall(int is_uninstall) {
    if (g_readonly || g_selected < 0 || g_selected >= g_mod_count) return;
    const HubUiMod *m = &g_mods[g_selected];

    EnterCriticalSection(&g_cs);
    if (g_async.busy != HUB_IDLE) {
        LeaveCriticalSection(&g_cs);
        return;
    }
    g_async.busy = is_uninstall ? HUB_BUSY_UNINSTALL : HUB_BUSY_INSTALL;
    g_async.op_done = 0;
    snprintf(g_async.status_text, sizeof(g_async.status_text), "%s %s...",
             is_uninstall ? "Uninstalling" : "Starting download for", m->name);
    g_async.status_dirty = 1;
    LeaveCriticalSection(&g_cs);

    update_buttons_state();
    set_status_text(g_async.status_text);

    OpJob *job = malloc(sizeof(OpJob));
    if (!job) return;
    snprintf(job->id, sizeof(job->id), "%s", m->id);
    snprintf(job->name, sizeof(job->name), "%s", m->name);
    job->is_uninstall = is_uninstall;
    snprintf(job->index_url, sizeof(job->index_url), "%s", g_index_url);
    HANDLE h = CreateThread(NULL, 0, op_worker_proc, job, 0, NULL);
    if (h) CloseHandle(h);
    else free(job);
}

static void apply_new_index(WlJsonVal *root, const char *url) {
    wl_json_free(g_index_root);
    g_index_root = root;
    snprintf(g_index_url, sizeof(g_index_url), "%s", url);

    free(g_mods);
    g_mods = NULL;
    g_mod_count = 0;

    const WlJsonVal *arr = wl_json_get(root, "mods");
    size_t n = arr ? wl_json_len(arr) : 0;
    if (n > 0) {
        g_mods = calloc(n, sizeof(HubUiMod));
    }

    for (size_t i = 0; i < n && g_mods; i++) {
        const WlJsonVal *jm = wl_json_at(arr, i);
        if (!jm || jm->type != WL_JSON_OBJECT) continue;
        const char *id = wl_json_str(wl_json_get(jm, "id"), "");
        if (!hub_is_valid_id(id)) continue;

        HubUiMod *m = &g_mods[g_mod_count++];
        snprintf(m->id, sizeof(m->id), "%s", id);
        sanitize_text(m->name, sizeof(m->name), wl_json_str(wl_json_get(jm, "name"), id));
        sanitize_text(m->version, sizeof(m->version), wl_json_str(wl_json_get(jm, "version"), "0.1"));
        sanitize_text(m->author, sizeof(m->author), wl_json_str(wl_json_get(jm, "author"), ""));
        sanitize_text(m->description, sizeof(m->description), wl_json_str(wl_json_get(jm, "description"), ""));
        sanitize_text(m->req_wl, sizeof(m->req_wl), wl_json_str(wl_json_get(jm, "requires_wololoader"), ""));
        snprintf(m->icon_raw, sizeof(m->icon_raw), "%s", wl_json_str(wl_json_get(jm, "icon"), ""));
        const WlJsonVal *v_sz = wl_json_get(jm, "size");
        m->size_bytes = (v_sz && v_sz->type == WL_JSON_NUMBER) ? v_sz->u.num.ival : 0;

        const WlJsonVal *v_tags = wl_json_get(jm, "tags");
        for (size_t k = 0; k < wl_json_len(v_tags); k++) {
            const char *t = wl_json_str(wl_json_at(v_tags, k), NULL);
            if (!t || !t[0]) continue;
            char ct[64];
            sanitize_text(ct, sizeof(ct), t);
            if (m->tags[0]) strncat(m->tags, ", ", sizeof(m->tags) - strlen(m->tags) - 1);
            strncat(m->tags, ct, sizeof(m->tags) - strlen(m->tags) - 1);
        }

        const WlJsonVal *v_deps = wl_json_get(jm, "depends");
        for (size_t k = 0; k < wl_json_len(v_deps); k++) {
            const char *d = wl_json_str(wl_json_at(v_deps, k), NULL);
            if (!d || !d[0]) continue;
            char cd[64];
            sanitize_text(cd, sizeof(cd), d);
            if (m->depends[0]) strncat(m->depends, ", ", sizeof(m->depends) - strlen(m->depends) - 1);
            strncat(m->depends, cd, sizeof(m->depends) - strlen(m->depends) - 1);
        }
    }

    refresh_local_states();
    g_page = 0;
    g_selected = g_mod_count > 0 ? 0 : -1;
    refresh_list_ui();

    // Launch background icon fetcher for entries that have icons
    if (g_mod_count > 0) {
        IconJob *ij = malloc(sizeof(IconJob) + (size_t)g_mod_count * sizeof(ij->items[0]));
        if (ij) {
            EnterCriticalSection(&g_cs);
            ij->gen = g_index_gen;
            LeaveCriticalSection(&g_cs);
            ij->force_icons = 1;
            ij->count = g_mod_count;
            for (int i = 0; i < g_mod_count; i++) {
                snprintf(ij->items[i].id, sizeof(ij->items[i].id), "%s", g_mods[i].id);
                if (g_mods[i].icon_raw[0]) {
                    hub_resolve_rel_url(g_index_url, g_mods[i].icon_raw,
                                        ij->items[i].url, sizeof(ij->items[i].url));
                } else {
                    ij->items[i].url[0] = '\0';
                }
            }
            HANDLE h = CreateThread(NULL, 0, icon_worker_proc, ij, 0, NULL);
            if (h) CloseHandle(h);
            else free(ij);
        }
    }
}

// ---- ScreenPanel callbacks ------------------------------------------------

static void do_hub_click(int id);
static void hub_rebuild(void);
static volatile LONG g_pending_click;
static int g_need_rebuild;

static void __fastcall on_tick(void *self, void *edx) {
    (void)edx;
    g_orig_tick(self);
    if (self != g_hub_screen) return;
    LONG click = InterlockedExchange(&g_pending_click, 0);
    if (click) { do_hub_click((int)click); if (self != g_hub_screen) return; }

    int status_dirty = 0;
    char status_buf[512] = "";

    int index_ready = 0, index_ok = 0;
    WlJsonVal *new_root = NULL;
    char new_url[HUB_PATH_CAP] = "";
    char index_err[512] = "";

    int op_done = 0, op_ok = 0;
    char op_msg[512] = "";

    int icons_dirty = 0;

    EnterCriticalSection(&g_cs);
    if (g_async.status_dirty) {
        status_dirty = 1;
        snprintf(status_buf, sizeof(status_buf), "%s", g_async.status_text);
        g_async.status_dirty = 0;
    }
    if (g_async.index_ready) {
        index_ready = 1;
        index_ok = g_async.index_ok;
        new_root = g_async.index_root;
        g_async.index_root = NULL;
        snprintf(new_url, sizeof(new_url), "%s", g_async.index_url);
        snprintf(index_err, sizeof(index_err), "%s", g_async.index_err);
        g_async.index_ready = 0;
    }
    if (g_async.op_done) {
        op_done = 1;
        op_ok = g_async.op_ok;
        snprintf(op_msg, sizeof(op_msg), "%s", g_async.op_msg);
        g_async.op_done = 0;
    }
    if (g_async.icons_dirty) {
        icons_dirty = 1;
        g_async.icons_dirty = 0;
    }
    LeaveCriticalSection(&g_cs);

    if (status_dirty) {
        set_status_text(status_buf);
    }
    if (index_ready) {
        if (index_ok && new_root) {
            apply_new_index(new_root, new_url);
            char msg[128];
            snprintf(msg, sizeof(msg), "Loaded %d mod%s from Mod Hub.",
                     g_mod_count, g_mod_count == 1 ? "" : "s");
            set_status_text(msg);
        } else {
            wl_json_free(new_root);
            update_buttons_state();
            char msg[600];
            snprintf(msg, sizeof(msg), "Offline / error: %s. Press Refresh to retry.",
                     index_err[0] ? index_err : "Could not reach Mod Hub");
            set_status_text(msg);
        }
    }
    if (op_done) {
        if (op_ok) g_mods_dirty = 1;
        refresh_local_states();
        refresh_list_ui();
        set_status_text(op_msg);
    }
    if (icons_dirty) {
        refresh_list_ui();
    }
    if (g_need_rebuild && self == g_hub_screen) hub_rebuild();
}

// ---- Look (0.7.5, same as the Mods screen: uilook.c pictures, clicks from the screen's
// mouse handlers, acted on from the tick) -------------------------------------------------

enum { HF_ALL, HF_INSTALLED, HF_UPDATES, HF_NEW, HF_COUNT };
enum {
    HW_TAB_MODS = 1, HW_TAB_CREATE,
    HW_FILTER = 10,
    HW_CARD = 20,
    HW_PREV = 40, HW_NEXT,
    HW_ACTION = 50, HW_UNINSTALL, HW_SCRIPTORIUM,
    HW_REFRESH = 60, HW_BACK,
};
#define COL_L    250
#define COL_R    670
#define COL_R_W  450
#define CARDS_Y  128
#define CARD_STEP 58
#define ACT_Y    548
#define FOOT_Y   652

static int g_filter = HF_ALL;
static int g_view[512];
static int g_view_count;
static void *g_status_panel;
static volatile LONG g_pending_click;
typedef int (__thiscall *MouseDown_t)(void *self, int btn, int x, int y, int a, int b);
typedef int (__thiscall *MouseMove_t)(void *self, int x, int y, int a, int b);
static MouseDown_t g_orig_mouse_down;
static MouseMove_t g_orig_mouse_move;
#define VT_MOUSE_DOWN  27
#define VT_MOUSE_MOVE  28

static void *create_hub_screen(void);

// Status line: one picture panel at the bottom of the parchment, its drawable swapped in place.
static void set_status_text(const char *msg) {
    char clean[512];
    sanitize_text(clean, sizeof(clean), msg);
    snprintf(g_status_now, sizeof g_status_now, "%s", clean);
    if (g_status_panel)
        update_drawable_slot(g_status_panel, ul_text(UA_ITALIC, 15, UL_INK_GOLD, 870, 22, UA_ELLIPSIS, g_status_now[0] ? g_status_now : " "));
}

static int hub_busy(void) {
    EnterCriticalSection(&g_cs);
    int b = g_async.busy;
    LeaveCriticalSection(&g_cs);
    return b;
}

static void build_hub_view(void) {
    g_view_count = 0;
    for (int i = 0; i < g_mod_count && g_view_count < (int)(sizeof g_view / sizeof g_view[0]); i++) {
        const HubUiMod *m = &g_mods[i];
        int pass = g_filter == HF_ALL || (g_filter == HF_INSTALLED && m->installed) ||
                   (g_filter == HF_UPDATES && m->update_available) || (g_filter == HF_NEW && !m->installed);
        if (pass) g_view[g_view_count++] = i;
    }
    int pages = g_view_count > 0 ? (g_view_count + HUB_PAGE_SIZE - 1) / HUB_PAGE_SIZE : 1;
    if (g_page >= pages) g_page = pages - 1;
    if (g_page < 0) g_page = 0;
    int start = g_page * HUB_PAGE_SIZE, end = start + HUB_PAGE_SIZE;
    if (end > g_view_count) end = g_view_count;
    int found = 0;
    for (int v = start; v < end; v++) if (g_view[v] == g_selected) found = 1;
    if (!found) g_selected = start < end ? g_view[start] : -1;
}

// The screen is rebuilt from the current state (same as the Mods screen); asked for from
// anywhere, done at the end of the tick.
static void refresh_list_ui(void) { g_need_rebuild = 1; }
static void update_buttons_state(void) { g_need_rebuild = 1; }

static void hub_rebuild(void) {
    g_need_rebuild = 0;
    void *old = g_hub_screen;
    g_hub_screen = create_hub_screen();
    if (g_hub_screen) ((SetCurrent_t)ADDR_SET_CURRENT)(*(void **)ADDR_SCREEN_MGR, g_hub_screen);
    if (old) defer_delete_screen(old);
}

static void *hub_icon(void *s, const HubUiMod *m, int x, int y, int size) {
    char icon_file[MAX_PATH];
    hub_icon_cache_path(m->id, icon_file, sizeof(icon_file));
    const char *path;
    if (hub_file_exists(icon_file)) {
        char key[160];
        snprintf(key, sizeof(key), "hub_%s", m->id);
        path = wl_icon_scaled(icon_file, key, (int)(size * ua_scale() + 0.5f));
    } else {
        path = ul_shield(m->id, m->name, size);
    }
    return path ? ua_panel(s, path, x, y, size, size, NULL) : NULL;
}

static void hub_tagline(const HubUiMod *m, char *out, size_t cap) {
    char first[64] = "";
    size_t n = 0;
    while (m->tags[n] && m->tags[n] != ',' && n + 1 < sizeof first) { first[n] = m->tags[n]; n++; }
    first[n] = 0;
    if (first[0]) first[0] = (char)((first[0] >= 'a' && first[0] <= 'z') ? first[0] - 32 : first[0]);
    if (first[0] && m->author[0]) snprintf(out, cap, "%s " UL_DOT " by %s", first, m->author);
    else if (m->author[0]) snprintf(out, cap, "by %s", m->author);
    else snprintf(out, cap, "%s", first);
}

static void do_hub_click(int id) {
    int busy = hub_busy();
    if (id == HW_BACK || id == HW_TAB_MODS) {
        EnterCriticalSection(&g_cs);
        if (g_async.busy == HUB_BUSY_INDEX) { g_index_gen++; g_async.busy = HUB_IDLE; }
        LeaveCriticalSection(&g_cs);
        if (busy == HUB_BUSY_INSTALL || busy == HUB_BUSY_UNINSTALL) {
            set_status_text("Please wait until the download has finished.");
            return;
        }
        wl_log("hub: closing (mods_dirty=%d)", g_mods_dirty);
        void *old = g_hub_screen;
        g_hub_screen = NULL;
        g_status_panel = NULL;
        wl_mods_return_from_hub(g_mods_dirty);
        if (old) defer_delete_screen(old);
        return;
    }
    if (id == HW_REFRESH) { if (!busy) start_index_fetch(1); return; }
    if (id >= HW_FILTER && id < HW_FILTER + HF_COUNT) {
        if (g_filter != id - HW_FILTER) { g_filter = id - HW_FILTER; g_page = 0; g_selected = -1; hub_rebuild(); }
        return;
    }
    if (id == HW_PREV || id == HW_NEXT) {
        int pages = g_view_count > 0 ? (g_view_count + HUB_PAGE_SIZE - 1) / HUB_PAGE_SIZE : 1;
        int np = g_page + (id == HW_NEXT ? 1 : -1);
        if (np >= 0 && np < pages) { g_page = np; g_selected = -1; hub_rebuild(); }
        return;
    }
    if (id >= HW_CARD && id < HW_CARD + HUB_PAGE_SIZE) {
        int v = g_page * HUB_PAGE_SIZE + (id - HW_CARD);
        if (v < g_view_count && g_view[v] != g_selected) { g_selected = g_view[v]; hub_rebuild(); }
        return;
    }
    if (g_readonly) return;
    if (id == HW_TAB_CREATE) {
        set_status_text(wl_launch_scriptorium() ? "Scriptorium opened." : "Scriptorium.exe not found.");
        return;
    }
    if (id == HW_SCRIPTORIUM) {
        set_status_text(wl_launch_scriptorium_args("--hub") ? "Mod Hub opened in Scriptorium." : "Scriptorium.exe not found.");
        return;
    }
    if (busy) return;
    if (id == HW_ACTION) { start_install_or_uninstall(0); hub_rebuild(); return; }
    if (id == HW_UNINSTALL) { start_install_or_uninstall(1); hub_rebuild(); return; }
}

static int __fastcall on_mouse_down(void *self, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx;
    if (btn == 1 && self == g_hub_screen) {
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
    if (self == g_hub_screen && ua_widgets_hover(self, x, y)) ul_snd_game(50338);
    return g_orig_mouse_move(self, x, y, a, b);
}

static int __fastcall on_event(void *self, void *edx, void *panel, int code, int a, int b) {
    (void)edx;
    return g_orig_event(self, panel, code, a, b);
}

static void build_hub_detail(void *s, int busy, int creator) {
    if (g_selected < 0 || g_selected >= g_mod_count) {
        ul_add_text(s, UA_TITLE, 24, UL_INK_TITLE, COL_R, 104, COL_R_W, 40, UA_ELLIPSIS,
                    g_mod_count == 0 ? (busy == HUB_BUSY_INDEX ? "Loading the Mod Hub" : "No mods loaded") : "Pick a mod");
        ul_add_text(s, UA_BODY, 17, UL_INK, COL_R, 150, COL_R_W, 120, UA_WRAP,
                    g_mod_count == 0 ? "The list comes from the internet. If it does not load, press Refresh." : "");
        return;
    }
    const HubUiMod *m = &g_mods[g_selected];
    hub_icon(s, m, COL_R, 98, 96);
    ul_add_text(s, UA_TITLE, 26, UL_INK_TITLE, COL_R + 110, 100, COL_R_W - 110, 40, UA_ELLIPSIS, m->name);
    char meta[320], size[32];
    format_size(m->size_bytes, size, sizeof size);
    if (m->author[0]) snprintf(meta, sizeof meta, "Version %s  " UL_DOT "  by %s  " UL_DOT "  %s", m->version, m->author, size);
    else snprintf(meta, sizeof meta, "Version %s  " UL_DOT "  %s", m->version, size);
    ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, COL_R + 110, 140, COL_R_W - 110, 24, UA_ELLIPSIS, meta);

    char state[256];
    DWORD sc = UL_INK_SOFT;
    if (m->installed && m->update_available) { snprintf(state, sizeof state, "Update ready: you have %s", m->installed_version); sc = UA_RGB(176, 106, 18); }
    else if (m->installed && !m->hub_managed) { snprintf(state, sizeof state, "Installed (your own copy, not from the Hub)"); sc = UL_INK_GREEN; }
    else if (m->installed) { snprintf(state, sizeof state, "Installed  " UL_DOT "  %s", m->installed_enabled ? "on" : "off"); sc = UL_INK_GREEN; }
    else if (!m->compatible) { snprintf(state, sizeof state, "Needs Wololoader %s", m->req_wl); sc = UL_INK_RED; }
    else snprintf(state, sizeof state, "Not installed");
    ul_add_text(s, UA_BODY_BOLD, 16, sc, COL_R + 110, 170, COL_R_W - 110, 24, UA_ELLIPSIS, state);
    ua_panel(s, ul_line(COL_R_W), COL_R, 210, COL_R_W, 2, NULL);

    // Tags as chips.
    const char *chips[6];
    char cbuf[6][64];
    int nc = 0;
    const char *t = m->tags;
    while (*t && nc < 6) {
        while (*t == ' ' || *t == ',') t++;
        size_t n = 0;
        while (t[n] && t[n] != ',' && n + 1 < sizeof cbuf[0]) n++;
        if (!n) break;
        memcpy(cbuf[nc], t, n);
        cbuf[nc][n] = 0;
        cbuf[nc][0] = (char)((cbuf[nc][0] >= 'a' && cbuf[nc][0] <= 'z') ? cbuf[nc][0] - 32 : cbuf[nc][0]);
        chips[nc] = cbuf[nc];
        nc++;
        t += n;
    }
    if (nc) ua_panel(s, ul_chips(chips, nc, COL_R_W), COL_R, 220, COL_R_W, 26, NULL);
    ul_add_text(s, UA_BODY, 17, UL_INK, COL_R, 256, COL_R_W, 160, UA_WRAP | UA_ELLIPSIS, m->description[0] ? m->description : "No description.");
    if (m->depends[0]) {
        char deps[400];
        snprintf(deps, sizeof deps, "Needs these mods too: %s", m->depends);
        ul_add_text(s, UA_ITALIC, 14, UL_INK_SOFT, COL_R, 470, COL_R_W, 40, UA_WRAP | UA_ELLIPSIS, deps);
    }

    if (g_readonly || busy == HUB_BUSY_INSTALL || busy == HUB_BUSY_UNINSTALL) return;
    int x = COL_R;
    if (m->update_available && m->compatible) { ul_add_button(s, HW_ACTION, "Update", x, ACT_Y, 130, 36, UL_GOLD); x += 140; }
    else if (!m->installed && m->compatible) { ul_add_button(s, HW_ACTION, "Install", x, ACT_Y, 130, 36, UL_GREEN); x += 140; }
    if (m->installed && m->hub_managed) { ul_add_button(s, HW_UNINSTALL, "Uninstall", x, ACT_Y, 130, 36, UL_RED); x += 140; }
    if (creator) ul_add_button(s, HW_SCRIPTORIUM, "Scriptorium", x, ACT_Y, 140, 36, UL_BROWN);
}

static void *create_hub_screen(void) {
    void *s = ((New_t)ADDR_GAME_NEW)(SCREENPANEL_SIZE);
    if (!s) return NULL;
    memset(s, 0, SCREENPANEL_SIZE);
    ((ScreenCtor_t)ADDR_SCREEN_CTOR)(s, "Wololoader Mod Hub");

    memcpy(g_vtable_block, (void *)(SCREENPANEL_VTBL - 4), sizeof g_vtable_block);
    g_orig_tick  = (Tick_t)g_vtable[VT_TICK];
    g_orig_event = (Event_t)g_vtable[VT_EVENT];
    g_orig_mouse_down = (MouseDown_t)g_vtable[VT_MOUSE_DOWN];
    g_orig_mouse_move = (MouseMove_t)g_vtable[VT_MOUSE_MOVE];
    g_vtable[VT_TICK]  = (void *)on_tick;
    g_vtable[VT_EVENT] = (void *)on_event;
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

    build_hub_view();
    int busy = hub_busy();
    char sc_exe[MAX_PATH];
    snprintf(sc_exe, sizeof(sc_exe), "%s\\Scriptorium.exe", g_wl.root);
    int creator = GetFileAttributesA(sc_exe) != INVALID_FILE_ATTRIBUTES;

    // ---- header ----
    char base_icon[MAX_PATH];
    snprintf(base_icon, sizeof base_icon, "%s\\mods\\WololoaderBase\\icon.png", g_wl.root);
    if (GetFileAttributesA(base_icon) != INVALID_FILE_ATTRIBUTES)
        ua_panel(s, wl_icon_scaled(base_icon, "WololoaderBase", (int)(50 * ua_scale() + 0.5f)), 262, 24, 50, 50, NULL);
    ul_add_text(s, UA_TITLE, 32, UL_INK_TITLE, 322, 18, 360, 42, 0, "Mod Hub");
    char sub[160];
    if (g_mod_count) snprintf(sub, sizeof sub, "%d mods to download  " UL_DOT "  Wololoader %s", g_mod_count, WOLOLOADER_VERSION);
    else snprintf(sub, sizeof sub, "Mods made by players  " UL_DOT "  Wololoader %s", WOLOLOADER_VERSION);
    ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, 324, 58, 400, 24, 0, sub);
    ul_add_button(s, HW_TAB_MODS, "Installed", 750, 30, 118, 34, UL_BROWN);
    ua_panel(s, ul_button("Mod Hub", 112, 34, UL_GOLD, 0), 876, 30, 112, 34, NULL);
    if (creator && !g_readonly) ul_add_button(s, HW_TAB_CREATE, "Create", 996, 30, 104, 34, UL_BROWN);
    ua_panel(s, ul_line(870), COL_L, 90, 870, 2, NULL);

    // ---- left: filters, cards, pager ----
    int counts[HF_COUNT] = { g_mod_count, 0, 0, 0 };
    for (int i = 0; i < g_mod_count; i++) {
        if (g_mods[i].installed) counts[HF_INSTALLED]++; else counts[HF_NEW]++;
        if (g_mods[i].update_available) counts[HF_UPDATES]++;
    }
    static const char *fname[HF_COUNT] = { "All", "Installed", "Updates", "New" };
    int fx = COL_L;
    for (int f = 0; f < HF_COUNT; f++) {
        if (f == HF_UPDATES && !counts[f] && g_filter != f) continue;
        char label[32];
        snprintf(label, sizeof label, "%s %d", fname[f], counts[f]);
        int w = ua_text_width(UA_BODY_BOLD, 17, label) + 8, pix[4];
        void *n = ua_panel(s, ul_filter(label, g_filter == f, 0, w), fx, 98, w, 26, pix);
        void *h = g_filter == f ? NULL : ua_panel(s, ul_filter(label, 0, 1, w), fx, 98, w, 26, NULL);
        if (n) ua_widget_add(HW_FILTER + f, n, h, pix);
        fx += w + 16;
    }
    for (int r = 0; r < HUB_PAGE_SIZE; r++) {
        int v = g_page * HUB_PAGE_SIZE + r;
        if (v >= g_view_count) break;
        const HubUiMod *m = &g_mods[g_view[v]];
        int y = CARDS_Y + r * CARD_STEP, pix[4], sel = g_view[v] == g_selected;
        char tag[256];
        hub_tagline(m, tag, sizeof tag);
        const char *badge = m->update_available ? "UPDATE" : m->installed ? "INSTALLED" : !m->compatible ? "NEEDS UPDATE" : NULL;
        DWORD bc = m->update_available ? UA_RGB(176, 106, 18) : m->installed ? UA_RGB(52, 110, 52) : UA_RGB(150, 40, 28);
        void *n = ua_panel(s, ul_card(m->name, badge, bc, tag, !m->compatible, sel, 0), COL_L, y, UL_CARD_W, UL_CARD_H, pix);
        void *h = sel ? NULL : ua_panel(s, ul_card(m->name, badge, bc, tag, !m->compatible, 0, 1), COL_L, y, UL_CARD_W, UL_CARD_H, NULL);
        if (n) ua_widget_add(HW_CARD + r, n, h, pix);
        hub_icon(s, m, COL_L + 8, y + 5, 42);
        char ver[40];
        snprintf(ver, sizeof ver, "v%s", m->version);
        ul_add_text(s, UA_ITALIC, 14, UL_INK_GOLD, COL_L + UL_CARD_W - 62, y + 16, 52, 20, UA_RIGHT | UA_ELLIPSIS, ver);
    }
    if (g_view_count == 0 && g_mod_count > 0)
        ul_add_text(s, UA_ITALIC, 17, UL_INK_SOFT, COL_L, CARDS_Y + 14, UL_CARD_W, 30, UA_CENTER,
                    g_filter == HF_UPDATES ? "Every installed mod is up to date." : g_filter == HF_NEW ? "You have every mod." : "Nothing here yet.");
    int pages = g_view_count > 0 ? (g_view_count + HUB_PAGE_SIZE - 1) / HUB_PAGE_SIZE : 1;
    if (pages > 1) {
        int cx = COL_L + UL_CARD_W / 2;
        char pg[32];
        snprintf(pg, sizeof pg, "Page %d of %d", g_page + 1, pages);
        if (g_page > 0) ul_add_button(s, HW_PREV, "<", cx - 110, 542, 34, 30, UL_BROWN);
        ul_add_text(s, UA_ITALIC, 16, UL_INK_SOFT, cx - 70, 545, 140, 24, UA_CENTER, pg);
        if (g_page < pages - 1) ul_add_button(s, HW_NEXT, ">", cx + 76, 542, 34, 30, UL_BROWN);
    }

    // ---- right: detail ----
    build_hub_detail(s, busy, creator);

    // ---- status line (swapped in place by set_status_text) ----
    g_status_panel = ua_panel(s, ul_text(UA_ITALIC, 15, UL_INK_GOLD, 870, 22, UA_ELLIPSIS, g_status_now[0] ? g_status_now : " "),
                              COL_L, 594, 870, 22, NULL);

    // ---- bottom bar ----
    if (!busy) ul_add_button(s, HW_REFRESH, "Refresh", 874, FOOT_Y, 126, 40, UL_BROWN);
    ul_add_button(s, HW_BACK, "Back", 1010, FOOT_Y, 130, 40, UL_GOLD);
    wl_log("hub: screen %p (%d mods, filter %d, page %d, selected %d)", s, g_mod_count, g_filter, g_page, g_selected);
    return s;
}

void wl_hub_open(void *return_screen, int readonly) {
    ensure_cs();
    g_return_mods_screen = return_screen;
    g_readonly = readonly ? 1 : 0;
    g_mods_dirty = 0;
    g_status_now[0] = 0;
    hub_rebuild();
    if (!g_hub_screen) return;
    wl_log("hub: screen opened (readonly=%d)", g_readonly);
    start_index_fetch(0);
}
