// modsync: game side of "play together without mod mismatches" (see modsync.h, modlist.h).
//
// Threads: everything that touches the game or g_wl runs on the game thread. The worker thread
// only does network (hubcore.c, WinHTTP) and file work in the mods folder (download, unpack,
// "enabled" in mod.json) and reports through g_state under a critical section. It never calls
// game code and never reads g_wl.mods: the game keeps running the mods it has loaded until the
// main menu reloads them (wl_modsync_menu_tick -> hotreload.c).
//
// Safety: nothing is deleted. A mod the wanted list does not have is switched off; a player's
// own copy (no .hub.json) that must be replaced by the Mod Hub's version is first moved to
// wololoader\trash\<id>-local-<date>, the same as the Mod Hub screen does (ui_hub.c).
#include "modsync.h"
#include "hubcore.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------- mods on disk

// One mod folder's mod.json. A broken mod.json still counts as a mod that is on (mods.c lists it).
static void read_mod_json(const char *dir, char *version, size_t vcap, int *off) {
    version[0] = 0;
    *off = 0;
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\mod.json", dir);
    char *text = wl_read_file(path, NULL);
    if (!text) return;
    WlJsonVal *root = wl_json_parse(text, NULL, 0);
    free(text);
    if (!root) return;
    const WlJsonVal *v = wl_json_get(root, "version"), *en = wl_json_get(root, "enabled");
    if (v && v->type == WL_JSON_NUMBER) snprintf(version, vcap, "%s", v->u.num.raw);   // "version": 2.5
    else snprintf(version, vcap, "%s", wl_json_str(v, ""));
    *off = en && en->type == WL_JSON_BOOL && !en->u.bool_val;
    wl_json_free(root);
}

void wl_modsync_disk_list(MlList *out) {
    memset(out, 0, sizeof *out);
    char pat[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\mods\\*", g_wl.root);
    // Two rounds so that a player with more than ML_MAX_MODS folders keeps the ones that are on.
    for (int round = 0; round < 2; round++) {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
            if (strlen(fd.cFileName) >= sizeof out->mods[0].id) continue;
            char dir[MAX_PATH], mj[MAX_PATH], ver[64];
            int off = 0;
            snprintf(dir, sizeof dir, "%s\\mods\\%s", g_wl.root, fd.cFileName);
            snprintf(mj, sizeof mj, "%s\\mod.json", dir);
            if (GetFileAttributesA(mj) == INVALID_FILE_ATTRIBUTES) continue;
            read_mod_json(dir, ver, sizeof ver, &off);
            if (off != round || out->count >= ML_MAX_MODS) continue;
            MlMod *m = &out->mods[out->count++];
            snprintf(m->id, sizeof m->id, "%s", fd.cFileName);
            snprintf(m->version, sizeof m->version, "%s", ver);
            m->off = off;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    ml_normalize(out);
}

// ---------------------------------------------------------------- lobby host list

static MlRx g_rx;
static MlList g_host;
static int g_host_known;
static char g_host_text[ML_TEXT_MAX];

// The mods this game has loaded and switched on (g_wl: game thread only).
int wl_modsync_host_text(char *out, size_t cap) {
    static MlList l;                       // game thread only; too big for the stack of a hook
    memset(&l, 0, sizeof l);
    for (int i = 0; i < g_wl.listed_count; i++) {
        const WlMod *m = &g_wl.mods[i];
        if (!m->enabled) continue;
        if (l.count >= ML_MAX_MODS) return -1;
        MlMod *e = &l.mods[l.count++];
        snprintf(e->id, sizeof e->id, "%s", m->id);
        snprintf(e->version, sizeof e->version, "%s", m->version);
        char hv[32] = "", req[32] = "";
        e->hub = wl_mods_hub_lookup(m->id, hv, sizeof hv, req, sizeof req, NULL) == 1 &&
                 hub_compare_versions(hv, m->version) == 0;
    }
    ml_normalize(&l);
    return ml_to_text(&l, out, cap);
}

void wl_modsync_host_reset(void) {
    memset(&g_rx, 0, sizeof g_rx);
    g_host_known = 0;
    g_host_text[0] = 0;
}

int wl_modsync_host_line(const char *line) {
    int rc = ml_rx_feed(&g_rx, line);
    if (rc != 1) return rc;
    if (g_host_known && strcmp(g_rx.text, g_host_text) == 0) return 0;
    char err[128] = "";
    static MlList l;
    if (ml_from_text(g_rx.text, &l, err, sizeof err) != 0) {
        wl_log("modsync: host mod list refused: %s", err);
        return 0;
    }
    g_host = l;
    g_host_known = 1;
    snprintf(g_host_text, sizeof g_host_text, "%s", g_rx.text);
    wl_log("modsync: host mod list: %d mod(s): %s", g_host.count, g_host_text);
    return 1;
}

const MlList *wl_modsync_host_list(void) {
    return g_host_known ? &g_host : NULL;
}

// ---------------------------------------------------------------- worker

static CRITICAL_SECTION g_cs;
static int g_cs_init;
static WlSyncState g_state;
static volatile LONG g_reload_pending;

static void ensure_cs(void) {          // game thread, before any worker exists
    if (!g_cs_init) { InitializeCriticalSection(&g_cs); g_cs_init = 1; }
}

static void set_status(const char *fmt, ...) {
    char msg[sizeof g_state.status];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_cs);
    if (strcmp(g_state.status, msg) != 0) {
        snprintf(g_state.status, sizeof g_state.status, "%s", msg);
        g_state.serial++;
    }
    LeaveCriticalSection(&g_cs);
}

void wl_modsync_state(WlSyncState *out) {
    ensure_cs();
    EnterCriticalSection(&g_cs);
    *out = g_state;
    LeaveCriticalSection(&g_cs);
}

int wl_modsync_reload_pending(void) {
    return g_reload_pending != 0;
}

typedef struct { MlList want; int strict; } SyncJob;
typedef struct { int k, n; } Progress;

// MlHubLookup over the Mod Hub index (user = index root; NULL = the Mod Hub was not reached).
static const WlJsonVal *index_entry(const WlJsonVal *root, const char *id) {
    const WlJsonVal *mods = wl_json_get(root, "mods");
    for (size_t i = 0; i < wl_json_len(mods); i++) {
        const WlJsonVal *m = wl_json_at(mods, i);
        const char *mid = wl_json_str(wl_json_get(m, "id"), NULL);
        if (mid && hub_stricmp(mid, id) == 0) return m;
    }
    return NULL;
}

static int index_lookup(const char *id, char *version, size_t vcap, char *req, size_t rcap, void *user) {
    if (!user) return -1;
    const WlJsonVal *m = index_entry((const WlJsonVal *)user, id);
    if (!m) return 0;
    snprintf(version, vcap, "%s", wl_json_str(wl_json_get(m, "version"), "0.1"));
    snprintf(req, rcap, "%s", wl_json_str(wl_json_get(m, "requires_wololoader"), ""));
    return 1;
}

static int inflate_cb(const unsigned char *in, size_t in_len, size_t max_out,
                      unsigned char **out, size_t *out_len, void *user) {
    (void)user;
    return wl_game_inflate_raw_bounded(in, in_len, max_out, out, out_len);
}

static void progress_cb(const char *stage, const char *mod_id, size_t done, size_t total, void *user) {
    (void)done; (void)total;
    const Progress *p = user;
    const char *what = !strcmp(stage, "downloading") ? "Downloading" : !strcmp(stage, "verifying") ? "Checking" : "Installing";
    set_status("%s %s (%d of %d)...", what, mod_id ? mod_id : "mod", p->k, p->n);
}

static void log_cb(const char *msg, void *user) {
    (void)user;
    wl_log("%s", msg);
}

static void append(char *out, size_t cap, const char *sep, const char *fmt, ...) {
    size_t used = strlen(out);
    if (used + 1 >= cap) return;
    if (used) { snprintf(out + used, cap - used, "%s", sep); used = strlen(out); }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out + used, cap - used, fmt, ap);
    va_end(ap);
}

// The player's own copy of a mod (no .hub.json) makes room for the Mod Hub's version: moved to
// wololoader\trash, never deleted (same as ui_hub.c op_worker_proc). 1 = moved or nothing to move.
static int keep_local_copy(const char *mods_dir, const char *id) {
    HubLocalState st;
    hub_inspect_local_mod(mods_dir, id, &st);
    char src[MAX_PATH];
    snprintf(src, sizeof src, "%s\\%s", mods_dir, id);
    if (st.hub_managed || GetFileAttributesA(src) == INVALID_FILE_ATTRIBUTES) return 1;
    char trash[MAX_PATH], dst[MAX_PATH];
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(trash, sizeof trash, "%s\\trash", g_wl.root);
    CreateDirectoryA(trash, NULL);
    snprintf(dst, sizeof dst, "%s\\%s-local-%04d%02d%02d-%02d%02d%02d", trash, id,
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (!MoveFileA(src, dst)) {
        wl_log("modsync: could not move local '%s' to the trash (%lu)", id, GetLastError());
        return 0;
    }
    wl_log("modsync: local '%s' v%s kept in %s", id, st.version, dst);
    return 1;
}

static DWORD WINAPI sync_worker(LPVOID arg) {
    SyncJob *job = arg;
    MlList *disk = malloc(sizeof *disk);
    MlDiff *d = malloc(sizeof *d);
    char mods_dir[MAX_PATH];
    snprintf(mods_dir, sizeof mods_dir, "%s\\mods", g_wl.root);
    char installed[400] = "", turned_on[300] = "", turned_off[300] = "", failed[500] = "", hub_err[256] = "";
    int changed = 0, unsolved = 0;
    WlJsonVal *root = NULL;
    char url[HUB_PATH_CAP] = "", cfg[HUB_PATH_CAP] = "";
    if (!disk || !d) goto finish;

    wl_modsync_disk_list(disk);
    ml_diff(&job->want, disk, job->strict, d);
    wl_log("modsync: start (%s): %d missing, %d other version, %d to switch on, %d to switch off",
           job->strict ? "match host" : "pack", d->n_missing, d->n_version, d->n_off, d->n_extra);

    // 1. Missing mods and other versions come from the Mod Hub.
    if (d->n_missing + d->n_version > 0) {
        set_status("Reading the Mod Hub list...");
        int env = 0;
        hub_resolve_index_url(g_wl.game_dir, url, sizeof url, cfg, sizeof cfg, &env);
        root = hub_fetch_and_parse_index(url, hub_err, sizeof hub_err);
        if (!root) wl_log("modsync: Mod Hub not reached: %s", hub_err);
        ml_plan(d, index_lookup, root, WOLOLOADER_VERSION, job->strict);
        Progress pr = { 0, 0 };
        for (int i = 0; i < d->count; i++)
            if (d->items[i].action == ML_ACT_INSTALL || d->items[i].action == ML_ACT_UPDATE) pr.n++;
        for (int i = 0; i < d->count && root; i++) {
            const MlDiffItem *it = &d->items[i];
            if (it->action != ML_ACT_INSTALL && it->action != ML_ACT_UPDATE) continue;
            pr.k++;
            // The Mod Hub's own spelling of the id is the folder name it installs into.
            const char *id = wl_json_str(wl_json_get(index_entry(root, it->id), "id"), it->id);
            set_status("Downloading %s (%d of %d)...", id, pr.k, pr.n);
            if (!keep_local_copy(mods_dir, it->id)) {
                append(failed, sizeof failed, "; ", "%s (its folder is in use)", it->id);
                continue;
            }
            HubInstallResult ir;
            if (hub_install_mod(g_wl.game_dir, mods_dir, root, url, id, 0, WOLOLOADER_VERSION,
                                inflate_cb, NULL, progress_cb, &pr, log_cb, NULL, &ir) == 0) {
                changed = 1;
                append(installed, sizeof installed, ", ", "%s %s", id, ir.version);
                for (int k = 0; k < ir.installed_dep_count; k++)
                    append(installed, sizeof installed, ", ", "%s", ir.installed_deps[k]);
                hub_install_result_free(&ir);
            } else {
                wl_log("modsync: install of '%s' failed: %s", id, ir.err);
                append(failed, sizeof failed, "; ", "%s (%s)", id, ir.err);
            }
        }
    }

    // 2. On / off, from what is on disk now (a fresh download may be off, or have brought a
    //    mod it needs that the wanted list does not have).
    set_status("Switching mods on and off...");
    wl_modsync_disk_list(disk);
    ml_diff(&job->want, disk, job->strict, d);
    for (int i = 0; i < d->count; i++) {
        const MlDiffItem *it = &d->items[i];
        if (it->kind != ML_OFF && it->kind != ML_EXTRA) continue;
        char dir[MAX_PATH];
        snprintf(dir, sizeof dir, "%s\\%s", mods_dir, it->id);
        if (wl_set_mod_enabled(dir, it->kind == ML_OFF)) {
            changed = 1;
            if (it->kind == ML_OFF) append(turned_on, sizeof turned_on, ", ", "%s", it->id);
            else append(turned_off, sizeof turned_off, ", ", "%s", it->id);
            wl_log("modsync: '%s' switched %s", it->id, it->kind == ML_OFF ? "on" : "off");
        } else {
            append(failed, sizeof failed, "; ", "%s (mod.json could not be written)", it->id);
        }
    }

    // 3. What is still different is for the player to solve.
    wl_modsync_disk_list(disk);
    ml_diff(&job->want, disk, job->strict, d);
    ml_plan(d, index_lookup, root, WOLOLOADER_VERSION, job->strict);
    unsolved = d->count;

finish:;
    char res[sizeof g_state.result] = "";
    if (installed[0]) append(res, sizeof res, "\n", "Downloaded: %s.", installed);
    if (turned_on[0]) append(res, sizeof res, "\n", "Switched on: %s.", turned_on);
    if (turned_off[0]) append(res, sizeof res, "\n", "Switched off (not deleted): %s.", turned_off);
    if (failed[0]) append(res, sizeof res, "\n", "Failed: %s.", failed);
    if (hub_err[0]) append(res, sizeof res, "\n", "The Mod Hub could not be reached (%s).", hub_err);
    if (!disk || !d) append(res, sizeof res, "\n", "Out of memory.");
    const char *who = job->strict ? "the host" : "who made the pack";
    if (unsolved > 0 && !hub_err[0] && d) {
        char names[400] = "";
        int n = 0;
        for (int i = 0; i < d->count; i++) {
            if (n == 6) { append(names, sizeof names, ", ", "and %d more", d->count - n); break; }
            append(names, sizeof names, ", ", "%s", d->items[i].id);
            n++;
        }
        append(res, sizeof res, "\n", "Not solved: %s. See the list above; ask %s for mods the Mod Hub does not have.", names, who);
    }
    if (job->strict) {
        if (changed && !unsolved) append(res, sizeof res, "\n", "Done. Now leave the lobby and join again: the main menu loads the mods.");
        else if (changed) append(res, sizeof res, "\n", "Partly done. When the rest is solved, leave the lobby and join again.");
        else if (!unsolved) append(res, sizeof res, "\n", "Your mods folder already has the host's mods.");
    } else {
        if (changed && !unsolved) append(res, sizeof res, "\n", "Done. Press Back: the mods load when you leave the Mods screen.");
        else if (changed) append(res, sizeof res, "\n", "Partly done. Press Back: what was installed loads when you leave the Mods screen.");
        else if (!unsolved) append(res, sizeof res, "\n", "You already have every mod of this pack, switched on.");
    }
    wl_log("modsync: finished (changed %d, unsolved %d)", changed, unsolved);
    if (changed && job->strict) InterlockedExchange(&g_reload_pending, 1);

    EnterCriticalSection(&g_cs);
    g_state.busy = 0;
    g_state.done = 1;
    g_state.changed = changed;
    g_state.unsolved = unsolved;
    g_state.status[0] = 0;
    snprintf(g_state.result, sizeof g_state.result, "%s", res);
    g_state.serial++;
    LeaveCriticalSection(&g_cs);

    wl_json_free(root);
    free(disk);
    free(d);
    free(job);
    return 0;
}

int wl_modsync_start(const MlList *want, int strict) {
    ensure_cs();
    SyncJob *job = malloc(sizeof *job);
    if (!job) return 0;
    job->want = *want;
    job->strict = strict;
    EnterCriticalSection(&g_cs);
    if (g_state.busy) { LeaveCriticalSection(&g_cs); free(job); return 0; }
    g_state.busy = 1;
    g_state.done = 0;
    g_state.changed = 0;
    g_state.unsolved = 0;
    g_state.result[0] = 0;
    snprintf(g_state.status, sizeof g_state.status, "Starting...");
    g_state.serial++;
    LeaveCriticalSection(&g_cs);
    HANDLE h = CreateThread(NULL, 0, sync_worker, job, 0, NULL);
    if (!h) {
        EnterCriticalSection(&g_cs);
        g_state.busy = 0;
        g_state.status[0] = 0;
        g_state.serial++;
        LeaveCriticalSection(&g_cs);
        free(job);
        return 0;
    }
    CloseHandle(h);
    return 1;
}

// Main menu tick. After "Match Host" the mods on disk are not the ones the game has loaded; the
// player was told to leave the lobby. hotreload.c refuses to run in a lobby or a match
// (wl_hotreload_can_run), so this simply waits until the main menu is back.
void wl_modsync_menu_tick(void) {
    static DWORD next_try;
    if (!g_reload_pending) return;
    DWORD now = GetTickCount();
    if ((LONG)(now - next_try) < 0) return;
    next_try = now + 1000;
    WlSyncState st;
    wl_modsync_state(&st);
    if (st.busy || !wl_hotreload_can_run(NULL, 0)) return;
    InterlockedExchange(&g_reload_pending, 0);
    char msg[512] = "";
    int rc = wl_hotreload_run(0, msg, sizeof msg);
    wl_log("modsync: mods reloaded at the main menu after Match Host (%d): %s", rc, msg);
}

// ---------------------------------------------------------------- clipboard

int wl_modsync_clipboard_get(char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    if (!IsClipboardFormatAvailable(CF_TEXT) || !OpenClipboard(NULL)) return 0;
    HANDLE h = GetClipboardData(CF_TEXT);
    const char *p = h ? GlobalLock(h) : NULL;
    if (p) {
        size_t size = GlobalSize(h), n = 0;
        while (n < size && n + 1 < cap && p[n]) n++;
        memcpy(out, p, n);
        out[n] = 0;
        GlobalUnlock(h);
    }
    CloseClipboard();
    return out[0] != 0;
}

int wl_modsync_clipboard_set(const char *text) {
    size_t n = strlen(text) + 1;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!h) return 0;
    char *p = GlobalLock(h);
    if (!p) { GlobalFree(h); return 0; }
    memcpy(p, text, n);
    GlobalUnlock(h);
    if (!OpenClipboard(NULL)) { GlobalFree(h); return 0; }
    EmptyClipboard();
    int ok = SetClipboardData(CF_TEXT, h) != NULL;   // the clipboard owns h now
    if (!ok) GlobalFree(h);
    CloseClipboard();
    return ok;
}
