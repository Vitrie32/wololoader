// Native test of the pure logic behind the fast Lua queries and the batched game commands:
// src/fastq.c (occupancy snapshot for Game.FreeSpot, grid for Game.Snapshot, unit tracker for the
// polled unit events, unit filter) and src/cmdq.c (command queue: merging, splitting at 60 ids /
// 25 creates, executor-side helpers).
// Build and run from wololoader/:
//   gcc -O2 -Wall -Wextra -std=c11 -Isrc -o $HOME/.cache/wl-test/test_fastq tools/test_fastq.c src/fastq.c src/cmdq.c -lm && $HOME/.cache/wl-test/test_fastq
// Exit code 0 = all checks passed.
#define _POSIX_C_SOURCE 199309L
#include "fastq.h"
#include "cmdq.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int g_fail, g_checks;
#define CHECK(c) do { g_checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_fail = 1; } } while (0)

static unsigned g_seed = 12345;
static unsigned rnd(void) { g_seed = g_seed * 1103515245u + 12345u; return (g_seed >> 8) & 0xffffff; }
static float frand(float max) { return (float)rnd() / 16777216.0f * max; }
static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

// ---- reference: the old Game.FreeSpot (gameapi.c ga_free_spot), on plain arrays ----
typedef struct { float x, y; int gaia, mtype, cls; } Obj;
#define FS_MAX 24
static unsigned char g_fs[2 * FS_MAX + 1][2 * FS_MAX + 1];
static int ref_free_spot(const Obj *o, int n, float fx, float fy, int r, float *ox, float *oy) {
    if (r < 1) r = 1;
    if (r > FS_MAX) r = FS_MAX;
    int cx = (int)fx, cy = (int)fy;
    memset(g_fs, 0, sizeof g_fs);
    for (int i = 0; i < n; i++) {
        int type = o[i].mtype, cls = o[i].cls;
        if (o[i].gaia) { if (cls == 58 || cls == 9 || cls == 7) continue; }
        else if (type != 80) continue;
        int tx = (int)o[i].x - cx + r, ty = (int)o[i].y - cy + r;
        int pad = (type == 80) ? 2 : 0;
        for (int dx = -pad; dx <= pad; dx++)
            for (int dy = -pad; dy <= pad; dy++) {
                int a = tx + dx, b = ty + dy;
                if (a >= 0 && b >= 0 && a <= 2 * r && b <= 2 * r) g_fs[a][b] = 1;
            }
    }
    for (int d = 0; d <= r; d++)
        for (int dx = -d; dx <= d; dx++)
            for (int dy = -d; dy <= d; dy++) {
                if (dx != -d && dx != d && dy != -d && dy != d) continue;
                int a = dx + r, b = dy + r;
                if (cx + dx < 2 || cy + dy < 2) continue;
                int ok = !g_fs[a][b];
                for (int k = -1; ok && k <= 1; k++)
                    for (int l = -1; ok && l <= 1; l++) {
                        int aa = a + k, bb = b + l;
                        if (aa >= 0 && bb >= 0 && aa <= 2 * r && bb <= 2 * r && g_fs[aa][bb]) ok = 0;
                    }
                if (ok) { *ox = cx + dx + 0.5f; *oy = cy + dy + 0.5f; return 1; }
            }
    return 0;
}

static WlOcc g_occ;
static void test_occ(void) {
    printf("-- occupancy snapshot vs the old per-call scan\n");
    enum { N = 9000 };
    static Obj o[N];
    int mismatches = 0, found = 0, none = 0;
    for (int round = 0; round < 6; round++) {
        float map = round < 3 ? 120.0f : 240.0f;
        for (int i = 0; i < N; i++) {
            o[i].gaia = i < 6000;
            // forests: clumps, so that free spots are sometimes far away or missing
            float cxm = (float)(rnd() % 12) * map / 12.0f, cym = (float)(rnd() % 12) * map / 12.0f;
            o[i].x = round % 3 == 2 ? frand(map) : cxm + frand(map / 10.0f);
            o[i].y = round % 3 == 2 ? frand(map) : cym + frand(map / 10.0f);
            o[i].mtype = o[i].gaia ? (rnd() % 5 ? 10 : 70) : (rnd() % 4 ? 70 : 80);
            static const int classes[] = { 15, 58, 9, 7, 8, 32, 3, 4 };
            o[i].cls = classes[rnd() % 8];
        }
        wl_occ_clear(&g_occ);
        for (int i = 0; i < N; i++) {
            int pad = wl_occ_pad(o[i].gaia, o[i].mtype, o[i].cls);
            if (pad >= 0) wl_occ_mark(&g_occ, o[i].x, o[i].y, pad);
        }
        for (int q = 0; q < 4000; q++) {
            float fx = frand(map + 8.0f) - 2.0f, fy = frand(map + 8.0f) - 2.0f;
            int r = q % 7 == 0 ? (int)(rnd() % 40) - 3 : 1 + (int)(rnd() % 24);
            float ax = -1, ay = -1, bx = -1, by = -1;
            int a = ref_free_spot(o, N, fx, fy, r, &ax, &ay);
            int b = wl_occ_free_spot(&g_occ, fx, fy, r, &bx, &by);
            if (a != b || (a && (ax != bx || ay != by))) {
                if (mismatches++ < 5) printf("  mismatch at (%.2f, %.2f) r=%d: old %d (%.1f, %.1f), new %d (%.1f, %.1f)\n", fx, fy, r, a, ax, ay, b, bx, by);
            }
            if (a) found++; else none++;
        }
    }
    printf("  24000 queries: %d found a spot, %d found none, %d mismatches\n", found, none, mismatches);
    CHECK(mismatches == 0);
    CHECK(found > 1000 && none > 100);          // both outcomes are covered
    CHECK(wl_occ_pad(1, 10, 58) == -1 && wl_occ_pad(1, 10, 15) == 0 && wl_occ_pad(0, 70, 4) == -1 && wl_occ_pad(0, 80, 3) == 2);

    // cost: one snapshot + 100 lookups against 100 full scans
    double t0 = now_ms();
    float x, y;
    volatile int sink = 0;
    for (int k = 0; k < 100; k++) sink += ref_free_spot(o, N, frand(200), frand(200), 12, &x, &y);
    double t1 = now_ms();
    wl_occ_clear(&g_occ);
    for (int i = 0; i < N; i++) {
        int pad = wl_occ_pad(o[i].gaia, o[i].mtype, o[i].cls);
        if (pad >= 0) wl_occ_mark(&g_occ, o[i].x, o[i].y, pad);
    }
    for (int k = 0; k < 100; k++) sink += wl_occ_free_spot(&g_occ, frand(200), frand(200), 12, &x, &y);
    double t2 = now_ms();
    printf("  100 FreeSpot calls, 9000 objects: old %.3f ms, snapshot %.3f ms (%d found)\n", t1 - t0, t2 - t1, (int)sink);
}

static void test_grid(void) {
    printf("-- grid: nearest / in range vs brute force\n");
    enum { N = 8000 };
    static WlUnitRec r[N];
    static int in[N], ref[N];
    for (int i = 0; i < N; i++) {
        r[i].id = 1000 + i;
        // whole tiles for many units, so equal distances happen and the tie rule is exercised
        r[i].x = i % 3 ? (float)(rnd() % 240) : frand(240.0f) - 5.0f;
        r[i].y = i % 3 ? (float)(rnd() % 240) : frand(240.0f) - 5.0f;
    }
    r[7].x = 600.0f; r[7].y = 700.0f;            // outside the grid: clamped into a border cell
    void *mem = malloc(wl_grid_bytes(N));
    WlGrid g;
    wl_grid_build(&g, r, N, mem);
    int bad = 0, ties = 0;
    for (int q = 0; q < 6000; q++) {
        float x = q % 5 ? (float)(rnd() % 250) : frand(260.0f) - 10.0f, y = q % 5 ? (float)(rnd() % 250) : frand(260.0f) - 10.0f;
        float rad = q % 4 == 0 ? 0.0f : 1.0f + frand(30.0f);
        int best = -1; float bd = 0;
        for (int i = 0; i < N; i++) {
            float dx = r[i].x - x, dy = r[i].y - y, d = dx * dx + dy * dy;
            if (rad > 0 && d > rad * rad) continue;
            if (best < 0 || d < bd) { best = i; bd = d; } else if (d == bd) ties++;
        }
        float d2 = -1;
        int got = wl_grid_nearest(&g, x, y, rad, &d2);
        if (got != best || (got >= 0 && d2 != bd)) bad++;
        if (rad > 0) {
            int nref = 0;
            for (int i = 0; i < N; i++) {
                float dx = r[i].x - x, dy = r[i].y - y;
                if (dx * dx + dy * dy <= rad * rad) ref[nref++] = i;
            }
            int n = wl_grid_in_range(&g, x, y, rad, in, N);
            if (n != nref || memcmp(in, ref, sizeof(int) * (size_t)n) != 0) bad++;
        }
    }
    printf("  6000 queries, %d equal-distance cases, %d wrong\n", ties, bad);
    CHECK(bad == 0 && ties > 0);
    float d2;
    CHECK(wl_grid_nearest(&g, 600.0f, 700.0f, 1.0f, &d2) == 7 && d2 == 0.0f);
    CHECK(wl_grid_in_range(&g, 100.0f, 100.0f, 0.0f, in, N) == 0);
    WlGrid e;
    wl_grid_build(&e, r, 0, mem);
    CHECK(wl_grid_nearest(&e, 1, 1, 0, &d2) == -1);

    double t0 = now_ms();
    volatile int sink = 0;
    for (int rep = 0; rep < 10; rep++) {
        wl_grid_build(&g, r, N, mem);
        for (int i = 0; i < 1000; i++) sink += wl_grid_nearest(&g, r[i].x + 0.3f, r[i].y, 7.0f, &d2);
    }
    double t1 = now_ms();
    printf("  grid of 8000 units + 1000 nearest (r = 7): %.3f ms (%d)\n", (t1 - t0) / 10, (int)sink);
    free(mem);
}

static void test_filter(void) {
    printf("-- filter\n");
    static WlUnitFilter f;
    WlUnitRec r[5] = { { 1, 0, 0, 0, 109, 3, 1, 1, 2, 0 }, { 2, 0, 0, 0, 83, 4, 1, 0, 2, 0 }, { 3, 0, 0, 0, 12, 3, 1, 1, 0, 0 },
                       { 4, 0, 0, 0, 837, 11, 1, 0, 2, 1 }, { 5, 0, 0, 0, 83, 4, 1, 0, 2, 0 } };
    WlUnitRec t[5];
    wl_filter_init(&f);
    memcpy(t, r, sizeof r);
    CHECK(wl_filter_apply(&f, t, 5) == 5);
    wl_filter_add_type(&f, 83, 0); wl_filter_add_type(&f, 837, 0); wl_filter_add_type(&f, -4, 0); wl_filter_add_type(&f, 70000, 0);
    CHECK(wl_filter_apply(&f, t, 5) == 3 && t[0].id == 2 && t[1].id == 4 && t[2].id == 5);
    wl_filter_init(&f);
    wl_filter_add_type(&f, 837, 1);
    f.buildings = 0;
    memcpy(t, r, sizeof r);
    CHECK(wl_filter_apply(&f, t, 5) == 2 && t[0].id == 2 && t[1].id == 5);
    wl_filter_init(&f);
    f.cls = 3; f.buildings = 1;
    memcpy(t, r, sizeof r);
    CHECK(wl_filter_apply(&f, t, 5) == 2 && t[0].id == 1 && t[1].id == 3);
    wl_filter_init(&f);                         // Alive: unit 5 is dying (state 3)
    f.alive = 1;
    memcpy(t, r, sizeof r);
    t[4].state = 3;
    CHECK(wl_filter_apply(&f, t, 5) == 4 && t[3].id == 4);
}

static void test_tracker(void) {
    printf("-- tracker\n");
    WlTracker t;
    memset(&t, 0, sizeof t);
    WlUnitRec a[6] = { { 10, 0, 0, 0, 109, 3, 1, 1, 2, 0 }, { 30, 0, 0, 0, 12, 3, 1, 1, 0, 0 }, { 20, 0, 0, 0, 83, 4, 1, 0, 2, 0 } };
    unsigned char fl[8];
    int died[8], nd = -1;
    CHECK(wl_trk_prev_count(&t) == 0);
    CHECK(wl_trk_diff(&t, a, 3, fl, died, 8, &nd) == 0 && nd == 0 && !fl[0] && !fl[1] && !fl[2]);   // first look
    CHECK(wl_trk_diff(&t, a, 3, fl, died, 8, &nd) == 1 && nd == 0 && !fl[0] && !fl[1] && !fl[2]);   // nothing changed
    a[1].state = 2;                                           // the foundation (30) is finished
    a[3] = (WlUnitRec){ 5, 0, 0, 0, 70, 3, 1, 1, 2, 0 };      // a house, new and finished at once
    a[4] = (WlUnitRec){ 40, 0, 0, 0, 83, 4, 1, 0, 2, 0 };     // a villager
    CHECK(wl_trk_prev_count(&t) == 3);
    CHECK(wl_trk_diff(&t, a, 5, fl, died, 8, &nd) == 1 && nd == 0);
    CHECK(fl[0] == 0 && fl[1] == WL_TRK_BUILT && fl[2] == 0 && fl[3] == (WL_TRK_BORN | WL_TRK_BUILT) && fl[4] == WL_TRK_BORN);
    WlUnitRec b[3] = { a[4], a[0], a[3] };                    // 30 and 20 are gone, the list order changed
    CHECK(wl_trk_diff(&t, b, 3, fl, died, 8, &nd) == 1 && nd == 2 && died[0] == 20 && died[1] == 30);
    CHECK(!fl[0] && !fl[1] && !fl[2]);
    CHECK(wl_trk_diff(&t, b, 0, fl, died, 8, &nd) == 1 && nd == 3 && died[0] == 5 && died[1] == 10 && died[2] == 40);
    CHECK(wl_trk_diff(&t, b, 3, fl, died, 8, &nd) == 1 && nd == 0 && fl[0] == WL_TRK_BORN && fl[2] == (WL_TRK_BORN | WL_TRK_BUILT));
    wl_trk_reset(&t);
    CHECK(wl_trk_diff(&t, b, 3, fl, died, 8, &nd) == 0 && nd == 0 && !fl[0]);                        // new game: first look again
    wl_trk_free(&t);

    // 8 players x 1000 units, 1 % change per second
    enum { N = 1000 };
    static WlUnitRec u[N];
    static unsigned char f2[N];
    static int d2[N];
    WlTracker tp[8];
    memset(tp, 0, sizeof tp);
    for (int i = 0; i < N; i++) u[i] = (WlUnitRec){ i * 3 + 1, 0, 0, 0, 83, 4, 1, 0, 2, 0 };
    for (int p = 0; p < 8; p++) wl_trk_diff(&tp[p], u, N, f2, d2, N, &nd);
    double t0 = now_ms();
    int events = 0;
    for (int rep = 0; rep < 100; rep++)
        for (int p = 0; p < 8; p++) {
            for (int k = 0; k < 10; k++) u[rnd() % N].id = 100000 + (int)(rnd() % 1000000);
            wl_trk_diff(&tp[p], u, N, f2, d2, N, &nd);
            events += nd;
        }
    double t1 = now_ms();
    printf("  one poll of 8 players x 1000 units: %.3f ms (%d deaths seen)\n", (t1 - t0) / 100, events);
    CHECK(events > 0);
    for (int p = 0; p < 8; p++) wl_trk_free(&tp[p]);
}

// ---- command queue ----
static int g_live;                       // packets allocated and not released / sent
static void *t_alloc(size_t n) { g_live++; return calloc(1, n); }
static void t_release(void *p) { g_live--; free(p); }
static unsigned char *mk_order(int type, int pbyte, int target, float x, float y, int n, const int *ids) {
    unsigned char *p = (unsigned char *)t_alloc((size_t)(WL_ORDER_HDR + 4 * n));
    p[0] = (unsigned char)type; p[1] = (unsigned char)pbyte; p[8] = (unsigned char)n;
    memcpy(p + 4, &target, 4); memcpy(p + 0xc, &x, 4); memcpy(p + 0x10, &y, 4);
    memcpy(p + WL_ORDER_HDR, ids, (size_t)(4 * n));
    return p;
}
static unsigned char *mk_attack(int pbyte, int unit, int target, float x) { return mk_order(0, pbyte, target, x, 7.0f, 1, &unit); }
static unsigned char *mk_move(int pbyte, int unit, float x, float y) { return mk_order(3, pbyte, -1, x, y, 1, &unit); }
static unsigned char *mk_spawn(int pid, int type, float x, float y) {
    unsigned char *p = (unsigned char *)t_alloc(20);
    short t = (short)type;
    p[0] = 4; p[4] = (unsigned char)pid; memcpy(p + 2, &t, 2); memcpy(p + 8, &x, 4); memcpy(p + 12, &y, 4);
    return p;
}
static unsigned char *mk_spawn_nc(int pid, int type, float x, float y) {
    unsigned char *p = (unsigned char *)t_alloc(16);
    short t = (short)type;
    p[0] = 5; p[1] = (unsigned char)pid; p[3] = WL_SPAWN_NC_MARK; memcpy(p + 4, &t, 2); memcpy(p + 8, &x, 4); memcpy(p + 12, &y, 4);
    return p;
}
static unsigned char *mk_plain(int size) {
    unsigned char *p = (unsigned char *)t_alloc((size_t)size);
    p[0] = 5; p[3] = 0x57;
    return p;
}
static int order_id(const unsigned char *p, int i) { int v; memcpy(&v, p + WL_ORDER_HDR + 4 * i, 4); return v; }
// "sends" the front packet: returns it (the caller frees it, like the game would)
static unsigned char *take(WlCmdQ *q, int *size, int *sender, int *kind) {
    WlQItem *it = wl_cmdq_front(q);
    if (!it) return NULL;
    wl_cmdq_finish(it);
    unsigned char *p = it->pkt;
    *size = it->size; *sender = it->sender; *kind = it->kind;
    wl_cmdq_pop(q);
    return p;
}
static int alive_even(int id, void *ctx) { (void)ctx; return id % 2 == 0; }
static int alive_none(int id, void *ctx) { (void)id; (void)ctx; return 0; }

static WlCmdQ g_q;
static void test_cmdq(void) {
    printf("-- command queue: merging and splitting\n");
    WlCmdQ *q = &g_q;
    memset(q, 0, sizeof *q);
    q->alloc = t_alloc; q->release = t_release;
    int size = 0, sender = 0, kind = 0;
    unsigned char *p;

    // 1. 150 units attack one target: 60 + 60 + 30
    for (int i = 0; i < 150; i++) CHECK(wl_cmdq_push(q, mk_attack(0, 500 + i, 9, (float)i), WL_ORDER_HDR + 4, 2) == 1);
    CHECK(q->len == 3 && q->merged == 147 && g_live == 3);
    int next = 500;
    for (int k = 0; k < 3; k++) {
        p = take(q, &size, &sender, &kind);
        int n = k < 2 ? 60 : 30, t;
        float x;
        memcpy(&t, p + 4, 4); memcpy(&x, p + 0xc, 4);
        CHECK(p[0] == 0 && p[1] == 0 && p[2] == WL_ORDER_MARK && p[8] == n && size == WL_ORDER_HDR + 4 * n && size <= WL_BATCH_BYTES);
        CHECK(t == 9 && sender == 2 && x == (float)(k * 60));          // x/y of the first order of the packet
        for (int i = 0; i < n; i++) CHECK(order_id(p, i) == next++);
        g_live--; free(p);
    }
    CHECK(q->len == 0 && g_live == 0);

    // 2. one order alone goes out exactly as it came (no mark)
    unsigned char ref[WL_ORDER_HDR + 4];
    p = mk_attack(3, 77, 9, 1.0f);
    memcpy(ref, p, sizeof ref);
    wl_cmdq_push(q, p, sizeof ref, 3);
    p = take(q, &size, &sender, &kind);
    CHECK(size == (int)sizeof ref && memcmp(p, ref, sizeof ref) == 0 && sender == 3);
    g_live--; free(p);

    // 3. interleaved targets merge across each other; a unit's second order stays behind its first
    wl_cmdq_push(q, mk_attack(0, 1, 100, 0), 24, 2);   // A: 1 -> 100
    wl_cmdq_push(q, mk_attack(0, 2, 200, 0), 24, 2);   // B: 2 -> 200
    wl_cmdq_push(q, mk_attack(0, 3, 100, 5), 24, 2);   // joins A (attack: x/y do not matter)
    wl_cmdq_push(q, mk_attack(0, 2, 100, 0), 24, 2);   // unit 2 again: must NOT pass B -> new packet C
    wl_cmdq_push(q, mk_attack(0, 4, 200, 0), 24, 2);   // may pass C (no unit 4 there), joins B
    wl_cmdq_push(q, mk_attack(0, 5, 100, 0), 24, 2);   // joins C (the nearest one going to 100)
    wl_cmdq_push(q, mk_attack(0, 6, 100, 0), 24, 1);   // another sender: its own packet
    wl_cmdq_push(q, mk_attack(4, 7, 100, 0), 24, 2);   // another player byte: its own packet
    CHECK(q->len == 5);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 2 && order_id(p, 0) == 1 && order_id(p, 1) == 3 && p[2] == WL_ORDER_MARK); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 2 && order_id(p, 0) == 2 && order_id(p, 1) == 4); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 2 && order_id(p, 0) == 2 && order_id(p, 1) == 5); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 1 && order_id(p, 0) == 6 && sender == 1 && p[2] == 0); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 1 && order_id(p, 0) == 7 && p[1] == 4); g_live--; free(p);
    CHECK(q->len == 0 && g_live == 0);

    // 4. moves merge only for the same point; never with an attack; a plain command is a wall
    wl_cmdq_push(q, mk_move(0, 1, 10, 10), 24, 0);
    wl_cmdq_push(q, mk_move(0, 2, 10, 10), 24, 0);     // joins
    wl_cmdq_push(q, mk_move(0, 3, 10, 11), 24, 0);     // another point
    wl_cmdq_push(q, mk_attack(0, 4, -1, 10), 24, 0);   // attack without target: x/y must match too
    wl_cmdq_push(q, mk_plain(8), 8, -1);
    wl_cmdq_push(q, mk_move(0, 5, 10, 10), 24, 0);     // behind the plain command: no merge across it
    CHECK(q->len == 5);
    p = take(q, &size, &sender, &kind); CHECK(p[0] == 3 && p[8] == 2 && size == 28); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[0] == 3 && p[8] == 1); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[0] == 0 && p[8] == 1); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(kind == WL_Q_PLAIN && size == 8); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(p[0] == 3 && p[8] == 1 && order_id(p, 0) == 5); g_live--; free(p);

    // 5. an order that already has a unit list takes more units; it blocks the units it names
    int ids3[3] = { 1, 2, 3 };
    wl_cmdq_push(q, mk_order(0, 0, 50, 0, 7.0f, 3, ids3), WL_ORDER_HDR + 12, 0);
    wl_cmdq_push(q, mk_attack(0, 9, 50, 0), 24, 0);    // joins the list
    wl_cmdq_push(q, mk_attack(0, 2, 50, 0), 24, 0);    // unit 2 is in it already: a packet of its own
    CHECK(q->len == 2);
    p = take(q, &size, &sender, &kind); CHECK(p[8] == 4 && order_id(p, 3) == 9 && size == WL_ORDER_HDR + 16 && p[2] == WL_ORDER_MARK); g_live--; free(p);
    wl_cmdq_clear(q);
    CHECK(q->len == 0 && g_live == 0);

    // 6. creates: 1000 for one player = 40 packets of 25, in order
    for (int i = 0; i < 1000; i++) wl_cmdq_push(q, mk_spawn(8, 100 + i % 7, (float)i, (float)(i * 2)), 20, -1);
    CHECK(q->len == 40 && g_live == 40);
    int seen = 0;
    while ((p = take(q, &size, &sender, &kind)) != NULL) {
        CHECK(p[0] == 5 && p[1] == 8 && p[2] == 0 && p[3] == WL_SPAWN_MARK && wl_spawn_count(p) == 25 && size == WL_SPAWN_HDR + 250 && size <= WL_BATCH_BYTES);
        for (int i = 0; i < wl_spawn_count(p); i++, seen++) {
            int type; float x, y;
            wl_spawn_get(p, i, &type, &x, &y);
            if (type != 100 + seen % 7 || x != (float)seen || y != (float)(seen * 2)) { CHECK(!"create order / values"); break; }
        }
        g_live--; free(p);
    }
    CHECK(seen == 1000 && g_live == 0);

    // 7. a lone create stays the game's own packet; players and the never-captured kind do not mix
    unsigned char one[20];
    p = mk_spawn(1, 83, 5, 6);
    memcpy(one, p, 20);
    wl_cmdq_push(q, p, 20, -1);
    wl_cmdq_push(q, mk_spawn(2, 83, 5, 6), 20, -1);          // another player
    wl_cmdq_push(q, mk_spawn_nc(2, 83, 5, 6), 16, -1);       // never captured
    wl_cmdq_push(q, mk_spawn_nc(2, 84, 7, 8), 16, -1);       // joins it
    wl_cmdq_push(q, mk_plain(12), 12, -1);
    wl_cmdq_push(q, mk_spawn_nc(2, 85, 9, 9), 16, -1);       // behind another command: alone
    CHECK(q->len == 5);
    p = take(q, &size, &sender, &kind); CHECK(size == 20 && memcmp(p, one, 20) == 0); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(size == 20 && p[0] == 4 && p[4] == 2); g_live--; free(p);
    p = take(q, &size, &sender, &kind);
    { int type; float x, y; wl_spawn_get(p, 1, &type, &x, &y);
      CHECK(p[3] == WL_SPAWN_MARK && p[2] == 1 && p[1] == 2 && wl_spawn_count(p) == 2 && type == 84 && x == 7 && y == 8 && size == 28); }
    g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(size == 12); g_live--; free(p);
    p = take(q, &size, &sender, &kind); CHECK(size == 16 && p[3] == WL_SPAWN_NC_MARK); g_live--; free(p);
    // a create with a height (z != 0) is not ours: never merged
    p = mk_spawn(1, 83, 5, 6); p[18] = 0x80;
    wl_cmdq_push(q, p, 20, -1);
    wl_cmdq_push(q, mk_spawn(1, 83, 5, 6), 20, -1);
    CHECK(q->len == 2);
    wl_cmdq_clear(q);

    // 8. full queue: refused and released
    for (int i = 0; i < WL_CMDQ_CAP; i++) CHECK(wl_cmdq_push(q, mk_plain(8), 8, -1) == 1);
    CHECK(wl_cmdq_push(q, mk_plain(8), 8, -1) == -1 && g_live == WL_CMDQ_CAP);
    wl_cmdq_clear(q);
    CHECK(g_live == 0);

    // 9. executor side: ids of dead units are dropped, order kept
    int ids[6] = { 1, 2, 4, 7, 8, 9 };
    p = mk_order(0, 0, 50, 0, 0, 6, ids);
    p[2] = WL_ORDER_MARK;
    CHECK(wl_order_compact(p, alive_even, NULL) == 3 && p[8] == 3 && order_id(p, 0) == 2 && order_id(p, 1) == 4 && order_id(p, 2) == 8);
    CHECK(wl_order_compact(p, alive_none, NULL) == 0 && p[8] == 0);
    p[8] = 61;
    CHECK(wl_order_compact(p, alive_even, NULL) == -1);
    t_release(p);
    CHECK(g_live == 0);
    printf("  1000 creates -> 40 packets, 150 attack orders -> 3 packets\n");
}

int main(void) {
    test_occ();
    test_grid();
    test_filter();
    test_tracker();
    test_cmdq();
    printf(g_fail ? "TEST FAILED\n" : "TEST PASSED (%d checks)\n", g_checks);
    return g_fail;
}
