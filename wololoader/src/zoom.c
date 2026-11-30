// Camera zoom (rendering only, no game state): Ctrl + mouse wheel or Ctrl + PageDown / PageUp in a
// match. From 250% (closer) out to "Far" (default, FAR_MAX_PIXELS: 18% at 1366x768, 25% at
// 1920x1080) or, with the setting "Whole map (slow)", as far as the GPU's largest texture allows
// (8.5% at 1366x768). Details and every address: re/FINDINGS.md "Camera zoom".
//
// How HD 5.8 draws the map (verified in the disassembly):
// - The map view (TRIBE_Main_View, [GameScreen+0xb04], vtable 0x9e6a74) draws the world into
//   its own buffers: "DX9 Game View Color/Attribute buffer" (view+0x140..0x14c), created in
//   0x878ec0 with the ROOT panel size (0x483d10 called at 0x879300/0x87930e/0x879333/0x879344).
//   Terrain is drawn on the GPU (orthographic camera sized by the view rect) into the
//   "Terrain render surface" [ds+0x1c] / "Terrain attribute surface" [ds+0x20], created by
//   0x452eb0 with the render size [ds+0x50]/[ds+0x54] (ds = TDrawSystem [0xad20b4]).
// - Each frame 0x4548b0 draws ONE quad over the whole back buffer with CombineTerrainSprite,
//   sampling those textures with UV 0..1, then draws the UI composition on top (own buffer).
// So: give the world buffers the size root/s, give the view the rect (x/s, y/s, w/s, h/s) and
// the game draws a larger (s < 1) or smaller (s > 1) part of the map, which the combine quad
// scales to the screen. The UI is not touched. Mouse input that reaches the view (its vtable mouse
// slots and the cursor queries inside view code) is divided by s, so picking, selection boxes,
// building placement and edge scrolling stay on the right tiles. Fog and the visible-tile bounds
// are computed by the game from the view rect, so they follow.
//
// Zoomed out, four more things had to change (all found in hidden-game tests, 2026-11-29):
// - terrain surfaces stay screen-sized and the terrain is drawn with a viewport scaled by s
//   (performance: the GPU terrain pass at root/s was the whole extra frame cost);
// - the terrain ortho camera's depth range is widened (far plane cut the lower part below ~20%);
// - the terrain chunk list (a static array of 100 in the exe) is moved to a bigger array
//   (Giant map zoomed out needs up to 169 entries: the game wrote past its array);
// - the terrain pass is skipped while the camera does not move (refreshed every 200..500 ms);
// - below 50% the unit-outline pass (occluders x all objects, 0x880369) is skipped;
// - wheel steps are applied once the input settles (ZOOM_SETTLE_MS), not one by one.
//
// The whole view rect is scaled, origin included (HD 5.8 at 1366x768: rect 0,32 1366x561, between
// the top bar and the bottom panel). The parent hands every mouse point to the view's slots
// 27/28/29/30/9 and the base handlers hit-test them against the rect inside those slots
// (TPanel 0x4841a0 calls this->slot3 0x484870 with the same x, y), so scaling the point at slot
// entry keeps the hit test exact: p in [32, 593) <=> p/s in [32/s, 593/s).
#include "wololoader.h"
#include "modsettings.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

#define VT_MAIN_VIEW      0x9e6a74   // TRIBE_Main_View vftable (RTTI .?AVTRIBE_Main_View@@)
#define VT_DIAMOND_MAP    0x9e6900   // the match's minimap ([GameScreen+0xb08], ctor 0x869c40 at 0x869c78)
#define VT_GAME_SCREEN    0x9d5300   // GameScreen vftable; slot 20 = paint 0x6c2e40 (see uikit.c)
#define GAME_SCREEN_PTR   0xaf3d90   // GameScreen* (NULL outside a match)
#define DRAW_SYSTEM_PTR   0xad20b4   // TDrawSystem*
#define D3D_DEVICE_PTR    0xad20ac   // IDirect3DDevice9*
#define GAME_PTR          0xaf2c58   // game object, [+0x10] = HWND (0x540960 ScreenToClient)
#define SCREEN_MGR_PTR    0xada4b4   // screen manager, first dword = current screen

typedef void (__thiscall *SetRect_t)(void *view, int *rect);
typedef void (__thiscall *Draw_t)(void *view);
typedef int  (__thiscall *Btn_t)(void *view, int btn, int x, int y, int a, int b);
typedef int  (__thiscall *Move_t)(void *view, int x, int y, int a, int b);
typedef int  (__thiscall *Tip_t)(void *view, void *out, int x, int y);
typedef int *(__thiscall *RootSize_t)(void *panel, int *out);
typedef void (__thiscall *CursorPos_t)(void *game, POINT *p);
typedef void (__thiscall *TerrainRT_t)(void *ds);
typedef void (__thiscall *TerrainDraw_t)(void *ts);
typedef void (__thiscall *Paint_t)(void *screen);
typedef void (__thiscall *CtxInit_t)(void *ctx, void *drawarea);
typedef void (__thiscall *CtxDone_t)(void *ctx);
typedef HDC  (__thiscall *CtxDC_t)(void *ctx);

static SetRect_t o_set_rect;      // slot 1  0x87d8b0
static Draw_t    o_draw;          // slot 15 0x86d150
static Tip_t     o_tip;           // slot 9  0x8857c0
static Btn_t     o_down;          // slot 27 0x4841a0
static Move_t    o_move;          // slot 28 0x4842d0
static Btn_t     o_up;            // slot 29 0x885e50
static Btn_t     o_btn30;         // slot 30 0x4840b0
static Paint_t   o_paint;         // GameScreen slot 20 (uikit.c's hook, or 0x6c2e40)
#define ROOT_SIZE    ((RootSize_t)0x483d10)
#define CURSOR_POS   ((CursorPos_t)0x540960)
#define TERRAIN_RT   ((TerrainRT_t)0x452eb0)
#define TERRAIN_DRAW ((TerrainDraw_t)0x85d480)
#define CTX_INIT     ((CtxInit_t)0x49e3c0)   // ret 4 (uikit.c, selpanel.c)
#define CTX_DC       ((CtxDC_t)0x49e7b0)
#define CTX_DONE     ((CtxDone_t)0x49e4b0)

// ---- zoom steps -------------------------------------------------------------------------------
// Scale s = screen px per world-buffer px. 1.0 = the game's own view. The list ends at the furthest
// step the GPU allows (build_steps): the world buffers are root/s pixels, a D3D9 texture may not be
// larger than MaxTextureWidth/Height (16384 on WineD3D and DXVK: 1366 px / 16384 = 8.3%).
static const int k_pct[] = { 250, 200, 170, 150, 125, 100, 90, 80, 70, 60, 50, 40, 33, 25, 20, 15, 12, 10 };
#define NPCT ((int)(sizeof k_pct / sizeof k_pct[0]))
#define BASE_STEP 5                   // k_pct[BASE_STEP] == 100
static float g_steps[NPCT + 1];
static int g_nsteps;
static int g_root[2] = { 1366, 768 }; // root panel size: the world buffers are root/s
static int g_min_pct = -1;            // setting zoom_max: furthest step in percent, 0 = whole map
                                      // (GPU limit), -1 = "Far" (FAR_MAX_PIXELS, the default)
// Default furthest zoom: the world buffers (root/s squared) may hold at most this many pixels.
// Measured in the hidden game (see re/FINDINGS.md "Far zoom performance"): the frame cost grows
// with the map area in view. Giant map, 1200 units, 1366x768: 25% (16.8 M px) 91 ms = the 100%
// frame, 20% (26.2 M) 101 ms, 15% (46.6 M) 131 ms. 33.5 M px: 1366x768 -> 18%, 1920x1080 -> 25%.
#ifndef FAR_MAX_PIXELS
#define FAR_MAX_PIXELS 33.5e6f
#endif
static int g_step = BASE_STEP;        // index into g_steps
static float g_s = 1.0f;              // current scale
static void *g_view;                  // the view the zoom belongs to
static int g_rect[4];                 // the view's rect as the game set it (unscaled)
static int g_have_rect;
static HWND g_hwnd;
static WNDPROC g_old_proc;
static int g_ctrl;                    // Ctrl held, from WM_KEYDOWN/WM_KEYUP
#ifdef WL_ZOOM_PERF
static volatile LONG g_prof_req = -1;   // profiler request (step index)
#endif
static int g_want = BASE_STEP;        // wanted step (input), applied by zoom_settle
static DWORD g_want_time;             // last zoom input
static DWORD g_label_time;            // last zoom change (for the on-screen label), 0 = none

static int scaled(int n, float s) { return (int)ceilf((float)n / s); }
static int unscaled(float s) { return s > 0.999f && s < 1.001f; }
static int zoomed(void *view) { return view && view == g_view && !unscaled(g_s); }

static void *main_view(void) {
    void *gs = *(void **)GAME_SCREEN_PTR;
    return gs ? *(void **)((char *)gs + 0xb04) : NULL;
}

// Screen point -> world-buffer point of the zoomed view (also used by uikit.c for Lua map clicks).
void wl_zoom_view_point(int *x, int *y) {
    if (!zoomed(main_view())) return;
    *x = (int)((float)*x / g_s);
    *y = (int)((float)*y / g_s);
}

// IDirect3DDevice9::GetDeviceCaps (vtable index 7): D3DCAPS9 MaxTextureWidth / MaxTextureHeight are
// dwords 22 / 23 (offset 88 / 92). Logged 16384 x 16384 in the hidden test (WineD3D).
static void max_texture(int *w, int *h) {
    DWORD caps[96];   // sizeof(D3DCAPS9) = 304 bytes
    void *dev = *(void **)D3D_DEVICE_PTR;
    *w = *h = 8192;   // D3D9 minimum of any card that runs HD
    memset(caps, 0, sizeof caps);
    if (!dev) return;
    typedef long (__stdcall *GetCaps_t)(void *, DWORD *);
    if (((GetCaps_t)(*(void ***)dev)[7])(dev, caps) < 0) return;
    if (caps[22] >= 2048 && caps[23] >= 2048) { *w = (int)caps[22]; *h = (int)caps[23]; }
}

// The step list for this view: the fixed steps the GPU can hold, then the furthest one it can.
static void build_steps(void *view) {
    int *root = g_root, tw, th;
    ROOT_SIZE(view, root);
    max_texture(&tw, &th);
    // smallest s with root/s <= max texture size (rounded up to the next 0.5%)
    float lim = (float)root[0] / (float)tw;
    if ((float)root[1] / (float)th > lim) lim = (float)root[1] / (float)th;
    lim = ceilf(lim * 200.0f + 0.2f) / 200.0f;
    // "Far" (default): the world buffers may hold at most FAR_MAX_PIXELS, whatever the resolution
    float user = g_min_pct > 0 ? g_min_pct / 100.0f
               : g_min_pct < 0 ? sqrtf((float)root[0] * (float)root[1] / FAR_MAX_PIXELS) : 0.0f;
    if (g_min_pct < 0) user = ceilf(user * 200.0f - 0.01f) / 200.0f;   // up to the next 0.5%
    if (user < lim) user = lim;
    g_nsteps = 0;
    for (int i = 0; i < NPCT; i++) {
        float s = k_pct[i] / 100.0f;
        if (s < user - 0.001f) break;
        g_steps[g_nsteps++] = s;
    }
    if (g_steps[g_nsteps - 1] > user + 0.004f) g_steps[g_nsteps++] = user;
    wl_log("zoom: steps %.0f%% .. %.1f%% (root %dx%d, max texture %dx%d)", g_steps[0] * 100.0f,
           g_steps[g_nsteps - 1] * 100.0f, root[0], root[1], tw, th);
}

// ---- terrain surfaces --------------------------------------------------------------------------
// 0x452eb0 TDrawSystem::create_terrain_surfaces, __thiscall(ds), plain ret; reads [ds+0x50]/[ds+0x54]
// (0x452f16/0x452f19 push). Called at 0x452749 (device reset) and 0x45619e.
// Zoomed IN they get the size root/s like the world buffers (values swapped for the call).
// Zoomed OUT they keep the screen size and the terrain is drawn into them with a viewport scaled by
// s (terrain_set_viewport): profiled in the hidden game, the GPU terrain pass at root/s was the
// whole extra cost of a zoomed-out frame, and a terrain image larger than the screen is only shrunk
// again by the combine quad (point sampled, so the result is the same).
static float g_vp_k = 1.0f;           // terrain viewport scale (terrain surface px per world-buffer px)
static float g_rt_s = 1.0f;           // scale the terrain surfaces were last made for
static int g_terrain_valid;           // terrain cache (terrain_draw_call)
static void set_terrain_depth(float s);

static void make_terrain_rt(void *ds, float s) {
    int *wh = (int *)((char *)ds + 0x50);
    int w = wh[0], h = wh[1];
    if (s > 1.001f) { wh[0] = scaled(w, s); wh[1] = scaled(h, s); }
    TERRAIN_RT(ds);
    wh[0] = w; wh[1] = h;
    g_rt_s = s;
    g_vp_k = s < 0.999f ? s : 1.0f;
    g_terrain_valid = 0;
    set_terrain_depth(s);
}
static void __fastcall terrain_rt_call(void *ds, void *edx) {
    (void)edx;
    make_terrain_rt(ds, g_s);
}

// The two SetViewport calls of the terrain draw 0x85d480 (`call [ecx+0xbc]` = ff 91 bc 00 00 00 at
// 0x85d751 and 0x85d7ac; pushed: device, &viewport [ts+8]; ecx = the device vtable; index 47 =
// SetViewport). The ortho camera is already built from the unscaled viewport size
// (0x85d674..0x85d6df), so scaling only the viewport draws the same part of the map into a k times
// smaller area of the surface. The combine pass samples terrain and sprite buffers with the same
// UV 0..1, so both stay aligned. Logged in the hidden test: 0,128 5464x2244 -> 0,32 1366x561 at 25%.
typedef struct { DWORD X, Y, Width, Height; float MinZ, MaxZ; } Viewport9;
static long __stdcall terrain_set_viewport(void *dev, const Viewport9 *vp) {
    typedef long (__stdcall *SetVp_t)(void *, const Viewport9 *);
    SetVp_t real = (SetVp_t)(*(void ***)dev)[47];
    if (g_vp_k > 0.999f) return real(dev, vp);
    Viewport9 v = *vp;
    v.X = (DWORD)((float)vp->X * g_vp_k);
    v.Y = (DWORD)((float)vp->Y * g_vp_k);
    v.Width = (DWORD)ceilf((float)vp->Width * g_vp_k);
    v.Height = (DWORD)ceilf((float)vp->Height * g_vp_k);
    return real(dev, &v);
}

// Terrain ortho camera depth range. 0x85d480 builds it with D3DXMatrixOrthoLH(w, h, zn = 0, zf = 1000)
// (immediates: `mov dword [esp+0xc], 0x447a0000` at 0x85d685, `mov dword [esp+8], 0` at 0x85d68d).
// The isometric camera turns screen y into depth, so a view taller than ~4x the screen lost its
// lower part to the far plane (seen at 15%: terrain cut by a straight horizontal line, sprites
// still drawn under it). The range grows with 1/s, at both ends. The pass clears only the colour
// target (Clear flags 1 at 0x85d73f / 0x85d79d), so no depth buffer depends on the values.
static int g_depth_ok;
static void set_terrain_depth(float s) {
    if (!g_depth_ok) return;
    float f = s < 0.999f ? 1.0f / s : 1.0f;
    float zf = 1000.0f * f, zn = s < 0.999f ? -1000.0f * f : 0.0f;
    BYTE *p = (BYTE *)0x85d685;
    DWORD old;
    if (!VirtualProtect(p, 16, PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(p + 4, &zf, 4);        // 0x85d689
    memcpy(p + 8 + 4, &zn, 4);    // 0x85d691
    VirtualProtect(p, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 16);
}

// ---- terrain cache (zoomed out) ----------------------------------------------------------------
// The GPU terrain pass 0x85d480 (__thiscall(ts), plain ret; ts = [view+0x154]; called for the GPU
// terrain mode at 0x879e83) re-renders all visible terrain every frame, although it only changes when
// the camera moves, when the surfaces are re-made, or slowly (fog of war, explored tiles). While
// zoomed out it is skipped when the camera ([[view+0x15c]+0x110/+0x114], the floats 0x87ddb0
// compares) did not move and the last pass is younger than terrain_refresh_ms() (200..500 ms). The surfaces are
// render targets that only this pass clears and draws, so they keep the last image (checked in the
// hidden game: a never-refreshed terrain looked the same). 100% and zoom-in keep the game's path.
// Refresh interval: longer the further out (each pass costs more, and fog changes are smaller there).
static DWORD terrain_refresh_ms(void) { return g_s >= 0.5f ? 200 : g_s >= 0.25f ? 350 : 500; }
static float g_terrain_cam[2];
static DWORD g_terrain_time;
static void __fastcall terrain_draw_call(void *ts, void *edx) {
    (void)edx;
    void *view = g_view;
    if (view && g_s < 0.999f && g_vp_k < 0.999f && *(void **)((char *)view + 0x154) == ts) {
        char *cam = *(char **)((char *)view + 0x15c);
        if (cam) {
            DWORD now = GetTickCount();
            float cx = *(float *)(cam + 0x110), cy = *(float *)(cam + 0x114);
            if (g_terrain_valid && cx == g_terrain_cam[0] && cy == g_terrain_cam[1] &&
                now - g_terrain_time < terrain_refresh_ms())
                return;
            g_terrain_cam[0] = cx; g_terrain_cam[1] = cy;
            g_terrain_time = now;
            g_terrain_valid = 1;
        }
    }
    TERRAIN_DRAW(ts);
}

// ---- terrain chunk list ------------------------------------------------------------------------
// 0x85d9f0 (terrain tile pass, called from 0x85d480 via 0x85c9d0) collects the visible terrain
// chunks (20x20 tiles, [0xab1f20] = 20) into a STATIC array of 100 pointers at 0xddefe8 (the next
// globals are a float vector at 0xddf178 and a guard / static object at 0xddf184 / 0xddf188), with no
// bound check: count = (x chunks + 1) * (y chunks + 1) of the visible tile rect clamped to the map.
// At 100% that is <= 9; zoomed out on a Giant map (240 tiles: 13 x 13 = 169) it overflowed. The
// three instructions that index it (`mov [ecx*4+0xddefe8],eax` 0x85dcf8, `mov ecx,[edi*4+0xddefe8]`
// 0x85dde0 and 0x85dea8; disp32 at +3) are pointed at a larger array. 1024 covers LudiKRIS (480
// tiles: 25 x 25 = 625).
static void *g_chunk_list[1024];
static const DWORD k_chunk_at[3] = { 0x85dcf8, 0x85dde0, 0x85dea8 };
static int chunk_list_ok(void) {
    static const BYTE op[3][3] = { { 0x89, 0x04, 0x8d }, { 0x8b, 0x0c, 0xbd }, { 0x8b, 0x0c, 0xbd } };
    for (int i = 0; i < 3; i++) {
        BYTE *p = (BYTE *)k_chunk_at[i];
        if (memcmp(p, op[i], 3) != 0 || *(DWORD *)(p + 3) != 0xddefe8) return 0;
    }
    return 1;
}
static void relocate_chunk_list(void) {
    for (int i = 0; i < 3; i++) {
        BYTE *p = (BYTE *)k_chunk_at[i] + 3;
        DWORD old;
        if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(DWORD *)p = (DWORD)g_chunk_list;
        VirtualProtect(p, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 4);
    }
}

// ---- unit outlines behind occluders (zoomed far out) -------------------------------------------
// The object pass 0x87e9b0 draws every object of the frame's draw list; for each object whose
// [item+0x40] is set (an occluder) it then walks the WHOLE draw list ([view+0x390], count [+0x74],
// items [+0x6c]) and redraws the overlapping objects behind it as outlines (0x460cb0; the object
// itself is drawn by 0x460c30). That is occluders x objects: harmless at 100%, but zoomed out to
// a whole Giant map it was 30-40% of the main thread in the profile (the loop 0x8803c0..0x88054e
// plus 0x457e40 / 0x460fd0 called on every iteration). Outlines are 1-2 px at those scales, so
// below OUTLINE_MIN_S the loop is skipped: the test `cmp dword [esi+0x40],0; je 0x880594` at
// 0x880369 (83 7e 40 00 0f 84 21 02 00 00) becomes a jump to outline_stub, which takes the
// je-branch (0x880594 = after the loop, it only reads [esi+4] for the next item) while
// wl_zoom_skip_outline is set, else repeats the test and goes on at 0x880373. No flags are read
// after either target.
#ifndef OUTLINE_MIN_S
#define OUTLINE_MIN_S 0.5f
#endif
int wl_zoom_skip_outline;
const DWORD wl_zoom_outline_cont = 0x880373, wl_zoom_outline_skip = 0x880594;
void wl_zoom_outline_stub(void);
__asm__(".text\n"
        ".globl _wl_zoom_outline_stub\n"
        "_wl_zoom_outline_stub:\n"
        "  cmpl $0, _wl_zoom_skip_outline\n"
        "  jne 1f\n"
        "  cmpl $0, 0x40(%esi)\n"
        "  je 1f\n"
        "  jmp *_wl_zoom_outline_cont\n"
        "1: jmp *_wl_zoom_outline_skip\n");
static int outline_ok(void) {
    static const BYTE op[10] = { 0x83, 0x7e, 0x40, 0x00, 0x0f, 0x84, 0x21, 0x02, 0x00, 0x00 };
    return !memcmp((void *)0x880369, op, 10);
}

// ---- view buffers --------------------------------------------------------------------------------
// 0x483d10 Panel::root_size, __thiscall(panel, int out[2]), ret 4, returns out. Called only from
// the view's buffer setup 0x878ec0 at the four patched sites (ecx = the view).
static int *__fastcall root_size_call(void *panel, void *edx, int *out) {
    (void)edx;
    ROOT_SIZE(panel, out);
    if (zoomed(panel)) { out[0] = scaled(out[0], g_s); out[1] = scaled(out[1], g_s); }
    return out;
}

// 0x540960 Game::cursor_pos, __thiscall(game, POINT*), ret 4: client -> render coordinates.
// Patched only at its call sites inside map view code (0x86d228 0x86d7c9 0x8766cf 0x879ff0
// 0x87aa86), where the result is compared with the view rect / passed to pick. NOT at 0x885318
// (edge scrolling 0x885220): it compares the cursor with the root size (0x483d10 at 0x8852f9)
// in screen pixels, so it must stay unscaled (scaled, the camera ran off to the right).
static void __fastcall cursor_pos_call(void *game, void *edx, POINT *p) {
    (void)edx;
    CURSOR_POS(game, p);
    if (zoomed(main_view())) { p->x = (LONG)((float)p->x / g_s); p->y = (LONG)((float)p->y / g_s); }
}

// ---- panels laid out against the map view -----------------------------------------------------
// TPanel relayout 0x4839e0 (__fastcall(panel)) gets the panel's rect from its layout spec with
// 0x485840 (__thiscall(spec = panel+0x64, int out[4], panel), ret 8; single caller, `call` at
// 0x4839fb). The spec can anchor an edge to another panel (looked up with 0x426d40), and 0x485840
// then reads that panel's live rect (+0xb8..+0xc4, e.g. 0x485975: bottom = +0xbc + +0xc4). The
// game's help/rollover box ("Patrol / Order your unit(s)...") is anchored to the map view's bottom,
// so with the zoomed view's rect (world-buffer coordinates) it moved up when zoomed in (user's
// screenshot, 150%: rect 21 + 582 instead of 32 + 873) and below the panel when zoomed out.
// During the call the view shows its on-screen rect (g_rect); when the panel being laid out is the
// view itself and the result is that same rect, its current (scaled) rect is returned, so the
// relayout does not call set_rect again.
typedef void (__thiscall *Layout_t)(void *spec, int *out, void *panel);
#define LAYOUT ((Layout_t)0x485840)
static void __fastcall layout_call(void *spec, void *edx, int *out, void *panel) {
    (void)edx;
    void *view = main_view();
    if (!zoomed(view) || !g_have_rect) { LAYOUT(spec, out, panel); return; }
    int *vr = (int *)((char *)view + 0xb8), cur[4];
    memcpy(cur, vr, sizeof cur);
    memcpy(vr, g_rect, sizeof cur);
    LAYOUT(spec, out, panel);
    memcpy(vr, cur, sizeof cur);
    if (panel == view && !memcmp(out, g_rect, sizeof cur)) memcpy(out, cur, sizeof cur);
#ifdef WL_ZOOM_PERF
    int *pr = (int *)((char *)panel + 0xb8);
    if (memcmp(out, pr, 16))
        wl_log("zoom layout: panel %p vt %08lx parent %p: %d,%d %dx%d -> %d,%d %dx%d", panel, *(DWORD *)panel,
               *(void **)((char *)panel + 0x10), pr[0], pr[1], pr[2], pr[3], out[0], out[1], out[2], out[3]);
#endif
}

// ---- view vtable slots ----------------------------------------------------------------------
static void __fastcall set_rect_hook(void *view, void *edx, int *r) {
    (void)edx;
    if (view == g_view) { memcpy(g_rect, r, sizeof g_rect); g_have_rect = 1; }
    if (zoomed(view)) {
        // Origin with the same rounding as the mouse points (SC), size rounded up.
        int z[4] = { (int)((float)r[0] / g_s), (int)((float)r[1] / g_s), scaled(r[2], g_s), scaled(r[3], g_s) };
        o_set_rect(view, z);
        return;
    }
    o_set_rect(view, r);
}

#define SC(v) ((int)((float)(v) / g_s))
// g_in_view > 0 while a view slot handler runs with points already divided by s (its base code
// hit-tests them with this->slot 3, see hit_hook).
static int g_in_view;
#define SCALED_CALL(call) do { g_in_view++; r = (call); g_in_view--; } while (0)
static int __fastcall tip_hook(void *v, void *edx, void *out, int x, int y) {
    (void)edx; int r; if (!zoomed(v)) return o_tip(v, out, x, y);
    SCALED_CALL(o_tip(v, out, SC(x), SC(y))); return r;
}
static int __fastcall down_hook(void *v, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx; int r; if (!zoomed(v)) return o_down(v, btn, x, y, a, b);
    SCALED_CALL(o_down(v, btn, SC(x), SC(y), a, b)); return r;
}
static int __fastcall move_hook(void *v, void *edx, int x, int y, int a, int b) {
    (void)edx; int r; if (!zoomed(v)) return o_move(v, x, y, a, b);
    SCALED_CALL(o_move(v, SC(x), SC(y), a, b)); return r;
}
static int __fastcall up_hook(void *v, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx; int r; if (!zoomed(v)) return o_up(v, btn, x, y, a, b);
    SCALED_CALL(o_up(v, btn, SC(x), SC(y), a, b)); return r;
}
static int __fastcall btn30_hook(void *v, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx; int r; if (!zoomed(v)) return o_btn30(v, btn, x, y, a, b);
    SCALED_CALL(o_btn30(v, btn, SC(x), SC(y), a, b)); return r;
}

// Slot 3, 0x484870 TPanel::is_inside, __thiscall(panel, x, y, char), ret 0xc: compares (x, y) with
// the rect +0xb8..+0xc4. Parents call it with SCREEN points to find the panel under the mouse
// (e.g. which panel gets the hover / rollover help): with the zoomed view's rect that test was
// wrong (zoomed out the view "covered" the bottom panel, so its buttons showed no help box;
// zoomed in it missed part of the map). Screen points are divided by s here. Points that are
// already divided are left alone: inside our slot handlers (g_in_view) and the view's own cursor
// test at 0x86d23c (cursor from 0x540960 at 0x86d228, which cursor_pos_call already divides).
typedef unsigned char (__thiscall *Hit_t)(void *view, int x, int y, char c);
static Hit_t o_hit;               // slot 3  0x484870
static unsigned char __fastcall hit_hook(void *v, void *edx, int x, int y, char c) {
    (void)edx;
    DWORD ret = (DWORD)__builtin_return_address(0);
    if (zoomed(v) && !g_in_view && ret != 0x86d23e) { x = SC(x); y = SC(y); }
#ifdef WL_ZOOM_PERF
    static DWORD seen[32]; static int ns;
    if (zoomed(v)) {
        int k = 0; for (int i = 0; i < ns; i++) if (seen[i] == (ret | (g_in_view ? 0x80000000u : 0))) k = 1;
        if (!k && ns < 32) { seen[ns++] = ret | (g_in_view ? 0x80000000u : 0); wl_log("zoom hit: caller %08lx in_view %d", ret, g_in_view); }
    }
#endif
    return o_hit(v, x, y, c);
}

// The minimap caches its view rectangle and recomputes it only when the camera tile changes:
// 0x8324c0 compares (short)[[map+0x134]+0x110/0x114] with the shorts [map+0x188]/[map+0x18a]; the
// rectangle size comes from the main view's tile size ([map+0x18c] = view, 0x87bbe0 reads
// view+0x17c/+0x17e). 0x8329a0 (diam_map set_rect) and 0x832d70 force a recompute with 0xffff.
static void refresh_minimap_rect(void *view) {
    void *gs = *(void **)GAME_SCREEN_PTR;
    char *map = gs ? *(char **)((char *)gs + 0xb08) : NULL;
    if (!map || *(DWORD *)map != VT_DIAMOND_MAP || *(void **)(map + 0x18c) != view) return;
    *(short *)(map + 0x188) = -1;
    *(short *)(map + 0x18a) = -1;
}

// Rough size of the world buffers at scale s, for the address space check below. Measured in the
// hidden game (32-bit address space, GlobalMemoryStatusEx): about 8 bytes per world-buffer pixel
// (two colour + two attribute buffers, plus the driver's copies).
static double buffer_bytes(float s) {
    return (double)g_root[0] / s * (double)g_root[1] / s * 8.0;
}

// Applies a zoom step to the current map view: new terrain surfaces, then the view's own
// set_rect (slot 1) with the game's rect, which re-creates its buffers, terrain viewport and
// visibility helpers at the new size (0x87d8b0 -> 0x878ec0, the same path as a resize).
static void apply_step(int step) {
    void *view = main_view();
    if (!view || view != g_view || !g_have_rect || g_nsteps < 1) return;
    if (step < 0) step = 0;
    if (step > g_nsteps - 1) step = g_nsteps - 1;
    if (step == g_step) return;
    float s = g_steps[step];
    if (s < g_s) {
        // The game is a 32-bit process: refuse a step whose buffers would leave too little address
        // space (the allocation failing inside the game would crash it).
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof ms;
        if (GlobalMemoryStatusEx(&ms)) {
            double need = buffer_bytes(s) - buffer_bytes(g_s);
            if ((double)ms.ullAvailVirtual - need < 400.0 * 1024 * 1024) {
                wl_log("zoom: %.1f%% refused, %u MB address space free", s * 100.0f,
                       (unsigned)(ms.ullAvailVirtual >> 20));
                g_want = g_step;
                return;
            }
        }
    }
    g_step = step;
    g_s = s;
    wl_zoom_skip_outline = g_s < OUTLINE_MIN_S;
#ifdef WL_ZOOM_PERF
    g_prof_req = step;
#endif
    DWORD t0 = GetTickCount();
    void *ds = *(void **)DRAW_SYSTEM_PTR;
    if (ds) make_terrain_rt(ds, g_s);
    int r[4];
    memcpy(r, g_rect, sizeof r);
    set_rect_hook(view, NULL, r);
    refresh_minimap_rect(view);
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    if (!GlobalMemoryStatusEx(&ms)) ms.ullAvailVirtual = 0;
    wl_log("zoom: %.1f%% (view %dx%d -> %dx%d, %lu ms, %u MB address space free)", g_s * 100.0f, g_rect[2],
           g_rect[3], *(int *)((char *)view + 0xc0), *(int *)((char *)view + 0xc4),
           (unsigned long)(GetTickCount() - t0), (unsigned)(ms.ullAvailVirtual >> 20));
}

// Input only sets the wanted step (and shows the label at once); the buffers are re-made once the
// wheel / keys have been quiet for ZOOM_SETTLE_MS (zoom_settle, called every frame from draw_hook).
// Each step re-creates the view buffers and terrain surfaces (0x878ec0, 0x452eb0): a quick wheel
// spin from 100% to 12% did that 11 times in a row before (3 s at 12% in the user's log), now once.
#define ZOOM_SETTLE_MS 200
static void request_step(int delta) {
    if (g_nsteps < 1 || !g_have_rect) return;
    int w = g_want + delta;
    if (w < 0) w = 0;
    if (w > g_nsteps - 1) w = g_nsteps - 1;
    g_want = w;
    g_want_time = GetTickCount();
    g_label_time = g_want_time | 1;   // show the label even when the step does not change
}
static void zoom_settle(void) {
    if (g_want != g_step && GetTickCount() - g_want_time >= ZOOM_SETTLE_MS) apply_step(g_want);
}

// ---- on-screen label ---------------------------------------------------------------------------
// "Zoom 65%", small white text with a dark shadow in the bottom-left corner of the map view, above
// the game's own help line (which sits on the view's last ~20 px) and the bottom panel. Drawn after
// the game screen's paint (GameScreen vtable slot 20, chained after uikit.c's hook: same draw area
// [screen+0xc] and context helpers) for LABEL_HOLD_MS, then faded out over LABEL_FADE_MS.
// The map part of that draw area is not repainted by the game, so the pixels under the label are
// saved and put back at the next paint before anything else is drawn (same idea as uikit.c's
// save-under). Nothing is done (no extra lock of the surface) while no label is shown.
#define LABEL_HOLD_MS 1200
#define LABEL_FADE_MS 600
#define LABEL_W 120
#define LABEL_H 20
typedef BOOL (WINAPI *AlphaBlend_t)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
static HDC g_under_dc, g_img_dc;
static HBITMAP g_under_bmp, g_img_bmp;
static RECT g_under_r;
static int g_under_used;
static HFONT g_font;

static AlphaBlend_t alpha_blend(void) {
    static AlphaBlend_t ab;
    static int tried;
    if (!tried) {
        tried = 1;
        HMODULE m = LoadLibraryA("msimg32.dll");
        ab = m ? (AlphaBlend_t)(void *)GetProcAddress(m, "AlphaBlend") : NULL;
    }
    return ab;
}

static int label_alpha(void) {
    if (!g_label_time) return 0;
    DWORD t = GetTickCount() - g_label_time;
    if (t < LABEL_HOLD_MS) return 255;
    if (t >= LABEL_HOLD_MS + LABEL_FADE_MS) { g_label_time = 0; return 0; }
    return 255 - (int)((t - LABEL_HOLD_MS) * 255 / LABEL_FADE_MS);
}

// Map view visible and on top (no F10 menu / dialog): the same test as uikit.c paint_hook.
static int label_screen_ok(void *screen) {
    void *mgr = *(void **)SCREEN_MGR_PTR;
    if (!mgr || *(void **)mgr != screen || !g_view || main_view() != g_view) return 0;
    void *top = *(void **)((char *)screen + 0x128);
    return !top || top == *(void **)((char *)screen + 0xb04);
}

static int make_dc(HDC ref, HDC *dc, HBITMAP *bmp) {
    if (*dc) return 1;
    *dc = CreateCompatibleDC(ref);
    *bmp = *dc ? CreateCompatibleBitmap(ref, LABEL_W, LABEL_H) : NULL;
    if (!*bmp) { if (*dc) DeleteDC(*dc); *dc = NULL; return 0; }
    SelectObject(*dc, *bmp);
    return 1;
}

static void draw_label(HDC dc, int alpha) {
    if (!make_dc(dc, &g_under_dc, &g_under_bmp) || !make_dc(dc, &g_img_dc, &g_img_bmp)) return;
    if (!g_font)
        g_font = CreateFontA(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, "Arial");
    RECT r;
    r.left = g_rect[0] + 8;
    r.top = g_rect[1] + g_rect[3] - 26 - LABEL_H;   // above the game's help line
    r.right = r.left + LABEL_W;
    r.bottom = r.top + LABEL_H;
    if (!BitBlt(g_under_dc, 0, 0, LABEL_W, LABEL_H, dc, r.left, r.top, SRCCOPY)) return;
    g_under_r = r;
    g_under_used = 1;
    // The label is drawn on a copy of the pixels under it, then blended in with the fade alpha.
    BitBlt(g_img_dc, 0, 0, LABEL_W, LABEL_H, g_under_dc, 0, 0, SRCCOPY);
    char text[32];
    float pct = g_steps[g_want] * 100.0f;   // the wanted step: shown before the buffers follow
    if (pct < 9.95f) snprintf(text, sizeof text, "Zoom %.1f%%", pct);
    else snprintf(text, sizeof text, "Zoom %d%%", (int)(pct + 0.5f));
    HGDIOBJ old = SelectObject(g_img_dc, g_font);
    SetBkMode(g_img_dc, TRANSPARENT);
    RECT t = { 1, 1, LABEL_W, LABEL_H };
    SetTextColor(g_img_dc, RGB(16, 12, 8));
    DrawTextA(g_img_dc, text, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    OffsetRect(&t, -1, -1);
    SetTextColor(g_img_dc, RGB(255, 255, 255));
    DrawTextA(g_img_dc, text, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(g_img_dc, old);
    AlphaBlend_t ab = alpha_blend();
    if (alpha >= 255 || !ab) {
        BitBlt(dc, r.left, r.top, LABEL_W, LABEL_H, g_img_dc, 0, 0, SRCCOPY);
    } else {
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)alpha, 0 };
        ab(dc, r.left, r.top, LABEL_W, LABEL_H, g_img_dc, 0, 0, LABEL_W, LABEL_H, bf);
    }
}

static void __fastcall paint_hook(void *screen, void *edx) {
    (void)edx;
    int alpha = label_alpha();
    void *area = *(void **)((char *)screen + 0xc);
    if (!area || (!alpha && !g_under_used)) { o_paint(screen); return; }
    BYTE ctx[0x34];
    if (g_under_used) {
        // Put the pixels under last frame's label back before the game and uikit.c draw.
        memset(ctx, 0, sizeof ctx);
        CTX_INIT(ctx, area);
        HDC dc = CTX_DC(ctx);
        if (dc) BitBlt(dc, g_under_r.left, g_under_r.top, LABEL_W, LABEL_H, g_under_dc, 0, 0, SRCCOPY);
        CTX_DONE(ctx);
        g_under_used = 0;
    }
    o_paint(screen);
    if (!alpha || !label_screen_ok(screen)) return;
    memset(ctx, 0, sizeof ctx);
    CTX_INIT(ctx, area);
    HDC dc = CTX_DC(ctx);
    if (dc) draw_label(dc, alpha);
    CTX_DONE(ctx);
}

// ---- input -----------------------------------------------------------------------------------
static int in_match(void) {
    void *gs = *(void **)GAME_SCREEN_PTR;
    if (!gs || !g_view || main_view() != g_view) return 0;
    // The game screen must be the current screen (screen manager [0xada4b4], first dword =
    // current screen, as in uikit.c). Popups inside the game screen (F10 menu) do not block the
    // zoom: it only changes how the map is drawn. No frame-time test: software-rendered frames
    // at 50% took over 1 s in the hidden test and key presses were lost.
    void *mgr = *(void **)SCREEN_MGR_PTR;
    return mgr && *(void **)mgr == gs;
}

static LRESULT CALLBACK zoom_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) && in_match()) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        request_step(delta < 0 ? 1 : -1);
        return 0;
    }
    // Ctrl state from the message stream itself: with slow (software-rendered) frames
    // GetKeyState(VK_CONTROL) was already "up" when the queued PageDown got here.
    if (msg == WM_KEYDOWN && wp == VK_CONTROL) g_ctrl = 1;
    if (msg == WM_KEYUP && wp == VK_CONTROL) g_ctrl = 0;
    if (msg == WM_KILLFOCUS) g_ctrl = 0;
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && (wp == VK_NEXT || wp == VK_PRIOR) &&
        (g_ctrl || (GetKeyState(VK_CONTROL) & 0x8000)) && in_match()) {
        if (msg == WM_KEYDOWN) request_step(wp == VK_NEXT ? 1 : -1);
        return 0;
    }
    return CallWindowProcA(g_old_proc, h, msg, wp, lp);
}

static void read_settings(void);

#ifdef WL_ZOOM_PERF
// Test builds only (make CFLAGS+=-DWL_ZOOM_PERF): average frame time per zoom step in the log.
static LARGE_INTEGER g_pf_freq, g_pf_last;
static double g_pf_sum, g_pf_draw;
static int g_pf_n, g_pf_step = -1;
static void perf_tick(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!g_pf_freq.QuadPart) QueryPerformanceFrequency(&g_pf_freq);
    if (g_pf_step != g_step) { g_pf_step = g_step; g_pf_n = 0; g_pf_sum = g_pf_draw = 0; g_pf_last.QuadPart = 0; }
    if (g_pf_last.QuadPart) {
        g_pf_sum += (double)(now.QuadPart - g_pf_last.QuadPart) * 1000.0 / (double)g_pf_freq.QuadPart;
        if (++g_pf_n == 64) {
            wl_log("zoom perf: %.1f%% frame %.1f ms, map draw (CPU) %.1f ms (avg of 64)", g_s * 100.0f,
                   g_pf_sum / 64, g_pf_draw / 64);
            g_pf_n = 0; g_pf_sum = 0; g_pf_draw = 0;
        }
    }
    g_pf_last = now;
}
// Sampling profiler of the main thread (perf builds): 4 s after a zoom step, 8 s of samples every
// ~1 ms; key = EIP when inside the exe, else the first exe return address on the stack | 0x80000000.
static HANDLE g_prof_th;
#define PK 4096
static DWORD g_pk[PK], g_pc[PK];
static void prof_add(DWORD k) {
    DWORD h = (k * 2654435761u) & (PK - 1);
    for (int i = 0; i < PK; i++) {
        DWORD j = (h + i) & (PK - 1);
        if (g_pk[j] == k || !g_pc[j]) { g_pk[j] = k; g_pc[j]++; return; }
    }
}
static DWORD WINAPI prof_thread(LPVOID a) {
    (void)a;
    for (;;) {
        Sleep(500);
        LONG step = g_prof_req;
        if (step < 0) continue;
        Sleep(4000);
        if (g_prof_req != step) continue;
        memset(g_pk, 0, sizeof g_pk); memset(g_pc, 0, sizeof g_pc);
        int total = 0;
        DWORD t0 = GetTickCount();
        while (GetTickCount() - t0 < 8000) {
            CONTEXT c; ZeroMemory(&c, sizeof c); c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            if (SuspendThread(g_prof_th) == (DWORD)-1) break;
            if (GetThreadContext(g_prof_th, &c)) {
                DWORD k = c.Eip;
                if (k < 0x401000 || k >= 0x9ac000) {
                    DWORD *sp = (DWORD *)c.Esp; k = 1;
                    DWORD chain[10]; int nc = 0;
                    for (int i = 0; i < 4096 && nc < 10; i++) {
                        if (IsBadReadPtr(sp + i, 4)) break;
                        if (sp[i] >= 0x401000 && sp[i] < 0x9ac000) { if (!nc) k = sp[i] | 0x80000000u; chain[nc++] = sp[i]; }
                    }
                    static int dumped;
                    if (k == (0x451021 | 0x80000000u) && dumped < 6 && nc == 10) {
                        dumped++;
                        ResumeThread(g_prof_th);
                        wl_log("  chain %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", chain[0], chain[1],
                               chain[2], chain[3], chain[4], chain[5], chain[6], chain[7], chain[8], chain[9]);
                        SuspendThread(g_prof_th);
                    }
                }
                prof_add(k); total++;
            }
            ResumeThread(g_prof_th);
            Sleep(1);
        }
        wl_log("zoom PROFILE at %.1f%%: %d samples", g_steps[step] * 100.0f, total);
        for (int n = 0; n < 40; n++) {
            int best = -1;
            for (int i = 0; i < PK; i++) if (g_pc[i] && (best < 0 || g_pc[i] > g_pc[best])) best = i;
            if (best < 0) break;
            wl_log("  %08lx %lu", g_pk[best], g_pc[best]);
            g_pc[best] = 0;
        }
        if (g_prof_req == step) g_prof_req = -1;
    }
    return 0;
}
static void prof_start(void) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\zoomprof", g_wl.root);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;   // only with <root>\zoomprof
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_prof_th,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
    CloseHandle(CreateThread(NULL, 0, prof_thread, NULL, 0, NULL));
}
#endif

// Slot 15 (draw), 0x86d150 __thiscall(view), plain ret. Tracks which view is the match's view:
// a new match (new view) starts at 100% and puts the terrain surfaces back to full size.
static void __fastcall draw_hook(void *view, void *edx) {
    (void)edx;
    if (view == main_view()) {
        if (view != g_view) {
            g_view = view;
            g_step = g_want = BASE_STEP; g_s = 1.0f;
            wl_zoom_skip_outline = 0;
            g_label_time = 0;
            read_settings();   // zoom_max may have changed on the Mods screen
            build_steps(view);
            memcpy(g_rect, (char *)view + 0xb8, sizeof g_rect);
            g_have_rect = 1;
            void *ds = *(void **)DRAW_SYSTEM_PTR;
            if (ds && !unscaled(g_rt_s)) make_terrain_rt(ds, 1.0f);
            wl_log("zoom: map view %p rect %d,%d %dx%d", view, g_rect[0], g_rect[1], g_rect[2], g_rect[3]);
        }
        if (!g_hwnd) {
            void *game = *(void **)GAME_PTR;
            HWND h = game ? *(HWND *)((char *)game + 0x10) : NULL;
            if (h && IsWindow(h)) {
                g_hwnd = h;
                g_old_proc = (WNDPROC)SetWindowLongPtrA(h, GWLP_WNDPROC, (LONG_PTR)zoom_proc);
                wl_log("zoom: input hooked on window %p", (void *)h);
            }
        }
        zoom_settle();
#ifdef WL_ZOOM_PERF
        perf_tick();
#endif
    } else if (!unscaled(g_rt_s)) {
        // Another view of this class (scenario editor, ...) draws after a zoomed match:
        // the terrain surfaces must have the full size again.
        void *ds = *(void **)DRAW_SYSTEM_PTR;
        if (ds) make_terrain_rt(ds, 1.0f);
    }
#ifdef WL_ZOOM_PERF
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    o_draw(view);
    QueryPerformanceCounter(&t1);
    if (view == g_view && g_pf_freq.QuadPart)
        g_pf_draw += (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)g_pf_freq.QuadPart;
#else
    o_draw(view);
#endif
}

// ---- install ---------------------------------------------------------------------------------
static const struct { int slot; DWORD expect; } k_slots[] = {
    { 1, 0x87d8b0 }, { 3, 0x484870 }, { 15, 0x86d150 }, { 9, 0x8857c0 }, { 27, 0x4841a0 }, { 28, 0x4842d0 },
    { 29, 0x885e50 }, { 30, 0x4840b0 },
};

static int patch_slot(DWORD vt, int slot, void *fn, void **orig) {
    void **p = (void **)vt + slot;
    DWORD old;
    if (!VirtualProtect(p, 4, PAGE_READWRITE, &old)) return 0;
    *orig = *p;
    *p = fn;
    VirtualProtect(p, 4, old, &old);
    return 1;
}

static int call_target_ok(DWORD at, DWORD target) {
    BYTE *p = (BYTE *)at;
    return p[0] == 0xE8 && at + 5 + *(LONG *)(p + 1) == target;
}

static void read_settings(void) {
    g_min_pct = -1;
    for (int i = 0; i < g_wl.listed_count; i++) {
        const WlMod *m = &g_wl.mods[i];
        if (_stricmp(m->id, "WololoaderBase") != 0) continue;
        static WlSetting set[WL_MAX_SETTINGS];
        int n = wl_settings_load(m, set, WL_MAX_SETTINGS);
        for (int k = 0; k < n; k++) {
            if (strcmp(set[k].id, "zoom_max") != 0) continue;
            // choice "Far (smooth)" / "Whole map (slow)" / "25%" / "50%" / "75%", or a number of percent
            const char *c = set[k].type == WL_SET_CHOICE ? set[k].choices[set[k].choice] : "";
            if (set[k].type == WL_SET_NUMBER) g_min_pct = (int)set[k].num;
            else if (!_strnicmp(c, "Whole", 5)) g_min_pct = 0;
            else if (atoi(c) > 0) g_min_pct = atoi(c);
            else g_min_pct = -1;
            if (g_min_pct >= 100) g_min_pct = -1;
            if (g_min_pct < -1) g_min_pct = -1;
        }
    }
}

void wl_install_zoom(void) {
    static const DWORD rt_calls[] = { 0x452749, 0x45619e };
    static const DWORD size_calls[] = { 0x879300, 0x87930e, 0x879333, 0x879344 };
    static const DWORD cursor_calls[] = { 0x86d228, 0x86d7c9, 0x8766cf, 0x879ff0, 0x87aa86 };
    static const DWORD vp_calls[] = { 0x85d751, 0x85d7ac };
    static const BYTE vp_op[6] = { 0xff, 0x91, 0xbc, 0x00, 0x00, 0x00 };
    static const BYTE zf_op[8] = { 0xc7, 0x44, 0x24, 0x0c, 0x00, 0x00, 0x7a, 0x44 };
    static const BYTE zn_op[8] = { 0xc7, 0x44, 0x24, 0x08, 0x00, 0x00, 0x00, 0x00 };
    for (int i = 0; i < 2; i++) if (!call_target_ok(rt_calls[i], 0x452eb0)) goto bad;
    for (int i = 0; i < 4; i++) if (!call_target_ok(size_calls[i], 0x483d10)) goto bad;
    for (int i = 0; i < 5; i++) if (!call_target_ok(cursor_calls[i], 0x540960)) goto bad;
    for (int i = 0; i < 2; i++) if (memcmp((void *)vp_calls[i], vp_op, 6) != 0) goto bad;
    if (!call_target_ok(0x879e83, 0x85d480)) goto bad;
    if (memcmp((void *)0x85d685, zf_op, 8) != 0 || memcmp((void *)0x85d68d, zn_op, 8) != 0) goto bad;
    if (!chunk_list_ok()) goto bad;
    if (!outline_ok()) goto bad;
    if (!call_target_ok(0x4839fb, 0x485840)) goto bad;
    for (int i = 0; i < (int)(sizeof k_slots / sizeof k_slots[0]); i++) {
        DWORD v = (DWORD)((void **)VT_MAIN_VIEW)[k_slots[i].slot];
        if (v != k_slots[i].expect) {
            wl_log("zoom: view slot %d is %08lx, expected %08lx", k_slots[i].slot, v, k_slots[i].expect);
            goto bad;
        }
    }
    read_settings();
#ifdef WL_ZOOM_PERF
    prof_start();
#endif
    g_depth_ok = 1;
    relocate_chunk_list();
    patch_slot(VT_MAIN_VIEW, 1, set_rect_hook, (void **)&o_set_rect);
    patch_slot(VT_MAIN_VIEW, 3, hit_hook, (void **)&o_hit);
    patch_slot(VT_MAIN_VIEW, 15, draw_hook, (void **)&o_draw);
    patch_slot(VT_MAIN_VIEW, 9, tip_hook, (void **)&o_tip);
    patch_slot(VT_MAIN_VIEW, 27, down_hook, (void **)&o_down);
    patch_slot(VT_MAIN_VIEW, 28, move_hook, (void **)&o_move);
    patch_slot(VT_MAIN_VIEW, 29, up_hook, (void **)&o_up);
    patch_slot(VT_MAIN_VIEW, 30, btn30_hook, (void **)&o_btn30);
    for (int i = 0; i < 2; i++) wl_patch_call(rt_calls[i], terrain_rt_call, 5);
    for (int i = 0; i < 4; i++) wl_patch_call(size_calls[i], root_size_call, 5);
    for (int i = 0; i < 5; i++) wl_patch_call(cursor_calls[i], cursor_pos_call, 5);
    for (int i = 0; i < 2; i++) wl_patch_call(vp_calls[i], terrain_set_viewport, 6);
    wl_patch_call(0x879e83, terrain_draw_call, 5);
    wl_patch_call(0x4839fb, layout_call, 5);
    {   // jmp rel32 to the outline stub + 5 nops over the 10-byte test at 0x880369
        BYTE *p = (BYTE *)0x880369;
        DWORD old;
        if (VirtualProtect(p, 10, PAGE_EXECUTE_READWRITE, &old)) {
            p[0] = 0xE9;
            *(DWORD *)(p + 1) = (DWORD)wl_zoom_outline_stub - 0x880369 - 5;
            memset(p + 5, 0x90, 5);
            VirtualProtect(p, 10, old, &old);
            FlushInstructionCache(GetCurrentProcess(), p, 10);
        }
    }
    // The label: GameScreen paint, chained after uikit.c (installed before us in main.c). Without it
    // (slot not 0x6c2e40 and not one of our hooks) the zoom still works, only without the label.
    {
        void *cur = ((void **)VT_GAME_SCREEN)[20];
        HMODULE self = NULL;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)wl_install_zoom, &self);
        MEMORY_BASIC_INFORMATION mbi;
        int ours = self && VirtualQuery(cur, &mbi, sizeof mbi) && mbi.AllocationBase == (void *)self;
        if ((DWORD)cur == 0x6c2e40 || ours) patch_slot(VT_GAME_SCREEN, 20, paint_hook, (void **)&o_paint);
        else wl_log("zoom: GameScreen paint slot is %p, no zoom label", cur);
    }
    wl_log("zoom: installed (Ctrl+wheel, Ctrl+PageDown/PageUp; furthest: %s)",
           g_min_pct < 0 ? "far" : g_min_pct ? "from setting" : "whole map");
    return;
bad:
    wl_log("zoom: call sites not as expected, zoom off");
}
