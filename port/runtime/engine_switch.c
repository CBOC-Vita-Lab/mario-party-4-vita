/* MP5_ENGINE=0: every optimisation of the game-side engine off at once (each one keeps its own switch; one that is set explicitly stays as set).
 * The first step of a bisection: a fault that stays with MP5_ENGINE=0 comes from the engine files themselves (docs/ENGINE-PLAN.md, section 2), not from an optimisation.
 * MP5_ENGINE=1 or unset: the defaults. */
#include <stdio.h>
#include <stdlib.h>
#include "port/opt_note.h"

void PortEngineSwitches(void)
{
    static const char *const off[] = {
        "MP5_GPU_SKIN", "MP5_HSF_DIRECT", "MP5_STATIC_BAKE", "MP5_MESH_LOD", "MP5_RIG", "MP5_CROWD", "MP5_FACECULL", "MP5_CULL3D", "MP5_POSEHOLD", "MP5_MOTPLAN",
        "MP5_MOTMEMO", "MP5_MOTFLAGS", "MP5_SHAPEONCE", "MP5_CAMMOT", "MP5_SKIP_DRAW", "MP5_SKIN_WORKER", "MP5_LAZY_SETTLE", "MP5_LATE_SETTLE", "MP5_DEFER_FREE",
        "MP5_DEFER_DRAWDONE", "MP5_CAM_LAZY", "MP5_HOOK_IDLE", "MP5_HOOK_NOWAIT", "MP5_PART_IDLE", "MP5_PART_DOUBLE", "MP5_PART_VIEWS", "MP5_PART_BATCH", "MP5_SPR_BATCH",
        "MP5_SHADOW_HALF", "MP5_COPY_HALF", "MP5_SHADOW_TRIM", "MP5_DRAWLESS", "MP5_E2", "MP5_LIGHT_EXACT",
    };
    const char *e = getenv("MP5_ENGINE");
    unsigned i;
    if(!e || e[0] != '0') {
        return;
    }
    for(i = 0; i < sizeof(off) / sizeof(off[0]); i++) {
        setenv(off[i], "0", 0);
    }
    fprintf(stderr, "[engine] MP5_ENGINE=0: %u optimisations off\n", i);
}

void PortOptOff(const char *what, const char *why)
{
    static const char *said[32];
    unsigned i;
    for(i = 0; i < sizeof(said) / sizeof(said[0]) && said[i]; i++) {
        if(said[i] == what) {
            return;
        }
    }
    if(i < sizeof(said) / sizeof(said[0])) {
        said[i] = what;
    }
    fprintf(stderr, "[engine] OFF: %s: %s\n", what, why);
}
