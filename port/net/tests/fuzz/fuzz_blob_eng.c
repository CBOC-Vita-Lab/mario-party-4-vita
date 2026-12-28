/* The board data of another console as mp5net_game.c takes it (412 bytes of the game's board save and 15 records): the real check, the real loader and the functions that
 * use the loaded values as an index or look for something without a limit.  32 bit, as the game.  Built by review_blob_fuzz.sh, which cuts the marked parts out of the
 * sources.  A check that says yes to something the functions cannot take ends in ASan, UBSan or abort(). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game/gamework_data.h"
#include "game/saveload.h"
#include "game/board/main.h"
#include "game/board/player.h"
#define SEAT 4
#define RECORD_N 15
#define PARTY_DATA_SIZE (SL_BOARD_BLOB_SIZE + 4 * RECORD_N)
static void host_log(const char *f, ...) { (void)f; }
static u32 rd32le(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void wr32le(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
#include "../../mp5net_save.c"
static int s_seed, s_guard;
#define BoardRandMod(n) (++s_guard > 100000 ? (abort(), 0) : (int)((s_seed = s_seed * 1103515245 + 12345) >> 16 & 0x7fff) % (n))
#define BoardStarSpaceTypeGet(i) 0
#define BoardSpaceTypeGet(a, b) 0
#define BoardSpaceStarGet(i) (i)
#include "cut.inc"
int blob_size(void) { return PARTY_DATA_SIZE; }
void blob_seed(int n, u8 *out)
{
    int i;
    memset(&GWSystem, 0, sizeof GWSystem); memset(GWPlayer, 0, 4 * sizeof GWPlayer[0]); memset(&GWGameStat, 0, sizeof GWGameStat);
    GWSystem.party = 1; GWSystem.board = n % 6; GWSystem.max_turn = 20; GWSystem.turn = 3; GWSystem.mg_next = 0xFFFF; GWSystem.team = n >= 6;
    for (i = 0; i < 4; i++) {
        GWPlayer[i].character = i; GWPlayer[i].port = i; GWPlayer[i].space_curr = 5 + i; GWPlayer[i].space_prev = -1; GWPlayer[i].space_next = -1; GWPlayer[i].team = i & 1;
        GWPlayer[i].items[0] = GWPlayer[i].items[1] = GWPlayer[i].items[2] = BOARD_ITEM_NONE;
    }
    if (party_data_get(out, PARTY_DATA_SIZE) != PARTY_DATA_SIZE) abort();
}
/* 1: taken */
int blob_run(const u8 *d, int n)
{
    static u8 again[PARTY_DATA_SIZE];
    GameStat own, end;
    char rep[512];
    int i, ok = party_data_check(d, n) == 0;
    memset(&GWGameStat, 0, sizeof GWGameStat);
    mp5net_save_begin(&GWGameStat);
    if ((party_data_set(d, n) == n) != ok) abort();
    if (!ok) return 0;
    if (party_data_get(again, sizeof again) != PARTY_DATA_SIZE || party_data_check(again, sizeof again) != 0) abort();   /* what it hands on is taken too */
    for (i = 0; i < 4; i++) {
        const int m = BoardPlayerSameTeamFind(i);
        if (GWPlayerCfg[i].character < 0 || GWPlayerCfg[i].character > 7 || GWPlayerCfg[i].pad_idx < 0 || GWPlayerCfg[i].pad_idx > 3) abort();
        if (GWSystem.team && (m < 0 || m > 3)) abort();
        mp5net_save_note_char(GWPlayerCfg[i].character);
        mp5net_save_note_result(GWSystem.board, GWPlayer[i].stars_max - GWPlayer[i].handicap, GWPlayer[i].coins_max);
    }
    mp5net_save_note_minigame((s16)GWSystem.mg_next);
    s_guard = 0; s_seed = d[0] + 1;
    GWSystem.star_flag |= 1 << GWSystem.star_pos;   /* BoardSpaceStarMove: the star is bought */
    if (GWSystem.star_flag != 0xFF) BoardSpaceStarGetNext();
    /* the player's own save takes over only what is allowed */
    memset(&own, 0, sizeof own); end = GWGameStat;
    mp5net_save_merge(&own, &end, rep, sizeof rep);
    for (i = 0; i < 9; i++) if (own.board_max_stars[i] > 999 || own.board_max_coins[i] > 999 || own.board_play_count[i]) abort();
    for (i = 0; i < 15; i++) if (own.mg_record[i]) abort();   /* a record that came with board data is not this player's */
    return 1;
}
