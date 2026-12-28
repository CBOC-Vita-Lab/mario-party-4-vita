/* Party Board's port/dolassets.h, for our build: the Nintendo-owned blobs are plain buffers filled from the player's disc by
 * NinDataLoad() (port/runtime/nindata.c), so the names are arrays, not GetDolIncludeData() calls. */
#ifndef PORT_DOLASSETS_H_
#define PORT_DOLASSETS_H_
#include "port/nindata.h"
#ifdef __cplusplus
extern "C" {
#endif
extern unsigned char ank8x8_4b[], Ascii8x8_1bpp[], nintendoData[];
extern unsigned char hiliteData[], hiliteData2[], hiliteData3[], hiliteData4[];
extern unsigned char refMapData0[], refMapData1[], refMapData2[], refMapData3[], refMapData4[];
extern unsigned char toonMapData[], toonMapData2[];
extern unsigned char coveropen_en[], fatalerror_en[], loading_en[], nodisc_en[], retryerror_en[], wrongdisc_en[];
#ifdef __cplusplus
}
#endif
#endif
