/* mp5net_save: the end-of-party save merge.
 * During an online / Same Wi-Fi party the game runs on a BUILT session GWGameStat (everything unlocked, the host's party options) and writes to no card.  When the
 * party is over each console puts its own GWGameStat back and applies ONLY the earnings listed here; every other field stays as it was:
 *   - minigames played this party               -> mg_avail bit (the minigame is unlocked in the console's own save)
 *   - stars collected this party                -> total_stars
 *   - the party counts as a play                -> board_play_count[board]
 *   - a win of a character this console's own seats played -> board_win_count[board][character]
 *   - the best of this console's own players    -> board_max_stars[board], board_max_coins[board]
 *   - minigame records the party beat           -> mg_record[i] (the direction is read from how the party moved it)
 *   - presents won in minigames                 -> present[i]
 * Not touched: language, sound, rumble, party / story options, custom pack, unlock flags other than the above, the continue flags. */
#ifndef MP5NET_SAVE_H
#define MP5NET_SAVE_H
#include <dolphin.h>
#include "game/gamework_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/* start of a party: remember the session GWGameStat as the baseline (what "nothing earned yet" looks like) */
void mp5net_save_begin(const GameStat *session_start);
/* a minigame was entered (GWSystem.mg_next: index into mgInfoTbl, which is the mg_avail bit); idempotent */
void mp5net_save_note_minigame(int mg_no);
/* a character was played by one of this console's own seats (0..7) */
void mp5net_save_note_char(int char_no);
/* one of this console's own players finished the party on `board` with these bests */
void mp5net_save_note_result(int board, int stars_max, int coins_max);
/* merge the earnings of the party (session_end = the session GWGameStat as the party left it) into `own`.  Returns the number of fields changed;
 * `report` (may be NULL) receives a short list of what changed, e.g. "mg_avail[1] board_play_count[3]". */
int mp5net_save_merge(GameStat *own, const GameStat *session_end, char *report, int cap);
/* The records of the party came from another console (a repair, a rejoin, a party that goes on): where they replace this console's, they are what later play is measured
 * from.  So nothing that only another console sent gets into this console's own save. */
void mp5net_save_records_replaced(const u32 *before, const u32 *now);
int mp5net_save_active(void);

#ifdef __cplusplus
}
#endif
#endif
