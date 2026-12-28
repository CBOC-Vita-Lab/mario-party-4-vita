/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What will the next scenes read from the disc?  (port/runtime/load_plan.c; docs/PERF-LOAD.md)
 * Read-only towards the game: it looks at the current overlay, the overlays it can return to, the players' characters, the board and the next minigame, and hands
 * a list to the disc layer, which reads (and unpacks) into its cache while the game reads nothing.  No game variable changes, so consoles in a session stay in step. */
#ifndef PORT_LOAD_PLAN_H
#define PORT_LOAD_PLAN_H
#ifdef __cplusplus
extern "C" {
#endif
enum { PORT_LOAD_FILE, PORT_LOAD_SOUND, PORT_LOAD_UNPACK };
typedef struct PortLoadItem {
    int kind;
    const char *path;      /* FILE, UNPACK: a whole file (a constant string) */
    unsigned off, len;     /* SOUND: bytes [off, off + len) of sound/mpgcsnd.msm.  UNPACK: the first packed file in it and how many (0: to the last) */
    int dir;               /* UNPACK: number of the data directory */
} PortLoadItem;
void port_load_plan(void) __attribute__((weak));                 /* game thread, any number of times a frame */
void port_load_hint_mg(int mg);                                  /* the board has just picked this minigame (index in mgInfoTbl), seconds before GWSystem knows */

/* the disc layer (disc image: vita_disc_iso.c; folder: folder_ahead.c).  set: a new list, most urgent first, pause_ms between two steps (long while a board or a
 * minigame is being played).  take: 1 = dst holds the unpacked file num of directory dir */
typedef void (*PortLoadSet)(const PortLoadItem *items, int n, int pause_ms);
typedef int (*PortLoadTake)(unsigned dir, unsigned num, void *dst, unsigned size);
void port_load_plan_sink(PortLoadSet set, PortLoadTake take) __attribute__((weak));
void port_load_unpack(const void *src, void *dst, unsigned size, int type) __attribute__((weak));     /* any thread */

/* data.c, armem.c: before a packed file is unpacked.  1 = done already (copied) */
int port_load_take(int dir, int num, void *dst, unsigned size);

/* msm/msmsys.c: where the bytes of a sound group (grp >= 0; 0: the base groups) or of a group set lie in the sound bank: up to max pairs { offset, size } */
int msmPortGroupRanges(int grp, int grpSet, unsigned (*out)[2], int max);

/* folder_ahead.c: the same read-ahead for a disc in a folder (and for host tests, MP5_TEST_AHEAD=1).  dvd_host.c gives the reads */
void folder_ahead_start(void);
int folder_ahead_on(void);
int folder_ahead_read(unsigned entry, unsigned flen, unsigned off, unsigned want, void *addr);    /* 0 = ok */
int host_dvd_raw_read(unsigned entry, void *out, unsigned n, unsigned off, int quiet);            /* any thread; 0 = ok */
int host_dvd_entry_size(unsigned entry, unsigned *size);                                           /* 0 = ok */
#ifdef __cplusplus
}
#endif
#endif
