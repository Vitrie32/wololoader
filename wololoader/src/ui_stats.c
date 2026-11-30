// ui_stats: a game mode's own numbers (Game.SetModeStats, modestats.c) as a 7th tab on the
// game's end-of-game statistics screen ("Achievements", class AchievementsScreen).
//
// The tab reuses the screen's own widgets, so it looks exactly like the game's tabs:
//  - tab art: the SLP frame of a game tab, drawn one tab step right of "Timeline";
//  - tab title: a TextPanel made with the same factory call and font as the game's tab labels;
//  - table: the game's own grid (title label, 8 column headers, 8 cells per player row, the
//    status line under the table), filled with our texts after the game laid out its first
//    tab ("Score"). The game's tab switch rewrites all of it, so leaving our tab needs nothing.
//
// Addresses (AoK HD.exe 5.8, verified in the disassembly 2026-11-28, see re/FINDINGS.md
// "Statistics screen"):
//   0x69dae0 AchievementsScreen ctor, thiscall(this, a, b) ret 8, returns this (mov eax,ebx at
//            0x69f3da). Two callers, both `call rel32` (5 bytes): 0x54394f and 0x663979. We
//            patch those calls (no detour) and patch the new screen's vtable after the ctor.
//   0x9d3ae4 AchievementsScreen vtable (59 slots, RTTI at [-1]); size 0x788 (dtor 0x69f570).
//            slot 15 (+0x3c) draw 0x69f800 thiscall(this) ret;
//            slot 27 (+0x6c) mouse down 0x69fcf0 thiscall(btn, x, y, a, b) ret 0x14;
//            slot 28 (+0x70) mouse move 0x69fe00 thiscall(x, y, a, b) ret 0x10.
//   0x6a08e0 set tab: thiscall(this, int tab 1..6, 7 = close) ret 4. Writes [this+0x27c] = tab.
//   0x6a0710 tab click sound: thiscall(this), tail-jumps to [[this+0x720]]->vtbl[2].
//   0x45a560 draw SLP frame: thiscall(slp, surface, x, y, frame, 0, 0xada164) ret 0x18
//            (slp = [this+0x714], surface = [this+0xc]; tab i art = frame 2i selected / 2i+1).
//   0x450820 / 0x451530 lock / unlock the draw surface: thiscall(surface, "scr_ach::draw" 0x9d3c90)
//            ret 4 (lock returns nonzero when drawing is possible), around every SLP draw.
//   0x69f600 / 0x69f630 cdecl(int) -> int: 800x600 layout x / y to pixels (x*1025/800+171,
//            y*768/600), the same the draw code uses for the tab art.
//   0x48fe60 TextPanel factory thiscall(screen; screen, TextPanel **out, text, x, y, w, h, font,
//            f24, f28, f2c) ret 0x2c; tab labels: (0x50 + i*0x6c, 0x217, 0x64, 0x3c, font 0xb, 1,1,1)
//            then 0x4951d0(0,0,0) ret 0xc, 0x4849d0() ret, vtbl[4](1) (ctor 0x69e6a0..0x69e7db).
//   0x4971c0 TextPanel colours thiscall(panel, const Color *main, const Color *shadow) ret 8;
//            normal {0xada508} / {0xada500}, hover/selected main {0xada8b8} (0x6a0720).
//   TextPanel slot 54 (+0xd8) SetText(text, 0, 0, 0) ret 0x10; slot 4 (+0x10) set visible ret 4;
//   Panel slot 3 (+0xc) 0x484870 hit test thiscall(x, y, char) ret 0xc (rect +0xb8..+0xc4).
// Screen fields (from 0x6a08e0 / 0x69f800 / 0x69fe00):
//   +0x27c current tab, +0x280 number of cell columns shown, +0x2d0 title label ("Score"),
//   +0x298 + (col + row*8)*8 "best value" glow flags (rows 1..8: 0x2d8..0x4d7),
//   +0x558 + i*4 the 6 tab labels, +0x558 + (row*8 + col)*4 cell labels (row = player 1..8),
//   +0x6e0 + col*4 column headers, +0x700 status line, +0x73c row count (players + 1).
#include "wololoader.h"
#include "modestats.h"
#include <stdio.h>
#include <string.h>

#define ADDR_ACH_CTOR       0x69dae0
#define ADDR_ACH_CALL_1     0x54394f
#define ADDR_ACH_CALL_2     0x663979
#define ACH_VTBL            0x9d3ae4
#define VT_SLOTS            59
#define VT_DRAW             15
#define VT_MOUSE_DOWN       27
#define VT_MOUSE_MOVE       28
#define ADDR_SET_TAB        0x6a08e0
#define ADDR_TAB_SOUND      0x6a0710
#define ADDR_DRAW_FRAME     0x45a560
#define ADDR_LAYOUT_X       0x69f600
#define ADDR_LAYOUT_Y       0x69f630
#define ADDR_LABEL_NEW      0x48fe60
#define ADDR_LABEL_ALIGN    0x4951d0
#define ADDR_LABEL_NOTIFY   0x4849d0
#define ADDR_LABEL_COLORS   0x4971c0
#define COLOR_NORMAL        0xada508
#define COLOR_SHADOW        0xada500
#define COLOR_HOT           0xada8b8
#define DRAW_COLOR_ARG      0xada164
#define ADDR_SURFACE_LOCK   0x450820   // thiscall(surface, const char *tag) ret 4, nonzero = locked
#define ADDR_SURFACE_UNLOCK 0x451530   // thiscall(surface, const char *tag) ret 4
#define ADDR_DRAW_TAG       0x9d3c90   // "scr_ach::draw", the tag the screen's own draw uses

#define OFF_TAB             0x27c
#define OFF_NCOLS           0x280
#define OFF_TITLE           0x2d0
#define OFF_GLOW_ROWS       0x2d8   // row 1 col 0 .. row 8 col 7, 8 bytes each
#define GLOW_ROWS_SIZE      0x200
#define OFF_TAB_LABELS      0x558
#define OFF_CELLS           0x558   // + (row*8 + col)*4, row >= 1
#define OFF_HEADERS         0x6e0
#define OFF_STATUS          0x700
#define OFF_SLP_TABS        0x714
#define OFF_ROWS            0x73c

#define OUR_TAB             8       // not 1..7: the game draws all six tabs unselected
#define TAB_X               0x2da   // Timeline tab art x 0x26e + one step 0x6c (800x600 layout)
#define TAB_Y               0x209   // art y of the middle tabs
#define TAB_FRAME_SEL       2       // "Military" art: 2 selected, 3 not
#define LABEL_X             (0x50 + 6 * 0x6c)
#define LABEL_Y             0x217
#define LABEL_W             0x64
#define LABEL_H             0x3c
#define LABEL_FONT          0xb

typedef void *(__thiscall *AchCtor_t)(void *self, void *a, void *b);
typedef void (__thiscall *Draw_t)(void *self);
typedef int (__thiscall *MouseDown_t)(void *self, int btn, int x, int y, int a, int b);
typedef int (__thiscall *MouseMove_t)(void *self, int x, int y, int a, int b);
typedef void (__thiscall *SetTab_t)(void *self, int tab);
typedef void (__thiscall *TabSound_t)(void *self);
typedef void (__thiscall *DrawFrame_t)(void *slp, void *surface, int x, int y, int frame, int z, void *col);
typedef int (__cdecl *Layout_t)(int v);
typedef int (__thiscall *SurfaceLock_t)(void *surface, const char *tag);
typedef void (__thiscall *SurfaceUnlock_t)(void *surface, const char *tag);
typedef void (__thiscall *LabelNew_t)(void *screen, void *screen2, void **out, const char *text,
                                      int x, int y, int w, int h, int font, int f24, int f28, int f2c);
typedef void (__thiscall *LabelAlign_t)(void *label, int a, int b, int c);
typedef void (__thiscall *LabelNotify_t)(void *label);
typedef void (__thiscall *LabelColors_t)(void *label, const void *main, const void *shadow);
typedef void (__thiscall *SetText_t)(void *panel, const char *text, int z0, int z1, int z2);
typedef void (__thiscall *SetVisible_t)(void *panel, int visible);
typedef char (__thiscall *HitTest_t)(void *panel, int x, int y, char flag);

static void *g_vtable_block[VT_SLOTS + 1];   // [0] = RTTI locator (dynamic_cast reads vtable[-1])
#define g_vtable (g_vtable_block + 1)
static Draw_t g_orig_draw;
static MouseDown_t g_orig_mouse_down;
static MouseMove_t g_orig_mouse_move;

static void *g_screen;      // the statistics screen our tab belongs to
static void *g_label;       // our tab's title label (a child of g_screen, freed with it)
static int g_hot;           // mouse over our tab

#define FIELD(s, off) (*(void **)((BYTE *)(s) + (off)))
#define IFIELD(s, off) (*(int *)((BYTE *)(s) + (off)))

static void set_text(void *panel, const char *text) {
    if (panel) ((SetText_t)(*(void ***)panel)[54])(panel, text ? text : "", 0, 0, 0);
}
static void set_visible(void *panel, int on) {
    if (panel) ((SetVisible_t)(*(void ***)panel)[4])(panel, on ? 1 : 0);
}
static int hit(void *panel, int x, int y) {
    return panel && ((HitTest_t)(*(void ***)panel)[3])(panel, x, y, 1) != 0;
}
static void label_colors(void *label, int hot) {
    if (label) ((LabelColors_t)ADDR_LABEL_COLORS)(label, (const void *)(hot ? COLOR_HOT : COLOR_NORMAL),
                                                   (const void *)COLOR_SHADOW);
}
static int ours_active(void *s) { return s == g_screen && g_label && IFIELD(s, OFF_TAB) == OUR_TAB; }

static int row_count(void *s) {
    int n = IFIELD(s, OFF_ROWS) - 1;   // rows 1..n (row 0 is Gaia, not shown)
    if (n < 0) n = 0;
    if (n > WL_MS_MAX_PLAYERS) n = WL_MS_MAX_PLAYERS;
    return n;
}

// Our tab selected: let the game lay out its "Score" tab (shows the player rows, headers,
// cells), then put our texts into its widgets.
static void select_ours(void *s) {
    const WlModeStats *ms = wl_modestats_get();
    ((SetTab_t)ADDR_SET_TAB)(s, 1);
    IFIELD(s, OFF_TAB) = OUR_TAB;
    memset((BYTE *)s + OFF_GLOW_ROWS, 0, GLOW_ROWS_SIZE);   // no "best value" stars
    int ncols = ms->ncols;
    if (ncols > WL_MS_MAX_COLS) ncols = WL_MS_MAX_COLS;
    IFIELD(s, OFF_NCOLS) = ncols;
    set_text(FIELD(s, OFF_TITLE), ms->title);
    for (int c = 0; c < WL_MS_MAX_COLS; c++) {
        void *h = FIELD(s, OFF_HEADERS + c * 4);
        set_text(h, c < ncols ? ms->cols[c] : "");
        set_visible(h, c < ncols);
    }
    int rows = row_count(s);
    for (int p = 1; p <= rows; p++) {
        for (int c = 0; c < WL_MS_MAX_COLS; c++) {
            void *cell = FIELD(s, OFF_CELLS + (p * 8 + c) * 4);
            set_text(cell, c < ncols && ms->has_row[p] ? ms->cell[p][c] : "");
            set_visible(cell, c < ncols);
        }
    }
    set_text(FIELD(s, OFF_STATUS), ms->summary);
}

static void __fastcall on_draw(void *s, void *edx) {
    (void)edx;
    g_orig_draw(s);
    void *slp = FIELD(s, OFF_SLP_TABS);
    if (s != g_screen || !g_label || !slp) return;
    int frame = TAB_FRAME_SEL + (ours_active(s) ? 0 : 1);
    int y = ((Layout_t)ADDR_LAYOUT_Y)(TAB_Y);
    int x = ((Layout_t)ADDR_LAYOUT_X)(TAB_X);
    // The surface must be locked around SLP drawing like the game's draw does (without it
    // the span blitter writes through a NULL row pointer: crash 0x458cb9, 2026-11-28).
    void *surface = FIELD(s, 0xc);
    if (!surface || !((SurfaceLock_t)ADDR_SURFACE_LOCK)(surface, (const char *)ADDR_DRAW_TAG)) return;
    ((DrawFrame_t)ADDR_DRAW_FRAME)(slp, surface, x, y, frame, 0, (void *)DRAW_COLOR_ARG);
    ((SurfaceUnlock_t)ADDR_SURFACE_UNLOCK)(surface, (const char *)ADDR_DRAW_TAG);
}

static int __fastcall on_mouse_down(void *s, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx;
    if (s == g_screen && g_label && (char)btn == 1 && hit(g_label, x, y) && !ours_active(s)) {
        select_ours(s);
        ((TabSound_t)ADDR_TAB_SOUND)(s);
    }
    return g_orig_mouse_down(s, btn, x, y, a, b);
}

static int __fastcall on_mouse_move(void *s, void *edx, int x, int y, int a, int b) {
    (void)edx;
    int r = g_orig_mouse_move(s, x, y, a, b);
    if (s != g_screen || !g_label) return r;
    const WlModeStats *ms = wl_modestats_get();
    int hot = hit(g_label, x, y);
    if (hot != g_hot) { label_colors(g_label, hot); g_hot = hot; }
    if (hot) {
        set_text(FIELD(s, OFF_STATUS), ms->summary[0] ? ms->summary : ms->title);
    } else if (ours_active(s) && ms->summary[0]) {
        // The game clears the status line on every move (and shows a tab's help over a tab):
        // keep the mode's summary there while our tab is open.
        int over_tab = 0;
        for (int i = 0; i < 6 && !over_tab; i++) over_tab = hit(FIELD(s, OFF_TAB_LABELS + i * 4), x, y);
        if (!over_tab) set_text(FIELD(s, OFF_STATUS), ms->summary);
    }
    return r;
}

static void *__fastcall ach_ctor(void *self, void *edx, void *a, void *b) {
    (void)edx;
    void *s = ((AchCtor_t)ADDR_ACH_CTOR)(self, a, b);
    const WlModeStats *ms = wl_modestats_get();
    if (!s || !ms->set) return s;
    if (*(DWORD *)s != ACH_VTBL) {
        wl_log("modestats: statistics screen has vtable %08lx, tab not added", *(DWORD *)s);
        return s;
    }
    *(void **)s = g_vtable;
    g_screen = s;
    g_label = NULL;
    g_hot = 0;
    void *label = NULL;
    ((LabelNew_t)ADDR_LABEL_NEW)(s, s, &label, "", LABEL_X, LABEL_Y, LABEL_W, LABEL_H, LABEL_FONT, 1, 1, 1);
    if (!label) { wl_log("modestats: tab label not created"); return s; }
    set_text(label, ms->title);
    ((LabelAlign_t)ADDR_LABEL_ALIGN)(label, 0, 0, 0);
    ((LabelNotify_t)ADDR_LABEL_NOTIFY)(label);
    set_visible(label, 1);
    g_label = label;
    wl_log("modestats: '%s' tab added to the statistics screen (%d columns)", ms->title, ms->ncols);
    return s;
}

void wl_install_mode_stats(void) {
    wl_script_set_mode_stats_fn(wl_modestats_lua_set);   // the Lua API works even if the tab cannot be added
    // Both call sites must still be `call 0x69dae0` (E8 rel32), else leave the screen alone.
    const DWORD sites[2] = { ADDR_ACH_CALL_1, ADDR_ACH_CALL_2 };
    for (int i = 0; i < 2; i++) {
        BYTE *p = (BYTE *)sites[i];
        if (p[0] != 0xE8 || sites[i] + 5 + *(DWORD *)(p + 1) != ADDR_ACH_CTOR) {
            wl_log("modestats: unexpected bytes at %08lx, statistics tab disabled", sites[i]);
            return;
        }
    }
    memcpy(g_vtable_block, (void *)(ACH_VTBL - 4), sizeof g_vtable_block);
    g_orig_draw = (Draw_t)g_vtable[VT_DRAW];
    g_orig_mouse_down = (MouseDown_t)g_vtable[VT_MOUSE_DOWN];
    g_orig_mouse_move = (MouseMove_t)g_vtable[VT_MOUSE_MOVE];
    g_vtable[VT_DRAW] = (void *)on_draw;
    g_vtable[VT_MOUSE_DOWN] = (void *)on_mouse_down;
    g_vtable[VT_MOUSE_MOVE] = (void *)on_mouse_move;
    wl_patch_call(ADDR_ACH_CALL_1, (void *)ach_ctor, 5);
    wl_patch_call(ADDR_ACH_CALL_2, (void *)ach_ctor, 5);
}
