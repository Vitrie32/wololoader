// Fast unit queries for the Lua API: pure logic, see fastq.h. Native test: tools/test_fastq.c.
#include "fastq.h"
#include <stdlib.h>
#include <string.h>

// ---- filter ----
void wl_filter_init(WlUnitFilter *f) {
    memset(f, 0, sizeof *f);
    f->cls = -1;
    f->buildings = -1;
}
void wl_filter_add_type(WlUnitFilter *f, int type, int except) {
    if (type < 0 || type > 65535) return;
    if (except) { f->except[type >> 3] |= (unsigned char)(1 << (type & 7)); f->use_except = 1; }
    else { f->types[type >> 3] |= (unsigned char)(1 << (type & 7)); f->use_types = 1; }
}
int wl_filter_pass(const WlUnitFilter *f, const WlUnitRec *r) {
    int t = (unsigned short)r->type;
    if (f->use_types && !(f->types[t >> 3] & (1 << (t & 7)))) return 0;
    if (f->use_except && (f->except[t >> 3] & (1 << (t & 7)))) return 0;
    if (f->cls >= 0 && r->cls != f->cls) return 0;
    if (f->buildings >= 0 && (r->building != 0) != (f->buildings != 0)) return 0;
    // Alive: a killed unit stays in the list while it plays its dying animation and lies as a
    // corpse (state 3..6, re/FINDINGS.md "Object state byte"); scans skip only state 7.
    if (f->alive && r->state >= 3) return 0;
    return 1;
}
int wl_filter_apply(const WlUnitFilter *f, WlUnitRec *recs, int n) {
    int k = 0;
    for (int i = 0; i < n; i++)
        if (wl_filter_pass(f, &recs[i])) { if (k != i) recs[k] = recs[i]; k++; }
    return k;
}

// ---- occupancy ----
void wl_occ_clear(WlOcc *o) { memset(o, 0, sizeof *o); }

int wl_occ_pad(int is_gaia, int master_type, int cls) {
    if (is_gaia) { if (cls == 58 || cls == 9 || cls == 7) return -1; }
    else if (master_type != 80) return -1;                 // players: only buildings block
    return master_type == 80 ? 2 : 0;                      // buildings cover more than one tile
}

void wl_occ_mark(WlOcc *o, float x, float y, int pad) {
    int tx = (int)x, ty = (int)y;                          // same truncation as the old scan
    for (int dx = -pad; dx <= pad; dx++)
        for (int dy = -pad; dy <= pad; dy++) {
            int a = tx + dx, b = ty + dy;
            if (a >= 0 && b >= 0 && a < WL_OCC_DIM && b < WL_OCC_DIM) o->cell[a][b] = 1;
        }
}

static int occ_at(const WlOcc *o, int a, int b) {
    return a >= 0 && b >= 0 && a < WL_OCC_DIM && b < WL_OCC_DIM && o->cell[a][b];
}

// The old code (gameapi.c ga_free_spot) marked a (2r+1)^2 window around (cx, cy) and looked only
// inside it: a neighbour tile outside the window never blocked. The same rule is kept here
// (`inside`), so both give the same tile for the same game state.
int wl_occ_free_spot(const WlOcc *o, float fx, float fy, int r, float *ox, float *oy) {
    if (r < 1) r = 1;
    if (r > WL_OCC_MAX_R) r = WL_OCC_MAX_R;
    int cx = (int)fx, cy = (int)fy;
    for (int d = 0; d <= r; d++)
        for (int dx = -d; dx <= d; dx++)
            for (int dy = -d; dy <= d; dy++) {
                if (dx != -d && dx != d && dy != -d && dy != d) continue;
                if (cx + dx < 2 || cy + dy < 2) continue;
                int ok = !occ_at(o, cx + dx, cy + dy);
                for (int k = -1; ok && k <= 1; k++)
                    for (int l = -1; ok && l <= 1; l++) {
                        int ex = dx + k, ey = dy + l;
                        int inside = ex >= -r && ex <= r && ey >= -r && ey <= r;
                        if (inside && occ_at(o, cx + ex, cy + ey)) ok = 0;
                    }
                if (ok) { *ox = (float)(cx + dx) + 0.5f; *oy = (float)(cy + dy) + 0.5f; return 1; }
            }
    return 0;
}

// ---- grid ----
static int cell_coord(float v) {
    int c = (int)v >> WL_GRID_SHIFT;
    if (v < 0) c = 0;
    if (c < 0) c = 0;
    if (c >= WL_GRID_DIM) c = WL_GRID_DIM - 1;
    return c;
}
static int cell_of(const WlUnitRec *r) { return cell_coord(r->x) * WL_GRID_DIM + cell_coord(r->y); }

size_t wl_grid_bytes(int n) { return sizeof(int) * (size_t)(WL_GRID_CELLS + 1 + (n > 0 ? n : 0)); }

void wl_grid_build(WlGrid *g, const WlUnitRec *recs, int n, void *mem) {
    g->recs = recs;
    g->n = n;
    g->start = (int *)mem;
    g->item = g->start + WL_GRID_CELLS + 1;
    memset(g->start, 0, sizeof(int) * (WL_GRID_CELLS + 1));
    for (int i = 0; i < n; i++) g->start[cell_of(&recs[i]) + 1]++;
    for (int c = 0; c < WL_GRID_CELLS; c++) g->start[c + 1] += g->start[c];
    // counting sort, stable: inside a cell the indexes ascend. start[c] is used as the fill
    // cursor and shifted back afterwards.
    for (int i = 0; i < n; i++) g->item[g->start[cell_of(&recs[i])]++] = i;
    for (int c = WL_GRID_CELLS; c > 0; c--) g->start[c] = g->start[c - 1];
    g->start[0] = 0;
}

static void cell_range(float lo, float hi, int *a, int *b) {
    *a = cell_coord(lo);
    *b = cell_coord(hi);
}

int wl_grid_nearest(const WlGrid *g, float x, float y, float r, float *d2_out) {
    int best = -1;
    float bd = 0;
    int ax = 0, bx = WL_GRID_DIM - 1, ay = 0, by = WL_GRID_DIM - 1;
    float r2 = r * r;
    if (r > 0) { cell_range(x - r, x + r, &ax, &bx); cell_range(y - r, y + r, &ay, &by); }
    for (int cxx = ax; cxx <= bx; cxx++)
        for (int cyy = ay; cyy <= by; cyy++) {
            int c = cxx * WL_GRID_DIM + cyy;
            for (int k = g->start[c]; k < g->start[c + 1]; k++) {
                int i = g->item[k];
                float dx = g->recs[i].x - x, dy = g->recs[i].y - y;
                float d = dx * dx + dy * dy;
                if (r > 0 && d > r2) continue;
                // cells are visited in a fixed order, but not in index order: the index decides ties
                if (best < 0 || d < bd || (d == bd && i < best)) { best = i; bd = d; }
            }
        }
    if (best >= 0 && d2_out) *d2_out = bd;
    return best;
}

static int cmp_int(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

int wl_grid_in_range(const WlGrid *g, float x, float y, float r, int *out, int max) {
    int n = 0, ax, bx, ay, by;
    float r2 = r * r;
    if (r <= 0) return 0;
    cell_range(x - r, x + r, &ax, &bx);
    cell_range(y - r, y + r, &ay, &by);
    for (int cxx = ax; cxx <= bx; cxx++)
        for (int cyy = ay; cyy <= by; cyy++) {
            int c = cxx * WL_GRID_DIM + cyy;
            for (int k = g->start[c]; k < g->start[c + 1]; k++) {
                int i = g->item[k];
                float dx = g->recs[i].x - x, dy = g->recs[i].y - y;
                if (dx * dx + dy * dy > r2) continue;
                if (n < max) out[n] = i;
                n++;
            }
        }
    qsort(out, (size_t)(n < max ? n : max), sizeof(int), cmp_int);   // object-list order
    return n;
}

// ---- tracker ----
// Entries are kept sorted by id (as unsigned: any fixed order will do). LSD radix sort, 4 passes of
// 8 bits: the lists are a few thousand ids, and the C library's qsort was the slowest part here.
static void sort_ents(WlTrkEnt *a, WlTrkEnt *tmp, int n) {
    for (int shift = 0; shift < 32; shift += 8) {
        int cnt[257];
        memset(cnt, 0, sizeof cnt);
        for (int i = 0; i < n; i++) cnt[(((unsigned)a[i].id >> shift) & 255) + 1]++;
        for (int k = 0; k < 256; k++) cnt[k + 1] += cnt[k];
        for (int i = 0; i < n; i++) tmp[cnt[((unsigned)a[i].id >> shift) & 255]++] = a[i];
        WlTrkEnt *t = a; a = tmp; tmp = t;
    }                                   // 4 passes: the result is back in the first array
}
static int find_ent(const WlTrkEnt *e, int n, int id) {
    int lo = 0, hi = n - 1;
    unsigned key = (unsigned)id;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        unsigned v = (unsigned)e[mid].id;
        if (v == key) return mid;
        if (v < key) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

int wl_trk_prev_count(const WlTracker *t) { return t->valid ? t->nprev : 0; }

int wl_trk_diff(WlTracker *t, const WlUnitRec *cur, int n, unsigned char *flags,
                int *died, int died_max, int *ndied) {
    if (n < 0) n = 0;
    WlTrkEnt *now = (WlTrkEnt *)malloc(sizeof(WlTrkEnt) * 2 * (size_t)(n > 0 ? n : 1));   // + sort scratch
    if (!now) return -1;
    if (t->valid && t->nprev > t->seen_cap) {
        unsigned char *s = (unsigned char *)realloc(t->seen, (size_t)t->nprev);
        if (!s) { free(now); return -1; }
        t->seen = s;
        t->seen_cap = t->nprev;
    }
    *ndied = 0;
    if (flags && n > 0) memset(flags, 0, (size_t)n);
    if (t->valid && t->nprev > 0) memset(t->seen, 0, (size_t)t->nprev);
    for (int i = 0; i < n; i++) {
        int built = cur[i].building && cur[i].state == 2;
        now[i].id = cur[i].id;
        now[i].built = built;
        if (!t->valid) continue;
        int k = find_ent(t->prev, t->nprev, cur[i].id);
        if (k < 0) flags[i] |= WL_TRK_BORN;
        else t->seen[k] = 1;
        if (built && (k < 0 || !t->prev[k].built)) flags[i] |= WL_TRK_BUILT;
    }
    if (t->valid)
        for (int k = 0; k < t->nprev; k++)
            if (!t->seen[k]) {
                if (*ndied < died_max) died[*ndied] = t->prev[k].id;
                (*ndied)++;
            }
    sort_ents(now, now + (n > 0 ? n : 1), n);
    int was_valid = t->valid;
    free(t->prev);
    t->prev = now;
    t->nprev = n;
    t->cap = n;
    t->valid = 1;
    return was_valid;
}

void wl_trk_reset(WlTracker *t) { t->valid = 0; t->nprev = 0; }

void wl_trk_free(WlTracker *t) {
    free(t->prev);
    free(t->seen);
    memset(t, 0, sizeof *t);
}
