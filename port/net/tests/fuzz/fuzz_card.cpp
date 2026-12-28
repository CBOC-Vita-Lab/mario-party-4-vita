/* Fuzzing of the save files' loader (runtime/card_host.c): a .gci (and its .bak / .tmp) with any contents on the card, then every CARD call the game makes.
 * Input = [flags][file head bytes]: flags 0-2 = whole sectors after the head (0..7), 8 also a .bak, 16 also a .tmp, 32 a second file, 64 cut 1 byte. Folder: /dev/shm. */
#include "../fuzz_common.h"
#include <dirent.h>
#include <string>
#include <sys/stat.h>
extern "C" {
typedef struct { int32_t chan, fileNo, offset, length; uint16_t iBlock; uint16_t pad; } FI;   /* CARDFileInfo (dolphin/card.h) */
void host_set_save_dir(const char*); int card_shim_mount(void); int card_shim_unmount(void);
int card_shim_open(const char*, FI*); int card_shim_read(FI*, void*, int, int); int card_shim_write(FI*, const void*, int, int); int card_shim_stat(int); int card_shim_free(int*, int*); int card_shim_close(FI*); int card_shim_create(const char*, unsigned);
void host_log(const char*, ...) {}
}
static char g_dir[64];
static void put(const char* nm, const uint8_t* d, size_t n, size_t sectors, bool cut) {
    char p[160]; snprintf(p, sizeof p, "%s/slotA/%s", g_dir, nm); FILE* f = fopen(p, "wb"); if (!f) return;
    std::vector<uint8_t> b(d, d + n); size_t want = 0x40 + sectors * 8192; if (sectors) b.resize(want, 0); if (cut && !b.empty()) b.pop_back();
    if (!b.empty()) fwrite(b.data(), 1, b.size(), f); fclose(f);
}
/* every input starts on an empty card: the loader keeps damaged files as .bad, .bad2, ... and stops at 999 of them */
static void wipe() {
    char p[400]; snprintf(p, sizeof p, "%s/slotA", g_dir); DIR* q = opendir(p); if (!q) return; std::vector<std::string> all;
    while (dirent* e = readdir(q)) if (e->d_name[0] != '.') all.push_back(std::string(p) + "/" + e->d_name);
    closedir(q); for (const std::string& f : all) remove(f.c_str());
}
static void fuzz_one(const uint8_t* d, size_t n) {
    if (n < 1) return;
    wipe();
    const int fl = d[0]; d++; n--;
    put("A.gci", d, n, fl & 7, fl & 64); if (fl & 8) put("A.gci.bak", d, n, fl & 7 ? fl & 7 : 1, false); if (fl & 16) put("A.gci.tmp", d, n / 2, 1, false); if (fl & 32) put("B.gci", d, n, 1, false);
    if (card_shim_mount() != 0) return;
    char nm[33] = {0}; if (n > 8) memcpy(nm, d + 8, n - 8 < 32 ? n - 8 : 32);
    FI fi; memset(&fi, 0, sizeof fi); uint8_t* b = (uint8_t*)malloc(8192); int by, fs;
    if (card_shim_open(nm, &fi) == 0) { for (int o = -8192; o < 5 * 8192; o += 4096) (void)card_shim_read(&fi, b, 8192, o); (void)card_shim_read(&fi, b, -1, 0); memset(b, 1, 8192); (void)card_shim_write(&fi, b, 8192, 0); (void)card_shim_write(&fi, b, 8192, 0x7FFFF000); (void)card_shim_close(&fi); }
    for (int i = -1; i < 129; i++) (void)card_shim_stat(i);
    (void)card_shim_free(&by, &fs); (void)card_shim_create("NEW", 8192); (void)card_shim_create("NEW", 0); (void)card_shim_mount(); (void)card_shim_unmount(); free(b);
}
int main(int c, char** v) {
    snprintf(g_dir, sizeof g_dir, "/dev/shm/mp4fuzzcard%d", (int)getpid()); mkdir(g_dir, 0700); { char s[96]; snprintf(s, sizeof s, "%s/slotA", g_dir); mkdir(s, 0700); } host_set_save_dir(g_dir);
    int rc = fuzz_main(c, v, "card", fuzz_one, std::vector<Bytes>());
    wipe(); char s[96]; snprintf(s, sizeof s, "%s/slotA", g_dir); rmdir(s); rmdir(g_dir); return rc;
}
