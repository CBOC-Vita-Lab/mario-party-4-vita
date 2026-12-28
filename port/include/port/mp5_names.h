/* Mario Party 5's names for engine things the port layer's own pages use (port/net/ui, port/vita/src/ui), on top of Mario Party 4's headers.
 * Include it after the game headers.  Game code never includes this. */
#ifndef PORT_MP5_NAMES_H
#define PORT_MP5_NAMES_H
#include "game/window.h"
#include "game/memory.h"

typedef s16 HUWINID;
typedef HeapID HEAPID;
#define MESSNUM_PTR(ptr) MAKE_MESSID_PTR(ptr)
#define HUWIN_NONE (-1)
#define HUWIN_MAX 32
#define HUWIN_POS_CENTER (-10000.0f)
#define HUWIN_CHOICE_NONE (-1)
#define HUWIN_CHOICE_MAX 16
#define HUWIN_ATTR_NONE 0
#define HUWIN_ATTR_NOCANCEL (1 << 4)
#define HUWIN_ATTR_ALIGN_CENTER (1 << 11)
#define HUWIN_ATTR_ALIGN_RIGHT (1 << 12)
#define HUWIN_MESCOL_BLACK 0
#define HUWIN_MESCOL_BLUE 1
#define HUWIN_MESCOL_RED 2
#define HUWIN_MESCOL_MAGENTA 3
#define HUWIN_MESCOL_GREEN 4
#define HUWIN_MESCOL_CYAN 5
#define HUWIN_MESCOL_ORANGE 6
#define HUWIN_MESCOL_WHITE 7
#define HUWIN_STAT_NONE 0
#define HUWIN_STAT_DRAWMES 1
#define HUWIN_STAT_KEYWAIT 2
#define HUWIN_STAT_CHOICE 3
#endif
