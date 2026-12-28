#include "game/memory.h"
#include "dolphin/os.h"

#ifdef TARGET_PC
/* The Mario Party 5 port's heap (same block layout and same first-fit placement as the original below): a free-list hint per heap, and
 * frees that wait until the renderer has read the last picture. */
#include "port/game_main.h"
#include "port/test_env.h"
#include <stdlib.h>
#include <string.h>

// The port targets 32-bit pointers only (PS Vita, x86 -m32): the block header (32 bytes) and the (u32) address
// arithmetic below rely on it. Party Board's 64-bit variant (64-byte header, uintptr_t fields) is not carried over.
typedef char port_assert_32bit_pointers[(sizeof(void *) == 4) ? 1 : -1];

#define DATA_GET_BLOCK(ptr) ((MEMORY_BLOCK *)(((char *)(ptr))-32))
#define BLOCK_GET_DATA(block) (((char *)(block))+32)

#define MEM_ALLOC_SIZE(size) (((size)+63) & 0xFFFFFFE0)

typedef struct MemoryBlock_s MEMORY_BLOCK;

#ifdef MP5_SANITIZE
/* Host build with AddressSanitizer: a block's header and slack are red zones, free memory is poisoned.  The allocator itself reads the headers unchecked. */
#include <sanitizer/asan_interface.h>
#define SAN_RAW __attribute__((no_sanitize("address")))
#define SAN_HEAP(p, n) ASAN_POISON_MEMORY_REGION(p, n)
#define SAN_ALLOC(p, n) ASAN_UNPOISON_MEMORY_REGION(p, n)
#define SAN_FREE(p, n) ASAN_POISON_MEMORY_REGION(p, n)
#else
#define SAN_RAW
#define SAN_HEAP(p, n)
#define SAN_ALLOC(p, n)
#define SAN_FREE(p, n)
#endif

struct MemoryBlock_s {
    s32 size;
    u8 magic;
    u8 flag;
    u8 home; /* 1..5: the game heap (HeapID + 1) this used block was asked from; 0: a heap inside a block (a process) */
    MEMORY_BLOCK *prev;
    MEMORY_BLOCK *next;
    u32 num;
    u32 retAddr;
};

static void *HuMemMemoryAlloc2(void *heap, s32 size, u32 num, u32 retAddr);

/* MP5_DEFER_FREE (default 1; 0: as before).  A free has to wait until the renderer's front end has read the last picture (it may
 * still read the block).  Between the end of one picture's submission and the end of Hu3DExec (main.c, only with the late settle on):
 *  - a block allocated in that window was never seen by the last picture: it is freed at once, with no wait;
 *  - any other block is queued and really freed, in call order, when the window closes (by then the front end has passed).
 * A queued block keeps flag 1 and gets another magic, so nothing hands it out, frees it twice or counts it by number.
 * What is done when depends only on the game's own calls, never on how far the front end is: net-play consoles keep equal heaps.
 * MP5_DEFER_CHECK=1 (test): fill a queued block with 0xDB as it is really freed. */
#define MEM_DEFER_MAGIC 166
#define MEM_DEFER_MAX 512
#define MEM_NEW_MAX 256

static struct {
    void *ptr;
    u32 retAddr;
} s_memDefer[MEM_DEFER_MAX];
static MEMORY_BLOCK *s_memNew[MEM_NEW_MAX];
static s32 s_memDeferNum, s_memNewNum;
static int s_memWindow, s_memDeferOn = -1, s_memDeferCheck;
u32 HuMemDeferStats[4]; /* queued, freed at once (new block), flushes for room in the queue, flushes for heap room */

static void mem_free_real(void *ptr, u32 retAddr, int isNew);
static void mem_grow_trim(void);

SAN_RAW void HuMemDeferFlush(void)
{
    s32 i;
    for(i = 0; i < s_memDeferNum; i++) {
        DATA_GET_BLOCK(s_memDefer[i].ptr)->magic = 165;
        mem_free_real(s_memDefer[i].ptr, s_memDefer[i].retAddr, 0);
    }
    s_memDeferNum = 0;
}

int HuMemDeferPending(void)
{
    return s_memDeferNum != 0;
}

SAN_RAW void HuMemDeferOpen(void)
{
    if(s_memDeferOn < 0) {
        const char *e = MP5_TEST_ENV("MP5_DEFER_FREE");
        const char *c = MP5_TEST_ENV("MP5_DEFER_CHECK");
        s_memDeferOn = (!e || atoi(e) != 0) ? 1 : 0;
        s_memDeferCheck = c && atoi(c) != 0;
    }
    if(s_memDeferOn && !s_memWindow) {
        s_memWindow = 1;
        s_memNewNum = 0;
    }
}

SAN_RAW void HuMemDeferClose(void)
{
    HuMemDeferFlush();
    s_memWindow = 0;
    s_memNewNum = 0;
    mem_grow_trim();
}

/* In a party between consoles (net/mp5net_game.c) a new block is all zero.  Some modules read work fields they never set (m401 fn_2_8E74: unk18), and what
 * an old block left there depends on what each console did before the party. */
int HuMemPortZeroNew;

SAN_RAW static void *mem_note_new(MEMORY_BLOCK *block, s32 size)
{
    SAN_ALLOC(BLOCK_GET_DATA(block), size);
    if(HuMemPortZeroNew) {
        memset(BLOCK_GET_DATA(block), 0, size);
    }
    if(s_memWindow && s_memNewNum < MEM_NEW_MAX) { /* full: the block counts as old */
        s_memNew[s_memNewNum++] = block;
    }
    return BLOCK_GET_DATA(block);
}

/* 1 = the free is taken care of */
SAN_RAW static int mem_defer_free(MEMORY_BLOCK *block, void *ptr, u32 retAddr)
{
    s32 i;
    if(!s_memWindow) {
        return 0;
    }
    for(i = s_memNewNum - 1; i >= 0; i--) {
        if(s_memNew[i] == block) {
            const u8 *lo = (const u8 *)block, *hi = lo + block->size;
            s32 j;
            s_memNew[i] = s_memNew[--s_memNewNum];
            /* a queued block inside this one (a heap in a new block, table overflow) has to go first */
            for(j = 0; j < s_memDeferNum; j++) {
                if((const u8 *)s_memDefer[j].ptr > lo && (const u8 *)s_memDefer[j].ptr < hi) {
                    HuMemDeferFlush();
                    break;
                }
            }
            HuMemDeferStats[1]++;
            mem_free_real(ptr, retAddr, 1);
            return 1;
        }
    }
    if(s_memDeferNum == MEM_DEFER_MAX) {
        HuMemDeferStats[2]++;
        HuMemDeferFlush();
    }
    block->magic = MEM_DEFER_MAGIC;
    block->num = 0xDEFE00FE;
    s_memDefer[s_memDeferNum].ptr = ptr;
    s_memDefer[s_memDeferNum].retAddr = retAddr;
    s_memDeferNum++;
    HuMemDeferStats[0]++;
    return 1;
}

#define MEM_HINT_SLOTS 32
typedef struct {
    void *heap;
    u8 *heapEnd;
    MEMORY_BLOCK *firstFree;
} MEM_FREE_HINT;

static MEM_FREE_HINT s_memHints[MEM_HINT_SLOTS];
static u32 s_memHintEvict = 5;

SAN_RAW static MEM_FREE_HINT *mem_hint_find(void *heap)
{
    int i;
    for(i = 0; i < MEM_HINT_SLOTS; i++) {
        if(s_memHints[i].heap == heap) {
            return &s_memHints[i];
        }
    }
    return NULL;
}

SAN_RAW static void mem_hint_init(void *heap, s32 size)
{
    int i;
    int freeIdx = -1;
    u8 *start = (u8 *)heap;
    u8 *end = start + size;
    for(i = 0; i < MEM_HINT_SLOTS; i++) {
        if(s_memHints[i].heap != NULL) {
            if(s_memHints[i].heap == heap ||
               ((u8 *)s_memHints[i].heap >= start && (u8 *)s_memHints[i].heap < end)) {
                s_memHints[i].heap = NULL;
                s_memHints[i].heapEnd = NULL;
                s_memHints[i].firstFree = NULL;
            }
        }
        if(s_memHints[i].heap == NULL && freeIdx < 0) {
            freeIdx = i;
        }
    }
    if(freeIdx < 0) {
        freeIdx = (int)s_memHintEvict;
        if(++s_memHintEvict >= MEM_HINT_SLOTS) {
            s_memHintEvict = 5;
        }
    }
    s_memHints[freeIdx].heap = heap;
    s_memHints[freeIdx].heapEnd = end;
    s_memHints[freeIdx].firstFree = (MEMORY_BLOCK *)heap;
}

/* ---- the five game heaps: what they hold, and what happens when one is full ------------------------------------------------------------
 * On the console a full heap answers NULL and the game reads through it.  Here a full heap borrows a piece of the game heap with the most room: the
 * piece is a used block of the lender, linked at the end of the borrower's ring between two fences (used blocks nobody can free), so that no
 * merge crosses the gap.  It goes back once it has been empty for a while.  Which heap lends how much depends only on the game's own calls. */
#define MEM_HOMES 5 /* HuMemInitAll is the first to call HuMemHeapInit: hint slots 0 to 4 are HEAP_SYSTEM to HEAP_MISC */
#define MEM_GROW_MAX 8
#define MEM_GROW_NUM 0x47524F57
#define MEM_GROW_STEP 0x100000
#define MEM_GROW_IDLE 300 /* game steps a borrowed piece stays empty before it goes back */
#define MEM_FENCE_MAGIC 0xF3

static struct {
    u8 *base; /* fence, blocks, fence */
    s32 size;
    s32 idle;
    int home;
} s_memGrow[MEM_GROW_MAX];
static s32 s_memGrowNum;
static u32 s_memUse[MEM_HOMES], s_memPeak[MEM_HOMES];

SAN_RAW static int mem_home_of(void *heap)
{
    int i;
    for(i = 0; i < MEM_HOMES; i++) {
        if(s_memHints[i].heap == heap) {
            return i + 1;
        }
    }
    return 0;
}

static int mem_in_grow(const void *p)
{
    s32 i;
    for(i = 0; i < s_memGrowNum; i++) {
        if((const u8 *)p >= s_memGrow[i].base && (const u8 *)p < s_memGrow[i].base + s_memGrow[i].size) {
            return 1;
        }
    }
    return 0;
}

SAN_RAW static s32 mem_largest_free(void *heap)
{
    MEMORY_BLOCK *block = heap;
    s32 best = 0;
    do {
        if(!block->flag && block->size > best) {
            best = block->size;
        }
        block = block->next;
    } while(block != heap);
    return best;
}

/* bytes in use and the most since the last reset (headers included); largest free block */
void HuMemPortStats(int heap, u32 *used, u32 *peak, u32 *largest)
{
    *used = s_memUse[heap];
    *peak = s_memPeak[heap];
    *largest = s_memHints[heap].heap ? mem_largest_free(s_memHints[heap].heap) : 0;
}

/* Is all of p[0..size) inside one block of the game heaps that is in use?  For the few who keep a pointer into memory that its owner may free (ui/button_art.c).
 * Looks through whole heaps: not for every step. */
SAN_RAW int HuMemPortLive(const void *p, u32 size)
{
    const u8 *lo = p;
    int i;
    for(i = 0; i < MEM_HOMES; i++) {
        MEMORY_BLOCK *block = s_memHints[i].heap;
        if(!block) {
            continue;
        }
        do {
            const u8 *data = (const u8 *)block + 32;
            /* a piece lent to another heap is one used block here; what is in it stands in the other heap's ring */
            if(lo >= data && lo < (const u8 *)block + block->size && block->num != MEM_GROW_NUM) {
                return block->flag == 1 && block->magic == 165 && size <= (u32)((const u8 *)block + block->size - lo);
            }
            block = block->next;
        } while(block != s_memHints[i].heap);
    }
    return 0;
}

void HuMemPortPeakReset(void)
{
    int i;
    for(i = 0; i < MEM_HOMES; i++) {
        s_memPeak[i] = s_memUse[i];
    }
}

SAN_RAW static int mem_grow(int home, s32 blockSize)
{
    MEMORY_BLOCK *head, *first, *room, *last;
    s32 best = 0, size, i;
    int lender = -1;
    u8 *base;
    if(!home || s_memGrowNum == MEM_GROW_MAX) {
        return 0;
    }
    for(i = 0; i < MEM_HOMES; i++) {
        if(i != home - 1 && s_memHints[i].heap) {
            s32 l = mem_largest_free(s_memHints[i].heap);
            if(l > best) {
                best = l;
                lender = i;
            }
        }
    }
    size = blockSize + 64;
    if(lender < 0 || size > best - 32) {
        return 0;
    }
    { /* more than asked, so that the next requests do not each need a piece of their own */
        const s32 step = best / 4 < MEM_GROW_STEP ? best / 4 & ~31 : MEM_GROW_STEP;
        if(size < step) {
            size = step;
        }
    }
    base = HuMemMemoryAlloc2(s_memHints[lender].heap, size, MEM_GROW_NUM, MEM_GROW_NUM);
    if(!base) {
        return 0;
    }
    SAN_HEAP(base, size);
    head = s_memHints[home - 1].heap;
    first = (MEMORY_BLOCK *)base;
    room = (MEMORY_BLOCK *)(base + 32);
    last = (MEMORY_BLOCK *)(base + size - 32);
    first->size = last->size = 32;
    first->magic = last->magic = MEM_FENCE_MAGIC;
    first->flag = last->flag = 1;
    first->home = last->home = room->home = 0;
    first->num = last->num = MEM_GROW_NUM;
    first->retAddr = last->retAddr = room->retAddr = MEM_GROW_NUM;
    room->size = size - 64;
    room->magic = 205;
    room->flag = 0;
    room->num = -256;
    first->prev = head->prev;
    head->prev->next = first;
    first->next = room;
    room->prev = first;
    room->next = last;
    last->prev = room;
    last->next = head;
    head->prev = last;
    s_memHints[home - 1].firstFree = NULL; /* look from the start */
    s_memGrow[s_memGrowNum].base = base;
    s_memGrow[s_memGrowNum].size = size;
    s_memGrow[s_memGrowNum].idle = 0;
    s_memGrow[s_memGrowNum].home = home;
    s_memGrowNum++;
    OSReport("HuMem>heap %d is full (%d bytes asked): %d KB of heap %d lent to it\n", home - 1, blockSize, size / 1024, lender);
    return 1;
}

/* once a game step, with no picture being read */
SAN_RAW static void mem_grow_trim(void)
{
    s32 i;
    for(i = 0; i < s_memGrowNum; i++) {
        MEMORY_BLOCK *first = (MEMORY_BLOCK *)s_memGrow[i].base;
        MEMORY_BLOCK *room = first->next, *last = room->next;
        if(room->flag || last->magic != MEM_FENCE_MAGIC) {
            s_memGrow[i].idle = 0;
            continue;
        }
        if(++s_memGrow[i].idle < MEM_GROW_IDLE) {
            continue;
        }
        first->prev->next = last->next;
        last->next->prev = first->prev;
        s_memHints[s_memGrow[i].home - 1].firstFree = NULL;
        s_memGrow[i] = s_memGrow[--s_memGrowNum];
        HuMemMemoryFree(first, MEM_GROW_NUM);
        return;
    }
}

SAN_RAW void *HuMemHeapInit(void *heap, size_t size)
{
    MEMORY_BLOCK *block = heap;
    HuMemDeferFlush();
    s_memNewNum = 0;
    block->size = size;
    block->magic = 205;
    block->flag = 0;
    block->prev = block;
    block->next = block;
    block->num = -256;
    block->retAddr = 0xCDCDCDCD;
    mem_hint_init(heap, size);
    SAN_HEAP(heap, size);
    return block;
}

SAN_RAW void *HuMemMemoryAllocNum(void *heap, size_t size, uintptr_t num, uintptr_t retAddr)
{
    return HuMemMemoryAlloc2(heap, size, num, retAddr);
}

SAN_RAW void *HuMemMemoryAlloc(void *heap, size_t size, uintptr_t retAddr)
{
    return HuMemMemoryAlloc2(heap, size, -256, retAddr);
}

SAN_RAW static void *HuMemMemoryAlloc2(void *heap, s32 size, u32 num, u32 retAddr)
{
    s32 blockSize = MEM_ALLOC_SIZE(size);
    MEM_FREE_HINT *hint;
    MEMORY_BLOCK *start;
    MEMORY_BLOCK *block;
    const int home = mem_home_of(heap);
retry:
    hint = mem_hint_find(heap);
    start = (MEMORY_BLOCK *)heap;
    if(hint != NULL && hint->firstFree != NULL) {
        while(hint->firstFree->flag && hint->firstFree->next != heap) {
            hint->firstFree = hint->firstFree->next;
        }
        if(!hint->firstFree->flag) {
            start = hint->firstFree;
        } else {
            hint->firstFree = NULL;
        }
    }
    block = start;
    do {
        if(!block->flag && block->size >= blockSize) {
            MEMORY_BLOCK *nextFree = NULL;
            if(block->size-blockSize > 32u) {
                MEMORY_BLOCK *new_block = (MEMORY_BLOCK *)(((u32)block)+blockSize);
                new_block->size = block->size-blockSize;
                new_block->magic = 205;
                new_block->flag = 0;
                new_block->retAddr = retAddr;
                block->next->prev = new_block;
                new_block->next = block->next;
                block->next = new_block;
                new_block->prev = block;
                block->size = blockSize;
                nextFree = new_block;
            }
            block->flag = 1;
            block->magic = 165;
            block->num = num;
            block->retAddr = retAddr;
            block->home = home;
            if(home) {
                s_memUse[home - 1] += block->size;
                if(s_memUse[home - 1] > s_memPeak[home - 1]) {
                    s_memPeak[home - 1] = s_memUse[home - 1];
                }
            }
            if(hint != NULL && (hint->firstFree == NULL || hint->firstFree == block)) {
                if(nextFree != NULL) {
                    hint->firstFree = nextFree;
                } else {
                    MEMORY_BLOCK *f = block->next;
                    while(f != heap && f->flag) {
                        f = f->next;
                    }
                    hint->firstFree = (!f->flag) ? f : NULL;
                }
            }
            return mem_note_new(block, size);
        }
        block = block->next;
    } while(block != start);
    if(s_memDeferNum) { /* no room, but queued frees: do them now and look again */
        HuMemDeferStats[3]++;
        HuMemDeferFlush();
        goto retry;
    }
    if(mem_grow(home, blockSize)) {
        goto retry;
    }
    OSReport("HuMem>memory alloc error %08x(%08X): Call %08x\n", size, num, retAddr);
    {
        static u8 dumps;
        if(dumps < 3) { /* some thousand lines each */
            dumps++;
            HuMemHeapDump(heap, -1);
        }
    }
    return NULL;
}

SAN_RAW void HuMemMemoryFreeNum(void *heap, uintptr_t num, uintptr_t retAddr)
{
    MEMORY_BLOCK *block = heap;
    do {
        MEMORY_BLOCK *block_next = block->next;
        if(block->flag && block->num == num && block->magic != MEM_DEFER_MAGIC) {
            HuMemMemoryFree(BLOCK_GET_DATA(block), retAddr);
        }
        block = block_next;
    } while(block != heap);
    
}

SAN_RAW void HuMemMemoryFree(void *ptr, uintptr_t retAddr)
{
    MEMORY_BLOCK *block;
    if(!ptr) {
        return;
    }
    block = DATA_GET_BLOCK(ptr);
    if(block->magic != 165) {
        OSReport("HuMem>memory free error. %08x( call %08x)\n", ptr, retAddr);
        return;
    }
    SAN_FREE(ptr, block->size - 32);
    if(mem_defer_free(block, ptr, retAddr)) {
        return;
    }
    mem_free_real(ptr, retAddr, 0);
}

SAN_RAW static void mem_free_real(void *ptr, u32 retAddr, int isNew)
{
    MEMORY_BLOCK *block = DATA_GET_BLOCK(ptr);
    const int home = block->home;
    if(home) {
        s_memUse[home - 1] -= block->size;
    }
    if(isNew) {
        port_gx_notify_free_new(ptr, (unsigned)block->size);
    } else {
        port_gx_notify_free(ptr, (unsigned)block->size);
        if(s_memDeferCheck && s_memWindow) {
            memset(ptr, 0xDB, block->size - 32);
        }
    }
    if(block->prev < block && !block->prev->flag) {
        block->flag  = 0;
        block->magic = 205;
        block->next->prev = block->prev;
        block->prev->next = block->next;
        block->prev->size += block->size;
        block = block->prev;
    }
    if(block->next > block && !block->next->flag) {
        block->next->next->prev = block;
        block->size += block->next->size;
        block->next = block->next->next;
    }
    block->flag = 0;
    block->magic = 205;
    block->retAddr = retAddr;
    {
        int i;
        u8 *bStart = (u8 *)block;
        u8 *bEnd = bStart + block->size;
        for(i = 0; i < MEM_HINT_SLOTS; i++) {
            void *h = s_memHints[i].heap;
            if(!h) {
                continue;
            }
            if((u8 *)h > bStart && (u8 *)h < bEnd) {
                /* Sub-heap lived inside the block just freed back to its parent heap. */
                s_memHints[i].heap = NULL;
                s_memHints[i].heapEnd = NULL;
                s_memHints[i].firstFree = NULL;
                continue;
            }
            /* a game heap's hint is for its own blocks: not those of a process heap or of a borrowed piece inside it */
            if(i < MEM_HOMES ? i == home - 1 : !home && bStart >= (u8 *)h && bStart < s_memHints[i].heapEnd) {
                MEMORY_BLOCK *hint = s_memHints[i].firstFree;
                if(s_memGrowNum && i < MEM_HOMES) { /* ring order is not address order then */
                    if(mem_in_grow(block) || hint == NULL || mem_in_grow(hint)) {
                        s_memHints[i].firstFree = NULL;
                        continue;
                    }
                }
                if(hint == NULL ||
                   ((u8 *)hint >= bStart && (u8 *)hint < bEnd) ||
                   bStart < (u8 *)hint ||
                   hint->flag != 0) {
                    s_memHints[i].firstFree = block;
                }
            }
        }
    }
}

SAN_RAW size_t HuMemUsedMemorySizeGet(void *heap)
{
    MEMORY_BLOCK *block = heap;
    s32 size = 0;
    do {
        if(block->flag == 1) {
            size += block->size;
        }
        block = block->next;
    } while(block != heap);
    return size;
}

SAN_RAW s32 HuMemUsedMemoryBlockGet(void *heap)
{
    MEMORY_BLOCK *block = heap;
    s32 num_blocks = 0;
    do {
        if(block->flag == 1) {
            num_blocks++;
        }
        block = block->next;
    } while(block != heap);
    return num_blocks;
}

SAN_RAW size_t HuMemMemoryAllocSizeGet(size_t size)
{
    return MEM_ALLOC_SIZE(size);
}

SAN_RAW void HuMemHeapDump(void *heap, s16 status)
{
#ifdef TARGET_VITA
    /* one line: a row for each of up to 6000 blocks would be written to the memory card while the game waits (m401 dumps three heaps when it starts) */
    MEMORY_BLOCK *b = heap;
    s32 used = 0, num = 0, room = 0;
    do {
        if(b->flag) {
            used += b->size;
            num++;
        } else {
            room += b->size;
        }
        b = b->next;
    } while(b != heap);
    OSReport("HuMem>heap %08x: %d bytes in %d blocks, %d free, largest %d\n", heap, used, num, room, mem_largest_free(heap));
#else
    MEMORY_BLOCK *block = heap;
    s32 size = 0;
    s32 inactive_size = 0;
    s32 num_blocks = 0;
    s32 num_unused_blocks = 0;
    u8 dump_type;

    if(status < 0) {
        dump_type = 10;
    } else if(status == 0) {
        dump_type = 0;
    } else {
        dump_type = 1;
    }
    OSReport("======== HuMem heap dump %08x ========\n", heap);
    OSReport("MCB-----+Size----+MG+FL+Prev----+Next----+UNum----+Body----+Call----\n");
    do {
        if(dump_type == 10 || block->flag == dump_type) {
            OSReport("%08x %08x %02x %02x %08x %08x %08x %08x %08x\n", block, block->size, block->magic, block->flag,
                block->prev, block->next, block->num, BLOCK_GET_DATA(block), block->retAddr);
        }
        if(block->flag == 1) {
            size += block->size;
            num_blocks++;
        } else {
            inactive_size += block->size;
            num_unused_blocks++;
        }
        
        block = block->next;
    } while(block != heap);
    OSReport("MCB:%d(%d/%d) MEM:%08x(%08x/%08x)\n", num_blocks+num_unused_blocks, num_blocks, num_unused_blocks, 
        size+inactive_size, size, inactive_size);
    OSReport("======== HuMem heap dump %08x end =====\n", heap);
#endif
}

SAN_RAW size_t HuMemMemorySizeGet(void *ptr)
{
    MEMORY_BLOCK *block;
    if(!ptr) {
        return 0;
    }
    block = DATA_GET_BLOCK(ptr);
    if(block->flag == 1 && block->magic == 165) {
        return block->size-32;
    } else {
        return 0;
    }
}

#else

#ifdef SKIP_HU_ALLOC
#include <stdlib.h>
#endif

#if INTPTR_MAX == INT32_MAX
#define MEM_ALLOC_SIZE(size) (((size) + 63) & ~0x1F)
#define DATA_GET_BLOCK(ptr) ((struct memory_block *)(((char *)(ptr)) - 32))
#define BLOCK_GET_DATA(block) (((char *)(block)) + 32)
#define BLOCK_ALIGNMENT 32u
#else
#define MEM_ALLOC_SIZE(size) (((size - 1) / 32 + 1) * 32 + 64)
#define DATA_GET_BLOCK(ptr) ((struct memory_block *)(((char *)(ptr)) - 64))
#define BLOCK_GET_DATA(block) (((char *)(block)) + 64)
#define BLOCK_ALIGNMENT 64u
#endif

struct  memory_block {
    s32 size;
    u8 magic;
    u8 flag;
    struct memory_block *prev;
    struct memory_block *next;
    uintptr_t num;
    uintptr_t retaddr;
};

static void *HuMemMemoryAlloc2(void *heap_ptr, size_t size, uintptr_t num, uintptr_t retaddr);

void *HuMemHeapInit(void *ptr, size_t size)
{
    struct memory_block *block = ptr;
    block->size = (s32)size;
    block->magic = 205;
    block->flag = 0;
    block->prev = block;
    block->next = block;
    block->num = -256;
    block->retaddr = 0xCDCDCDCD;
    return block;
}

void *HuMemMemoryAllocNum(void *heap_ptr, size_t size, uintptr_t num, uintptr_t retaddr)
{
    return HuMemMemoryAlloc2(heap_ptr, size, num, retaddr);
}

void *HuMemMemoryAlloc(void *heap_ptr, size_t size, uintptr_t retaddr)
{
    return HuMemMemoryAlloc2(heap_ptr, size, -256, retaddr);
}

static void *HuMemMemoryAlloc2(void *heap_ptr, size_t size, uintptr_t num, uintptr_t retaddr)
{
    s32 alloc_size = (s32)MEM_ALLOC_SIZE(size);
#ifdef SKIP_HU_ALLOC
    return malloc(alloc_size);
#endif
    struct memory_block *block = heap_ptr;
    do {
        if (!block->flag && block->size >= alloc_size) {
            if (block->size - alloc_size > BLOCK_ALIGNMENT) {
#ifdef TARGET_PC
                struct memory_block *new_block = (struct memory_block *)((char *)block + alloc_size);
#else
                struct memory_block *new_block = (struct memory_block *)(((u32)block) + alloc_size);
#endif
                new_block->size = block->size - alloc_size;
                new_block->magic = 205;
                new_block->flag = 0;
                new_block->retaddr = retaddr;
                block->next->prev = new_block;
                new_block->next = block->next;
                block->next = new_block;
                new_block->prev = block;
                block->size = alloc_size;
            }
            block->flag = 1;
            block->magic = 165;
            block->num = num;
            block->retaddr = retaddr;
            return BLOCK_GET_DATA(block);
        }
        block = block->next;
    } while (block != heap_ptr);
    OSReport("HuMem>memory alloc error %08x(%08X): Call %08x\n", size, num, retaddr);
    HuMemHeapDump(heap_ptr, -1);
    return NULL;
}

void HuMemMemoryFreeNum(void *heap_ptr, uintptr_t num, uintptr_t retaddr)
{
    struct memory_block *block = heap_ptr;
    do {
        struct memory_block *block_next = block->next;
        if (block->flag && block->num == num) {
            HuMemMemoryFree(BLOCK_GET_DATA(block), retaddr);
        }
        block = block_next;
    } while (block != heap_ptr);
}

static void HuMemTailMemoryAlloc2() // Required for string literal
{
    OSReport("memory allocation(tail) error.\n");
}

void HuMemMemoryFree(void *ptr, uintptr_t retaddr)
{
#ifdef SKIP_HU_ALLOC
    free(ptr);
    return;
#endif
    struct memory_block *block;
    if (!ptr) {
        return;
    }
    block = DATA_GET_BLOCK(ptr);
    if (block->magic != 165) {
        OSReport("HuMem>memory free error. %08x( call %08x)\n", ptr, retaddr);
        return;
    }
    if (block->prev < block && !block->prev->flag) {
        block->flag = 0;
        block->magic = 205;
        block->next->prev = block->prev;
        block->prev->next = block->next;
        block->prev->size += block->size;
        block = block->prev;
    }
    if (block->next > block && !block->next->flag) {
        block->next->next->prev = block;
        block->size += block->next->size;
        block->next = block->next->next;
    }
    block->flag = 0;
    block->magic = 205;
    block->retaddr = retaddr;
}

size_t HuMemUsedMemorySizeGet(void *heap_ptr)
{
    struct memory_block *block = heap_ptr;
    size_t size = 0;
    do {
        if (block->flag == 1) {
            size += block->size;
        }
        block = block->next;
    } while (block != heap_ptr);
    return size;
}

s32 HuMemUsedMemoryBlockGet(void *heap_ptr)
{
    struct memory_block *block = heap_ptr;
    s32 num_blocks = 0;
    do {
        if (block->flag == 1) {
            num_blocks++;
        }
        block = block->next;
    } while (block != heap_ptr);
    return num_blocks;
}

size_t HuMemMemoryAllocSizeGet(size_t size)
{
    return MEM_ALLOC_SIZE(size);
}

void HuMemHeapDump(void *heap_ptr, s16 status)
{
    struct memory_block *block = heap_ptr;
    size_t size = 0;
    size_t inactive_size = 0;
    s32 num_blocks = 0;
    s32 num_unused_blocks = 0;
    u8 dump_type;

    if (status < 0) {
        dump_type = 10;
    }
    else if (status == 0) {
        dump_type = 0;
    }
    else {
        dump_type = 1;
    }
    OSReport("======== HuMem heap dump %08x ========\n", heap_ptr);
    OSReport("MCB-----+Size----+MG+FL+Prev----+Next----+UNum----+Body----+Call----\n");
    do {
        if (dump_type == 10 || block->flag == dump_type) {
            OSReport("%08x %08x %02x %02x %08x %08x %08x %08x %08x\n", block, block->size, block->magic, block->flag, block->prev, block->next,
                block->num, BLOCK_GET_DATA(block), block->retaddr);
        }
        if (block->flag == 1) {
            size += block->size;
            num_blocks++;
        }
        else {
            inactive_size += block->size;
            num_unused_blocks++;
        }

        block = block->next;
    } while (block != heap_ptr);
    OSReport("MCB:%d(%d/%d) MEM:%08x(%08x/%08x)\n", num_blocks + num_unused_blocks, num_blocks, num_unused_blocks, size + inactive_size, size,
        inactive_size);
    OSReport("======== HuMem heap dump %08x end =====\n", heap_ptr);
}

size_t HuMemMemorySizeGet(void *ptr)
{
    struct memory_block *block;
    if (!ptr) {
        return 0;
    }
    block = DATA_GET_BLOCK(ptr);
    if (block->flag == 1 && block->magic == 165) {
        return block->size - BLOCK_ALIGNMENT;
    }
    else {
        return 0;
    }
}

#endif
