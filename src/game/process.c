#include "game/process.h"
#include "dolphin/os.h"
#include "game/memory.h"

#ifdef __MWERKS__
#include "game/jmp.h"
#endif

#define FAKE_RETADDR 0xA5A5A5A5

#define EXEC_NORMAL 0
#define EXEC_SLEEP 1
#define EXEC_CHILDWATCH 2
#define EXEC_KILLED 3

#ifdef TARGET_PC
static cothread_t processthread;
static u8 thread_arg;
extern void host_os_thread_forget(cothread_t co) __attribute__((weak));

// Native stacks are larger than the PowerPC ones (pointer-sized locals, printf, no red zone tricks):
// scale the requested size and enforce a minimum. Overridable at build time.
#ifndef PORT_PROCESS_MIN_STACK
#ifdef TARGET_VITA
#define PORT_PROCESS_MIN_STACK 0x40000
#else
#define PORT_PROCESS_MIN_STACK 0x100000
#endif
#endif
// MP5_STACK_CHECK=1 (test switch): each process stack is painted at creation and measured when the process is destroyed; a new deepest use is
// reported.  The first 512 bytes of the block are libco's saved registers, the stack grows down towards them.
extern char *getenv(const char *name);
#define PRC_PAINT 0x5AFEC0DEu
static struct { cothread_t th; u32 size; void (*func)(void); } s_prcStk[512];
static u32 s_prcStkDeepest;
static int PrcStackCheckOn(void)
{
    static int on = -1;
    if(on < 0) {
        const char *e = getenv("MP5_STACK_CHECK");
        on = e && *e && *e != '0';
    }
    return on;
}
static void PrcStackPaint(cothread_t th, u32 size, void (*func)(void))
{
    u32 *p = (u32 *)((u8 *)th + 512);
    u32 *end = (u32 *)((u8 *)th + size - 64);
    unsigned i;
    if(!PrcStackCheckOn()) {
        return;
    }
    while(p < end) {
        *p++ = PRC_PAINT;
    }
    for(i = 0; i < 512; i++) {
        if(!s_prcStk[i].th || s_prcStk[i].th == th) {
            s_prcStk[i].th = th;
            s_prcStk[i].size = size;
            s_prcStk[i].func = func;
            break;
        }
    }
}
static void PrcStackMeasure(cothread_t th)
{
    unsigned i;
    u32 *p, *end;
    u32 used;
    if(!PrcStackCheckOn()) {
        return;
    }
    for(i = 0; i < 512 && s_prcStk[i].th != th; i++) {
    }
    if(i == 512) {
        return;
    }
    p = (u32 *)((u8 *)th + 512);
    end = (u32 *)((u8 *)th + s_prcStk[i].size - 64);
    while(p < end && *p == PRC_PAINT) {
        p++;
    }
    used = (u32)((u8 *)th + s_prcStk[i].size - (u8 *)p);
    if(used > s_prcStkDeepest) {
        s_prcStkDeepest = used;
        OSReport("process> stack use %u of %u bytes (func %p)\n", used, s_prcStk[i].size, (void *)s_prcStk[i].func);
    }
    s_prcStk[i].th = NULL;
}
/* Always on, two loads per step: a guard at the low end of every process stack (above libco's saved registers). The stacks are ordinary memory
 * with no guard page, so without it a stack that is too small only shows as damage somewhere else. */
#define PRC_GUARD_A 0x5AFE57ACu
#define PRC_GUARD_B 0xC0DE57ACu
static u32 *PrcGuard(cothread_t th)
{
    return (u32 *)((u8 *)th + 496);
}
static void PrcGuardSet(cothread_t th)
{
    PrcGuard(th)[0] = PRC_GUARD_A;
    PrcGuard(th)[1] = PRC_GUARD_B;
}
static void PrcGuardCheck(cothread_t th, u16 prio)
{
    u32 *g = PrcGuard(th);
    static u32 told;
    if((g[0] != PRC_GUARD_A || g[1] != PRC_GUARD_B) && told < 8) {
        told++;
        fprintf(stderr, "[prc] process %p (prio %d) ran over the end of its stack\n", (void *)th, prio);
        PrcGuardSet(th);
    }
}
#else
static jmp_buf processjmpbuf;
#endif
static Process *processtop;
static Process *processcur;
static u16 processcnt;
u32 procfunc;

void HuPrcInit(void)
{
    processcnt = 0;
    processtop = NULL;
}

static void LinkProcess(Process **root, Process *process)
{
    Process *src_process = *root;

    if (src_process && (src_process->prio >= process->prio)) {
        while (src_process->next && src_process->next->prio >= process->prio) {
            src_process = src_process->next;
        }

        process->next = src_process->next;
        process->prev = src_process;
        src_process->next = process;
        if (process->next) {
            process->next->prev = process;
        }
    }
    else {
        process->next = (*root);
        process->prev = NULL;
        *root = process;
        if (src_process) {
            src_process->prev = process;
        }
    }
}
static void UnlinkProcess(Process **root, Process *process)
{
    if (process->next) {
        process->next->prev = process->prev;
    }
    if (process->prev) {
        process->prev->next = process->next;
    }
    else {
        *root = process->next;
    }
}

#ifdef TARGET_PC
/* On the console a process starts by branching to func with LR = func (jump.lr), so a process function that returns simply starts
 * again. A libco entry that returns hits crash(), so loop here. (thread -> function: a thread looks itself up once, when it starts) */
static struct { cothread_t th; void (*func)(void); } s_prcEntry[512];
static unsigned s_prcEntryN;
static void PrcEntry(void)
{
    cothread_t me = co_active();
    void (*func)(void) = NULL;
    unsigned i;
    for(i = 0; i < 512 && !func; i++) {
        unsigned k = (s_prcEntryN - 1 - i) & 511;
        if(s_prcEntry[k].th == me) {
            func = s_prcEntry[k].func;
        }
    }
    while(1) {
        func();
    }
}
#endif

Process *HuPrcCreate(void (*func)(void), u16 prio, u32 stack_size, s32 extra_size)
{
    Process *process;
    size_t alloc_size;
    void *heap;
    if (stack_size == 0) {
        stack_size = 2048;
    }
#ifdef TARGET_PC
    // the stack is owned by the coroutine, not carved from the process heap
    stack_size = stack_size * 2 > PORT_PROCESS_MIN_STACK ? stack_size * 2 : PORT_PROCESS_MIN_STACK;
    alloc_size = HuMemMemoryAllocSizeGet(sizeof(Process)) + HuMemMemoryAllocSizeGet(extra_size);
#else
    alloc_size = HuMemMemoryAllocSizeGet(sizeof(Process)) + HuMemMemoryAllocSizeGet(stack_size) + HuMemMemoryAllocSizeGet(extra_size);
#endif
    if (!(heap = HuMemDirectMalloc(HEAP_SYSTEM, alloc_size))) {
        OSReport("process> malloc error size %d\n", alloc_size);
        return NULL;
    }
    HuMemHeapInit(heap, alloc_size);
    process = HuMemMemoryAlloc(heap, sizeof(Process), FAKE_RETADDR);
    process->heap = heap;
    process->exec = EXEC_NORMAL;
    process->stat = 0;
    process->prio = prio;
    process->sleep_time = 0;
#ifdef TARGET_PC
    process->thread = co_create(stack_size, PrcEntry);
    if (!process->thread) {
        OSReport("process> co_create error size %u\n", stack_size);
        HuMemDirectFree(heap);
        return NULL;
    }
    PrcStackPaint(process->thread, stack_size, func);
    PrcGuardSet(process->thread);
    s_prcEntry[s_prcEntryN & 511].th = process->thread;
    s_prcEntry[s_prcEntryN & 511].func = func;
    s_prcEntryN++;
#else
    process->base_sp = ((uintptr_t)HuMemMemoryAlloc(heap, stack_size, FAKE_RETADDR)) + stack_size - 8;
    gcsetjmp(&process->jump);
    process->jump.lr = (u32)func;
    process->jump.sp = process->base_sp;
#endif
    process->dtor = NULL;
    process->user_data = NULL;
    LinkProcess(&processtop, process);
    process->child = NULL;
    process->parent = NULL;
    processcnt++;
#ifdef TARGET_PC
    {
        static u16 peak = 24;
        if (processcnt > peak) {
            peak = processcnt;
            if (peak % 8 == 0 || PrcStackCheckOn()) {
                OSReport("process> %d processes, stack of the last %u bytes\n", processcnt, stack_size);
            }
        }
    }
#endif
    return process;
}

void HuPrcChildLink(Process *parent, Process *child)
{
    HuPrcChildUnlink(child);
    if (parent->child) {
        parent->child->first_child = child;
    }
    child->next_child = parent->child;
    child->first_child = NULL;
    parent->child = child;
    child->parent = parent;
}

void HuPrcChildUnlink(Process *process)
{
    if (process->parent) {
        if (process->next_child) {
            process->next_child->first_child = process->first_child;
        }
        if (process->first_child) {
            process->first_child->next_child = process->next_child;
        }
        else {
            process->parent->child = process->next_child;
        }
        process->parent = NULL;
    }
}

Process *HuPrcChildCreate(void (*func)(void), u16 prio, u32 stack_size, s32 extra_size, Process *parent)
{
    Process *child = HuPrcCreate(func, prio, stack_size, extra_size);
#ifdef TARGET_PC
    if (!child) {
        return NULL;
    }
#endif
    HuPrcChildLink(parent, child);
    return child;
}

void HuPrcChildWatch()
{
    Process *curr = HuPrcCurrentGet();
    if (curr->child) {
        curr->exec = EXEC_CHILDWATCH;

#ifdef TARGET_PC
        thread_arg = 1;
        co_switch(processthread);
#else
        if (gcsetjmp(&curr->jump) == 0)
        {
            gclongjmp(&processjmpbuf, 1);
        }
#endif
    }
}

#ifdef TARGET_PC
s32 HuPrcCountGet(void)
{
    return processcnt;
}
#endif

Process *HuPrcCurrentGet()
{
    return processcur;
}

static s32 SetKillStatusProcess(Process *process)
{
    if (process->exec != EXEC_KILLED) {
        HuPrcWakeup(process);
        process->exec = EXEC_KILLED;
        return 0;
    }
    else {
        return -1;
    }
}

s32 HuPrcKill(Process *process)
{
    if (process == NULL) {
        process = HuPrcCurrentGet();
    }
    HuPrcChildKill(process);
    HuPrcChildUnlink(process);
    return SetKillStatusProcess(process);
}

void HuPrcChildKill(Process *process)
{
    Process *child = process->child;
    while (child) {
        if (child->child) {
            HuPrcChildKill(child);
        }
        SetKillStatusProcess(child);
#ifdef TARGET_PC
        child->parent = NULL; /* the list ends with the parent, whose block may be free before the child gets to unlink itself from it */
#endif
        child = child->next_child;
    }
    process->child = NULL;
}

static void gcTerminateProcess(Process *process)
{
    if (process->dtor) {
        process->dtor();
    }
    UnlinkProcess(&processtop, process);
    processcnt--;
#ifdef TARGET_PC
    thread_arg = 2;
    // A killed process is ended from the scheduler itself (HuPrcCall): there is no coroutine to leave then
    if (co_active() != processthread) {
        co_switch(processthread);
    }
#else
    gclongjmp(&processjmpbuf, 2);
#endif
}

void HuPrcEnd()
{
    Process *process = HuPrcCurrentGet();
    HuPrcChildKill(process);
    HuPrcChildUnlink(process);
    gcTerminateProcess(process);
}

void HuPrcSleep(s32 time)
{
    Process *process = HuPrcCurrentGet();
    if (time != 0 && process->exec != EXEC_KILLED) {
        process->exec = EXEC_SLEEP;
        process->sleep_time = time;
    }
#ifdef TARGET_PC
    thread_arg = 1;
    co_switch(processthread);
#else
    if (gcsetjmp(&process->jump) == 0) {
        gclongjmp(&processjmpbuf, 1);
    }
#endif
}

void HuPrcVSleep()
{
    HuPrcSleep(0);
}

void HuPrcWakeup(Process *process)
{
    process->sleep_time = 0;
}

void HuPrcDestructorSet2(Process *process, void (*func)(void))
{
    process->dtor = func;
}

void HuPrcDestructorSet(void (*func)(void))
{
    Process *process = HuPrcCurrentGet();
    process->dtor = func;
}

#if defined(TARGET_PC) && defined(__i386__)
/* host tests (MP5_TEST_STUCK): where every process waits, as return addresses for addr2line.  libco/x86.c keeps the stack pointer and ebp of a waiting process
 * in the first two words of its block; without frame pointers the stack is searched for code addresses instead */
void HuPrcTestDump(void)
{
    extern char __executable_start[], etext[];
    Process *p;
    for (p = processtop; p; p = p->next) {
        const u32 *r = p->thread, *sp;
        int n;
        fprintf(stderr, "[prcdump] prio %d stat %x exec %d sleep %d:", p->prio, p->stat, p->exec, (int)p->sleep_time);
        if (p->thread == co_active()) { fprintf(stderr, " running\n"); continue; }
        sp = (const u32 *)r[0];
#ifdef MP5_SANITIZE
        fprintf(stderr, " %x", (unsigned)sp[0]);
        for (sp = (const u32 *)r[1], n = 0; sp && n < 12 && sp[1] > (u32)__executable_start && sp[1] < (u32)etext; n++) { fprintf(stderr, " %x", (unsigned)sp[1]); if (sp[0] <= (u32)sp) break; sp = (const u32 *)sp[0]; }
#else
        { int k; for (k = n = 0; k < 400 && n < 14; k++) if (sp[k] > (u32)__executable_start && sp[k] < (u32)etext) { fprintf(stderr, " %x", (unsigned)sp[k]); n++; } }
#endif
        fprintf(stderr, "\n");
    }
}
#endif

#ifdef MP5_SANITIZE
__attribute__((no_sanitize("address"))) /* looks at the header of a process' heap */
#endif
void HuPrcCall(s32 tick)
{
    Process *process;
    s32 ret;
    processcur = processtop;
#ifdef TARGET_PC
    thread_arg = ret = 0;
    processthread = co_active();
    while (1) {
        ret = thread_arg;
        switch (ret) {
            case 2:
                if (host_os_thread_forget) {
                    host_os_thread_forget(processcur->thread);
                }
                PrcStackMeasure(processcur->thread);
                co_delete(processcur->thread);
                { /* the next one first: the original went on reading the block after its free */
                    Process *ended = processcur;
                    if (((u8 *)(ended->heap))[4] == 165) {
                        processcur = ended->next;
                        HuMemDirectFree(ended->heap);
                        break;
                    }
                }
#else
    ret = gcsetjmp(&processjmpbuf);
    while (1) {
        switch (ret) {
            case 2:
#endif
                HuMemDirectFree(processcur->heap);
            case 1:
                // memory_block->magic
                if (((u8 *)(processcur->heap))[4] != 165) {
#ifdef TARGET_PC
                    /* The console's sign of a stack that grew into its heap; here the stacks are elsewhere, so something wrote over this
                     * block. The original stops for ever at this point. Say what is there and go on. */
                    static u32 told;
                    if (told < 8) {
                        const u32 *w = processcur->heap;
                        told++;
                        fprintf(stderr, "[prc] the memory block of process %p (prio %d, exec %d) was overwritten: %08X %08X %08X %08X\n",
                            (void *)processcur, processcur->prio, processcur->exec, (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
                    }
                    processcur = processcur->next;
#else
                    printf("stack overlap error.(process pointer %x)\n", processcur);
                    while (1)
                        ;
#endif
                }
                else {
                    processcur = processcur->next;
                }
                break;
        }
        process = processcur;
        if (!process) {
            return;
        }
#ifdef __MWERKS__
        // unused
        procfunc = process->jump.lr;
#endif
        if ((process->stat & (PROCESS_STAT_PAUSE | PROCESS_STAT_UPAUSE)) && process->exec != EXEC_KILLED) {
#ifdef TARGET_PC
            thread_arg = 1;
#endif
            ret = 1;
            continue;
        }
        switch (process->exec) {
            case EXEC_SLEEP:
                if (process->sleep_time > 0) {
                    process->sleep_time -= tick;
                    if (process->sleep_time <= 0) {
                        process->sleep_time = 0;
                        process->exec = EXEC_NORMAL;
                    }
                }
#ifdef TARGET_PC
                thread_arg = 1;
#endif
                ret = 1;
                break;

            case EXEC_CHILDWATCH:
                if (process->child) {
#ifdef TARGET_PC
                    thread_arg = 1;
#endif
                    ret = 1;
                }
                else {
                    process->exec = EXEC_NORMAL;
#ifdef TARGET_PC
                    thread_arg = 0;
#endif
                    ret = 0;
                }
                break;

            case EXEC_KILLED:
#ifdef TARGET_PC
                HuPrcEnd();
                break;
#else
                process->jump.lr = (u32)HuPrcEnd;
#endif
            case EXEC_NORMAL:
#ifdef TARGET_PC
                co_switch(process->thread);
                PrcGuardCheck(process->thread, process->prio);
#else
                gclongjmp(&process->jump, 1);
#endif
                break;
        }
    }
}

void *HuPrcMemAlloc(s32 size)
{
    Process *process = HuPrcCurrentGet();
    return HuMemMemoryAlloc(process->heap, size, FAKE_RETADDR);
}

void HuPrcMemFree(void *ptr)
{
    HuMemMemoryFree(ptr, FAKE_RETADDR);
}

void HuPrcSetStat(Process *process, u16 value)
{
    process->stat |= value;
}

void HuPrcResetStat(Process *process, u16 value)
{
    process->stat &= ~value;
}

void HuPrcAllPause(s32 flag)
{
    Process *process = processtop;
    if (flag) {
        while (process != NULL) {
            if (!(process->stat & PROCESS_STAT_PAUSE_EN)) {
                HuPrcSetStat(process, PROCESS_STAT_PAUSE);
            }

            process = process->next;
        }
    }
    else {
        while (process != NULL) {
            if (process->stat & PROCESS_STAT_PAUSE) {
                HuPrcResetStat(process, PROCESS_STAT_PAUSE);
            }

            process = process->next;
        }
    }
}

void HuPrcAllUPause(s32 flag)
{
    Process *process = processtop;
    if (flag) {
        while (process != NULL) {
            if (!(process->stat & PROCESS_STAT_UPAUSE_EN)) {
                HuPrcSetStat(process, PROCESS_STAT_UPAUSE);
            }

            process = process->next;
        }
    }
    else {
        while (process != NULL) {
            if (process->stat & PROCESS_STAT_UPAUSE) {
                HuPrcResetStat(process, PROCESS_STAT_UPAUSE);
            }

            process = process->next;
        }
    }
}
