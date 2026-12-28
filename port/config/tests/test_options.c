/* Settings > Game: Computer Turns, Party Setup, Screen Shake: runtime/play_options.c and runtime/skip_draw.c alone.  Run: options_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "game/gamework_data.h"
#include "port/play_options.h"
#include "port/skip_draw.h"
#include "mp5_settings.h"
#undef assert
#define assert(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static int s_session, s_pause, s_tutorial, s_late;
static unsigned s_room = 1000000u, s_work = 5000u;
int host_card_session_active(void) { return s_session; }
int BoardPauseActiveCheck(void) { return s_pause; }
s16 omSysExitReq;
u32 GlobalCounter;
PlayerState GWPlayer[4];
s32 _CheckFlag(u32 f) { return f == FLAG_ID_MAKE(1, 11) && s_tutorial; }
void gxglue_set_skip_draws(int on) {}
void gxglue_mark_frame_end(void) {}
void GXFlush(void) {}
int PortPaceBehind(void) { return s_late; }
unsigned PortPaceRoomUs(void) { return s_room; }
unsigned PortPaceLastWorkUs(void) { return s_work; }

/* n steps; how many were extra ones, and how many were drawn */
static int run(int n, int forced, int *drawn)
{
    int i, extra = 0, prev = 0, d = 0;
    for (i = 0; i < n; i++) {
        PortDrawStepDecide(1, forced);
        if (gPortFastStep) {
            assert(gPortFastStep == 1 && PortDrawSkipping() && !prev);   /* never drawn, never two in a row */
            assert(PortFastStepTake() == 1 && PortFastStepTake() == 0);
        } else assert(PortFastStepTake() == 0);
        d += !PortDrawSkipping();
        prev = gPortFastStep; extra += prev != 0;
        PortDrawStepEnd();
    }
    if (drawn) *drawn = d;
    return extra;
}

int main(void)
{
    static const PortPartySetup a = { 2, { 0, 5, 3, 7 }, { 0, 0, 1, 3 }, 2, 4, 35, 1, 1, { 0, 9, 0, 3 } };
    PortPartySetup b;
    char t[MP5S_PARTY_MAX];
    int d, i;
    Vec pos = { 1, 2, 3 }, up = { 0, 1, 0 }, at = { 4, 5, 6 }, out[3];
    float o[7];
    unlink("/tmp/mp5_test_options.ini"); mp5s_set_path("/tmp/mp5_test_options.ini"); mp5s_load();
    run(40, 0, NULL);   /* the first pictures of a scene are always drawn */

    /* Computer Turns */
    GWPlayer[1].com = 1;
    PortTurnSet(1); assert(run(100, 0, NULL) == 0);                                 /* Normal */
    mp5s_set(MP5S_TURNS, 1);
    PortTurnSet(-1); assert(run(100, 0, NULL) == 0);                                /* nobody's turn */
    PortTurnSet(0); assert(run(100, 0, NULL) == 0);                                 /* a person's turn */
    PortTurnSet(1); assert(run(100, 0, &d) == 50 && d == 50);                       /* two steps to a picture, every picture drawn */
    s_session = 1; assert(run(100, 0, NULL) == 0); s_session = 0;                   /* lockstep: Normal */
    s_pause = 1; assert(run(100, 0, NULL) == 0); s_pause = 0;
    s_tutorial = 1; assert(run(100, 0, NULL) == 0); s_tutorial = 0;
    omSysExitReq = 1; assert(run(100, 0, NULL) == 0); omSysExitReq = 0;
    GWPlayer[1].com = 0; assert(run(100, 0, NULL) == 0); GWPlayer[1].com = 1;       /* taken over by a person in Game Settings */
    assert(run(100, 1, &d) == 0 && d == 100);                                       /* the game needs these pictures (fades) */
    for (i = 0; i < 50; i++) { PortTurnHold(); assert(run(1, 0, NULL) == 0); }      /* a person acts, or a sound is waited for */
    assert(run(2, 0, NULL) == 0 && run(2, 0, NULL) == 1);                           /* and goes on two steps later */
    s_room = 9000u; assert(run(100, 0, NULL) == 0);                                 /* two steps of 5 ms do not fit in 9 */
    s_room = 11000u; assert(run(100, 0, NULL) == 50);
    s_room = 1000000u;
    PortTurnSet(-1); s_work = 0; run(200, 0, NULL);

    /* Party Setup */
    PortPartyText(&a, t, sizeof t); assert(!strcmp(t, "2,0,5,3,7,0,0,1,3,2,4,35,1,1,0,9,0,3"));
    memset(&b, 1, sizeof b); assert(PortPartyParse(t, &b) && !memcmp(&a, &b, sizeof a));
    { static const char *const bad[] = { "", "2", "0,0,5,3,7,0,0,1,3,2,4,35,1,1,0,9,0,3", "2,0,5,3,5,0,0,1,3,2,4,35,1,1,0,9,0,3", "2,0,5,3,8,0,0,1,3,2,4,35,1,1,0,9,0,3",
          "2,0,5,3,7,0,0,1,4,2,4,35,1,1,0,9,0,3", "2,0,5,3,7,0,0,1,3,4,4,35,1,1,0,9,0,3", "2,0,5,3,7,0,0,1,3,2,6,35,1,1,0,9,0,3", "2,0,5,3,7,0,0,1,3,2,4,36,1,1,0,9,0,3",
          "2,0,5,3,7,0,0,1,3,2,4,35,3,1,0,9,0,3", "2,0,5,3,7,0,0,1,3,2,4,35,1,2,0,9,0,3", "2,0,5,3,7,0,0,1,3,2,4,35,1,1,0,10,0,3", "2,0,5,3,7,0,0,1,3,2,4,35,1,1,0,9,0,3,1", "2,,5,3,7,0,0,1,3,2,4,35,1,1,0,9,0,3" };
      for (i = 0; i < (int) (sizeof bad / sizeof bad[0]); i++) assert(!PortPartyParse(bad[i], &b)); }
    assert(!PortPartyLast()); PortPartyKeep(&a); assert(!PortPartyLast());           /* kept also at Standard, used only at Last Used */
    mp5s_set(MP5S_PARTY, 1); assert(PortPartyLast() && !memcmp(PortPartyLast(), &a, sizeof a));
    s_session = 1; assert(!PortPartyLast());                                         /* a network party: neither read nor kept */
    b = a; b.board = 1; PortPartyKeep(&b); s_session = 0; assert(PortPartyLast()->board == 4);

    /* Screen Shake */
    PortShakeCamera(1, 10, 0, 20, 0, 0, 0);
    assert(!PortShakeStill(0, &pos, &up, &at, out));                                 /* On: nothing is taken out */
    mp5s_set(MP5S_SHAKE, 1);
    assert(PortShakeStill(0, &pos, &up, &at, out) && out[0].x == -9 && out[0].y == 2 && out[0].z == -17 && out[1].y == 1 && out[2].x == 4 && out[2].z == 6);
    assert(!PortShakeStill(1, &pos, &up, &at, out));                                 /* another camera */
    PortShakeCameraClear(1); assert(!PortShakeStill(0, &pos, &up, &at, out));
    PortShakeCamera(2, 0, 0, 0, 0, 0, 0); assert(!PortShakeStill(1, &pos, &up, &at, out));
    PortShakeCenter(3, 0, 5, 0); assert(PortShakeViewGet(3, o) && o[1] == 5 && !PortShakeViewGet(0, o));
    PortShakeCameraStill(8, &at, &up, &pos); assert(PortShakeStill(3, &pos, &up, &at, out) && out[0].x == 4 && out[2].x == 1);
    PortShakeReset(); assert(!PortShakeViewGet(3, o) && !PortShakeStill(3, &pos, &up, &at, out));
    assert(!PortShakeStill(-1, &pos, &up, &at, out) && !PortShakeStill(16, &pos, &up, &at, out));
    unlink("/tmp/mp5_test_options.ini");
    puts("computer turns, party setup, screen shake ok");
    return 0;
}
