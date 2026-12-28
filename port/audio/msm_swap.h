/* In-place byte swapping of the msm file tables (see msm_swap.c). Included by src/msm under BYTESWAPPING. */
#ifndef PORT_MSM_SWAP_H
#define PORT_MSM_SWAP_H
#include "game/msm_data.h"

void msmSwapHeader(MSM_HEADER *h);
void msmSwapInfo(MSM_INFO *info);
void msmSwapGrpInfo(MSM_GRP_INFO *info, s32 size);
void msmSwapGrpHead(MSM_GRP_HEAD *head);
void msmSwapAuxParam(MSM_AUXPARAM *aux, s32 size);
void msmSwapMus(MSM_MUS *mus, s32 size);
void msmSwapSe(MSM_SE *se, s32 size);
void msmSwapStreamHeader(MSM_STREAM_HEADER *h);
void msmSwapStreamPackList(u32 *list, s32 count);
void msmSwapStreamPacks(void *packs, u32 packBase, const u32 *list, s32 streamMax);
void msmSwapAdpcmParams(SND_ADPCMSTREAM_INFO *info, s32 size);
void *msmPortMalloc(u32 size);
void msmPortFree(void *ptr);

/* audio_sync.c: msm's stream reads (their own thread while the mixer runs free, the DVD queue otherwise) */
BOOL port_audio_stream_read(DVDFileInfo *fileInfo, void *addr, s32 len, s32 off, DVDCallback cb);
void port_audio_lock(void);
void port_audio_unlock(void);

#endif
