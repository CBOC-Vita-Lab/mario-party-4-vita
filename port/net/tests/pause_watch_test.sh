#!/bin/bash
# Third review: pause_watch as it stands in port/net/mp5net_game.c (cut out by name), with a seat table made up here.  Seat 0: the acting host, seat 1: another player,
# seat 2: the one who paused.  Nobody may be able to hold the others in the pause for longer than PAUSE_IDLE steps.
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
{ cat <<'C'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { unsigned short button; signed char stickX, stickY; } PADStatus;
typedef struct { int first_seat; } Mp5netConsoleInfo;
enum { MP5NET_SEAT_HUMAN = 1, MP5NET_SEAT_TAKEOVER, MP5NET_SEAT_CPU };
#define NSEAT 4
#define PAD_BUTTON_START 0x1000
static struct { PADStatus cache[NSEAT]; int frame; } G;
static int s_owner = -1;
int BoardPausePadGet(void) { return s_owner; }
int omSysPausePadGet(void) { return -1; }
static int mp5net_acting_host(void) { return 0; }
static int mp5net_console_info(int c, Mp5netConsoleInfo *i) { i->first_seat = c; return 1; }
static void host_log(const char *f, ...) { (void)f; }
C
sed -n '/^#define PAUSE_IDLE/,/^}/p' "$R/port/net/mp5net_game.c" | head -1
sed -n '/^extern int BoardPausePadGet/,/^static int pause_owner/p' "$R/port/net/mp5net_game.c"
sed -n '/^static void pause_watch/,/^}/p' "$R/port/net/mp5net_game.c"
cat <<'C'
/* `presser` presses START every second; how many steps until the pause sees it (0: never in five minutes) */
static int run(int owner_there, int presser)
{
    uint8_t st[NSEAT] = { 1, 1, 1, MP5NET_SEAT_CPU }; int f;
    s_owner = -1; memset(&G, 0, sizeof G); pause_watch(st);
    s_owner = 2; if (!owner_there) st[2] = MP5NET_SEAT_TAKEOVER;
    for (f = 1; f <= 18000; f++) {
        memset(G.cache, 0, sizeof G.cache);
        if (f % 60 == 0) G.cache[presser].button = PAD_BUTTON_START;
        pause_watch(st);
        if (G.cache[2].button & PAD_BUTTON_START) return f;
    }
    return 0;
}
int main(void)
{
    int a = run(1, 1), b = run(0, 0), c = run(0, 1);
    printf("the pauser is away, seat 1 presses START: ends after %d steps\n", a);
    printf("the pauser dropped, the acting host presses: ends after %d steps\n", b);
    printf("the pauser dropped, the acting host is away, seat 1 presses: %s (%d)\n", c ? "ends" : "NEVER ends in 5 minutes", c);
    return !(a && b && c);
}
C
} > "$T/t.c"
gcc -w -O1 "$T/t.c" -o "$T/t"; "$T/t"
