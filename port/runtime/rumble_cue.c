/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Five minigames (m428, m442, m455, m456, m459) give their cue by shaking the controller when the Rumble option is On, and draw
 * "!!" marks when it is Off.  A handheld Vita has no motor, so the game gets "Off" unless a pad that can shake is connected and
 * Settings > Vibration is On.  Network session: always the marks, so that every console runs the same code and sees the same cue. */
#include "../config/mp5_settings.h"

extern int host_card_session_active(void);          /* card_host.c: a network session is running */
int mp5_padmap_has_motor(void) __attribute__((weak)); /* vita/src/pad_map.c; absent on the host */

int PortRumbleFlag(int game_option)
{
    if (!game_option || host_card_session_active()) return 0;
    if (mp5s_get(MP5S_VIBRATION) != 0) return 0;
    if (mp5_padmap_has_motor && !mp5_padmap_has_motor()) return 0;
    return game_option;
}
