// Loading window shown while the game starts (replaces the old autobuild splash).
// Own thread with its own message loop: DllMain only starts the thread and never waits for it
// (the thread cannot run before DllMain returns the loader lock, so waiting only delayed startup).
// Look: a small dark card with the Codex fonts (Cinzel title, EB Garamond text; ui\fonts, loaded
// with ua_fonts_load), one status line, a thin animated bar and a footer. Fades in and out.
#include "wololoader.h"
#include "uiart.h"
#include <stdio.h>
#include <string.h>

#define WM_LS_STATUS (WM_USER + 1)   // repaint after a status change
#define WM_LS_CLOSE (WM_USER + 3)    // start the fade out
#define T_SAFETY 1                   // 1 s: safety timeout / close after an error
#define T_ANIM 2                     // ~30 fps: bar animation and fades
#define W 440
#define H 168

static HWND g_ls_hwnd;
static HANDLE g_ls_thread;
static char g_ls_status[128] = "Loading game data...";
static volatile LONG g_ls_closing;
static DWORD g_ls_start_tick, g_ls_menu_tick;
static BOOL g_ls_menu_shown;
static int g_alpha;                  // 0..255 current window alpha
static int g_fading_out;

// The log is no longer shown (it made the window look busy); log.c still calls this.
void wl_loadscreen_add_log(const char *line) { (void)line; }

void wl_loadscreen_status(const char *text) {
    lstrcpynA(g_ls_status, text, sizeof g_ls_status);   // kept even before the window exists
    if (g_ls_hwnd) PostMessageA(g_ls_hwnd, WM_LS_STATUS, 0, 0);
}

static HFONT make_font(const wchar_t *face, int px, int weight, int italic, const wchar_t *fallback) {
    HFONT f = CreateFontW(-px, 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
    // GDI silently substitutes a missing face; check and use the fallback serif instead.
    wchar_t got[LF_FACESIZE] = L"";
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ o = SelectObject(dc, f);
    GetTextFaceW(dc, LF_FACESIZE, got);
    SelectObject(dc, o); DeleteDC(dc);
    if (lstrcmpiW(got, face) != 0 && fallback) {
        DeleteObject(f);
        f = CreateFontW(-px, 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                        CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_ROMAN, fallback);
    }
    return f;
}

static void fill(HDC dc, int x, int y, int w, int h, COLORREF c) {
    RECT r = { x, y, x + w, y + h };
    HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b);
}
static COLORREF mixc(COLORREF a, COLORREF b, int t /*0..255*/) {
    return RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t / 255,
               GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t / 255,
               GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t / 255);
}
static void text_c(HDC dc, HFONT f, const char *s, int y, int h, COLORREF c, int spacing) {
    wchar_t ws[160];
    MultiByteToWideChar(CP_UTF8, 0, s, -1, ws, 160);
    SelectObject(dc, f);
    SetTextColor(dc, c);
    SetTextCharacterExtra(dc, spacing);
    RECT r = { 12, y, W - 12, y + h };
    DrawTextW(dc, ws, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetTextCharacterExtra(dc, 0);
}

static const COLORREF BG_TOP = RGB(31, 25, 18), BG_BOT = RGB(17, 13, 9);
static const COLORREF GOLD = RGB(226, 192, 120), GOLD_DIM = RGB(120, 96, 58), INK = RGB(214, 200, 172);
static const COLORREF MUTED = RGB(138, 120, 92), ERR = RGB(226, 104, 82);

static void paint(HDC out) {
    HDC dc = CreateCompatibleDC(out);                 // double buffer: no flicker while animating
    HBITMAP bm = CreateCompatibleBitmap(out, W, H);
    HGDIOBJ obm = SelectObject(dc, bm);
    for (int y = 0; y < H; y++) fill(dc, 0, y, W, 1, mixc(BG_TOP, BG_BOT, y * 255 / H));

    // frame: 1 px gold edge, and a fine inner line
    HBRUSH nb = GetStockObject(NULL_BRUSH);
    HPEN p1 = CreatePen(PS_SOLID, 1, GOLD_DIM), p2 = CreatePen(PS_SOLID, 1, RGB(64, 52, 34));
    HGDIOBJ op = SelectObject(dc, p1), ob = SelectObject(dc, nb);
    RoundRect(dc, 0, 0, W, H, 12, 12);
    SelectObject(dc, p2);
    RoundRect(dc, 5, 5, W - 5, H - 5, 8, 8);
    SelectObject(dc, op); SelectObject(dc, ob);
    DeleteObject(p1); DeleteObject(p2);
    SetBkMode(dc, TRANSPARENT);

    HFONT f_title = make_font(L"Cinzel", 30, FW_BOLD, 0, L"Georgia");
    HFONT f_status = make_font(L"EB Garamond", 18, FW_NORMAL, 1, L"Georgia");
    HFONT f_foot = make_font(L"EB Garamond", 14, FW_NORMAL, 0, L"Georgia");
    HGDIOBJ of = SelectObject(dc, f_title);

    text_c(dc, f_title, "WOLOLOADER", 24, 40, GOLD, 5);

    // divider: line - diamond - line
    int cx = W / 2, dy = 72;
    fill(dc, cx - 70, dy, 58, 1, GOLD_DIM);
    fill(dc, cx + 12, dy, 58, 1, GOLD_DIM);
    POINT d[4] = { { cx, dy - 4 }, { cx + 4, dy }, { cx, dy + 4 }, { cx - 4, dy } };
    HBRUSH gb = CreateSolidBrush(GOLD); HPEN gp = CreatePen(PS_SOLID, 1, GOLD);
    op = SelectObject(dc, gp); ob = SelectObject(dc, gb);
    Polygon(dc, d, 4);
    SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(gb); DeleteObject(gp);

    int err = g_wl_build_error[0] != 0;
    text_c(dc, f_status, err ? g_wl_build_error : g_ls_status, 86, 26, err ? ERR : INK, 0);

    // thin bar: track + a soft gold segment gliding left to right (indeterminate; the dat build
    // reports no percentage). On an error the bar stops and turns red.
    int bx = cx - 130, bw = 260, by = 122;
    fill(dc, bx, by, bw, 2, RGB(52, 42, 28));
    if (err) fill(dc, bx, by, bw, 2, mixc(ERR, BG_BOT, 90));
    else {
        DWORD t = GetTickCount() - g_ls_start_tick;
        int seg = 70, pos = (int)(t % 1600) * (bw + seg) / 1600 - seg;
        for (int i = 0; i < seg; i++) {
            int x = pos + i;
            if (x < 0 || x >= bw) continue;
            int s = i < seg / 2 ? i * 510 / seg : (seg - i) * 510 / seg;   // 0..255 triangle
            fill(dc, bx + x, by, 1, 2, mixc(RGB(52, 42, 28), GOLD, s));
        }
    }

    char foot[96];
    if (err) snprintf(foot, sizeof foot, "v%s  \xC2\xB7  starting with the original game data", WOLOLOADER_VERSION);
    else if (g_wl_vanilla) snprintf(foot, sizeof foot, "v%s  \xC2\xB7  Vanilla Mode", WOLOLOADER_VERSION);
    else snprintf(foot, sizeof foot, "v%s  \xC2\xB7  %d mod%s", WOLOLOADER_VERSION, g_wl.mod_count, g_wl.mod_count == 1 ? "" : "s");
    text_c(dc, f_foot, foot, 136, 20, MUTED, 1);

    SelectObject(dc, of);
    DeleteObject(f_title); DeleteObject(f_status); DeleteObject(f_foot);
    BitBlt(out, 0, 0, W, H, dc, 0, 0, SRCCOPY);
    SelectObject(dc, obm); DeleteObject(bm); DeleteDC(dc);
}

static LRESULT CALLBACK loadscreen_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_LS_STATUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LS_CLOSE:
        g_fading_out = 1;
        return 0;
    case WM_TIMER:
        if (w == T_SAFETY) {
            // safety timeout (60 s), or close 5 s after the menu appeared when there was an error
            DWORD elapsed = GetTickCount() - g_ls_start_tick;
            if (elapsed > 60000 || (g_ls_menu_shown && GetTickCount() - g_ls_menu_tick > 5000)) g_fading_out = 1;
        } else if (w == T_ANIM) {
            int a = g_alpha + (g_fading_out ? -40 : 24);
            g_alpha = a < 0 ? 0 : a > 255 ? 255 : a;
            SetLayeredWindowAttributes(h, 0, (BYTE)g_alpha, LWA_ALPHA);
            if (g_fading_out && g_alpha == 0) { DestroyWindow(h); return 0; }
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static DWORD WINAPI loadscreen_thread(LPVOID arg) {
    (void)arg;
    ua_fonts_load();   // Cinzel / EB Garamond from <root>\ui\fonts (FR_PRIVATE, whole process)
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = loadscreen_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "WololoaderLoadScreen";
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    RegisterClassA(&wc);

    if (g_ls_closing) return 0;   // the menu was already up before this thread got to run
    int x = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
    HWND hw = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                              wc.lpszClassName, "Wololoader", WS_POPUP,
                              x, y, W, H, NULL, NULL, wc.hInstance, NULL);
    if (!hw) return 0;
    SetWindowRgn(hw, CreateRoundRectRgn(0, 0, W + 1, H + 1, 12, 12), FALSE);
    SetLayeredWindowAttributes(hw, 0, 0, LWA_ALPHA);
    ShowWindow(hw, SW_SHOWNOACTIVATE);
    SetTimer(hw, T_SAFETY, 1000, NULL);
    SetTimer(hw, T_ANIM, 33, NULL);
    g_ls_hwnd = hw;
    if (g_ls_closing) g_fading_out = 1;   // close raced with window creation

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    g_ls_hwnd = NULL;
    return 0;
}

void wl_install_loadscreen(void) {
    g_ls_start_tick = GetTickCount();
    // Called from DllMain: start the thread and return at once (see the note at the top).
    g_ls_thread = CreateThread(NULL, 0, loadscreen_thread, NULL, 0, NULL);
}

void wl_loadscreen_close(void) {
    if (InterlockedExchange(&g_ls_closing, 1)) return;
    g_ls_menu_shown = TRUE;
    g_ls_menu_tick = GetTickCount();
    // On a build error the window stays 5 s more (safety timer); otherwise fade out now.
    // Not waited for: the fade runs on the window's own thread while the menu comes up.
    if (!g_wl_build_error[0] && g_ls_hwnd) PostMessageA(g_ls_hwnd, WM_LS_CLOSE, 0, 0);
}
