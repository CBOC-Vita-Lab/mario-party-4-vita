/* docs/REVIEW-NET-1224.md C1: a save that this run has read is damaged later and has no good copy: it is set aside, and the card must go on as an empty one (not "the
 * folder is empty all of a sudden", which waits and then leaves the player only Exit).  A folder that really empties must still not count as "no save".  card_aside_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
extern "C" { void host_set_save_dir(const char*); int card_shim_mount(void); int card_shim_create(const char*, unsigned); void host_log(const char*, ...) {} }
static char dir[64], file[96];
static void put(bool good) { static unsigned char b[0x40 + 8192]; memset(b, 0, sizeof b); memcpy(b, "GMPE01", 6); strcpy((char*)b + 8, "A"); b[0x39] = good ? 1 : 9; FILE* f = fopen(file, "wb"); if (!f) exit(9); fwrite(b, 1, sizeof b, f); fclose(f); }
int main() {
    setenv("MP5_TEST_CARD_WAIT_MS", "100", 1);
    snprintf(dir, sizeof dir, "/tmp/card_aside_%d", (int)getpid()); mkdir(dir, 0700); { char s[96]; snprintf(s, sizeof s, "%s/slotA", dir); mkdir(s, 0700); } snprintf(file, sizeof file, "%s/slotA/A.gci", dir); host_set_save_dir(dir);
    int bad = 0; auto check = [&](bool ok, const char* w) { printf("%s C1   %s\n", ok ? "PASS" : "FAIL", w); bad += !ok; };
    put(true); check(card_shim_mount() == 0, "a good save is read (control)");
    put(false); check(card_shim_mount() == 0, "damaged later, without a copy: set aside");
    check(card_shim_mount() == 0, "the next mount goes on with an empty card");
    check(card_shim_create("NEW", 8192) >= 0, "a new save can be made");
    put(true); check(card_shim_mount() == 0, "a good save again");
    { char s[96]; snprintf(s, sizeof s, "rm -rf %s/slotA/*", dir); if (system(s)) return 9; }
    check(card_shim_mount() != 0, "a folder that empties by itself is still not 'no save' (control)");
    { char s[96]; snprintf(s, sizeof s, "rm -rf %s", dir); if (system(s)) return 9; } return bad;
}
