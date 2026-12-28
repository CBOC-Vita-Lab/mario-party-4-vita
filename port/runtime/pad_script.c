/* MP5 host runtime: scripted GameCube pads (port/tests/*.pad) + overlay tracking.
 *
 * Script language (one command per line, '#' starts a comment, commands run in order and block while they wait):
 *   wait N                      wait N frames
 *   at FRAME [HEX|BTNS] [sx sy] legacy absolute form "frame hexbuttons [stickx sticky]": wait until FRAME, set the state
 *   press BTNS [hold N] [gap N] press the buttons (A+START ...) for N frames (default 5), release, wait gap frames (default 9)
 *   hold BTNS N                 hold the buttons N frames, then release
 *   release                     release everything now
 *   stick X Y [N]               main stick (-80..80); with N: for N frames then centre; without: stays until changed
 *   cstick X Y                  c stick
 *   touch on|off                touch to choose (on from the first tap)
 *   tap X Y                     a finger at pixel X Y of the 960 x 544 screen
 *   swipe SX SY                 a swipe: one step of the stick
 *   mash BTN every N for M      press BTN for 3 frames every N frames for M frames
 *   wait_ovl NAME [timeout T]   wait until the current overlay is NAME (case-insensitive substring), at most T frames (default 7200)
 *   mash_until NAME BTN [every N] [jitter J] [rand 1] [timeout T]   mash BTN until overlay NAME is entered (BTN may be a comma list, cycled; jitter J: interval every+0..J from a fixed-seed LCG)
 *   wait_leave NAME [timeout T] wait until the current overlay is no longer NAME
 *   wait_state KEY VAL [timeout T]          wait until a screen reports that it is reading input (host_test_note): KEY modewheel,
 *                               optwheel, omake, minisel, setpage, setask, bpause, bopt; VAL the entry / page marked, or any
 *   mash_to_state KEY VAL BTN [every N] [timeout T]   the same, mashing BTN until then
 *   press_unless KEY VAL BTN    press BTN only if the screen does not report that value now (a switch that must end up in a known position)
 *   mash_to_choice BTN [every N] [timeout T]   mash BTN until a choice window waits for an answer
 *   wait_pausable [timeout T]   wait until START would open the pause screen (board or minigame), 30 frames in a row
 *   auto_until NAME [timeout T] [shots N]   test driver for a whole game: until overlay NAME is entered, pad 0 does what the current screen
 *                               needs (instructions: START; board: A mostly, sometimes B, never START; minigame: A/B and the stick; else A).
 *                               shots N: a picture N frames after every overlay change (auto-<nn>-<overlay>)
 *   shot NAME                   PNG of the next presented frame (gl back end) as NAME.png in --shots DIR (default /tmp/mp5shots)
 *   wander N [back P] [start P] [until NAME]   N frames of a random walk on every connected pad (menus: A, stick, P % B, P % START; minigames: everything), or until
 *                               overlay NAME is there
 *   repeat N ... end            the commands between them N times (not nested)
 *   log TEXT                    print a marker line
 *   quit                        end the run
 *   vita BUTTONS [lx ly rx ry] [key=val ..] [hold N] [gap N]   a Vita sample through the Vita mapper (pad_vita_emul.c: CROSS CIRCLE SQUARE TRIANGLE L R START SELECT ...)
 *   pad P connect|disconnect    pad P (0-3) present/absent;  the prefix "pP " (p1 press A) sends the command to pad P
 * MP5_PAD_SEED=<n>: another random walk for mash rand / jitter and auto_until.
 * Buttons: A B X Y START Z R L LEFT RIGHT DOWN UP (or 0xHEX).  Pads 1-3 are absent unless --pads N / MP5_PADS says otherwise
 * (then they are connected with no input unless the script drives them), so the game assigns CPU players to absent ones. */
#include "port/test_env.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dolphin.h>
#include "host.h"
#include "port/touch_pick.h"

static u16 btn_of(const char *t);
static long long s_wander_end; static int s_wander_b, s_wander_start; static char s_wander_stop[64];
int host_vita_emul(int pad, char **t, int n, u16 *b, s8 *sx, s8 *sy, s8 *cx, s8 *cy);   /* pad_vita_emul.c */
__attribute__((weak)) void host_gfx_shot_now(const char *name) { (void) name; }
typedef struct { char *line; } Cmd;
static Cmd *s_cmd; static int s_ncmd, s_pc;
static long long s_wait_until;       /* frame until which the script is blocked (0 = not blocked) */
static int s_blocked_ovl;            /* 1: wait_ovl, 2: wait_leave, 3: mash_until */
static char s_ovl_want[64]; static long long s_ovl_deadline;
static u16 s_mash_list[8]; static int s_mash_n, s_mash_i; static int s_mash_every;
static void mash_set(const char *l) { char b[128]; snprintf(b, sizeof b, "%s", l); s_mash_n = 0; s_mash_i = 0; char *sv = NULL; for (char *p = strtok_r(b, ",", &sv); p && s_mash_n < 8; p = strtok_r(NULL, ",", &sv)) s_mash_list[s_mash_n++] = btn_of(p); }
static long long s_mash_end;
static int s_mash_jit; static long long s_mash_next;   /* 'jitter J': the press interval is every + (0..J) frames from a fixed-seed LCG, so a menu loop that is exactly as long as the mash period cannot lock the script out of the one press that advances it */
static unsigned s_mash_rng = 12345u;
static int mash_due(long long now) {
    if (s_mash_every <= 0) return 0;
    if (!s_mash_jit) return now % s_mash_every == 0;
    if (now < s_mash_next) return 0;
    s_mash_rng = s_mash_rng * 1103515245u + 12345u;
    s_mash_next = now + s_mash_every + (long long)((s_mash_rng >> 16) % (unsigned)(s_mash_jit + 1));
    return 1;
}
typedef struct { u16 b; s8 sx, sy, cx, cy; int connected; long long release_at; long long stick_until; } PadSt;
static PadSt s_pad[4] = { {0,0,0,0,0,1,0,0}, {0,0,0,0,0,0,0,0}, {0,0,0,0,0,0,0,0}, {0,0,0,0,0,0,0,0} };
static int s_mash_rand;   /* 'rand': each press picks a list entry from the fixed-seed LCG instead of cycling.  A cycle of N presses can lock with a menu loop of the same length (CapsulePosSelExec: A refused on the own space, B back to the capsule list, A re-opens it: A,A,A,B never presses B twice in a row); a random walk leaves any such loop */
static void mash_press(long long now) {
    if (!s_mash_n) return;
    if (s_mash_rand) { s_mash_rng = s_mash_rng * 1103515245u + 12345u; s_pad[0].b = s_mash_list[((s_mash_rng >> 16) & 0x7fff) % s_mash_n]; }
    else s_pad[0].b = s_mash_list[s_mash_i++ % s_mash_n];
    s_pad[0].release_at = now + 3;
}
/* auto_until: what to press depends on the screen, so one command plays menus, board turns, instructions, minigames and results */
static int s_auto_shots; static int s_auto_nshot;
static int s_npads_opt = 1;
static char s_cur_ovl[64] = "";
static int s_strict, s_loaded;

static long long s_auto_shot_at;
extern u8 omSysPauseEnableFlag __attribute__((weak));
#include <stdbool.h>
extern int BoardPauseDisableGet(void) __attribute__((weak));   /* MP4 game/board/pause.c (s32) */
static int s_pausable_n, s_pause_mash;
extern s16 HuWinChoiceNowGet(s16 winId) __attribute__((weak));   /* game/window.c: the marked entry, -1 when the window has no open choice */
/* Screens call this every frame in which they read input, so a script can wait for the screen itself instead of a number of frames */
#define NOTE_N 64   /* the online pages alone have some 35 */
static struct { char key[24]; int val; long long frame; } s_note[NOTE_N];
static char s_note_key[24]; static int s_note_val, s_note_mash;
void host_test_note(const char *key, int val) {
    if (!s_loaded) return;
    int i;
    for (i = 0; i < NOTE_N && s_note[i].key[0] && strcmp(s_note[i].key, key); i++) {}
    if (i == NOTE_N) return;
    long long now = host_frame();
    if (!s_note[i].key[0] || s_note[i].val != val || now - s_note[i].frame > 2) fprintf(stderr, "[note] frame %lld: %s %d\n", now, key, val);
    snprintf(s_note[i].key, sizeof s_note[i].key, "%s", key); s_note[i].val = val; s_note[i].frame = now;
}
static int note_live(long long now) {
    for (int i = 0; i < NOTE_N; i++)
        if (!strcmp(s_note[i].key, s_note_key)) return now - s_note[i].frame <= 2 && (s_note_val < 0 || s_note[i].val == s_note_val);
    return 0;
}
static int choice_open(void) {
    if (!HuWinChoiceNowGet) return 0;
    for (int i = 0; i < 32; i++) if (HuWinChoiceNowGet((s16) i) >= 0) return 1;
    return 0;
}

/* ---- overlays visited ---- */
typedef struct { char name[64]; long long first, last, count; int stub; } Visit;
static Visit s_vis[256]; static int s_nvis;
static long long s_ovl_since;
extern void vgx_shaderdump_set_scene(const char *name) __attribute__((weak));   /* GXV_SHADER_DUMP harvest (shader pack): the scene a new shader text first appears in */
void host_ovl_enter(const char *name, int stub) {
    if (vgx_shaderdump_set_scene) vgx_shaderdump_set_scene(name);
    snprintf(s_cur_ovl, sizeof s_cur_ovl, "%s", name); s_ovl_since = host_frame();
    int i;
    for (i = 0; i < s_nvis; i++) if (!strcmp(s_vis[i].name, name)) break;
    if (i == s_nvis && s_nvis < 256) { snprintf(s_vis[i].name, 64, "%s", name); s_vis[i].first = host_frame(); s_vis[i].stub = stub; s_nvis++; }
    if (i < s_nvis) { s_vis[i].last = host_frame(); s_vis[i].count++; }
    fprintf(stderr, "[ovl] frame %lld: enter %s%s\n", host_frame(), name, stub ? " (STUB: not ported yet)" : "");
}
const char *host_ovl_current(void) { return s_cur_ovl; }
void host_ovl_summary(void) {
    fprintf(stderr, "[ovl] overlays visited (%d):\n", s_nvis);
    for (int i = 0; i < s_nvis; i++)
        fprintf(stderr, "[ovl]   %-16s first frame %-7lld entered %lldx%s\n", s_vis[i].name, s_vis[i].first, s_vis[i].count, s_vis[i].stub ? "  STUB" : "");
}

/* ---- parsing helpers ---- */
static u16 btn_of(const char *t) {
    static const struct { const char *n; u16 v; } tb[] = { {"A",0x100},{"B",0x200},{"X",0x400},{"Y",0x800},{"START",0x1000},{"Z",0x10},{"R",0x20},{"L",0x40},
        {"LEFT",1},{"RIGHT",2},{"DOWN",4},{"UP",8},{"NONE",0} };
    u16 v = 0; char buf[128]; snprintf(buf, sizeof buf, "%s", t);
    for (char *p = strtok(buf, "+|"); p; p = strtok(NULL, "+|")) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { v |= (u16)strtoul(p, NULL, 16); continue; }
        int ok = 0;
        for (unsigned i = 0; i < sizeof tb / sizeof *tb; i++) if (!strcasecmp(p, tb[i].n)) { v |= tb[i].v; ok = 1; }
        if (!ok) host_log("pad script: unknown button '%s'", p);
    }
    return v;
}
static int opt_int(char **tok, int n, const char *key, int def) {
    for (int i = 0; i + 1 < n; i++) if (!strcmp(tok[i], key)) return atoi(tok[i + 1]);
    return def;
}
static int ovl_match(const char *want) {
    if (!want[0]) return 0;
    char a[64], b[64]; int i;
    for (i = 0; want[i] && i < 63; i++) a[i] = tolower((unsigned char)want[i]);
    a[i] = 0;
    for (i = 0; s_cur_ovl[i] && i < 63; i++) b[i] = tolower((unsigned char)s_cur_ovl[i]);
    b[i] = 0;
    return strstr(b, a) != NULL;
}

void host_pad_load_script(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { host_log("pad script %s not found", path); return; }
    char line[512]; int rep_n = 0, rep_from = 0;
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#'); if (h) *h = 0;
        char *p = line; while (isspace((unsigned char)*p)) p++;
        size_t l = strlen(p); while (l && isspace((unsigned char)p[l - 1])) p[--l] = 0;
        if (!l) continue;
        if (!strncmp(p, "repeat ", 7) && !rep_n) { rep_n = atoi(p + 7); rep_from = s_ncmd; continue; }
        if (!strcmp(p, "end")) {
            int len = s_ncmd - rep_from;
            for (; rep_n > 1; rep_n--) for (int i = 0; i < len; i++) { s_cmd = realloc(s_cmd, sizeof(Cmd) * (s_ncmd + 1)); s_cmd[s_ncmd++].line = strdup(s_cmd[rep_from + i].line); }
            rep_n = 0; continue;
        }
        s_cmd = realloc(s_cmd, sizeof(Cmd) * (s_ncmd + 1)); s_cmd[s_ncmd++].line = strdup(p);
    }
    { const char *e = MP5_TEST_ENV("MP5_PAD_SEED"); if (e && *e) s_mash_rng = (unsigned) atoi(e) * 2654435761u + 1; }
    fclose(f); s_loaded = 1; s_strict = MP5_TEST_ENV("MP5_PAD_STRICT") != NULL;
    host_log("pad script %s: %d commands", path, s_ncmd);
}
void host_pad_set_count(int n) { s_npads_opt = n < 1 ? 1 : n > 4 ? 4 : n; setenv("MP5_PADS", n < 1 ? "1" : n > 4 ? "4" : (const char *[]){"", "1", "2", "3", "4"}[n], 1); }

static void set_pads_from_env(void) {
    static int done; if (done) return; done = 1;
    const char *e = getenv("MP5_PADS"); int n = e ? atoi(e) : s_npads_opt;
    if (n < 1) n = 1;
    if (n > 4) n = 4;
    for (int i = 0; i < 4; i++) s_pad[i].connected = i < n;
}
int host_pad_state(int chan, u16 *b, s8 *sx, s8 *sy, s8 *cx, s8 *cy) {
    set_pads_from_env();
    if (chan < 0 || chan > 3 || !s_pad[chan].connected) return 0;
    *b = s_pad[chan].b; *sx = s_pad[chan].sx; *sy = s_pad[chan].sy; *cx = s_pad[chan].cx; *cy = s_pad[chan].cy; return 1;
}

static void run_cmd(char *line, long long now) {
    char buf[512]; snprintf(buf, sizeof buf, "%s", line);
    char *tok[24]; int n = 0;
    for (char *p = strtok(buf, " \t"); p && n < 24; p = strtok(NULL, " \t")) tok[n++] = p;
    int pad = 0, i0 = 0;
    if (n && (tok[0][0] == 'p' || tok[0][0] == 'P') && tok[0][1] >= '0' && tok[0][1] <= '3' && !tok[0][2]) { pad = tok[0][1] - '0'; i0 = 1; }
    char **t = tok + i0; int nn = n - i0;
    if (!nn) return;
    const char *c = t[0];
    if (!strcmp(c, "wait") && nn > 1) s_wait_until = now + atoi(t[1]);
    else if (!strcmp(c, "at") && nn > 1) {
        long long fr = atoll(t[1]);
        if (fr > now) { s_pc--; s_wait_until = fr; return; }   /* re-run this command when the frame arrives */
        if (nn > 2) s_pad[pad].b = btn_of(t[2]);
        if (nn > 4) { s_pad[pad].sx = (s8)atoi(t[3]); s_pad[pad].sy = (s8)atoi(t[4]); }
    }
    else if (!strcmp(c, "press") && nn > 1) {
        s_pad[pad].b = btn_of(t[1]); int hold = opt_int(t, nn, "hold", 5), gap = opt_int(t, nn, "gap", 9);
        s_pad[pad].release_at = now + hold; s_wait_until = now + hold + gap;
    }
    else if (!strcmp(c, "hold") && nn > 2) { s_pad[pad].b = btn_of(t[1]); s_pad[pad].release_at = now + atoi(t[2]); s_wait_until = now + atoi(t[2]); }
    else if (!strcmp(c, "release")) { s_pad[pad].b = 0; s_pad[pad].sx = s_pad[pad].sy = 0; }
    else if (!strcmp(c, "stick") && nn > 2) {
        s_pad[pad].sx = (s8)atoi(t[1]); s_pad[pad].sy = (s8)atoi(t[2]);
        if (nn > 3) { s_pad[pad].stick_until = now + atoi(t[3]); s_wait_until = now + atoi(t[3]); }
    }
    else if (!strcmp(c, "tap") && nn > 2) { port_touch_enable(1); port_touch_tap((float) atof(t[1]) / 960.0f, (float) atof(t[2]) / 544.0f); s_wait_until = now + 2; }
    else if (!strcmp(c, "swipe") && nn > 2) { port_touch_enable(1); port_touch_swipe(atoi(t[1]), atoi(t[2])); s_wait_until = now + 2; }
    else if (!strcmp(c, "touch") && nn > 1) port_touch_enable(!strcmp(t[1], "on"));
    else if (!strcmp(c, "cstick") && nn > 2) { s_pad[pad].cx = (s8)atoi(t[1]); s_pad[pad].cy = (s8)atoi(t[2]); }
    else if (!strcmp(c, "mash") && nn > 1) {
        mash_set(t[1]); s_mash_every = opt_int(t, nn, "every", 20); s_mash_jit = opt_int(t, nn, "jitter", 0); if (s_mash_jit < 0) s_mash_jit = 0; s_mash_rand = opt_int(t, nn, "rand", 0); s_mash_next = now; s_mash_end = now + opt_int(t, nn, "for", 300);
        s_wait_until = s_mash_end; s_blocked_ovl = 0;
    }
    else if (!strcmp(c, "wait_ovl") && nn > 1) {
        snprintf(s_ovl_want, sizeof s_ovl_want, "%s", t[1]); s_ovl_deadline = now + opt_int(t, nn, "timeout", 7200); s_blocked_ovl = 1;
    }
    else if (!strcmp(c, "wait_leave") && nn > 1) {
        snprintf(s_ovl_want, sizeof s_ovl_want, "%s", t[1]); s_ovl_deadline = now + opt_int(t, nn, "timeout", 7200); s_blocked_ovl = 2;
    }
    else if (!strcmp(c, "press_unless") && nn > 3) {
        snprintf(s_note_key, sizeof s_note_key, "%s", t[1]); s_note_val = atoi(t[2]);
        if (!note_live(now)) { s_pad[pad].b = btn_of(t[3]); s_pad[pad].release_at = now + 5; }
        s_wait_until = now + 14;
    }
    else if ((!strcmp(c, "wait_state") && nn > 2) || (!strcmp(c, "mash_to_state") && nn > 3)) {
        snprintf(s_note_key, sizeof s_note_key, "%s", t[1]); s_note_val = !strcmp(t[2], "any") ? -1 : atoi(t[2]);
        s_note_mash = c[0] == 'm';
        if (s_note_mash) { mash_set(t[3]); s_mash_every = opt_int(t, nn, "every", 90); s_mash_jit = 0; s_mash_rand = 0; }
        s_ovl_deadline = now + opt_int(t, nn, "timeout", 3600); s_blocked_ovl = 7; s_mash_end = 0; s_ovl_want[0] = 0;
    }
    else if (!strcmp(c, "mash_to_choice") && nn > 1) {
        mash_set(t[1]); s_mash_every = opt_int(t, nn, "every", 90); s_mash_jit = 0; s_mash_rand = 0;
        s_ovl_deadline = now + opt_int(t, nn, "timeout", 3600); s_blocked_ovl = 6; s_mash_end = 0; s_ovl_want[0] = 0;
    }
    else if (!strcmp(c, "wait_pausable")) { s_ovl_deadline = now + opt_int(t, nn, "timeout", 7200); s_blocked_ovl = 5; s_pausable_n = 0; s_ovl_want[0] = 0;
        s_pause_mash = nn > 1 && strcmp(t[1], "timeout");   /* wait_pausable BTN: press it (every N, default 90) while the screen cannot be paused */
        if (s_pause_mash) { mash_set(t[1]); s_mash_every = opt_int(t, nn, "every", 90); s_mash_jit = 0; s_mash_rand = 0; s_mash_next = now + s_mash_every; s_mash_end = 0; } }
    else if (!strcmp(c, "auto_until") && nn > 1) {
        snprintf(s_ovl_want, sizeof s_ovl_want, "%s", t[1]); s_ovl_deadline = now + opt_int(t, nn, "timeout", 7200); s_blocked_ovl = 4;
        s_auto_shots = opt_int(t, nn, "shots", 0); s_auto_shot_at = 0; s_mash_end = 0;
    }
    else if (!strcmp(c, "mash_until") && nn > 2) {
        snprintf(s_ovl_want, sizeof s_ovl_want, "%s", t[1]); mash_set(t[2]); s_mash_every = opt_int(t, nn, "every", 24); s_mash_jit = opt_int(t, nn, "jitter", 0); if (s_mash_jit < 0) s_mash_jit = 0; s_mash_rand = opt_int(t, nn, "rand", 0); s_mash_next = now;
        s_ovl_deadline = now + opt_int(t, nn, "timeout", 7200); s_blocked_ovl = 3; s_mash_end = 0;
    }
    else if (!strcmp(c, "vita") && nn > 1) {
        u16 vb; s8 vsx, vsy, vcx, vcy;
        int hold = opt_int(t, nn, "hold", 0), gap = opt_int(t, nn, "gap", 0);
        if (host_vita_emul(pad, t + 1, nn - 1, &vb, &vsx, &vsy, &vcx, &vcy)) { s_pad[pad].b = vb; s_pad[pad].sx = vsx; s_pad[pad].sy = vsy; s_pad[pad].cx = vcx; s_pad[pad].cy = vcy; }
        if (hold) { s_pad[pad].release_at = now + hold; s_pad[pad].stick_until = now + hold; s_wait_until = now + hold + gap; }
    }
    else if (!strcmp(c, "shot") && nn > 1) { fprintf(stderr, "[pad] frame %lld: shot %s\n", now, t[1]); host_gfx_shot_now(t[1]); }
    else if (!strcmp(c, "wander") && nn > 1) {
        s_wander_end = now + atoi(t[1]); s_wander_b = opt_int(t, nn, "back", 12); s_wander_start = opt_int(t, nn, "start", 3); s_wander_stop[0] = 0;
        for (int i = 2; i + 1 < nn; i++) if (!strcmp(t[i], "until")) snprintf(s_wander_stop, sizeof s_wander_stop, "%s", t[i + 1]);
    }
    else if (!strcmp(c, "log")) { fprintf(stderr, "[pad] frame %lld: %s\n", now, line + 3); }
    else if (!strcmp(c, "quit")) { host_log("pad script: quit at frame %lld", now); host_request_quit(); }
    else if (!strcmp(c, "pad") && nn > 2) { int q = atoi(t[1]); if (q >= 0 && q < 4) s_pad[q].connected = !strcmp(t[2], "connect"); }
    else if (isdigit((unsigned char)c[0])) {   /* legacy: frame hex [sx sy] */
        long long fr = atoll(c);
        if (fr > now) { s_pc--; s_wait_until = fr; return; }
        if (nn > 1) s_pad[pad].b = (u16)strtoul(t[1], NULL, 16);
        if (nn > 3) { s_pad[pad].sx = (s8)atoi(t[2]); s_pad[pad].sy = (s8)atoi(t[3]); }
    }
    else host_log("pad script: bad command '%s'", line);
}

static int ovl_is(const char *prefix) { return !strncasecmp(s_cur_ovl, prefix, strlen(prefix)); }

static void auto_step(long long now) {
    static char seen[64]; static unsigned k;
    if (strcmp(seen, s_cur_ovl)) {
        snprintf(seen, sizeof seen, "%s", s_cur_ovl);
        if (s_auto_shots > 0) s_auto_shot_at = now + s_auto_shots;
        s_pad[0].sx = s_pad[0].sy = 0;
    }
    if (s_auto_shot_at && now >= s_auto_shot_at) {
        char nm[96]; s_auto_shot_at = 0;
        snprintf(nm, sizeof nm, "auto-%02d-%s", ++s_auto_nshot, s_cur_ovl);
        fprintf(stderr, "[pad] frame %lld: shot %s\n", now, nm); host_gfx_shot_now(nm);
    }
    static long long turn_until;
    if (now < turn_until && ovl_is("w0")) {   /* the stick once round and round: the lottery's ball machine turns by nothing else */
        double a = (double) (now % 30) * 12.0 * 3.14159265 / 180.0;
        s_pad[0].sx = (s8) (90.0 * sin(a)); s_pad[0].sy = (s8) (90.0 * cos(a)); s_pad[0].stick_until = now + 2;
    }
    if (now % 24) return;
    s_mash_rng = s_mash_rng * 1103515245u + 12345u;
    unsigned r = (s_mash_rng >> 16) & 0x7fff; k++;
    int mg = (s_cur_ovl[0] && (s_cur_ovl[0] == 'm' || s_cur_ovl[0] == 'M') && s_cur_ovl[1] == '4') || ovl_is("ztar");
    if (ovl_is("inst")) s_pad[0].b = 0x1000;                                  /* only START starts the minigame */
    else if (mg) {                                                             /* A, B, and the stick, so that most minigames see some play */
        static const s8 dir[5][2] = { {0,0}, {70,0}, {0,70}, {-70,0}, {0,-70} };
        s_pad[0].b = (r % 4) ? 0x100 : 0x200;
        s_pad[0].sx = dir[(r >> 4) % 5][0]; s_pad[0].sy = dir[(r >> 4) % 5][1]; s_pad[0].stick_until = now + 20;
    }
    else if (ovl_is("w0") || ovl_is("w1") || ovl_is("w2")) {                  /* board: the random walk leaves menu loops (capsule list, target) */
        s_pad[0].b = (r % 4) ? 0x100 : 0x200;
        if (r % 17 == 0) { s_pad[0].sx = (r & 32) ? 70 : -70; s_pad[0].stick_until = now + 6; }
        if (r % 41 == 0) turn_until = now + 200;
    }
    else s_pad[0].b = 0x100;
    s_pad[0].release_at = now + 4;
}

/* wander: a random walk over whatever is on the screen, on every connected pad; outside minigames only pad 0 presses START, and B but on boards (each player leaves the map with B) */
static unsigned wander_rnd(unsigned n) { s_mash_rng = s_mash_rng * 1103515245u + 12345u; return ((s_mash_rng >> 16) & 0x7fff) % n; }
static void wander_step(long long now) {
    static const s8 dir[8][2] = { {70,0}, {-70,0}, {0,70}, {0,-70}, {60,60}, {-60,60}, {60,-60}, {-60,-60} };
    static long long next[4];
    int mg = (ovl_is("m4") || ovl_is("ztar"));
    int back = s_wander_b, start = s_wander_start;
    if (ovl_is("mstory3")) { if (back < 15) back = 15; if (start < 10) start = 10; }     /* the results: A opens the statistics, B closes them, START goes on */
    for (int i = 0; i < 4; i++) {
        PadSt *p = &s_pad[i];
        if (!p->connected || now < next[i]) continue;
        unsigned r = wander_rnd(100), d = wander_rnd(8);
        next[i] = now + 10 + wander_rnd(20);
        if (mg) {
            static const u16 b[8] = { 0x100, 0x100, 0x200, 0x100, 0x20, 0x40, 0x100, 0x200 };
            p->b = b[d]; p->release_at = now + 2 + wander_rnd(12);
            if (r < 70) { p->sx = dir[r & 7][0]; p->sy = dir[r & 7][1]; p->stick_until = now + 5 + wander_rnd(40); }
        }
        else if (ovl_is("inst") && r < 30) { p->b = 0x1000; p->release_at = now + 4; }
        else if ((i == 0 || ovl_is("w")) && (int) r < back) { p->b = 0x200; p->release_at = now + 4; }
        else if (i == 0 && (int) r < back + start) { p->b = 0x1000; p->release_at = now + 4; }
        else if (r < 40 || (s_wander_b >= 40 && r % 3 == 0)) { p->sx = dir[d & 3][0]; p->sy = dir[d & 3][1]; p->stick_until = now + 5; }
        else { p->b = 0x100; p->release_at = now + 4; }
    }
}

/* called once per retrace */
void host_pad_step(long long now) {
    set_pads_from_env();
    for (int i = 0; i < 4; i++) {
        if (s_pad[i].release_at && now >= s_pad[i].release_at) { s_pad[i].b = 0; s_pad[i].release_at = 0; }
        if (s_pad[i].stick_until && now >= s_pad[i].stick_until) { s_pad[i].sx = s_pad[i].sy = 0; s_pad[i].stick_until = 0; }
    }
    if (!s_loaded) return;
    if (s_blocked_ovl) {
        int done;
        if (s_blocked_ovl == 5) {
            int ok = ovl_is("w0") || ovl_is("w1") || ovl_is("w2") ? (BoardPauseDisableGet && !BoardPauseDisableGet())
                                                                  : (&omSysPauseEnableFlag && omSysPauseEnableFlag);
            s_pausable_n = ok ? s_pausable_n + 1 : 0; done = s_pausable_n >= 30;
            if (s_pause_mash && !ok && mash_due(now)) mash_press(now);
        }
        else if (s_blocked_ovl == 7) { done = note_live(now); if (!done && s_note_mash && mash_due(now)) mash_press(now); }
        else if (s_blocked_ovl == 6) { done = choice_open(); if (!done && mash_due(now)) mash_press(now); }
        else if (s_blocked_ovl == 1 || s_blocked_ovl >= 3) done = ovl_match(s_ovl_want);
        else done = !ovl_match(s_ovl_want);
        if (s_blocked_ovl == 3 && !done && mash_due(now)) mash_press(now);
        if (s_blocked_ovl == 4 && !done) auto_step(now);
        if (!done && now >= s_ovl_deadline) {
            fprintf(stderr, "[pad] frame %lld: TIMEOUT waiting for overlay '%s' (in %s since frame %lld)\n", now, s_blocked_ovl == 5 ? "(pause allowed)" : s_blocked_ovl == 6 ? "(choice window)" : s_blocked_ovl == 7 ? s_note_key : s_ovl_want, s_cur_ovl, s_ovl_since);
            if (s_strict) host_request_quit();
            done = 1;
        }
        if (!done) return;
        s_blocked_ovl = 0; s_wait_until = 0;
    }
    if (s_wander_end) {
        if (now < s_wander_end && !(s_wander_stop[0] && now - s_ovl_since > 5 && ovl_match(s_wander_stop))) { wander_step(now); return; }
        s_wander_end = 0;
    }
    if (s_mash_end && now < s_mash_end) {
        if (mash_due(now)) mash_press(now);
        return;
    }
    s_mash_end = 0;
    if (s_wait_until && now < s_wait_until) return;
    s_wait_until = 0;
    while (s_pc < s_ncmd && !s_wait_until && !s_blocked_ovl && !s_wander_end) run_cmd(s_cmd[s_pc++].line, now);
    if (s_pc >= s_ncmd && !s_wait_until && !s_blocked_ovl && !s_wander_end) {
        static int fin;
        if (!fin) { fin = 1; fprintf(stderr, "[pad] frame %lld: script finished\n", now); if (MP5_TEST_ENV("MP5_PAD_QUIT_AT_END")) host_request_quit(); }
    }
}
