/* Save data of Mario Party 4 (Party Board's field list, CC0): the file holds the GameCube's structs, swapped here in place. */
#include <cstddef>
#include <cstdint>

#include "port/byteswap.h"

/* save data: the images in the save file are the GameCube structs */
static_assert(sizeof(SystemState) == 0xDC && offsetof(SystemState, board_data) == 0x10 && offsetof(SystemState, mg_next) == 0x34
    && offsetof(SystemState, flag) == 0x3A && offsetof(SystemState, unk_6A) == 0x6A, "SystemState layout");
static_assert(sizeof(PlayerState) == 0x30 && offsetof(PlayerState, space_curr) == 0xC && offsetof(PlayerState, coins) == 0x1C
    && offsetof(PlayerState, stars) == 0x2A, "PlayerState layout");
static_assert(sizeof(GameStat) == 0x118 && offsetof(GameStat, create_time) == 8 && offsetof(GameStat, mg_record) == 0x20
    && offsetof(GameStat, board_max_stars) == 0xAE && offsetof(GameStat, present) == 0xD2 && offsetof(GameStat, story_pause) == 0x10F, "GameStat layout");

namespace {
template <typename T> void sw(T &v)
{
    unsigned char *p = reinterpret_cast<unsigned char *>(&v), t;
    for (size_t i = 0, j = sizeof(T) - 1; i < j; i++, j--) { t = p[i]; p[i] = p[j]; p[j] = t; }
}
template <typename T> void sw_n(T *v, int n)
{
    for (int i = 0; i < n; i++) sw(v[i]);
}
}

extern "C" {

void byteswap_gamestat(GameStat *src)
{
    sw(src->unk_00);
    sw(src->total_stars);
    sw(src->create_time);
    sw_n(src->mg_custom, 2);
    sw_n(src->mg_avail, 2);
    sw_n(src->mg_record, 15);
    sw_n(src->board_max_stars, 9);
    sw_n(src->board_max_coins, 9);
}

void byteswap_systemstate(SystemState *src)
{
    sw(src->bitfield2);
    sw(src->block_pos);
    sw(src->mg_next);
    sw(src->mg_type);
    sw(src->unk_38);
}

void byteswap_playerstate(PlayerState *src)
{
    sw(src->bitfield1);
    sw(src->bitfield3);
    sw(src->space_curr);
    sw(src->space_prev);
    sw(src->space_next);
    sw(src->space_shock);
    sw(src->coins);
    sw(src->coins_mg);
    sw(src->coins_total);
    sw(src->coins_max);
    sw(src->coins_battle);
    sw(src->coin_collect);
    sw(src->coin_win);
    sw(src->stars);
    sw(src->stars_max);
}

} /* extern "C" */
