// Mod script state in saved games (Game.State, MODDING.md "Saved games").
//
// STORAGE: the state block (savestate.c) is appended to the saved game file itself, after the
// game's own compressed stream. A saved game (.aoe2spgame / .aoe2mpgame, older .msx2 / .msx) is
// one raw-deflate stream from the first byte (checked on game-made files: inflate ends exactly at
// the file end, the data starts "VER 9.4"); the game's reader stops at the end of that stream, so
// bytes after it are never read by the game (tested in the hidden game: loads fine, see
// re/FINDINGS.md "Saved games: mod state"). The data travels with the file (rename, copy, overwrite
// = a new file with a new block), so no sidecar file and no name matching are needed.
//
// No game function is hooked. Only the exe's file imports (IAT, chained after files.c):
//  - CreateFileA/W of a saved-game name with write access, on the main thread: the game is saving
//    now. Game.OnSave handlers run and every mod's Game.State is encoded (script.c). The block is
//    kept with the handle.
//  - CloseHandle of that handle: the game has written its stream; the block is appended with
//    WriteFile at the end, then the handle is closed.
//  - CreateFileA/W of a saved-game name without write access: the game (or its load dialog) reads
//    it. Its block (if any) is read with our own handle and kept; the last one opened before a
//    match starts is the loaded game.
// At the match start (luagame.c hook_start_game, before game_start) a world time > 0 means a loaded
// game (as in gamemodes.c). The block's world time must equal the loaded world's time (it was
// written from the same world): a block of another file (e.g. one the load dialog only listed) is
// never applied.
// World time = [[0xaf2c58]+0xc8]+0x178 in ms (verified, luagame.c game_clock).
#include "wololoader.h"
#include "savestate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef HANDLE (WINAPI *CreateFileA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE (WINAPI *CreateFileW_t)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef BOOL (WINAPI *CloseHandle_t)(HANDLE);
static CreateFileA_t g_next_a;
static CreateFileW_t g_next_w;
static CloseHandle_t g_next_close;

static CRITICAL_SECTION g_cs;
static DWORD g_main_tid;

#define TRACK_MAX 8
typedef struct { HANDLE h; WlBuf blk; char name[MAX_PATH]; } Track;
static Track g_track[TRACK_MAX];
static volatile LONG g_track_n;          // quick check in CloseHandle (called very often)

// block of the saved game opened last for reading
static unsigned char *g_pending;
static size_t g_pending_n;
static char g_pending_name[MAX_PATH];

static int ends_with_i(const WCHAR *s, const WCHAR *ext) {
    size_t n = wcslen(s), e = wcslen(ext);
    return n >= e && _wcsicmp(s + n - e, ext) == 0;
}
static int is_save_name(const WCHAR *s) {
    return s && (ends_with_i(s, L".aoe2spgame") || ends_with_i(s, L".aoe2mpgame") ||
                 ends_with_i(s, L".msx2") || ends_with_i(s, L".msx"));
}
static void short_name(const WCHAR *w, char *out, size_t cap) {
    const WCHAR *b = wcsrchr(w, L'\\');
    if (!b) b = wcsrchr(w, L'/');
    if (!WideCharToMultiByte(CP_UTF8, 0, b ? b + 1 : w, -1, out, (int)cap, NULL, NULL)) out[0] = 0;
}

static int world_time(uint32_t *out) {
    DWORD game = *(DWORD *)0xaf2c58;
    char *world = game ? *(char **)((char *)game + 0xc8) : NULL;
    if (!world) return 0;
    *out = *(uint32_t *)(world + 0x178);
    return 1;
}

static uint32_t rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// Reads the state block at the end of a saved game (own handle: the game's file position is not
// touched). Returns a malloc'd block or NULL.
static unsigned char *read_block(const WCHAR *path, size_t *n_out) {
    *n_out = 0;
    HANDLE f = g_next_w(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    unsigned char *blk = NULL;
    LARGE_INTEGER size, pos;
    unsigned char foot[12];
    DWORD got = 0;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 64) goto out;
    pos.QuadPart = size.QuadPart - 12;
    if (!SetFilePointerEx(f, pos, NULL, FILE_BEGIN) || !ReadFile(f, foot, 12, &got, NULL) || got != 12) goto out;
    uint32_t total = wl_stateblock_size_from_footer(foot, 12);
    if (!total || (LONGLONG)total > size.QuadPart) goto out;
    blk = (unsigned char *)malloc(total);
    if (!blk) goto out;
    pos.QuadPart = size.QuadPart - total;
    if (!SetFilePointerEx(f, pos, NULL, FILE_BEGIN) || !ReadFile(f, blk, total, &got, NULL) || got != total) {
        free(blk); blk = NULL; goto out;
    }
    *n_out = total;
out:
    g_next_close(f);
    return blk;
}

static void on_open(const WCHAR *path, DWORD acc, HANDLE h) {
    if (h == INVALID_HANDLE_VALUE || !is_save_name(path)) return;
    char name[MAX_PATH];
    short_name(path, name, sizeof name);
    int writing = (acc & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
    if (!writing) {
        size_t n = 0;
        unsigned char *blk = read_block(path, &n);
        EnterCriticalSection(&g_cs);
        free(g_pending);
        g_pending = blk; g_pending_n = n;
        lstrcpynA(g_pending_name, name, sizeof g_pending_name);
        LeaveCriticalSection(&g_cs);
        wl_log("savegame: read '%s' (%s)", name, blk ? "has mod state" : "no mod state");
        return;
    }
    if (GetCurrentThreadId() != g_main_tid) {
        wl_log("savegame: '%s' written from another thread: mod state not saved", name);
        return;
    }
    uint32_t wt = 0;
    if (!world_time(&wt)) { wl_log("savegame: '%s' written without a world: mod state not saved", name); return; }
    WlBuf blk = { 0 };
    int saved = wl_script_state_collect(&blk, wt);
    if (saved < 0) { wl_buf_free(&blk); return; }
    EnterCriticalSection(&g_cs);
    int slot = -1;
    for (int i = 0; i < TRACK_MAX; i++) if (!g_track[i].h) { slot = i; break; }
    if (slot >= 0) {
        g_track[slot].h = h;
        g_track[slot].blk = blk;
        lstrcpynA(g_track[slot].name, name, sizeof g_track[0].name);
        InterlockedIncrement(&g_track_n);
    }
    LeaveCriticalSection(&g_cs);
    if (slot < 0) { wl_buf_free(&blk); wl_log("savegame: too many open saves, '%s' without mod state", name); return; }
    wl_log("savegame: saving '%s' at %u ms: state of %d mod(s), %u bytes", name, (unsigned)wt, saved, (unsigned)blk.n);
}

static HANDLE WINAPI hook_create_a(LPCSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                   DWORD disp, DWORD flags, HANDLE tmpl) {
    HANDLE h = g_next_a(name, acc, share, sa, disp, flags, tmpl);
    if (name && h != INVALID_HANDLE_VALUE) {
        size_t n = strlen(name);
        if (n > 4 && n < MAX_PATH && (strchr(name, '.') != NULL)) {
            WCHAR w[MAX_PATH];
            if (MultiByteToWideChar(CP_ACP, 0, name, -1, w, MAX_PATH) && is_save_name(w)) {
                DWORD err = GetLastError();
                on_open(w, acc, h);
                SetLastError(err);    // CREATE_ALWAYS reports "existed" through the last error
            }
        }
    }
    return h;
}

static HANDLE WINAPI hook_create_w(LPCWSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                   DWORD disp, DWORD flags, HANDLE tmpl) {
    HANDLE h = g_next_w(name, acc, share, sa, disp, flags, tmpl);
    if (name && h != INVALID_HANDLE_VALUE && is_save_name(name)) {
        DWORD err = GetLastError();
        on_open(name, acc, h);
        SetLastError(err);
    }
    return h;
}

static BOOL WINAPI hook_close(HANDLE h) {
    if (g_track_n > 0 && h && h != INVALID_HANDLE_VALUE) {
        Track t;
        int found = 0;
        EnterCriticalSection(&g_cs);
        for (int i = 0; i < TRACK_MAX; i++)
            if (g_track[i].h == h) { t = g_track[i]; memset(&g_track[i], 0, sizeof g_track[i]); found = 1; InterlockedDecrement(&g_track_n); break; }
        LeaveCriticalSection(&g_cs);
        if (found) {
            LARGE_INTEGER zero, end;
            zero.QuadPart = 0;
            DWORD wrote = 0;
            BOOL ok = SetFilePointerEx(h, zero, &end, FILE_END) && WriteFile(h, t.blk.p, (DWORD)t.blk.n, &wrote, NULL) && wrote == t.blk.n;
            if (ok) wl_log("savegame: '%s' written (%lld bytes of game data + %u bytes of mod state)", t.name, (long long)end.QuadPart, (unsigned)t.blk.n);
            else wl_log("savegame: could not append the mod state to '%s' (error %lu)", t.name, (unsigned long)GetLastError());
            wl_buf_free(&t.blk);
        }
    }
    return g_next_close(h);
}

// Diagnostics: the exe also imports MoveFileA / CopyFileA. Logged when a saved-game name is involved
// (a save written under another name and moved would get no mod state).
typedef BOOL (WINAPI *MoveFileA_t)(LPCSTR, LPCSTR);
typedef BOOL (WINAPI *CopyFileA_t)(LPCSTR, LPCSTR, BOOL);
static MoveFileA_t g_next_move;
static CopyFileA_t g_next_copy;
static int name_is_save_a(const char *s) {
    WCHAR w[MAX_PATH];
    return s && MultiByteToWideChar(CP_ACP, 0, s, -1, w, MAX_PATH) && is_save_name(w);
}
static BOOL WINAPI hook_move(LPCSTR a, LPCSTR b) {
    BOOL r = g_next_move(a, b);
    if (name_is_save_a(a) || name_is_save_a(b)) wl_log("savegame: MoveFileA '%s' -> '%s' = %d", a, b, r);
    return r;
}
static BOOL WINAPI hook_copy(LPCSTR a, LPCSTR b, BOOL f) {
    BOOL r = g_next_copy(a, b, f);
    if (name_is_save_a(a) || name_is_save_a(b)) wl_log("savegame: CopyFileA '%s' -> '%s' = %d", a, b, r);
    return r;
}

// Before the game_start event (luagame.c).
void wl_savegame_begin_match(void) {
    uint32_t wt = 0;
    int loaded = world_time(&wt) && wt > 0;
    EnterCriticalSection(&g_cs);
    unsigned char *blk = g_pending;
    size_t n = g_pending_n;
    char name[MAX_PATH];
    lstrcpynA(name, g_pending_name, sizeof name);
    g_pending = NULL; g_pending_n = 0; g_pending_name[0] = 0;
    LeaveCriticalSection(&g_cs);
    if (loaded) {
        if (blk && n >= 16 && rd32(blk + 12) != wt) {
            wl_log("savegame: loaded game at %u ms, but the last read save '%s' was saved at %u ms: its mod state is not used",
                   (unsigned)wt, name, (unsigned)rd32(blk + 12));
            free(blk); blk = NULL; n = 0;
        } else if (blk) wl_log("savegame: loaded game at %u ms: mod state from '%s'", (unsigned)wt, name);
        else wl_log("savegame: loaded game at %u ms: no mod state%s%s", (unsigned)wt, name[0] ? " in " : "", name);
        wl_script_state_begin_match(1, blk, n);
    } else {
        wl_script_state_begin_match(0, NULL, 0);
    }
    free(blk);
}

void wl_savegame_after_start(void) { wl_script_state_after_start(); }

static void *patch_iat(const char *dll, const char *func, void *hook) {
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR *d = (void *)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char *)(base + d->Name), dll) != 0) continue;
        IMAGE_THUNK_DATA *names = (void *)(base + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA *slots = (void *)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (void *)(base + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, func) != 0) continue;
            DWORD old;
            void *orig = (void *)slots->u1.Function;
            VirtualProtect(&slots->u1.Function, 4, PAGE_READWRITE, &old);
            slots->u1.Function = (DWORD)hook;
            VirtualProtect(&slots->u1.Function, 4, old, &old);
            return orig;
        }
    }
    return NULL;
}

// DllMain (main thread), after wl_install_file_hooks: our hooks call files.c's.
void wl_install_savegame(void) {
    InitializeCriticalSection(&g_cs);
    g_main_tid = GetCurrentThreadId();
    g_next_close = (CloseHandle_t)patch_iat("KERNEL32.dll", "CloseHandle", hook_close);
    if (!g_next_close) { wl_log("savegame: no CloseHandle import, mod state is not saved"); return; }
    g_next_a = (CreateFileA_t)patch_iat("KERNEL32.dll", "CreateFileA", hook_create_a);
    g_next_w = (CreateFileW_t)patch_iat("KERNEL32.dll", "CreateFileW", hook_create_w);
    g_next_move = (MoveFileA_t)patch_iat("KERNEL32.dll", "MoveFileA", hook_move);
    g_next_copy = (CopyFileA_t)patch_iat("KERNEL32.dll", "CopyFileA", hook_copy);
    if (!g_next_move) g_next_move = MoveFileA;
    if (!g_next_copy) g_next_copy = CopyFileA;
    if (!g_next_a) g_next_a = CreateFileA;
    if (!g_next_w) g_next_w = CreateFileW;
    wl_log("savegame: file hooks installed (mod state in saved games)");
}
