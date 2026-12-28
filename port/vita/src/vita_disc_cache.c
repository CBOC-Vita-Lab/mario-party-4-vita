/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Whole-file LRU cache of the disc image: see vita_disc_cache.h.  Concept and pinned-set / LRU policy from Melee HD's disc_cache.c. */
#include "vita_disc_cache.h"

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#ifndef __vita__
#include <unistd.h>
#endif

#define MAX_SLOTS 1024      /* unpacked files of the next scene are entries of their own (mp5_dahead.h) */
#define MAX_ASM 8

typedef struct Blk { uint8_t* data; unsigned refs; int dead; struct Blk* next; } Blk;
typedef struct { uint32_t entry, size; Blk* blk; int pinned; uint64_t last_use; } Slot;

static Slot s_slot[MAX_SLOTS];
static int s_nslot;
static uint64_t s_budget, s_used, s_pinned_bytes, s_clock, s_plan_clock;
static uint32_t s_max_file;
/* A file being put together (counted in s_used).  blk NULL and used: its memory is being asked for.  busy: somebody writes into it, nobody else touches the slot;
 * orphan: the cache was closed meanwhile, the writer frees it. */
typedef struct { uint32_t entry, size, filled; Blk* blk; uint64_t born; int used, busy, orphan; } Asm;
static Asm s_asm[MAX_ASM];
static Mp5DiscCacheStats s_st;
static atomic_flag s_lock = ATOMIC_FLAG_INIT;

/* The lock is held for a few hundred instructions at most: no malloc, no free, no copy of file bytes under it.  What is to be freed goes on s_trash and is freed behind the
 * unlock.  s_hold (mp5_disc_cache_hold_prio): a thread that runs below the renderer goes above it from before the lock until after that (docs/REVIEW-1223c.md R3). */
static Blk* s_trash;
static void (*s_hold)(int delta);
static void hold(int delta) { void (*const f)(int) = __atomic_load_n(&s_hold, __ATOMIC_ACQUIRE); if (f) f(delta); }
void mp5_disc_cache_hold_prio(void (*fn)(int delta)) { __atomic_store_n(&s_hold, fn, __ATOMIC_RELEASE); }

/* Not the C library's wrapped malloc on the Vita: that one empties this very cache and spends the reserve for "out of memory" when it finds nothing, and a file not kept is no
 * misfortune. */
#ifdef __vita__
extern void* __real_malloc(size_t n);
#define RAW_MALLOC __real_malloc
#else
#define RAW_MALLOC malloc
#endif
static Blk* blk_new(uint32_t size)
{
    Blk* b = (Blk*) RAW_MALLOC(sizeof *b);
    if (!b) return NULL;
    b->data = (uint8_t*) RAW_MALLOC(size);
    if (!b->data) { free(b); return NULL; }
    b->refs = 0; b->dead = 0; b->next = NULL;
    return b;
}
static void blk_free(Blk* b) { while (b) { Blk* n = b->next; free(b->data); free(b); b = n; } }
static void trash(Blk* b) { b->next = s_trash; s_trash = b; }      /* lock held */

/* Spin-wait audit (P-housekeeping): a bare spin here could starve the lock holder when it runs at a lower priority on the same core (the Vita has no
 * time slicing between priorities): after a short spin the waiter sleeps 50 us per try. */
static void lock(void)
{
    unsigned n = 0;
    hold(1);
    while (atomic_flag_test_and_set_explicit(&s_lock, memory_order_acquire)) {
#ifdef __vita__
        if (++n > 64u) sceKernelDelayThread(50u);
#else
        (void) n;
#endif
    }
}
static void unlock(void)
{
    Blk* const t = s_trash;
    s_trash = NULL;
    atomic_flag_clear_explicit(&s_lock, memory_order_release);
    blk_free(t);
    hold(-1);
}

static void blk_release(Blk* b)   /* lock held */
{
    if (b->dead && b->refs == 0u) trash(b);
}
static void drop_slot(int i)       /* lock held: frees the slot (the block lives on until its readers are done) */
{
    Slot* s = &s_slot[i];
    s_used -= s->size;
    if (s->pinned) s_pinned_bytes -= s->size;
    s->blk->dead = 1;
    blk_release(s->blk);
    s_slot[i] = s_slot[--s_nslot];
}

void mp5_disc_cache_init(uint64_t budget_bytes, uint32_t max_file_bytes)
{
    mp5_disc_cache_shutdown();
    lock();
    s_budget = budget_bytes; s_max_file = max_file_bytes;
    if (s_max_file > s_budget / 2u) s_max_file = (uint32_t) (s_budget / 2u);
    memset(&s_st, 0, sizeof s_st);
    s_st.budget = budget_bytes;
    unlock();
}

void mp5_disc_cache_shutdown(void)
{
    lock();
    while (s_nslot) drop_slot(s_nslot - 1);
    { int i; for (i = 0; i < MAX_ASM; ++i) { if (s_asm[i].busy) s_asm[i].orphan = 1; else if (s_asm[i].used) { trash(s_asm[i].blk); s_asm[i].used = 0; } } }
    s_used = s_pinned_bytes = 0; s_budget = 0; s_clock = s_plan_clock = 0;
    unlock();
}

int mp5_disc_cache_enabled(void) { return s_budget != 0u; }

static int find(uint32_t entry)   /* lock held */
{
    int i;
    for (i = 0; i < s_nslot; ++i) if (s_slot[i].entry == entry) return i;
    return -1;
}

int mp5_disc_cache_lookup(uint32_t entry, uint32_t off, uint32_t len, void* out)
{
    Blk* b = NULL;
    uint32_t size = 0;
    int i, ok = 0;
    if (!s_budget) return 0;
    lock();
    i = find(entry);
    if (i >= 0 && (uint64_t) off + len <= s_slot[i].size) {
        b = s_slot[i].blk; size = s_slot[i].size; ++b->refs;
        s_slot[i].last_use = ++s_clock;
        ++s_st.hits; s_st.hit_bytes += len;
        ok = 1;
    } else { ++s_st.misses; s_st.miss_bytes += len; }
    unlock();
    if (!ok) return 0;
    (void) size;
    memcpy(out, b->data + off, len);
    lock(); --b->refs; blk_release(b); unlock();
    return 1;
}

static void asm_drop(int i)   /* lock held */
{
    if (!s_asm[i].used || s_asm[i].busy) return;
    trash(s_asm[i].blk); s_asm[i].used = 0; s_used -= s_asm[i].size;
}

/* make room for `need` bytes: half-read files nobody asked for lately, then least-recently-used unpinned files; lock held; 1 = room.
 * ahead: nothing of the current read-ahead list goes */
static int make_room(uint64_t need, int ahead)
{
    int k;
    if (need > s_budget) return 0;
    for (k = 0; k < MAX_ASM && s_used + need > s_budget; ++k) if (s_asm[k].born < s_plan_clock) asm_drop(k);
    while (s_used + need > s_budget) {
        int i, victim = -1;
        for (i = 0; i < s_nslot; ++i) if (!s_slot[i].pinned && (victim < 0 || s_slot[i].last_use < s_slot[victim].last_use)) victim = i;
        if (victim < 0 || (ahead && s_slot[victim].last_use >= s_plan_clock)) return 0;
        drop_slot(victim); ++s_st.evictions;
    }
    return 1;
}

static int insert(uint32_t entry, Blk* b, uint32_t size, int pinned)   /* lock held; takes the block on success */
{
    if (s_nslot >= MAX_SLOTS) {
        int i, victim = -1;
        for (i = 0; i < s_nslot; ++i) if (!s_slot[i].pinned && (victim < 0 || s_slot[i].last_use < s_slot[victim].last_use)) victim = i;
        if (victim < 0) return 0;
        drop_slot(victim); ++s_st.evictions;
    }
    if (!make_room(size, 0)) return 0;
    s_slot[s_nslot].entry = entry; s_slot[s_nslot].size = size; s_slot[s_nslot].blk = b; s_slot[s_nslot].pinned = pinned; s_slot[s_nslot].last_use = ++s_clock;
    ++s_nslot; s_used += size; if (pinned) s_pinned_bytes += size;
    ++s_st.inserts;
    return 1;
}

/* The game reads most of its data files whole, front to back, in 128 KiB pieces.  Those pieces are collected here at no extra card traffic; when the
 * last one has arrived the file becomes a cache entry.  A read that breaks the sequence drops the partial copy.  A small first piece (the header of a file
 * the game picks single pictures from: instpic.bin) does not start a copy: it would push 3 MiB of useful files out for nothing. */
void mp5_disc_cache_miss(uint32_t entry, uint32_t flen, uint32_t off, uint32_t len, const void* data)
{
    uint8_t* buf;
    uint32_t filled;
    int i, begun = 0;
    if (!s_budget) return;
    lock();
    if (flen == 0u || flen > s_max_file) { ++s_st.bypass; unlock(); return; }
    for (i = 0; i < MAX_ASM; ++i) if (s_asm[i].used && !s_asm[i].busy && s_asm[i].entry == entry) {
        if (s_asm[i].size != flen || s_asm[i].filled != off) asm_drop(i);          /* not sequential any more (or file length changed) */
        else begun = 1;
    }
    unlock();
    if (!begun && (off != 0u || (len < (64u << 10) && len < flen / 8u))) return;
    if (!mp5_disc_cache_build(entry, flen, 0, &buf, &filled)) return;
    if (filled == off) {
        const uint32_t n = len < flen - off ? len : flen - off;
        memcpy(buf + off, data, n);
        filled = off + n;
    }
    mp5_disc_cache_built(entry, filled);
}

int mp5_disc_cache_build(uint32_t entry, uint32_t size, int ahead, uint8_t** buf, uint32_t* filled)
{
    int i, a = -1;
    Asm* s;
    if (!s_budget || size == 0u || size > s_max_file) return 0;
    lock();
    if (find(entry) >= 0) { unlock(); return 0; }
    for (i = 0; i < MAX_ASM; ++i) if (s_asm[i].used && s_asm[i].entry == entry) a = i;
    if (a >= 0 && s_asm[a].busy) { unlock(); return 0; }
    if (a >= 0 && s_asm[a].size != size) { asm_drop(a); a = -1; }
    if (a < 0) {
        uint64_t oldest = ~0ull;
        Blk* b;
        for (i = 0; i < MAX_ASM; ++i) { if (!s_asm[i].used) { a = i; break; } if (!s_asm[i].busy && s_asm[i].born < oldest) { oldest = s_asm[i].born; a = i; } }
        if (a < 0) { unlock(); return 0; }
        asm_drop(a);
        if (!make_room(size, ahead)) { unlock(); return 0; }
        s = &s_asm[a];
        s->used = s->busy = 1; s->orphan = 0; s->blk = NULL; s->entry = entry; s->size = size; s->filled = 0; s->born = ++s_clock;      /* the place is ours, its memory comes now */
        s_used += size;
        unlock();
        hold(1); b = blk_new(size); hold(-1);        /* (the C library has a lock of its own) */
        lock();
        if (!b || s->orphan) {
            if (b) trash(b);
            if (!s->orphan) s_used -= size;
            s->used = s->busy = s->orphan = 0;
            unlock();
            return 0;
        }
        s->blk = b;
    }
    s = &s_asm[a];
    s->born = ++s_clock; s->busy = 1;
    *buf = s->blk->data; *filled = s->filled;
    unlock();
    return 1;
}

void mp5_disc_cache_built(uint32_t entry, uint32_t filled)
{
    int i;
    lock();
    for (i = 0; i < MAX_ASM; ++i) {
        Asm* s = &s_asm[i];
        if (!s->used || !s->busy || !s->blk || s->entry != entry) continue;
        s->busy = 0;
        if (s->orphan) { trash(s->blk); s->used = s->orphan = 0; break; }
        s->filled = filled > s->size ? s->size : filled;
        if (s->filled == s->size) {
            Blk* const b = s->blk;
            s->used = 0; s_used -= s->size;
            if (!insert(entry, b, s->size, 0)) trash(b);
        }
        break;
    }
    unlock();
}

void mp5_disc_cache_plan_begin(void) { lock(); s_plan_clock = ++s_clock; unlock(); }

void mp5_disc_cache_touch(uint32_t entry)
{
    int i;
    lock();
    i = find(entry);
    if (i >= 0) s_slot[i].last_use = ++s_clock;
    else for (i = 0; i < MAX_ASM; ++i) if (s_asm[i].used && s_asm[i].entry == entry) s_asm[i].born = ++s_clock;
    unlock();
}

void mp5_disc_cache_touch_range(uint32_t lo, uint32_t hi)
{
    int i;
    lock();
    for (i = 0; i < s_nslot; ++i) if (s_slot[i].entry >= lo && s_slot[i].entry <= hi) s_slot[i].last_use = ++s_clock;
    unlock();
}

const uint8_t* mp5_disc_cache_hold(uint32_t entry, uint32_t* size, void** ref)
{
    const uint8_t* p = NULL;
    int i;
    lock();
    i = find(entry);
    if (i >= 0) { Blk* b = s_slot[i].blk; ++b->refs; *size = s_slot[i].size; *ref = b; p = b->data; }
    unlock();
    return p;
}

void mp5_disc_cache_release(void* ref) { Blk* b = (Blk*) ref; lock(); --b->refs; blk_release(b); unlock(); }

int mp5_disc_cache_pin(uint32_t entry, uint32_t flen, Mp5DiscCacheLoadFn load, void* ctx)
{
    Blk* copy;
    int i;
    if (!s_budget || !load || flen == 0u) return -1;
    lock();
    i = find(entry);
    if (i >= 0) {   /* already cached: just pin it */
        if (!s_slot[i].pinned) {
            if (s_pinned_bytes + s_slot[i].size > s_budget / 2u) { unlock(); return -1; }
            s_slot[i].pinned = 1; s_pinned_bytes += s_slot[i].size;
        }
        unlock();
        return 0;
    }
    if (flen > s_max_file || s_pinned_bytes + flen > s_budget / 2u) { unlock(); return -1; }
    unlock();
    copy = blk_new(flen);
    if (!copy) return -1;
    if (load(ctx, entry, copy->data, flen) != 0) { blk_free(copy); return -1; }
    lock();
    ++s_st.loads; s_st.loaded_bytes += flen;
    if (find(entry) >= 0 || s_pinned_bytes + flen > s_budget / 2u || !insert(entry, copy, flen, 1)) { trash(copy); unlock(); return -1; }
    unlock();
    return 0;
}

int mp5_disc_cache_contains(uint32_t entry)
{
    int r;
    lock(); r = find(entry) >= 0; unlock();
    return r;
}

void mp5_disc_cache_stats(Mp5DiscCacheStats* out)
{
    lock();
    *out = s_st; out->files = (unsigned) s_nslot; out->used = s_used; out->budget = s_budget;
    { int i; out->pinned = 0; for (i = 0; i < s_nslot; ++i) out->pinned += s_slot[i].pinned ? 1u : 0u; }
    unlock();
}

/* The C heap ran out (vita_oom.cpp): drop every unpinned file and every half-collected one.  Returns the bytes given back.  The caller never holds the lock (nothing
 * is allocated under it), and whoever does lets it go at once: a short wait, but never a long one. */
uint64_t mp5_disc_cache_trim(void)
{
    uint64_t before, freed;
    int i, tries = 0;
    hold(1);
    while (atomic_flag_test_and_set_explicit(&s_lock, memory_order_acquire)) {
        if (++tries > 200) { hold(-1); return 0; }              /* 10 ms */
#ifdef __vita__
        sceKernelDelayThread(50u);
#else
        usleep(50);
#endif
    }
    before = s_used;
    for (i = s_nslot - 1; i >= 0; --i) if (!s_slot[i].pinned) { drop_slot(i); ++s_st.evictions; }
    for (i = 0; i < MAX_ASM; ++i) asm_drop(i);
    freed = before - s_used;
    unlock();
    return freed;
}
