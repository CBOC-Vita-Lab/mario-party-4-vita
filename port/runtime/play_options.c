/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Settings > Game: Computer Turns, Screen Shake, Party Setup.  See port/include/port/play_options.h. */
#include "port/play_options.h"
#include "port/test_env.h"
#include "../config/mp5_settings.h"
#include "game/gamework_data.h"
#include "game/flag.h"
#include <stdio.h>
#include <string.h>

extern int host_card_session_active(void);   /* card_host.c: a network session is running */
extern int BoardPauseActiveCheck(void);
extern s16 omSysExitReq;

/* ---- Computer Turns ---- */
int gPortFastStep;
static int s_turn = -1, s_hold;

void PortTurnSet(int player) { s_turn = player; s_hold = 0; }
void PortTurnHold(void) { s_hold = 3; }

int PortTurnFastWanted(void)
{
    const int hold = s_hold;
    if (s_hold) s_hold--;
    if (s_turn < 0 || s_turn > 3 || hold || !mp5s_fast_turns()) return 0;
    if (host_card_session_active()) return 0;
    if (!GWPlayer[s_turn].com || omSysExitReq || BoardPauseActiveCheck()) return 0;
    return !_CheckFlag(FLAG_ID_MAKE(1, 11));   /* the tutorial board: its talk is the point */
}

int PortFastStepTake(void)
{
    if (gPortFastStep != 1) return 0;
    gPortFastStep = 2;
    return 1;
}

/* ---- Screen Shake ---- */
#define CAMS 16
static float s_view[CAMS][7];                       /* Center, CRot, CZoom */
static struct { u8 on; Vec d[3]; } s_cam[CAMS];     /* position, up, target: what the shake added */

int PortShakeOff(void)
{
    return mp5s_shake_off();
}

void PortShakeView(int i, float x, float y, float z, float rx, float ry, float rz, float zoom)
{
    float *o;
    if (i < 0 || i >= CAMS) return;
    o = s_view[i];
    o[0] = x; o[1] = y; o[2] = z; o[3] = rx; o[4] = ry; o[5] = rz; o[6] = zoom;
}
void PortShakeCenter(int i, float x, float y, float z) { PortShakeView(i, x, y, z, 0.0f, 0.0f, 0.0f, 0.0f); }

int PortShakeViewGet(int i, float o[7])
{
    int k, any = 0;
    if (i < 0 || i >= CAMS) return 0;
    for (k = 0; k < 7; k++) { o[k] = s_view[i][k]; any |= o[k] != 0.0f; }
    return any;
}

void PortShakeCamera(int cameraBit, float px, float py, float pz, float tx, float ty, float tz)
{
    int i;
    for (i = 0; i < CAMS; i++) {
        if (!(cameraBit & (1 << i))) continue;
        memset(&s_cam[i], 0, sizeof s_cam[i]);
        s_cam[i].on = px != 0.0f || py != 0.0f || pz != 0.0f || tx != 0.0f || ty != 0.0f || tz != 0.0f;
        s_cam[i].d[0].x = px; s_cam[i].d[0].y = py; s_cam[i].d[0].z = pz;
        s_cam[i].d[2].x = tx; s_cam[i].d[2].y = ty; s_cam[i].d[2].z = tz;
    }
}

/* the whole camera as it stands without the shake (on = 2) */
void PortShakeCameraStill(int cameraBit, const Vec *pos, const Vec *up, const Vec *target)
{
    int i;
    for (i = 0; i < CAMS; i++) {
        if (!(cameraBit & (1 << i))) continue;
        s_cam[i].on = 2;
        s_cam[i].d[0] = *pos; s_cam[i].d[1] = *up; s_cam[i].d[2] = *target;
    }
}

void PortShakeCameraClear(int cameraBit)
{
    int i;
    for (i = 0; i < CAMS; i++) if (cameraBit & (1 << i)) s_cam[i].on = 0;
}

int PortShakeStill(int cameraNo, const Vec *pos, const Vec *up, const Vec *target, Vec out[3])
{
    int k;
    const Vec *d;
    if (cameraNo < 0 || cameraNo >= CAMS || !s_cam[cameraNo].on || !PortShakeOff()) return 0;
    d = s_cam[cameraNo].d;
    if (MP5_TEST_ENV("MP5_SHAKE_LOG")) {   /* tests: which steps have a shake to leave out */
        extern u32 GlobalCounter;
        static u32 last = ~0u;
        if (last != GlobalCounter) { last = GlobalCounter; fprintf(stderr, "[shake] step %u camera %d\n", (unsigned) last, cameraNo); }
    }
    if (s_cam[cameraNo].on == 2) {
        for (k = 0; k < 3; k++) out[k] = d[k];
        return 1;
    }
    out[0].x = pos->x - d[0].x; out[0].y = pos->y - d[0].y; out[0].z = pos->z - d[0].z;
    out[1] = *up;
    out[2].x = target->x - d[2].x; out[2].y = target->y - d[2].y; out[2].z = target->z - d[2].z;
    return 1;
}

void PortShakeReset(void)
{
    memset(s_view, 0, sizeof s_view);
    memset(s_cam, 0, sizeof s_cam);
}

/* ---- Party Setup: Last Used.  config.ini, last_party=people,characters,levels,team,board,turns,pack,bonus,handicaps (numbers, 18 in all) ---- */
#define PARTY_N 18
static void party_numbers(const PortPartySetup *p, int v[PARTY_N])
{
    int i, n = 0;
    v[n++] = p->people;
    for (i = 0; i < 4; i++) v[n++] = p->chr[i];
    for (i = 0; i < 4; i++) v[n++] = p->level[i];
    v[n++] = p->team; v[n++] = p->board; v[n++] = p->turns; v[n++] = p->pack; v[n++] = p->bonus;
    for (i = 0; i < 4; i++) v[n++] = p->handicap[i];
}

void PortPartyText(const PortPartySetup *p, char *text, int n)
{
    int v[PARTY_N], i, at = 0;
    party_numbers(p, v);
    text[0] = 0;
    for (i = 0; i < PARTY_N && at < n - 1; i++) at += snprintf(text + at, (size_t) (n - at), i ? ",%d" : "%d", v[i]);
}

int PortPartyParse(const char *text, PortPartySetup *p)
{
    int v[PARTY_N], i, k, end = 0;
    if (!text) return 0;
    for (i = 0; i < PARTY_N; i++) {
        if (sscanf(text, i ? ",%2d%n" : "%2d%n", &v[i], &end) != 1) return 0;
        text += end;
    }
    if (*text) return 0;
    if (v[0] < 1 || v[0] > 4 || v[9] < 0 || v[9] > 3 || v[10] < 0 || v[10] > 5 || v[11] < 10 || v[11] > 50 || v[11] % 5 || v[12] < 0 || v[12] > 2 || v[13] < 0 || v[13] > 1) return 0;
    for (i = 0; i < 4; i++) {
        if (v[1 + i] < 0 || v[1 + i] > 7 || v[5 + i] < 0 || v[5 + i] > 3 || v[14 + i] < 0 || v[14 + i] > 9) return 0;
        for (k = 0; k < i; k++) if (v[1 + k] == v[1 + i]) return 0;
    }
    p->people = (s8) v[0];
    for (i = 0; i < 4; i++) { p->chr[i] = (s8) v[1 + i]; p->level[i] = (s8) v[5 + i]; p->handicap[i] = (s8) v[14 + i]; }
    p->team = (s8) v[9]; p->board = (s8) v[10]; p->turns = (s8) v[11]; p->pack = (s8) v[12]; p->bonus = (s8) v[13];
    return 1;
}

const PortPartySetup *PortPartyLast(void)
{
    static PortPartySetup p;
    if (!mp5s_party_last_used() || host_card_session_active()) return NULL;
    return PortPartyParse(mp5s_last_party(), &p) ? &p : NULL;
}

void PortPartyKeep(const PortPartySetup *p)
{
    char t[MP5S_PARTY_MAX];
    if (host_card_session_active()) return;
    PortPartyText(p, t, sizeof t);
    mp5s_keep_last_party(t);
}
