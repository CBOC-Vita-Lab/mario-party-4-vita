#!/bin/bash
# docs/REVIEW-NET-1223.md N12: board data from another console that passes SLBoardBlobCheck and still cannot be played.  Real code: saveload.c's check, and
# BoardSpaceStarGetNext cut out of board/space.c by name.  Exit code = number of rules that are open.
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; cd "$R"
sed '/^int main/,$d' port/net/tests/fuzz/blob_test.c > "$T/t.c"
{ cat <<'C'
#include "game/board/main.h"
static int s_seed, s_guard; static int s_hit;
#include <setjmp.h>
static jmp_buf s_out;
#define BoardRandMod(n) (++s_guard > 4000 ? (longjmp(s_out, 1), 0) : (int)((s_seed = s_seed * 1103515245 + 12345) >> 16 & 0x7fff) % (n))
#define BoardStarSpaceTypeGet(i) 0
#define BoardSpaceTypeGet(a, b) 0
#define BoardSpaceStarGet(i) (i)
C
sed -n '/^s32 BoardSpaceStarGetNext/,/^}/p' src/game/board/space.c
sed -n '/^s32 BoardPlayerSameTeamFind/,/^}/p' src/game/board/player.c
cat <<'C'
int main(void)
{
    int b, tot, fl, pos, stuck = 0, ex = 0, open = 0, k; char first[80] = "";
    for (b = 0; b < 6; b++) for (tot = 0; tot < 5; tot++) for (pos = 0; pos < 8; pos++) for (fl = 0; fl < 255; fl++) {
        good(b); GWSystem.star_total = tot; GWSystem.star_pos = pos; GWSystem.star_flag = fl;
        if (res() != 0 || (fl >> pos & 1) == 0) continue;   /* (the star that was just bought is marked: BoardSpaceStarMove) */
        s_guard = 0; if (setjmp(s_out)) { if (!stuck++) snprintf(first, sizeof first, "board %d, %d stars bought, flags %02x, star at %d", b + 1, tot, fl, pos); } else BoardSpaceStarGetNext(); }
    printf("%s N12  a place for the next star exists for all data that passes: %d combinations have none (first: %s); the game then searches for ever\n", stuck ? "OPEN" : "held", stuck, first); open += stuck != 0;
    good(0); GWSystem.team = 1; GWPlayer[0].team = 1; k = res(); for (b = 0; b < 4; b++) if (BoardPlayerSameTeamFind(b) > 3) ex++;
    printf("%s N12  team party with teams of 1 and 3: the check says %d, %d player has \"partner\" number 4, one past GWPlayer (mg_setup.c and ui.c write there)\n", k == 0 && ex ? "OPEN" : "held", k, ex); open += k == 0 && ex;
    return open;
}
C
} >> "$T/t.c"
cp "$T/t.c" port/net/tests/fuzz/review_blob_tmp.c; trap 'rm -rf "$T" "$R/port/net/tests/fuzz/review_blob_tmp.c"' EXIT
for f in port/net/tests/fuzz/review_blob_tmp.c src/game/saveload.c src/game/objsub.c src/game/gamework.c port/runtime/byteswap.cpp port/runtime/byteswap_save.cpp; do port/tools/cc.sh -ffunction-sections -fdata-sections -o "$T/$(basename $f).o" $f > "$T/log" 2>&1 || { cat "$T/log"; exit 9; }; done
gcc -m32 -no-pie -Wl,--gc-sections -o "$T/x" "$T"/*.o -lm; "$T/x"
