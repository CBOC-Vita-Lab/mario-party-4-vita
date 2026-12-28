/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mario Party 4 (Vita) start-up, waiting and message screens: the portable part (pixels only, no Vita or host calls), so the host harness
 * (port/tools/titleart/build_ui_host_test.sh) draws the very same pictures the console shows.  Two looks (docs/LOOK.md): our own party picture and
 * lettering until the player's disc is readable, then the game's own message window, font, star, hand and pictures from that disc.  Nothing of the
 * game is stored here or in the package.  Vita side: boot_vita.c. */
#ifndef MP5_VITA_BOOT_H
#define MP5_VITA_BOOT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOOTUI_W 960
#define BOOTUI_H 544

/* which of the two requirements the BUI_ERR_NEED_OC screen names: bit 0 = PSVshellPlus, bit 1 = CapUnlocker (set before the error is raised) */
void bootui_set_oc_missing(int bits);
/* the 6-character game ID of a wrong disc ("GMPP01"), shown by the BUI_ERR_WRONG_REV screen */
void bootui_set_disc_id(const char* id);
/* non-zero on Asian-region Vitas where Circle confirms and Cross cancels: swaps 0/1 button glyphs */
void bootui_set_circle_enter(int on);

typedef enum BootUiErr {
    BUI_ERR_NONE = 0,
    BUI_ERR_NO_DISC,        /* no disc image / game folder found */
    BUI_ERR_BAD_DISC,       /* a file is there but it is not a Mario Party 4 disc image */
    BUI_ERR_WRONG_REV,      /* a GameCube disc of another game or region: the ID found is set with bootui_set_disc_id; the right one is GMPE01 (USA) */
    BUI_ERR_SAVE,           /* the save folder cannot be written */
    BUI_ERR_NO_AUDIO,       /* the sound output could not be opened */
    BUI_ERR_NO_COMPILER,    /* libshacccg.suprx missing and no shader pack: graphics cannot be prepared */
    BUI_ERR_OUT_OF_MEMORY,
    BUI_ERR_NEED_OC,        /* PSVshellPlus (500 MHz CPU / 222 MHz GPU) and/or CapUnlocker (4th core) missing: a one-time recommendation; X = Play, O = Exit */
    BUI_ERR_DISC_READ,      /* the disc image stopped answering during play (after 8 retries, about 9 s): X = Try again, O = Exit; nobody answering = Exit */
    BUI_ERR_FATAL,          /* anything else that stops the game (detail line = the game's message) */
    BUI_ERR_SAFE_START,     /* a notice, not an error: this start is a Safe Start (launch_guard.h); detail = why and what is off; X/A = Start, O = Exit */
    BUI_ERR_STUCK,          /* P5: start-up / loading made no progress for minutes: X = keep waiting (the clock starts again), O = Exit */
    BUI_ERR_FREEZE,         /* test builds: L+R+SELECT was held 3 s: X = keep playing, O = close the game; a note is in the log */
    BUI_ERR_DISC_TRUNCATED, /* the right disc image, but the copy stopped early (the last file of its file table ends past the end of the file): copy it again */
    BUI_ERR_DISC_DAMAGED,   /* the disc image opened, but a part of it does not decode / read back (a damaged download or copy): copy it again; Exit only */
    BUI_ERR_SAVE_READ,      /* the save cannot be read right now (card_host.c): X = Try again, O = Exit; nobody answering = Exit; nothing was changed */
    BUI_ERR_SAVE_OLDER,     /* the last save is damaged, the one before it would be used: X = Continue, O = Exit (nothing changed); nobody = Exit */
    BUI_ERR_SAVE_BAD,       /* a save is damaged and there is no other copy: X = Continue, O = Exit; nobody = Exit */
    BUI_ERR_COUNT
} BootUiErr;

/* The boot stages the progress bar walks through. */
typedef enum BootUiStage {
    BUI_STAGE_START = 0,
    BUI_STAGE_DISC,         /* mounting the disc image */
    BUI_STAGE_GRAPHICS,     /* vitaGL + shader pack */
    BUI_STAGE_SHADERS,      /* compiling shaders the pack does not have (first start only) */
    BUI_STAGE_GAME,         /* the game's own start-up */
    BUI_STAGE_FILES,        /* disc-cache warm-up */
    BUI_STAGE_READY,
    BUI_STAGE_COUNT
} BootUiStage;

/* ---- progress model (pure) ---- */
typedef struct BootUiProgress {
    float base, cap, tau;   /* where the bar is anchored, where this stage ends, how fast it creeps there (s) */
    double anchor_s;
    float shown;            /* eased value, never decreasing */
    double shown_s;
    int stage;
    int finished;
} BootUiProgress;

void bootui_progress_init(BootUiProgress* p, double now_s);
void bootui_progress_stage(BootUiProgress* p, double now_s, int stage);                 /* a stage begins: anchors the bar at the end of the previous one */
void bootui_progress_fraction(BootUiProgress* p, double now_s, float f);                /* an honest fraction of the current stage (0..1) lifts the target */
void bootui_progress_finish(BootUiProgress* p, double now_s);
float bootui_progress_value(BootUiProgress* p, double now_s);                          /* 0..1, monotonic */
const char* bootui_stage_label(int stage);                                              /* "Opening the game disc", ... */

/* ---- art ---- */
/* The game's look, from the player's disc.  `f` = data/win.bin; returns 1 when everything in it was usable, else our own look stays.  Any thread. */
int bootui_set_disc_win(const uint8_t* f, uint32_t size);
int bootui_has_disc_look(void);
/* `f` = data/title.bin (or its first 1.1 MB): draws the game's title picture for one place (the same four as bootui_draw_party) into out, bytes R, G, B, 255.
 * 1 = done.  The unpacked pictures are kept for the next call; f = NULL lets go of them. */
int bootui_compose_title(const uint8_t* f, uint32_t size, int where, uint32_t* out);
/* That picture for the start screen: a malloc block, taken over (NULL drops one not used yet).  Any thread. */
void bootui_give_title(uint32_t* rgba);
/* Our own party picture.  where: 0 start screen / pic0 (960x544), 1 LiveArea background (840x500), 2 gate (280x158), 3 bubble (128x128),
 * 4 like 0 without the name (behind messages). */
void bootui_draw_party(uint32_t* px, int w, int h, int where);
/* The start is over (screen thread): frees what only the start needed and prepares the waiting picture. */
void bootui_boot_done(void);

/* ---- the setup panel (mode 2): a title, a few lines, an optional bar, an optional choice list and up to three button prompts.  Used by the
 * "Prepare the disc for faster loading" screen (disc/mp5_dprep.c fills it, boot_ctl.c shows it). ---- */
#define BOOTUI_PANEL_LINES 7
typedef struct BootUiPanel {
    int accent;                 /* 0 gold (a question), 1 red (a problem), 2 green (done) */
    char title[96];
    char line[BOOTUI_PANEL_LINES][112];
    int nlines;
    float progress;             /* 0..1 draws the bar with bar_text under it; < 0 no bar */
    char bar_text[80];
    char opt[3][64];            /* a choice list (the cursor is `sel`) */
    int nopt, sel;
    int btn_glyph[3];           /* 0 cross, 1 circle, 2 triangle */
    char btn_label[3][48];
    int nbtn;
} BootUiPanel;

/* ---- one picture ---- */
typedef struct BootUiModel {
    int mode;                   /* 0 start / waiting screen, 1 message (`err`), 2 setup panel (`panel`) */
    const BootUiPanel* panel;   /* mode 2 */
    double t;                   /* seconds, drives everything that moves */
    float progress;             /* 0..1: a row of ten stars fills up; < 0: a wait of unknown length (three hopping stars) */
    const char* label;          /* words in a small window; NULL = none (the usual case) */
    const char* sub;            /* a second line for them */
    int hint;                   /* show "this is taking a little longer" instead of the label */
    const char* hint_text;      /* other words for it, or NULL */
    int fade;                   /* 0 none .. 255 gone */
    int fade_white;             /* fade to white, not black: the game holds a white wipe */
    int err;                    /* BootUiErr for mode 1 */
    const char* detail;         /* a file name or the game's message; shown only where it helps the player */
    int can_continue;           /* messages: [X] goes on, [O] exits; else [X] exits */
    int report;                 /* messages: 0 no report offered, 1 [triangle] Send report is offered, 2 the report was saved on the card, 3 it could not be saved */
} BootUiModel;

/* Draws the whole picture (BOOTUI_W x BOOTUI_H, 0xAABBGGRR) into px.  Call once per shown picture: windows open and pictures melt by the count of calls. */
void bootui_compose(uint32_t* px, const BootUiModel* m);

/* The same pieces for the start-up Settings (settings_screen.c), so that everything before the game has one look.  Only while the boot screen's thread is
 * not running.  Text lines are 30 pixels high (y = top); style: 0 body, 1 title, 2 note; '~' switches the highlight colour.  which: 0 confirm, 1 cancel, 2 triangle. */
void bootui_ui_begin(uint32_t* px);                                                      /* the picture behind */
float bootui_ui_open(int key);                                                           /* how far window `key` has opened (1 = stands); call once per picture */
void bootui_ui_window(uint32_t* px, float cy, float w, float h, float open);             /* centred on x = 480 */
float bootui_ui_text_w(const char* s, int style);
void bootui_ui_text(uint32_t* px, float x, float y, const char* s, int style, float alpha);
void bootui_ui_button(uint32_t* px, float cx, float cy, int which);
void bootui_ui_star(uint32_t* px, float cx, float cy, float scale, int lit);             /* levels are a row of stars */
void bootui_ui_hand(uint32_t* px, float x, float cy);                                    /* marks the chosen row whose text starts at x */

/* The screen's text, for tests and the console log. */
const char* bootui_err_title(int err);
const char* bootui_err_body(int err);                  /* '|' separates lines */
const char* bootui_slow_hint(void);

#ifdef __cplusplus
}
#endif
#endif
