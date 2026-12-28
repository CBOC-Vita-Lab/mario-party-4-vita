/* Unit test: mp5net_save_merge changes ONLY the listed fields of GameStat.  Build: tests/save_merge_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mp5net_save.h"

static unsigned long long rs = 88172645463325252ull;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 16); }
static void fill(void *p, size_t n) { unsigned char *q = p; size_t i; for (i = 0; i < n; i++) q[i] = (unsigned char)rnd(); }
#define N(a) (int)(sizeof(a) / sizeof((a)[0]))
#define BAD(...) do { printf("FAIL it %d: ", it); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

int main(void)
{
    int it, fails = 0;
    for (it = 0; it < 2000; it++) {
        GameStat base, end, own, before;
        char rep[400];
        int b, c, i, changed, mychar = rnd() % 8, wb = rnd() % 9, wc = rnd() % 8, rb = rnd() % 9, m1 = rnd() % 64;
        fill(&base, sizeof base); fill(&own, sizeof own);
        for (b = 0; b < N(own.board_play_count); b++) {
            base.board_play_count[b] = rnd() % 50; own.board_play_count[b] = rnd() % 99;
            own.board_max_stars[b] = rnd() % 60; own.board_max_coins[b] = rnd() % 900;
            for (c = 0; c < N(own.board_win_count[0]); c++) { base.board_win_count[b][c] = rnd() % 50; own.board_win_count[b][c] = rnd() % 99; }
        }
        base.total_stars = rnd() % 5000; own.total_stars = rnd() % 9999;
        for (i = 0; i < N(base.present); i++) { base.present[i] = rnd() & 1; own.present[i] = rnd() & 1; }
        memcpy(&end, &base, sizeof end);
        end.board_play_count[wb]++; end.board_win_count[wb][wc]++; end.total_stars += rnd() % 4;
        for (i = 0; i < N(end.mg_record); i++) if (rnd() % 3 == 0) end.mg_record[i] = (rnd() & 1) ? base.mg_record[i] + rnd() % 500 : base.mg_record[i] / 2;
        for (i = 0; i < N(end.present); i++) if (rnd() % 9 == 0) end.present[i] = 1;
        /* what must never travel */
        end.language ^= 1; end.sound_mode ^= 1; end.rumble ^= 1; end.mg_avail[0] = end.mg_avail[1] = 0xFFFFFFFFu; end.veryHardUnlock ^= 1; end.open_w06 ^= 1; end.musicAllF ^= 1;
        memset(&end.mg_custom, 0x5a, sizeof end.mg_custom); memset(&end.story_pause, 0x5a, sizeof end.story_pause); memset(&end.party_pause, 0x5a, sizeof end.party_pause);
        memset(end.board_max_stars, 0xff, sizeof end.board_max_stars); memset(end.board_max_coins, 0xff, sizeof end.board_max_coins);
        memcpy(&before, &own, sizeof own);
        mp5net_save_begin(&base);
        mp5net_save_note_minigame(m1); mp5net_save_note_minigame(-1); mp5net_save_note_minigame(64);
        mp5net_save_note_char(mychar); mp5net_save_note_char(8); mp5net_save_note_char(-1);
        mp5net_save_note_result(rb, 30, 400); mp5net_save_note_result(-1, 99, 99); mp5net_save_note_result(9, 99, 99);
        changed = mp5net_save_merge(&own, &end, rep, sizeof rep);
        {   /* every byte outside the earnings must be equal */
            GameStat a = own, o = before;
#define Z(f) do { memset(&a.f, 0, sizeof a.f); memset(&o.f, 0, sizeof o.f); } while (0)
            Z(mg_avail); Z(mg_record); Z(board_play_count); Z(board_win_count); Z(board_max_stars); Z(board_max_coins); Z(present);
            a.total_stars = o.total_stars = 0;
            if (memcmp(&a, &o, sizeof a)) BAD("a field outside the earnings list changed");
        }
        for (i = 0; i < 2; i++) if (own.mg_avail[i] != (before.mg_avail[i] | (m1 >> 5 == i ? 1u << (m1 & 31) : 0))) BAD("mg_avail[%d]", i);
        if (own.total_stars < before.total_stars) BAD("total_stars went down");
        for (b = 0; b < N(own.board_play_count); b++) {
            if (own.board_play_count[b] != before.board_play_count[b] + (b == wb && before.board_play_count[b] < 99)) BAD("plays of board %d", b);
            for (c = 0; c < N(own.board_win_count[0]); c++)
                if (own.board_win_count[b][c] != before.board_win_count[b][c] + (b == wb && c == wc && c == mychar && before.board_win_count[b][c] < 99)) BAD("wins %d %d", b, c);
            if (own.board_max_stars[b] != (b == rb && before.board_max_stars[b] < 30 ? 30 : before.board_max_stars[b])) BAD("max stars %d", b);
            if (own.board_max_coins[b] != (b == rb && before.board_max_coins[b] < 400 ? 400 : before.board_max_coins[b])) BAD("max coins %d", b);
        }
        for (i = 0; i < N(own.present); i++) if (before.present[i] && !own.present[i]) BAD("present %d lost", i);
        if (changed == 0 && memcmp(&own, &before, sizeof own)) BAD("changed 0 but bytes differ");
        if (it == 0) printf("sample report: %s (%d changes)\n", rep, changed);
        if (mp5net_save_merge(&own, &end, NULL, 0) != 0) BAD("second merge changed something");
    }
    {   /* N9: a record that came from another console is not this console's own; one that is beaten after it is */
        GameStat base, own, end; int it = 0;
        memset(&base, 0, sizeof base); base.mg_record[0] = 18000; base.mg_record[4] = 0; base.mg_record[9] = 3; own = end = base;
        mp5net_save_begin(&base);
        { u32 now[15]; memcpy(now, end.mg_record, sizeof now); now[0] = 9000; now[4] = 50; mp5net_save_records_replaced(end.mg_record, now); memcpy(end.mg_record, now, sizeof now); }
        end.mg_record[4] = 60; end.mg_record[9] = 7;
        mp5net_save_merge(&own, &end, NULL, 0);
        if (own.mg_record[0] != 18000) BAD("a record of another console was saved");
        if (own.mg_record[4] != 60 || own.mg_record[9] != 7) BAD("a record of this console was lost");
    }
    printf("save_merge_test: %d failures in 2000 random parties\n", fails);
    return fails != 0;
}
