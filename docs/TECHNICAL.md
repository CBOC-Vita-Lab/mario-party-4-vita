# Technical Notes

For developers and testers. Player guides are at the top of the repository; nothing here is needed to play.

## Overview

A native port of the USA GameCube disc (`GMPE01`), built from the community decompilation. The game's C code is compiled for the Vita's ARM CPU; there is no PowerPC emulation or recompilation.

| Piece | How |
|---|---|
| Graphics | The game's GX command stream is decoded by a front end (`port/gx/vgx`) and drawn by a `sceGxm` back end (`port/gxm`) at 960×544 with 2x or 4x MSAA, chosen by how heavy the scene measures |
| Shaders | GX TEV states become generated shaders. A precompiled pack ships in the VPK (`app0:shaders/mp5_gxp.pack`). Others are compiled on the console through `libshacccg.suprx` on a background thread and cached in `shader_cache.gxc`. Until one is ready, a stand-in is used or the draw is left out |
| Sound | MusyX mixing at 32 kHz, resampled to 48 kHz or sent as it is, through `SceAudio` |
| Movies | An own THP decoder (`port/thp`) |
| Disc | `port/vita/src/disc`: ISO, GCM, NKit ISO, CISO, GCZ, WIA and RVZ (zstd, LZMA, LZMA2, bzip2) are read directly, with a block cache and a reader thread |
| Pacing | One logic step per 60 Hz refresh. A late game still runs the whole step but leaves its picture undrawn (`port/include/port/skip_draw.h`). Everything that changes game state runs either way |
| Fast computer turns | Two logic steps in one refresh, the second one undrawn (`port/include/port/play_options.h`). The game takes the same steps as at normal speed. A step that overruns its refresh gets no second one. The game goes back to normal speed when a person has something to do in a computer's turn |
| Network | Delay-based lockstep with state checksums (`port/net`) |

Title ID `MP4V00001`, `APP_VER` `01.00`. The app needs unsafe homebrew because of the shader compiler and the clock profile.

## Threads And Cores

| Core | Main users |
|---|---|
| 0 | Game thread |
| 1 | GXM back end |
| 2 | GX front end, audio mixer, disc reader |
| 3 (system core, only with CapUnlocker) | Vertex decoding and draw finishing, skinning, audio output, movie decoding |

A probe checks at launch that the fourth core can be used. Without it, its work goes to cores 1 and 2. The table is in `port/vita/src/vita_cores.cpp`.

## Clocks

The game asks for CPU 500 MHz, GPU 222, bus 222 and crossbar 166. With PSVshellPlus it writes `ur0:data/PSVshell/profiles/MP4V00001` and restarts itself once so that the profile takes effect. **Clock Speed = System** stops this, but does not delete an existing profile.

## Files In `ux0:data/mp4/`

| File | Contents |
|---|---|
| `config.ini` | Settings. Only values that differ from the default; removed when everything is default |
| `config.txt` | Optional overrides, written by hand (below) |
| `log.txt`, `log.txt.prev` | Log of this run and the one before, up to 128 KiB. Holds the `build`, `psvshell:`, `clocks:` and `core3:` lines |
| `log.txt.crash` | Log kept after a run that ended badly |
| `save/slotA/MARIPA4BOX0.gci` to `MARIPA4BOX2.gci` | The memory card files, one for each of the game's boxes, with `.bak` (previous save) and `.bad` (a damaged one that was set aside) |
| `shader_cache.gxc` | Shaders compiled on this console |
| `reports/` | Saved problem reports, `q0.rep` to `q7.rep` |
| `online/online.dat` | Online account token |
| `launch_guard.txt` | Tracks failed starts for Safe Start |

## Config Switches

### `config.txt` in a release build

One `key=value` per line. A release build reads these keys only and ignores all others:

| Key | Purpose |
|---|---|
| `disc_iso=<file>`, `disc_root=<folder>` | Use this disc image or extracted folder |
| `core3=0` | Don't use the fourth core |
| `MP5_ARM_MHZ=<n>` | CPU clock to ask for and to expect in the start-up check (default `500`) |
| `MP5_REQUIRE_OC=0` | Skip the start-up warning about clocks and the fourth core |
| `MP5_SAFE_START=1` or `0` | Force Safe Start on or off |
| `MP5_BOOT_SLOW_S`, `MP5_BOOT_STUCK_S` | Seconds before the loading screen shows its "slow" (45) and "stuck" (240) hints |
| `MP5_KEEP_AWAKE=1` | Keep the console awake during long waits |
| `MP5_ART_SOURCE=generic` | Keep the port's own start-up and LiveArea pictures instead of making them from your disc |
| `lang` | Reserved |

### `config.ini` keys

What each setting does is in [SETTINGS.md](../SETTINGS.md). Only values that differ from the default are written.

| Setting | Key | Values (default first) |
|---|---|---|
| Control Layout | `control_layout` | `standard`, `nintendo`, `custom` |
| Stick Sensitivity, Stick Dead Zone | `stick_sensitivity`, `deadzone` | 1–10 (5), 1–10 (3) |
| Vibration, D-pad Moves | `vibration`, `dpad_moves` | on, `off` |
| Rear Touch | `rear_touch` | off, `z`, `lr` |
| Extra Controllers | `extra_pads` | auto, `mirror`, `own` |
| Touch Screen | `touch_shortcuts` | on, `off` |
| Frame Counter, Ping Display | `performance_overlay`, `ping_display` | see `port/config/mp5_settings.c` |
| Volumes | `music_volume`, `sfx_volume` | 1–10 (10) |
| Everything else | `audio_output`, `aspect`, `hud_position`, `movie_mode`, `zoom`, `screen_size`, `anti_aliasing`, `autoq`, `sharp_text`, `calm_distance`, `clear_shadows`, `performance_mode`, `clock_profile`, `fourth_core`, `speed_check`, `connection`, `input_delay`, `unlock_everything`, `computer_turns`, `party_setup`, `screen_shake` | the list is in `port/config/mp5_settings.c`; `port/config/tests/audit_settings_keys.py` prints every key with its values |

### Development builds

A development build reads any key from `config.txt`, and passes `MP5_*`, `MELEE_*` and `GXV_*` keys on as environment variables. Symbols and switches keep the prefix `MP5_` of the platform layer, which this port shares with the Mario Party 5 port.

## Safe Start And The Watchdog

- **Safe Start** (L + R at launch, or automatic after a launch that failed) turns the speed-ups and extras off for one launch.
- **Watchdog:** when no new picture has come for four minutes, the game asks whether to keep waiting, exit or save a report. Development builds can also ask at once (L + R + Select for 3 seconds).

## Network

- **Lockstep:** every console runs the whole game and exchanges button inputs, plus state checksums. The computer players run the same way on every console.
- **Drops:** a waiting banner appears after 0.5 s, "connection lost" after 1.5 s, and a Leave option after 3 s. After a 20 s timeout the remaining consoles agree on a frame and give the seat to the computer. The next player takes over from a host that drops.
- **Resync and rejoin:** if checksums differ, or a dropped console asks to come back, the acting host's board data is exchanged at the next turn boundary. This only exists on boards. A failed exchange can end the party.
- **Same Wi-Fi:** UDP port 24505. **Nearby:** ad hoc group `MP4VITA1`.
- **Encryption between consoles:** X25519 and XChaCha20-Poly1305. A room passcode is mixed into the key.
- **Online:** HTTPS (Mbed TLS) to `https://mp4.psvita.dev`, a Cloudflare Worker with a Durable Object. Direct connections use UPnP, NAT-PMP, STUN and hole punching, with a TURN relay as fallback. Sign-up uses a short proof of work, and the server stores a SHA-256 of the account token.
- **Reports from Settings** are only queued on the memory card unless the build sets `MP5_REPORT_ONLINE_LIVE=1`. The default is 0.

## Source Layout

| Folder | Contents |
|---|---|
| `src/`, `include/`, `config/` | The decompiled game. Port changes are behind `TARGET_PC`, `TARGET_VITA` or `BYTESWAPPING` |
| `port/runtime`, `port/sdk` | OS, memory, disc, pad and video services that the game calls |
| `port/gx`, `port/gxm` | GX front end and `sceGxm` back end |
| `port/audio`, `port/thp` | Sound and movies |
| `port/net` | Lockstep engine, transports, multiplayer screens |
| `port/config` | Settings and reworded messages |
| `port/vita` | Platform layer, start-up screens, shader pack, LiveArea, release tools |
| `port/host`, `port/tests` | PC test build and tests (see `port/README.md`) |

## Version 1.0 Changes

The first release. The engineering list:

- The game code builds natively for ARM, with byte-swapped asset loading and coroutine processes.
- `sceGxm` renderer. Meshes that do not change go straight from the game's model data to prepared vertex buffers (`src/game/hsfdirect.inc`).
- The drawing code runs beside the game code; hooks that rewrite vertices hand the renderer copies (`port/include/port/quiet_hook.h`).
- Undrawn steps for scenes that miss a refresh.
- Precompiled shader pack, background compiles and an on-card shader cache.
- The compiler was given a profile of 16 scenes (GCC PGO). The profile is not part of the source; a build without it plays the same, a little slower.
- In the minigame with the Cheep Cheep pond (`m434`) the view through the water is drawn anew for every second picture.
- 16:9 in every scene, with score placement, movie scaling and zoom.
- Reworded messages, PlayStation button pictures, and start-up and LiveArea pictures made on the console from the player's disc.
- Touch to choose: every menu reports where its entries stand (`port/include/port/touch_pick.h`), and a tap becomes stick and button presses of the player's own pad (`port/runtime/touch_pick.c`), so sounds, refusals and multiplayer sessions work as with buttons.
- Direct reading of seven disc image formats, and conversion to a plain ISO on the console.
- Atomic saves with a backup.
- Computer players' turns at up to twice the speed, party setup from the last choices, camera shake switch, Restart and Quit for Free Play.
- Lockstep multiplayer over Same Wi-Fi, ad hoc and the internet, with host migration, resync and rejoin.
- Start-up checks, Safe Start and local problem reports.
