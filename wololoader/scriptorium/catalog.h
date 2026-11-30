// Scriptorium game data catalog: what the editor needs to know about the
// player's own game (civ names, units with their stats, techs with names).
// Read at runtime from the player's game folder; nothing from the game is
// shipped with Scriptorium.
//
// Sources:
//   <game>\resources\_common\dat\empires2_x2_p1.dat  (raw deflate, see AGENTS.md)
//   <game>\resources\en\strings\key-value\key-value-strings-utf8.txt
//   <game>\resources\en\strings\key-value\key-value-modded-strings-utf8.txt
//     line format:  <id> "<text>"   (lines starting with // are comments)
//
// This header is the CONTRACT between catalog.c (data) and the GUI.
// Do not change it without updating both sides.
#ifndef SC_CATALOG_H
#define SC_CATALOG_H

#include <stddef.h>
#include "../src/datbuild.h"   // WlZlib

// Unit stats the editor shows / edits. Names are exactly the field names the
// builders accept in a civ json "units" object (see datbuild.c field table).
// Index into ScUnitStats.value / .has with these enums.
typedef enum {
    SC_HIT_POINTS,      // "hit_points"     (all units)
    SC_LINE_OF_SIGHT,   // "line_of_sight"  (all units)
    SC_SPEED,           // "speed"          (type >= 20)
    SC_SEARCH_RADIUS,   // "search_radius"  (type >= 40)
    SC_WORK_RATE,       // "work_rate"      (type >= 40)
    SC_MAX_RANGE,       // "max_range"      (type >= 50)
    SC_RELOAD_TIME,     // "reload_time"    (type >= 50)
    SC_TRAIN_TIME,      // "train_time"     (type >= 70)
    SC_STAT_COUNT
} ScStat;

extern const char *const SC_STAT_FIELD[SC_STAT_COUNT];  // json field names, same order
extern const char *const SC_STAT_LABEL[SC_STAT_COUNT];  // UI labels ("Hit points", ...)

typedef struct {
    float value[SC_STAT_COUNT];
    int has[SC_STAT_COUNT];     // 1 when this unit type has the field (same class masks as datbuild.c field table)
} ScUnitStats;

typedef struct {
    int id;                     // civ id 1..31 (0 = Gaia is not listed)
    char name[64];              // display name (UTF-8), from the strings file
} ScCiv;

typedef struct {
    int id;                     // unit id
    int type;                   // Genie unit type (10, 20, 30, 40, 50, 60, 70, 80)
    int class_;                 // unit class (e.g. 18 = monk class), -1 if unknown
    char internal[64];          // internal dat name (ASCII)
    char name[128];             // display name (UTF-8) or "" when it has none
    int icon;                   // icon_id from the dat (frame index in the game's icon sheet), -1 if unknown
    float size_x, size_y;       // size_radius (half the footprint in tiles; a Town Center has 2.0, 2.0)
    int hide_in_editor;         // the game's Scenario Editor does not list it
    int graphic;                // standing graphic id (first of the two), -1 if none
} ScUnit;

typedef struct {
    int id;                     // tech (research) id
    char internal[64];          // internal dat name
    char name[128];             // display name (UTF-8) or ""
    int icon;                   // icon_id from the dat (frame in the tech icon sheet 50729), -1 if unknown
} ScTech;

typedef struct {
    int id;                     // terrain id (index in the dat terrain block; what scenario tiles store)
    int enabled;                // dat "enabled" flag
    char name[16];              // internal dat name ("Grass", "Water 2")
    char texture[16];           // texture stem ("g_grs" -> resources/_common/terrain/textures/g_grs_00_color.png), "" if none
    int draw_as;                // terrain_to_draw: id whose look this terrain uses (forests, ice 2 ...), -1 = itself
    unsigned char colors[3];    // minimap colours (palette indices: high, medium, low)
    int tree;                   // first terrain unit (the tree a forest terrain is filled with), -1 if none
    int tree_density;           // its density (1000 = every tile)
} ScTerrain;

// One record of the dat graphics table (Sprite Studio: what a unit animation draws and how).
// Offsets in the 78-byte record (tools/datfile.py Graphic, the same ones datbuild.c wl_gfx_find uses):
// name 21 @0, slp i32 @34, layer @40, frame_count u16 @57, angle_count u16 @59, frame_rate f32 @65,
// replay_delay f32 @69, id i16 @74, mirroring_mode i8 @76.
// SLP frames the game reads: frames * stored angles, stored = angles / 2 + 1 when mirror != 0 (checked
// on the game's files: 674 graphics with 8 angles / mirror 6 have 5 directions in their SLP).
typedef struct {
    int id;
    char name[22];
    int slp;                    // -1 when the graphic draws nothing
    int frames, angles, mirror, layer;
    float frame_rate;           // seconds per frame
    float replay_delay;         // seconds between loops
} ScGraphic;

// Unit animations, the order of the datbuild.c k_anims table ("graphics" keys).
enum { SC_ANIM_STANDING, SC_ANIM_STANDING2, SC_ANIM_DYING, SC_ANIM_DECAY, SC_ANIM_WALKING,
       SC_ANIM_RUNNING, SC_ANIM_ATTACK, SC_ANIM_COUNT };
extern const char *const SC_ANIM_NAME[SC_ANIM_COUNT];

typedef struct {
    ScCiv  *civs;   size_t civ_count;
    ScUnit *units;  size_t unit_count;   // units of civ 0 that exist (non-empty slots), sorted by id
    ScTech *techs;  size_t tech_count;   // sorted by id
    ScTerrain *terrains; size_t terrain_count;   // every slot of the terrain block, index = id (0 when unknown)
    ScGraphic *graphics; size_t graphic_count;   // index = graphic id; id -1 for an empty slot
    void   *priv;                        // implementation data (per-civ unit data for stats)
} ScCatalog;

// Load everything from `game_dir` (folder holding "AoK HD.exe").
// Returns 0 on success, -1 with a message in err.
int sc_catalog_load(const WlZlib *z, const char *game_dir, ScCatalog *out, char *err, size_t errcap);

// Stats of `unit_id` as civ `civ_id` has them in the original dat
// (civ 1..31; so "Britons archer" can differ from "Franks archer").
// Returns 0 on success, -1 if civ or unit does not exist.
int sc_catalog_unit_stats(const ScCatalog *c, int civ_id, int unit_id, ScUnitStats *out);

// Graphic ids of a unit's animations as civ `civ_id` has them (0 = Gaia; -1 where the unit has none or
// its type lacks the field). Returns 0, or -1 when the civ or unit does not exist.
int sc_catalog_unit_anims(const ScCatalog *c, int civ_id, int unit_id, int out[SC_ANIM_COUNT]);
const ScGraphic *sc_catalog_graphic(const ScCatalog *c, int graphic_id);

// Lookups (NULL when missing).
const ScUnit *sc_catalog_unit(const ScCatalog *c, int unit_id);
const ScTech *sc_catalog_tech(const ScCatalog *c, int tech_id);
const char   *sc_catalog_civ_name(const ScCatalog *c, int civ_id);

void sc_catalog_free(ScCatalog *c);

#endif
