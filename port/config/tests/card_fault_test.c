/* REVIEW-1223 R1: the card under refused opens and short reads (host).  Run through card_fault_test.sh.
 *   card_fault_test <savedir> save <file> <tag> | load <file>
 * FAULT=<op>:<suffix>:<n>  op = fopen|fread|fseek|ftell|stat|opendir|readdir, suffix = .gci|.tmp|.bak (ignored for the folder), n = times, -1 = always.
 * UI=<answers>  one character per screen: 1 = continue / try again, 0 = exit (default), n = no screen, H = the card comes back and "try again". */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <dolphin.h>
#include "game/saveload.h"
#include "../../vita/src/ui/boot.h"
void host_set_save_dir(const char *d);
void host_log(const char *fmt, ...) { va_list a; va_start(a, fmt); fputs("[log] ", stdout); vprintf(fmt, a); putchar('\n'); va_end(a); }

FILE *__real_fopen(const char *, const char *);
size_t __real_fread(void *, size_t, size_t, FILE *);
int __real_fseek(FILE *, long, int);
long __real_ftell(FILE *);
int __real_stat(const char *, struct stat *);
DIR *__real_opendir(const char *);
struct dirent *__real_readdir(DIR *);
static int s_on, s_left, s_hits;
static char s_op[16], s_suffix[16];
static struct { FILE *f; char path[640]; } s_open[64];

static int refuse(const char *op, const char *path) {
    if (!s_on || !s_left || strcmp(op, s_op)) return 0;
    if (path) { size_t l = strlen(path), m = strlen(s_suffix); if (l < m || strcmp(path + l - m, s_suffix)) return 0; }
    if (s_left > 0) s_left--;
    s_hits++; errno = EIO; return 1;
}
static const char *path_of(FILE *f) { for (int i = 0; i < 64; i++) if (s_open[i].f == f) return s_open[i].path; return ""; }
FILE *__wrap_fopen(const char *p, const char *m) {
    if (m[0] == 'r' && refuse("fopen", p)) return NULL;
    FILE *f = __real_fopen(p, m);
    static int next; if (f) { s_open[next % 64].f = f; snprintf(s_open[next % 64].path, 640, "%s", p); next++; }
    return f;
}
size_t __wrap_fread(void *d, size_t s, size_t n, FILE *f) {
    if (refuse("fread", path_of(f))) return 0;
    return __real_fread(d, s, n, f);
}
int __wrap_fseek(FILE *f, long o, int w) { if (refuse("fseek", path_of(f))) return -1; return __real_fseek(f, o, w); }
long __wrap_ftell(FILE *f) { if (refuse("ftell", path_of(f))) return -1; return __real_ftell(f); }
int __wrap_stat(const char *p, struct stat *st) { if (refuse("stat", p)) return -1; return __real_stat(p, st); }
DIR *__wrap_opendir(const char *p) { if (refuse("opendir", NULL)) return NULL; return __real_opendir(p); }
struct dirent *__wrap_readdir(DIR *d) { if (refuse("readdir", NULL)) return NULL; return __real_readdir(d); }

int mp5_ui_error(int err, const char *detail, int can_continue) {
    static int n; const char *a = getenv("UI"); (void) detail; (void) can_continue;
    const char c = a && (int)strlen(a) > n ? a[n] : '0';
    n++;
    printf("UI %s -> %c\n", err == BUI_ERR_SAVE_READ ? "READ" : err == BUI_ERR_SAVE_OLDER ? "OLDER" : err == BUI_ERR_SAVE_BAD ? "BAD" : "?", c);
    fflush(stdout);
    if (c == 'n') return -1;
    if (c == 'H') { s_left = 0; return 1; }
    return c == '1';
}
static u8 buf[0x20000], rd[0x20000];
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    const char *dir = argv[1], *cmd = argv[2], *name = argv[3];
    const int box = !strncmp(name, "MARIPA4BOX", 10);
    const u32 size = box ? SAVE_BUF_SIZE : 8192;
    host_set_save_dir(dir);
    const char *fa = getenv("FAULT");
    if (fa && sscanf(fa, "%15[^:]:%15[^:]:%d", s_op, s_suffix, &s_left) == 3) s_on = 1;
    static u8 work[40960]; CARDFileInfo fi;
    const s32 m = CARDMount(0, work, NULL);
    s_on = 0;
    printf("faults %d\n", s_hits);
    if (m != CARD_RESULT_READY) {   /* not mounted: nothing may be created either */
        const s32 c = CARDCreate(0, name, size, &fi);
        printf("mount failed %d, create %d\n", m, c); return 3;
    }
    if (!strcmp(cmd, "save")) {
        const int tag = argc > 4 ? atoi(argv[4]) : 1;
        memset(buf, tag, size);
        if (box) {
            u32 v = 0;
            for (u32 i = 0; i < sizeof(SaveBufData); i++) v += buf[i];
            v = (u16)~v; buf[sizeof(SaveBufData)] = v >> 8; buf[sizeof(SaveBufData) + 1] = v;
        }
        s32 r = CARDOpen(0, name, &fi);
        if (r == CARD_RESULT_NOFILE) r = CARDCreate(0, name, size, &fi);
        if (r == CARD_RESULT_READY) r = CARDWrite(&fi, buf, size, 0);
        if (r == CARD_RESULT_READY) r = CARDClose(&fi);
        printf(r == CARD_RESULT_READY ? "saved %d\n" : "save failed for %d\n", tag);
        return r ? 4 : 0;
    }
    if (CARDOpen(0, name, &fi) != CARD_RESULT_READY) { puts("LOADED NONE"); return 0; }
    CARDRead(&fi, rd, size, 0);
    printf("LOADED %d\n", rd[0]); return 0;
}
