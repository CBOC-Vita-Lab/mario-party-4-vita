/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube button pictures that minigames and menus draw from their own data (sprites and model textures, not the message
 * font's icons, which prompts.c replaces) are redrawn with the Vita button that plays that role.  Pictures are recognised by
 * a hash of their texels, so no Nintendo picture is stored here.  List of pictures, hashes and rectangles: FIZL0/partyboard
 * 9f5e0901 (N150, CC0).  Redrawn in place, in the picture's own format: no extra memory, nothing to free. */
#ifndef MP4_BUTTON_ART_H
#define MP4_BUTTON_ART_H
#ifdef __cplusplus
extern "C" {
#endif

struct AnimData_s;
struct HsfBitmap_s;

/* HuSprAnimRead, on a freshly read animation */
void mp4_button_art_anim(struct AnimData_s *anim);
/* after LoadHSF's BitmapLoad */
void mp4_button_art_models(struct HsfBitmap_s *bitmaps, int count);
/* the control layout changed: pictures in memory that show buttons are redrawn */
void mp4_button_art_refresh(void);

/* hardware free core (also the host test): texels are big-endian GameCube tiles */
enum { MP4_ART_ANM = 0, MP4_ART_HSF = 1 };
typedef struct {
    int kind;       /* MP4_ART_* */
    int fmt;        /* ANIM_BMP_* or HSF_BMPFMT_* */
    int pix_size;   /* HSF colour-indexed: below 8 means C4 */
    int w, h;
    int levels;     /* mip levels stored after the first one, plus one */
    void *data;
    void *pal;
    int pal_num;
    int pal_shared; /* another picture uses this palette: do not rewrite entries */
} MP4ArtBmp;
/* vs[role] = VS_* of controls_layout.h for each GCB_* role.  Returns the index of the matched picture, or -1. */
int mp4_button_art_patch(const MP4ArtBmp *bmp, const int *vs);
int mp4_button_art_count(void);

#ifdef __cplusplus
}
#endif
#endif
