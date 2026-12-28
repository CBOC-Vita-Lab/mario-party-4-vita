# Mario Party 4 for PS Vita & PS TV

**The GameCube party, now in your hands.** Mario Party 4 runs natively on your PS Vita and PS TV, with a sharp `960×544` widescreen picture, PlayStation buttons and room for four players. No emulator and no streaming: this is the game's own code, rebuilt for the Vita.

![Mario, Luigi, Peach and Yoshi in Cheep Cheep Sweep, running on a PS Vita](store/screenshots/cheep-cheep-sweep.png)

**[Download the latest version](../../releases/latest)** · [Install guide](INSTALL.md) · [Controls](CONTROLS.md) · [Settings](SETTINGS.md) · [Multiplayer](MULTIPLAYER.md) · [What's new](CHANGELOG.md)

You'll need your own copy of the game: *Mario Party 4*, GameCube, USA (`GMPE01`).

| | |
|:---:|:---:|
| ![Toad's Midway Madness](store/screenshots/toads-midway-madness.png)<br>**Toad's Midway Madness** | ![Boo's Haunted Bash](store/screenshots/boos-haunted-bash.png)<br>**Boo's Haunted Bash** |
| ![Pair-a-sailing](store/screenshots/pair-a-sailing.png)<br>**Pair-a-sailing** | ![Bowser's Bigger Blast](store/screenshots/bowsers-bigger-blast.png)<br>**Bowser's Bigger Blast** |
| ![Slime Time](store/screenshots/slime-time.png)<br>**Slime Time** | ![Long Claw of the Law](store/screenshots/long-claw-of-the-law.png)<br>**Long Claw of the Law** |

*Every picture on this page was captured on a real PS Vita.*

---

## Why You'll Like It

- **The whole game, on the go.** Party Mode, Story Mode, Mini-Game Mode and the Extra Room, with all their boards and minigames.
- **Real widescreen.** Boards and minigames fill the Vita's screen at its own `960×544`, with smooth edges and sharp text. Prefer the original 4:3? It's one switch away.
- **Made to feel at home.** Button pictures match the PlayStation layout you pick, a tap starts the game, and the LiveArea wears your own disc's title picture.
- **Your disc, as it is.** ISO, GCM, RVZ, WIA, GCZ, CISO, NKit or an extracted folder. Copy it over: no PC conversion, no renaming.
- **Controls your way.** Standard, Nintendo-style or fully custom buttons, D-pad and stick tuning. Or just tap: characters, boards, items and menu lines answer to your finger.
- **Less waiting, more party.** Speed up the computer's turns, start from your last party's setup, and restart a minigame in Free Play.
- **Unlock Everything.** One switch opens every board, minigame and level, and your own progress stays in your save.
- **Safer saves.** A copy of your previous save is always kept.

## Play Together

![Party Mode asks how you want to play: on this Vita, Same Wi-Fi, Online or Nearby](store/screenshots/ways-to-play.png)

**On one console,** up to four people can play, and the computer fills the empty seats.

**Between consoles (beta),** each player uses their own Vita or PS TV:

- **Same Wi-Fi:** host a room and your friends pick it from a list.
- **Online:** jump into an open room, or share a code with friends. You choose a name; there's no email or password.
- **Nearby:** Vita to Vita, without a router.

If someone drops out, the computer plays for them and the party goes on. Playing between consoles is new and has mostly been tested on a PC, so expect a few surprises, and please [tell us](../../issues) about them. Details: [Multiplayer](MULTIPLAYER.md).

## What To Expect

| | |
|---|---|
| **With both speed plugins** | 60 pictures a second on boards, in menus and in minigames in our tests. A change of scene can cost a short moment |
| **Without them** | Most of the scenes we tested still ran at 60; one busy minigame dropped to 30 for a few seconds |
| **Picture** | `960×544` in 16:9 with smooth edges |
| **First visits** | The first time you see a new effect it may look plainer, or cause a short hitch. After that it's ready |
| **Saves** | Normal GameCube save files that you can back up, or bring over from Dolphin |

*Measured on a PS Vita. The speed plugins are PSVshellPlus (500 MHz) and CapUnlocker (fourth core); both are optional and not included.*

A few things are still being worked on: see [Known Issues](KNOWN-ISSUES.md).

## Install

You need:

- a Vita or PS TV with custom firmware and VitaShell, with **Enable Unsafe Homebrew** turned on;
- your own **Mario Party 4, GameCube, USA** (`GMPE01`);
- `libshacccg.suprx` in `ur0:data/` (many homebrew-ready Vitas already have it);
- about 1.5 GB of free space for an ISO, or 0.5 GB for an RVZ.

Then:

1. Download **[Mario-Party-4-Vita.vpk](../../releases/latest/download/Mario-Party-4-Vita.vpk)**, copy it to your Vita and install it with VitaShell.
2. Copy your disc image to `ux0:data/mp4/`. The file name doesn't matter.
3. Start Mario Party 4 from the LiveArea. It checks everything and tells you if something is missing.

The [install guide](INSTALL.md) has the details. **Stuck at start?** Hold **L + R** while the game launches for a Safe Start.

## Playing

- **Cross** confirms; **Circle** cancels.
- Move with the **left stick** or the **D-pad**.
- **Select** is the GameCube's Z button: the map on a board, practice on a minigame's instruction screen.
- **Start** pauses.

![Vita Settings, inside the game](store/screenshots/vita-settings.png)

To change the picture, controls or sound, open the **Option Room** and choose the first station, or pick **Vita Settings** on a pause screen. [All settings](SETTINGS.md).

## Download Contents

| File | What it is |
|---|---|
| `Mario-Party-4-Vita.vpk` | The game app. Install it with VitaShell. |
| `Mario-Party-4-Vita-install.zip` | The VPK plus the guides, checksums ([how to check](docs/CHECK-DOWNLOAD.md)) and the full source. |

## For Developers

[Building for Vita](docs/BUILDING.md) · [Technical notes](docs/TECHNICAL.md) · [Source record](docs/SOURCE.md) · [Privacy](PRIVACY.md)

## Credits

Built with AI agents (Claude), directed by a human, and published as **CBOC-Vita**. It stands on the [mariopartyrd](https://github.com/mariopartyrd/marioparty4) decompilation, Party Board and other open projects: see [CREDITS.md](CREDITS.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This is an unofficial fan project, not affiliated with Nintendo, Hudson Soft or Sony. No game files are included; you supply your own. The screenshots show the original game, whose characters and artwork belong to their owners.
