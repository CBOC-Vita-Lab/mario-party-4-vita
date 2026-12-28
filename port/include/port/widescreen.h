/* E3: true 16:9 (960x544) for the MP5 Vita port.  Model: Melee HD (platforms/vita-hd/src/widescreen.c).
 *
 * Geometry.  The game draws into a logical 640x480 EFB; its projections use aspect HU_DISP_ASPECT (576/480 = 1.2) and the sprite ortho is
 * 0..576 x 0..480, shown on a 4:3 screen.  For the 960x544 screen the horizontal view is widened by PORT_WS_SCALE = (960/544)/(4/3) = 1.3235:
 *   - 3D: perspective aspect * PORT_WS_SCALE (vertical fov unchanged); the EFB still is 640x480, the present layer stretches it to 960x544.
 *   - 2D: sprite ortho becomes -PORT_WS_PAD .. 576+PORT_WS_PAD (PORT_WS_PAD = 93.2 logical px), so HUD and sprites keep their 4:3 layout
 *     centred and unscaled; sprite coordinates outside 0..576 are the new side areas.
 *   - 3D -> 2D helpers (Hu3D3Dto2D / Hu3D2Dto3D) need NO change: they work in sprite logical coordinates, which keep their scale.
 *   - EFB pixel coordinates are NOT the old logical*640/576 any more: use PortWsEfbX() / PortWsEfbY() for copy rectangles derived from 2D positions.
 * Per picture the game decides wide or 4:3 (PortWsFrameBegin(), called at the start of Hu3DExec) and tells the present side with
 * port_present_set_wide() (port/aspect.h). */
#ifndef PORT_WIDESCREEN_H
#define PORT_WIDESCREEN_H
#ifdef __cplusplus
extern "C" {
#endif

#define PORT_WS_SCREEN_ASPECT (960.0f / 544.0f)
#define PORT_WS_SCALE (PORT_WS_SCREEN_ASPECT / (4.0f / 3.0f))
#define PORT_WS_LOGICAL_W 576.0f                                   /* HU_DISP_WIDTH */
#define PORT_WS_PAD (PORT_WS_LOGICAL_W * (PORT_WS_SCALE - 1.0f) * 0.5f)   /* 93.2 logical px each side */

/* user option: 0 = 4:3 (original) everywhere, 1 = 16:9 native (default, every scene), 2 = same as 1 (kept for old test scripts) */
void PortWsSetMode(int mode);
int  PortWsGetMode(void);

/* per picture: decide, set port_present_set_wide().  Call at the start of Hu3DExec (before any camera/ortho is set up).
 * ovl: current module (omcurovl), blocked: 1 when a camera shows a partial viewport (split screen / picture in picture): the picture stays 4:3. */
void PortWsFrameBegin(int ovl, int blocked);

int   PortWsActive(void);        /* 1 while the picture being drawn is wide */
float PortWsScale(void);         /* PORT_WS_SCALE when active else 1 */
float PortWsPad(void);           /* PORT_WS_PAD when active else 0 */
float PortWsAspect(float a);     /* a * PortWsScale() */
/* for code that builds a projection of its own (board spaces, screen-copy texture projection) instead of reading HU3DCAMERA::aspect: the game's aspect `a` widened
 * exactly when Hu3DCameraSet widens a camera with this viewport.  MP5_WS_PROJ=0 (test builds): the old, unwidened value. */
float PortWsViewAspect(float a, float vpX, float vpY, float vpW, float vpH);
float PortWsCoverScale(void);    /* PortWsScale() for a hand-made full-screen quad's half width (depth / colour clears); 1 with MP5_WS_PROJ=0 */

/* logical sprite coordinate -> EFB pixel (640x480), for the old `x * (640.0/576.0)` idiom */
float PortWsEfbX(float logicalX);
float PortWsEfbY(float logicalY);
void  PortWsScissorX(float *x, float *w);   /* a 4:3-layout sprite scissor (EFB columns) -> the same sprites in a wide picture */
float PortWsEfbPad(void);        /* EFB-pixel ortho (0..640) used for 4:3-shaped content: extend it to -pad..640+pad (wide) so it is not stretched */

/* the policy: 0 = 4:3 pillarbox (scene relies on the 4:3 frame), 1 = wide when its cameras allow.  ovl = index of ovl_table.h. */
int  PortWsSceneAllowsWide(int ovl);

/* viewport tests on HU3DCAMERA viewport fields (logical 640x480 EFB pixels) */
int  PortWsViewportIsFull(float vpX, float vpY, float vpW, float vpH);       /* the whole EFB: the camera is widened */
int  PortWsViewportWidens(float vpX, float vpY, float vpW, float vpH);       /* WS2: full or big partial viewport of a wide picture: widen its aspect */
void PortWsCameraBegin(int cameraNo, float x, float y, float w, float h);     /* per camera pass: a PORT_WSF_INSET scene's copied-out picture is drawn with the 4:3 layout */
void PortWsCameraEnd(void);                                 /* after the last camera */
int  PortWsViewportInset(int cameraNo, float x, float y, float w, float h);   /* a view inside a frame of the 2D layout (PORT_WSF_INSET): not widened, placed with PortWsInsetX */
/* PORT_WSF_BLEED: the view (x, y, w, h) is made larger up to the edge of the picture; what it showed stays on its pixels.  Returns 0 when nothing changes;
 * else proj gets the matching off-centre projection and cullW / cullH how much further the view reaches than a centred one (1 = as before). */
int  PortWsBleed(float *x, float *y, float *w, float *h, float proj[4][4], float *cullW, float *cullH);
void PortWsInsetX(float *x, float *w);                      /* EFB columns of the 4:3 layout -> the same place in the centred layout of a wide picture; a full width stays */
int  PortWsViewportBlocksWide(float vpX, float vpY, float vpW, float vpH);   /* a partial view big enough to be on screen: picture stays 4:3 */

/* WS1: 2D placement in a wide picture.  See widescreen.c and ws_overrides.c.  HuSprBegin calls PortWsGroupBegin() and PortWsGroupSet() for every
 * sprite group (4:3 horizontal extent of its members, in sprite logical px); HuSprDisp / the window text read PortWsGroupXform() and apply it with
 * PortWsMtxPlace() to the sprite's final model-view matrix.  All of it is a no-op while the picture is 4:3. */
void PortWsGroupBegin(void);
void PortWsGroupSet(int group, int path, float minx, float maxx);
int  PortWsGroupExtend(int group);   /* 1: draw this group's plates edge-extended (PORT_WSA_EXTEND) */
void PortWsGroupXform(int group, float* shift, float* scale);
void PortWsPlace(int group, int anchor, int path, float minx, float maxx, float* shift, float* scale);   /* one element; anchor: PORT_WSA_*, AUTO = the scene's rule */
void PortWsGroupForce(int group, float shift, float scale);   /* a group that follows another element (a score window) */
const char* PortWsOvlName(int ovl);   /* module name of an OMOVL number, NULL when there is none */
int  PortWsIsMinigame(void);     /* the picture belongs to a minigame module (m3xx / m4xx) */
float PortWsGroupShift(int group);   /* WS3: the group's horizontal shift (sprite px) in a wide picture, else 0 */
void PortWsMtxPlace(float m[3][4], float shift, float scale);
int  PortWsMovieFill(float m[3][4], float w, float h);   /* Settings > Movies = Fill: zoom a full-frame movie's matrix until it covers 16:9, proportions kept */

/* 2D things that follow 3D things.  Hu3D3Dto2D answers in the 4:3 sprite space, which is right in a wide picture too (the camera is widened by the same factor
 * as the sprite space), so such an element must get no HUD placement at all.  Hu3D3Dto2D notes its answers; HuSprGrpPosSet / HuSprPosSet (so also espPosSet)
 * recognise one (exactly the same x, y within 96: a looser match would catch fixed HUD positions by chance in a busy minigame).  A module that changes x before it places the element notes the final position itself; `viewCx` is the sprite-space
 * centre of the 4:3 view the object is seen in (288: the whole frame; a split view's own centre otherwise). */
typedef struct { float x, shift; unsigned char on; } PortWsFollow;
void PortWsProjNote(float x, float y);
void PortWsProjNoteView(float x, float y, float viewCx);
void PortWsFollowSet(PortWsFollow *f, float x, float y);
float PortWsFollowShift(const PortWsFollow *f);   /* the element's shift in this picture */

#ifdef __cplusplus
}
#endif
#endif
