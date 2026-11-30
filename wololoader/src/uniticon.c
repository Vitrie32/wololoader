// uniticon: Game.UnitIcon(typeId) -> a PNG of the unit type's own game icon, made at runtime from
// the player's own game files (nothing of the game is shipped with Wololoader or a mod).
//
// Where the icon comes from (verified 2026-11-29, re/FINDINGS.md "Unit icons"):
// - icon frame = int16 [master+0x54] (the dat field icon_id). The selection panel draws the
//   selected unit's icon with it: 0x7165ef `movsx eax, WORD PTR [ecx+0x54]` (ecx = [unit+0xc],
//   the master) pushed as the frame argument of the icon draw 0x7197c0 (call at 0x71660d).
//   Checked against the dat: Knight 38 -> 1, Militia 74 -> 8, Castle 82 -> 7, Battle Elephant
//   1132 -> 228, Elite Battle Elephant 1134 -> 246 (tools/datfile.py, civ 0 and civ 1).
// - masters of a player: count [player+0x10], array [player+0x14] (FINDINGS "Game::get_local_player";
//   master = [[player+0x14]+type*4], as in the create executor 0x8161d0).
// - unit icon sheet: GameScreen::ctor loads 0xc62a = 50730 into [screen+0xabc] (0x6b421f..0x6b4232);
//   the train buttons draw from it (0x6bb5df `mov edx, [ebx+0xabc]`). HD 5.8 reads
//   resources\_common\drs\gamedata_x2\50730.slp (249 frames) before interface\50730.slp (134), as
//   for 50706 (FINDINGS "Building icon SLP sheet"); iconmerge.c may have appended mod frames into
//   <root>\cache\icons\50730.slp, which is then read first. Building icons (master+0x97 == 2 or 10
//   use another sheet, 0x7165a7) are not made: the API is for units.
// - colours: the interface palette resources\_common\drs\interface\50500.bina (JASC-PAL text).
//
// Frames are SLP 2.0N 8-bit frames (properties 0x00/0x10/0x18 in 50730.slp); the command bytes are
// the ones tools/slpwrite.py documents plus fill (0x07), player fill (0x0a) and the extended 0x?e
// commands (outline pixels; drawn transparent). A 32-bit frame (a mod's PNG icon, properties 0x07)
// is not decoded: UnitIcon returns nil for it.
//
// PNGs: <root>\cache\uniticons\u<frame>_<sheet size>.png, written once with WIC (uiart.c ua_save);
// the sheet's file size in the name makes a changed sheet (other mods) give new files. Lua's UI
// accepts these paths as Image (script.c image_path_ok / resolve_image_path).
#include "uniticon.h"
#include <stdlib.h>
#include <string.h>

static int rd32(const uint8_t *p) { return (int)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24); }

int wl_pal_parse(const char *text, size_t len, uint8_t rgb[768]) {
    // "JASC-PAL" / "0100" / "256" / 256 lines "r g b"
    if (len < 8 || memcmp(text, "JASC-PAL", 8) != 0) return 0;
    size_t i = 8;
    int nums[3 + 768], n = 0;   // version, count, then the triples ("0100" reads as 100)
    while (i < len && n < 2 + 768) {
        while (i < len && (text[i] < '0' || text[i] > '9')) i++;
        if (i >= len) break;
        int v = 0;
        while (i < len && text[i] >= '0' && text[i] <= '9') { v = v * 10 + (text[i] - '0'); if (v > 100000) v = 100000; i++; }
        nums[n++] = v;
    }
    if (n < 2 + 768 || nums[1] < 256) return 0;
    for (int k = 0; k < 768; k++) rgb[k] = (uint8_t)(nums[2 + k] > 255 ? 255 : nums[2 + k]);
    return 1;
}

uint32_t *wl_slp_decode_frame(const uint8_t *slp, size_t len, int frame, const uint8_t rgb[768],
                              int player, int *out_w, int *out_h) {
    if (!slp || len < 32 || memcmp(slp, "2.0N", 4) != 0) return NULL;
    int count = rd32(slp + 4);
    if (frame < 0 || frame >= count || (size_t)(32 + (frame + 1) * 32) > len) return NULL;
    const uint8_t *fi = slp + 32 + frame * 32;
    int cmd_off = rd32(fi), out_off = rd32(fi + 4), props = rd32(fi + 12), w = rd32(fi + 16), h = rd32(fi + 20);
    if (props & 0x07) return NULL;                       // 32-bit frame (iconmerge.c writes 0x07)
    if (w <= 0 || h <= 0 || w > 512 || h > 512) return NULL;
    if (cmd_off < 0 || out_off < 0 || (size_t)cmd_off + 4u * h > len || (size_t)out_off + 4u * h > len) return NULL;
    uint32_t *px = calloc((size_t)w * h, 4);
    if (!px) return NULL;
    int pbase = 16 * (player < 1 || player > 8 ? 1 : player);   // player ramps: 16 per player, 8 shades
#define PUT(idx) do { if (x < w) { const uint8_t *c_ = rgb + 3 * (idx); \
        row[x] = 0xff000000u | (uint32_t)c_[0] << 16 | (uint32_t)c_[1] << 8 | c_[2]; } x++; } while (0)
    for (int y = 0; y < h; y++) {
        const uint8_t *ol = slp + out_off + 4 * y;
        int left = ol[0] | ol[1] << 8;
        if (left & 0x8000) continue;                     // empty row
        uint32_t *row = px + (size_t)y * w;
        int x = left;
        size_t p = (size_t)rd32(slp + cmd_off + 4 * y);
        while (p < len && x <= w) {
            int cmd = slp[p++], lo = cmd & 0x0f, n;
            if (lo == 0x0f) break;                       // end of row
            // count in the high bits, or in the next byte when those are 0
#define NEXT_OR(v) ((v) ? (v) : (p < len ? slp[p++] : 0))
            if ((cmd & 3) == 0) {                        // colour list
                n = NEXT_OR(cmd >> 2);
                for (int k = 0; k < n && p < len; k++) PUT(slp[p++]);
            } else if ((cmd & 3) == 1) {                 // skip
                x += NEXT_OR(cmd >> 2);
            } else if (lo == 0x02) {                     // greater colour list
                n = ((cmd & 0xf0) << 4) | (p < len ? slp[p++] : 0);
                for (int k = 0; k < n && p < len; k++) PUT(slp[p++]);
            } else if (lo == 0x03) {                     // greater skip
                x += ((cmd & 0xf0) << 4) | (p < len ? slp[p++] : 0);
            } else if (lo == 0x06) {                     // player colour list
                n = NEXT_OR(cmd >> 4);
                for (int k = 0; k < n && p < len; k++) PUT(pbase + (slp[p++] & 7));
            } else if (lo == 0x07) {                     // fill
                n = NEXT_OR(cmd >> 4);
                int c = p < len ? slp[p++] : 0;
                for (int k = 0; k < n; k++) PUT(c);
            } else if (lo == 0x0a) {                     // player colour fill
                n = NEXT_OR(cmd >> 4);
                int c = p < len ? slp[p++] : 0;
                for (int k = 0; k < n; k++) PUT(pbase + (c & 7));
            } else if (lo == 0x0b) {                     // shadow: transparent here
                x += NEXT_OR(cmd >> 4);
            } else if (lo == 0x0e) {                     // extended
                if (cmd == 0x4e || cmd == 0x6e) x++;                      // one outline pixel
                else if (cmd == 0x5e || cmd == 0x7e) x += p < len ? slp[p++] : 0;  // outline span
                // 0x0e..0x3e: draw-direction / transform flags, no pixels
            } else {
                break;                                   // unknown: end the row
            }
#undef NEXT_OR
        }
    }
#undef PUT
    *out_w = w;
    *out_h = h;
    return px;
}

#ifdef _WIN32
#include "wololoader.h"
#include "uiart.h"
#include <stdio.h>

#define UNIT_ICON_SHEET "50730"
#define MAX_TYPES 4096

static uint8_t *read_file(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > 0 && n < 64L * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)n + 1))) {
            if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
            else *len = n;
        }
    }
    fclose(f);
    return buf;
}

// Loaded once per game run (the files do not change while the game runs).
static int g_loaded;          // 0 not tried, 1 ok, -1 failed
static uint8_t *g_sheet;
static long g_sheet_len;
static uint8_t g_pal[768];
static char g_dir[MAX_PATH];
// [type] = 0 not asked yet, -1 no icon, else index + 1 into g_paths
static short g_type_slot[MAX_TYPES];
static char (*g_paths)[MAX_PATH];
static int g_npaths;

static int load_sources(void) {
    if (g_loaded) return g_loaded > 0;
    g_loaded = -1;
    char path[MAX_PATH];
    const char *tries[3] = { "%s\\cache\\icons\\" UNIT_ICON_SHEET ".slp",
                             "%s\\resources\\_common\\drs\\gamedata_x2\\" UNIT_ICON_SHEET ".slp",
                             "%s\\resources\\_common\\drs\\interface\\" UNIT_ICON_SHEET ".slp" };
    for (int i = 0; i < 3 && !g_sheet; i++) {
        snprintf(path, sizeof path, tries[i], i == 0 ? g_wl.root : g_wl.game_dir);
        g_sheet = read_file(path, &g_sheet_len);
    }
    if (!g_sheet) { wl_log("uniticon: no " UNIT_ICON_SHEET ".slp found"); return 0; }
    snprintf(path, sizeof path, "%s\\resources\\_common\\drs\\interface\\50500.bina", g_wl.game_dir);
    long plen = 0;
    uint8_t *pal = read_file(path, &plen);
    int ok = pal && wl_pal_parse((const char *)pal, (size_t)plen, g_pal);
    free(pal);
    if (!ok) { wl_log("uniticon: palette 50500.bina missing or unreadable"); free(g_sheet); g_sheet = NULL; return 0; }
    snprintf(g_dir, sizeof g_dir, "%s\\cache", g_wl.root);
    CreateDirectoryA(g_dir, NULL);
    snprintf(g_dir, sizeof g_dir, "%s\\cache\\uniticons", g_wl.root);
    CreateDirectoryA(g_dir, NULL);
    g_paths = calloc(512, sizeof *g_paths);
    if (!g_paths) return 0;
    g_loaded = 1;
    return 1;
}

// int16 icon_id of the type in the master list of the local player (else Gaia). See the top.
static int icon_frame_of(int type_id) {
    DWORD game = *(DWORD *)0xaf2c58;
    char *world = game ? *(char **)(game + 0xc8) : NULL;
    if (!world) return -1;
    char *tab = *(char **)(world + 0x184), *end = *(char **)(world + 0x188);
    int nplayers = tab && end > tab ? (int)((end - tab) / 8) : 0;
    int local = *(int *)(world + 0x174);
    int order[2] = { local, 0 };
    for (int k = 0; k < 2; k++) {
        int pid = order[k];
        if (pid < 0 || pid >= nplayers) continue;
        char *pl = *(char **)(tab + pid * 8);
        if (!pl) continue;
        int nmasters = *(int *)(pl + 0x10);
        char **masters = *(char ***)(pl + 0x14);
        if (!masters || type_id >= nmasters) continue;
        char *m = masters[type_id];
        if (m) return *(short *)(m + 0x54);
    }
    return -1;
}

static int write_png(const uint32_t *px, int w, int h, const char *path) {
    UaCanvas c = { (DWORD *)px, w, h, 1.0f };
    return ua_save(&c, path);
}

const char *wl_unit_icon(int type_id) {
    if (type_id < 0 || type_id >= MAX_TYPES) return NULL;
    if (g_type_slot[type_id] > 0) return g_paths[g_type_slot[type_id] - 1];
    if (g_type_slot[type_id] < 0) return NULL;
    int frame = icon_frame_of(type_id);
    if (frame < 0) return NULL;                         // no game / unknown type: ask again later
    if (!load_sources()) { g_type_slot[type_id] = -1; return NULL; }
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\u%d_%ld.png", g_dir, frame, g_sheet_len);
    // another type with the same icon already made it
    for (int i = 0; i < g_npaths; i++)
        if (!strcmp(g_paths[i], path)) { g_type_slot[type_id] = (short)(i + 1); return g_paths[i]; }
    if (g_npaths >= 512) return NULL;
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        int w = 0, h = 0;
        uint32_t *px = wl_slp_decode_frame(g_sheet, (size_t)g_sheet_len, frame, g_pal, 2, &w, &h);
        if (!px) {
            wl_log("uniticon: type %d: frame %d of " UNIT_ICON_SHEET ".slp not decodable", type_id, frame);
            g_type_slot[type_id] = -1;
            return NULL;
        }
        int ok = write_png(px, w, h, path);
        free(px);
        if (!ok) { g_type_slot[type_id] = -1; return NULL; }
    }
    snprintf(g_paths[g_npaths], MAX_PATH, "%s", path);
    g_type_slot[type_id] = (short)(++g_npaths);
    return g_paths[g_npaths - 1];
}
#endif
