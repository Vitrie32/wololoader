// uilook: shared look of Wololoader's own screens (see uilook.c).
#ifndef WL_UILOOK_H
#define WL_UILOOK_H
#include "uiart.h"

#define UL_INK        UA_RGB(43, 26, 12)
#define UL_INK_SOFT   UA_RGB(107, 74, 42)
#define UL_INK_TITLE  UA_RGB(74, 42, 16)
#define UL_INK_GOLD   UA_RGB(139, 90, 30)
#define UL_INK_RED    UA_RGB(132, 44, 26)
#define UL_INK_GREEN  UA_RGB(47, 107, 47)
#define UL_ON_WOOD    UA_RGB(243, 226, 184)
#define UL_LINE_COL   UA_ARGB(110, 138, 106, 58)
#define UL_DOT        "\xc2\xb7"   // UTF-8 middle dot
#define UL_CARD_W     390
#define UL_CARD_H     52

enum { UL_BROWN, UL_GOLD, UL_RED, UL_GREEN };   // button styles

char *ul_slot(void);   // ring of MAX_PATH buffers for picture paths
const char *ul_button(const char *label, int w, int h, int style, int hover);
const char *ul_text(int font, float size, DWORD color, int w, int h, int flags, const char *text);
const char *ul_line(int w);
const char *ul_seal(int on, int size, int hover);
const char *ul_shield(const char *id, const char *name, int size);
const char *ul_card(const char *name, const char *badge, DWORD badge_col, const char *tag, int dim, int selected, int hover);
const char *ul_filter(const char *label, int active, int hover, int w);
const char *ul_chips(const char **chips, int n, int w);
const char *ul_setting_row(const char *name, const char *value, int w);
void ul_snd_game(int n);              // drs\interface\<n>.wav: 50301 click, 50338 hover
void ul_snd_own(const char *name);    // ui\sounds\<name>.wav (seal_on, seal_off)
void ul_add_button(void *s, int id, const char *label, int x, int y, int w, int h, int style);
void ul_add_text(void *s, int font, float size, DWORD color, int x, int y, int w, int h, int flags, const char *text);

#endif
