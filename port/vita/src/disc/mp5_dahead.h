/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Read-ahead by file, and reads of whole files through the file cache.  Both run on the disc thread only (cfg.serve / cfg.idle of mp5_dworker.h).
 * The game thread says which files the next scenes will want, most urgent first (port/runtime/load_plan.c knows); while no read of the game waits, the disc thread
 * brings them into the file cache (vita_disc_cache.h) one block at a time.  A read of the game waits for one block at most, and takes over what is there of
 * its file.  A read ahead that fails is tried again after a pause (0.5 s, later up to 4 s): the list stays, whatever the card does.  Nothing here is visible to the game but the time a read takes: no callback, no order of completion, no state changes.
 * Unpacking ahead: once a file is in the cache, the packed files inside it that the next scene opens can be unpacked there too (an entry each, in the same
 * budget, pushed out like files), on a thread of its own (mp5_dw_child): a large one takes tens of milliseconds, and no read of the game waits for it.  The game's loader then copies finished bytes (mp5_dahead_take) in place of unpacking them on its own thread.
 * Portable: the host tests and the load bench (port/tests/load_bench.c) run this code. */
#ifndef MP5_VITA_DAHEAD_H
#define MP5_VITA_DAHEAD_H
#include <stddef.h>
#include <stdint.h>
#include "mp5_dworker.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct Mp5DAheadItem {
    uint32_t key, len;           /* cache name, bytes */
    uint64_t off;                /* place on the disc */
    uint32_t tries;              /* (ours: failed reads so far) */
    uint32_t src;                /* not 0: unpack; the cache name of the directory file.  key = MP5_UNPACKED(directory, first), len = how many (0: to the last) */
} Mp5DAheadItem;
#define MP5_UNPACKED(dir, num) (0x40000000u | (uint32_t) (dir) << 14 | (uint32_t) (num))   /* (disc files are below, sound pieces above) */
#define MP5_UNPACKED_NUM(key) ((key) & 0x3FFFu)
typedef struct Mp5DAheadStats { unsigned lists, steps, files, adopted, failed, unpacked, taken; uint64_t bytes, adopted_bytes, unpacked_bytes, taken_bytes; } Mp5DAheadStats;   /* adopted: begun by read-ahead, finished by a read of the game */

typedef int (*Mp5DAheadRead)(void* ctx, void* out, size_t n, uint64_t off, int quiet);   /* 0 = ok; quiet: one try, no screen */

typedef void (*Mp5DAheadUnpack)(const void* src, void* dst, uint32_t size, int type);   /* any thread */

#define MP5_DAHEAD_MAX 160

void mp5_dahead_init(Mp5DAheadRead read, void* ctx);
/* any thread: the new list (replaces the old one; what is half read stays in the cache and goes on if it is on the new list too).  pause_ms: between two blocks */
void mp5_dahead_set(const Mp5DAheadItem* items, unsigned n, int pause_ms);
int mp5_dahead_step(void* ctx);                  /* cfg.idle */
int mp5_dahead_serve(void* ctx, Mp5DWReq* r);    /* cfg.serve */
void mp5_dahead_unpacker(Mp5DAheadUnpack fn);
int mp5_dahead_take(uint32_t dir, uint32_t num, void* dst, uint32_t size);      /* 1 = dst holds the unpacked file */
void mp5_dahead_stats(Mp5DAheadStats* out);

#ifdef __cplusplus
}
#endif
#endif
