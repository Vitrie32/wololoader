// uiart: drawing Wololoader's own pictures for in-game screens (see uiart.h).
//
// Fonts: <root>\ui\fonts\*.ttf (Cinzel, EB Garamond; SIL Open Font License, art/fonts),
// loaded once with AddFontResourceEx(FR_PRIVATE), lazily on the first text (never from
// DllMain). Text is drawn by GDI white on black into a DIB with ANTIALIASED_QUALITY and the
// grey level is used as coverage of the wanted colour, so any colour and alpha works.
// Shapes are drawn with 4x4 supersampling. PNGs are written with WIC like iconcache.c.
//
// Game side (addresses as ui_mods.c / FINDINGS "DrawablePanel", "Panel cursor"):
//   0x49f1f0 LoadPng(chain [0xada9f4], &drawable, path), 0x491190 ScaleRect(screen, out, in),
//   0x47a5d0 DrawablePanel ctor (0x134 bytes, game operator new 0x8d47df), drawable vtbl[3]
//   SetFit {1,1,1} = natural size, Panel vtbl[4] set_visible, [panel+0xec] cursor,
//   cursor 3 of the CursorSet [[0xada4b8]]+8 = gauntlet hand.
#define COBJMACROS
#include "uiart.h"
#include "wololoader.h"
#include "json.h"
#include <wincodec.h>
#include <mmsystem.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UA_REV 2   // bump when drawing code changes: old cached pictures are not reused

static float g_scale = 1.0f;

void ua_set_scale(float s) { g_scale = (s > 0.5f && s < 4.0f) ? s : 1.0f; }
float ua_scale(void) { return g_scale; }

// ---------------------------------------------------------------- cache

static unsigned long long fnv64(const char *s, unsigned long long h) {
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
    return h;
}

int ua_cache(const char *key, char *path, size_t cap) {
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s\\cache", g_wl.root);
    CreateDirectoryA(dir, NULL);
    snprintf(dir, sizeof dir, "%s\\cache\\ui", g_wl.root);
    CreateDirectoryA(dir, NULL);
    char salt[48];
    snprintf(salt, sizeof salt, "r%d s%.3f|", UA_REV, g_scale);
    unsigned long long h = fnv64(key, fnv64(salt, 1469598103934665603ULL));
    snprintf(path, cap, "%s\\%016llx.png", dir, h);
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

// ---------------------------------------------------------------- canvas

UaCanvas *ua_new(int w, int h) {
    UaCanvas *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->s = g_scale;
    c->w = (int)(w * c->s + 0.5f);
    c->h = (int)(h * c->s + 0.5f);
    if (c->w < 1) c->w = 1;
    if (c->h < 1) c->h = 1;
    c->px = calloc((size_t)c->w * c->h, 4);
    if (!c->px) { free(c); return NULL; }
    return c;
}

void ua_free(UaCanvas *c) {
    if (!c) return;
    free(c->px);
    free(c);
}

// Source colour with extra coverage cov (0..1) over the pixel (straight alpha).
static void blend(UaCanvas *c, int x, int y, DWORD col, float cov) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || cov <= 0.0f) return;
    float sa = ((col >> 24) & 255) / 255.0f * (cov > 1.0f ? 1.0f : cov);
    if (sa <= 0.0f) return;
    DWORD *p = &c->px[(size_t)y * c->w + x];
    float da = ((*p >> 24) & 255) / 255.0f;
    float oa = sa + da * (1.0f - sa);
    float out[3];
    for (int i = 0; i < 3; i++) {
        int sh = 16 - i * 8;
        float sc = ((col >> sh) & 255), dc = ((*p >> sh) & 255);
        out[i] = oa > 0 ? (sc * sa + dc * da * (1.0f - sa)) / oa : 0;
    }
    *p = ((DWORD)(oa * 255.0f + 0.5f) << 24) | ((DWORD)(out[0] + 0.5f) << 16) |
         ((DWORD)(out[1] + 0.5f) << 8) | (DWORD)(out[2] + 0.5f);
}

static DWORD lerp_col(DWORD a, DWORD b, float t) {
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    DWORD out = 0;
    for (int sh = 0; sh <= 24; sh += 8) {
        float va = (a >> sh) & 255, vb = (b >> sh) & 255;
        out |= (DWORD)(va + (vb - va) * t + 0.5f) << sh;
    }
    return out;
}

typedef int (*Inside_t)(float x, float y, const float *p);   // pixel coordinates

// Coverage of a pixel by a shape, 4x4 samples.
static float coverage(Inside_t in, int x, int y, const float *p) {
    int n = 0;
    for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++)
            n += in(x + (sx + 0.5f) / 4.0f, y + (sy + 0.5f) / 4.0f, p);
    return n / 16.0f;
}

// p = {x0, y0, x1, y1, r}
static int in_rrect(float x, float y, const float *p) {
    if (x < p[0] || y < p[1] || x > p[2] || y > p[3]) return 0;
    float r = p[4];
    float dx = 0, dy = 0;
    if (x < p[0] + r) dx = p[0] + r - x; else if (x > p[2] - r) dx = x - (p[2] - r);
    if (y < p[1] + r) dy = p[1] + r - y; else if (y > p[3] - r) dy = y - (p[3] - r);
    return dx * dx + dy * dy <= r * r;
}

// p = {cx, cy, r}
static int in_circle(float x, float y, const float *p) {
    float dx = x - p[0], dy = y - p[1];
    return dx * dx + dy * dy <= p[2] * p[2];
}

// Heater shield: flat top with small round corners, sides straight to 45 %, then an
// elliptic curve to the point. p = {x0, y0, x1, y1}
static int in_shield(float x, float y, const float *p) {
    if (x < p[0] || y < p[1] || x > p[2] || y > p[3]) return 0;
    float w2 = (p[2] - p[0]) / 2, cx = p[0] + w2, ym = p[1] + (p[3] - p[1]) * 0.45f;
    if (y <= ym) return 1;
    float t = (y - ym) / (p[3] - ym);
    float half = w2 * sqrtf(1.0f - t * t);
    return fabsf(x - cx) <= half;
}

// Fill (gradient) with an inner shape, border = outer minus inner.
static void draw_shape(UaCanvas *c, Inside_t in, const float *outer, const float *inner,
                       float y_top, float y_bot, DWORD top, DWORD bottom, DWORD border, int has_border,
                       int bx0, int by0, int bx1, int by1) {
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > c->w) bx1 = c->w;
    if (by1 > c->h) by1 = c->h;
    for (int y = by0; y < by1; y++) {
        DWORD fill = lerp_col(top, bottom, (y + 0.5f - y_top) / (y_bot - y_top > 1 ? y_bot - y_top : 1));
        for (int x = bx0; x < bx1; x++) {
            float co = coverage(in, x, y, outer);
            if (co <= 0) continue;
            float ci = has_border ? coverage(in, x, y, inner) : co;
            if (ci > 0) blend(c, x, y, fill, ci);
            if (has_border && co - ci > 0) blend(c, x, y, border, co - ci);
        }
    }
}

void ua_round_rect(UaCanvas *c, float x, float y, float w, float h, float r,
                   DWORD top, DWORD bottom, DWORD border, float bw) {
    float s = c->s;
    float o[5] = { x * s, y * s, (x + w) * s, (y + h) * s, r * s };
    float b = bw * s;
    float i[5] = { o[0] + b, o[1] + b, o[2] - b, o[3] - b, r * s - b > 0 ? r * s - b : 0 };
    draw_shape(c, in_rrect, o, i, o[1], o[3], top, bottom, border, bw > 0,
               (int)o[0], (int)o[1], (int)ceilf(o[2]), (int)ceilf(o[3]));
}

void ua_circle(UaCanvas *c, float cx, float cy, float r, DWORD inner_col, DWORD outer_col, DWORD border, float bw) {
    float s = c->s;
    float o[3] = { cx * s, cy * s, r * s };
    float i[3] = { cx * s, cy * s, (r - bw) * s };
    int x0 = (int)(o[0] - o[2]) - 1, y0 = (int)(o[1] - o[2]) - 1;
    int x1 = (int)(o[0] + o[2]) + 2, y1 = (int)(o[1] + o[2]) + 2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    // Radial gradient, light spot up left.
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float co = coverage(in_circle, x, y, o);
            if (co <= 0) continue;
            float ci = bw > 0 ? coverage(in_circle, x, y, i) : co;
            float dx = x + 0.5f - (o[0] - o[2] * 0.3f), dy = y + 0.5f - (o[1] - o[2] * 0.3f);
            DWORD f = lerp_col(inner_col, outer_col, sqrtf(dx * dx + dy * dy) / (o[2] * 1.3f));
            if (ci > 0) blend(c, x, y, f, ci);
            if (bw > 0 && co - ci > 0) blend(c, x, y, border, co - ci);
        }
    }
}

void ua_shield(UaCanvas *c, float x, float y, float w, float h, DWORD top, DWORD bottom, DWORD border, float bw) {
    float s = c->s;
    float o[4] = { x * s, y * s, (x + w) * s, (y + h) * s };
    float b = bw * s;
    float i[4] = { o[0] + b, o[1] + b, o[2] - b, o[3] - b * 1.6f };
    draw_shape(c, in_shield, o, i, o[1], o[3], top, bottom, border, bw > 0,
               (int)o[0], (int)o[1], (int)ceilf(o[2]), (int)ceilf(o[3]));
}

void ua_hline(UaCanvas *c, float x, float y, float w, float th, DWORD color) {
    ua_round_rect(c, x, y, w, th, 0, color, color, 0, 0);
}

// ---------------------------------------------------------------- text

static int g_fonts_loaded;

void ua_fonts_load(void) {
    if (g_fonts_loaded) return;
    g_fonts_loaded = 1;
    char pat[MAX_PATH], path[MAX_PATH];
    snprintf(pat, sizeof pat, "%s\\ui\\fonts\\*.ttf", g_wl.root);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    int n = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            snprintf(path, sizeof path, "%s\\ui\\fonts\\%s", g_wl.root, fd.cFileName);
            n += AddFontResourceExA(path, FR_PRIVATE, 0) > 0;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    wl_log("uiart: %d font file(s) loaded from ui\\fonts", n);
}

static const struct { const wchar_t *face; int weight, italic; } FONTS[UA_FONT_COUNT] = {
    { L"Cinzel", FW_BOLD, 0 },
    { L"EB Garamond", FW_NORMAL, 0 },
    { L"EB Garamond SemiBold", FW_SEMIBOLD, 0 },
    { L"EB Garamond", FW_NORMAL, 1 },
};

static HFONT get_font(int font, int px) {
    static struct { int font, px; HFONT h; } cache[48];
    static int n;
    for (int i = 0; i < n; i++) if (cache[i].font == font && cache[i].px == px) return cache[i].h;
    ua_fonts_load();
    if (font < 0 || font >= UA_FONT_COUNT) font = UA_BODY;
    HFONT h = CreateFontW(-px, 0, 0, 0, FONTS[font].weight, FONTS[font].italic, 0, 0, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_ROMAN,
                          FONTS[font].face);
    if (n < (int)(sizeof cache / sizeof cache[0])) { cache[n].font = font; cache[n].px = px; cache[n].h = h; n++; }
    return h;
}

static wchar_t *widen(const char *utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8 ? utf8 : "", -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (w) MultiByteToWideChar(CP_UTF8, 0, utf8 ? utf8 : "", -1, w, n);
    return w;
}

static UINT dt_flags(int flags) {
    UINT f = DT_NOPREFIX;
    if (flags & UA_CENTER) f |= DT_CENTER;
    if (flags & UA_RIGHT) f |= DT_RIGHT;
    if (flags & UA_WRAP) f |= DT_WORDBREAK;
    else f |= DT_SINGLELINE;
    if ((flags & UA_VCENTER) && !(flags & UA_WRAP)) f |= DT_VCENTER;
    if ((flags & UA_ELLIPSIS) && !(flags & UA_WRAP)) f |= DT_END_ELLIPSIS;
    return f;
}

int ua_text_width(int font, float size, const char *utf8) {
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return 0;
    HGDIOBJ old = SelectObject(dc, get_font(font, (int)(size * g_scale + 0.5f)));
    wchar_t *w = widen(utf8);
    SIZE sz = { 0, 0 };
    if (w) GetTextExtentPoint32W(dc, w, (int)wcslen(w), &sz);
    free(w);
    SelectObject(dc, old);
    DeleteDC(dc);
    return (int)(sz.cx / g_scale + 0.5f);
}

int ua_text(UaCanvas *c, int font, float size, DWORD color, float x, float y, float w, float h,
            int flags, const char *utf8) {
    int pw = (int)(w * c->s + 0.5f), ph = (int)(h * c->s + 0.5f);
    if (pw < 1 || ph < 1) return 0;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (!bmp) { if (dc) DeleteDC(dc); return 0; }
    HGDIOBJ oldb = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)pw * ph * 4);
    HGDIOBJ oldf = SelectObject(dc, get_font(font, (int)(size * c->s + 0.5f)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    wchar_t *wt = widen(utf8);
    RECT r = { 0, 0, pw, ph };
    int used = 0;
    if (wt && (flags & UA_WRAP) && (flags & UA_ELLIPSIS)) {
        // Wrapped text that does not fit: drop words from the end and add an ellipsis.
        size_t len = wcslen(wt);
        for (;;) {
            RECT m = r;
            DrawTextW(dc, wt, -1, &m, dt_flags(flags) | DT_CALCRECT);
            if (m.bottom - m.top <= ph || len < 4) break;
            while (len > 0 && wt[len - 1] == 0x2026) len--;
            while (len > 0 && wt[len - 1] != L' ') len--;
            while (len > 0 && (wt[len - 1] == L' ' || wt[len - 1] == L',' || wt[len - 1] == L'.')) len--;
            wt[len] = 0x2026;
            wt[len + 1] = 0;
        }
    }
    if (wt) {
        RECT m = r;
        DrawTextW(dc, wt, -1, &m, dt_flags(flags) | DT_CALCRECT);
        used = m.bottom - m.top;
        DrawTextW(dc, wt, -1, &r, dt_flags(flags));
        free(wt);
    }
    GdiFlush();
    int ox = (int)(x * c->s + 0.5f), oy = (int)(y * c->s + 0.5f);
    const DWORD *src = bits;
    for (int pass = (flags & UA_SHADOW) ? 0 : 1; pass < 2; pass++) {
        int d = pass == 0 ? (c->s >= 1.5f ? 2 : 1) : 0;
        DWORD col = pass == 0 ? UA_ARGB(200, 0, 0, 0) : color;
        for (int yy = 0; yy < ph; yy++)
            for (int xx = 0; xx < pw; xx++) {
                DWORD v = src[(size_t)yy * pw + xx];
                int a = (int)(v & 255), g = (int)((v >> 8) & 255), rr = (int)((v >> 16) & 255);
                int m = a > g ? a : g;
                if (rr > m) m = rr;
                if (m) blend(c, ox + xx + d, oy + yy + d, col, m / 255.0f);
            }
    }
    SelectObject(dc, oldf);
    SelectObject(dc, oldb);
    DeleteObject(bmp);
    DeleteDC(dc);
    return (int)(used / c->s + 0.5f);
}

// ---------------------------------------------------------------- PNG

int ua_save(UaCanvas *c, const char *path) {
    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int uninit = hr_co == S_OK || hr_co == S_FALSE;
    IWICImagingFactory *f = NULL;
    IWICStream *st = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *fr = NULL;
    int ok = 0;
    wchar_t wpath[MAX_PATH];
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!MultiByteToWideChar(CP_ACP, 0, tmp, -1, wpath, MAX_PATH)) goto done;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&f))) goto done;
    if (FAILED(IWICImagingFactory_CreateStream(f, &st))) goto done;
    if (FAILED(IWICStream_InitializeFromFilename(st, wpath, GENERIC_WRITE))) goto done;
    if (FAILED(IWICImagingFactory_CreateEncoder(f, &GUID_ContainerFormatPng, NULL, &enc))) goto done;
    if (FAILED(IWICBitmapEncoder_Initialize(enc, (IStream *)st, WICBitmapEncoderNoCache))) goto done;
    if (FAILED(IWICBitmapEncoder_CreateNewFrame(enc, &fr, NULL))) goto done;
    if (FAILED(IWICBitmapFrameEncode_Initialize(fr, NULL))) goto done;
    if (FAILED(IWICBitmapFrameEncode_SetSize(fr, (UINT)c->w, (UINT)c->h))) goto done;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(IWICBitmapFrameEncode_SetPixelFormat(fr, &fmt))) goto done;
    if (!IsEqualGUID(&fmt, &GUID_WICPixelFormat32bppBGRA)) goto done;
    if (FAILED(IWICBitmapFrameEncode_WritePixels(fr, (UINT)c->h, (UINT)c->w * 4, (UINT)c->w * c->h * 4, (BYTE *)c->px))) goto done;
    if (FAILED(IWICBitmapFrameEncode_Commit(fr))) goto done;
    if (FAILED(IWICBitmapEncoder_Commit(enc))) goto done;
    ok = 1;
done:
    if (fr) IWICBitmapFrameEncode_Release(fr);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (st) IWICStream_Release(st);
    if (f) IWICImagingFactory_Release(f);
    if (uninit) CoUninitialize();
    if (ok) ok = MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) { DeleteFileA(tmp); wl_log("uiart: could not write %s", path); }
    return ok;
}

// ---------------------------------------------------------------- game panels

#define ADDR_GAME_NEW             0x8d47df
#define ADDR_LOADER_CHAIN         0xada9f4
#define ADDR_LOAD_PNG             0x49f1f0
#define ADDR_SCALE_RECT           0x491190
#define ADDR_DRAWABLE_PANEL_CTOR  0x47a5d0
#define DRAWABLE_PANEL_SIZE       0x134
#define ADDR_CURSOR_SET           0xada4b8
#define CURSOR_HAND               3
#define CURSOR_COUNT              19

typedef void *(__cdecl *GameNew_t)(unsigned size);
typedef void (__thiscall *LoadPng_t)(void *chain, void **out, const char *path);
typedef void (__thiscall *ScaleRect_t)(void *screen, int out[4], const int in[4]);
typedef void *(__thiscall *DrawablePanelCtor_t)(void *mem, void *parent, const int rect[4], void *drawable);
typedef void (__thiscall *DrawableSetFit_t)(void *drawable, const int *mode);
typedef void (__thiscall *PanelSetVisible_t)(void *panel, int visible);

void *ua_panel(void *screen, const char *png, int x, int y, int w, int h, int pix[4]) {
    void *chain = *(void **)ADDR_LOADER_CHAIN;
    if (!screen || !png || !chain || GetFileAttributesA(png) == INVALID_FILE_ATTRIBUTES) return NULL;
    void *d = NULL;
    ((LoadPng_t)ADDR_LOAD_PNG)(chain, &d, png);
    if (!d) return NULL;
    int mode[3] = { 1, 1, 1 };
    ((DrawableSetFit_t)(*(void ***)d)[3])(d, mode);
    int in_rect[4] = { x, y, w, h }, out_rect[4] = { 0, 0, 0, 0 };
    ((ScaleRect_t)ADDR_SCALE_RECT)(screen, out_rect, in_rect);
    void *panel = ((GameNew_t)ADDR_GAME_NEW)(DRAWABLE_PANEL_SIZE);
    if (!panel) return NULL;
    memset(panel, 0, DRAWABLE_PANEL_SIZE);
    ((DrawablePanelCtor_t)ADDR_DRAWABLE_PANEL_CTOR)(panel, screen, out_rect, d);
    if (pix) memcpy(pix, out_rect, sizeof out_rect);
    return panel;
}

void ua_panel_visible(void *panel, int visible) {
    if (panel) ((PanelSetVisible_t)(*(void ***)panel)[4])(panel, visible ? 1 : 0);
}

void ua_hand_cursor(void *panel) {
    void **holder = *(void ***)ADDR_CURSOR_SET;
    if (!panel || !holder || !*holder) return;
    DWORD *set = *holder;
    void **arr = (void **)set[2], **end = (void **)set[3];
    if (!arr || end - arr != CURSOR_COUNT || !arr[CURSOR_HAND]) return;
    BYTE *p = panel;
    if (*(void **)(p + 0xec)) return;
    ((LONG *)arr[CURSOR_HAND])[1]++;
    *(void **)(p + 0xec) = arr[CURSOR_HAND];
}

// ---------------------------------------------------------------- widgets

#define MAX_WIDGETS 160
static struct { int id, r[4], visible, hovered; void *normal, *hover; } g_w[MAX_WIDGETS];
static int g_nw;
// The list belongs to one screen: another screen (or a deleted one) never reads it, so a
// screen shown again without a rebuild cannot touch the panels of a screen that is gone
// (crash 2026-11-28: back from the Mod Hub, the Mods screen's mouse move hit the Hub's
// deleted panels).
static void *g_owner;

void ua_widgets_reset(void *owner) { g_nw = 0; g_owner = owner; }

void ua_widget_add(int id, void *normal, void *hover, const int pix[4]) {
    if (g_nw >= MAX_WIDGETS || id <= 0 || !pix) return;
    g_w[g_nw].id = id;
    memcpy(g_w[g_nw].r, pix, sizeof g_w[g_nw].r);
    g_w[g_nw].visible = 1;
    g_w[g_nw].hovered = 0;
    g_w[g_nw].normal = normal;
    g_w[g_nw].hover = hover;
    ua_panel_visible(hover, 0);
    ua_hand_cursor(normal);
    ua_hand_cursor(hover);
    g_nw++;
}

void ua_widget_show(int id, int visible) {
    for (int i = 0; i < g_nw; i++) {
        if (g_w[i].id != id) continue;
        g_w[i].visible = visible;
        g_w[i].hovered = 0;
        ua_panel_visible(g_w[i].normal, visible);
        ua_panel_visible(g_w[i].hover, 0);
    }
}

int ua_widget_at(void *owner, int px, int py) {
    if (!owner || owner != g_owner) return 0;
    for (int i = g_nw - 1; i >= 0; i--) {
        const int *r = g_w[i].r;
        if (g_w[i].visible && px >= r[0] && py >= r[1] && px < r[0] + r[2] && py < r[1] + r[3]) return g_w[i].id;
    }
    return 0;
}

int ua_widgets_hover(void *owner, int px, int py) {
    static int last_id;
    if (!owner || owner != g_owner) return 0;
    int top = -1;
    for (int i = g_nw - 1; i >= 0 && top < 0; i--) {
        const int *r = g_w[i].r;
        if (g_w[i].visible && px >= r[0] && py >= r[1] && px < r[0] + r[2] && py < r[1] + r[3]) top = i;
    }
    for (int i = 0; i < g_nw; i++) {
        int want = i == top && g_w[i].hover != NULL;
        if (want == g_w[i].hovered) continue;
        g_w[i].hovered = want;
        ua_panel_visible(g_w[i].hover, want);
        ua_panel_visible(g_w[i].normal, !want);
    }
    int id = top >= 0 ? g_w[top].id : 0;
    int entered = id && id != last_id ? id : 0;
    last_id = id;
    return entered;
}

// ---------------------------------------------------------------- sounds

// A short UI sound (16-bit PCM WAV) played with PlaySound from memory, so a new sound cuts
// the last one and nothing waits. Samples are scaled by vol (0..1): the game mixes its own
// sounds at its volume setting, ours are kept below it. Files are read once and kept.
void ua_sound(const char *path, float vol) {
    static struct { char path[MAX_PATH]; BYTE *data; } cache[16];
    static int n;
    if (!path || !path[0]) return;
    BYTE *data = NULL;
    for (int i = 0; i < n; i++) if (!strcmp(cache[i].path, path)) { data = cache[i].data; break; }
    if (!data) {
        size_t len = 0;
        char *raw = wl_read_file(path, &len);
        if (!raw || len < 44 || memcmp(raw, "RIFF", 4) || memcmp(raw + 8, "WAVE", 4)) { free(raw); return; }
        // 16-bit PCM only; scale the "data" chunk in place.
        size_t o = 12;
        int bits = 0;
        while (o + 8 <= len) {
            DWORD sz = *(DWORD *)(raw + o + 4);
            if (!memcmp(raw + o, "fmt ", 4) && sz >= 16) bits = *(WORD *)(raw + o + 8 + 14);
            if (!memcmp(raw + o, "data", 4) && bits == 16) {
                short *smp = (short *)(raw + o + 8);
                size_t cnt = (sz < len - o - 8 ? sz : len - o - 8) / 2;
                for (size_t i = 0; i < cnt; i++) smp[i] = (short)(smp[i] * vol);
            }
            o += 8 + sz + (sz & 1);
        }
        if (n < 16) { lstrcpynA(cache[n].path, path, MAX_PATH); cache[n].data = (BYTE *)raw; n++; }
        data = (BYTE *)raw;
    }
    PlaySoundA((LPCSTR)data, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}
