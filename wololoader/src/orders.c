// Group orders for Lua (Game.TagUnits / Game.OnGroupOrder): a script can mark some of the local
// player's units as a group (Napoleonic Wars: a regiment drawn up in line). When the player then
// gives a plain ground move order (right-click on the map) to units that are ALL marked, the
// game's order is not sent; the script gets the target instead (next frame) and moves the units
// itself, for example as a block that keeps its formation. Orders with a target object (attack,
// gather, garrison), orders that include unmarked units and every order of other players are
// left to the game; marked units in such an order are reported as "cancel" (x = -1) so the script
// lets them go.
//
// Verified in the disassembly of AoK HD.exe 5.8 (2026-11-29, re/FINDINGS.md "Group orders"):
// - 0x8097d0 = builder of the move order packet (type 0x03), __thiscall(cmd, unit **units,
//   short count, unit *target, float x, float y), ret 0x14 (0x8098f1). Prologue
//   `55 8b ec 83 ec 0c` (push ebp; mov ebp,esp; sub esp,0xc: 6 bytes, no relative jump).
//   It returns without sending when units is NULL or count < 1 (0x8097e1..0x8097f0), reads the
//   unit ids from [unit+8] (0x80983d), the target id from [target+8] or -1 (0x809852..0x809861),
//   x/y into the packet (0x80989f..0x8098b1), and sends with 0x80ef70 (0x8098db). The sender
//   cache (0x80ebc0, cmd+0x28..) is written only inside the builder, so not calling it leaves the
//   order state exactly as if no order was given.
// - unit owner [unit+0x10], player id [player+0x1adc] (0x8098bf..0x8098c6), local player id
//   [world+0x174] (gameapi.c).
// Multiplayer: only orders of the local player are looked at, and the script moves its own
// units with normal commands, so every machine sees the same game.
#include "wololoader.h"
#include <string.h>

#define TAG_MAX 1024
typedef struct { int id, group; } Tag;
static Tag g_tags[TAG_MAX];
static int g_ntags;

typedef void (__thiscall *MoveBuild_t)(void *cmd, void **units, int count, void *target, float x, float y);
static MoveBuild_t o_move_build, o_order_build;

#define Q_MAX 8
typedef struct { float x, y; int n; int ids[60]; int cancel; } GroupOrder;
static GroupOrder g_q[Q_MAX];
static int g_nq;

static int tag_index(int id) {
    for (int i = 0; i < g_ntags; i++) if (g_tags[i].id == id) return i;
    return -1;
}

// group 0 removes the mark. Returns 0 when the table is full.
int wl_orders_tag(int id, int group) {
    int i = tag_index(id);
    if (group <= 0) {
        if (i >= 0) g_tags[i] = g_tags[--g_ntags];
        return 1;
    }
    if (i >= 0) { g_tags[i].group = group; return 1; }
    if (g_ntags >= TAG_MAX) return 0;
    g_tags[g_ntags].id = id; g_tags[g_ntags].group = group; g_ntags++;
    return 1;
}
int wl_orders_group_of(int id) { int i = tag_index(id); return i >= 0 ? g_tags[i].group : 0; }
void wl_orders_clear(void) { g_ntags = 0; g_nq = 0; }

static int local_pid(void) {
    char *game = *(char **)0xaf2c58;
    char *world = game ? *(char **)(game + 0xc8) : NULL;
    return world ? *(int *)(world + 0x174) : -1;
}

// Marked units of the local player in an order the game sends: reported (cancel) so the
// script lets them go.
static void queue_cancel(void **units, int n) {
    if (!g_ntags || !units || n < 1 || n > 60 || g_nq >= Q_MAX) return;
    GroupOrder *q = &g_q[g_nq];
    q->n = 0; q->cancel = 1; q->x = q->y = 0;
    for (int i = 0; i < n; i++) {
        char *u = (char *)units[i];
        if (!u) continue;
        int id = *(int *)(u + 8);
        if (tag_index(id) >= 0) q->ids[q->n++] = id;
    }
    if (q->n) g_nq++;
}

static void __fastcall move_build_hook(void *cmd, void *edx, void **units, int count, void *target, float x, float y) {
    (void)edx;
    int n = (short)count;
    if (g_ntags > 0 && units && n >= 1 && n <= 60 && !target && g_nq < Q_MAX) {
        int me = local_pid(), all = 1;
        for (int i = 0; i < n && all; i++) {
            char *u = (char *)units[i];
            char *owner = u ? *(char **)(u + 0x10) : NULL;
            if (!owner || *(int *)(owner + 0x1adc) != me || tag_index(*(int *)(u + 8)) < 0) all = 0;
        }
        if (all) {
            GroupOrder *q = &g_q[g_nq++];
            q->x = x; q->y = y; q->n = n; q->cancel = 0;
            for (int i = 0; i < n; i++) q->ids[i] = *(int *)((char *)units[i] + 8);
            return;                       // the script moves them (wl_orders_frame)
        }
    }
    queue_cancel(units, n);               // any other order: the marked units leave their group
    o_move_build(cmd, units, count, target, x, y);
}

// 0x809900 = builder of the "order" packet (type 0x00: right-click on an object, attack,
// gather ...), the same signature and ret 0x14 (0x809a20); prologue `55 8b ec 83 ec 08` (6 bytes,
// no relative jump); units in esi = [ebp+8], count bx = [ebp+0xc] (0x809907..0x80990d). Called
// from the player's order code at 0x74da53, 0x74db61 and 0x754c91. Left to the game; marked
// units in it are reported so the script stops moving them as a group.
static void __fastcall order_build_hook(void *cmd, void *edx, void **units, int count, void *target, float x, float y) {
    (void)edx;
    queue_cancel(units, (short)count);
    o_order_build(cmd, units, count, target, x, y);
}

// From the game screen tick (luagame.c): hands the caught orders to Lua.
void wl_orders_frame(void) {
    int n = g_nq;
    g_nq = 0;
    for (int i = 0; i < n; i++) wl_script_event_group_order(g_q[i].cancel ? -1.0f : g_q[i].x, g_q[i].y, g_q[i].ids, g_q[i].n);
}

void wl_install_orders(void) {
    static const BYTE orig[] = { 0x55, 0x8b, 0xec, 0x83, 0xec, 0x0c };
    if (memcmp((void *)0x8097d0, orig, sizeof orig) != 0) {
        wl_log("orders: unexpected bytes at 0x8097d0, group orders off");
        return;
    }
    o_move_build = (MoveBuild_t)wl_hook(0x8097d0, move_build_hook, sizeof orig);
    static const BYTE orig2[] = { 0x55, 0x8b, 0xec, 0x83, 0xec, 0x08 };
    if (memcmp((void *)0x809900, orig2, sizeof orig2) == 0)
        o_order_build = (MoveBuild_t)wl_hook(0x809900, order_build_hook, sizeof orig2);
    else
        wl_log("orders: unexpected bytes at 0x809900, cancel by order off");
    wl_log("orders: move order hook %s, order hook %s", o_move_build ? "installed" : "FAILED", o_order_build ? "installed" : "off");
}
