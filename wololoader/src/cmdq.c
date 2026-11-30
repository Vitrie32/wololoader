// Queue of Lua game commands with batching: pure logic, see cmdq.h. Native test: tools/test_fastq.c.
#include "cmdq.h"
#include <string.h>

static WlQItem *item_at(WlCmdQ *q, int i) { return &q->q[(q->head + i) % WL_CMDQ_CAP]; }

static int rd_i32(const unsigned char *p) { int v; memcpy(&v, p, 4); return v; }
static void wr_i32(unsigned char *p, int v) { memcpy(p, &v, 4); }

// ---- classification ----
static int is_order(const unsigned char *p, int size) {
    return size >= WL_ORDER_HDR + 4 && (p[0] == 0 || p[0] == 3) && p[2] == 0 &&
           p[8] >= 1 && p[8] <= WL_ORDER_MAX && size == WL_ORDER_HDR + 4 * p[8];
}
// A single create: fills player, flags (1 = never captured), type, x, y.
static int is_spawn1(const unsigned char *p, int size, int *pid, int *flags, short *type, float *x, float *y) {
    static const unsigned char zero[4] = { 0, 0, 0, 0 };
    if (size == 20 && p[0] == 4 && p[1] == 0 && memcmp(p + 16, zero, 4) == 0) {   // z must be 0
        *pid = p[4]; *flags = 0;
        memcpy(type, p + 2, 2); memcpy(x, p + 8, 4); memcpy(y, p + 12, 4);
        return 1;
    }
    if (size == 16 && p[0] == 5 && p[3] == WL_SPAWN_NC_MARK) {
        *pid = p[1]; *flags = 1;
        memcpy(type, p + 4, 2); memcpy(x, p + 8, 4); memcpy(y, p + 12, 4);
        return 1;
    }
    return 0;
}

static int order_has_id(const unsigned char *p, int id) {
    for (int i = 0; i < p[8]; i++)
        if (rd_i32(p + WL_ORDER_HDR + 4 * i) == id) return 1;
    return 0;
}
// Same order for another unit? Attack (type 0 with a target): the target decides, x/y are only
// the target's position when the order was made. Move: the same point, bit for bit.
static int order_same(const unsigned char *a, const unsigned char *b) {
    if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2] || a[3] != b[3]) return 0;
    if (memcmp(a + 4, b + 4, 4) != 0 || memcmp(a + 9, b + 9, 3) != 0) return 0;
    if (a[0] == 0 && rd_i32(a + 4) != -1) return 1;
    return memcmp(a + 0xc, b + 0xc, 8) == 0;
}

static void spawn_put(unsigned char *batch, short type, float x, float y) {
    unsigned char *r = batch + WL_SPAWN_HDR + WL_SPAWN_REC * batch[4];
    memcpy(r, &type, 2); memcpy(r + 2, &x, 4); memcpy(r + 6, &y, 4);
    batch[4]++;
}

static int push_plain(WlCmdQ *q, unsigned char *pkt, int size, int sender, int kind) {
    if (q->len == WL_CMDQ_CAP) { q->release(pkt); return -1; }
    WlQItem *it = item_at(q, q->len++);
    it->pkt = pkt; it->size = size; it->cap = size; it->sender = sender; it->kind = kind;
    return 1;
}

int wl_cmdq_push(WlCmdQ *q, unsigned char *pkt, int size, int sender) {
    int pid, flags; short type; float x, y;
    q->pushed++;
    if (is_order(pkt, size)) {
        if (pkt[8] != 1) return push_plain(q, pkt, size, sender, WL_Q_ORDER);
        int id = rd_i32(pkt + WL_ORDER_HDR);
        for (int back = 1; back <= q->len && back <= WL_ORDER_LOOKBACK; back++) {
            WlQItem *it = item_at(q, q->len - back);
            if (it->kind != WL_Q_ORDER) break;                 // never across another kind of command
            if (order_has_id(it->pkt, id)) break;              // this unit's orders keep their sequence
            if (it->sender != sender || it->pkt[8] >= WL_ORDER_MAX || !order_same(it->pkt, pkt)) continue;
            if (it->cap < WL_BATCH_BYTES) {                    // first merge: room for 60 ids
                unsigned char *big = (unsigned char *)q->alloc(WL_BATCH_BYTES);
                if (!big) break;
                memcpy(big, it->pkt, (size_t)it->size);
                q->release(it->pkt);
                it->pkt = big; it->cap = WL_BATCH_BYTES;
            }
            wr_i32(it->pkt + WL_ORDER_HDR + 4 * it->pkt[8], id);
            it->pkt[8]++;
            it->size = WL_ORDER_HDR + 4 * it->pkt[8];
            q->release(pkt);
            q->merged++;
            return 1;
        }
        return push_plain(q, pkt, size, sender, WL_Q_ORDER);
    }
    if (is_spawn1(pkt, size, &pid, &flags, &type, &x, &y)) {
        WlQItem *it = q->len ? item_at(q, q->len - 1) : NULL;
        int tpid, tflags; short ttype; float tx, ty;
        if (it && it->sender == sender && it->kind == WL_Q_SPAWNB && it->pkt[1] == pid &&
            it->pkt[2] == flags && it->pkt[4] < WL_SPAWN_MAX) {
            spawn_put(it->pkt, type, x, y);
            it->size = WL_SPAWN_HDR + WL_SPAWN_REC * it->pkt[4];
            q->release(pkt);
            q->merged++;
            return 1;
        }
        if (it && it->sender == sender && it->kind == WL_Q_SPAWN1 &&
            is_spawn1(it->pkt, it->size, &tpid, &tflags, &ttype, &tx, &ty) && tpid == pid && tflags == flags) {
            unsigned char *b = (unsigned char *)q->alloc(WL_BATCH_BYTES);
            if (b) {
                b[0] = 5; b[1] = (unsigned char)pid; b[2] = (unsigned char)flags; b[3] = WL_SPAWN_MARK;
                spawn_put(b, ttype, tx, ty);
                spawn_put(b, type, x, y);
                q->release(it->pkt);
                it->pkt = b; it->cap = WL_BATCH_BYTES; it->kind = WL_Q_SPAWNB;
                it->size = WL_SPAWN_HDR + WL_SPAWN_REC * 2;
                q->release(pkt);
                q->merged++;
                return 1;
            }
        }
        return push_plain(q, pkt, size, sender, WL_Q_SPAWN1);
    }
    return push_plain(q, pkt, size, sender, WL_Q_PLAIN);
}

WlQItem *wl_cmdq_front(WlCmdQ *q) { return q->len ? item_at(q, 0) : NULL; }

void wl_cmdq_finish(WlQItem *it) {
    if (it->kind == WL_Q_ORDER && it->pkt[8] >= 2) it->pkt[2] = WL_ORDER_MARK;
}

void wl_cmdq_pop(WlCmdQ *q) {
    if (!q->len) return;
    q->q[q->head].pkt = NULL;
    q->head = (q->head + 1) % WL_CMDQ_CAP;
    q->len--;
}

void wl_cmdq_clear(WlCmdQ *q) {
    for (int i = 0; i < q->len; i++) {
        WlQItem *it = item_at(q, i);
        if (it->pkt) q->release(it->pkt);
        it->pkt = NULL;
    }
    q->head = q->len = 0;
}

// ---- executor side ----
int wl_order_compact(unsigned char *pkt, int (*alive)(int id, void *ctx), void *ctx) {
    int n = pkt[8], k = 0;
    if (n < 1 || n > WL_ORDER_MAX) return -1;
    for (int i = 0; i < n; i++) {
        int id = rd_i32(pkt + WL_ORDER_HDR + 4 * i);
        if (!alive(id, ctx)) continue;
        if (k != i) wr_i32(pkt + WL_ORDER_HDR + 4 * k, id);
        k++;
    }
    pkt[8] = (unsigned char)k;
    return k;
}

int wl_spawn_count(const unsigned char *pkt) { return pkt[4] <= WL_SPAWN_MAX ? pkt[4] : 0; }

void wl_spawn_get(const unsigned char *pkt, int i, int *type, float *x, float *y) {
    const unsigned char *r = pkt + WL_SPAWN_HDR + WL_SPAWN_REC * i;
    short t;
    memcpy(&t, r, 2); memcpy(x, r + 2, 4); memcpy(y, r + 6, 4);
    *type = t;
}
