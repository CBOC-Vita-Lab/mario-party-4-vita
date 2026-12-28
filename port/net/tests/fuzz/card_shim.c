/* fuzz_card: the CARD calls with plain types (this file sees the game's headers, the harness does not) */
#include <dolphin.h>
int card_shim_mount(void) { return CARDMount(0, NULL, NULL); }
int card_shim_unmount(void) { return CARDUnmount(0); }
int card_shim_open(const char* n, CARDFileInfo* f) { return CARDOpen(0, (char*)n, f); }
int card_shim_read(CARDFileInfo* f, void* b, int l, int o) { return CARDRead(f, b, l, o); }
int card_shim_write(CARDFileInfo* f, const void* b, int l, int o) { return CARDWrite(f, (void*)b, l, o); }
int card_shim_stat(int i) { CARDStat s; return CARDGetStatus(0, i, &s); }
int card_shim_free(int* b, int* f) { s32 x, y; int r = CARDFreeBlocks(0, &x, &y); *b = x; *f = y; return r; }
int card_shim_close(CARDFileInfo* f) { return CARDClose(f); }
int card_shim_create(const char* n, unsigned s) { CARDFileInfo f; return CARDCreate(0, (char*)n, s, &f); }
