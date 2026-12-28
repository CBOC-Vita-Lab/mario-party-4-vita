#include "game/saveload.h"
#include "data_num/win.h"
#include "game/card.h"
#include "game/data.h"
#include "game/flag.h"
#include "game/gamework_data.h"
#ifdef TARGET_PC
#include "game/objsub.h"
#include "game/object.h"
#endif
#include "game/pad.h"
#include "game/process.h"
#include "game/sprite.h"
#include "game/window.h"

#include <stddef.h>
#include <string.h>

#ifdef TARGET_PC
#include <port/byteswap.h>
#endif

#if VERSION_ENG
#define SAVE_WRITE_BEGIN _SetFlag(FLAG_ID_MAKE(3, 0));
#define SAVE_WRITE_END _ClearFlag(FLAG_ID_MAKE(3, 0));
#else
#define SAVE_WRITE_BEGIN
#define SAVE_WRITE_END
#endif

#define SAVE_GET_PLAYER(player_idx) &saveBuf.buf[((player_idx) * sizeof(PlayerState)) + offsetof(SaveBufData, player)]
#define SAVE_GET_PLAYER_STORY(player_idx) &saveBuf.buf[((player_idx) * sizeof(PlayerState)) + offsetof(SaveBufData, playerStory)]

static s16 SLCreateSaveWin(void);
static void SLKillSaveWin(void);

extern u8 UnMountCnt;

SHARED_SYM CARDFileInfo curFileInfo;
SHARED_SYM SaveBufAll saveBuf;

u64 SLSerialNo;
SHARED_SYM s32 saveExecF;
u8 curBoxNo;
SHARED_SYM s16 curSlotNo;

#if VERSION_JP
static u8 commentTbl[2][32] = { "マリオパーティ４", "？？月？？日　データ？です。" };
static u8 sjisNumTbl[20] = "０１２３４５６７８９";
#else
static u8 commentTbl[2][32] = { "Mario Party 4", "File 0  00/00/0000" };
#endif

SHARED_SYM char *SaveFileNameTbl[] = { "MARIPA4BOX0", "MARIPA4BOX1", "MARIPA4BOX2" };

s32 SaveEnableF = 1;

static char *SlotNameTbl[] = { "A", "B" };

#if VERSION_JP
static char *slotIconMesTbl[] = { "\x0E\x16", "\x0E\x17" };
static u8 sjisSpace[] = "　";
#endif

static s32 saveMessWin = -1;

#ifdef TARGET_PC
/* A save without the "Saving" and "Please do not touch the Memory Card" windows and their 60 frames (SLSaveQuiet): the port writes the file in
 * a moment, on its own thread. Error windows (SLMessOut) still show. After FIZL0/partyboard b09e9955 (CC0). */
static BOOL saveQuietF;
#endif

s32 SLFileOpen(char *fileName)
{
    s32 result;

    if (SaveEnableF == 0) {
        return 0;
    }
    while (1) {
        result = SLCardMount(curSlotNo);
        if (result < 0) {
            return result;
        }
        result = HuCardOpen(curSlotNo, fileName, &curFileInfo);
        if (result == CARD_RESULT_NOFILE) {
            return CARD_RESULT_NOFILE;
        }
        if (result == CARD_RESULT_WRONGDEVICE) {
            SLMessOut(7);
            return CARD_RESULT_FATAL_ERROR;
        }
        if (result == CARD_RESULT_FATAL_ERROR) {
            SLMessOut(1);
            return CARD_RESULT_FATAL_ERROR;
        }
        if (result == CARD_RESULT_NOCARD) {
            SLMessOut(0);
            return CARD_RESULT_NOCARD;
        }
        if (result == CARD_RESULT_BROKEN) {
            result = HuCardSectorSizeGet(curSlotNo);
            if (result > 0 && result != 8192) {
                SLMessOut(8);
                return CARD_RESULT_WRONGDEVICE;
            }
            UnMountCnt = 0;
            result = SLMessOut(5);
            if (result == 0) {
                result = SLFormat(curSlotNo);
                if (result != 0) {
                    return result;
                }
            }
            else {
                return CARD_RESULT_NOFILE;
            }
        }
        else {
            return CARD_RESULT_READY;
        }
    }
}

static s32 SLWriteWinCreate(void)
{
    float winSize[2];
    s32 window;

#ifdef TARGET_PC
    if (saveQuietF) {
        return -1;
    }
#endif
    HuWinInit(1);
    HuWinMesMaxSizeGet(1, winSize, MAKE_MESSID(16, 11));
    window = HuWinExCreateStyled(-10000.0f, 200.0f, winSize[0], winSize[1], -1, 2);
    HuWinExAnimIn(window);
    HuWinMesSet(window, MAKE_MESSID(16, 11));
    HuWinMesWait(window);
    return window;
}

static void SLWriteWinKill(s32 window)
{
    if (window != -1) {
        HuWinExAnimOut(window);
        HuWinExCleanup(window);
    }
}

s32 SLFileCreate(char *fileName, u32 size, void *addr)
{
    u32 byteNotUsed;
    u32 filesNotUsed;
    s32 window;
    s32 result;

    if (SaveEnableF == 0) {
        return 0;
    }
    result = SLCardMount(curSlotNo);
    if (result < 0) {
        return result;
    }
    result = HuCardSectorSizeGet(curSlotNo);
    if (result < 0 && result != 8192) {
        SLMessOut(8);
        return CARD_RESULT_FATAL_ERROR;
    }
    result = HuCardFreeSpaceGet(curSlotNo, &byteNotUsed, &filesNotUsed);
    if (filesNotUsed == 0 && size > byteNotUsed) {
        SLMessOut(4);
        return CARD_RESULT_INSSPACE;
    }
    if (filesNotUsed == 0) {
        SLMessOut(2);
        return CARD_RESULT_INSSPACE;
    }
    if (size > byteNotUsed) {
        SLMessOut(3);
        return CARD_RESULT_INSSPACE;
    }
    window = SLWriteWinCreate();
    SAVE_WRITE_BEGIN
    result = HuCardCreate(curSlotNo, fileName, size, &curFileInfo);
    SAVE_WRITE_END
    if (result < 0) {
        SLWriteWinKill(window);
    }
    if (result == CARD_RESULT_NOCARD) {
        SLMessOut(0);
        return CARD_RESULT_NOCARD;
    }
    if (result < 0) {
        SLMessOut(1);
        return CARD_RESULT_FATAL_ERROR;
    }
    SAVE_WRITE_BEGIN
    result = HuCardWrite(&curFileInfo, addr, size, 0);
    SAVE_WRITE_END
    if (result < 0) {
        SLWriteWinKill(window);
    }
    if (result == CARD_RESULT_NOCARD) {
        SLMessOut(0);
        return CARD_RESULT_NOCARD;
    }
    if (result < 0) {
        SLMessOut(1);
        return CARD_RESULT_FATAL_ERROR;
    }
    SAVE_WRITE_BEGIN
    result = SLStatSet(1);
    SAVE_WRITE_END
    SLWriteWinKill(window);
    if (result < 0) {
        return result;
    }
    return 0;
}

s32 SLFileWrite(s32 length, void *addr)
{
    s32 window;
    s32 result;

    if (SaveEnableF == 0) {
        return 0;
    }
    window = SLWriteWinCreate();
#ifdef TARGET_PC
    if (!saveQuietF)
#endif
    HuPrcSleep(60);
    SAVE_WRITE_BEGIN
    result = HuCardWrite(&curFileInfo, addr, length, 0);
    if (result == 0) {
        result = SLStatSet(1);
    }
    SAVE_WRITE_END
    SLWriteWinKill(window);
    return result;
}

s32 SLFileRead(s32 length, void *addr)
{
    s32 result;

    if (SaveEnableF == 0) {
        return 0;
    }
    result = HuCardRead(&curFileInfo, addr, length, 0);
    if (result == CARD_RESULT_NOCARD) {
        SLMessOut(0);
    }
    else if (result < 0) {
        SLMessOut(1);
    }
    return result;
}

s32 SLFileClose(void)
{
    s32 result;

    if (SaveEnableF == 0) {
        return 0;
    }
    result = HuCardClose(&curFileInfo);
    return result;
}

void SLCurSlotNoSet(s16 slotno)
{
    curSlotNo = slotno;
}

void SLCurBoxNoSet(s16 boxno)
{
    curBoxNo = boxno;
}

void SLSaveFlagSet(s32 flag)
{
    if (flag == 0) {
        GWGameStat.party_continue = 0;
        GWGameStat.story_continue = 0;
    }
    SaveEnableF = flag;
}

s32 SLSaveFlagGet(void)
{
    return SaveEnableF;
}

void SLSaveDataMake(s32 erase, OSTime *time)
{
    ANIMDATA *anim_data;
    u8 *buf;
    s32 i;

    buf = saveBuf.buf;
    if (erase != 0) {
        for (i = 0; i < SAVE_BUF_SIZE; i++) {
            buf[i] = 0xFF;
        }
    }
    for (i = 0; i < 0x20; i++) {
        buf[i] = (&commentTbl[0][0])[i];
    }
    for (i = 0; i < 0x20; i++) {
        (&buf[0x20])[i] = (&commentTbl[0][0])[i + 32];
    }
    anim_data = HuSprAnimReadFile(WIN_CARD_BANNER_ANM);
    memcpy(buf + offsetof(SaveBufData, banner), anim_data->bmp->data, CARD_BANNER_WIDTH * CARD_BANNER_HEIGHT);
    memcpy(buf + offsetof(SaveBufData, bannerTlut), anim_data->bmp->palData, 512);
    anim_data = HuSprAnimReadFile(curBoxNo + WIN_CARD_BOX1_ICON_ANM);
    memcpy(buf + offsetof(SaveBufData, icon), anim_data->bmp->data, CARD_ICON_WIDTH * CARD_ICON_HEIGHT * 4);
    memcpy(buf + offsetof(SaveBufData, iconTlut), anim_data->bmp->palData, 512);
    SLSaveDataInfoSet(time);
}

void SLSaveDataInfoSet(OSTime *time)
{
    s16 year;
    s16 digit;
    OSCalendarTime sp8;

    OSTicksToCalendarTime(*time, &sp8);
#if VERSION_ENG
    saveBuf.data.comment[37] = curBoxNo + '1';
    digit = (sp8.mon + 1) / 10;
    saveBuf.data.comment[40] = digit + '0';
    digit = (sp8.mon + 1) % 10;
    saveBuf.data.comment[41] = digit + '0';
    digit = sp8.mday / 10;
    saveBuf.data.comment[43] = digit + '0';
    digit = sp8.mday % 10;
    saveBuf.data.comment[44] = digit + '0';
    year = sp8.year;
    digit = year / 1000;
    saveBuf.data.comment[46] = digit + '0';
    year -= digit * 1000;
    digit = year / 100;
    saveBuf.data.comment[47] = digit + '0';
    year -= digit * 100;
    digit = year / 10;
    saveBuf.data.comment[48] = digit + '0';
    year -= digit * 10;
    saveBuf.data.comment[49] = year + '0';
#elif VERSION_PAL
    saveBuf.data.comment[37] = curBoxNo + '1';
    digit = sp8.mday / 10;
    saveBuf.data.comment[40] = digit + '0';
    digit = sp8.mday % 10;
    saveBuf.data.comment[41] = digit + '0';
    digit = (sp8.mon + 1) / 10;
    saveBuf.data.comment[43] = digit + '0';
    digit = (sp8.mon + 1) % 10;
    saveBuf.data.comment[44] = digit + '0';
    year = sp8.year;
    digit = year / 1000;
    saveBuf.data.comment[46] = digit + '0';
    year -= digit * 1000;
    digit = year / 100;
    saveBuf.data.comment[47] = digit + '0';
    year -= digit * 100;
    digit = year / 10;
    saveBuf.data.comment[48] = digit + '0';
    year -= digit * 10;
    saveBuf.data.comment[49] = year + '0';
#else
    saveBuf.data.comment[52] = sjisNumTbl[(curBoxNo + 1) * 2];
    saveBuf.data.comment[53] = sjisNumTbl[(curBoxNo + 1) * 2 + 1];
    digit = (sp8.mon + 1) / 10;
    if (digit == 0) {
        saveBuf.data.comment[32] = sjisSpace[0];
        saveBuf.data.comment[33] = sjisSpace[1];
    }
    else {
        saveBuf.data.comment[32] = sjisNumTbl[digit * 2];
        saveBuf.data.comment[33] = sjisNumTbl[digit * 2 + 1];
    }
    digit = (sp8.mon + 1) % 10;
    saveBuf.data.comment[34] = sjisNumTbl[digit * 2];
    saveBuf.data.comment[35] = sjisNumTbl[digit * 2 + 1];
    digit = sp8.mday / 10;
    if (digit == 0) {
        saveBuf.data.comment[38] = sjisSpace[0];
        saveBuf.data.comment[39] = sjisSpace[1];
    }
    else {
        saveBuf.data.comment[38] = sjisNumTbl[digit * 2];
        saveBuf.data.comment[39] = sjisNumTbl[digit * 2 + 1];
    }
    digit = sp8.mday % 10;
    saveBuf.data.comment[40] = sjisNumTbl[digit * 2];
    saveBuf.data.comment[41] = sjisNumTbl[digit * 2 + 1];
#endif
}

void SLCommonSet(void)
{
    OSTime create_time;

    create_time = OSGetTime();
    GWGameStat.create_time = create_time;
    memcpy(&saveBuf.data.stat, &GWGameStat, sizeof(GameStat));
#ifdef TARGET_PC
    byteswap_gamestat(&saveBuf.data.stat);
#endif
    SLSaveDataInfoSet(&create_time);
}

void SLSaveBoard(void)
{
    s16 i;

    memcpy(&saveBuf.data.system, &GWSystem, sizeof(SystemState));
#ifdef TARGET_PC
    byteswap_systemstate(&saveBuf.data.system);
#endif
    for (i = 0; i < 4; i++) {
        memcpy(SAVE_GET_PLAYER(i), &GWPlayer[i], sizeof(PlayerState));
#ifdef TARGET_PC
        byteswap_playerstate((PlayerState*)SAVE_GET_PLAYER(i));
#endif
    }
}

void SLSaveBoardStory(void)
{
    s16 i;

    memcpy(&saveBuf.data.systemStory, &GWSystem, sizeof(SystemState));
#ifdef TARGET_PC
    byteswap_systemstate(&saveBuf.data.systemStory);
#endif
    for (i = 0; i < 4; i++) {
        memcpy(SAVE_GET_PLAYER_STORY(i), &GWPlayer[i], sizeof(PlayerState));
#ifdef TARGET_PC
        byteswap_playerstate((PlayerState*)SAVE_GET_PLAYER_STORY(i));
#endif
    }
}

s32 SLSave(void)
{
    s32 result;

    while (1) {
        SLCheckSumSet();
        result = SLFileOpen(SaveFileNameTbl[curBoxNo]);
        if (result == CARD_RESULT_NOFILE) {
            if (!SLSerialNoCheck()) {
                SLMessOut(9);
            }
            else {
                SLCreateSaveWin();
                result = SLFileCreate(SaveFileNameTbl[curBoxNo], 16384, &saveBuf);
                SLKillSaveWin();
                if (result >= 0) {
                    SLSerialNoGet();
                    goto block_32;
                }
            }
        }
        else {
            if (result == CARD_RESULT_NOCARD) {
                result = SLMessOut(10);
                if (result != 0) {
                    SLMessOut(11);
                    continue;
                }
                SLSaveFlagSet(0);
                break;
            }
            if (result >= 0) {
                if (!SLSerialNoCheck()) {
                    SLMessOut(9);
                }
                else {
                    SLCreateSaveWin();
                    result = SLFileWrite(16384, &saveBuf);
                    SLKillSaveWin();
                    if (result == CARD_RESULT_NOCARD) {
                        SLMessOut(0);
                    }
                    else if (result == CARD_RESULT_WRONGDEVICE) {
                        SLMessOut(7);
                    }
                    else if (result == CARD_RESULT_BROKEN) {
                        result = HuCardSectorSizeGet(curSlotNo);
                        if (result > 0 && result != 8192) {
                            SLMessOut(8);
                            goto block_36;
                        }
                        UnMountCnt = 0;
                        result = SLMessOut(5);
                        if (result == 0) {
                            result = SLFormat(curSlotNo);
                            if (result) {
                                return result;
                            }
                            continue;
                        }
                        else {
                            result = CARD_RESULT_BROKEN;
                        }
                    }
                    else if (result < 0) {
                        SLMessOut(1);
                    }
                block_32:
                    SLFileClose();
                    if (result >= 0) {
                        HuCardUnMount(curSlotNo);
                        return 1;
                    }
                }
            }
        }
    block_36:
        result = SLMessOut(10);
        if (result != 0) {
            SLMessOut(11);
        }
        else {
            SLSaveFlagSet(0);
            break;
        }
    }
    HuCardUnMount(curSlotNo);
    return 0;
}

#if VERSION_NTSC
#define SAVEWIN_POS 150
#else
#define SAVEWIN_POS 120
#endif

#if VERSION_JP
#define SAVEWIN_MESS slotIconMesTbl
#else
#define SAVEWIN_MESS SlotNameTbl
#endif

static s16 SLCreateSaveWin(void)
{
    float size[2];
    s16 window;

#ifdef TARGET_PC
    if (saveQuietF) {
        return -1;
    }
#endif
    HuWinInit(1);
    HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SAVEWIN_MESS[curSlotNo]), 0);
    HuWinMesMaxSizeGet(1, size, MAKE_MESSID(16, 68));
    window = HuWinExCreateStyled(-10000.0f, SAVEWIN_POS, size[0], size[1], -1, 2);
    saveMessWin = window;
    HuWinExAnimIn(window);
    HU_WIN_INSERT_MES_SET_PTR(window, MAKE_MESSID_PTR(SAVEWIN_MESS[curSlotNo]), 0);
    HuWinMesSet(window, MAKE_MESSID(16, 68));
    HuWinMesWait(window);
    return window;
}

#ifdef TARGET_PC
s32 SLSaveQuiet(void)
{
    s32 result;

    saveQuietF = TRUE;
    result = SLSave();
    saveQuietF = FALSE;
    return result;
}
#endif

static void SLKillSaveWin(void)
{
    if (saveMessWin != -1) {
        HuWinExAnimOut(saveMessWin);
        HuWinExCleanup(saveMessWin);
        saveMessWin = -1;
    }
}

s32 SLLoad(void)
{
    s32 result;
    u16 *save_checksum;
    u16 checksum;

    result = SLFileOpen(SaveFileNameTbl[curBoxNo]);
    if (result >= 0) {
        result = SLFileRead(16384, &saveBuf);
        SLFileClose();
        if (result >= 0) {
            save_checksum = (u16 *)&saveBuf.buf[sizeof(SaveBufData)];
            checksum = SLCheckSumGet();
            *save_checksum == checksum;
        }
    }
    HuCardUnMount(curSlotNo);
    return 0;
}

void SLLoadGameStat(void)
{
    memcpy(&GWGameStat, &saveBuf.data.stat, sizeof(GameStat));
#ifdef TARGET_PC
    byteswap_gamestat(&GWGameStat);
#endif
}

void SLLoadBoard(void)
{
    s16 i;

    memcpy(&GWSystem, &saveBuf.data.system, sizeof(SystemState));
#ifdef TARGET_PC
    byteswap_systemstate(&GWSystem);
#endif
    for (i = 0; i < 4; i++) {
        memcpy(&GWPlayer[i], SAVE_GET_PLAYER(i), sizeof(PlayerState));
#ifdef TARGET_PC
        byteswap_playerstate(&GWPlayer[i]);
#endif
        GWPlayerCfg[i].character = GWPlayer[i].character;
        GWPlayerCfg[i].pad_idx = GWPlayer[i].port;
        GWPlayerCfg[i].diff = GWPlayer[i].diff;
        GWPlayerCfg[i].iscom = GWPlayer[i].com;
        GWPlayerCfg[i].group = GWPlayer[i].team;
    }
}

void SLLoadBoardStory(void)
{
    s16 i;

    memcpy(&GWSystem, &saveBuf.data.systemStory, sizeof(SystemState));
#ifdef TARGET_PC
    byteswap_systemstate(&GWSystem);
#endif
    for (i = 0; i < 4; i++) {
        memcpy(&GWPlayer[i], SAVE_GET_PLAYER_STORY(i), sizeof(PlayerState));
#ifdef TARGET_PC
        byteswap_playerstate(&GWPlayer[i]);
#endif
        GWPlayerCfg[i].character = GWPlayer[i].character;
        GWPlayerCfg[i].pad_idx = GWPlayer[i].port;
        GWPlayerCfg[i].diff = GWPlayer[i].diff;
        GWPlayerCfg[i].iscom = GWPlayer[i].com;
        GWPlayerCfg[i].group = 0;
    }
}

#ifdef TARGET_PC
/* mp5net turn boundary / rejoin / continue (port/net/mp5net_game.c): the board part of the save (GWSystem + the four GWPlayer, in the card's byte order).
 * Get = what SLSaveBoard would write, Set = what SLLoadBoard would read.  Nothing goes to a card. */
#include "game/board/player.h"

s32 SLBoardBlobGet(u8 *out, s32 cap)
{
    SystemState sys;
    PlayerState player;
    s32 i;
    if (cap < SL_BOARD_BLOB_SIZE) {
        return -1;
    }
    memcpy(&sys, &GWSystem, sizeof(sys));
    byteswap_systemstate(&sys);
    memcpy(out, &sys, sizeof(sys));
    for (i = 0; i < 4; i++) {
        memcpy(&player, &GWPlayer[i], sizeof(player));
        byteswap_playerstate(&player);
        memcpy(out + sizeof(sys) + i * sizeof(player), &player, sizeof(player));
    }
    return SL_BOARD_BLOB_SIZE;
}

static BOOL SLIdxOk(s32 value, s32 min, s32 max)
{
    return value >= min && value <= max;
}

/* The bytes come from another console: every field the game uses as an index or a switch without a default is checked before it is loaded.
 * (star_pos, rank, color, draw dice counts are bit fields the game indexes with their full range.) */

/* The next star: is there a place left that BoardSpaceStarGetNext (board/space.c) takes?  Its rules for the first stars of each board, as masks of the places it
 * refuses.  Places that are no star space just now (type 10) only the running board knows: the search itself has a limit for those. */
static BOOL SLStarPlaceLeft(const SystemState *sys, s32 total)
{
    static const u8 first[6][3] = { // 0, 1, 2 stars so far
        { 0xC0, 0xC0, 0x00 }, { 0xC0, 0xC0, 0x00 }, { 0x00, 0x38, 0x18 }, { 0x00, 0xE0, 0x20 }, { 0x00, 0xF3, 0x00 }, { 0x00, 0x32, 0x20 }
    };
    const s32 here = 1 << sys->star_pos;
    s32 taken = sys->star_flag | here;
    if (taken == 0xFF) { // BoardSpaceStarMove: all had a star, all are free again
        taken = 0;
    }
    return ((taken | here | (total < 3 ? first[sys->board][total] : 0)) & 0xFF) != 0xFF;
}

s32 SLBoardBlobCheck(const u8 *in, s32 len)
{
    SystemState sys;
    PlayerState player;
    s32 i, j, mgNum, ports = 0, team = 0, teamBackup = 0;
    if (len != SL_BOARD_BLOB_SIZE) {
        return -1;
    }
    memcpy(&sys, in, sizeof(sys));
    byteswap_systemstate(&sys);
    for (mgNum = 0; mgInfoTbl[mgNum].ovl != (u16)DLL_NONE; mgNum++) {
    }
    if (sys.party != 1 || sys.board > 5 || sys.mg_list > 2 || sys.mess_speed > 2 || sys.save_mode > 2 || sys.max_turn < 1 || sys.max_turn > 50
        || sys.turn < 1 || sys.turn > sys.max_turn || !SLIdxOk(sys.last5_effect, 0, 4) || !SLIdxOk(sys.player_curr, 0, 3)
        || !SLIdxOk(sys.block_pos, 0, 256) || !SLIdxOk(sys.lucky_value, 0, 3) || (sys.mg_next >= mgNum && sys.mg_next != 0xFFFF)
        || !SLIdxOk(sys.mg_type, -1, 8) || sys.bowser_loss > 2 || (sys.bowser_event > 3 && sys.bowser_event != 15)) { /* (indices into bowser.c's tables) */
        return -2;
    }
    if (!SLStarPlaceLeft(&sys, sys.star_total) || !SLStarPlaceLeft(&sys, sys.star_total + 1)) { /* the next star would be looked for without end */
        return -6;
    }
    switch (sys.board) { /* GWSystem.board_data: the board module's own state (W01BoardWork, w03State, bitcopy, UnkW04 / UnkW06BoardData) */
        case 0:
            if (sys.board_data[1] > 1 || sys.board_data[2] > 1) {
                return -3;
            }
            break;
        case 2:
            if (sys.board_data[1] > 1) {
                return -3;
            }
            break;
        case 3:
            if (sys.board_data[1] > 3) {
                return -3;
            }
            break;
        case 4: {
            u32 coins;
            memcpy(&coins, &sys.board_data[0], sizeof(coins));
            if (coins > 9999 || sys.board_data[4] > 4) {
                return -3;
            }
            break;
        }
        case 5: { /* UnkW06BoardData: two bridge steps, the Bowser pause, his star space + 1 (0 = nowhere), the item seen last + 1 */
            s16 item;
            memcpy(&item, &sys.board_data[6], sizeof(item));
            if (sys.board_data[1] > 2 || sys.board_data[2] > 2 || sys.board_data[3] > 3 || sys.board_data[4] > 8 || !SLIdxOk(item, 0, 15)) {
                return -3;
            }
            break;
        }
    }
    for (i = 0; i < 4; i++) {
        memcpy(&player, in + sizeof(sys) + i * sizeof(player), sizeof(player));
        byteswap_playerstate(&player);
        if (SLIdxOk(player.port, 0, 3)) {
            if (ports & (1 << player.port)) { /* one pad, one player */
                return -4;
            }
            ports |= 1 << player.port;
        }
        if (player.character > 7 || !SLIdxOk(player.port, 0, 3) || !SLIdxOk(player.space_curr, 1, 256) || !SLIdxOk(player.space_prev, -1, 256)
            || !SLIdxOk(player.space_next, -1, 256) || !SLIdxOk(player.space_shock, -1, 256) || !SLIdxOk(player.coins, 0, 999)
            || !SLIdxOk(player.stars, 0, 999)) {
            return -4;
        }
        if (player.size > 2 || player.auto_size > 2) { /* an index into tables of three (item.c, player.c, w02Dll/roulette.c) */
            return -4;
        }
        team |= player.team << i;
        teamBackup |= player.team_backup << i; /* becomes the team again when a minigame is over */
        for (j = 0; j < 3; j++) {
            if (!SLIdxOk(player.items[j], BOARD_ITEM_NONE, BOARD_ITEM_ITEM_BAG)) {
                return -5;
            }
        }
    }
    if (sys.team) { /* two and two: BoardPlayerSameTeamFind gives player 4 to one that has no partner */
        for (i = j = 0; i < 4; i++) {
            j += team >> i & 1;
        }
        if (j != 2 || (teamBackup != 0 && teamBackup != team)) {
            return -7;
        }
    }
    return 0;
}

s32 SLBoardBlobSet(const u8 *in, s32 len)
{
    s32 i;
    if (SLBoardBlobCheck(in, len) != 0) {
        return -1;
    }
    memcpy(&saveBuf.data.system, in, sizeof(SystemState));
    for (i = 0; i < 4; i++) {
        memcpy(SAVE_GET_PLAYER(i), in + sizeof(SystemState) + i * sizeof(PlayerState), sizeof(PlayerState));
    }
    SLLoadBoard();
    return len;
}
#endif

s32 SLSerialNoGet(void)
{
    return CARDGetSerialNo(curSlotNo, &SLSerialNo);
}

BOOL SLSerialNoCheck(void)
{
    s32 result;
    u64 serialNo;

    if (SLSerialNo == 0) {
        return TRUE;
    }
    result = CARDGetSerialNo(curSlotNo, &serialNo);
    if (result < 0) {
        return TRUE;
    }
    if (serialNo != SLSerialNo) {
        return FALSE;
    }
    return TRUE;
}

BOOL SLCheckSumCheck(void)
{
    u16 *save_checksum = (u16 *)&saveBuf.buf[sizeof(SaveBufData)];
    u16 checksum = SLCheckSumGet();
#ifdef TARGET_PC
    byteswap_u16(&checksum);
#endif
    if (*save_checksum == checksum) {
        return TRUE;
    }
    return FALSE;
}

u16 SLCheckSumGet(void)
{
    u32 i;
    u32 checksum;

    for (i = checksum = 0; i < sizeof(SaveBufData); i++) {
        checksum += saveBuf.buf[i];
    }
    checksum = ~checksum;
    return (u16)checksum & 0xFFFF;
}

void SLCheckSumSet(void)
{
    u16 checksum = SLCheckSumGet();

    saveBuf.buf[sizeof(SaveBufData)] = (checksum >> 8) & 0xFF;
    saveBuf.buf[sizeof(SaveBufData) + 1] = checksum;
}

s32 SLStatSet(s32 reportF)
{
    CARDStat stat;
    s32 fileNo;
    s32 result;

    fileNo = curFileInfo.fileNo;
    result = CARDGetStatus(curSlotNo, fileNo, &stat);
    if (result == CARD_RESULT_NOCARD) {
        if (reportF != 0) {
            SLMessOut(0);
        }
        return -3;
    }
    if (result < 0) {
        if (reportF != 0) {
            SLMessOut(1);
        }
        return CARD_RESULT_FATAL_ERROR;
    }
    CARDSetCommentAddress(&stat, 0);
    CARDSetIconAddress(&stat, 64);
    CARDSetBannerFormat(&stat, CARD_STAT_BANNER_C8);
    CARDSetIconFormat(&stat, 0, CARD_STAT_ICON_C8);
    CARDSetIconFormat(&stat, 1, CARD_STAT_ICON_C8);
    CARDSetIconFormat(&stat, 2, CARD_STAT_ICON_C8);
    CARDSetIconFormat(&stat, 3, CARD_STAT_ICON_C8);
    CARDSetIconSpeed(&stat, 0, CARD_STAT_SPEED_MIDDLE);
    CARDSetIconSpeed(&stat, 1, CARD_STAT_SPEED_MIDDLE);
    CARDSetIconSpeed(&stat, 2, CARD_STAT_SPEED_MIDDLE);
    CARDSetIconSpeed(&stat, 3, CARD_STAT_SPEED_MIDDLE);
    CARDSetIconSpeed(&stat, 4, CARD_STAT_SPEED_END);
    CARDSetIconAnim(&stat, CARD_STAT_ANIM_LOOP);

    result = CARDSetStatus(curSlotNo, fileNo, &stat);
    if (result == CARD_RESULT_NOCARD) {
        if (reportF != 0) {
            SLMessOut(0);
        }
        return CARD_RESULT_NOCARD;
    }
    if (result < 0) {
        if (reportF != 0) {
            SLMessOut(1);
        }
        return CARD_RESULT_FATAL_ERROR;
    }
    return result;
}

s32 SLCardMount(s16 slotNo)
{
    s32 result;

    while (1) {
        result = HuCardMount(curSlotNo);
        if (result == CARD_RESULT_WRONGDEVICE) {
            SLMessOut(7);
            return result;
        }
        if (result == CARD_RESULT_FATAL_ERROR) {
            SLMessOut(1);
            return CARD_RESULT_FATAL_ERROR;
        }
        if (result == CARD_RESULT_NOCARD) {
            SLMessOut(0);
            return CARD_RESULT_NOCARD;
        }
        if (result == CARD_RESULT_BROKEN) {
            result = HuCardSectorSizeGet(curSlotNo);
            if (result > 0 && result != 8192) {
                SLMessOut(8);
                return CARD_RESULT_WRONGDEVICE;
            }
            UnMountCnt = 0;
            result = SLMessOut(5);
            if (result == 0) {
                result = SLFormat(curSlotNo);
                if (result != 0) {
                    return result;
                }
            }
            else {
                return CARD_RESULT_FATAL_ERROR;
            }
        }
        else {
            break;
        }
    }
    result = HuCardSectorSizeGet(curSlotNo);
    if (result < 0) {
        SLMessOut(1);
        return result;
    }
    if (result != 8192) {
        SLMessOut(8);
        return CARD_RESULT_WRONGDEVICE;
    }
    return 0;
}

s32 SLFormat(s16 slotNo)
{
    float winSize[2];
    s16 result;
    s16 window1;
    s16 window2;
    OSTime time;

    HuWinInit(1);
    HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SAVEWIN_MESS[curSlotNo]), 0);
    HuWinMesMaxSizeGet(1, winSize, MAKE_MESSID(16, 56));
    window1 = HuWinExCreateStyled(-10000.0f, SAVEWIN_POS, winSize[0], winSize[1], -1, 2);
    HuWinExAnimIn(window1);
    HU_WIN_INSERT_MES_SET_PTR(window1, MAKE_MESSID_PTR(SAVEWIN_MESS[curSlotNo]), 0);
    HuWinMesSet(window1, MAKE_MESSID(16, 56));
    HuWinMesMaxSizeGet(1, winSize, MAKE_MESSID(16, 11));
    window2 = HuWinExCreateStyled(-10000.0f, 200.0f, winSize[0], winSize[1], -1, 2);
    HuWinExAnimIn(window2);
    HuWinMesSet(window2, MAKE_MESSID(16, 11));
    HuWinMesWait(window2);
    HuPrcSleep(30);
    if (UnMountCnt & (1 << curSlotNo)) {
        HuWinExAnimOut(window1);
        HuWinExCleanup(window1);
        HuWinExAnimOut(window2);
        HuWinExCleanup(window2);
        SLMessOut(12);
        return 0;
    }
    SAVE_WRITE_BEGIN
    result = HuCardFormat(curSlotNo);
    SAVE_WRITE_END
    if (result < 0) {
        HuWinExAnimOut(window1);
        HuWinExCleanup(window1);
        HuWinExAnimOut(window2);
        HuWinExCleanup(window2);
    }
    if (result == CARD_RESULT_FATAL_ERROR) {
        SLMessOut(6);
        SLMessOut(1);
        return CARD_RESULT_FATAL_ERROR;
    }
    if (result == CARD_RESULT_NOCARD) {
        SLMessOut(0);
        return CARD_RESULT_NOCARD;
    }
    if (result == CARD_RESULT_WRONGDEVICE) {
        SLMessOut(7);
        return result;
    }
    HuWinExAnimOut(window1);
    HuWinExCleanup(window1);
    HuWinExAnimOut(window2);
    HuWinExCleanup(window2);
    CARDGetSerialNo(curSlotNo, &SLSerialNo);
    curBoxNo = 0;
    time = OSGetTime();
    SLSaveDataMake(0, &time);
    SLCheckSumSet();
    return result;
}

s16 SLMessOut(s16 mess)
{
    WindowData *var_r26;
    float size[2];
    uintptr_t slot_mess;
    s32 save_mess;
    s32 has_choice;
    s16 window;
    s16 choice;

    choice = -1;
    slot_mess = 0;
    has_choice = 0;
    HuWinInit(1);
    SLKillSaveWin();
    switch (mess) {
        case 0:
            save_mess = MAKE_MESSID(16, 2);
            break;

        case 1:
            save_mess = MAKE_MESSID(16, 83);
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            break;

        case 2:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
#if VERSION_ENG
            save_mess = MAKE_MESSID(16, 74);
#elif VERSION_PAL
            save_mess = MAKE_MESSID(16, 72);
#else
            save_mess = MAKE_MESSID(16, 5);
#endif
            break;

        case 3:
#if VERSION_ENG
            save_mess = MAKE_MESSID(16, 74);
#elif VERSION_PAL
            save_mess = MAKE_MESSID(16, 72);
#else
            save_mess = MAKE_MESSID(16, 6);
#endif
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            break;

        case 4:
            save_mess = MAKE_MESSID(16, 74);
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            break;

        case 5:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            save_mess = MAKE_MESSID(16, 4);
            has_choice = 1;
            break;

        case 6:
            save_mess = MAKE_MESSID(16, 54);
            break;
        case 7:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            save_mess = MAKE_MESSID(16, 55);
            break;

        case 8:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            save_mess = MAKE_MESSID(16, 57);
            break;

        case 9:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
            save_mess = MAKE_MESSID(16, 69);
            break;

        case 10:
            save_mess = MAKE_MESSID(16, 70);
            has_choice = 1;
            break;

        case 11:
            HU_WIN_INSERT_MES_SIZE_GET_PTR(MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]), 0);
            slot_mess = MAKE_MESSID_PTR(SlotNameTbl[curSlotNo]);
#if VERSION_ENG
            save_mess = MAKE_MESSID(16, 72);
#else
            save_mess = MAKE_MESSID(16, 76);
#endif
            break;

        case 12:
            save_mess = MAKE_MESSID(16, 80);
            break;
    }
    if (save_mess == MAKE_MESSID(16, 4)) {
        HuWinMesMaxSizeGet(1, size, MAKE_MESSID(16, 78));
    }
    else {
        HuWinMesMaxSizeGet(1, size, save_mess);
    }
    window = HuWinExCreateStyled(-10000.0f, 200.0f, size[0], size[1], -1, 2);
    var_r26 = &winData[window];
    var_r26->active_pad = 1;
    if (slot_mess != 0) {
        HU_WIN_INSERT_MES_SET_PTR(window, slot_mess, 0);
    }
    HuWinAttrSet(window, 0x10);
    HuWinExAnimIn(window);
    HuWinMesSet(window, save_mess);
    HuWinMesWait(window);
    if (has_choice) {
        choice = HuWinChoiceGet(window, 1);
        if (mess == 5 && choice == 0) {
            HuWinMesSet(window, MAKE_MESSID(16, 78));
            HuWinMesWait(window);
            choice = HuWinChoiceGet(window, 1);
        }
    }
    if (mess == 11) {
        while (!(HuPadBtnDown[0] & PAD_BUTTON_A)) {
            HuPrcVSleep();
        }
    }
    HuWinExAnimOut(window);
    HuWinExCleanup(window);
    return choice;
}
