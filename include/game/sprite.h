#ifndef _GAME_SPRITE_H
#define _GAME_SPRITE_H

#include "port/id_guard.h"
#include "dolphin.h"
#include "game/data.h"
#include "game/humath.h"
#include "game/memory.h"

#include "version.h"

#define HUSPR_MAX 384
#define HUSPR_GRP_MAX 256

#define HUSPR_NONE -1
#define HUSPR_GRP_NONE -1

#define HUSPR_ATTR_NOANIM 0x1
#define HUSPR_ATTR_LOOP 0x2
#define HUSPR_ATTR_DISPOFF 0x4
#define HUSPR_ATTR_LINEAR 0x8
#define HUSPR_ATTR_FUNC 0x10
#define HUSPR_ATTR_NOPAUSE 0x20
#define HUSPR_ATTR_REVERSE 0x40
#define HUSPR_ATTR_ADDCOL 0x80
#define HUSPR_ATTR_INVCOL 0x100

#include "game/animdata.h"

struct hu_sprite;

#define HuSprAnimReadFile(data_id) (HuSprAnimRead(HuDataSelHeapReadNum((data_id), MEMORY_DEFAULT_NUM, HEAP_DATA)))

typedef struct HuSprite_s HUSPRITE;

typedef s16 HUSPRID;
typedef s16 HUSPRGRPID;

typedef void (*HUSPRFUNC)(HUSPRITE *);

struct HuSprite_s {
    u8 r;
    u8 g;
    u8 b;
    u8 drawNo;
    s16 animNo;
    s16 bank;
    s16 attr;
    s16 dirty;
    s16 prio;
    float time;
    HuVec2f pos;
    float zRot;
    HuVec2f scale;
    float speed;
    float a;
    GXTexWrapMode wrapS;
    GXTexWrapMode wrapT;
    s16 uvScaleX;
    s16 uvScaleY;
    Mtx *groupMtx;
    union {
        ANIMDATA *data;
        HUSPRFUNC func;
    };
    ANIMPAT *patP;
    ANIMFRAME *frameP;
    s16 work[4];
    ANIMDATA *bg;
    u16 bgBank;
    s16 scissorX;
    s16 scissorY;
    s16 scissorW;
    s16 scissorH;
};

typedef struct HuSprGrp_s {
#ifdef TARGET_PC
    union { s16 capacity; s16 sprNum; }; /* MP4's and MP5's name */
#else
    s16 capacity;
#endif
    HuVec2f pos;
    float zRot;
    HuVec2f scale;
    HuVec2f center;
#ifdef TARGET_PC
    union { s16 *members; s16 *sprId; };
#else
    s16 *members;
#endif
    Mtx mtx;
#ifdef TARGET_PC
    s16 work[4]; /* MP5's; only at the end */
#endif
} HUSPRGRP;

SHARED_SYM extern HUSPRITE PORT_ID_TABLE(HuSprData, HUSPR_MAX);
#ifdef PORT_ID_FRONT
#define HuSprData (&HuSprDataTbl[1])
#endif
SHARED_SYM extern HUSPRGRP PORT_ID_TABLE(HuSprGrpData, HUSPR_GRP_MAX);
#ifdef PORT_ID_FRONT
#define HuSprGrpData (&HuSprGrpDataTbl[1])
#endif

void HuSprInit(void);
void HuSprClose(void);
void HuSprExec(s16 draw_no);
void HuSprBegin(void);
HUSPRITE *HuSprCall(void);
void HuSprFinish(void);
void HuSprPauseSet(BOOL value);
ANIMDATA *HuSprAnimRead(void *data);
void HuSprAnimLock(ANIMDATA *anim);
s16 HuSprCreate(ANIMDATA *anim, s16 prio, s16 bank);
s16 HuSprFuncCreate(HUSPRFUNC func, s16 prio);
s16 HuSprGrpCreate(s16 capacity);
s16 HuSprGrpCopy(s16 group);
void HuSprGrpMemberSet(s16 group, s16 member, s16 sprite);
void HuSprGrpMemberKill(s16 group, s16 member);
void HuSprGrpKill(s16 group);
void HuSprKill(s16 sprite);
void HuSprAnimKill(ANIMDATA *anim);
void HuSprAttrSet(s16 group, s16 member, s32 attr);
void HuSprAttrReset(s16 group, s16 member, s32 attr);
void HuSprPosSet(s16 group, s16 member, float x, float y);
void HuSprZRotSet(s16 group, s16 member, float z_rot);
void HuSprScaleSet(s16 group, s16 member, float x, float y);
void HuSprTPLvlSet(s16 group, s16 member, float tp_lvl);
void HuSprColorSet(s16 group, s16 member, u8 r, u8 g, u8 b);
void HuSprSpeedSet(s16 group, s16 member, float speed);
void HuSprBankSet(s16 group, s16 member, s16 bank);
void HuSprGrpPosSet(s16 group, float x, float y);
void HuSprGrpCenterSet(s16 group, float x, float y);
void HuSprGrpZRotSet(s16 group, float z_rot);
void HuSprGrpScaleSet(s16 group, float x, float y);
void HuSprGrpTPLvlSet(s16 group, float tp_lvl);
#if !defined(HUSPR_USE_OLD_DEFS) || !defined(__MWERKS__)
void HuSprGrpDrawNoSet(s16 group, s32 draw_no);
#endif
void HuSprDrawNoSet(s16 group, s16 member, s32 draw_no);
void HuSprPriSet(s16 group, s16 member, s16 prio);
void HuSprGrpScissorSet(s16 group, s16 x, s16 y, s16 w, s16 h);
void HuSprScissorSet(s16 group, s16 member, s16 x, s16 y, s16 w, s16 h);
ANIMDATA *HuSprAnimMake(s16 sizeX, s16 sizeY, s16 dataFmt);
void HuSprBGSet(s16 group, s16 member,  ANIMDATA *bg, s16 bg_bank);
void HuSprSprBGSet(s16 sprite, ANIMDATA *bg, s16 bg_bank);
void AnimDebug(ANIMDATA *anim);

void HuSprDispInit(void);
void HuSprDisp(HUSPRITE *sprite);
#if !defined(HUSPR_USE_OLD_DEFS) || !defined(__MWERKS__)
void HuSprTexLoad(ANIMDATA *anim, s16 bmp, s16 slot, GXTexWrapMode wrap_s, GXTexWrapMode wrap_t, GXTexFilter filter);
#endif
void HuSprExecLayerSet(s16 draw_no, s16 layer);

#ifdef TARGET_PC
void HuSprAnimNoSetPause(s16 group, s16 member, s16 animNo);
/* 16:9: where a sprite / group goes in a wide picture, for code that knows better than the generic rule (PORT_WSA_* of port/ws_overrides.h; 0 = the rule).
 * PORT_WSA_CENTRE: positions that come from Hu3D3Dto2D or slide across the screen; PORT_WSA_FILL: positions and sizes made from a camera viewport. */
void HuSprWsSet(s16 group, s16 member, s16 anchor);
void HuSprGrpWsSet(s16 group, s16 anchor);
void HuSprWsXform(HUSPRITE *sp, float *shift, float *scale);
void HuSprWsCoverSet(s16 group, s16 member);   /* 16:9: a photo that covers the picture */
BOOL HuSprWsCover(HUSPRITE *sp);
#endif

#endif
