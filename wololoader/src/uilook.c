// uilook: the shared look of Wololoader's own screens (Mods, Mod Hub), drawn with uiart.c.
// Buttons, text, cards, seals, coats of arms, filters, chips, and the UI sounds.
#include "uilook.h"
#include "wololoader.h"
#include <stdio.h>
#include <string.h>

// Ring of result paths: a few pictures are made before they are used.
char *ul_slot(void) {
    static char ring[32][MAX_PATH];
    static int i;
    return ring[i++ % 32];
}

const char *ul_button(const char *label, int w, int h, int style, int hover) {
    char key[256], *path = ul_slot();
    snprintf(key, sizeof key, "btn|%s|%d|%d|%d|%d", label, w, h, style, hover);
    if (ua_cache(key, path, MAX_PATH)) return path;
    static const DWORD col[4][3] = {
        { UA_RGB(107, 69, 36), UA_RGB(62, 37, 17), UA_RGB(168, 138, 84) },
        { UA_RGB(168, 116, 46), UA_RGB(107, 68, 23), UA_RGB(240, 208, 138) },
        { UA_RGB(140, 42, 30), UA_RGB(90, 22, 15), UA_RGB(200, 150, 100) },
        { UA_RGB(62, 110, 50), UA_RGB(34, 70, 28), UA_RGB(190, 200, 120) },
    };
    UaCanvas *c = ua_new(w, h);
    if (!c) return NULL;
    DWORD top = col[style][0], bot = col[style][1], bord = col[style][2];
    if (hover) { top = UA_RGB(((top >> 16) & 255) * 5 / 4 > 255 ? 255 : ((top >> 16) & 255) * 5 / 4,
                              ((top >> 8) & 255) * 5 / 4 > 255 ? 255 : ((top >> 8) & 255) * 5 / 4,
                              (top & 255) * 5 / 4 > 255 ? 255 : (top & 255) * 5 / 4);
                 bord = UA_RGB(246, 222, 150); }
    ua_round_rect(c, 0, 0, w, h, 3, top, bot, UA_RGB(28, 16, 6), 1);
    ua_round_rect(c, 1, 1, w - 2, h - 2, 3, 0, 0, bord, 1.5f);
    ua_text(c, UA_TITLE, h >= 34 ? 15 : 13, UL_ON_WOOD, 4, 0, w - 8, h, UA_CENTER | UA_VCENTER | UA_SHADOW | UA_ELLIPSIS, label);
    ua_save(c, path);
    ua_free(c);
    return path;
}

// Plain text picture.
const char *ul_text(int font, float size, DWORD color, int w, int h, int flags, const char *text) {
    char key[1400], *path = ul_slot();
    snprintf(key, sizeof key, "txt|%d|%.1f|%08lx|%d|%d|%d|%s", font, size, (unsigned long)color, w, h, flags, text);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(w, h);
    if (!c) return NULL;
    ua_text(c, font, size, color, 0, 0, w, h, flags, text);
    ua_save(c, path);
    ua_free(c);
    return path;
}

const char *ul_line(int w) {
    char key[64], *path = ul_slot();
    snprintf(key, sizeof key, "line|%d", w);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(w, 2);
    if (!c) return NULL;
    ua_hline(c, 0, 0, w, 1.5f, UL_LINE_COL);
    ua_save(c, path);
    ua_free(c);
    return path;
}

// Wax seal: red = on, grey = off.
const char *ul_seal(int on, int size, int hover) {
    char key[64], *path = ul_slot();
    snprintf(key, sizeof key, "seal|%d|%d|%d", on, size, hover);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(size, size);
    if (!c) return NULL;
    float r = size / 2.0f - 1;
    if (on) ua_circle(c, size / 2.0f, size / 2.0f, r, UA_RGB(214, 76, 62), UA_RGB(132, 26, 20), hover ? UA_RGB(246, 214, 140) : UA_RGB(104, 18, 14), hover ? 2 : 1.5f);
    else ua_circle(c, size / 2.0f, size / 2.0f, r, UA_RGB(196, 184, 156), UA_RGB(120, 108, 86), hover ? UA_RGB(246, 214, 140) : UA_RGB(90, 80, 62), hover ? 2 : 1.5f);
    ua_text(c, UA_TITLE, size >= 28 ? 10 : 8.5f, UA_RGB(255, 243, 214), 0, 0, size, size, UA_CENTER | UA_VCENTER | UA_SHADOW, on ? "ON" : "OFF");
    ua_save(c, path);
    ua_free(c);
    return path;
}

// Coat of arms for a mod without an icon: a shield in a colour picked from the mod id, with
// the first letter of its name.
const char *ul_shield(const char *id, const char *name, int size) {
    char key[256], *path = ul_slot();
    snprintf(key, sizeof key, "shield|%s|%s|%d", id, name, size);
    if (ua_cache(key, path, MAX_PATH)) return path;
    static const DWORD pal[8][2] = {
        { UA_RGB(52, 88, 150), UA_RGB(28, 48, 96) },  { UA_RGB(140, 44, 34), UA_RGB(88, 22, 16) },
        { UA_RGB(48, 112, 62), UA_RGB(24, 66, 34) },  { UA_RGB(104, 66, 140), UA_RGB(60, 34, 88) },
        { UA_RGB(176, 120, 38), UA_RGB(112, 68, 18) },{ UA_RGB(40, 112, 120), UA_RGB(20, 64, 70) },
        { UA_RGB(90, 90, 100), UA_RGB(48, 48, 58) },  { UA_RGB(150, 70, 100), UA_RGB(90, 34, 60) },
    };
    unsigned h = 2166136261u;
    for (const char *p = id; *p; p++) { h ^= (unsigned char)*p; h *= 16777619u; }
    const DWORD *pc = pal[h % 8];
    char letter[8] = "?";
    for (const char *p = name[0] ? name : id; *p; p++)
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9')) {
            letter[0] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p; letter[1] = 0; break;
        }
    UaCanvas *c = ua_new(size, size);
    if (!c) return NULL;
    float pad = size * 0.06f;
    ua_shield(c, pad, pad, size - 2 * pad, size - 2 * pad, pc[0], pc[1], UA_RGB(216, 178, 90), size * 0.06f);
    ua_text(c, UA_TITLE, size * 0.5f, UA_RGB(242, 226, 178), 0, -size * 0.06f, size, size, UA_CENTER | UA_VCENTER | UA_SHADOW, letter);
    ua_save(c, path);
    ua_free(c);
    return path;
}

// List card: name, badge, tagline (icon and seal are separate panels on top). dim = drawn
// faded (a mod that is off). badge NULL = none; badge_col its colour.
const char *ul_card(const char *name, const char *badge, DWORD badge_col, const char *tag, int dim, int selected, int hover) {
    char key[800], *path = ul_slot();
    snprintf(key, sizeof key, "card|%s|%s|%08lx|%s|%d|%d|%d", name, badge ? badge : "", (unsigned long)badge_col, tag, dim, selected, hover);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(UL_CARD_W, UL_CARD_H);
    if (!c) return NULL;
    if (selected)
        ua_round_rect(c, 0, 0, UL_CARD_W, UL_CARD_H, 5, UA_ARGB(200, 255, 247, 224), UA_ARGB(200, 250, 236, 204), UA_RGB(184, 134, 46), 2);
    else if (hover)
        ua_round_rect(c, 0, 0, UL_CARD_W, UL_CARD_H, 5, UA_ARGB(150, 255, 247, 226), UA_ARGB(150, 248, 236, 206), UA_ARGB(200, 184, 134, 46), 1.5f);
    else
        ua_round_rect(c, 0, 0, UL_CARD_W, UL_CARD_H, 5, UA_ARGB(80, 252, 240, 212), UA_ARGB(80, 240, 226, 190), UA_ARGB(90, 138, 106, 58), 1);
    int a = dim ? 150 : 255;
    DWORD ink = (UL_INK & 0xffffff) | ((DWORD)a << 24), soft = (UL_INK_SOFT & 0xffffff) | ((DWORD)a << 24);
    int tx = 58, tw = UL_CARD_W - tx - 50;
    int nw = ua_text_width(UA_BODY_BOLD, 18, name);
    int bw = badge ? ua_text_width(UA_TITLE, 9, badge) + 12 : 0;
    if (nw > tw - bw - 6) nw = tw - bw - 6;
    ua_text(c, UA_BODY_BOLD, 18, ink, tx, 4, nw + 2, 26, UA_ELLIPSIS, name);
    if (badge) {
        ua_round_rect(c, tx + nw + 8, 9, bw, 15, 7, badge_col, badge_col, 0, 0);
        ua_text(c, UA_TITLE, 9, UA_RGB(255, 246, 224), tx + nw + 8, 9, bw, 15, UA_CENTER | UA_VCENTER, badge);
    }
    ua_text(c, UA_ITALIC, 14, soft, tx, 28, tw, 20, UA_ELLIPSIS, tag);
    ua_save(c, path);
    ua_free(c);
    return path;
}

const char *ul_filter(const char *label, int active, int hover, int w) {
    char key[160], *path = ul_slot();
    snprintf(key, sizeof key, "filter|%s|%d|%d|%d", label, active, hover, w);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(w, 26);
    if (!c) return NULL;
    ua_text(c, active ? UA_BODY_BOLD : UA_BODY, 17, active || hover ? UL_INK : UL_INK_SOFT, 0, 0, w, 22, UA_CENTER, label);
    if (active) ua_hline(c, 2, 23, w - 4, 2, UA_RGB(168, 116, 46));
    else if (hover) ua_hline(c, 2, 23, w - 4, 1.5f, UA_ARGB(140, 168, 116, 46));
    ua_save(c, path);
    ua_free(c);
    return path;
}

const char *ul_chips(const char **chips, int n, int w) {
    char key[1200] = "chips", *path = ul_slot();
    for (int i = 0; i < n; i++) { strncat(key, "|", sizeof key - strlen(key) - 1); strncat(key, chips[i], sizeof key - strlen(key) - 1); }
    char wk[16];
    snprintf(wk, sizeof wk, "|%d", w);
    strncat(key, wk, sizeof key - strlen(key) - 1);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(w, 26);
    if (!c) return NULL;
    int x = 0;
    for (int i = 0; i < n; i++) {
        int cw = ua_text_width(UA_BODY, 14, chips[i]) + 20;
        if (x + cw > w) break;
        ua_round_rect(c, x, 1, cw, 24, 12, UA_RGB(236, 218, 172), UA_RGB(224, 202, 150), UA_RGB(176, 138, 74), 1);
        ua_text(c, UA_BODY, 14, UL_INK_TITLE, x, 1, cw, 24, UA_CENTER | UA_VCENTER, chips[i]);
        x += cw + 8;
    }
    ua_save(c, path);
    ua_free(c);
    return path;
}

// Settings preview / rows: name left, value right.
const char *ul_setting_row(const char *name, const char *value, int w) {
    char key[400], *path = ul_slot();
    snprintf(key, sizeof key, "setrow|%s|%s|%d", name, value, w);
    if (ua_cache(key, path, MAX_PATH)) return path;
    UaCanvas *c = ua_new(w, 24);
    if (!c) return NULL;
    ua_text(c, UA_BODY, 16, UL_INK, 0, 0, w * 2 / 3, 22, UA_ELLIPSIS, name);
    ua_text(c, UA_BODY_BOLD, 16, UL_INK_GOLD, w / 3, 0, w - w / 3, 22, UA_RIGHT | UA_ELLIPSIS, value);
    ua_hline(c, 0, 22.5f, w, 1, UA_ARGB(90, 138, 106, 58));
    ua_save(c, path);
    ua_free(c);
    return path;
}

// Sounds: the game's own interface sounds (drs\interface, registered by 0x62b6b0:
// button2.wav = 50301 click, rollover.wav = 50338 hover) and Wololoader's own seal sounds
// (ui\sounds, made for Wololoader, art/sounds).
void ul_snd_game(int n) {
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s\\resources\\_common\\drs\\interface\\%d.wav", g_wl.game_dir, n);
    ua_sound(p, n == 50338 ? 0.6f : 0.9f);
}

void ul_snd_own(const char *name) {
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s\\ui\\sounds\\%s.wav", g_wl.root, name);
    ua_sound(p, 0.55f);
}

// Picture button: normal + hover panels, registered as a widget.
void ul_add_button(void *s, int id, const char *label, int x, int y, int w, int h, int style) {
    int pix[4];
    void *n = ua_panel(s, ul_button(label, w, h, style, 0), x, y, w, h, pix);
    void *hv = ua_panel(s, ul_button(label, w, h, style, 1), x, y, w, h, NULL);
    if (n) ua_widget_add(id, n, hv, pix);
}

void ul_add_text(void *s, int font, float size, DWORD color, int x, int y, int w, int h, int flags, const char *text) {
    if (text && text[0]) ua_panel(s, ul_text(font, size, color, w, h, flags, text), x, y, w, h, NULL);
}

