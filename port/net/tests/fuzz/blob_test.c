/* Board data from another console (docs/NETSEC.md M8): src/game/saveload.c SLBoardBlobCheck, the real code, 32 bit.  Exit code = number that failed. */
#include <stdio.h>
#include <string.h>
#include "game/gamework_data.h"
#include "game/saveload.h"
#include "game/board/player.h"
static int bad;
static u8 blob[SL_BOARD_BLOB_SIZE];
static void check(int ok, const char *what) { printf("%s M8   %s\n", ok ? "PASS" : "FAIL", what); bad += !ok; }
static void good(int board)
{
    int i;
    memset(&GWSystem, 0, sizeof GWSystem); memset(GWPlayer, 0, 4 * sizeof GWPlayer[0]);
    GWSystem.party = 1; GWSystem.board = board; GWSystem.max_turn = 20; GWSystem.turn = 3; GWSystem.mg_next = 0xFFFF;
    for (i = 0; i < 4; i++) {
        GWPlayer[i].character = i; GWPlayer[i].port = i; GWPlayer[i].space_curr = 5 + i; GWPlayer[i].space_prev = -1; GWPlayer[i].space_next = -1;
        GWPlayer[i].items[0] = GWPlayer[i].items[1] = GWPlayer[i].items[2] = BOARD_ITEM_NONE;
    }
}
static int res(void) { return SLBoardBlobGet(blob, sizeof blob) == SL_BOARD_BLOB_SIZE ? SLBoardBlobCheck(blob, sizeof blob) : -99; }
int main(void)
{
    int b, k, n = 0; s16 v;
    for (b = 0; b < 6; b++) { good(b); if (res() != 0) { n++; printf("     board %d: %d\n", b, res()); } }
    check(n == 0, "the data of a real party passes on all six boards (control)");
    static const struct { int board, byte, top; } T[] = { {0,1,1}, {0,2,1}, {2,1,1}, {3,1,3}, {4,4,4}, {5,1,2}, {5,2,2}, {5,3,3}, {5,4,8} };
    for (n = k = 0; k < (int) (sizeof T / sizeof T[0]); k++) {
        good(T[k].board); GWSystem.board_data[T[k].byte] = T[k].top; if (res() != 0) { n++; printf("     board %d byte %d: %d refused\n", T[k].board, T[k].byte, T[k].top); }
        GWSystem.board_data[T[k].byte] = T[k].top + 1; if (res() == 0) { n++; printf("     board %d byte %d: %d passed\n", T[k].board, T[k].byte, T[k].top + 1); }
        GWSystem.board_data[T[k].byte] = 0xFF; if (res() == 0) { n++; printf("     board %d byte %d: 255 passed\n", T[k].board, T[k].byte); }
    }
    check(n == 0, "board data: the largest valid value passes, the next one and 255 do not");
    good(5); v = 15; memcpy(&GWSystem.board_data[6], &v, 2); n = res() != 0; v = 16; memcpy(&GWSystem.board_data[6], &v, 2); n += res() == 0; v = -1; memcpy(&GWSystem.board_data[6], &v, 2); n += res() == 0;
    check(n == 0, "board 6: the item number");
    good(0); GWPlayer[2].port = 1; n = res() == 0; good(0); GWPlayer[1].space_curr = 0; n += res() == 0; good(0); GWPlayer[1].space_curr = 257; n += res() == 0; good(0); GWSystem.board = 6; n += res() == 0;
    check(n == 0, "a pad given twice, space 0, space 257 and board 7 are refused");
    /* N12: the next star, the teams, the size */
    { int tot, m, seen, legit = 0;
      for (b = 0; b < 6; b++) for (m = 0; m < 256; m++) {   /* a real party: total = 1 at the start, one place marked for each star bought, the star stands on a free one */
        for (seen = k = 0; k < 8; k++) seen += m >> k & 1;
        for (k = 0; k < 8; k++) for (tot = seen + 1; tot <= 99; tot += 8) if (!(m >> k & 1)) { good(b); GWSystem.star_flag = m; GWSystem.star_pos = k; GWSystem.star_total = tot; legit += res() != 0; }
      }
      check(legit == 0, "N12: every set of stars a real party can have passes"); }
    good(0); GWSystem.star_flag = 0x3F; GWSystem.star_pos = 0; GWSystem.star_total = 1; n = res() == 0; good(4); GWSystem.star_flag = 0x0C; GWSystem.star_pos = 0; n += res() == 0;
    check(n == 0, "N12: stars that leave no place for the next one are refused");
    for (n = k = 0; k < 256; k++) {   /* all teams, all backups */
        int t = k & 15, u = k >> 4, two = __builtin_popcount(t) == 2 && (u == 0 || u == t);
        good(0); GWSystem.team = 1; for (b = 0; b < 4; b++) { GWPlayer[b].team = t >> b & 1; GWPlayer[b].team_backup = u >> b & 1; }
        n += (res() == 0) != two; GWSystem.team = 0; n += res() != 0;
    }
    check(n == 0, "N12: a team party has two and two; without teams the bits do not matter");
    for (n = k = 0; k < 4; k++) { good(1); GWPlayer[3].size = k; n += (res() == 0) != (k < 3); good(1); GWPlayer[0].auto_size = k; n += (res() == 0) != (k < 3); }
    check(n == 0, "N12: size 3 is refused");
    printf("blob: %d failed\n", bad); return bad;
}
