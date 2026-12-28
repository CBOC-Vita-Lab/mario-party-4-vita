#include "game/memory.h"
#include "game/init.h"
#include "dolphin/os.h"

#ifdef TARGET_PC
#include "port/test_env.h"
// Party Board multiplies the heaps by 4 for 64-bit pointers; with 32-bit pointers (Vita, x86 -m32) 2 leaves
// ample headroom. Override with -DPORT_HEAP_SCALE=n.
#ifndef PORT_HEAP_SCALE
#define PORT_HEAP_SCALE 2
#endif
#endif

static u32 HeapSizeTbl[HEAP_MAX] = { 0x240000, 0x140000, 0xA80000, 0x580000, 0 };
static void *HeapTbl[HEAP_MAX];

void HuMemInitAll(void)
{
    s32 i;
    void *ptr;
    u32 free_size;
    for(i=0; i<4; i++) {
#ifdef TARGET_PC
        HeapSizeTbl[i] *= PORT_HEAP_SCALE;
        { /* MP5_TEST_HEAP=<heap>:<KiB>: a smaller (or larger) heap, to see what a full one does */
            const char *e = MP5_TEST_ENV("MP5_TEST_HEAP");
            if(e && e[0] == '0'+i && e[1] == ':') {
                HeapSizeTbl[i] = (u32)atoi(e+2)*1024;
            }
        }
#endif
        ptr = OSAlloc(HeapSizeTbl[i]);
        if(ptr == NULL) {
            OSReport("HuMem> Failed OSAlloc Size:%d\n", HeapSizeTbl[i]);
            return;
        }
        HeapTbl[i] = HuMemInit(ptr, HeapSizeTbl[i]);
    }
    free_size = OSCheckHeap(currentHeapHandle);
    OSReport("HuMem> left memory space %dKB(%d)\n", free_size/1024, free_size);
    ptr = OSAlloc(free_size);
    if(ptr == NULL) {
        OSReport("HuMem> Failed OSAlloc left space\n");
        return;
    }
    HeapTbl[4] = HuMemInit(ptr, free_size);
    HeapSizeTbl[4] = free_size;
}

void *HuMemInit(void *ptr, size_t size)
{
    return HuMemHeapInit(ptr, size);
}

void HuMemDCFlushAll()
{
    HuMemDCFlush(2);
    HuMemDCFlush(0);
}

void HuMemDCFlush(HeapID heap)
{
    DCFlushRangeNoSync(HeapTbl[heap], HeapSizeTbl[heap]);
}

void *HuMemDirectMalloc(HeapID heap, size_t size)
{
#ifdef TARGET_PC
    u32 retaddr = (u32)__builtin_return_address(0); // as the original: named in the heap's error messages and dumps
#else
    register u32 retaddr;
    asm {
        mflr retaddr
    }
#endif
    size = (size + 31) & ~0x1F;
    return HuMemMemoryAlloc(HeapTbl[heap], size, retaddr);
}

void *HuMemDirectMallocNum(HeapID heap, size_t size, uintptr_t num)
{
#ifdef TARGET_PC
    u32 retaddr = (u32)__builtin_return_address(0); // as the original: named in the heap's error messages and dumps
#else
    register u32 retaddr;
    asm {
        mflr retaddr
    }
#endif
    size = (size + 31) & ~0x1F;
    return HuMemMemoryAllocNum(HeapTbl[heap], size, num, retaddr);
}

void HuMemDirectFree(void *ptr)
{
#ifdef TARGET_PC
    u32 retaddr = (u32)__builtin_return_address(0); // as the original: named in the heap's error messages and dumps
#else
    register u32 retaddr;
    asm {
        mflr retaddr
    }
#endif
    HuMemMemoryFree(ptr, retaddr);
}

void HuMemDirectFreeNum(HeapID heap, uintptr_t num)
{
#ifdef TARGET_PC
    u32 retaddr = (u32)__builtin_return_address(0); // as the original: named in the heap's error messages and dumps
#else
    register u32 retaddr;
    asm {
        mflr retaddr
    }
#endif
    HuMemMemoryFreeNum(HeapTbl[heap], num, retaddr);
}

size_t HuMemUsedMallocSizeGet(HeapID heap)
{
    return HuMemUsedMemorySizeGet(HeapTbl[heap]);
}

size_t HuMemUsedMallocBlockGet(HeapID heap)
{
    return HuMemUsedMemoryBlockGet(HeapTbl[heap]);
}

size_t HuMemHeapSizeGet(HeapID heap)
{
    return HeapSizeTbl[heap];
}

void *HuMemHeapPtrGet(HeapID heap)
{
    return HeapTbl[heap];
}
