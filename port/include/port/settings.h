/* Party Board's settings queries used by the game sources, for our build (port/runtime/pb_shim.c). */
#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H
#include <stdbool.h>
#include <dolphin.h>
#ifdef __cplusplus
extern "C" {
#endif
bool partyboard_settings_enableTurboKeybind(void);
bool partyboard_settings_skipBootSequence(void);
bool partyboard_settings_unlock_all_minigames(void);
bool partyboard_settings_unlock_bowsers_gnarly_party(void);
#ifdef __cplusplus
}
#endif
#endif
/* aurora's CARD calls take a file type and a game / maker name; ours (port/runtime/card_host.c) does not */
#define CARDSetLoadType(t) ((void)0)
#define partyboard_settings_card_file_type() 0
#define CARDInit(...) (CARDInit)()
