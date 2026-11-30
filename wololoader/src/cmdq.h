// Queue of Lua game commands with batching: pure C (no game, no Windows), tested natively by
// tools/test_fastq.c. gamecmd.c owns the one queue, gives it the game's allocator and sends the
// front packet from the game screen's frame.
//
// What is merged (packet layouts verified in the disassembly, see gamecmd.c and re/FINDINGS.md
// "Batched Lua commands"):
// - Orders: the game's command 0 (attack) and 3 (move), {u8 type, u8 player, u8 0, u8 0,
//   i32 target, u8 count, 3 pad, f32 x, f32 y, i32 ids[count]}. A one-unit order joins a waiting
//   order of the same kind (type, player byte, sender, target; for a move also the same x, y)
//   until that holds WL_ORDER_MAX ids. Packets with 2+ ids get WL_ORDER_MARK in byte 2 when
//   they are sent (executor side: gamecmd.c exec_batch).
// - Creates: the game's command 4 {u8 4, u8 0, i16 type, u8 player, 3 pad, f32 x, f32 y, f32 z}
//   (20 bytes, z == 0) and Wololoader's "never captured" create {u8 5, u8 player, u8 0, u8 0x5a,
//   i16 type, 2 pad, f32 x, f32 y} (16 bytes). Two or more in a row for the same player become
//   one batch packet {u8 5, u8 player, u8 flags (1 = never captured), u8 WL_SPAWN_MARK, u8 count,
//   3 pad, count * {i16 type, f32 x, f32 y}} with up to WL_SPAWN_MAX records.
// Every merged packet is at most WL_BATCH_BYTES = 260 bytes: the size of the game's own largest
// order (60 selected units), so nothing bigger than the game itself sends goes on the wire.
//
// Order of commands: creates only join the LAST waiting packet, so units are created in exactly
// the order the script asked for. An order may join an earlier waiting order, but only across
// other orders that do not name the same unit: the last order a unit gets is still its last.
#ifndef WL_CMDQ_H
#define WL_CMDQ_H
#include <stddef.h>

#define WL_CMDQ_CAP 4096
#define WL_ORDER_HDR 0x14
#define WL_ORDER_MAX 60          /* 0x7d61e0 clamps to 60; 0x80dad0 caches 60 ids per player */
#define WL_ORDER_MARK 0x4c       /* 'L' in header byte 2: a Lua batch, see gamecmd.c exec_batch */
#define WL_ORDER_LOOKBACK 32     /* waiting packets an order may look back over */
#define WL_SPAWN_MARK 0x7a       /* 'z' in byte 3 of a 0x05 packet: batch create */
#define WL_SPAWN_NC_MARK 0x5a    /* gamecmd.c WL_MARK_SPAWN_NC */
#define WL_SPAWN_HDR 8
#define WL_SPAWN_REC 10
#define WL_SPAWN_MAX 25
#define WL_BATCH_BYTES 260       /* WL_ORDER_HDR + 4 * WL_ORDER_MAX */

enum { WL_Q_PLAIN = 0, WL_Q_ORDER, WL_Q_SPAWN1, WL_Q_SPAWNB };

typedef struct {
    unsigned char *pkt;   // from WlCmdQ.alloc (zeroed), `cap` bytes
    int size;             // bytes to send
    int cap;
    int sender;           // player id to send as, < 0 = the local player
    int kind;
} WlQItem;

typedef struct {
    void *(*alloc)(size_t size);          // zeroed memory the game may free after the send
    void (*release)(void *p);
    WlQItem q[WL_CMDQ_CAP];
    int head, len;
    int pushed, merged;                   // statistics: commands taken, commands merged into another packet
} WlCmdQ;

// Takes the packet (allocated with q->alloc, exactly `size` bytes). 1 = waiting (alone or merged
// into another packet, then `pkt` is released), -1 = queue full or out of memory (released too).
int wl_cmdq_push(WlCmdQ *q, unsigned char *pkt, int size, int sender);
WlQItem *wl_cmdq_front(WlCmdQ *q);        // NULL when empty
void wl_cmdq_finish(WlQItem *it);         // call right before sending: marks a multi-unit order
void wl_cmdq_pop(WlCmdQ *q);              // after the send; the packet now belongs to the game
void wl_cmdq_clear(WlCmdQ *q);            // releases every waiting packet

// Executor side (runs on every machine).
// Removes the ids `alive` rejects from an order packet, keeps the order of the rest, updates
// the count byte. Returns the new count (0..60), or -1 when the count byte is not 1..60.
int wl_order_compact(unsigned char *pkt, int (*alive)(int id, void *ctx), void *ctx);
int wl_spawn_count(const unsigned char *pkt);                    // records in a batch create, 0..25
void wl_spawn_get(const unsigned char *pkt, int i, int *type, float *x, float *y);
#endif
