/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Read-ahead and unpacking ahead (vita/src/disc/mp5_dahead.c) for a disc that lies in a folder: dvd_host.c's reader has threads of its own, so only the idle half of
 * the disc thread is used; reads of the game go through the cache on the thread they come from.  Also the way the PC build runs this code (MP5_TEST_AHEAD=1). */
#include <stdlib.h>
#include <string.h>
#include <dolphin.h>
#include "host.h"
#include "port/load_plan.h"
#include "port/test_env.h"
#include "../vita/src/vita_disc_cache.h"
#include "../vita/src/disc/mp5_dahead.h"

#define KEY(entry) ((uint32_t)(entry) + 1u)          /* 0 means "not kept" */
#define SND_KEY(off) (0x80000000u | (uint32_t)(off))
#define SND_PIECE_MIN 1024u
#define PLACE(entry, off) ((uint64_t)(entry) << 32 | (off))     /* no two files share a block */

static int s_on;
static unsigned s_snd = ~0u;
static Mp5DWorker *s_w;

static int rd(void *ctx, void *out, size_t n, uint64_t off, int quiet) {
    (void)ctx;
    return host_dvd_raw_read((unsigned)(off >> 32), out, (unsigned)n, (unsigned)off, quiet);
}

/* the game looks its files up once; a plan names them again and again */
static int entry_of(const char *path) {
    static struct { const char *path; int entry; } known[192];
    static int n;
    char p[128];
    int i;
    for (i = 0; i < n; i++) if (known[i].path == path) return known[i].entry;
    snprintf(p, sizeof p, "%s", path);
    i = (int)DVDConvertPathToEntrynum(p);
    if (n < (int)(sizeof known / sizeof known[0])) { known[n].path = path; known[n++].entry = i; }
    return i;
}

static void set(const PortLoadItem *it, int n, int pause_ms) {
    Mp5DAheadItem a[MP5_DAHEAD_MAX];
    Mp5DiscCacheStats c;
    uint64_t sum = 0;
    unsigned k = 0, size;
    int i, e;
    mp5_disc_cache_stats(&c);
    for (i = 0; i < n && k < MP5_DAHEAD_MAX; i++) {
        Mp5DAheadItem *q = &a[k];
        memset(q, 0, sizeof *q);
        if (it[i].kind == PORT_LOAD_SOUND) {
            if (s_snd == ~0u || it[i].len < SND_PIECE_MIN) continue;
            q->key = SND_KEY(it[i].off); q->len = it[i].len; q->off = PLACE(s_snd, it[i].off);
        } else {
            if ((e = entry_of(it[i].path)) < 0 || host_dvd_entry_size((unsigned)e, &size)) continue;
            if (it[i].kind == PORT_LOAD_UNPACK) { q->src = KEY(e); q->key = MP5_UNPACKED(it[i].dir, it[i].off); q->len = it[i].len; ++k; continue; }
            q->key = KEY(e); q->len = size; q->off = PLACE(e, 0);
        }
        if (sum + q->len > c.budget - c.budget / 8u) continue;
        sum += q->len; ++k;
    }
    mp5_dahead_set(a, k, pause_ms);
    mp5_dw_kick(s_w);
}

static int nothing(void *ctx, void *out, size_t n, uint64_t off) { (void)ctx; (void)out; (void)n; (void)off; return -1; }

void folder_ahead_start(void) {
    Mp5DWConfig c;
    char snd[] = "sound/mpgcsnd.msm";
    if (s_on || !port_load_plan_sink || !mp5_disc_cache_enabled()) return;
    s_snd = (unsigned)DVDConvertPathToEntrynum(snd);
    mp5_dahead_init(rd, NULL);
    mp5_disc_cache_hold_prio(mp5_dw_low_hold);
    memset(&c, 0, sizeof c);
    c.read = nothing; c.idle = mp5_dahead_step;
    s_w = mp5_dw_start(&c);
    if (!s_w) return;
    mp5_dahead_unpacker((Mp5DAheadUnpack)port_load_unpack);
    port_load_plan_sink(set, (PortLoadTake)mp5_dahead_take);
    s_on = 1;
    host_log("DVD folder: read-ahead on");
}
int folder_ahead_on(void) { return s_on; }

int folder_ahead_read(unsigned entry, unsigned flen, unsigned off, unsigned want, void *addr) {
    Mp5DWReq q;
    memset(&q, 0, sizeof q);
    q.out = addr; q.n = want; q.off = PLACE(entry, off);
    if (entry == s_snd) { q.key = want >= SND_PIECE_MIN ? SND_KEY(off) : 0u; q.key_len = want; }
    else {
        if (mp5_disc_cache_lookup(KEY(entry), off, want, addr)) return 0;
        q.key = off ? 0u : KEY(entry); q.key_len = flen;
    }
    return mp5_dahead_serve(NULL, &q);
}
