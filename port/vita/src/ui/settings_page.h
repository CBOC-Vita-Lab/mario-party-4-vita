/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game Settings page (V2b), built from the game's own window system so it looks like the other menus. */
#ifndef MP5_SETTINGS_PAGE_H
#define MP5_SETTINGS_PAGE_H
#ifdef __cplusplus
extern "C" {
#endif
/* Opens the page and returns when the player leaves it.  Call from a Hudson process (it sleeps with HuPrcVSleep). Writes config.ini when something changed. */
void mp5_settings_page_run(void);
/* Applies the stored volumes to the sound system (call after the sound system started and after a change) */
void mp5_settings_apply_audio(void);
#ifdef __cplusplus
}
#endif
#endif
