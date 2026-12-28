/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Whole-file LRU cache over the disc image reads (portable C: no Vita calls, so the host test and the console run the same code).
 * Model: Melee HD's disc_cache.c (byte budget, pinned set, LRU eviction), simplified for Mario Party 4's synchronous reads:
 *   - the key is the FST entry index; a cached file is a malloc'd copy of the whole file;
 *   - files the game reads front to back (it does, in 128 KiB pieces) are collected from those very reads, at no extra card traffic, and kept once complete
 *     (a first version that loaded the whole file on the 2nd partial read cost 10% MORE card traffic on a real trace: measured, see port/reports/p9.md);
 *   - files read in any other pattern are not cached, except preloaded (pinned) ones;
 *   - pinned files (first board / minigame data, preloaded) are never evicted; pins may use at most half of the budget;
 *   - budget MP5_CACHE_MB (default 32); 0 switches the cache off; a failed malloc just means "not cached".
 *   - the disc thread fills a file piece by piece straight into its cache buffer (mp5_disc_cache_build / _built): for the game's own read of a whole file
 *     (each piece is copied out while it is still in the CPU cache) and for read-ahead (vita/src/disc/mp5_dahead.c), which may only push out files that
 *     are not in the current read-ahead list (mp5_disc_cache_plan_begin / _touch).
 * Reads of a cached file are copied out of the lock's way: the entry holds a reference while it is copied, an eviction meanwhile only marks it dead. */
#ifndef MP5_VITA_DISC_CACHE_H
#define MP5_VITA_DISC_CACHE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Mp5DiscCacheStats {
    unsigned hits, misses, loads, evictions, inserts, bypass;   /* bypass: misses that are never cached (file larger than max_file) */
    uint64_t hit_bytes, miss_bytes, loaded_bytes;
    unsigned files, pinned;
    uint64_t used, budget;
} Mp5DiscCacheStats;

/* loads the whole file `entry` (len bytes) into out: 0 = ok */
typedef int (*Mp5DiscCacheLoadFn)(void* ctx, uint32_t entry, void* out, uint32_t len);

void mp5_disc_cache_init(uint64_t budget_bytes, uint32_t max_file_bytes);    /* budget 0 = off; may be called again to reset */
void mp5_disc_cache_shutdown(void);
int mp5_disc_cache_enabled(void);
/* 1 = served from memory (counts a hit), 0 = not cached (the caller reads the card, then calls mp5_disc_cache_miss) */
int mp5_disc_cache_lookup(uint32_t entry, uint32_t off, uint32_t len, void* out);
/* the caller read [off, off+len) of file `entry` (size flen) from the card into data: sequential pieces from offset 0 are collected into a cache entry */
void mp5_disc_cache_miss(uint32_t entry, uint32_t flen, uint32_t off, uint32_t len, const void* data);
/* load and pin a whole file now (preload); 0 = pinned, -1 = not (too big for the pin share, no memory, load failed) */
int mp5_disc_cache_pin(uint32_t entry, uint32_t flen, Mp5DiscCacheLoadFn load, void* ctx);
int mp5_disc_cache_contains(uint32_t entry);
void mp5_disc_cache_stats(Mp5DiscCacheStats* out);
/* disc thread only, one file at a time: 1 = *buf is the file's buffer (size bytes), *filled of them are there already; nothing drops it until _built.
 * ahead = 1: read-ahead, takes room only from files outside the current list.  0 = no room, no memory, too big, or cached already. */
int mp5_disc_cache_build(uint32_t entry, uint32_t size, int ahead, uint8_t** buf, uint32_t* filled);
void mp5_disc_cache_built(uint32_t entry, uint32_t filled);   /* gives the buffer back with this many bytes in it; all of them = the file is cached */
void mp5_disc_cache_plan_begin(void);                          /* a new read-ahead list starts */
void mp5_disc_cache_touch(uint32_t entry);                     /* this file is on it: counts as just used */
void mp5_disc_cache_touch_range(uint32_t lo, uint32_t hi);     /* every cached entry lo..hi */
/* the bytes of a cached file in place; they stay until the release, whatever is pushed out meanwhile.  NULL = not cached */
const uint8_t* mp5_disc_cache_hold(uint32_t entry, uint32_t* size, void** ref);
void mp5_disc_cache_release(void* ref);
uint64_t mp5_disc_cache_trim(void);   /* drop what is not pinned or in use; returns the bytes freed (0 if its lock stays taken for 10 ms); any thread */
/* fn(+1) before the lock is taken, fn(-1) after: lets a thread of low priority hurry meanwhile (mp5_dw_low_hold) */
void mp5_disc_cache_hold_prio(void (*fn)(int delta));

#ifdef __cplusplus
}
#endif
#endif
