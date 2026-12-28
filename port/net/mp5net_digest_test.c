/* Unit test + cost benchmark for mp5net_digest.c (host only; not part of the game build).
 * build+run: port/net/mp5net_digest_test.sh      Stubs stand in for the game globals; a toy object manager has 200 live objects. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dolphin.h"
#include "game/gamework_data.h"
#include "game/object.h"
#include "game/pad.h"
#include "mp5net_digest.h"

GameStat GWGameStat; SystemState GWSystem; PlayerState GWPlayer[4]; PlayerConfig GWPlayerCfg[4];
s16 mgTypeCurr; u8 mgBoardHostEnableF; s16 mgQuitExtraF; u8 mgPracticeEnableF; s16 boardPlayerMdl[4]; s32 BoardModelPosGet(s16 m, Vec *d) { (void)m; (void)d; return -1; } s32 BoardModelRotGet(s16 m, Vec *d) { (void)m; (void)d; return -1; } static u32 s_brand; u32 BoardRandPortGet(void) { return s_brand; }
u16 HuPadBtn[4], HuPadBtnDown[4], HuPadBtnRep[4], _PadBtn[4], _PadBtnDown[4];
s8 HuPadStkX[4], HuPadStkY[4], HuPadSubStkX[4], HuPadSubStkY[4], HuPadErr[4];
u8 HuPadTrigL[4], HuPadTrigR[4];
u32 GlobalCounter; s32 rnd_seed = 0xD9ED; OMOVL omcurovl; u32 omovlstat;
u32 last_rnd = 1; static u32 s_frand = 1; u32 frand_port_seed_get(void) { return s_frand; }

static int s_man, s_first; static omObjData s_objs[256];
omObjData *omPortObjList(void *m, s16 *first, s16 *max) { (void)m; *first = (s16)s_first; *max = 256; return s_objs; }
static void objs_init(int n)
{
    int i;
    memset(s_objs, 0, sizeof s_objs);
    s_first = n ? 0 : -1;
    for (i = 0; i < 256; i++) { s_objs[i].stat = OM_STAT_DELETED; s_objs[i].next = s_objs[i].prev = -1; }
    for (i = 0; i < n; i++) { s_objs[i].stat = OM_STAT_NOPAUSE; s_objs[i].next = (i + 1 < n) ? i + 1 : -1; s_objs[i].prev = i - 1; s_objs[i].scale.x = s_objs[i].scale.y = s_objs[i].scale.z = 1; }
    mp5net_digest_objman_set(&s_man);
}
/* one scripted frame of "game": everything is a function of f */
static void step(uint32_t f)
{
    int i;
    s_frand = s_frand * 16807u % 2147483647u; GlobalCounter = f; rnd_seed = rnd_seed * 0x41C64E6D + 0x3039; last_rnd *= 2822053219u;
    HuPadBtn[0] = (f / 40) % 2 ? 0x100 : 0; HuPadStkX[0] = (s8)(f % 50);
    GWSystem.turn = 1 + f / 3000; GWSystem.mg_next = f / 500; GWPlayer[1].coins = 10 + (f / 97) % 40; GWPlayer[2].stars = f / 1900;
    omcurovl = (OMOVL)(f / 1500); omovlstat = 0;
    for (i = 0; i < 200; i++) { s_objs[i].trans.x = (float)(f + i) * 0.37f; s_objs[i].trans.y = (float)i; s_objs[i].rot.y = (float)(f % 360); s_objs[i].scale.z = (float)((f + i) & 7); }
}
static int run(const char *log, int frames, const char *poke)
{
    int f;
    if (log) setenv("MP5_NET_DIGEST_LOG", log, 1); else unsetenv("MP5_NET_DIGEST_LOG");
    if (poke) setenv("MP5_TEST_DESYNC_AT", poke, 1); else unsetenv("MP5_TEST_DESYNC_AT");
    memset(&GWSystem, 0, sizeof GWSystem); memset(GWPlayer, 0, sizeof GWPlayer); memset(HuPadBtn, 0, sizeof HuPadBtn);
    rnd_seed = 0xD9ED; last_rnd = 1; s_frand = 1; objs_init(200);
    for (f = 1; f <= frames; f++) { step(f); mp5net_digest_frame(f); }
    return 0;
}
int main(int argc, char **argv)
{
    int bad = 0, i;
    const Mp5DigestFrame *b;
    static Mp5DigestFrame copy;
    uint32_t h1;
    if (argc >= 2) {            /* run mode: test <frames> [poke]: the env (MP5_NET_DIGEST_LOG ...) is set by the caller */
        int frames = atoi(argv[1]), f;
        if (argc >= 3) setenv("MP5_TEST_DESYNC_AT", argv[2], 1);
        rnd_seed = 0xD9ED; last_rnd = 1; s_frand = 1; objs_init(200);
        for (f = 1; f <= frames; f++) { step(f); mp5net_digest_frame(f); }
        mp5net_digest_shutdown();
        return 0;
    }
    /* every range tiles its struct and every field reacts to a change */
    objs_init(5); step(10); mp5net_digest_frame(10); copy = *mp5net_digest_last(); h1 = copy.hash;
    for (i = 0; i < (int)sizeof(GWSystem); i++) {
        ((u8 *)&GWSystem)[i] ^= 1; mp5net_digest_frame(10); b = mp5net_digest_last();
        if (b->hash == h1 || mp5net_digest_first_diff(&copy, b) < 0) { printf("FAIL: GWSystem byte %d change not seen\n", i); bad++; }
        ((u8 *)&GWSystem)[i] ^= 1;
    }
    for (i = 0; i < (int)sizeof(PlayerState) * 4; i++) {
        ((u8 *)GWPlayer)[i] ^= 1; mp5net_digest_frame(10); b = mp5net_digest_last();
        if (b->hash == h1) { printf("FAIL: GWPlayer byte %d change not seen\n", i); bad++; }
        ((u8 *)GWPlayer)[i] ^= 1;
    }
    mp5net_digest_frame(10); if (mp5net_digest_last()->hash != h1) { printf("FAIL: not a pure function of the state\n"); bad++; }
    GWPlayer[2].coins += 1; mp5net_digest_frame(10); b = mp5net_digest_last();
    i = mp5net_digest_first_diff(&copy, b); printf("field of a GWPlayer[2].coin change: %d = %s\n", i, mp5net_digest_field_name(i));
    if (strcmp(mp5net_digest_field_name(i), "GWPlayer[2].coins")) { printf("FAIL: wrong field name\n"); bad++; }
    GWPlayer[2].coins -= 1;
    s_objs[3].trans.x += 1.f; mp5net_digest_frame(10); i = mp5net_digest_first_diff(&copy, mp5net_digest_last()); printf("object move: %s\n", mp5net_digest_field_name(i));
    if (strcmp(mp5net_digest_field_name(i), "obj[3]")) { printf("FAIL: object field\n"); bad++; }
    printf("%s (%d failures)\n", bad ? "FAILED" : "unit checks OK", bad);
    return bad != 0;
}
