/* mp5net_save: see mp5net_save.h.  Pure data code: unit-tested on the host without the game (tests/save_merge_test.c). */
#include <stdio.h>
#include <string.h>
#include "mp5net_save.h"

#define BOARDS 9
#define CHARS 8
#define RECORDS 15
#define PRESENTS 60

static struct {
    int active;
    GameStat base;
    u32 played[2];
    u8 chars;
    u16 stars[BOARDS], coins[BOARDS];
} S;

int mp5net_save_active(void) { return S.active; }

void mp5net_save_begin(const GameStat *session_start)
{
    memset(&S, 0, sizeof S);
    memcpy(&S.base, session_start, sizeof S.base);
    S.active = 1;
}

void mp5net_save_note_minigame(int mg_no)
{
    if (!S.active || mg_no < 0 || mg_no >= 64) return;
    S.played[mg_no >> 5] |= 1u << (mg_no & 31);
}

void mp5net_save_note_char(int char_no)
{
    if (!S.active || char_no < 0 || char_no >= CHARS) return;
    S.chars |= (u8)(1u << char_no);
}

void mp5net_save_note_result(int board, int stars_max, int coins_max)
{
    if (!S.active || board < 0 || board >= BOARDS) return;
    if (stars_max > S.stars[board]) S.stars[board] = (u16)(stars_max > 999 ? 999 : stars_max);
    if (coins_max > S.coins[board]) S.coins[board] = (u16)(coins_max > 999 ? 999 : coins_max);
}

void mp5net_save_records_replaced(const u32 *before, const u32 *now)
{
    int i;
    if (!S.active) return;
    for (i = 0; i < RECORDS; i++) if (before[i] != now[i]) S.base.mg_record[i] = now[i];
}

static void add(char *rep, int cap, int *len, const char *name, int a, int b)
{
    char s[48];
    int n;
    if (a < 0) snprintf(s, sizeof s, "%s", name);
    else if (b < 0) snprintf(s, sizeof s, "%s[%d]", name, a);
    else snprintf(s, sizeof s, "%s[%d][%d]", name, a, b);
    n = (int)strlen(s);
    if (!rep || cap <= 0 || *len + n + 2 >= cap) return;
    if (*len) rep[(*len)++] = ' ';
    memcpy(rep + *len, s, (size_t)n);
    *len += n;
    rep[*len] = 0;
}

static u32 clampu(u32 v, u32 max) { return v > max ? max : v; }

int mp5net_save_merge(GameStat *own, const GameStat *end, char *report, int cap)
{
    int changed = 0, len = 0, b, c, i;
    if (report && cap > 0) report[0] = 0;
    if (!S.active) return 0;
#define SET(field, value, name, x, y) do { u32 v_ = (value); if (v_ != (u32)(field)) { (field) = v_; changed++; add(report, cap, &len, name, x, y); } } while (0)
    for (i = 0; i < 2; i++) SET(own->mg_avail[i], own->mg_avail[i] | S.played[i], "mg_avail", i, -1);
    if (end->total_stars > S.base.total_stars) SET(own->total_stars, clampu((u32)own->total_stars + (u32)(end->total_stars - S.base.total_stars), 9999), "total_stars", -1, -1);
    for (b = 0; b < BOARDS; b++) {
        if (end->board_play_count[b] > S.base.board_play_count[b])
            SET(own->board_play_count[b], clampu((u32)own->board_play_count[b] + (u32)(end->board_play_count[b] - S.base.board_play_count[b]), 99), "board_play_count", b, -1);
        for (c = 0; c < CHARS; c++)
            if ((S.chars >> c & 1) && end->board_win_count[b][c] > S.base.board_win_count[b][c])
                SET(own->board_win_count[b][c], clampu((u32)own->board_win_count[b][c] + (u32)(end->board_win_count[b][c] - S.base.board_win_count[b][c]), 99), "board_win_count", b, c);
        if (S.stars[b] > own->board_max_stars[b]) SET(own->board_max_stars[b], S.stars[b], "board_max_stars", b, -1);
        if (S.coins[b] > own->board_max_coins[b]) SET(own->board_max_coins[b], S.coins[b], "board_max_coins", b, -1);
    }
    for (i = 0; i < RECORDS; i++) {   /* keep the better of the two, in the direction the party moved the record */
        u32 a = S.base.mg_record[i], e = end->mg_record[i], o = own->mg_record[i];
        if ((e > a && e > o) || (e < a && e < o)) SET(own->mg_record[i], e, "mg_record", i, -1);
    }
    for (i = 0; i < PRESENTS; i++) if (end->present[i] && !S.base.present[i]) SET(own->present[i], 1, "present", i, -1);
#undef SET
    S.active = 0;
    return changed;
}
