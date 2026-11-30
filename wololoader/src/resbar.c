// Top resource bar HUD overlay and "Show all" panel for custom resources.
// Driven by uikit.c's GameScreen::paint hook (0x6c2e40) and WNDPROC subclass so
// it shares the screen HDC, popup visibility checks, and coordinate scaling without
// using the 256-slot Lua UI element pool.
//
// Verified addresses / offsets (AoK HD.exe 5.8, re-verified via objdump):
// - [screen + 0xb0c] = TRIBE_Panel_Inven* (panel rect: +0xb8 x, +0xbc y, +0xc0 w, +0xc4 h;
//   font wrapper ptr at +0x15c, HFONT at [wrapper + 8], verified 0x712ee4).
// - [screen + 0xb10] = TRIBE_Panel_Object* (verified in GameScreen::ctor at 0x6b4651:
//   89 87 10 0b 00 00, right after pushing "Panel_Object" 0x9d54f0):
//   +0x1c visible, +0xb8/+0xbc/+0xc0/+0xc4 rect, +0xbd4 drawn item count (reset to 0 at
//   0x713f90, incremented per draw_item at 0x716bf1), +0xbf0 WorldPlayer* ([plr+0x254]
//   selection count, skip if >1 at 0x713fe4), +0xbf4 selected RGE_Static_Object* (0x713fd0),
//   +0xc04 mode byte (skip if ==2 at 0x713fbb).
//   Object: +0x0c master*, +0x10 owner*, +0x24 removed, +0x4c state (<7 alive), +0x48 float
//   attribute_amount_held (0x715154 / 0x715a2b, rounded via +0.5f from 0x9afd68), +0x50 int16
//   attribute_type_held (0x7150bc / 0x71592e). Master: +0x10 id, +0x16 class_, +0x97
//   command_attribute (1=deposit, 3/4/5/6/7/9/12=unit), +0xa4 garrison flags.
//   draw_item (0x7167c0): row r (0..3) icon at (x+15, y+72+r*20), text at (x+57, y+74+r*20),
//   font = (*(void***)0xada2a8)[6]->+8 (0x716b03..0x716b4b, 0x472020), black text (0xada500).
// - [screen + 0xc6c] = center Age badge panel* (+0xb8 x).
// - [screen + 0xd58] = GameScreen full-redraw flag (checked at 0x6c2ee9: cmp [edi+0xd58], 0;
//   setting to 1 forces GameScreen::draw on the next paint to clear closed panels/tooltips).
// - Local player resources: world = [[0xaf2c58]+0xc8], local pid = [world+0x174],
//   player = *([world+0x184] + pid*8), count = [player+0x38], float* = [player+0x3c].
#define COBJMACROS
#include "wololoader.h"
#include <windows.h>
#include <wincodec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RDP(p, o) (*(void **)((char *)(p) + (o)))
#define RD32(p, o) (*(DWORD *)((char *)(p) + (o)))

// One custom resource box = one vanilla box. TRIBE_Panel_Inven draws frame 6 of game_b<civ>.slp
// (392x25, hotspot (-2,-1) read from the SLP frame header, so frame x 0 lands on screen
// inv_x + 2). Measured on the decoded frame and on in-game screenshots (2026-11-29, 1366x768):
// - box k (0..4) is a black interior after a 9 px bevel separator; the separators are at frame
//   x = 77k-3 .. 77k+5 (k = 1..4; screen 76, 153, 230, 307 when inv_x = 0), pitch 77;
// - the interiors are 68 px (77 - 9), except the population box: frame 314..386 (73 px);
// - the right end cap is frame 387..391 (5 px), then the decorative top bar starts;
// - rows: bevel inv_y+0..3, black interior inv_y+4..20, bevel inv_y+21..25.
// Our boxes continue the vanilla bar: [separator + 68 px interior] per resource, drawn over the
// vanilla end cap, which is moved after the last box. Every piece is copied from places the game
// never writes text into (separator 4 between stone and population, the end cap, one interior
// column for the bevel rows), so no number fragments are copied along (the 0.7.4 boxes copied the
// stone box with a 2 px offset and dragged slices of the neighbouring digits and pictures along).
#define INV_ART_DX   2      // -hotspot_x of game_b*.slp frame 6
#define SLOT_W       77     // pitch of the vanilla boxes
#define SEP_W        9      // bevel between two boxes
#define SEP_SRC_FX   305    // frame x of the separator before the population box (77*4 - 3)
#define END_FX       387    // frame x of the right end cap (first pixel after the pop interior)
#define END_W        5
#define BAND_SRC_FX  300    // a stone interior column: its bevel rows 0..3 and 21..25 are clean
#define BAR_H        26
#define BOX_IN_TOP   4
#define BOX_IN_BOT   21     // exclusive
#define ICON_SZ      17
#define BTN_IN_W     34     // interior of the "+N" box (same art as a resource box, narrower)
#define PANEL_W      286
#define PANEL_HDR_H  28
#define PANEL_ROW_H  24
#define PANEL_MAX_ROWS 12


// Icon cache. The PNG is kept as premultiplied BGRA; each drawn size gets its own box-filtered
// copy (sharper than StretchBlt/AlphaBlend nearest sampling at 17 px from 32 px art).
// Drawing blends by hand (blend_icon): the game's surface treats byte 3 = 0xff as transparent
// (uikit.c blend_image, 2026-11-28), and AlphaBlend leaves 0xff on opaque pixels, so before
// 0.7.5 the top bar icons showed only their semi-transparent edges (Clash of Empires flag as a
// red outline, the tent as a few dots).
#define ICON_SIZES 3
typedef struct {
    char path[MAX_PATH];
    BYTE *px;               // premultiplied BGRA, w*h*4
    int w, h;
    int failed;
    struct { int sz; DWORD *px; } scaled[ICON_SIZES];
} ResIcon;

static ResIcon *g_icons;
static int g_nicons, g_icon_cap;

static RECT g_strip_rect;
static void *g_strip_screen;

// Clean-background backing store for the bottom-left TRIBE_Panel_Object custom gather row
// so changing amounts or villager drop-offs never ghost on frames where the panel is not redrawn.
static HDC g_up_bg_dc;
static HBITMAP g_up_bg_bmp;
static int g_up_bg_w, g_up_bg_h;
static RECT g_up_rect;
static void *g_up_screen;
static void *g_up_obj;
static int g_up_row;
static int g_up_drawn;

static void *g_last_screen;
static int g_panel_open;
static int g_scroll;
static int g_hover_slot = -1;       // index into displayed inline slots, or -1
static int g_prev_hover_slot = -1;
static int g_hover_btn;
static int g_hover_close;

// Layout captured on paint for hit-testing in WNDPROC
typedef struct {
    RECT r;
    int res_idx;
} InlineSlot;

static InlineSlot g_slots[64];
static int g_nslots;
static int g_has_btn;
static RECT g_btn_rect;
static RECT g_panel_rect;
static RECT g_close_rect;
static int g_total_rows;
static int g_vis_rows;

static HFONT fallback_font(int size, int bold) {
    static struct { int size, bold; HFONT f; } cache[8];
    static int n;
    for (int i = 0; i < n; i++)
        if (cache[i].size == size && cache[i].bold == bold) return cache[i].f;
    HFONT f = CreateFontA(-size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                          DEFAULT_PITCH, "Arial");
    if (n < 8) { cache[n].size = size; cache[n].bold = bold; cache[n].f = f; n++; }
    return f;
}

static void trigger_screen_redraw(void) {
    if (g_last_screen) {
        *(int *)((char *)g_last_screen + 0xd58) = 1;
    }
}

static ResIcon *load_res_icon(const char *path) {
    if (!path || !path[0]) return NULL;
    for (int i = 0; i < g_nicons; i++) {
        if (strcmp(g_icons[i].path, path) == 0) {
            return g_icons[i].failed ? NULL : &g_icons[i];
        }
    }
    if (g_nicons >= g_icon_cap) {
        int ncap = g_icon_cap ? g_icon_cap * 2 : 32;
        ResIcon *ni = (ResIcon *)realloc(g_icons, (size_t)ncap * sizeof(*ni));
        if (!ni) return NULL;
        g_icons = ni;
        g_icon_cap = ncap;
    }
    ResIcon *ic = &g_icons[g_nicons++];
    memset(ic, 0, sizeof(*ic));
    lstrcpynA(ic->path, path, sizeof ic->path);
    ic->failed = 1;

    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BOOL need_uninit = (hr_co == S_OK || hr_co == S_FALSE);
    if (FAILED(hr_co) && hr_co != RPC_E_CHANGED_MODE) return NULL;

    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    BYTE *px = NULL;
    UINT w = 0, h = 0;

    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWICImagingFactory, (void **)&factory);
    if (FAILED(hr)) goto done;

    wchar_t wpath[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, path, -1, wpath, MAX_PATH)) goto done;

    hr = IWICImagingFactory_CreateDecoderFromFilename(factory, wpath, NULL, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) goto done;
    hr = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    if (FAILED(hr)) goto done;
    hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (FAILED(hr) || w == 0 || h == 0 || w > 512 || h > 512) goto done;
    hr = IWICImagingFactory_CreateFormatConverter(factory, &conv);
    if (FAILED(hr)) goto done;
    hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)frame,
                                        &GUID_WICPixelFormat32bppBGRA,
                                        WICBitmapDitherTypeNone, NULL, 0.0,
                                        WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) goto done;

    UINT stride = w * 4, bytes = stride * h;
    px = (BYTE *)malloc(bytes);
    if (!px) goto done;
    hr = IWICFormatConverter_CopyPixels(conv, NULL, stride, bytes, px);
    if (FAILED(hr)) { free(px); px = NULL; goto done; }

    for (UINT i = 0; i < bytes; i += 4) {
        BYTE a = px[i + 3];
        if (a != 255) {
            px[i + 0] = (BYTE)((px[i + 0] * a) / 255);
            px[i + 1] = (BYTE)((px[i + 1] * a) / 255);
            px[i + 2] = (BYTE)((px[i + 2] * a) / 255);
        }
    }

    ic->px = px;
    ic->w = (int)w;
    ic->h = (int)h;

done:
    if (conv) IWICFormatConverter_Release(conv);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (factory) IWICImagingFactory_Release(factory);
    if (need_uninit) CoUninitialize();

    if (!ic->px) return NULL;
    ic->failed = 0;
    return ic;
}

// sz x sz premultiplied BGRA copy of the icon, area-averaged from the original pixels.
static const DWORD *icon_at_size(ResIcon *ic, int sz) {
    if (sz <= 0 || sz > 256) return NULL;
    int slot = -1;
    for (int i = 0; i < ICON_SIZES; i++) {
        if (ic->scaled[i].px && ic->scaled[i].sz == sz) return ic->scaled[i].px;
        if (slot < 0 && !ic->scaled[i].px) slot = i;
    }
    if (slot < 0) {                       // all used: replace the first
        free(ic->scaled[0].px);
        ic->scaled[0].px = NULL;
        slot = 0;
    }
    BYTE *dst = (BYTE *)malloc((size_t)sz * sz * 4);
    if (!dst) return NULL;
    // Box filter: target pixel t covers source [t*w/sz, (t+1)*w/sz); everything is counted in
    // 1/sz source pixels so the partial overlaps stay exact integers.
    for (int ty = 0; ty < sz; ty++) {
        int sy0 = ty * ic->h, sy1 = (ty + 1) * ic->h;
        for (int tx = 0; tx < sz; tx++) {
            int sx0 = tx * ic->w, sx1 = (tx + 1) * ic->w;
            unsigned acc[4] = { 0, 0, 0, 0 };
            unsigned wsum = 0;
            for (int y = sy0 / sz; y < ic->h && y * sz < sy1; y++) {
                int oy = (sy1 < (y + 1) * sz ? sy1 : (y + 1) * sz) - (sy0 > y * sz ? sy0 : y * sz);
                if (oy <= 0) continue;
                for (int x = sx0 / sz; x < ic->w && x * sz < sx1; x++) {
                    int ox = (sx1 < (x + 1) * sz ? sx1 : (x + 1) * sz) - (sx0 > x * sz ? sx0 : x * sz);
                    if (ox <= 0) continue;
                    unsigned wgt = (unsigned)(ox * oy);
                    const BYTE *sp = ic->px + ((size_t)y * ic->w + x) * 4;
                    for (int c = 0; c < 4; c++) acc[c] += sp[c] * wgt;
                    wsum += wgt;
                }
            }
            BYTE *dp = dst + ((size_t)ty * sz + tx) * 4;
            for (int c = 0; c < 4; c++) dp[c] = (BYTE)(wsum ? (acc[c] + wsum / 2) / wsum : 0);
        }
    }
    ic->scaled[slot].sz = sz;
    ic->scaled[slot].px = (DWORD *)dst;
    return ic->scaled[slot].px;
}

// Blend a premultiplied sz x sz icon onto the game DC: read the pixels under it into a 32-bit
// DIB, add the icon, write back with byte 3 = 0 (opaque on this surface, like GDI output).
static int blend_icon(HDC dc, const DWORD *src, int x, int y, int sz) {
    static HDC mdc;
    static HBITMAP mbmp;
    static DWORD *mpx;
    static int msz;
    if (sz > msz || !mdc) {
        if (mdc)  { DeleteDC(mdc); mdc = NULL; }
        if (mbmp) { DeleteObject(mbmp); mbmp = NULL; }
        msz = 0;
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = sz;
        bi.bmiHeader.biHeight = -sz;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void *bits = NULL;
        mdc = CreateCompatibleDC(dc);
        mbmp = mdc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
        if (!mbmp || !bits) {
            if (mdc) { DeleteDC(mdc); mdc = NULL; }
            if (mbmp) { DeleteObject(mbmp); mbmp = NULL; }
            return 0;
        }
        SelectObject(mdc, mbmp);
        mpx = (DWORD *)bits;
        msz = sz;
    }
    GdiFlush();
    BitBlt(mdc, 0, 0, sz, sz, dc, x, y, SRCCOPY);
    GdiFlush();
    for (int yy = 0; yy < sz; yy++) {
        const DWORD *sr = src + (size_t)yy * sz;
        DWORD *dr = mpx + (size_t)yy * msz;
        for (int xx = 0; xx < sz; xx++) {
            DWORD sp = sr[xx];
            unsigned a = sp >> 24;
            DWORD dp = dr[xx] & 0xffffff;
            if (a) {
                unsigned ia = 255 - a, out = 0;
                for (int sh8 = 0; sh8 < 24; sh8 += 8) {
                    unsigned v = ((sp >> sh8) & 255) + (((dp >> sh8) & 255) * ia + 127) / 255;
                    out |= (v > 255 ? 255 : v) << sh8;
                }
                dp = out;
            }
            dr[xx] = dp;   // byte 3 = 0
        }
    }
    BitBlt(dc, x, y, sz, sz, mdc, 0, 0, SRCCOPY);
    return 1;
}

static void draw_icon(HDC dc, const char *path, int x, int y, int sz) {
    ResIcon *ic = load_res_icon(path);
    const DWORD *px = ic ? icon_at_size(ic, sz) : NULL;
    if (px && blend_icon(dc, px, x, y, sz)) return;
    // Fallback icon when PNG is missing: small golden diamond emblem
    POINT pts[4] = {
        { x + sz / 2, y + 1 },
        { x + sz - 1, y + sz / 2 },
        { x + sz / 2, y + sz - 1 },
        { x + 1,      y + sz / 2 }
    };
    HBRUSH br = CreateSolidBrush(RGB(224, 184, 72));
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(90, 64, 18));
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    Polygon(dc, pts, 4);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void draw_shadow_text(HDC dc, const char *txt, const RECT *r, UINT fmt, COLORREF fg) {
    // Matches TRIBE_Panel_Inven::draw_item (0x713150): 1px black shadow at (-1, +1)
    RECT sh = *r;
    OffsetRect(&sh, -1, 1);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextA(dc, txt, -1, &sh, fmt);
    SetTextColor(dc, fg);
    RECT fg_r = *r;
    DrawTextA(dc, txt, -1, &fg_r, fmt);
}

// The top bar boxes are composed off screen and only re-composed when something shown changes
// (values, which resources, hover/open state of the "+N" box, geometry, font). Every other frame
// is one BitBlt of the finished image. Before (0.7.5 first version) every paint rebuilt each box
// on the game DC (BitBlt/StretchBlt from the live bar, FillRect, a read-back + hand blend per
// icon, 2 DrawText per number): about 17% of the main thread on a Giant map in the hidden game.
//
// g_art: what we copy from, read from the screen once per screen/geometry (the only read-backs):
//   columns [0, cap_w)            clean bar from x0 on (vanilla end cap + decorative bar)
//   columns [cap_w, cap_w+SEP_W)  the separator before the population box
//   column  cap_w+SEP_W           one stone-interior column (its bevel rows are clean)
// A later, wider request is only re-captured when nothing of ours is on screen (a fresh copy
// would otherwise contain our own boxes and the end cap would be lost).
typedef struct {
    HDC dc;
    HBITMAP bmp;
    DWORD *px;
    int w, h;
} Dib;

static Dib g_art, g_bar;
static int g_cap_w;              // columns of clean bar in g_art
static int g_strip_drawn_w;      // columns of the bar image on screen after the last paint
static int g_bar_valid;

static void dib_free(Dib *d) {
    if (d->dc) DeleteDC(d->dc);
    if (d->bmp) DeleteObject(d->bmp);
    memset(d, 0, sizeof *d);
}

static int dib_make(Dib *d, HDC ref, int w, int h) {
    dib_free(d);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    d->dc = CreateCompatibleDC(ref);
    d->bmp = d->dc ? CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (!d->bmp || !bits) { dib_free(d); return 0; }
    SelectObject(d->dc, d->bmp);
    d->px = (DWORD *)bits;
    d->w = w;
    d->h = h;
    return 1;
}

// Returns 1 when g_art holds the clean bar for r (x0..x1+END_W at inv_y), sep_x/band_x = screen x
// of the separator and band column to copy.
static int art_ready(HDC dc, void *screen, const RECT *r, int sep_x, int band_x) {
    int w = r->right - r->left;
    if (w <= 0 || w > 4096) return 0;
    int same = g_strip_screen == screen && g_art.px && g_strip_rect.left == r->left &&
               g_strip_rect.top == r->top;
    if (same && (w <= g_cap_w || g_strip_drawn_w > 0)) return 1;
    if (!dib_make(&g_art, dc, w + SEP_W + 1, BAR_H)) { g_strip_screen = NULL; return 0; }
    GdiFlush();
    BitBlt(g_art.dc, 0, 0, w, BAR_H, dc, r->left, r->top, SRCCOPY);
    BitBlt(g_art.dc, w, 0, SEP_W, BAR_H, dc, sep_x, r->top, SRCCOPY);
    BitBlt(g_art.dc, w + SEP_W, 0, 1, BAR_H, dc, band_x, r->top, SRCCOPY);
    GdiFlush();
    g_cap_w = w;
    g_strip_rect = *r;
    g_strip_screen = screen;
    g_strip_drawn_w = 0;
    g_bar_valid = 0;
    return 1;
}

// Hand blend of a premultiplied icon into a DIB (see blend_icon for why not AlphaBlend).
static void blend_into(Dib *d, const DWORD *src, int x, int y, int sz) {
    for (int yy = 0; yy < sz; yy++) {
        int dy = y + yy;
        if (dy < 0 || dy >= d->h) continue;
        const DWORD *sr = src + (size_t)yy * sz;
        DWORD *dr = d->px + (size_t)dy * d->w;
        for (int xx = 0; xx < sz; xx++) {
            int dx = x + xx;
            if (dx < 0 || dx >= d->w) continue;
            DWORD sp = sr[xx];
            unsigned a = sp >> 24;
            if (!a) continue;
            DWORD dp = dr[dx];
            unsigned ia = 255 - a, out = 0;
            for (int sh8 = 0; sh8 < 24; sh8 += 8) {
                unsigned v = ((sp >> sh8) & 255) + (((dp >> sh8) & 255) * ia + 127) / 255;
                out |= (v > 255 ? 255 : v) << sh8;
            }
            dr[dx] = out;
        }
    }
}

// One box at bar x bx: separator, bevel rows from the band column, black interior.
static void compose_box(int bx, int in_w) {
    int cw = g_cap_w;
    for (int y = 0; y < BAR_H; y++) {
        DWORD *dr = g_bar.px + (size_t)y * g_bar.w;
        const DWORD *ar = g_art.px + (size_t)y * g_art.w;
        for (int k = 0; k < SEP_W && bx + k < g_bar.w; k++) dr[bx + k] = ar[cw + k];
        DWORD fill = (y >= BOX_IN_TOP && y < BOX_IN_BOT) ? 0 : ar[cw + SEP_W];
        for (int k = 0; k < in_w && bx + SEP_W + k < g_bar.w; k++) dr[bx + SEP_W + k] = fill;
    }
}

static int local_res_value(int res_id, float *out) {
    DWORD game = *(DWORD *)0xaf2c58;
    void *world = game ? RDP((void *)game, 0xc8) : NULL;
    if (!world) return 0;
    int pid = (int)RD32(world, 0x174);
    char *tab = (char *)RDP(world, 0x184), *end = (char *)RDP(world, 0x188);
    int n = (tab && end > tab) ? (int)((end - tab) / 8) : 0;
    if (pid < 0 || pid >= n) return 0;
    void *p = *(void **)(tab + pid * 8);
    if (!p) return 0;
    int cnt = (int)RD32(p, 0x38);
    float *arr = (float *)RDP(p, 0x3c);
    if (!arr || res_id < 0 || res_id >= cnt) return 0;
    *out = arr[res_id];
    return 1;
}

void wl_resbar_reset(void) {
    g_panel_open = 0;
    g_scroll = 0;
    g_hover_slot = -1;
    g_prev_hover_slot = -1;
    g_hover_btn = 0;
    g_hover_close = 0;
    g_strip_screen = NULL;
    g_strip_drawn_w = 0;
    g_bar_valid = 0;     // icons may have changed (hot reload)
    g_up_drawn = 0;
    g_up_screen = NULL;
    g_up_obj = NULL;
    for (int i = 0; i < g_nicons; i++) {
        for (int k = 0; k < ICON_SIZES; k++) free(g_icons[i].scaled[k].px);
        free(g_icons[i].px);
    }
    g_nicons = 0;
}

int wl_resbar_active(void) {
    int n = 0, gn = 0;
    wl_resources_list(&n);
    wl_gather_list(&gn);
    return n > 0 || gn > 0;
}

// Bottom-left unit panel (TRIBE_Panel_Object at [screen+0xb10]): vanilla TRIBE_Panel_Object::draw
// (0x713f00) bails out on attribute_type_held (+0x50) > 0x38 (deposit, 0x7150c5) or > 0x39
// (villager, 0x715932). We draw the missing resource icon and amount at the exact row
// r = [panel+0xbd4] (0..3) and coordinates of draw_item (0x7167c0): icon (x+15, y+72+r*20),
// text (x+57, y+74+r*20) in font 6 ([*(void***)0xada2a8][6]->+8), black on parchment.
static void paint_unit_panel(void *screen, HDC dc, const RECT *scr) {
    int gcount = 0;
    wl_gather_list(&gcount);
    if (gcount <= 0) return;

    void *panel = RDP(screen, 0xb10);
    if (!panel || RD32(panel, 0x1c) == 0) {
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }

    unsigned char mode = *(unsigned char *)((char *)panel + 0xc04);
    void *obj = RDP(panel, 0xbf4);
    void *plr = RDP(panel, 0xbf0);
    int sel_cnt = plr ? (int)RD32(plr, 0x254) : 0;
    if (mode == 2 || !obj || !plr || sel_cnt > 1) {
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }

    // Alive/valid check matching gameapi.c: state < 7 and removed flag == 0.
    if (*(unsigned char *)((char *)obj + 0x4c) >= 7 || RD32(obj, 0x24) != 0) {
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }
    void *master = RDP(obj, 0x0c);
    if (!master) {
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }

    unsigned char cmd_attr = *(unsigned char *)((char *)master + 0x97);
    short cls = *(short *)((char *)master + 0x16);
    short master_id = *(short *)((char *)master + 0x10);
    short rid = *(short *)((char *)obj + 0x50);
    float amt = *(float *)((char *)obj + 0x48);
    int shown = (int)(amt + 0.5f);  // matches 0x71515b / 0x715909 / 0x715a32 (+0.5f @ 0x9afd68)

    const WlGatherDef *gd = NULL;
    int should_draw = 0;
    if (cmd_attr == 1 && cls != 0x28) {
        // Gaia resource deposit (0x714ca0..0x7150bc)
        if (rid >= WL_CUSTOM_RES_FIRST) gd = wl_gather_by_resource(rid);
        if (!gd) gd = wl_gather_by_deposit(master_id);
        if (gd) {
            if (shown < 0) shown = 0;
            should_draw = 1;
        }
    } else if (cmd_attr == 3 || cmd_attr == 4 || cmd_attr == 5 || cmd_attr == 6 ||
               cmd_attr == 7 || cmd_attr == 9 || cmd_attr == 12) {
        // Owned unit/villager carrying a custom gather resource (0x714c61..0x715935).
        // Vanilla only shows carried amount for local player's units without garrison display
        // ([obj+0x10] == [panel+0xbf0] @ 0x715786, ([master+0xa4] & 1) == 0 @ 0x715795, shown > 0 @ 0x715911).
        if (RDP(obj, 0x10) == plr && ((*(unsigned char *)((char *)master + 0xa4)) & 1) == 0 &&
            rid >= WL_CUSTOM_RES_FIRST && shown > 0) {
            gd = wl_gather_by_resource(rid);
            if (gd) should_draw = 1;
        }
    }

    int r = (int)RD32(panel, 0xbd4);
    if (r < 0 || r > 3) should_draw = 0;

    if (!should_draw) {
        // If the same object was showing our row last frame (e.g. villager just deposited its
        // load so shown dropped to 0), restore the clean parchment behind our row so nothing ghosts.
        if (g_up_drawn && g_up_screen == screen && g_up_obj == obj && g_up_bg_dc && g_up_bg_bmp) {
            int rw = g_up_rect.right - g_up_rect.left;
            int rh = g_up_rect.bottom - g_up_rect.top;
            if (rw > 0 && rh > 0) {
                BitBlt(dc, g_up_rect.left, g_up_rect.top, rw, rh, g_up_bg_dc, 0, 0, SRCCOPY);
            }
        }
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }

    const WlResourceDef *res = wl_resource_by_id(gd->resource_id);
    if (!res) {
        g_up_drawn = 0;
        g_up_obj = NULL;
        return;
    }

    int px = (int)RD32(panel, 0xb8);
    int py = (int)RD32(panel, 0xbc);
    int pw = (int)RD32(panel, 0xc0);
    int icon_x = px + 15;             // verified 0x716848: lea eax, [esi+0xf]
    int icon_y = py + 72 + r * 20;    // verified 0x71683b..0x716844: y + (r*5 + 18)*4
    int text_x = px + 57;             // verified 0x716b89: add ecx, 0x39
    int text_y = py + 74 + r * 20;    // verified 0x716b92..0x716b9c: y + r*20 + 0x4a

    int row_right = px + (pw > 160 ? 160 : (pw > 70 ? pw - 2 : 160));
    RECT row_r = { px + 14, icon_y - 1, row_right, icon_y + 20 };
    if (row_r.left < scr->left) row_r.left = scr->left;
    if (row_r.top < scr->top) row_r.top = scr->top;
    if (row_r.right > scr->right) row_r.right = scr->right;
    if (row_r.bottom > scr->bottom) row_r.bottom = scr->bottom;
    int rw = row_r.right - row_r.left;
    int rh = row_r.bottom - row_r.top;
    if (rw <= 0 || rh <= 0 || rw > 512 || rh > 64) return;

    if (g_up_drawn && g_up_screen == screen && g_up_obj == obj && g_up_row == r &&
        EqualRect(&g_up_rect, &row_r) && g_up_bg_dc && g_up_bg_bmp) {
        BitBlt(dc, row_r.left, row_r.top, rw, rh, g_up_bg_dc, 0, 0, SRCCOPY);
    } else {
        if (!g_up_bg_dc || !g_up_bg_bmp || rw > g_up_bg_w || rh > g_up_bg_h) {
            if (g_up_bg_dc)  { DeleteDC(g_up_bg_dc); g_up_bg_dc = NULL; }
            if (g_up_bg_bmp) { DeleteObject(g_up_bg_bmp); g_up_bg_bmp = NULL; }
            g_up_bg_dc = CreateCompatibleDC(dc);
            g_up_bg_bmp = g_up_bg_dc ? CreateCompatibleBitmap(dc, rw, rh) : NULL;
            if (g_up_bg_bmp) {
                SelectObject(g_up_bg_dc, g_up_bg_bmp);
                g_up_bg_w = rw;
                g_up_bg_h = rh;
            } else {
                if (g_up_bg_dc) { DeleteDC(g_up_bg_dc); g_up_bg_dc = NULL; }
                g_up_bg_w = g_up_bg_h = 0;
            }
        }
        if (g_up_bg_dc && g_up_bg_bmp) {
            GdiFlush();
            BitBlt(g_up_bg_dc, 0, 0, rw, rh, dc, row_r.left, row_r.top, SRCCOPY);
        }
        g_up_screen = screen;
        g_up_obj = obj;
        g_up_row = r;
        g_up_rect = row_r;
        g_up_drawn = 1;
    }

    draw_icon(dc, res->icon, icon_x, icon_y, 20);

    // Borrow TRIBE_Panel_Object::draw_item's exact font 6: (*(void***)0xada2a8)[6]->+8
    // (verified 0x716b03..0x716b4b, 0x472020) and black ink (0xada500, 0x716b20..0x716b42).
    HFONT panel_font = NULL;
    void **fm = *(void ***)0xada2a8;
    if (fm && fm[6]) panel_font = (HFONT)RDP(fm[6], 8);
    if (!panel_font) panel_font = fallback_font(13, 0);

    HGDIOBJ old_font = SelectObject(dc, panel_font);
    int old_bk = SetBkMode(dc, TRANSPARENT);
    COLORREF old_col = GetTextColor(dc);
    SetTextColor(dc, RGB(0, 0, 0));

    char num[32];
    snprintf(num, sizeof num, "%d", shown);
    RECT tr = { text_x, text_y, row_r.right, row_r.bottom };
    DrawTextA(dc, num, -1, &tr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    SetTextColor(dc, old_col);
    SetBkMode(dc, old_bk);
    SelectObject(dc, old_font);
}

void wl_resbar_paint(void *screen, HDC dc, const RECT *scr);

// Under a menu or dialog: the boxes stay, but the "Show all" panel, hover and tooltip go away
// (no input reaches them while the menu is open).
void wl_resbar_paint_passive(void *screen, HDC dc, const RECT *scr) {
    g_panel_open = 0;
    g_hover_slot = -1;
    g_hover_btn = 0;
    g_hover_close = 0;
    wl_resbar_paint(screen, dc, scr);
}

static int res_visible_in_hud(const WlResourceDef *r, const char *cur_mode) {
    if (!r || r->hidden) return 0;
    if (r->game_mode[0]) {
        if (!cur_mode || !cur_mode[0] || strcmp(cur_mode, r->game_mode) != 0) return 0;
    }
    return 1;
}

static void resbar_paint_impl(void *screen, HDC dc, const RECT *scr);

#ifdef WL_RESBAR_PERF
// Test builds only (make CFLAGS+=-DWL_RESBAR_PERF): every 256 paints, the average time spent in
// wl_resbar_paint and its share of the time between two paints (= one frame of the game screen).
void wl_resbar_paint(void *screen, HDC dc, const RECT *scr) {
    static LARGE_INTEGER freq, last;
    static double sum_in, sum_frame;
    static int n;
    LARGE_INTEGER t0, t1;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    resbar_paint_impl(screen, dc, scr);
    QueryPerformanceCounter(&t1);
    if (last.QuadPart) {
        sum_in += (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
        sum_frame += (double)(t0.QuadPart - last.QuadPart) / (double)freq.QuadPart;
        if (++n == 256) {
            wl_log("resbar PERF: %.3f ms per paint, frame %.1f ms, share %.2f%%",
                   sum_in * 1000.0 / n, sum_frame * 1000.0 / n, sum_frame > 0 ? 100.0 * sum_in / sum_frame : 0.0);
            sum_in = sum_frame = 0;
            n = 0;
        }
    }
    last = t0;
}
#else
void wl_resbar_paint(void *screen, HDC dc, const RECT *scr) {
    resbar_paint_impl(screen, dc, scr);
}
#endif

static void resbar_paint_impl(void *screen, HDC dc, const RECT *scr) {
    if (!dc || !screen || !scr) return;
    int total = 0, gtotal = 0;
    const WlResourceDef *defs = wl_resources_list(&total);
    wl_gather_list(&gtotal);
    if (total <= 0 && gtotal <= 0) return;

    g_last_screen = screen;
    if (!defs || total <= 0) {
        paint_unit_panel(screen, dc, scr);
        return;
    }

    const char *cur_mode = wl_gamemode_current_key();

    // Collect resources eligible for HUD display (not hidden, matching active game_mode if set)
    int panel_idx[256];
    int panel_n = 0;
    int vis_idx[64];
    int vis_n = 0;
    for (int i = 0; i < total; i++) {
        if (!res_visible_in_hud(&defs[i], cur_mode)) continue;
        if (panel_n < 256) panel_idx[panel_n++] = i;
        if (defs[i].show && vis_n < 64) vis_idx[vis_n++] = i;
    }

    if (panel_n <= 0) {
        g_nslots = 0;
        g_has_btn = 0;
        g_panel_open = 0;
        g_total_rows = 0;
        g_vis_rows = 0;
        if (gtotal > 0) paint_unit_panel(screen, dc, scr);
        return;
    }

    // Live vanilla top-bar geometry: TRIBE_Panel_Inven at [screen+0xb0c],
    // center Age badge at [screen+0xc6c].
    void *inven = RDP(screen, 0xb0c);
    void *age   = RDP(screen, 0xc6c);
    int inv_x = inven ? (int)RD32(inven, 0xb8) : 0;
    int inv_y = inven ? (int)RD32(inven, 0xbc) : 0;
    int inv_w = inven ? (int)RD32(inven, 0xc0) : 396;
    int age_x = age   ? (int)RD32(age, 0xb8)   : (scr->right - 260 + inv_w) / 2 - 82;
    static int logged;
    if (!logged) {
        logged = 1;
        wl_log("resbar: inven x=%d y=%d w=%d, age x=%d, screen %ldx%ld", inv_x, inv_y, inv_w,
               age_x, scr->right, scr->bottom);
    }
    if (!inven) {
        g_nslots = 0;
        g_has_btn = 0;
        if (gtotal > 0) paint_unit_panel(screen, dc, scr);
        return;
    }

    int fx = inv_x + INV_ART_DX;                 // screen x of frame x 0
    int x0 = fx + END_FX;                        // our first separator replaces the end cap
    int x1 = age_x - 8;                          // keep clear of the Age badge
    if (x1 > scr->right - 8) x1 = scr->right - 8;
    int avail_w = x1 - x0 - END_W;
    if (avail_w < 0) avail_w = 0;

    // The "+N" box appears when not every resource fits, or when some are panel-only (show=false).
    int need_btn = (vis_n * SLOT_W > avail_w) || (vis_n < panel_n);
    int btn_w = SEP_W + BTN_IN_W;
    int max_inline = vis_n;
    if (need_btn) max_inline = avail_w > btn_w ? (avail_w - btn_w) / SLOT_W : 0;
    if (max_inline > vis_n) max_inline = vis_n;
    if (max_inline > 64) max_inline = 64;
    if (need_btn && max_inline * SLOT_W + btn_w > avail_w) need_btn = 0;   // no room at all
    int used_w = max_inline * SLOT_W + (need_btn ? btn_w : 0);

    RECT strip_r = { x0, inv_y, x1 + END_W, inv_y + BAR_H };
    if (!art_ready(dc, screen, &strip_r, fx + SEP_SRC_FX, fx + BAND_SRC_FX)) {
        g_nslots = 0;
        g_has_btn = 0;
        if (gtotal > 0) paint_unit_panel(screen, dc, scr);
        return;
    }
    int cap_w = g_cap_w;
    if (used_w + END_W > cap_w) {                // only when the Age badge moved left; clip
        used_w = cap_w - END_W;
        if (max_inline * SLOT_W + (need_btn ? btn_w : 0) > used_w) need_btn = 0;
        while (max_inline > 0 && max_inline * SLOT_W > used_w) max_inline--;
        used_w = max_inline * SLOT_W + (need_btn ? btn_w : 0);
    }

    // Borrow TRIBE_Panel_Inven's exact live HFONT ([inven+0x15c]->font at +8, verified 0x712ee4)
    HFONT vanilla_font = NULL;
    void *fwrap = RDP(inven, 0x15c);
    if (fwrap) vanilla_font = (HFONT)RDP(fwrap, 8);
    if (!vanilla_font) vanilla_font = fallback_font(13, 0);

    // Same text top as the vanilla numbers (they sit at inv_y+4 at 1366x768; the 1280 case is
    // from 0.6.0 and kept as it was).
    int text_y = (scr->right == 1280) ? (inv_y + 10) : (inv_y + 4);
    int hidden = panel_n - max_inline;

    // What the bar shows; the image is re-composed only when this changes.
    struct {
        void *screen;
        int x0, inv_y, cap_w, text_y, n, need_btn, hidden, btn_state;
        HFONT font;
        int ridx[64];
        int val[64];
    } sig;
    static __typeof__(sig) last_sig;
    memset(&sig, 0, sizeof sig);
    sig.screen = screen;
    sig.x0 = x0;
    sig.inv_y = inv_y;
    sig.cap_w = cap_w;
    sig.text_y = text_y;
    sig.n = max_inline;
    sig.need_btn = need_btn;
    sig.hidden = hidden;
    sig.btn_state = need_btn ? (g_panel_open ? 2 : (g_hover_btn ? 1 : 0)) : 0;
    sig.font = vanilla_font;
    for (int i = 0; i < max_inline; i++) {
        float val = 0.0f;
        local_res_value(defs[vis_idx[i]].id, &val);
        sig.ridx[i] = vis_idx[i];
        sig.val[i] = (int)val;
    }

    g_nslots = 0;
    for (int i = 0; i < max_inline; i++) {
        int sx = x0 + i * SLOT_W;
        g_slots[g_nslots].r.left   = sx + SEP_W;
        g_slots[g_nslots].r.top    = inv_y;
        g_slots[g_nslots].r.right  = sx + SLOT_W;
        g_slots[g_nslots].r.bottom = inv_y + BAR_H;
        g_slots[g_nslots].res_idx  = vis_idx[i];
        g_nslots++;
    }
    g_has_btn = need_btn;
    int end_x = max_inline * SLOT_W;             // bar coordinates from here on
    if (need_btn) {
        g_btn_rect.left   = x0 + end_x + SEP_W;
        g_btn_rect.top    = inv_y + BOX_IN_TOP;
        g_btn_rect.right  = x0 + end_x + SEP_W + BTN_IN_W;
        g_btn_rect.bottom = inv_y + BOX_IN_BOT;
    }
    int drawn_w = used_w + END_W;

    if (!g_bar_valid || !g_bar.px || g_bar.w != cap_w || memcmp(&sig, &last_sig, sizeof sig) != 0) {
        if ((!g_bar.px || g_bar.w != cap_w) && !dib_make(&g_bar, dc, cap_w, BAR_H)) {
            g_nslots = 0;
            g_has_btn = 0;
            return;
        }
        // Start from the clean bar, so whatever the last image had beyond this one is gone too.
        for (int y = 0; y < BAR_H; y++)
            memcpy(g_bar.px + (size_t)y * g_bar.w, g_art.px + (size_t)y * g_art.w, (size_t)cap_w * 4);
        for (int i = 0; i < max_inline; i++) {
            int bx = i * SLOT_W;
            compose_box(bx, SLOT_W - SEP_W);
            ResIcon *ic = load_res_icon(defs[vis_idx[i]].icon);
            const DWORD *ipx = ic ? icon_at_size(ic, ICON_SZ) : NULL;
            if (ipx) blend_into(&g_bar, ipx, bx + SEP_W + 3, BOX_IN_TOP, ICON_SZ);
            else draw_icon(g_bar.dc, NULL, bx + SEP_W + 3, BOX_IN_TOP, ICON_SZ);   // diamond
        }
        int bend = end_x;
        if (need_btn) {
            compose_box(bend, BTN_IN_W);
            if (sig.btn_state) {
                DWORD c = sig.btn_state == 2 ? 0x4a3620 : 0x2e2216;     // RGB(74,54,32) / (46,34,22)
                for (int y = BOX_IN_TOP; y < BOX_IN_BOT; y++)
                    for (int k = 0; k < BTN_IN_W; k++) g_bar.px[(size_t)y * g_bar.w + bend + SEP_W + k] = c;
            }
            bend += btn_w;
        }
        // The vanilla end cap (the clean strip's first END_W columns) closes the bar again.
        for (int y = 0; y < BAR_H; y++)
            for (int k = 0; k < END_W && bend + k < cap_w; k++)
                g_bar.px[(size_t)y * g_bar.w + bend + k] = g_art.px[(size_t)y * g_art.w + k];

        // Numbers and the "+N" label: GDI text into our own DIB.
        GdiFlush();
        HGDIOBJ of = SelectObject(g_bar.dc, vanilla_font);
        SetBkMode(g_bar.dc, TRANSPARENT);
        int ty = text_y - inv_y;
        for (int i = 0; i < max_inline; i++) {
            char num[32];
            snprintf(num, sizeof num, "%d", sig.val[i]);
            int in_l = i * SLOT_W + SEP_W, in_r = (i + 1) * SLOT_W;
            // Same 1 px margin as the vanilla numbers (stone "200" ends 1 px before its bevel).
            RECT tr = { in_l + ICON_SZ + 4, ty, in_r - 1, BOX_IN_BOT };
            draw_shadow_text(g_bar.dc, num, &tr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX, RGB(255, 255, 255));
        }
        if (need_btn) {
            char lbl[24];
            if (hidden > 0) snprintf(lbl, sizeof lbl, "+%d", hidden);
            else snprintf(lbl, sizeof lbl, "All");
            RECT lr = { end_x + SEP_W, ty, end_x + SEP_W + BTN_IN_W, BOX_IN_BOT };
            draw_shadow_text(g_bar.dc, lbl, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX,
                             sig.btn_state == 2 ? RGB(255, 232, 140) : RGB(255, 255, 255));
        }
        SelectObject(g_bar.dc, of);
        GdiFlush();
        // Byte 3 = 0 everywhere: opaque on the game's surface (see blend_icon).
        for (size_t k = 0, n = (size_t)g_bar.w * BAR_H; k < n; k++) g_bar.px[k] &= 0xffffff;
        last_sig = sig;
        g_bar_valid = 1;
    }

    // One write per frame; also covers what the last frame drew beyond this one.
    int blit_w = drawn_w > g_strip_drawn_w ? drawn_w : g_strip_drawn_w;
    if (blit_w > cap_w) blit_w = cap_w;
    BitBlt(dc, x0, inv_y, blit_w, BAR_H, g_bar.dc, 0, 0, SRCCOPY);
    g_strip_drawn_w = drawn_w;

    HGDIOBJ old_font = SelectObject(dc, vanilla_font);
    int old_bk = SetBkMode(dc, TRANSPARENT);
    COLORREF old_col = GetTextColor(dc);

    // Hover tooltip below the top bar (panel closed): what a box is, or what the "+N" box does.
    int tip_on = 0, tip_left = 0;
    char line1[192], line2[256];
    line2[0] = '\0';
    if (!g_panel_open && g_hover_slot >= 0 && g_hover_slot < g_nslots) {
        const WlResourceDef *r = &defs[g_slots[g_hover_slot].res_idx];
        float val = 0.0f;
        local_res_value(r->id, &val);
        if (r->max > 0.0f)
            snprintf(line1, sizeof line1, "%s: %d / %d", r->name, (int)val, (int)r->max);
        else
            snprintf(line1, sizeof line1, "%s: %d", r->name, (int)val);
        lstrcpynA(line2, r->description, sizeof line2);
        tip_on = 1;
        tip_left = g_slots[g_hover_slot].r.left;
    } else if (!g_panel_open && g_has_btn && g_hover_btn) {
        int more = panel_n - g_nslots;
        if (more > 0)
            snprintf(line1, sizeof line1, "%d more resource%s", more, more == 1 ? "" : "s");
        else
            snprintf(line1, sizeof line1, "All resources");
        lstrcpynA(line2, "Click to show the full list.", sizeof line2);
        tip_on = 1;
        tip_left = g_btn_rect.left;
    }
    if (tip_on) {
        // Only the first line of a multi-line description fits the one-line tooltip.
        char *nl = strchr(line2, '\n');
        if (nl) *nl = '\0';
        SelectObject(dc, fallback_font(13, 0));
        SIZE s1 = { 0, 0 }, s2 = { 0, 0 };
        GetTextExtentPoint32A(dc, line1, (int)strlen(line1), &s1);
        int has_desc = line2[0] != '\0';
        if (has_desc) GetTextExtentPoint32A(dc, line2, (int)strlen(line2), &s2);
        int tw = (s1.cx > s2.cx ? s1.cx : s2.cx) + 16;
        if (tw < 100) tw = 100;
        if (tw > 360) tw = 360;
        int th = has_desc ? 42 : 24;
        int tx = tip_left;
        if (tx + tw > scr->right - 8) tx = scr->right - tw - 8;
        if (tx < 4) tx = 4;
        RECT tip = { tx, inv_y + 34, tx + tw, inv_y + 34 + th };
        HBRUSH tbg = CreateSolidBrush(RGB(26, 20, 14));
        HBRUSH tbd = CreateSolidBrush(RGB(186, 150, 76));
        FillRect(dc, &tip, tbg);
        FrameRect(dc, &tip, tbd);
        DeleteObject(tbg);
        DeleteObject(tbd);

        RECT r1 = { tip.left + 8, tip.top + 4, tip.right - 8, tip.top + 20 };
        draw_shadow_text(dc, line1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, RGB(255, 240, 180));
        if (has_desc) {
            RECT r2 = { tip.left + 8, tip.top + 21, tip.right - 8, tip.bottom - 3 };
            draw_shadow_text(dc, line2, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                             RGB(210, 204, 190));
        }
    }
    static int prev_hover_btn;
    if (prev_hover_btn != g_hover_btn && !g_panel_open) trigger_screen_redraw();
    prev_hover_btn = g_hover_btn;
    if (g_prev_hover_slot != g_hover_slot && !g_panel_open) {
        trigger_screen_redraw();
    }
    g_prev_hover_slot = g_hover_slot;

    // "Show all" panel listing every visible custom resource (icon, name, integer amount)
    g_total_rows = panel_n;
    g_vis_rows = panel_n < PANEL_MAX_ROWS ? panel_n : PANEL_MAX_ROWS;
    if (g_panel_open) {
        int max_scroll = panel_n - g_vis_rows;
        if (max_scroll < 0) max_scroll = 0;
        if (g_scroll < 0) g_scroll = 0;
        if (g_scroll > max_scroll) g_scroll = max_scroll;

        int ph = PANEL_HDR_H + g_vis_rows * PANEL_ROW_H + 10;
        int px = g_has_btn ? (g_btn_rect.left - PANEL_W / 2 + BTN_IN_W / 2) : x0;
        if (px + PANEL_W > scr->right - 8) px = scr->right - PANEL_W - 8;
        if (px < 8) px = 8;
        int py = 34;

        g_panel_rect.left   = px;
        g_panel_rect.top    = py;
        g_panel_rect.right  = px + PANEL_W;
        g_panel_rect.bottom = py + ph;

        HBRUSH pbg = CreateSolidBrush(RGB(28, 22, 16));
        HBRUSH pbd = CreateSolidBrush(RGB(196, 160, 80));
        FillRect(dc, &g_panel_rect, pbg);
        FrameRect(dc, &g_panel_rect, pbd);
        DeleteObject(pbg);

        // Header bar
        RECT hdr = { px + 1, py + 1, px + PANEL_W - 1, py + PANEL_HDR_H };
        HBRUSH hbg = CreateSolidBrush(RGB(48, 36, 22));
        FillRect(dc, &hdr, hbg);
        DeleteObject(hbg);
        RECT sep = { px + 1, py + PANEL_HDR_H, px + PANEL_W - 1, py + PANEL_HDR_H + 1 };
        FillRect(dc, &sep, pbd);

        SelectObject(dc, fallback_font(14, 1));
        char title[64];
        snprintf(title, sizeof title, "Resources (%d)", panel_n);
        RECT tr = { px + 10, py + 2, px + PANEL_W - 30, py + PANEL_HDR_H };
        draw_shadow_text(dc, title, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, RGB(240, 210, 128));

        // Close button [X]
        g_close_rect.left   = px + PANEL_W - 24;
        g_close_rect.top    = py + 4;
        g_close_rect.right  = px + PANEL_W - 4;
        g_close_rect.bottom = py + PANEL_HDR_H - 4;
        HBRUSH cbg = CreateSolidBrush(g_hover_close ? RGB(130, 48, 36) : RGB(70, 44, 28));
        FillRect(dc, &g_close_rect, cbg);
        FrameRect(dc, &g_close_rect, pbd);
        DeleteObject(cbg);
        draw_shadow_text(dc, "X", &g_close_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, RGB(255, 255, 255));

        // Rows
        SelectObject(dc, vanilla_font);
        int need_sb = panel_n > g_vis_rows;
        int content_r = px + PANEL_W - (need_sb ? 14 : 8);
        for (int row = 0; row < g_vis_rows; row++) {
            int idx = g_scroll + row;
            if (idx >= panel_n) break;
            const WlResourceDef *r = &defs[panel_idx[idx]];
            int ry = py + PANEL_HDR_H + 5 + row * PANEL_ROW_H;
            if (row & 1) {
                RECT alt = { px + 4, ry, content_r, ry + PANEL_ROW_H };
                HBRUSH ab = CreateSolidBrush(RGB(34, 27, 20));
                FillRect(dc, &alt, ab);
                DeleteObject(ab);
            }
            draw_icon(dc, r->icon, px + 8, ry + 3, 18);

            RECT nr = { px + 32, ry, content_r - 78, ry + PANEL_ROW_H };
            draw_shadow_text(dc, r->name, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                             RGB(238, 228, 204));

            float val = 0.0f;
            local_res_value(r->id, &val);
            char amt[32];
            if (r->max > 0.0f) snprintf(amt, sizeof amt, "%d/%d", (int)val, (int)r->max);
            else snprintf(amt, sizeof amt, "%d", (int)val);
            RECT ar = { content_r - 76, ry, content_r - 4, ry + PANEL_ROW_H };
            draw_shadow_text(dc, amt, &ar, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, RGB(255, 255, 255));
        }

        // Scrollbar when rows overflow
        if (need_sb) {
            int track_top = py + PANEL_HDR_H + 5;
            int track_h = g_vis_rows * PANEL_ROW_H;
            RECT track = { px + PANEL_W - 10, track_top, px + PANEL_W - 4, track_top + track_h };
            HBRUSH tbr = CreateSolidBrush(RGB(20, 16, 12));
            FillRect(dc, &track, tbr);
            DeleteObject(tbr);
            int thumb_h = (track_h * g_vis_rows) / panel_n;
            if (thumb_h < 16) thumb_h = 16;
            int thumb_y = track_top + (max_scroll > 0 ? ((track_h - thumb_h) * g_scroll) / max_scroll : 0);
            RECT thumb = { track.left + 1, thumb_y, track.right - 1, thumb_y + thumb_h };
            FillRect(dc, &thumb, pbd);
        }
        DeleteObject(pbd);
    }

    SetTextColor(dc, old_col);
    SetBkMode(dc, old_bk);
    SelectObject(dc, old_font);

    if (gtotal > 0) paint_unit_panel(screen, dc, scr);
}

static void map_to_screen(HWND h, int mx, int my, int scr_w, int scr_h, int *ox, int *oy) {
    RECT c;
    if (GetClientRect(h, &c) && c.right > 0 && c.bottom > 0) {
        mx = MulDiv(mx, scr_w, c.right);
        my = MulDiv(my, scr_h, c.bottom);
    }
    *ox = mx;
    *oy = my;
}

static int pt_in(const RECT *r, int x, int y) {
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

int wl_resbar_wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp, int active, int scr_w, int scr_h) {
    if (!active) {
        if (g_panel_open) {
            g_panel_open = 0;
            trigger_screen_redraw();
        }
        g_hover_slot = -1;
        g_hover_btn = 0;
        g_hover_close = 0;
        return 0;
    }

    if (g_panel_open && msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        g_panel_open = 0;
        trigger_screen_redraw();
        return 1;
    }

    if (msg == WM_MOUSEWHEEL && g_panel_open) {
        POINT pt = { (short)(WORD)lp, (short)(WORD)(lp >> 16) };
        ScreenToClient(h, &pt);
        int x, y;
        map_to_screen(h, pt.x, pt.y, scr_w, scr_h, &x, &y);
        if (pt_in(&g_panel_rect, x, y)) {
            int delta = (short)(WORD)(wp >> 16);
            g_scroll += (delta > 0) ? -2 : 2;
            int max_s = g_total_rows - g_vis_rows;
            if (max_s < 0) max_s = 0;
            if (g_scroll < 0) g_scroll = 0;
            if (g_scroll > max_s) g_scroll = max_s;
            return 1;
        }
    }

    if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP ||
        msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
        int x, y;
        map_to_screen(h, (short)LOWORD(lp), (short)HIWORD(lp), scr_w, scr_h, &x, &y);

        if (msg == WM_MOUSEMOVE) {
            g_hover_btn = g_has_btn && pt_in(&g_btn_rect, x, y);
            g_hover_close = g_panel_open && pt_in(&g_close_rect, x, y);
            int hs = -1;
            if (!g_panel_open) {
                for (int i = 0; i < g_nslots; i++) {
                    if (pt_in(&g_slots[i].r, x, y)) { hs = i; break; }
                }
            }
            g_hover_slot = hs;
            return 0;
        }

        if (g_has_btn && pt_in(&g_btn_rect, x, y)) {
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
                g_panel_open = !g_panel_open;
                if (!g_panel_open) trigger_screen_redraw();
            }
            return 1;
        }

        if (g_panel_open && pt_in(&g_panel_rect, x, y)) {
            if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) && pt_in(&g_close_rect, x, y)) {
                g_panel_open = 0;
                trigger_screen_redraw();
            }
            return 1;
        }
    }
    return 0;
}
