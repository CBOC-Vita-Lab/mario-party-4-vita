/* Checks at compile time that the structures the modules of MP4 read and write directly keep the offsets of the original game (32-bit pointers),
 * and that both names of a field (MP4's and MP5's, see HSF_ALIAS in hsfformat.h) are the same bytes.  No code. */
#include <stddef.h>
#include "game/hu3d.h"
#include "game/hsfformat.h"
#include "game/animdata.h"

#ifdef TARGET_PC
#define AT(t, f, o) _Static_assert(offsetof(t, f) == (o), #t "." #f)
#define SAME(t, a, b) _Static_assert(offsetof(t, a) == offsetof(t, b) && sizeof(((t *)0)->a) == sizeof(((t *)0)->b), #t "." #a)
#define SIZE(t, n) _Static_assert(sizeof(t) == (n), #t)
#define ENDS(t, f, n) _Static_assert(offsetof(t, f) == (n), #t " grew before " #f)

SAME(HSFSECTION, count, num); SIZE(HSFSECTION, 8); SIZE(HSFHEADER, 8 + 21*8);
SAME(HSFSCENE, color, fogColor); SIZE(HSFSCENE, 0x10);
SIZE(HSFBITMAP, 0x20); SIZE(HSFPALETTE, 0x10); SIZE(HSFMATERIAL, 0x3C); SIZE(HSFBUFFER, 0xC);
SAME(HSFFACE, type, typeSrc); SAME(HSFFACE, indices, index); SAME(HSFFACE, strip.indices, strip.index);
AT(HSFFACE, strip.count, 0x1C); AT(HSFFACE, strip.data, 0x20); AT(HSFFACE, nbt, 0x24); SIZE(HSFFACE, 0x30); SIZE(HSFFACEINDEX, 8);
SAME(HSFMESH, childrenCount, childNum); SAME(HSFMESH, children, child);
AT(HSFMESH, childrenCount, 4); AT(HSFMESH, children, 8); AT(HSFMESH, base, 0xC); AT(HSFMESH, curr, 0x30); AT(HSFMESH, mesh, 0x54);
AT(HSFMESH, face, 0xF4); AT(HSFMESH, material, 0x108); AT(HSFMESH, vtxtop, 0x12C); SIZE(HSFMESH, 0x134);
SAME(HSFCAMERA, nnear, near); SAME(HSFCAMERA, ffar, far); SIZE(HSFCAMERA, 0x28);
SAME(HSFLIGHT, ref_distance, refDistance); SAME(HSFLIGHT, ref_brightness, refBrightness); SIZE(HSFLIGHT, 0x2C);
SIZE(HSFTRACK, 0x10 + 4 /* dataTop, port only */); SIZE(HSFMOTION, 0x10); SIZE(HSFMATRIX, 0xC); SIZE(HSFCLUSTER, 0xA0);
AT(HSFDATA, object, 0x4C); AT(HSFDATA, matrix, 0x54);

AT(HU3DDRAWOBJ, matrix, 0xC); SIZE(HU3DDRAWOBJ, 0x48); SIZE(HU3DATTRANIM, 0x44);
AT(HSFCONSTDATA, hookMdlId, 4); AT(HSFCONSTDATA, drawData, 8); AT(HSFCONSTDATA, matrix, 0x10); AT(HSFCONSTDATA, hiliteMap, 0x40);
ENDS(HSFCONSTDATA, triCnt, 0x44);
AT(HU3DMODEL, layerNo, 6); AT(HU3DMODEL, motId, 8); AT(HU3DMODEL, attr, 0x50); AT(HU3DMODEL, motAttr, 0x54); AT(HU3DMODEL, motWork, 0x64);
AT(HU3DMODEL, hsf, 0xC4); AT(HU3DMODEL, pos, 0xCC); AT(HU3DMODEL, mtx, 0xF0); AT(HU3DMODEL, hookData, 0x120); ENDS(HU3DMODEL, timingHook, 0x124);
SAME(HU3DCAMERA, nnear, near); SAME(HU3DCAMERA, ffar, far); AT(HU3DCAMERA, pos, 0x14); AT(HU3DCAMERA, viewportX, 0x40); ENDS(HU3DCAMERA, aspectBase, 0x58);
SAME(HU3DPROJECTION, nnear, near); SAME(HU3DPROJECTION, ffar, far); SIZE(HU3DPROJECTION, 0x98);
SAME(HU3DSHADOW, nnear, near); SAME(HU3DSHADOW, ffar, far); AT(HU3DSHADOW, alpha, 0); AT(HU3DSHADOW, size, 2); AT(HU3DSHADOW, buf, 4); SIZE(HU3DSHADOW, 0x98);
SIZE(HU3DLIGHT, 0x44); SIZE(HU3DMOTION, 8); SIZE(HU3DPARTICLEDATA, 0x44); ENDS(HU3DPARTICLE, pair, 0x58);
SIZE(HU3DTEXANIM, 0x14); SIZE(HU3DTEXSCROLL, 0x6C);
SIZE(HU3DMOTWORK, 0x10);
#endif
