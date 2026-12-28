// SPDX-License-Identifier: GPL-3.0-or-later
// See vita_oom.h.  The C++ parts of the port are built with -fno-exceptions: a std::bad_alloc from operator new cannot be caught anywhere and ends in
// std::terminate.  libstdc++ calls the new handler instead of throwing while one is installed, so this handler either frees memory or never returns.
#include "vita_oom.h"

#include "vita_bigmem.h"
#include "vita_disc_cache.h"
#include "vita_log.h"
#include "ui/ui.h"
#include "ui/boot.h"
#include "gxm_backend.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

extern "C" unsigned int _newlib_heap_size_user;
extern "C" unsigned int _get_vita_heap_size(void);
extern "C" void HuMemPortStats(int heap, unsigned long* used, unsigned long* peak, unsigned long* largest);   // src/game/memory.c (u32 = unsigned long there)
// the C library's own allocator: the wrapped one (vita_rend_arena.cpp) gives back the disc cache and the reserve when a request fails, a probe must not
extern "C" void* __real_malloc(size_t);
extern "C" void __real_free(void*);
extern "C" SceUID __real_sceKernelCreateThread(const char*, SceKernelThreadEntry, int, SceSize, SceUInt, int, const SceKernelThreadOptParam*);

namespace {

constexpr size_t kSoftReserve = 4u << 20;    // given back at the first failure; the game goes on
constexpr size_t kScreenReserve = 4u << 20;  // only for the error screen (its picture buffers, the log, a saved report)

void* g_soft = nullptr;
void* g_screen = nullptr;
int g_fatal = 0;
unsigned g_minFreeKib = ~0u;

// The largest block the C heap can still hand out, to 64 KiB: free memory in small holes is no help to a big request.  Tries sizes, touches no memory.
unsigned LargestFreeKib(unsigned freeKib) {
    unsigned lo = 0, hi = freeKib / 64u + 1u;   // in 64 KiB: lo works, hi does not
    while (hi - lo > 1u) {
        const unsigned mid = lo + (hi - lo) / 2u;
        void* p = __real_malloc(static_cast<size_t>(mid) << 16);
        if (p) { __real_free(p); lo = mid; } else hi = mid;
    }
    return lo * 64u;
}

void Numbers(char* out, unsigned size) {
    unsigned used = 0, freeKib = 0;
    mp5_heap_numbers(&used, &freeKib);
    SceKernelFreeMemorySizeInfo f;
    std::memset(&f, 0, sizeof f);
    f.size = sizeof f;
    sceKernelGetFreeMemorySize(&f);
    std::snprintf(out, size, "heap %u MiB used, %u KiB free, largest block %u KiB; system %u MiB free", used >> 10, freeKib, LargestFreeKib(freeKib), static_cast<unsigned>(f.size_user >> 20));
}

[[noreturn]] void Fatal() {
    if (__atomic_exchange_n(&g_fatal, 1, __ATOMIC_ACQ_REL)) {   // another thread is already showing the screen
        for (;;) sceKernelDelayThread(1000 * 1000);
    }
    std::free(__atomic_exchange_n(&g_screen, nullptr, __ATOMIC_ACQ_REL));
    char line[160];
    Numbers(line, sizeof line);
    melee_vita_log_err("FATAL: out of memory (%s)", line);
    melee_vita_log_flush();
    (void) mp5_ui_error(BUI_ERR_OUT_OF_MEMORY, line, 0);
    melee_vita_log_stop();
    sceKernelExitProcess(-1);
    for (;;) sceKernelDelayThread(1000 * 1000);
}

void NewHandler() {
    if (mp5_oom_relief(0)) return;   // operator new tries again
    Fatal();
}

}  // namespace

extern "C" {

// A thread that cannot be made (user memory nearly gone) used to show only as something that never happens: always in the log, with the memory left.
SceUID __wrap_sceKernelCreateThread(const char* name, SceKernelThreadEntry entry, int prio, SceSize stack, SceUInt attr, int cpu, const SceKernelThreadOptParam* opt) {
    const SceUID r = __real_sceKernelCreateThread(name, entry, prio, stack, attr, cpu, opt);
    if (r < 0) {
        SceKernelFreeMemorySizeInfo f;
        std::memset(&f, 0, sizeof f);
        f.size = sizeof f;
        sceKernelGetFreeMemorySize(&f);
        melee_vita_log_err("[mem] thread '%s' (stack %u KiB) could not be made: 0x%08X, %u KiB of system memory left", name ? name : "?", static_cast<unsigned>(stack >> 10),
                           static_cast<unsigned>(r), static_cast<unsigned>(f.size_user >> 10));
    }
    return r;
}

void mp5_heap_numbers(unsigned* used_kib, unsigned* free_kib) {
    const struct mallinfo mi = mallinfo();
    unsigned total = _get_vita_heap_size();
    if (total == 0u) total = _newlib_heap_size_user;
    const unsigned used = static_cast<unsigned>(mi.uordblks);
    if (used_kib) *used_kib = used >> 10;
    if (free_kib) *free_kib = (total > used ? total - used : 0u) >> 10;
}

void mp5_oom_init(void) {
    if (g_soft || g_screen) return;
    g_soft = std::malloc(kSoftReserve);
    g_screen = std::malloc(kScreenReserve);
    std::set_new_handler(NewHandler);
}

int mp5_oom_relief(size_t want) {
    const unsigned long long cache = mp5_disc_cache_trim();
    void* soft = __atomic_exchange_n(&g_soft, nullptr, __ATOMIC_ACQ_REL);
    std::free(soft);
    if (cache == 0u && !soft) return 0;
    melee_vita_log_err("[mem] C heap full (request %u bytes): gave back %u KiB of disc cache%s", static_cast<unsigned>(want),
                       static_cast<unsigned>(cache >> 10), soft ? " and the reserve" : "");
    return 1;
}

void mp5_mem_tick(long long frame, const char* scene, int force) {
    if (!force && frame % 60 != 0) return;
    unsigned used = 0, freeKib = 0;
    mp5_heap_numbers(&used, &freeKib);
    const bool low = g_minFreeKib == ~0u || freeKib + 4096u < g_minFreeKib;   // a new low by 4 MiB
    if (freeKib < g_minFreeKib) g_minFreeKib = freeKib;
    if (!force && !low && frame % 1800 != 0) return;
    Mp5DiscCacheStats st;
    mp5_disc_cache_stats(&st);
    char line[160];
    Numbers(line, sizeof line);
    unsigned stacks = 0, stackKib = 0;
    mp5_stack_numbers(&stacks, &stackKib);
    melee_vita_log_boot("[mem] frame %lld %s: %s; lowest heap free %u KiB; disc cache %u of %u KiB; %u process stacks in %u KiB of system memory", frame,
                        scene ? scene : "?", line, g_minFreeKib, static_cast<unsigned>(st.used >> 10), static_cast<unsigned>(st.budget >> 10), stacks, stackKib);
    // the five game heaps (in use / most in this scene) and the GPU pools
    char heaps[160];
    int n = 0;
    for (int h = 0; h < 5; h++) {
        unsigned long inUse = 0, peak = 0, largest = 0;
        HuMemPortStats(h, &inUse, &peak, &largest);
        n += std::snprintf(heaps + n, sizeof heaps - static_cast<size_t>(n), " %lu/%lu", inUse >> 10, peak >> 10);
    }
    Mp5GxmInfo gi{};
    mp5_gxm_get_info(&gi);
    melee_vita_log_boot("[mem] game heaps KiB used/most:%s; GPU pools: CDRAM %u KiB used, %u KiB free, main memory %u KiB used", heaps, static_cast<unsigned>(gi.cdram_used_kb),
                        static_cast<unsigned>(gi.cdram_free_kb), static_cast<unsigned>(gi.lpddr_used_kb));
}

}  // extern "C"
