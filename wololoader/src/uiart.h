// uiart: Wololoader's own look for in-game screens (Mods screen, ui_mods.c).
// Pictures (backgrounds, buttons, cards, text in our own fonts) are drawn here into a
// 32-bit canvas, saved as PNG under <root>\cache\ui and shown by the game as image panels
// (DrawablePanel, natural size). A cache key makes each picture be drawn only once.
// Clicks and hover are handled by a small registry of rectangles (ua_widget_*), fed from
// the screen's own mouse handlers.
#ifndef WL_UIART_H
#define WL_UIART_H

#include <windows.h>

// Colours are 0xAARRGGBB.
#define UA_RGB(r, g, b)      (0xff000000u | ((DWORD)(r) << 16) | ((DWORD)(g) << 8) | (DWORD)(b))
#define UA_ARGB(a, r, g, b)  (((DWORD)(a) << 24) | ((DWORD)(r) << 16) | ((DWORD)(g) << 8) | (DWORD)(b))

enum { UA_TITLE, UA_BODY, UA_BODY_BOLD, UA_ITALIC, UA_FONT_COUNT };

// Text flags
#define UA_LEFT      0x00
#define UA_CENTER    0x01
#define UA_RIGHT     0x02
#define UA_VCENTER   0x04
#define UA_WRAP      0x08
#define UA_ELLIPSIS  0x10
#define UA_SHADOW    0x20   // dark 1 px shadow (text on wood)

typedef struct {
    DWORD *px;          // ARGB, straight alpha, top-down
    int w, h;           // pixels
    float s;            // logical -> pixel scale
} UaCanvas;

// Pixel scale of everything drawn from now on (screen size / reference size).
void ua_set_scale(float s);
float ua_scale(void);

// Cached picture: fills path and returns 1 if it is already on disk for this key.
int ua_cache(const char *key, char *path, size_t cap);

UaCanvas *ua_new(int w, int h);              // logical size
void ua_free(UaCanvas *c);
int ua_save(UaCanvas *c, const char *path);   // PNG; 1 = ok

// Shapes (logical coordinates). Fill is a vertical gradient top -> bottom.
void ua_round_rect(UaCanvas *c, float x, float y, float w, float h, float r,
                   DWORD top, DWORD bottom, DWORD border, float bw);
void ua_circle(UaCanvas *c, float cx, float cy, float r, DWORD inner, DWORD outer, DWORD border, float bw);
void ua_shield(UaCanvas *c, float x, float y, float w, float h, DWORD top, DWORD bottom, DWORD border, float bw);
void ua_hline(UaCanvas *c, float x, float y, float w, float th, DWORD color);

// Text (UTF-8). Returns the height used (logical). size = em size in logical pixels.
int ua_text(UaCanvas *c, int font, float size, DWORD color, float x, float y, float w, float h,
            int flags, const char *utf8);
int ua_text_width(int font, float size, const char *utf8);   // logical

// Image panel on a screen at (x, y, w, h) reference units. NULL if the PNG is missing.
// pix (optional) gets the panel's pixel rect {x, y, w, h}.
void *ua_panel(void *screen, const char *png, int x, int y, int w, int h, int pix[4]);
void ua_panel_visible(void *panel, int visible);
void ua_hand_cursor(void *panel);

// Click / hover registry for the current screen. id > 0.
void ua_widgets_reset(void *owner_screen);      // the list belongs to this screen only
void ua_widget_add(int id, void *normal, void *hover, const int pix[4]);
void ua_widget_show(int id, int visible);
int ua_widget_at(void *screen, int px, int py);          // topmost visible widget at a pixel, 0 = none
int ua_widgets_hover(void *screen, int px, int py);      // shows hover pictures; returns the id just entered, else 0

// Loads <root>\ui\fonts\*.ttf once (process-private): also used by uikit.c labels.
void ua_fonts_load(void);

// UI sound (16-bit PCM WAV file), volume 0..1 (applied the first time the file is played).
void ua_sound(const char *path, float vol);

#endif
