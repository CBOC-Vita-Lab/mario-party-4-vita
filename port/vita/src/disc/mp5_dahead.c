/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mp5_dahead.h"
#include "../vita_disc_cache.h"

#include <stdatomic.h>
#include <string.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif

#define STEP (128u << 10)       /* one block of an RVZ as Dolphin writes it */
#define PIECE (256u << 10)      /* a read of the game: copied out while the piece is still in the 512 KiB L2 cache */

static Mp5DAheadRead s_read;
static void* s_ctx;
static atomic_flag s_lock = ATOMIC_FLAG_INIT;
static Mp5DAheadItem s_item[MP5_DAHEAD_MAX];
static unsigned s_n, s_serial;             /* files, in s_item[s_at .. s_n) */
static unsigned s_at;
static Mp5DAheadItem s_uitem[MP5_DAHEAD_MAX];   /* what is unpacked when the files are there: s_uitem[s_uat .. s_un) */
static unsigned s_un, s_uat;
static int s_pause;
static Mp5DAheadStats s_st;
static Mp5DAheadUnpack s_unpack;

static void lock(void)
{
    unsigned n = 0;
    mp5_dw_low_hold(1);
    while (atomic_flag_test_and_set_explicit(&s_lock, memory_order_acquire)) {
#ifdef __vita__
        if (++n > 64u) sceKernelDelayThread(50u);
#else
        (void) n;
#endif
    }
}
static void unlock(void) { atomic_flag_clear_explicit(&s_lock, memory_order_release); mp5_dw_low_hold(-1); }

void mp5_dahead_init(Mp5DAheadRead read, void* ctx)
{
    lock();
    s_read = read; s_ctx = ctx; s_n = s_at = s_un = s_uat = 0; ++s_serial;
    memset(&s_st, 0, sizeof s_st);
    unlock();
}

void mp5_dahead_set(const Mp5DAheadItem* items, unsigned n, int pause_ms)
{
    unsigned i;
    if (n > MP5_DAHEAD_MAX) n = MP5_DAHEAD_MAX;
    mp5_disc_cache_plan_begin();
    for (i = n; i-- > 0;) {                                        /* the most urgent file is the last to go */
        if (!items[i].src) mp5_disc_cache_touch(items[i].key);
        else mp5_disc_cache_touch_range(items[i].key, items[i].len ? items[i].key + items[i].len - 1u : items[i].key | 0x3FFFu);
    }
    lock();
    s_n = s_at = s_un = s_uat = 0;
    for (i = 0; i < n; ++i) {
        Mp5DAheadItem* q = items[i].src ? &s_uitem[s_un++] : &s_item[s_n++];
        *q = items[i]; q->tries = 0;
    }
    s_pause = pause_ms; ++s_serial; ++s_st.lists;
    unlock();
}

/* bytes up to the next multiple of `unit` on the disc, so that no block of a compressed image is decoded for two pieces */
static uint32_t piece(uint64_t at, uint32_t left, uint32_t unit)
{
    const uint32_t n = unit - (uint32_t) (at % unit);
    return n < left ? n : left;
}

static uint32_t be32(const uint8_t* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }

/* unpacks one file of the item that is not there yet: 1 = did, 0 = nothing left (or no room, or the directory file is not cached) */
static int unpack_one(const Mp5DAheadItem* it)
{
    uint32_t size = 0, n, i, end;
    void* ref = NULL;
    const uint8_t* d;
    int did = 0;
    Mp5DAheadUnpack fn;
    lock(); fn = s_unpack; unlock();
    if (!fn || !(d = mp5_disc_cache_hold(it->src, &size, &ref))) return 0;
    n = size >= 4 ? be32(d) : 0;
    if (n > 0x3FFFu || 4u + 4u * n > size) n = 0;
    i = MP5_UNPACKED_NUM(it->key);
    end = it->len && i + it->len < n ? i + it->len : n;
    for (; i < end && !did; ++i) {
        const uint32_t key = (it->key & ~0x3FFFu) | i, at = be32(d + 4 + 4 * i);
        uint8_t* buf;
        uint32_t raw, filled;
        if (size < 8 || at > size - 8 || !(raw = be32(d + at)) || mp5_disc_cache_contains(key)) continue;
        if (!mp5_disc_cache_build(key, raw, 1, &buf, &filled)) break;          /* no room: the rest would find none either */
        fn(d + at + 8, buf, raw, (int) be32(d + at + 4));
        mp5_disc_cache_built(key, raw);
        lock(); ++s_st.unpacked; s_st.unpacked_bytes += raw; unlock();
        did = 1;
    }
    mp5_disc_cache_release(ref);
    return did;
}

/* one packed file of the list; the pause before the next, < 0 = none left, or the files are not all there yet (mp5_dahead_step kicks then) */
static int unpack_step(void* ctx)
{
    (void) ctx;
    for (;;) {
        Mp5DAheadItem it;
        unsigned serial;
        int pause;
        lock();
        if (s_at < s_n || s_uat >= s_un) { unlock(); return -1; }
        it = s_uitem[s_uat]; serial = s_serial; pause = s_pause;
        unlock();
        if (unpack_one(&it)) return pause;
        lock();
        if (serial == s_serial) ++s_uat;
        unlock();
    }
}
static int no_read(void* ctx, void* out, size_t n, uint64_t off) { (void) ctx; (void) out; (void) n; (void) off; return -1; }

/* the files are all there: the rest is the unpacking thread's (without one: a step at a time here) */
static int files_done(void)
{
    static const Mp5DWConfig c = { .read = no_read, .idle = unpack_step };
    Mp5DWorker* w;
    int more;
    lock(); more = s_uat < s_un; unlock();
    if (!more) return -1;
    w = mp5_dw_child(&c);
    if (!w) return unpack_step(NULL);
    mp5_dw_kick(w);
    return -1;
}

/* a read ahead has failed: the card may be asleep, or this place of it may be bad.  The file gets its turn again after the others, and is left out after TRIES */
#define TRIES 9u
static int failed(unsigned serial)
{
    unsigned t = 0;
    lock();
    ++s_st.failed;
    if (serial == s_serial && s_at < s_n) {
        t = ++s_item[s_at].tries;
        if (t >= TRIES) ++s_at;
        else if (t % 3u == 0u) {
            const Mp5DAheadItem it = s_item[s_at];
            memmove(s_item + s_at, s_item + s_at + 1, (s_n - s_at - 1u) * sizeof *s_item);
            s_item[s_n - 1u] = it;
        }
    }
    unlock();
    return t < 2u ? 500 : t < 4u ? 1000 : 4000;
}

int mp5_dahead_step(void* ctx)
{
    (void) ctx;
    for (;;) {
        Mp5DAheadItem it;
        uint8_t* buf;
        uint32_t filled, n = 0;
        unsigned serial;
        int pause, r = -1, more;
        lock();
        if (!s_read) { unlock(); return -1; }
        more = s_at < s_n;
        if (more) it = s_item[s_at];
        serial = s_serial; pause = s_pause;
        unlock();
        if (!more) return files_done();
        if (it.len && !mp5_disc_cache_contains(it.key) && mp5_disc_cache_build(it.key, it.len, 1, &buf, &filled)) {
            n = piece(it.off + filled, it.len - filled, STEP);
            r = s_read(s_ctx, buf + filled, n, it.off + filled, 1);
            if (r == 0) filled += n;
            mp5_disc_cache_built(it.key, filled);
            if (r) return failed(serial);
            lock(); ++s_st.steps; s_st.bytes += n; if (filled == it.len) ++s_st.files; unlock();
            if (filled < it.len) return pause;
        }
        lock();                         /* done, there already, or no room: the next one */
        if (serial == s_serial) ++s_at;
        unlock();
        if (r == 0) return pause;       /* one read a step: a read of the game waits for no more than that */
    }
}

int mp5_dahead_serve(void* ctx, Mp5DWReq* q)
{
    uint8_t *buf, *out = (uint8_t*) q->out;
    uint32_t filled, had;
    int r = 0;
    (void) ctx;
    if (!q->key || q->key_len != q->n) return s_read(s_ctx, out, q->n, q->off, 0);
    if (mp5_disc_cache_lookup(q->key, 0, q->key_len, out)) return 0;
    if (!mp5_disc_cache_build(q->key, q->key_len, 0, &buf, &filled)) return s_read(s_ctx, out, q->n, q->off, 0);
    had = filled;
    memcpy(out, buf, filled);
    while (filled < q->key_len) {
        const uint32_t n = piece(q->off + filled, q->key_len - filled, PIECE);
        r = s_read(s_ctx, buf + filled, n, q->off + filled, 0);
        if (r) break;
        memcpy(out + filled, buf + filled, n);
        filled += n;
    }
    mp5_disc_cache_built(q->key, filled);
    if (had) { lock(); ++s_st.adopted; s_st.adopted_bytes += had; unlock(); }
    return r;
}

void mp5_dahead_unpacker(Mp5DAheadUnpack fn) { lock(); s_unpack = fn; unlock(); }

int mp5_dahead_take(uint32_t dir, uint32_t num, void* dst, uint32_t size)
{
    uint32_t have = 0;
    void* ref = NULL;
    const uint8_t* p;
    if (num > 0x3FFFu || !size || !(p = mp5_disc_cache_hold(MP5_UNPACKED(dir, num), &have, &ref))) return 0;
    if (have == size) memcpy(dst, p, size);
    mp5_disc_cache_release(ref);
    if (have != size) return 0;
    lock(); ++s_st.taken; s_st.taken_bytes += size; unlock();
    return 1;
}

void mp5_dahead_stats(Mp5DAheadStats* out) { lock(); *out = s_st; unlock(); }
