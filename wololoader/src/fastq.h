// Fast unit queries for the Lua API: pure C (no game, no Windows, no Lua), so the logic is tested
// natively by tools/test_fastq.c. gameapi.c fills WlUnitRec arrays from the game's object lists,
// script.c hands the results to Lua.
//
// Determinism: every result depends only on the records given (object-list order and the game's
// own position floats). Nothing here looks at pointers, clocks or hash order: ties are broken by
// the position in the input array.
#ifndef WL_FASTQ_H
#define WL_FASTQ_H
#include <stddef.h>

// One game object, 20 bytes. Filled by gameapi.c ga_scan (see there for the game offsets).
typedef struct {
    int id;                    // [unit+8]
    float x, y;                // [unit+0x3c], [unit+0x40] (tiles)
    float hp;                  // [unit+0x34]
    short type;                // dat unit id: master int16 +0x10
    short cls;                 // master class int16 +0x16
    unsigned char owner;       // player id [[unit+0x10]+0x1adc]
    unsigned char building;    // master type byte +4 == 80
    unsigned char state;       // [unit+0x4c]: 2 = ready (a building: finished)
    unsigned char list;        // 0 = the player's normal list (+0x18), 1 = the list kept apart (+0x1c)
} WlUnitRec;

// ---- unit filter (Game.UnitsFlat / Game.Snapshot) ----
typedef struct {
    int use_types, use_except;         // type bitmaps in use
    unsigned char types[8192];         // bit per dat unit id 0..65535 (ids are int16 >= 0)
    unsigned char except[8192];
    int cls;                           // -1 = any class
    int buildings;                     // -1 = any, 0 = no buildings, 1 = buildings only
    int alive;                         // 1 = leave out dying/dead objects (state 3..6, hp 0)
} WlUnitFilter;
void wl_filter_init(WlUnitFilter *f);
void wl_filter_add_type(WlUnitFilter *f, int type, int except);
int wl_filter_pass(const WlUnitFilter *f, const WlUnitRec *r);
// Keeps the records that pass, in their order; returns the new count.
int wl_filter_apply(const WlUnitFilter *f, WlUnitRec *recs, int n);

// ---- occupancy snapshot (Game.FreeSpot) ----
// One byte per map tile (1 = a tree, mine, cliff or building covers it). Maps are at most 480
// tiles wide (LudiKRIS); objects outside 0..511 are not recorded (their tiles count as free).
#define WL_OCC_DIM 512
#define WL_OCC_MAX_R 24
typedef struct { unsigned char cell[WL_OCC_DIM][WL_OCC_DIM]; } WlOcc;
void wl_occ_clear(WlOcc *o);
// Does this object block a tile? Returns -1 = no, else the padding in tiles around its tile
// (buildings 2, everything else 0). Gaia: everything except animals (class 58 livestock, 9 prey
// animal, 7 predator); other players: only buildings (master type 80).
int wl_occ_pad(int is_gaia, int master_type, int cls);
void wl_occ_mark(WlOcc *o, float x, float y, int pad);
// Nearest free tile (with free neighbours) to (fx, fy), searched in growing square rings up to r
// tiles (1..24). 1 and the tile centre, or 0. Same answers as the old per-call scan.
int wl_occ_free_spot(const WlOcc *o, float fx, float fy, int r, float *ox, float *oy);

// ---- spatial grid (Game.Snapshot: nearest unit, units in range) ----
// 8x8-tile cells over 0..511; records outside are clamped into the border cells.
#define WL_GRID_SHIFT 3
#define WL_GRID_DIM (WL_OCC_DIM >> WL_GRID_SHIFT)
#define WL_GRID_CELLS (WL_GRID_DIM * WL_GRID_DIM)
typedef struct {
    const WlUnitRec *recs;
    int n;
    int *start;      // WL_GRID_CELLS + 1 offsets into item[]
    int *item;       // n record indexes, grouped by cell, ascending inside a cell
} WlGrid;
size_t wl_grid_bytes(int n);                       // memory for start[] + item[]
// `mem` = wl_grid_bytes(n) bytes, int aligned. The records must stay valid while the grid is used.
void wl_grid_build(WlGrid *g, const WlUnitRec *recs, int n, void *mem);
// Index of the record nearest to (x, y) with distance <= r (r <= 0: no limit), -1 if none.
// Equal distances: the lower index (= earlier in object-list order) wins. *d2 = squared distance.
int wl_grid_nearest(const WlGrid *g, float x, float y, float r, float *d2);
// Indexes of the records with distance <= r, ascending; returns how many there are (writes at
// most `max`).
int wl_grid_in_range(const WlGrid *g, float x, float y, float r, int *out, int max);

// ---- unit tracker (Game.OnUnitCreated / OnUnitDied / OnBuildingDone) ----
// Remembers a player's unit ids between polls and reports only what changed.
typedef struct { int id; int built; } WlTrkEnt;
typedef struct {
    WlTrkEnt *prev;      // last poll, sorted by id
    int nprev, cap;
    int valid;           // 0 until the first poll (which reports nothing)
    unsigned char *seen; // scratch, nprev bytes
    int seen_cap;
} WlTracker;
#define WL_TRK_BORN 1
#define WL_TRK_BUILT 2
// cur[0..n): the player's units in list order. flags[i] gets WL_TRK_BORN (id not there last time)
// and/or WL_TRK_BUILT (a finished building that was not finished or not there last time).
// died[]: ids that are gone, ascending (compared as unsigned); *ndied = how many (at most `died_max` are written, and
// the caller sizes it with wl_trk_prev_count). Returns 1, 0 on the first poll (nothing reported,
// flags all 0), -1 out of memory (state unchanged).
int wl_trk_prev_count(const WlTracker *t);
int wl_trk_diff(WlTracker *t, const WlUnitRec *cur, int n, unsigned char *flags,
                int *died, int died_max, int *ndied);
void wl_trk_reset(WlTracker *t);     // forget (new game)
void wl_trk_free(WlTracker *t);
#endif
