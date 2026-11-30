// Main menu Wololoader sign: a purple Wololoader banner on an iron arm and a wooden board
// with "WOLOLOADER", the version, the mod count, the icons of the loaded mods and
// "What's new?" (click: changelog / update window, changelog.c). Bottom left, on the free
// cobblestones between the Exit sign, Options, Mods and the game's "Version" text.
//
// Detours MainMenuScreen::MainMenuScreen (0x6e0c30) and, after the original constructor ran,
// adds image panels (DrawablePanel, recipe of ui_mods.c / uiart.c, FINDINGS "DrawablePanel"):
//  - the sign picture ui\menu_board.png (+ _hover), drawn by tools/make_menu_board.py from
//    Wololoader's own art at 2x and scaled here (WIC) to the sign's pixel size;
//  - one picture with the texts, drawn here with uiart (our fonts, real pixel size);
//  - the mod icons (iconcache.c wl_icon_scaled).
// Clicks and hover: MainMenuScreen vtable (0x9d66a8) slots 27 (mouse down) and 28 (mouse move)
// hold the ScreenPanel handlers 0x4907c0 / 0x490800 (checked in .rdata 2026-11-30, same as
// ScreenPanel vtable 0x9b24ac that ui_mods.c hooks; FINDINGS "ScreenPanel mouse slots").
// The window is opened from MainMenuScreen::tick (slot 17), outside the input dispatch.
//
// Position on any screen shape (4:3 too): the game lays its buttons out from main-menu.json
// (1366x768 design units). We read the Exit button's real pixel rect and derive the same
// design -> pixel transform from it, then place the sign with ONE scale (the smaller axis),
// so it never grows out of its slot or gets stretched.
#include "modsettings.h"
#include "wololoader.h"
#include "modsync.h"
#include "uiart.h"
#include "uilook.h"
#include <stdio.h>
#include <string.h>

#define ADDR_MAINMENU_CTOR   0x6e0c30  // __thiscall(this, a, b), ret 8
#define ADDR_MAINMENU_VTBL   0x9d66a8
#define VT_TICK              17        // MainMenuScreen::tick 0x6e8bb0 (or autostart.c's hook), plain ret
#define VT_MOUSE_DOWN        27        // 0x4907c0 thiscall(btn, x, y, a, b) ret 0x14
#define VT_MOUSE_MOVE        28        // 0x490800 thiscall(x, y, a, b) ret 0x10
#define ADDR_SCREEN_MOUSE_DOWN 0x4907c0
#define ADDR_SCREEN_MOUSE_MOVE 0x490800

// Main menu buttons: ref_ptr at screen + id*0xc + 0x298 (ctor 0x6e8430 / 0x6e7da0), class
// ButtonDrawableControlPanel (vtable 0x9b1534). Exit = id 6. Panel pixel rect +0xb8..+0xc4.
#define MENU_BUTTON_BASE     0x298
#define MENU_BUTTON_STRIDE   0xc
#define BUTTON_EXIT          6
#define BUTTON_VTBL          0x9b1534
#define PANEL_RECT           0xb8
// Exit ButtonRect in main-menu.json (design units).
#define EXIT_X 174
#define EXIT_Y 631
#define EXIT_W 230
#define EXIT_H 137

// The sign in design units (make_menu_board.py W, H, BOARD, INNER).
#define BOARD_X 408
#define BOARD_Y 580
#define BOARD_W 250
#define BOARD_H 138
#define INNER_X 70
#define INNER_Y 58
#define INNER_W 170
#define INNER_H 70
#define ICON_SIZE 18
#define ICON_GAP  4
#define MAX_ICONS 7

#define ADDR_GAME_NEW             0x8d47df  // game's operator new (cdecl)
#define ADDR_LOADER_CHAIN         0xada9f4  // [ptr] ui::ImageFileDrawableLoader
#define ADDR_LOAD_PNG             0x49f1f0  // thiscall(chain, &out, path), ret 8
#define ADDR_DRAWABLE_PANEL_CTOR  0x47a5d0  // thiscall(mem, parent, rect[4], drawable), ret 0xc
#define DRAWABLE_PANEL_SIZE       0x134

typedef void *(__thiscall *MainMenuCtor_t)(void *self, void *a, void *b);
typedef void (__thiscall *MenuTick_t)(void *self);
typedef int (__thiscall *MouseDown_t)(void *self, int btn, int x, int y, int a, int b);
typedef int (__thiscall *MouseMove_t)(void *self, int x, int y, int a, int b);
typedef void *(__cdecl *GameNew_t)(unsigned size);
typedef void (__thiscall *LoadPng_t)(void *chain, void **out, const char *path);
typedef void *(__thiscall *DrawablePanelCtor_t)(void *mem, void *parent, const int rect[4], void *drawable);
typedef void (__thiscall *DrawableSetFit_t)(void *drawable, const int *mode);

static MainMenuCtor_t g_orig_ctor;
static MenuTick_t g_orig_tick;
static MouseDown_t g_orig_mouse_down;
static MouseMove_t g_orig_mouse_move;
static char g_label[256];
static char g_default_label[256];  // the label we made; other code (hotreload) may replace it
static volatile LONG g_label_clicked;
static int g_update_shown;    // the label already names the update

// The sign on the current main menu. Only touched while that main menu exists: it is made by
// the ctor hook, and wl_menu_set_label is only called from the Mods screen (hotreload.c),
// which sits on top of the main menu.
static void *g_screen;
static void *g_pic[2];        // sign picture: normal, hover
static void *g_txt[2];        // texts: normal, hover
static int g_rect[4];         // sign pixel rect (click / hover area)
static float g_s = 1.0f;      // design -> pixel scale of the sign
static int g_hover;

static void compose_label(void) {
    const char *upd = wl_update_version();
    char line2[96];
    if (upd) snprintf(line2, sizeof line2, "Update v%s available \xe2\x80\xba", upd);
    else if (wl_mp_rehearsal()) snprintf(line2, sizeof line2, "MP rehearsal \xc2\xb7 what's new? \xe2\x80\xba");
    else snprintf(line2, sizeof line2, "What's new? \xe2\x80\xba");
    if (g_wl_vanilla)
        snprintf(g_label, sizeof g_label, "Wololoader v%s \xc2\xb7 Vanilla\n%s", WOLOLOADER_VERSION, line2);
    else
        snprintf(g_label, sizeof g_label, "Wololoader v%s \xc2\xb7 %d mod%s\n%s",
                 WOLOLOADER_VERSION, g_wl.mod_count, g_wl.mod_count == 1 ? "" : "s", line2);
    lstrcpynA(g_default_label, g_label, sizeof g_default_label);
}

// Texts from other code ("Wololoader v0.7.3 - reload error (restart game)") are one line:
// break after the version.
static void two_lines(char *t) {
    if (strchr(t, '\n')) return;
    char *sep = strstr(t, " - ");
    if (sep) memmove(sep + 1, sep + 3, strlen(sep + 3) + 1), *sep = '\n';
}

// Line 1 without the "Wololoader " prefix (the board already says WOLOLOADER).
static void split_label(char *l1, char *l2) {
    const char *t = g_label;
    if (strncmp(t, "Wololoader ", 11) == 0) t += 11;
    lstrcpynA(l1, t, 256);
    char *nl = strchr(l1, '\n');
    if (nl) { *nl = 0; lstrcpynA(l2, nl + 1, 256); } else l2[0] = 0;
}

// Image panel at a pixel rect (no ScaleRect: our rects are already pixels). The picture must
// already have the rect's pixel size: neither fit mode 1 nor "stretch" mode 3 changed the
// drawn size in game (2026-11-30), the drawable is drawn at its natural size.
static void *panel_at(void *screen, const char *png, int x, int y, int w, int h) {
    void *chain = *(void **)ADDR_LOADER_CHAIN;
    if (!chain || !png || GetFileAttributesA(png) == INVALID_FILE_ATTRIBUTES) {
        wl_log("menu: picture %s missing", png ? png : "(null)");
        return NULL;
    }
    void *d = NULL;
    ((LoadPng_t)ADDR_LOAD_PNG)(chain, &d, png);
    if (!d) return NULL;
    int mode[3] = { 3, 1, 1 };
    ((DrawableSetFit_t)(*(void ***)d)[3])(d, mode);
    int rect[4] = { x, y, w, h };
    void *p = ((GameNew_t)ADDR_GAME_NEW)(DRAWABLE_PANEL_SIZE);
    if (!p) return NULL;
    memset(p, 0, DRAWABLE_PANEL_SIZE);
    ((DrawablePanelCtor_t)ADDR_DRAWABLE_PANEL_CTOR)(p, screen, rect, d);
    ua_hand_cursor(p);
    return p;
}

// Design (main-menu.json units) -> pixels, from the Exit button the game placed itself.
static void menu_transform(void *screen, float *sx, float *sy, float *ox, float *oy) {
    BYTE *s = screen;
    int cur_w = *(int *)(s + 0xc0), cur_h = *(int *)(s + 0xc4);
    *sx = (cur_w > 100 ? cur_w : 1366) / 1366.0f;
    *sy = (cur_h > 100 ? cur_h : 768) / 768.0f;
    *ox = *oy = 0;
    BYTE *slot = s + MENU_BUTTON_BASE + BUTTON_EXIT * MENU_BUTTON_STRIDE;
    for (int k = 0; k < 3; k++) {          // the panel pointer inside the ref_ptr
        BYTE *b = *(BYTE **)(slot + k * 4);
        if (!b || IsBadReadPtr(b, PANEL_RECT + 16) || *(DWORD *)b != BUTTON_VTBL) continue;
        int *r = (int *)(b + PANEL_RECT);
        float fx = r[2] / (float)EXIT_W, fy = r[3] / (float)EXIT_H;
        if (fx < 0.3f || fx > 4.0f || fy < 0.3f || fy > 4.0f) break;
        *sx = fx; *sy = fy;
        *ox = r[0] - EXIT_X * fx;
        *oy = r[1] - EXIT_Y * fy;
        wl_log("menu: exit button rect %d,%d %dx%d (ref_ptr +%d)", r[0], r[1], r[2], r[3], k * 4);
        return;
    }
    wl_log("menu: exit button not found, sign placed by screen size %dx%d", cur_w, cur_h);
}

// One picture with the dynamic texts for the board's dark panel (INNER_W x INNER_H).
static int draw_texts(int hover, int icons, int more, char *path, size_t cap) {
    char l1[256], l2[256];
    split_label(l1, l2);
    char key[600];
    snprintf(key, sizeof key, "menu-sign2|%d|%d|%d|%s|%s", hover, icons, more, l1, l2);
    if (ua_cache(key, path, cap)) return 1;
    UaCanvas *c = ua_new(INNER_W, INNER_H);
    if (!c) return 0;
    DWORD c1 = UA_RGB(236, 220, 186);
    int upd = l2[0] && strncmp(l2, "What's new", 10) != 0;
    DWORD c2 = hover ? UA_RGB(255, 226, 140) : (upd ? UA_RGB(255, 170, 70) : UA_RGB(214, 170, 84));
    float y1 = icons ? 2 : 10, y2 = icons ? 46 : 38;
    ua_text(c, UA_BODY_BOLD, 15, c1, 4, y1, INNER_W - 8, 18, UA_CENTER | UA_ELLIPSIS | UA_SHADOW, l1);
    ua_text(c, hover ? UA_BODY_BOLD : UA_ITALIC, 15, c2, 4, y2, INNER_W - 8, 20,
            UA_CENTER | UA_ELLIPSIS | UA_SHADOW, l2);
    if (more > 0) {
        char m[16];
        snprintf(m, sizeof m, "+%d", more);
        float row = icons * ICON_SIZE + (icons - 1) * ICON_GAP + ICON_GAP + 22;
        float x = (INNER_W - row) / 2 + icons * (ICON_SIZE + ICON_GAP);
        ua_text(c, UA_BODY_BOLD, 13, UA_RGB(214, 190, 150), x, 23, 24, ICON_SIZE, UA_LEFT | UA_VCENTER, m);
    }
    int ok = ua_save(c, path);
    ua_free(c);
    return ok;
}

static void set_hover(int h) {
    if (h == g_hover) return;
    g_hover = h;
    for (int i = 0; i < 2; i++) {
        if (g_pic[i] && g_pic[1]) ua_panel_visible(g_pic[i], i == h);
        if (g_txt[i] && g_txt[1]) ua_panel_visible(g_txt[i], i == h);
    }
}

// Builds the sign (again) on the main menu. Old panels of a rebuild are hidden; they belong to
// the screen and go away with it.
static void build_sign(void *screen) {
    for (int i = 0; i < 2; i++) {
        if (g_pic[i]) ua_panel_visible(g_pic[i], 0);
        if (g_txt[i]) ua_panel_visible(g_txt[i], 0);
        g_pic[i] = g_txt[i] = NULL;
    }
    g_hover = 0;
    g_rect[2] = g_rect[3] = 0;

    float sx, sy, ox, oy;
    menu_transform(screen, &sx, &sy, &ox, &oy);
    float s = sx < sy ? sx : sy;
    if (s < 0.55f) s = 0.55f;   // uiart draws nothing smaller than 0.5 (ua_set_scale)
    g_s = s;
    // Slot in pixels, the sign at one scale inside it: centred across, standing on the
    // slot's bottom (above the game's "Version" text).
    float slot_x = ox + BOARD_X * sx, slot_y = oy + BOARD_Y * sy;
    float slot_w = BOARD_W * sx, slot_h = BOARD_H * sy;
    int w = (int)(BOARD_W * s + 0.5f), h = (int)(BOARD_H * s + 0.5f);
    int x = (int)(slot_x + (slot_w - w) / 2 + 0.5f), y = (int)(slot_y + slot_h - h + 0.5f);
    g_rect[0] = x; g_rect[1] = y; g_rect[2] = w; g_rect[3] = h;
    wl_log("menu: sign at %d,%d %dx%d (scale %.3f x %.3f -> %.3f)", x, y, w, h, sx, sy, s);

    // The game draws a panel's picture at its own size whatever the fit mode (seen in game
    // 2026-11-30), so the 2x art is scaled to the exact pixel size first (WIC, iconcache.c).
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\ui\\menu_board.png", g_wl.root);
    g_pic[0] = panel_at(screen, wl_image_scaled(path, "menu_board", w, h), x, y, w, h);
    snprintf(path, sizeof path, "%s\\ui\\menu_board_hover.png", g_wl.root);
    g_pic[1] = panel_at(screen, wl_image_scaled(path, "menu_board_hover", w, h), x, y, w, h);
    if (g_pic[1]) ua_panel_visible(g_pic[1], 0);

    // Mod icons (enabled mods with an icon; the Base mod is Wololoader itself).
    const WlMod *list[MAX_ICONS];
    int n = 0, total = 0;
    if (!g_wl_vanilla) {
        for (int i = 0; i < g_wl.mod_count; i++) {
            const WlMod *m = &g_wl.mods[i];
            if (!m->enabled || !m->icon[0] || strcmp(m->id, "WololoaderBase") == 0) continue;
            if (GetFileAttributesA(m->icon) == INVALID_FILE_ATTRIBUTES) continue;
            total++;
            if (n < MAX_ICONS) list[n++] = m;
        }
    }
    int more = total - n;
    if (more > 0 && n == MAX_ICONS) { n--; more++; }   // room for the "+N"

    ua_fonts_load();
    ua_set_scale(s);
    int tx = x + (int)(INNER_X * s + 0.5f), ty = y + (int)(INNER_Y * s + 0.5f);
    int tw = (int)(INNER_W * s + 0.5f), th = (int)(INNER_H * s + 0.5f);
    for (int hv = 0; hv < 2; hv++) {
        if (draw_texts(hv, n, more, path, sizeof path))
            g_txt[hv] = panel_at(screen, path, tx, ty, tw, th);
    }
    if (g_txt[1]) ua_panel_visible(g_txt[1], 0);

    int isz = (int)(ICON_SIZE * s + 0.5f);
    float row = n * ICON_SIZE + (n > 0 ? (n - 1) * ICON_GAP : 0) + (more > 0 ? ICON_GAP + 22 : 0);
    float ix = (INNER_W - row) / 2;
    for (int i = 0; i < n; i++) {
        const char *png = wl_icon_scaled(list[i]->icon, list[i]->id, isz);
        int px = tx + (int)((ix + i * (ICON_SIZE + ICON_GAP)) * s + 0.5f);
        panel_at(screen, png, px, ty + (int)(23 * s + 0.5f), isz, isz);
    }
    char l1[256], l2[256];
    split_label(l1, l2);
    wl_log("menu: sign \"%s\" / \"%s\", %d icon(s) +%d", l1, l2, n, more);
}

static int in_sign(int x, int y) {
    // the banner's top left and the space above the board are transparent: use the cloth
    // and the board only (design units, make_menu_board.py BANNER / BOARD)
    if (!g_rect[2]) return 0;
    float dx = (x - g_rect[0]) / g_s, dy = (y - g_rect[1]) / g_s;
    if (dx >= 62 && dx < 248 && dy >= 32 && dy < 136) return 1;   // board
    if (dx >= 6 && dx < 56 && dy >= 6 && dy < 120) return 1;      // banner
    return 0;
}

static int __fastcall hook_mouse_down(void *self, void *edx, int btn, int x, int y, int a, int b) {
    (void)edx;
    if (btn == 1 && self == g_screen && in_sign(x, y)) {
        ul_snd_game(50301);
        InterlockedExchange(&g_label_clicked, 1);
        return 1;   // handled: the game's panels below do not get it
    }
    return g_orig_mouse_down(self, btn, x, y, a, b);
}

static int __fastcall hook_mouse_move(void *self, void *edx, int x, int y, int a, int b) {
    (void)edx;
    if (self == g_screen) {
        int h = in_sign(x, y);
        if (h && !g_hover) ul_snd_game(50338);
        set_hover(h);
    }
    return g_orig_mouse_move(self, x, y, a, b);
}

static void *__fastcall hook_mainmenu_ctor(void *self, void *edx, void *a, void *b) {
    (void)edx;
    void *r = g_orig_ctor(self, a, b);
    // Main menu appeared: close the loading window (fade out / delay if build error)
    wl_loadscreen_close();
    // Back at the main menu: a multiplayer lobby's host settings (mpcheck.c) end here and the
    // player's own mod settings return.
    if (wl_settings_session_clear()) {
        wl_script_refresh_settings();
        wl_basemod_reload();
        wl_content_checksum_invalidate();
        wl_log("mpcheck: back to the player's own mod settings");
    }
    // The dat (and so the mod build) is loaded before the main menu exists,
    // so a failed build is known here: say so instead of "N mods loaded".
    if (!g_wl_vanilla && g_wl_build_error[0])
        snprintf(g_label, sizeof g_label, "Wololoader v%s - mod build error (see Mods)", WOLOLOADER_VERSION);
    two_lines(g_label);
    BYTE *s = self;
    wl_log("MainMenuScreen %p cur=%dx%d ref=%dx%d", self, *(int *)(s + 0xc0), *(int *)(s + 0xc4),
           *(int *)(s + 0x130), *(int *)(s + 0x134));
    g_screen = self;
    g_pic[0] = g_pic[1] = g_txt[0] = g_txt[1] = NULL;   // panels of an older main menu are gone
    build_sign(self);
    wl_mods_check_updates();   // background thread: Mod Hub versions for the Mods screen badges
    wl_update_check();         // background thread: newer Wololoader release on GitHub (once)
    return r;
}

static void __fastcall hook_mainmenu_tick(void *self, void *edx) {
    (void)edx;
    g_orig_tick(self);
    if (!g_update_shown && wl_update_version()) {
        g_update_shown = 1;
        // Only replace our own text: a build error or a "restart" notice stays.
        if (strcmp(g_label, g_default_label) == 0) {
            compose_label();
            wl_menu_set_label(g_label);
        }
    }
    if (InterlockedExchange(&g_label_clicked, 0)) {
        wl_log("menu: sign clicked");
        wl_changelog_open();
    }
    // Mods changed by "Match Host" in a lobby are loaded once the main menu is back (modsync.c).
    if (!g_wl_vanilla) wl_modsync_menu_tick();
}

static void patch_slot(int slot, void *fn, void **orig, DWORD expect) {
    void **p = (void **)ADDR_MAINMENU_VTBL + slot;
    if (expect && (DWORD)*p != expect) {
        wl_log("menu: vtable slot %d is %p, not %08lx: not hooked", slot, *p, expect);
        return;
    }
    DWORD old;
    *orig = *p;
    VirtualProtect(p, 4, PAGE_READWRITE, &old);
    *p = fn;
    VirtualProtect(p, 4, old, &old);
}

void wl_install_menu_hooks(void) {
    compose_label();
    // 55 8b ec 6a ff = push ebp; mov ebp,esp; push -1  (5 bytes, no relocs)
    g_orig_ctor = (MainMenuCtor_t)wl_hook(ADDR_MAINMENU_CTOR, hook_mainmenu_ctor, 5);
    if (!g_orig_ctor) wl_log("Main menu hook FAILED");
    // Main menu tick: chained after autostart.c's hook (installed before this one in DllMain);
    // in Vanilla Mode it is still the game's 0x6e8bb0. Either way it is a plain __thiscall(self).
    patch_slot(VT_TICK, (void *)hook_mainmenu_tick, (void **)&g_orig_tick, 0);
    patch_slot(VT_MOUSE_DOWN, (void *)hook_mouse_down, (void **)&g_orig_mouse_down, ADDR_SCREEN_MOUSE_DOWN);
    patch_slot(VT_MOUSE_MOVE, (void *)hook_mouse_move, (void **)&g_orig_mouse_move, ADDR_SCREEN_MOUSE_MOVE);
    wl_log("menu: sign click/hover + update hooks installed (tick was %p)", (void *)g_orig_tick);
}

// Change the sign's text (e.g. after a hot reload from the Mods screen): the sign is drawn again.
void wl_menu_set_label(const char *text) {
    lstrcpynA(g_label, text, sizeof g_label);
    two_lines(g_label);
    if (g_screen) {
        float keep = ua_scale();
        build_sign(g_screen);
        ua_set_scale(keep);   // the Mods screen on top draws with its own scale
    }
}
