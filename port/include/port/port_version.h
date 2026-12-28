/* Party Board's version query, for our build: one executable = one region (USA), revision from VERSION. */
#ifndef PORT_PORT_VERSION_H
#define PORT_PORT_VERSION_H
#include "version.h"
#include "port/game_id.h"
#define partyboard_version_get_version() (VERSION)
#define partyboard_version_is_pal() (VERSION_PAL)
#define partyboard_version_is_usa() (VERSION_ENG)
#define partyboard_version_is_ntsc() (VERSION_NTSC)
#define partyboard_version_get_game_name() (GAME_DISC_ID_CODE)
#define partyboard_version_get_company() (GAME_DISC_MAKER)
#endif
