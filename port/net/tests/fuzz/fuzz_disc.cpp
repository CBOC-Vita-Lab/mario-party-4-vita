/* Fuzzing of the disc image readers (vita/src/disc: ISO, CISO, GCZ, WIA, RVZ, their decompressors, the file table check, the finder's judgement).
 * Seeds: seeds/disc (gen_seeds.py: small images with made-up contents, no game data).
 * Input = [layout][seek bytes 3][file bytes]: layout 1 = everything after the first 0x8000-byte map comes from the end of the input (CISO), 2 = the inflate reader alone. */
#include "../fuzz_common.h"
extern "C" {
#include "mp5_dcodec.h"
#include "mp5_dfind.h"
#include "mp5_dimg.h"
#include "../vita_fst_check.h"
}
struct Src { const uint8_t* p; size_t n; bool ciso; uint64_t size; };
static int rd(void* c, void* out, size_t n, uint64_t off) {
    Src* s = (Src*)c; if (off > s->size || n > s->size - off) return MP5_DIMG_EOF;
    uint8_t* o = (uint8_t*)out; memset(o, 0, n);
    for (size_t i = 0; i < n; i++) { uint64_t a = off + i; if (s->ciso && a >= 0x40) { if (a < 0x8000) continue; a = a - 0x8000 + 0x40; } if (a >= s->n) break; o[i] = s->p[a]; }
    return 0;
}
static Src* g_src;
static int f_list(void*, const char*, Mp5DFindEmit, void*) { return -1; }
static int f_open(void*, const char*, Mp5DImgIO* io, uint64_t* size, void** h) { io->ctx = g_src; io->read = rd; *size = g_src->size; *h = g_src; return 0; }
static void f_close(void*, void*) {}
static void fuzz_one(const uint8_t* d, size_t n) {
    if (n < 5) return;
    const int lay = d[0] & 3; const uint32_t seek = (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
    Src s; s.p = d + 4; s.n = n - 4; s.ciso = lay == 1; s.size = s.ciso ? 0x8000 + s.n - (s.n < 0x40 ? s.n : 0x40) + 0x8000u * (d[0] >> 6) : s.n;
    if (lay == 2) { size_t cap = seek & 0x3FFF; uint8_t* o = (uint8_t*)malloc(cap + 1); uint8_t* i = (uint8_t*)malloc(s.n); memcpy(i, s.p, s.n); long r = mp5_inflate_zlib(i, s.n, o, cap); if (r > (long)cap) abort(); free(o); free(i); return; }
    if (lay == 3) { char why[80]; uint8_t* f = (uint8_t*)malloc(s.n); memcpy(f, s.p, s.n); (void)mp5_fst_validate(f, (uint32_t)s.n, seek, why, sizeof why); free(f); return; }
    char why[24]; Mp5DImg* im = NULL; Mp5DImgIO io = {&s, rd};
    if (mp5_dimg_open(&im, &io, s.size, 1u << 20, NULL, why, sizeof why) == MP5_DIMG_OK) {
        const uint64_t ds = mp5_dimg_disc_size(im); static const size_t len[4] = {1, 0x440, 0x8001, 0x11000};
        for (int k = 0; k < 6; k++) { const size_t m = len[k & 3]; const uint64_t off = k < 2 ? (uint64_t)k * 0x7f : ds ? ((uint64_t)seek * (uint64_t)(k * 131 + 1)) % ds : 0; uint8_t* b = (uint8_t*)malloc(m); const int r = mp5_dimg_read(im, b, m, off); if (r == 0 && (off > ds || m > ds - off)) abort(); (void)mp5_dimg_prefetch(im, off + m); free(b); }
        mp5_dimg_close(im);
    } else if (im) abort();
    g_src = &s; Mp5DFindOps ops; memset(&ops, 0, sizeof ops); ops.list = f_list; ops.open = f_open; ops.close = f_close; Mp5DFound out; mp5_dfind_judge(&ops, "ux0:data/mp4/x.iso", &out);
    if (!memchr(out.detail, 0, sizeof out.detail) || !memchr(out.game_id, 0, sizeof out.game_id)) abort();
}
int main(int c, char** v) { return fuzz_main(c, v, "disc", fuzz_one, std::vector<Bytes>()); }
