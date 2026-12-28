/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Large reads of compressed images (mp5_dimg.c: neighbouring blocks with one card request, whole blocks decoded in place).
 *   disc_runs_test <plain> <image>...            random and whole reads of made-up discs against the plain bytes; the same on cut files (never wrong bytes)
 *   disc_runs_test --files <image> <disc/files>  every file of the image's table against the player's extracted disc */
#define _FILE_OFFSET_BITS 64
#include "../vita/src/disc/mp5_dimg.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int g_fail; static unsigned long long g_req, g_big;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); ++g_fail; } } while (0)
static int rd(void* c, void* out, size_t n, uint64_t off)
{
    unsigned char* o = out; ++g_req; if (n > g_big) g_big = n;
    while (n) { const ssize_t r = pread(*(int*) c, o, n, (off_t) off); if (r < 0) return MP5_DIMG_IOERR; if (!r) return MP5_DIMG_EOF; o += r; off += (uint64_t) r; n -= (size_t) r; }
    return 0;
}
static uint32_t be32(const unsigned char* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }
static uint64_t g_r = 88172645463325252ull;
static uint64_t rnd(void) { g_r ^= g_r << 13; g_r ^= g_r >> 7; g_r ^= g_r << 17; return g_r; }
static unsigned char* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); unsigned char* b; if (!f) return NULL; fseek(f, 0, SEEK_END); *n = (size_t) ftell(f); rewind(f); b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) *n = 0; fclose(f); return b; }
static Mp5DImg* op(int* fd, uint64_t size) { Mp5DImgIO io; Mp5DImg* d = NULL; char why[200]; io.ctx = fd; io.read = rd; return mp5_dimg_open(&d, &io, size, 4u << 20, NULL, why, sizeof why) == MP5_DIMG_OK ? d : NULL; }

static void made_up(const unsigned char* plain, size_t pn, const char* path)
{
    struct stat st; int fd = open(path, O_RDONLY), i, k; unsigned char* b = malloc(pn + 64); Mp5DImg* d; unsigned long long bytes = 0;
    if (fd < 0 || fstat(fd, &st) || !(d = op(&fd, (uint64_t) st.st_size))) { CHECK(0, "%s does not open", path); return; }
    g_req = g_big = 0;
    for (i = 0; i < 1500 && g_fail < 5; ++i) {
        size_t n = i ? 1 + (size_t) (rnd() % (i % 4 ? 900000u : 5000u)) : pn, o;
        if (n > pn) n = pn;
        o = (size_t) (rnd() % (pn - n + 1)); if (i % 3 == 0) o &= ~(size_t) 0x7FFF;
        memset(b, 0xEE, n + 64);
        CHECK(mp5_dimg_read(d, b, n, o) == 0 && !memcmp(b, plain + o, n), "%s: %zu bytes at %zu", path, n, o);
        for (k = 0; k < 64; ++k) if (b[n + k] != 0xEE) { CHECK(0, "%s: wrote behind the end", path); break; }
        bytes += n;
    }
    printf("  %s: block %u, 1500 reads, %.1f MB, %llu card requests, largest %llu KB\n", strrchr(path, '/') + 1, (unsigned) mp5_dimg_block_size(d), bytes / 1e6, g_req, g_big >> 10);
    mp5_dimg_close(d);
    /* bytes missing in the middle of the file read as errors or right, never wrong: the reader is told the full size, the file is shorter */
    { char cut[1100]; unsigned char* f; size_t fn; FILE* o; int cfd, wrong = 0, bad = 0; f = slurp(path, &fn); snprintf(cut, sizeof cut, "%s.cut", path); o = fopen(cut, "wb"); fwrite(f, 1, fn * 6 / 10, o); fclose(o); free(f);
      cfd = open(cut, O_RDONLY); d = op(&cfd, (uint64_t) st.st_size);
      if (d) { for (i = 0; i < 200; ++i) { size_t n = 1 + (size_t) (rnd() % 900000u), at; if (n > pn) n = pn; at = (size_t) (rnd() % (pn - n + 1)); if (mp5_dimg_read(d, b, n, at)) ++bad; else if (memcmp(b, plain + at, n)) ++wrong; } mp5_dimg_close(d); CHECK(!wrong && bad, "%s cut: %d wrong, %d refused", path, wrong, bad); }
      close(cfd); unlink(cut); }
    close(fd); free(b);
}

static const unsigned char* g_fst; static const char* g_names; static unsigned g_files, g_miss;
static void walk(Mp5DImg* d, uint32_t from, uint32_t end, const char* dir)
{
    uint32_t i = from;
    while (i < end) {
        const unsigned char* e = g_fst + 12u * i; char p[1024]; snprintf(p, sizeof p, "%s/%s", dir, g_names + (be32(e) & 0xFFFFFFu));
        if (e[0]) { walk(d, i + 1, be32(e + 8), p); i = be32(e + 8); continue; }
        { size_t n; unsigned char* want = slurp(p, &n); const uint32_t len = be32(e + 8);
          if (!want) ++g_miss;
          else { unsigned char* b = malloc(len + 1); CHECK(n == len && mp5_dimg_read(d, b, len, be32(e + 4)) == 0 && !memcmp(b, want, len), "%s", p); ++g_files; free(b); free(want); } }
        ++i;
    }
}
int main(int argc, char** argv)
{
    int i;
    if (argc == 4 && !strcmp(argv[1], "--files")) {
        struct stat st; int fd = open(argv[2], O_RDONLY); Mp5DImg* d; unsigned char h[0x440], *t; Mp5DImgStats s;
        if (fd < 0 || fstat(fd, &st) || !(d = op(&fd, (uint64_t) st.st_size)) || mp5_dimg_read(d, h, sizeof h, 0)) { printf("cannot open\n"); return 2; }
        t = malloc(be32(h + 0x428)); if (mp5_dimg_read(d, t, be32(h + 0x428), be32(h + 0x424))) return 2;
        g_fst = t; g_names = (const char*) t + 12u * be32(t + 8); g_req = g_big = 0;
        walk(d, 1, be32(t + 8), argv[3]); mp5_dimg_stats(d, &s);
        printf("  %u files equal to the extracted disc (%u not extracted): %u blocks with %llu card requests, largest %llu KB\n", g_files, g_miss, s.block_loads, g_req, g_big >> 10);
        CHECK(g_files > 100, "files");
    } else {
        size_t n; unsigned char* p = argc > 2 ? slurp(argv[1], &n) : NULL; if (!p) return 2;
        for (i = 2; i < argc; ++i) made_up(p, n, argv[i]);
        free(p);
    }
    printf("%s\n", g_fail ? "SOME TESTS FAILED" : "RUNS ALL PASSED");
    return g_fail != 0;
}
