// Saved-game state of mod scripts (Game.State): a deterministic binary
// serializer for plain Lua data and the block Wololoader appends to a saved
// game file. Pure C + Lua API (no Windows, no game code), so the native test
// (tools/test_script.c) runs it. See savestate.c for the formats.
#ifndef WL_SAVESTATE_H
#define WL_SAVESTATE_H
#include <stddef.h>
#include <stdint.h>

struct lua_State;

#define WL_STATE_MAX_BYTES  (1024u * 1024u)        // one mod's encoded Game.State
#define WL_STATE_MAX_TOTAL  (8u * 1024u * 1024u)   // the whole block in a save file
#define WL_STATE_MAX_DEPTH  64                     // nested tables
#define WL_STATE_MAX_MODS   64

typedef struct { unsigned char *p; size_t n, cap; int oom; } WlBuf;
void wl_buf_free(WlBuf *b);
void wl_buf_put(WlBuf *b, const void *data, size_t n);

// Encodes the value at stack index idx (normally a table) and appends it to out.
// Plain data only: nil, booleans, numbers, strings and tables of them (shared
// and cyclic tables are kept as such). Keys must be booleans, numbers or strings.
// Functions, userdata, threads and tables with a metatable (Unit / Player
// objects) are refused. Returns 1, or 0 with a message such as
// "Game.State.units[3]: a function cannot be saved" in err. limit = max bytes.
int wl_state_encode(struct lua_State *L, int idx, WlBuf *out, size_t limit, char *err, size_t errcap);
// Decodes one value; on success pushes it and returns 1, else pushes nothing, returns 0.
int wl_state_decode(struct lua_State *L, const unsigned char *p, size_t n, char *err, size_t errcap);

// ---- the block appended to a saved game file ----
typedef struct {
    char mod[64];              // mod id
    char mod_version[32];      // mod.json "version" when it was saved
    int32_t state_version;     // Game.StateVersion
    const unsigned char *data; // encoded Game.State (points into the parsed block)
    uint32_t len;
} WlStateEntry;

typedef struct {
    uint32_t world_time;       // game time (ms) when saved: checked on load
    int count;
    WlStateEntry e[WL_STATE_MAX_MODS];
} WlStateBlock;

// Starts a block (call add for each mod, then finish).
void wl_stateblock_begin(WlBuf *b, uint32_t world_time);
void wl_stateblock_add(WlBuf *b, const char *mod, const char *mod_version, int32_t state_version,
                       const unsigned char *data, size_t len);
int wl_stateblock_finish(WlBuf *b);   // 0 if out of memory or too large
// Size of the block at the end of a file whose last `n` bytes are `tail`
// (tail must hold at least the 12-byte footer): 0 when the file has none.
uint32_t wl_stateblock_size_from_footer(const unsigned char *tail, size_t n);
// Parses a whole block (as written by finish). Entries point into p.
int wl_stateblock_parse(const unsigned char *p, size_t n, WlStateBlock *out, char *err, size_t errcap);
uint32_t wl_crc32(const unsigned char *p, size_t n);

// script.c side (Lua runtime, main thread only)
int wl_script_state_collect(WlBuf *block, uint32_t world_time);   // -1 = nothing to write
void wl_script_state_begin_match(int loaded, const unsigned char *blk, size_t n);
void wl_script_state_after_start(void);
int wl_script_is_loaded_game(void);

#endif
