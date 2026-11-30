// modlist: one format for "a list of mods someone should have".
//
// Used for two things that are the same problem:
//   - a mod PACK a player shares (Scriptorium makes it, the Mods screen's "Install Pack" reads it);
//   - the lobby HOST's mod list (mpcheck.c sends it to every player, "Match host" applies it).
//
// Pure C (no Windows, no game): shared by version.dll and Scriptorium.exe and tested natively
// (tools/test_modlist.c).
//
// Three spellings of the same list:
//   text   "1|<name>|<id>:<version>:<flags>|<id>..."   flags: h = on the Mod Hub, x = switched off.
//          Empty fields at the end of an entry are left out ("LastStand:2.5:h", "MyMod:1.0", "Other").
//          '|' and ':' cannot be in a Windows folder name, so ids need no escaping.
//          This is what the lobby sends (in chunks) and what a share code holds.
//   code   "WLP1-<base64url of the text>-<4 hex check>"   the share code a player copies.
//   json   { "wlpack": 1, "name": "...", "mods": [ { "id": "...", "version": "..." }, ... ] }
//          the .wlpack file; "version" optional, extra keys are ignored.
#ifndef WL_MODLIST_H
#define WL_MODLIST_H

#include <stddef.h>

#define ML_MAX_MODS   64
#define ML_TEXT_MAX   4096      // longest list text (lobby and code)
#define ML_CODE_MAX   6000      // longest share code (base64 of ML_TEXT_MAX + prefix + check)
#define ML_CHUNK      96        // list text bytes per lobby line (same as the [WLS] settings lines)
#define ML_LINE_TAG   "[WLS] @mods "   // lobby line: ML_LINE_TAG "<part>/<parts>|<chunk>"

typedef struct {
    char id[64];        // mod folder name
    char version[32];   // "" = any version
    int off;            // listed but switched off (a host's list only holds mods that are on)
    int hub;            // the sender found it on the Mod Hub in this version
} MlMod;

typedef struct {
    char name[64];      // pack name; empty for a lobby list
    int count;
    MlMod mods[ML_MAX_MODS];
} MlList;

// Sorts by id (ASCII case-insensitive) and drops repeated ids: every machine writes the same text.
void ml_normalize(MlList *l);
const MlMod *ml_find(const MlList *l, const char *id);

// Text form. to_text returns the length, or -1 if it does not fit / the list is not valid.
// from_text returns 0, or -1 with a reason in err.
int ml_to_text(const MlList *l, char *out, size_t cap);
int ml_from_text(const char *text, MlList *out, char *err, size_t err_cap);

// Share code. from_code finds the code anywhere in `text` (a clipboard may hold more around it)
// and ignores white space inside it.
int ml_to_code(const MlList *l, char *out, size_t cap);
int ml_from_code(const char *text, MlList *out, char *err, size_t err_cap);

// .wlpack JSON (pretty, "\n" line ends).
int ml_to_json(const MlList *l, char *out, size_t cap);
int ml_from_json(const char *json, MlList *out, char *err, size_t err_cap);

// A share code or .wlpack JSON, whichever the text is.
int ml_parse_any(const char *text, MlList *out, char *err, size_t err_cap);

// ---- lobby transport: the text cut into ML_CHUNK pieces, one chat line each ----
int ml_chunk_count(size_t text_len);
// Line `part` (1-based) of `parts`; returns its length or -1.
int ml_chunk_line(const char *text, int part, int parts, char *line, size_t cap);
typedef struct { int parts, got; char text[ML_TEXT_MAX]; } MlRx;
// Feeds one received line. 1 = the list is complete (rx->text), 0 = more to come or not for us,
// -1 = not a mod list line at all. Out of order parts start over with the next part 1.
int ml_rx_feed(MlRx *rx, const char *line);

// ---- comparing a wanted list with what a player has ----
enum { ML_MISSING = 1, ML_VERSION, ML_OFF, ML_EXTRA };
enum {
    ML_ACT_NONE = 0,
    ML_ACT_INSTALL,     // download from the Mod Hub
    ML_ACT_UPDATE,      // replace with the Mod Hub's version
    ML_ACT_ENABLE,      // switch on
    ML_ACT_DISABLE,     // switch off (never deleted)
    ML_ACT_ASK,         // not on the Mod Hub: the player must get it from the host / pack author
    ML_ACT_HUB_OTHER,   // the Mod Hub has another version than the wanted one
    ML_ACT_NEEDS_WL,    // the Mod Hub's version needs a newer Wololoader
    ML_ACT_UNKNOWN,     // Mod Hub list not known yet (only in a preview)
};

typedef struct {
    int kind;           // ML_MISSING ...
    int action;         // ML_ACT_... (set by ml_plan)
    int host_hub;       // the wanted list says it is on the Mod Hub
    char id[64];
    char want[32];      // wanted version ("" = any)
    char have[32];      // the player's version
    char hub[32];       // the Mod Hub's version (ml_plan)
} MlDiffItem;

typedef struct {
    int count;
    int n_missing, n_version, n_off, n_extra;
    MlDiffItem items[ML_MAX_MODS * 2];
} MlDiff;

// local: every mod the player has (off = 1 for those switched off).
// strict (lobby): versions must be equal and mods that are on but not wanted are ML_EXTRA.
// not strict (pack): the wanted version is a minimum and other mods are left alone.
// "WololoaderBase" is compared by on/off only (its version belongs to the Wololoader version).
void ml_diff(const MlList *want, const MlList *local, int strict, MlDiff *out);

// What the Mod Hub has for an id: 1 = found (version, requires_wololoader filled), 0 = not there,
// -1 = the list is not known yet.
typedef int (*MlHubLookup)(const char *id, char *version, size_t vcap, char *requires_wl, size_t rcap, void *user);
// Fills action / hub of every item. wl_version = this Wololoader ("0.7.5").
void ml_plan(MlDiff *d, MlHubLookup lookup, void *user, const char *wl_version, int strict);
// Items the plan cannot fix by itself (ML_ACT_ASK, ML_ACT_HUB_OTHER, ML_ACT_NEEDS_WL).
int ml_plan_unsolved(const MlDiff *d);

// "2 missing, 1 other version, 1 to switch on, 1 to switch off" ("" when nothing differs).
void ml_diff_summary(const MlDiff *d, char *out, size_t cap);
// One line for a person: what is wrong with this mod and what will be done.
void ml_item_text(const MlDiffItem *it, int strict, char *out, size_t cap);

#endif
