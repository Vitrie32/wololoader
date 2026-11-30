// uniticon: a unit type's own game icon as a small PNG for the Lua UI (Game.UnitIcon).
#pragma once
#include <stddef.h>
#include <stdint.h>

// Portable part (also built by tools/test_uniticon.c on Linux).
// JASC-PAL text palette (the game's interface palette 50500.bina) -> 256 RGB triples. 1 = ok.
int wl_pal_parse(const char *text, size_t len, uint8_t rgb[768]);
// Decodes one 8-bit frame of an SLP 2.0N file into straight-alpha 0xAARRGGBB pixels (top-down,
// w*h, malloc'ed; the caller frees it). Player colour pixels use the ramp of `player` (1..8).
// Outline and shadow pixels stay transparent. NULL for a bad file / frame or a 32-bit frame.
uint32_t *wl_slp_decode_frame(const uint8_t *slp, size_t len, int frame, const uint8_t rgb[768],
                              int player, int *out_w, int *out_h);

#ifdef _WIN32
// <root>\cache\uniticons\<file>.png for the unit type's icon (made once from the player's own
// game files, see uniticon.c), or NULL when the type has no icon / no game is running.
const char *wl_unit_icon(int type_id);
#endif
