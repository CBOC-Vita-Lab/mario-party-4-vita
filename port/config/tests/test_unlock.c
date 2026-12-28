/* Unlock Everything (runtime/unlock_all.c) against the game's own gamework.c: reads count as unlocked while the setting is on, the player's flags never change,
 * what is earned meanwhile stays, a network session is left alone.  Run: unlock_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "game/gamework.h"
#include "game/gamework_data.h"
#include "port/settings.h"
#include "mp5_settings.h"
#undef assert
#define assert(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define MG(i) (401 + (i))

static int s_session;
int host_card_session_active(void) { return s_session; }

static int count(void) { int i, n = 0; for (i = 0; i < 64; i++) n += GWMGAvailGet(MG(i)) != 0; return n; }
int main(void)
{
    static GameStat g0;
    int i;
    unlink("/tmp/mp5_test_unlock.ini"); mp5s_set_path("/tmp/mp5_test_unlock.ini"); mp5s_load();
    memset(&GWGameStat, 0, sizeof GWGameStat);
    GWMGAvailSet(MG(3)); GWMGAvailSet(MG(47));
    /* Off: exactly the flags */
    for (i = 0; i < 64; i++) assert(!!GWMGAvailGet(MG(i)) == (i == 3 || i == 47));
    assert(!partyboard_settings_unlock_all_minigames() && !partyboard_settings_unlock_bowsers_gnarly_party());
    g0 = GWGameStat;
    /* On: everything reads as unlocked, at once, and not one byte of the player's data changes */
    mp5s_set(MP5S_UNLOCK, 1);
    assert(count() == 64 && partyboard_settings_unlock_all_minigames() && partyboard_settings_unlock_bowsers_gnarly_party());
    assert(!memcmp(&g0, &GWGameStat, sizeof g0));
    /* earned while it is on: kept */
    GWMGAvailSet(MG(40)); GWGameStat.open_w06 = 1;
    /* a network session keeps its own rule */
    s_session = 1; assert(count() == 3 && !partyboard_settings_unlock_all_minigames() && !partyboard_settings_unlock_bowsers_gnarly_party()); s_session = 0;
    mp5s_set(MP5S_UNLOCK, 0);
    assert(count() == 3 && GWMGAvailGet(MG(40)) && GWGameStat.open_w06 && !GWGameStat.veryHardUnlock);
    puts("unlock everything ok"); return 0;
}
