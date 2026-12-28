/* WS1/WS2: override tables for the 16:9 (native) layout.  Edited by whoever fixes a scene; the generic rules live in widescreen.c.
 *
 * Generic rule (no row needed): a 2D element (sprite group, window, text block) whose 4:3 x-centre (0..576 logical px) is in the left third
 * (< 192) moves out to the left edge by PORT_WS_PAD (93.2 px), in the right third (> 384) to the right edge; the centre third stays; an element
 * that is >= 576 px wide (a plate / background) is stretched to fill the 16:9 width.  Settings > HUD: Centred switches the edge move off.
 *
 * Group rows (kGroup): { scene, group, path mask, anchor, x-range } - 'scene' is the module name from ovl_table.h ("instdll"), 'group' is the HUSPRGRPID
 * (-1 = every group of the scene), 'path' is PORT_WSP_SPRITE / PORT_WSP_TEXT / PORT_WSP_ALL, 'anchor' is a PORT_WSA_*, and [x0, x1) restricts the row to
 * groups whose 4:3 centre x is in that range (use -1e9 .. 1e9 for no restriction).  The first matching row wins.  Find a group id with MP5_WS_LOG=2
 * (logs every group the generic rule placed, once per change: scene, group id, 4:3 box, decision).
 *
 * Scene rows (kScene): flags per module (PORT_WSF_*).
 *
 * Both tables end with a { NULL } row.  Keep rows in scene order; one comment line per row saying what it fixes.   */
#include "port/test_env.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "port/ws_overrides.h"

typedef struct { const char* ovl; int group; int path; int anchor; float x0, x1; } WsGroupRow;
typedef struct { const char* ovl; unsigned flags; } WsSceneRow;

#define ANY_X -1.0e9f, 1.0e9f

static const WsGroupRow kGroup[] = {
    /* boot logos: the plate is the logo sprite itself; keep its size and extend the plate colour out to the edges (stretching would distort the logo) */
    { "bootdll", -1, PORT_WSP_SPRITE, PORT_WSA_EXTEND, ANY_X },
    { NULL, 0, 0, 0, 0, 0 }
};

static const WsSceneRow kScene[] = {
    /* staff roll: names slide in from the side; edge anchoring would make them jump mid-slide */
    { "staffdll", PORT_WSF_HUD_CENTRED },
    /* screens whose 2D panels are paired with 3D models placed at fixed sprite positions (Hu3D2Dto3D: portraits, podiums, preview boxes): the layout stays
     * together in the middle, plates still fill the width */
    /* camera 0 (320x240) renders what is copied into a texture: m411 the Photo Finish puzzle picture, m423 the same kind of pass */
    { "m411dll", PORT_WSF_CAM0_43 | PORT_WSF_BLEED },
    { "m414dll", PORT_WSF_BLEED },
    { "m443dll", PORT_WSF_BLEED },   /* four views of 208 lines: 32 black lines at the top and bottom */
    { "m423dll", PORT_WSF_CAM0_43 },
    { "resultdll", PORT_WSF_HUD_CENTRED },
    { "modeseldll", PORT_WSF_HUD_CENTRED },
    { "mgmodedll", PORT_WSF_HUD_CENTRED },
    { NULL, 0 }
};

/* HUDWS / WSGAPS: painted backdrops (boards, curtains, sky strips, walls) that were cut to the 4:3 view; what each mode does: port/ws_overrides.h.
 * PORT_WSB_EXTEND: a clamped power-of-two texture goes on mirrored, a repeating one goes on repeating, any other is stretched; an object may only be listed when
 * nothing stands behind it.  PORT_WSB_MIRROR_*: a few more faces, no other change, for scenery whose texture does not end where the mesh ends.  The names (and
 * material numbers) are those of the module's own HSF models.  The flat clear colours set by the modules (Hu3DBGColorSet, WS4/WS5) stay as a last resort. */
#define EXTEND(e) (e), PORT_WSB_EXTEND, 0, -1, 0.0f
#define SCALE(e) (e), PORT_WSB_SCALE, 0, -1, 0.0f
#define EXTEND_ROWS(e) (e), PORT_WSB_EXTEND_ROWS, 0, -1, 0.0f
#define UP(e, part) (e), PORT_WSB_UP, 0, -1, (part)
#define MIRROR_X(w, side, mat) (w), PORT_WSB_MIRROR_X, (side), (mat), 0.0f
#define MIRROR_Z(w, side, mat, inner) (w), PORT_WSB_MIRROR_Z, (side), (mat), (inner)
#define PLANE(e) (e), PORT_WSB_PLANE, 0, -1, 0.0f
#define APRON(w, mat, y) (w), PORT_WSB_APRON, 0, (mat), (y)
#define ACROSS_X(w, side) (w), PORT_WSB_ACROSS_X, (side), -1, 0.0f
static const PortWsBackRow kBackdrop[] = {
    { "m404dll", "ground", PLANE(0.25f) },         /* the polka dot cloth */
    { "m408dll", "ocean", PLANE(0.35f) },
    { "m408dll", "seabed", MIRROR_X(100.0f, 3, -1) },
    { "m408dll", "seabed", MIRROR_Z(100.0f, 3, -1, 0.0f) },
    { "m409dll", "sora", EXTEND(0.35f) },          /* sky, desert and the two layers of clouds */
    { "m409dll", "bg", EXTEND(0.35f) },
    { "m409dll", "kumo2", EXTEND(0.35f) },
    { "m409dll", "kumo3", EXTEND(0.35f) },
    { "m412dll", "sky", EXTEND(0.5f) },
    { "m412dll", "snow1", 740.0f, PORT_WSB_APRON, PORT_WSB_MIN, 2, 38.0f },   /* snow under the ragged left edge (the pond's reflection showed there) */
    { "m415dll", "cube7", EXTEND(0.35f) },
    { "m416dll", "bmerge7", MIRROR_Z(30.0f, 2, -1, 0.0f) },     /* the round room's wall and bench */
    { "m417dll", "yuka", MIRROR_X(10.0f, 3, -1) },              /* the paving round the pool */
    { "m417dll", "yuka", MIRROR_Z(10.0f, 1, -1, 0.0f) },
    { "m418dll", "sky", EXTEND(0.35f) },
    { "m418dll", "green", EXTEND(0.3f) },
    { "m418dll", "mountain2", MIRROR_X(10.0f, 3, -1) },
    { "m420dll", "obj10", EXTEND(0.35f) },         /* the sky behind the two docks */
    { "m420dll", "obj18", EXTEND(0.35f) },         /* the sea */
    { "m421dll", "grid1", MIRROR_Z(30.0f, 1, -1, 0.0f) },       /* the tiled floor */
    { "m423dll", "bmerge29", EXTEND(0.35f) },      /* the stadium: sky, pitch, wall, rails, seats */
    { "m423dll", "grid1", MIRROR_X(300.0f, 3, -1) },
    { "m423dll", "cube13", 1300.0f, PORT_WSB_EXTEND_ROWS, 0, -1, 1100.0f },
    { "m423dll", "bmerge10", MIRROR_X(300.0f, 3, -1) },
    { "m423dll", "bmerge11", MIRROR_X(300.0f, 3, -1) },
    { "m423dll", "bmerge12", MIRROR_X(300.0f, 3, -1) },
    { "m423dll", "grid2", MIRROR_X(300.0f, 1, -1) },
    { "m423dll", "grid5", MIRROR_X(300.0f, 2, -1) },
    { "m424dll", "grid1", PLANE(0.3f) },           /* the factory floor */
    { "m425dll", "sora", MIRROR_X(10.0f, 3, -1) },
    { "m434dll", "bg", MIRROR_X(250.0f, 3, -1) },  /* the wood, then grass under everything */
    { "m434dll", "bg", APRON(1500.0f, 4, -75.0f) },
    { "m438dll", "jimenl", MIRROR_X(200.0f, 3, -1) },           /* the lava, two layers */
    { "m438dll", "lava", MIRROR_X(200.0f, 3, -1) },
    { "m439dll", "start_y", APRON(1500.0f, 1, -10.0f) },        /* the canyon: ground under each piece of the path */
    { "m439dll", "goal_y", APRON(1500.0f, 3, -10.0f) },
    { "m439dll", "bunki-ay", APRON(1500.0f, 8, -10.0f) },
    { "m439dll", "bunki_by", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "long_ay", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "long_by", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "long_cy", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "short_ay", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "short_by", APRON(1500.0f, 1, -10.0f) },
    { "m439dll", "short_cy", APRON(1500.0f, 1, -10.0f) },
    { "m449dll", "back", MIRROR_Z(30.0f, 2, -1, 0.0f) },        /* the painted wall and its fence */
    { "m449dll", "kumo", MIRROR_Z(30.0f, 2, -1, 0.0f) },
    { "m449dll", "obj172", MIRROR_Z(30.0f, 2, -1, 0.0f) },
    { "m451dll", "wall", EXTEND(0.15f) },          /* the wall the puzzle hangs on */
    { NULL }
};

#ifndef MELEE_VITA_RELEASE
/* MP5_WS_ROWS=file (test builds): rows from a text file in place of the table, to try numbers without a build.
 * One row a line: module object mode(number of PORT_WSB_*) ext side mat part most */
static const PortWsBackRow* rows_from_file(void)
{
    static PortWsBackRow rows[256];
    static char names[256][2][32];
    static int n = -1;
    const char* f = MP5_TEST_ENV("MP5_WS_ROWS");
    if (n < 0) {
        FILE* fp = f ? fopen(f, "r") : NULL;
        char line[256];
        n = 0;
        while (fp && n < 255 && fgets(line, sizeof line, fp)) {
            int mode = 0, side = 0, mat = -1;
            float ext = 0.0f, part = 0.0f, most = 0.0f;
            if (line[0] == '#' || sscanf(line, "%31s %31s %d %f %d %d %f %f", names[n][0], names[n][1], &mode, &ext, &side, &mat, &part, &most) < 4) continue;
            rows[n].ovl = names[n][0]; rows[n].obj = names[n][1]; rows[n].mode = (unsigned char)mode; rows[n].ext = ext;
            rows[n].side = (unsigned char)side; rows[n].mat = (short)mat; rows[n].part = part; rows[n].most = most;
            n++;
        }
        if (fp) fclose(fp);
    }
    return n > 0 ? rows : NULL;
}
#endif

const PortWsBackRow* PortWsBackdrop(const char* ovl, int i)
{
    const PortWsBackRow *r, *table = kBackdrop;
    if (!ovl) return NULL;
#ifndef MELEE_VITA_RELEASE
    if (rows_from_file()) table = rows_from_file();
#endif
    for (r = table; r->ovl; r++) {
        if (strcasecmp(r->ovl, ovl)) continue;
        if (i-- == 0) return r;
    }
    return NULL;
}

int PortWsOverrideAnchor(const char* ovl, int group, int path, float x43)
{
    const WsGroupRow* r;
    if (!ovl) return PORT_WSA_AUTO;
    for (r = kGroup; r->ovl; r++) {
        if (strcasecmp(r->ovl, ovl)) continue;
        if (r->group >= 0 && r->group != group) continue;
        if (!(r->path & path)) continue;
        if (x43 < r->x0 || x43 >= r->x1) continue;
        return r->anchor;
    }
    return PORT_WSA_AUTO;
}

unsigned PortWsSceneFlags(const char* ovl)
{
    const WsSceneRow* r;
    unsigned f = 0;
    if (!ovl) return 0;
    for (r = kScene; r->ovl; r++)
        if (!strcasecmp(r->ovl, ovl)) f |= r->flags;
    return f;
}

/* WS2: every minigame module (m3xx / m4xx) draws its split screens wide: the cameras' aspect is widened per viewport (Hu3DCameraSet) and the split-screen HUD
 * follows its quarter (PORT_WSA_SPREAD, chosen in widescreen.c for a picture with partial viewports). */
int PortWsSplitWide(const char* ovl)
{
    static int off = -1;   /* MP5_WS_SPLIT=0: the old behaviour (split screens stay 4:3), for before/after pictures */
    if (off < 0) { const char* e = MP5_TEST_ENV("MP5_WS_SPLIT"); off = e && *e == '0'; }
    return !off && ovl && (ovl[0] == 'm' || ovl[0] == 'M') && ovl[1] >= '3' && ovl[1] <= '4' && ovl[2] >= '0' && ovl[2] <= '9' && ovl[3] >= '0' && ovl[3] <= '9' && !strcasecmp(ovl + 4, "dll");
}

/* MP4: split screens and framed views of every module are drawn wide (each viewport's projection is widened, so nothing is stretched).
 * MP5_WS_SPLIT=0 (test builds): the old behaviour, for before/after pictures. */
int PortWsOverrideBlocked(const char* ovl, int blocked)
{
    const char* e = MP5_TEST_ENV("MP5_WS_SPLIT");
    (void)ovl;
    return (e && *e == '0') ? blocked : 0;
}
