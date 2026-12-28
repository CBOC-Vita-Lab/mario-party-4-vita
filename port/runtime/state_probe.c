/* host runtime: one-line game state for the run logs ("[state] ..."), used by the scripted runs (port/tests/playthrough.sh).
 * Test hook (host only): MP5_TEST_TURNS=N lowers the party turn count to N once the board is entered, so a scripted run reaches the
 * party results in minutes instead of hours (the game itself is untouched otherwise). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dolphin.h>
#include "game/gamework.h"
#include "game/gamework_data.h"
#include "game/objsub.h"
#include "game/minigame_seq.h"
#include "game/process.h"
#include "game/chrman.h"
#include "game/flag.h"
#include "game/pad.h"
#include "game/object.h"
#include "host.h"
#include "port/test_env.h"
#include "game/memory.h"
#include "game/hu3d.h"
#include "game/sprite.h"
#include "game/wipe.h"
#include "game/board/main.h"
#include "game/board/space.h"
/* MP5_SKIP_STATE_LOG=<file> (port/tests/skipdraw_test.sh): one hash per frame of the state the draw path advances and the digest
 * does not cover: every model's motion times / tick / attr, texture animation and scrolling, sprite animation, the wipe counter. */
static unsigned s_hh;
static void hh(const void *p, unsigned n)
{
    const unsigned char *b = p;
    while (n--) s_hh = (s_hh ^ *b++) * 16777619u;
}
static void draw_state_log(long long frame)
{
    static FILE *f;
    static int init;
    int i;
    unsigned models, anims, sprites;
    if (!init) { const char *e = MP5_TEST_ENV("MP5_SKIP_STATE_LOG"); init = 1; f = e && *e ? fopen(e, "w") : NULL; }
    if (!f) return;
    s_hh = 2166136261u;
    for (i = 0; i < 512; i++) {
        HU3DMODEL *m = &Hu3DData[i];
        if (!m->hsf) continue;
        { /* MP5_SKIP_STATE_DUMP=<frame>: the hashed fields of every model at that frame, to find what differs */
            static long long dump = -2;
            if (dump == -2) { const char *e = MP5_TEST_ENV("MP5_SKIP_STATE_DUMP"); dump = e && *e ? atoll(e) : -1; }
            if (frame == dump) fprintf(stderr, "[dump] m%d attr=%08x mot=%08x tick=%u t=%g/%g/%g/%g pos=%g,%g,%g rot=%g,%g,%g scl=%g,%g,%g cenv=%d hook=%d\n", i,
                (unsigned) m->attr, (unsigned) m->motAttr, (unsigned) m->tick, m->motWork.time, m->motOvlWork.time, m->motShiftWork.time, m->motShapeWork.time,
                m->pos.x, m->pos.y, m->pos.z, m->rot.x, m->rot.y, m->rot.z, m->scale.x, m->scale.y, m->scale.z, m->hsf->cenvNum, !!(m->attr & HU3D_ATTR_HOOKFUNC));
        }
        hh(&i, sizeof i); hh(&m->attr, sizeof m->attr); hh(&m->motAttr, sizeof m->motAttr); hh(&m->tick, sizeof m->tick);
        hh(&m->motWork.time, 4); hh(&m->motOvlWork.time, 4); hh(&m->motShiftWork.time, 4); hh(&m->motShapeWork.time, 4);
        hh(&m->pos, sizeof m->pos); hh(&m->rot, sizeof m->rot); hh(&m->scale, sizeof m->scale);
    }
    models = s_hh; s_hh = 2166136261u;
    for (i = 0; i < 256; i++) { HU3DTEXANIM *a = &Hu3DTexAnimData[i]; if (a->modelId != HU3D_MODELID_NONE) { hh(&a->time, sizeof a->time); hh(&a->anmNo, sizeof a->anmNo); } }
    for (i = 0; i < 16; i++) { HU3DTEXSCROLL *s = &Hu3DTexScrData[i]; if (s->modelId != HU3D_MODELID_NONE) { hh(&s->pos, sizeof s->pos); hh(&s->rot, sizeof s->rot); } }
    anims = s_hh; s_hh = 2166136261u;
    for (i = 1; i < HUSPR_MAX; i++) { HUSPRITE *s = &HuSprData[i]; if (s->data && !(s->attr & HUSPR_ATTR_FUNC)) { hh(&s->time, sizeof s->time); hh(&s->animNo, sizeof s->animNo); hh(&s->attr, sizeof s->attr); } }
    hh(&wipeData.time, sizeof wipeData.time); hh(&wipeData.mode, sizeof wipeData.mode);
    sprites = s_hh;
    fprintf(f, "%lld models=%08x texanim=%08x sprites=%08x\n", frame, models, anims, sprites);
}
extern const char *host_ovl_current(void);
/* WS3 host test hook: MP5_TEST_OVL=<module>[:evtno[:stat]] jumps from the mode select straight to that module (screen inventory only: staff roll, save plates, ...) */
#undef DLL
#define DLL(name) #name,
static const char *const s_testOvlName[] = {
#include "ovl_table.h"
    0
};
#undef DLL
void host_state_print(long long frame) {
    fprintf(stderr, "[state] f%lld ovl=%s board=%d turn=%d/%d turnPlayer=%d mgNo=%d | p0 coin=%d star=%d | p1 coin=%d star=%d | p2 coin=%d star=%d | p3 coin=%d star=%d\n", frame,
        host_ovl_current(), GWSystem.board, GWSystem.turn, GWSystem.max_turn, GWSystem.player_curr, GWSystem.mg_next,
        GWPlayer[0].coins, GWPlayer[0].stars, GWPlayer[1].coins, GWPlayer[1].stars, GWPlayer[2].coins, GWPlayer[2].stars, GWPlayer[3].coins, GWPlayer[3].stars);
}
/* every frame, from PortFrameEnd */
static const char s_modeSelect[] = "modeseldll";
/* MP5_TEST_MG_DIRECT=<nnn>: minigame module m<nnn>Dll (401..463), or below 100 the index in mgInfoTbl.  Player 1 is the pad, 2-4 are COM (MP5_TEST_MG_COM=1: all COM).
 * As selmenuDll's exit does it: characters, groups by minigame type, then the instruction screen (MP5_TEST_MG_NOINST=1: straight to the minigame). */
/* MP5_TEST_CHARS=<n>: the four players are characters n, n+1, n+2, n+3 (0..7) instead of 0..3: the other characters' models and shaders */
static int test_char(int player)
{
    const char *e = MP5_TEST_ENV("MP5_TEST_CHARS");
    return (player + (e && *e ? atoi(e) : 0)) & 7;
}
static int s_mgIndex;
static void mg_launch_proc(void)
{
    static const signed char grp[3][4] = { { 0, 1, 2, 3 }, { 0, 1, 1, 1 }, { 0, 0, 1, 1 } };   /* 4 players, 1 v 3, 2 v 2 */
    int i, type = mgInfoTbl[s_mgIndex].type, g = type == 1 ? 1 : type == 2 ? 2 : 0;
    const char *com = MP5_TEST_ENV("MP5_TEST_MG_COM"), *noinst = MP5_TEST_ENV("MP5_TEST_MG_NOINST");
    while (HuARDMACheck()) HuPrcVSleep();
    CharDataClose(-1);
    for (i = 0; i < 4; i++) {
        GWPlayerCfg[i].character = test_char(i); GWPlayerCfg[i].pad_idx = i; GWPlayerCfg[i].diff = 1; GWPlayerCfg[i].group = grp[g][i];
        GWPlayerCfg[i].iscom = i > 0 || (com && *com == '1');
        CharMotionInit(GWPlayerCfg[i].character);
    }
    if (GWSystem.board > 8) { BoardPartyConfigSet(0, 1, 0, 20, 0, 0, 0, 0); GWSystem.board = 0; }   /* the file select has read an empty file's board (all 0xFF): the real ways here have set up a party,
                                                                  the rules screen shows the board's host and the battle results count the players' coins */
    { const char *fr = MP5_TEST_ENV("MP5_TEST_MG_FREE"); mgPracticeEnableF = fr && *fr == '1'; }   /* 1: as from Free Play: its pause screen has Restart and Quit */
    GWSystem.mg_next = s_mgIndex; GWSystem.mg_type = -1;
    _SetFlag(FLAG_ID_MAKE(0, 11));   /* without it instDll goes straight to the minigame: no rules screen */
    mgSeqOvlPrev = mgInfoTbl[s_mgIndex].ovl;
    omOvlCallEx(noinst && *noinst == '1' ? (OMOVL) mgInfoTbl[s_mgIndex].ovl : DLL_instDll, 1, 0, 0);
    HuPrcEnd();
    for (;;) HuPrcVSleep();
}
/* MP5_TEST_BOARD=<0..8>: leave the mode select for a board as the party setup does: 0-5 w01-w06, 6 w10 (tutorial), 7 w20, 8 w21.
 * MP5_TEST_BOARD_COM=1: all four CPU.  MP5_TEST_STORY=1: story rules (player 1 against three CPUs, the board returns to mstory3Dll). */
static int s_board;
/* MP5_TEST_PARTY=<seed>: a party with random settings (5 to 10 turns, teams, last bonus stars, minigame pack, handicaps, characters, who is a CPU and how strong), all drawn
 * from the seed, so a run can be repeated.  Only what the party setup (end of mentDll fn_1_B084) can set, but for the turns (10 and more there).  Pads 1-3 need --pads or stay CPU players. */
static unsigned s_partyRng;
static int party_rnd(int n) { s_partyRng = s_partyRng * 1103515245u + 12345u; return (int) ((s_partyRng >> 16) & 0x7fff) % n; }
static void party_random(const char *seed)
{
    int i, k, team, ch[8], bonus, pack, hand[4], turns, pads = getenv("MP5_PADS") ? atoi(getenv("MP5_PADS")) : 1;
    s_partyRng = (unsigned) atoi(seed) * 2654435761u + 1;
    for (i = 0; i < 8; i++) ch[i] = i;
    for (i = 0; i < 8; i++) { int t = ch[i]; k = party_rnd(8); ch[i] = ch[k]; ch[k] = t; }
    team = party_rnd(3) == 0; bonus = party_rnd(4) != 0; pack = party_rnd(3); turns = 5 + party_rnd(6);
    for (i = 0; i < 4; i++) hand[i] = party_rnd(2) ? party_rnd(10) : 0;
    if (s_board >= 6) { team = pack = 0; memset(hand, 0, sizeof hand); }      /* the extra boards have no such settings */
    BoardPartyConfigSet(team, bonus, pack, turns, hand[0], hand[1], hand[2], hand[3]);
    k = 1 + party_rnd(3);
    for (i = 0; i < 4; i++) {
        GWPlayerCfg[i].character = ch[i]; GWPlayerCfg[i].pad_idx = i; GWPlayerCfg[i].diff = party_rnd(GWGameStat.veryHardUnlock ? 4 : 3); GWPlayerCfg[i].iscom = i > 0 && (i >= pads || party_rnd(2));
        GWPlayerCfg[i].group = team && i > 0 && i != k;       /* player 1 with player k + 1 against the other two */
    }
    fprintf(stderr, "[probe] party seed %s: team %d bonus %d pack %d turns %d handicaps %d %d %d %d characters %d %d %d %d diff %d %d %d %d com %d%d%d%d groups %d%d%d%d\n", seed, team, bonus, pack, turns,
        hand[0], hand[1], hand[2], hand[3], ch[0], ch[1], ch[2], ch[3], GWPlayerCfg[0].diff, GWPlayerCfg[1].diff, GWPlayerCfg[2].diff, GWPlayerCfg[3].diff,
        GWPlayerCfg[0].iscom, GWPlayerCfg[1].iscom, GWPlayerCfg[2].iscom, GWPlayerCfg[3].iscom, GWPlayerCfg[0].group, GWPlayerCfg[1].group, GWPlayerCfg[2].group, GWPlayerCfg[3].group);
}
static void board_launch_proc(void)
{
    const char *rnd = MP5_TEST_ENV("MP5_TEST_PARTY");
    const char *com = MP5_TEST_ENV("MP5_TEST_BOARD_COM"), *st = MP5_TEST_ENV("MP5_TEST_STORY");
    static const char *const board[9] = { "w01Dll", "w02Dll", "w03Dll", "w04Dll", "w05Dll", "w06Dll", "w10Dll", "w20Dll", "w21Dll" };
    int story = st && *st == '1', i, k;
    while (HuARDMACheck()) HuPrcVSleep();
    CharDataClose(-1);
    if (story) { BoardStoryConfigSet(0, 0); GWStoryCharSet(0); }
    else BoardPartyConfigSet(0, 1, 0, 20, 0, 0, 0, 0);
    for (i = 0; i < 4; i++) {
        GWPlayerCfg[i].character = test_char(i); GWPlayerCfg[i].pad_idx = i; GWPlayerCfg[i].diff = 1; GWPlayerCfg[i].group = 0;
        GWPlayerCfg[i].iscom = i > 0 || (com && *com == '1') || s_board == 6;
    }
    if (rnd && *rnd && !story && s_board != 6) party_random(rnd);
    if (com && *com == '1') for (i = 0; i < 4; i++) GWPlayerCfg[i].iscom = 1;
    for (i = 0; i < 4; i++) {
        GWPlayer[i].character = GWPlayerCfg[i].character; GWPlayer[i].port = i; GWPlayer[i].diff = GWPlayerCfg[i].diff; GWPlayer[i].com = GWPlayerCfg[i].iscom;
        CharMotionInit(GWPlayerCfg[i].character);
    }
    if (s_board == 6) { _SetFlag(0x1000B); }
    BoardSaveInit(s_board);
    if (story || (rnd && *rnd && s_board < 6)) omOvlHisChg(0, DLL_mstory3dll, 0, 0);     /* as mentDll does: the closing show follows the board */
    for (k = 0; s_testOvlName[k]; k++) if (!strcasecmp(s_testOvlName[k], board[s_board])) break;
    fprintf(stderr, "[probe] test board %d (%s)%s\n", s_board, board[s_board], story ? " story" : "");
    omOvlCallEx((OMOVL) k, 1, 0, 0);
    HuPrcEnd();
    for (;;) HuPrcVSleep();
}
/* A story screen (mstory*) started by MP5_TEST_OVL: they read the players, their loaded character data and the board just finished. Set what mentDll and the board
 * leave behind (player 1 Mario against three CPUs, board 1 won), as mstory4Dll's own event menu does; without it they load from unset character numbers. */
static int s_storyOvl, s_storyEvt, s_storyStat;
static void story_launch_proc(void)
{
    int i;
    while (HuARDMACheck()) HuPrcVSleep();
    CharDataClose(-1);
    BoardStoryConfigSet(0, 1);
    GWStoryCharSet(0);
    for (i = 0; i < 4; i++) {
        GWPlayerCfg[i].character = test_char(i); GWPlayerCfg[i].pad_idx = i; GWPlayerCfg[i].diff = 1; GWPlayerCfg[i].group = i > 0; GWPlayerCfg[i].iscom = i > 0;
        GWPlayer[i].character = i; GWPlayer[i].port = i; GWPlayer[i].diff = 1; GWPlayer[i].com = i > 0; GWPlayer[i].team = i > 0;
    }
    BoardSaveInit(0);
    for (i = 0; i < 4; i++) CharMotionInit(i);
    GWSystem.board = 0;
    GWPlayerCoinWinSet(0, 10);
    omOvlGotoEx((OMOVL) s_storyOvl, 1, s_storyEvt, s_storyStat);
    HuPrcEnd();
    for (;;) HuPrcVSleep();
}
/* MP5_TEST_LOOP=<n> (port/tools/tour): the MG / OVL jumps below fire again each time the mode select is back, n times in all; heap use at each jump
 * goes to the log ("[loop] ..."), so a module that leaks or does not clean up shows. */
static int loop_again(void)
{
    static int left = -1, done;
    int h;
    if (left < 0) { const char *e = MP5_TEST_ENV("MP5_TEST_LOOP"); left = e && *e ? atoi(e) : 1; }
    fprintf(stderr, "[loop] jump %d:", ++done);
    for (h = 0; h < HEAP_MAX; h++) fprintf(stderr, " h%d=%d/%d", h, (int) HuMemUsedMallocSizeGet((HeapID) h), (int) HuMemUsedMallocBlockGet((HeapID) h));
    fprintf(stderr, "\n");
    { /* MP5_TEST_HEAPDUMP=<heap 0-4>: that heap's blocks at every jump */
        const char *e = MP5_TEST_ENV("MP5_TEST_HEAPDUMP");
        if (e && *e) HuMemHeapDump(HuMemHeapPtrGet((HeapID) (atoi(e) % HEAP_MAX)), -1);
    }
    return --left > 0;
}
static int mg_random(void)
{
    static unsigned char played[64];
    int n = 0, i, k;
    for (i = 1; i < 64; i++) n += !played[i] && i != 52 && i != 54;       /* there is no m452 and no m454 */
    if (!n) { memset(played, 0, sizeof played); n = 61; }
    for (k = party_rnd(n), i = 1; i < 64; i++) if (!played[i] && i != 52 && i != 54 && k-- == 0) break;
    played[i] = 1;
    return 400 + i;
}
static void PortTestMgLaunch(int no)
{
    int i = no;
    if (no >= 100) {
        char nm[16]; int k; snprintf(nm, sizeof nm, "m%dDll", no);
        for (k = 0; s_testOvlName[k]; k++) if (!strcasecmp(s_testOvlName[k], nm)) break;
        i = s_testOvlName[k] ? omMgIndexGet((s16) k) : -1;
    }
    fprintf(stderr, "[probe] test minigame %d: index %d\n", no, i);
    if (i < 0) return;
    s_mgIndex = i;
    HuPrcCreate(mg_launch_proc, 100, 0x4000, 0);
}
/* MP5_TEST_MASU=3,4,5,6,7: before every player's turn every second plain space of the board becomes the next type of the list (3 Bowser, 4 mushroom, 5 battle,
 * 6 event, 7 fortune), so that a short run meets the board's events.  MP5_TEST_ITEMS=1 (or a list of item numbers, 0-13): every player's empty places are filled
 * with items, every kind in turn. */
static void board_events(long long frame)
{
    extern s32 BoardPlayerItemAdd(s32 player, s32 item);
    static const char *masu, *items;
    static int init, last = -1, wait, masuNo, itemNo;
    int now, i, n, list[64];
    const char *q;
    if (!init) { init = 1; masu = MP5_TEST_ENV("MP5_TEST_MASU"); items = MP5_TEST_ENV("MP5_TEST_ITEMS"); }
    if ((!masu && !items) || strncmp(host_ovl_current(), "w", 1) || GWSystem.turn < 1) { last = -1; return; }
    now = GWSystem.turn * 8 + GWSystem.player_curr;
    if (now != last) { last = now; wait = 20; return; }
    if (wait == 0 || --wait) return;
    if (masu) {
        for (n = 0, q = masu; q && n < 64; q = strchr(q, ','), q = q ? q + 1 : q) list[n++] = atoi(q);
        for (i = 1; i <= BoardSpaceCountGet(0); i++) {
            int t = BoardSpaceTypeGet(0, i);
            if ((i & 1) && t >= 1 && t <= 7) BoardSpaceTypeSet(0, i, list[masuNo % n]);
        }
        fprintf(stderr, "[probe] f%lld: turn %d player %d: spaces are type %d\n", frame, GWSystem.turn, GWSystem.player_curr, list[masuNo % n]);
        masuNo++;
    }
    if (items) {
        if (strchr(items, ',')) for (n = 0, q = items; q && n < 64; q = strchr(q, ','), q = q ? q + 1 : q) list[n++] = atoi(q);
        else for (n = 0; n < 14; n++) list[n] = n;
        for (i = 0; i < 4; i++) {
            int k;
            for (k = 0; k < 3 && BoardPlayerItemAdd(i, list[itemNo % n]) >= 0; k++) { fprintf(stderr, "[probe] f%lld: player %d gets item %d\n", frame, i, list[itemNo % n]); itemNo++; }
        }
    }
}

/* for the two-console tests (net/mp5net_game.c MP5_TEST_SCENES): the same launches, called at one lockstep frame on every console */
void host_probe_scene(int board, int mg)
{
    if (board >= 0) { s_board = board; HuPrcCreate(board_launch_proc, 100, 0x4000, 0); }
    else PortTestMgLaunch(mg);
}
void host_probe_frame(long long frame) {
    draw_state_log(frame);
    { /* settings_native: MP5_TEST_HEAPLOG=<n>: every n frames print used bytes / blocks of the game heaps (leak checks, e.g. the pause-menu soak) */
        static int every = -2;
        if (every == -2) { const char *e = MP5_TEST_ENV("MP5_TEST_HEAPLOG"); every = e && *e ? atoi(e) : 0; }
        if (every > 0 && frame % every == 0) {
            int h;
            fprintf(stderr, "[heaplog] f%lld ovl=%s", frame, host_ovl_current());
            for (h = 0; h < HEAP_MAX; h++) fprintf(stderr, " h%d=%d/%d", h, (int) HuMemUsedMallocSizeGet((HeapID) h), (int) HuMemUsedMallocBlockGet((HeapID) h));
            fprintf(stderr, "\n");
        }
    }
    { /* ws2: MP5_TEST_MG_DIRECT=<mgDataTbl index>: leave the mode select for that minigame's instructions (no board) */
        static int direct = -2, inOvl;
        static int rnd;   /* MP5_TEST_MG_DIRECT=rand<seed>: with MP5_TEST_LOOP, another random minigame each time, none twice before all were played */
        if (direct == -2) {
            const char *e = MP5_TEST_ENV("MP5_TEST_MG_DIRECT");
            if (e && !strncmp(e, "rand", 4)) { rnd = 1; s_partyRng = (unsigned) atoi(e + 4) * 2654435761u + 1; direct = 400; }
            else direct = e && *e ? atoi(e) : -1;
        }
        if (direct >= 0) {
            if (!strcmp(host_ovl_current(), s_modeSelect)) { if (++inOvl == 400) { if (rnd) direct = mg_random(); PortTestMgLaunch(direct); if (!loop_again()) direct = -1; } } else inOvl = 0;
        }
    }
    { /* MP5_TEST_BOARD */
        static int board = -2, inOvl;
        if (board == -2) { const char *e = MP5_TEST_ENV("MP5_TEST_BOARD"); board = e && *e ? atoi(e) : -1; }
        if (board >= 0 && board <= 8) {
            if (!strcmp(host_ovl_current(), s_modeSelect)) { if (++inOvl == 300) { s_board = board; HuPrcCreate(board_launch_proc, 100, 0x4000, 0); board = -1; } } else inOvl = 0;
        }
    }
    { /* MP5_TEST_LEAVE=<n>: with MP5_TEST_OVL, back to the mode select after n frames in that module (menus the pads do not leave: the loop test) */
        static int after = -1, in;
        if (after < 0) { const char *e = MP5_TEST_ENV("MP5_TEST_LEAVE"); after = e && *e ? atoi(e) : 0; }
        if (after > 0) {
            const char *want = MP5_TEST_ENV("MP5_TEST_OVL"), *at = host_ovl_current();
            size_t n = want ? strcspn(want, ":") : 0;
            if (n && at && strlen(at) == n && !strncasecmp(at, want, n)) {
                if (++in == after) {
                    int i;
                    for (i = 0; s_testOvlName[i]; i++) if (!strcasecmp(s_testOvlName[i], s_modeSelect)) { omOvlGotoEx((OMOVL) i, 1, 0, 0); break; }
                }
            } else in = 0;
        }
    }
    { /* ws3: MP5_TEST_OVL */
        static int done, inOvl;
        const char *e = done ? 0 : MP5_TEST_ENV("MP5_TEST_OVL");
        if (e && *e) {
            if (!strcmp(host_ovl_current(), s_modeSelect)) {
                if (++inOvl == 300) {
                    char nm[64]; int evt = 0, stat = 0, i;
                    nm[0] = 0; sscanf(e, "%63[^:]:%d:%d", nm, &evt, &stat);
                    for (i = 0; s_testOvlName[i]; i++) if (!strcasecmp(s_testOvlName[i], nm)) break;
                    done = !loop_again();
                    { /* a screen reached without the party setup still needs four players (story and result screens make their models) */
                        int p;
                        for (p = 0; p < 4; p++) {
                            if (GWPlayerCfg[p].character < 0 || GWPlayerCfg[p].character > 7) GWPlayerCfg[p].character = p;
                            GWPlayerCfg[p].pad_idx = p; GWPlayerCfg[p].iscom = p > 0;
                            GWPlayer[p].character = GWPlayerCfg[p].character; GWPlayer[p].port = p; GWPlayer[p].com = p > 0;
                        }
                    }
                    if (s_testOvlName[i]) { fprintf(stderr, "[probe] f%lld: test ovl %s (%d) evt %d stat %d\n", frame, nm, i, evt, stat); if (!strncasecmp(nm, "mstory", 6)) { s_storyOvl = i; s_storyEvt = evt; s_storyStat = stat; HuPrcCreate(story_launch_proc, 100, 0x4000, 0); }
                                        else omOvlGotoEx((OMOVL) i, 1, evt, stat); }
                }
            } else inOvl = 0;
        }
    }
    { /* modes1: MP5_TEST_UNLOCK=1 unlocks every minigame, the sixth board and very hard, once in the mode select */
        static int done, inOvl;
        const char *e = done ? 0 : MP5_TEST_ENV("MP5_TEST_UNLOCK");
        if (e && *e && *e != '0') {
            if (!strcmp(host_ovl_current(), s_modeSelect)) {
                if (++inOvl == 100) {
                    int i; done = 1;
                    for (i = 0; i < 2; i++) GWGameStat.mg_avail[i] = 0xFFFFFFFFu;
                    GWGameStat.open_w06 = 1; GWGameStat.veryHardUnlock = 1; GWGameStat.musicAllF = 1;
                    fprintf(stderr, "[probe] f%lld: test unlock (%s)\n", frame, e);
                }
            } else inOvl = 0;
        }
    }
    { /* story mode without a skilled player.  MP5_TEST_WIN=1: the first person (the dice order the players) has 9 stars more in the last turn; MP5_TEST_DUEL=1 / 0: the duel after a story board is won / lost,
       * whatever happened in it (only the result the minigame hands back is replaced) */
        static int win = -2, duel;
        static u8 given;
        if (win == -2) { const char *e = MP5_TEST_ENV("MP5_TEST_WIN"), *d = MP5_TEST_ENV("MP5_TEST_DUEL"); win = e && *e == '1'; duel = d && *d ? *d == '1' : -1; }
        if (host_ovl_current()[0] != 'w' && strncasecmp(host_ovl_current(), "m4", 2) && strncasecmp(host_ovl_current(), "inst", 4) && strncasecmp(host_ovl_current(), "result", 6)) given = 0;
        if (win && host_ovl_current()[0] == 'w' && GWSystem.board != 6) {
            if (GWSystem.turn < GWSystem.max_turn) given = 0;
            else if (!given && GWSystem.turn >= 1) { int h = 0; given = 1; while (h < 3 && GWPlayer[h].com) h++; GWPlayer[h].stars += 9; fprintf(stderr, "[probe] f%lld: player %d gets 9 stars\n", frame, h); }
        }
        if (duel >= 0 && !GWSystem.party && !strncasecmp(host_ovl_current(), "m4", 2) && omovlhisidx > 0 && (omOvlHisGet(0)->overlay == DLL_mstorydll || omOvlHisGet(0)->overlay == DLL_mstory2dll))
            GWPlayerCoinWinSet(0, duel ? 10 : 0);
    }
#ifdef __i386__
    { /* MP5_TEST_STUCK=<n>: on a board, neither turn, player, coins, stars nor anybody's space changed for n frames: print where every process waits and end the run */
        extern void HuPrcTestDump(void);
        static int limit = -2; static long long since; static unsigned old;
        if (limit == -2) { const char *e = MP5_TEST_ENV("MP5_TEST_STUCK"); limit = e && *e ? atoi(e) : 0; }
        if (limit > 0) {
            int i; const char *o = host_ovl_current();
            s_hh = 2166136261u; hh(o, strlen(o)); hh(&GWSystem.turn, sizeof GWSystem.turn); hh(&GWSystem.player_curr, sizeof GWSystem.player_curr);
            for (i = 0; i < 4; i++) { hh(&GWPlayer[i].coins, sizeof GWPlayer[i].coins); hh(&GWPlayer[i].stars, sizeof GWPlayer[i].stars); hh(&GWPlayer[i].space_curr, sizeof GWPlayer[i].space_curr); }
            if (s_hh != old || o[0] != 'w' || GWSystem.player_curr < 0 || frame - since > limit + 1) { old = s_hh; since = frame; }
            else if (frame - since == limit) { fprintf(stderr, "[stuck] f%lld: nothing moved for %d frames in %s\n", frame, limit, o); HuPrcTestDump(); host_request_quit(); }
        }
    }
#endif
    board_events(frame);
    static int turns = -1;
    if (turns < 0) { const char *e = MP5_TEST_ENV("MP5_TEST_TURNS"); turns = e ? atoi(e) : 0; }
    if (turns > 0 && GWSystem.max_turn > turns && !strncmp(host_ovl_current(), "w", 1) && GWSystem.turn >= 1 && GWSystem.turn <= turns && GWSystem.board != 6) {      /* the tutorial's script counts on its 20 turns */
        fprintf(stderr, "[probe] f%lld: test turns: turnMax %d -> %d\n", frame, GWSystem.max_turn, turns);
        GWSystem.max_turn = (u8) turns;
        /* the two extra boards have no last-five-turns show (last5.c's tables end at board 5) and in a real game never get there: they start
         * at turn 1 of 15 or 20.  Say it was shown, as the board's own loop does for them (board/main.c). */
        if (GWSystem.board >= 6) _SetFlag(FLAG_ID_MAKE(0, 8));
    }
}
