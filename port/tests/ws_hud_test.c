/* 16:9 HUD placement (sprman.c HuSprBegin + widescreen.c) on fake sprites in typical minigame HUD layouts
 * (the layouts were measured on MP5; the rule is shared): checks that a score window and everything in it
 * get the same shift, that split lines stand where the views meet, and that START / FINISH letters stay together.  Run: port/tests/ws_hud_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include "game/sprite.h"
#include "game/animdata.h"
#include "game/esprite.h"
#include "game/hsfex.h"
#include "game/hu3d.h"
#include "port/widescreen.h"
#include "port/ws_overrides.h"

static HUSPRGRPID espGid;
s16 espGrpIDGet(void) { return espGid; }
void *HuMemDirectMalloc(HeapID heap, size_t size) { return calloc(1, size); }
void HuMemDirectFree(void *p) { free(p); }

void HuSprExecLayerInit(void) { }
void OSReport(const char *f, ...) { }

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while(0)

static ANIMDATA *Anim(int w, int h)
{
    ANIMDATA *a = calloc(1, sizeof(*a)); ANIMLAYER *l = calloc(1, sizeof(*l));
    a->bank = calloc(1, sizeof(*a->bank)); a->bank->frame = calloc(1, sizeof(*a->bank->frame)); a->pat = calloc(1, sizeof(*a->pat)); a->bmp = calloc(1, sizeof(*a->bmp));
    a->valid = ANIM_DATA_ALLOCATION_VALID; a->bankNum = a->patNum = a->bmpNum = 1; a->useNum = 1000; a->bank->timeNum = 1;
    a->pat->layerNum = 1; a->pat->layer = l; a->pat->sizeX = w; a->pat->sizeY = h; a->pat->centerX = w/2; a->pat->centerY = h/2;
    l->vtx[2] = l->vtx[4] = w; l->vtx[5] = l->vtx[7] = h;
    return a;
}
static void Dummy(HUSPRITE *sp) { }
static HUSPRGRPID Win(int w, int h, float x, float y)   /* MgScoreWinCreate */
{
    HUSPRGRPID g = HuSprGrpCreate(1); HUSPRID s = HuSprFuncCreate(Dummy, 100); ANIMDATA *bg = Anim(1, 1);
    bg->bmp->sizeX = ((w+7)&~7)/8; bg->bmp->sizeY = ((h+7)&~7)/8;
    HuSprGrpMemberSet(g, 0, s); HuSprData[s].bg = bg; HuSprGrpPosSet(g, x, y); return g;
}
static HUSPRGRPID Grp(int n, int w, float x0, float dx, float x, float y)
{
    HUSPRGRPID g = HuSprGrpCreate(n); int i;
    for(i=0; i<n; i++) { HuSprGrpMemberSet(g, i, HuSprCreate(Anim(w, w), 0, 0)); HuSprPosSet(g, i, x0+dx*i, 0); }
    HuSprGrpPosSet(g, x, y); return g;
}
static int espN;
static int Esp(int w, int h, float x, float y) { int m = espN++; HuSprGrpMemberSet(espGid, m, HuSprCreate(Anim(w, h), 0, 0)); HuSprPosSet(espGid, m, x, y); return m; }
static HUSPRITE *Spr(HUSPRGRPID g, int m) { return &HuSprData[HuSprGrpData[g].sprId[m]]; }
static float Sh(HUSPRGRPID g, int m) { float s, k; Spr(g, m)->groupMtx = &HuSprGrpData[g].mtx; HuSprWsXform(Spr(g, m), &s, &k); return s; }
/* where a sprite's centre lands in a 600 px wide picture (the coordinates of the photo sheets) */
static float X600(HUSPRGRPID g, int m)
{
    float s, k, x = HuSprGrpData[g].mtx[0][3]+Spr(g, m)->pos.x; Sh(g, m); HuSprWsXform(Spr(g, m), &s, &k);
    return (288+(x-288)*k+s+PORT_WS_PAD)*600.0f/(576+2*PORT_WS_PAD);
}
static int Ovl(const char *n) { int i; for(i=0; PortWsOvlName(i); i++) if(!strcasecmp(PortWsOvlName(i), n)) return i; printf("no module %s\n", n); exit(1); }
static void Begin(const char *title) { printf("%s\n", title); HuSprInit(); espGid = HuSprGrpCreate(HUSPR_MAX); espN = 0; }
static void Run(const char *ovl, int split) { PortWsFrameBegin(Ovl(ovl), split); HuSprBegin(); }

/* a 3D point and what is put at its Hu3D3Dto2D position (the game's own conversion, src/game/hsfex.c) stand on the same screen pixel.  The camera is the file
 * select's kind (aspect 1.2), widened by PORT_WS_SCALE in a 16:9 picture; 16:9 is shown on 960 px, 4:3 on the 725 px in the middle. */
HU3DCAMERA Hu3DCamera[HU3D_CAM_MAX];
#define EDGES 5
static const float edge[EDGES] = { -1.25f, -0.95f, 0.0f, 0.95f, 1.25f };   /* 4:3 screen position, -1..1; beyond 1 only a wide picture shows it */
static void Follow(const char *ovl, int wide)
{
    HU3DCAMERA *c = &Hu3DCamera[0]; const float t = 0.26794919f, z = 1000.0f, k = wide ? PORT_WS_SCALE : 1.0f, w = wide ? 960.0f : 725.3333f, x0 = (960.0f - w) * 0.5f;
    int i, m[EDGES], par[2]; HUSPRGRPID g[EDGES]; HuVecF p[EDGES], q[EDGES];
    Begin(ovl);
    PortWsSetMode(wide);
    c->fov = 30.0f; c->pos.x = c->pos.y = 0; c->pos.z = z; c->up.x = c->up.z = 0; c->up.y = 1; c->target.x = c->target.y = c->target.z = 0;
    par[0] = Esp(24, 24, -400, 100); par[1] = Esp(24, 24, 900, 100);   /* parked members: the group as a whole spans the frame */
    for(i=0; i<EDGES; i++) {
        p[i].x = edge[i] * z * t * 1.2f; p[i].y = 40.0f; p[i].z = 0.0f;
        Hu3D3Dto2D(&p[i], 1, &q[i]);
        m[i] = Esp(40, 16, 0, 0); HuSprPosSet(espGid, m[i], q[i].x, q[i].y - 30.0f);         /* a label above it */
        g[i] = Grp(2, 20, -10, 20, 0, 0); HuSprGrpPosSet(g[i], q[i].x, q[i].y + 30.0f);     /* a number below it */
    }
    Run(ovl, 0);
    for(i=0; i<EDGES; i++) {
        float s, sc, ndc = p[i].x / (z * t * 1.2f * k), px3 = x0 + (ndc + 1.0f) * 0.5f * w, pe, pg;
        HuSprWsXform(Spr(espGid, m[i]), &s, &sc);
        pe = x0 + (288.0f + (q[i].x - 288.0f) * sc + s + PortWsPad()) * w / (576.0f + 2.0f * PortWsPad());
        CHECK(fabsf(pe - px3) < 0.5f && sc == 1.0f, "%s label %d: 3D %.1f sprite %.1f (scale %.3f)", ovl, i, px3, pe, sc);
        s = Sh(g[i], 0); HuSprWsXform(Spr(g[i], 0), &s, &sc);
        pg = x0 + (288.0f + (q[i].x - 288.0f) * sc + s + PortWsPad()) * w / (576.0f + 2.0f * PortWsPad());
        CHECK(fabsf(pg - px3) < 0.5f && sc == 1.0f, "%s group %d: 3D %.1f sprite %.1f (scale %.3f)", ovl, i, px3, pg, sc);
        if(wide) printf("  at %4.2f: 3D %.1f, label %.1f, number %.1f px\n", edge[i], px3, pe, pg);
    }
    { float s, sc; HuSprWsXform(Spr(espGid, par[0]), &s, &sc); CHECK(sc == 1.0f, "the esprite group is stretched: %.3f", sc); }
    PortWsSetMode(1);
}

int main(void)
{
    int i, j;
    PortWsSetMode(1);
    Begin("m401: window, icon group, score group");
    {
        static const float p[4][2] = { { 55, 59 }, { 521, 59 }, { 55, 422 }, { 521, 422 } }; HUSPRGRPID w[4], ic[4], sc[4];
        for(i=0; i<4; i++) { w[i] = Win(0x50, 0x28, p[i][0], p[i][1]); ic[i] = Grp(1, 24, -21, 0, p[i][0], p[i][1]); sc[i] = Grp(2, 20, 0, 20, p[i][0]+3, p[i][1]); }
        Run("m401dll", 0);
        for(i=0; i<4; i++) { CHECK(Sh(w[i], 0) == Sh(ic[i], 0) && Sh(w[i], 0) == Sh(sc[i], 1) && fabsf(Sh(w[i], 0)) > 90, "panel %d: %.1f %.1f %.1f", i, Sh(w[i], 0), Sh(ic[i], 0), Sh(sc[i], 0)); printf("  panel %d at %.0f of 600\n", i, X600(w[i], 0)); }
    }
    Begin("m402: windows + scores, crown esprite + record");
    {
        HUSPRGRPID a = Win(0x40, 0x28, 48, 60), b = Win(0x40, 0x28, 528, 60), c = Win(0x48, 0x28, 288, 416), sa = Grp(2, 20, 0, 20, 38, 60), sb = Grp(2, 20, 0, 20, 518, 60); int cr = Esp(24, 24, 269, 416);
        Run("m402dll", 0);
        CHECK(Sh(a, 0) == Sh(sa, 0) && Sh(a, 0) < -90, "left"); CHECK(Sh(b, 0) == Sh(sb, 0) && Sh(b, 0) > 90, "right"); CHECK(Sh(c, 0) == 0 && Sh(espGid, cr) == 0, "record");
    }
    Begin("m403: four windows, three esprites and a score group each");
    {
        static const float x[4] = { 71, 191, 385, 505 }; HUSPRGRPID w[4], sc[4]; int e[4][3];
        for(i=0; i<4; i++) { w[i] = Win(0x70, 0x28, x[i], 60); sc[i] = Grp(2, 20, 0, 20, x[i]+22, 60); e[i][0] = Esp(24, 24, x[i]-38, 60); e[i][1] = Esp(24, 24, x[i]-15, 60); e[i][2] = Esp(16, 16, x[i]+4, 60); }
        Run("m403dll", 0);
        for(i=0; i<4; i++) { for(j=0; j<3; j++) CHECK(Sh(espGid, e[i][j]) == Sh(w[i], 0), "panel %d esprite %d: %.1f, window %.1f", i, j, Sh(espGid, e[i][j]), Sh(w[i], 0)); CHECK(Sh(sc[i], 0) == Sh(w[i], 0), "panel %d score", i); printf("  window %d at %.0f of 600\n", i, X600(w[i], 0)); }
    }
    Begin("m404: record window, crown; parked and frame esprites");
    {
        HUSPRGRPID w = Win(0x78, 0x28, 288, 68), s = Grp(4, 12, 0, 12, 259, 60); int cr = Esp(20, 20, 238, 60), pk = Esp(32, 32, -100, 0), f = Esp(3, 480, 432, 240); HuSprWsSet(espGid, f, PORT_WSA_FILL);
        Run("m404dll", 0);
        CHECK(Sh(w, 0) == 0 && Sh(s, 0) == 0 && Sh(espGid, cr) == 0, "record %.1f %.1f %.1f", Sh(w, 0), Sh(s, 0), Sh(espGid, cr));
        CHECK(X600(espGid, pk) < -13, "the parked sprite shows at %.0f", X600(espGid, pk)); CHECK(fabsf(X600(espGid, f)-450) < 1, "frame at %.1f", X600(espGid, f));
    }
    Begin("m406: split lines");
    {
        int l[3]; HUSPRGRPID w = Win(0x70, 0x20, 288, 420); int cr = Esp(20, 20, 236, 420); for(i=0; i<3; i++) l[i] = Esp(6, 480, 144*(i+1), 240);
        Run("m406dll", 1);
        for(i=0; i<3; i++) { printf("  line %d at %.1f of 600\n", i, X600(espGid, l[i])); CHECK(fabsf(X600(espGid, l[i])-150*(i+1)) < 1, "line %d", i); }
        CHECK(Sh(w, 0) == 0 && Sh(espGid, cr) == 0, "record %.1f %.1f", Sh(w, 0), Sh(espGid, cr));
    }
    Begin("m407: progress strip and its marks");
    {
        int bar = Esp(32, 480, 288, 240), a = Esp(24, 48, 276, 200), b = Esp(24, 48, 300, 300);
        Run("m407dll", 1); CHECK(Sh(espGid, bar) == 0 && Sh(espGid, a) == 0 && Sh(espGid, b) == 0, "%.1f %.1f %.1f", Sh(espGid, bar), Sh(espGid, a), Sh(espGid, b));
    }
    Begin("START letters: at rest and on their way");
    {
        HUSPRGRPID g = Grp(5, 56, 176, 56, 0, 240); HuSprGrpWsSet(g, PORT_WSA_SLIDE); Run("m408dll", 0);
        for(i=0; i<5; i++) CHECK(Sh(g, i) == 0, "letter %d moved %.1f", i, Sh(g, i));
        for(i=0; i<5; i++) HuSprPosSet(g, i, 600+i*56, 240);
        Run("m408dll", 0); CHECK(X600(g, 0) > 600+18, "first letter at %.0f of 600", X600(g, 0));
    }
    Begin("4:3 setting: nothing moves");
    {
        HUSPRGRPID w = Win(0x50, 0x28, 55, 59); int e = Esp(24, 24, 34, 59); PortWsSetMode(0); Run("m401dll", 0); CHECK(Sh(w, 0) == 0 && Sh(espGid, e) == 0, "moved");
    }
    Follow("modeseldll", 1); Follow("modeseldll", 0);
    Follow("w01dll", 1); Follow("w01dll", 0);
    Follow("m401dll", 1); Follow("m401dll", 0);
    Begin("a menu's 608x448 backdrop in the esprite group covers the picture in its own proportions");
    {
        int b; float s, sc; b = Esp(608, 448, 288, 240); Spr(espGid, b)->drawNo = 127; Run("modeseldll", 0); HuSprWsXform(Spr(espGid, b), &s, &sc);
        CHECK(HuSprWsCover(Spr(espGid, b)) && fabsf(sc - PORT_WS_SCALE) < 0.001f && 448.0f * sc >= 480.0f, "scale %.3f", sc);
    }
    Begin("a split view's own picture: a follower at a quarter's centre stays at that centre");
    {
        int e; float s, sc; PortWsProjNoteView(143.0f, 120.0f, 143.0f); e = Esp(24, 24, 0, 0); HuSprPosSet(espGid, e, 143.0f, 120.0f); Run("m411dll", 1);
        HuSprWsXform(Spr(espGid, e), &s, &sc); CHECK(fabsf(143.0f + s - (288.0f + (143.0f - 288.0f) * PORT_WS_SCALE)) < 0.5f, "at %.1f", 143.0f + s);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
