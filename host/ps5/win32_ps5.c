/* PS5: the Win32 calls host/posix/win32_posix.c leaves to the console (host/ps5/win32_ps5.h): memory, thread and fiber
   stacks, futexes, modules and the process's exit. Built into the PS5 executable only (ps5/build.py).

   Memory. The guest window [HOS_PS5_GUEST_LO, HOS_PS5_GUEST_HI) is reserved in 16 GiB pieces (the most the console was
   measured to grant at a hint: PS5_PayloadSDK platform/docs/PROBE.md, "Virtual space") and committed in 64 KiB units,
   one state byte each. A commit maps direct memory taken from blocks of 64 MiB or more (one allocation per block, not
   per unit: a run of units is one mapping), read-write for the CPU and the GPU: the Vulkan back end imports the game's
   pools from these pages (VK_EXT_external_memory_host), and RADV's import grants GPU access the same way, so a later
   protection change here must keep the GPU bits or the GPU faults on the pool. A committed unit is never committed
   again (that would be a protection change too) and never given back: discards zero in place (host/hos_main.c
   hos_posix_guest_discard). Anything VirtualAlloc reserves outside the window is the platform layer's ps5_vrange. */
#define _GNU_SOURCE
#include <windows.h>

#include <errno.h>
#include <pthread.h>
#include <pthread_np.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/umtx.h>

#include <ps5platform/kernel.h>
#include <ps5platform/shm.h>
#include <ps5platform/heap.h>

#include "win32_ps5.h"
#include "zero_first.h"
#include "touch_ahead.h"   /* (v1.0.5: a first touch right behind the last takes more) */

#undef dlopen
#undef dlsym
#undef dlclose

int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceKernelUsleep(unsigned microseconds);
int32_t sceKernelMprotect(const void *address, size_t bytes, int protection);

#define UNIT 0x10000ULL                       /* commit granularity: Windows' allocation granularity */
#define PIECE (16ULL << 30)                   /* reservation step */
#define BLOCK (64ULL << 20)                   /* smallest direct-memory block taken for guest pages */
#define GPU_RW 0x30                           /* the kernel's GPU read and write protection bits (RADV's own mappings) */
#define DIRECT_TYPE 12                        /* write-back, CPU and GPU coherent: RADV's and ProsperoEden's guest type */
#define GUEST_UNITS ((HOS_PS5_GUEST_HI - HOS_PS5_GUEST_LO) / UNIT)
#define LAZY_COMMIT (64ULL << 20)

static DWORD set_error(DWORD e) { SetLastError(e); return e; }
int sceKernelDebugOutText(int channel, const char *text);
void hos_ps5_klog_drain(int ms);   /* (klog_queue.c) */
/* A line straight to klog: standard error goes through the platform layer's pipe and thread, which a crash outruns */
void hos_ps5_klog_now(const char *fmt, ...) {
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n] = '\n', line[n + 1] = 0;
    sceKernelDebugOutText(0, line);
}
/* (host/ps5/trace_ps5.c: a line in /app0/longshot_trace.txt, on the disk when it returns) */
void hos_ps5_trace(const char *fmt, ...);
void hos_ps5_trace_start(void);

/* ---- the guest window ---------------------------------------------------------------------------------------- */
enum { U_RESERVED = 0, U_COMMITTED = 1 };
static uint8_t *unit_state;                   /* GUEST_UNITS bytes, made with the reservation */
static uint8_t *unit_ahead;                   /* (HOS_PS5_ZERO_SCAN) 1: backed by hos_ps5_commit_now, not by a touch */
static int64_t *unit_phys;                    /* a committed unit's direct memory (for its decommit) */
static int64_t *free_units;                   /* direct memory of decommitted units, taken first by the next commits */
/* (v38 reclaim) backed for the GPU (all ones: for good) or a file read or write (until that second); passes in a row that
   found the unit all zeros. Static (v39): there from the first commit on, whatever starts first (v38 made them with the window,
   after the reclaim had looked for them, and it was off) */
static uint32_t unit_pin_table[GUEST_UNITS];
static uint8_t unit_zero_seen_table[GUEST_UNITS];
static uint32_t *const unit_pin = unit_pin_table;
/* (v40) the renderer's pools over the unit: counted, so a pool's pin goes when the renderer frees its import
   (hos_ps5_gpu_unpin); v39 pinned them for good, and 700 MiB of zeros stayed in pools long given back */
static uint16_t unit_gpu_refs[GUEST_UNITS];
static uint8_t *const unit_zero_seen = unit_zero_seen_table;
static volatile uintptr_t reclaim_lo = UINTPTR_MAX, reclaim_hi;   /* (v38 reclaim) the run being given back now: read-only meanwhile */
static size_t free_count, free_cap;
static int window_reserved;
static pthread_mutex_t window_lock = PTHREAD_MUTEX_INITIALIZER;
/* (Longshot Trinity v1.4.2) The lock for a thread the game or a frame waits for. The zero units' reclaim takes the lock again right after it lets it go, for 0.1 to
   0.3 s every ten seconds, and the waiting thread seldom got in between: five imports of 4 MiB took 38 ms of a frame beside one of its passes. It stands back now
   while someone waits here (window_stand_back) */
static int window_wanted;
static void window_enter(void) {
    if (!pthread_mutex_trylock(&window_lock)) return;
    __atomic_add_fetch(&window_wanted, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(&window_lock);
    __atomic_sub_fetch(&window_wanted, 1, __ATOMIC_SEQ_CST);
}
static int64_t block_next, block_end;         /* direct memory of the current block not mapped yet */
static uint64_t committed_bytes;

static int in_window(uintptr_t lo, uintptr_t hi) { return lo >= HOS_PS5_GUEST_LO && hi <= HOS_PS5_GUEST_HI && lo < hi; }

static int reserve_window(void) {
    if (window_reserved) return 1;
    unit_state = calloc(GUEST_UNITS, 1);
    unit_phys = calloc(GUEST_UNITS, sizeof *unit_phys);
    if (!unit_state || !unit_phys) return 0;
    for (uintptr_t at = HOS_PS5_GUEST_LO; at < HOS_PS5_GUEST_HI; at += PIECE) {
        const int r = ps5_vrange_reserve_at((void *)at, PIECE);
        if (r) {
            fprintf(stderr, "[ps5] the guest window: %#llx+16 GiB not reserved (%#x)\n", (unsigned long long)at, (unsigned)r);
            for (uintptr_t back = HOS_PS5_GUEST_LO; back < at; back += PIECE) ps5_vrange_release((void *)back, PIECE);
            free(unit_state), unit_state = NULL;
            return 0;
        }
    }
    window_reserved = 1;
    fprintf(stderr, "[ps5] the guest window: %#llx..%#llx reserved\n", (unsigned long long)HOS_PS5_GUEST_LO,
            (unsigned long long)HOS_PS5_GUEST_HI);
    return 1;
}

/* (Longshot Trinity v0.8.63) The GPU driver's pieces: Mesa's RADV for the console (radv_ps5_platform.c) takes direct memory only in
   2 MiB pieces at 2 MiB boundaries (RADV_PS5_LARGE_BYTES), and pieces it from several such ranges when none is large enough
   ("radv/ps5: 32 MiB in 8 pieces (no single free range)"). A guest block at a 64 KiB boundary may lie across two of those, and
   each 2 MiB it overlaps is lost to the driver while the block lives, though most of it is free: at the floor in Kokiri 177 MiB
   were free in 434 pieces, the largest 4 MiB. So a block of 2 MiB and more is taken at a 2 MiB boundary first, and at a unit's
   only where none is free at that size; smaller ones fill the gaps the driver cannot use. HOS_PS5_BLOCK_ALIGN=0: a unit's, as
   before */
#define DRIVER_PIECE (2ULL << 20)
#ifdef PS5_HEAP_GIVE
/* (Longshot Trinity v0.8.91) HOS_PS5_HEAP_GIVE=0: the heap keeps the memory inside its free blocks, as before (asked anew each time:
   the first asks come before longshot_env.txt is read) */
static int heap_give_on(void) {
    const char *e = getenv("HOS_PS5_HEAP_GIVE");
    return !(e && e[0] == '0' && !e[1]);
}
#endif
static int block_align_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("HOS_PS5_BLOCK_ALIGN");
        on = !(e && e[0] == '0' && !e[1]);
    }
    return on;
}
/* n bytes of direct memory, contiguous in the current block or a new one of at least BLOCK; -1 when there is none */
static int64_t direct_take(uint64_t n, uint64_t *got) {
#ifdef PS5_HEAP_GIVE
    /* (Longshot Trinity v0.8.91: a few units, and the block used up: of the runs the heap gave back first (heap_trim_loop), which are
       too short for the driver, before another whole block) */
    if (block_next >= block_end && n <= DRIVER_PIECE) {
        size_t run = 0;
        const int64_t piece = ps5_heap_piece(n, DIRECT_TYPE, &run);
        if (piece >= 0) {
            *got = run;
            return piece;
        }
    }
#endif
    if (block_next >= block_end) {
        uint64_t size = n > BLOCK ? (n + BLOCK - 1) & ~(BLOCK - 1) : BLOCK;
        if (size > (1ULL << 30)) size = 1ULL << 30;   /* (a large commit takes 1 GiB blocks, one after another) */
        int64_t at = 0;
        /* (fragmented: smaller, down to one unit. In Hyrule Castle Town 842 MiB were free in 203 pieces, the largest
           under a block: a commit of 37 MiB found "no direct memory left" and the game wrote to the page it did not get) */
        for (;;) {
            const int big = block_align_on() && size >= DRIVER_PIECE && !(size & (DRIVER_PIECE - 1));
            if (big && !sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, DRIVER_PIECE, DIRECT_TYPE, &at)) break;
            if (!sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, UNIT, DIRECT_TYPE, &at)) break;
            if (size <= UNIT) return -1;
            size = (size / 2 + UNIT - 1) & ~(UNIT - 1);
        }
        block_next = at, block_end = at + (int64_t)size;
    }
    const uint64_t left = (uint64_t)(block_end - block_next);
    *got = n < left ? n : left;
    const int64_t at = block_next;
    block_next += (int64_t)*got;
    return at;
}

static double now_ms(void);
/* (zero_first.h: the kernel's two calls. A mapping of this thread's own has no GPU bits and no fixed place) */
static int guest_map(void **at, uint64_t size, int64_t phys, int fixed) {
    return sceKernelMapDirectMemory(at, size, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE | (fixed ? GPU_RW : 0),
                                    fixed ? PS5_KERNEL_MAP_FIXED : 0, phys, UNIT);
}
static int guest_unmap(void *at, uint64_t size) { return sceKernelMunmap(at, size); }
/* HOS_PS5_ZERO_FIRST=0: a unit's memory is zeroed after it is mapped where the game looks, as it was (zero_first.h says
   what that lost). Asked at every commit until it says 0: the first commits come before longshot_env.txt is read */
static int zero_first_on(void) {
    static int off;
    if (!off) {
        const char *e = getenv("HOS_PS5_ZERO_FIRST");
        if (e && !strcmp(e, "0")) off = 1;
    }
    return !off;
}
/* (a test) HOS_PS5_ZERO_WAIT_US=<microseconds>: that long passes before a unit's zeros are written, in either order. With
   the order as it was (HOS_PS5_ZERO_FIRST=0) it widens the time in which the game reaches the unit before its zeros, to
   see whether the stores lost there are what ends the game as a save loads; with the order on there is no such time */
static void zero_wait(void) {
    const char *e = getenv("HOS_PS5_ZERO_WAIT_US");
    const int us = e ? atoi(e) : 0;
    if (us <= 0) return;
    const double until = now_ms() + us / 1000.0;
    while (now_ms() < until) {}
}
static uint64_t commit_maps, commit_late, commit_say = 4096;   /* (mappings made; zeroed after they were mapped; the next count said) */
static double commit_ms_all;
/* Maps fresh zeroed memory over every reserved unit of [lo, hi); window_lock held */
static int commit_units(uintptr_t lo, uintptr_t hi) {
    const double commit_t0 = now_ms();
    uint64_t commit_bytes = 0;
    uint64_t u = (lo - HOS_PS5_GUEST_LO) / UNIT;
    const uint64_t end = (hi - HOS_PS5_GUEST_LO + UNIT - 1) / UNIT;
    while (u < end) {
        if (unit_state[u] == U_COMMITTED) { u++; continue; }
        uint64_t run = u;
        while (run < end && unit_state[run] != U_COMMITTED) run++;
        uint64_t need = (run - u) * UNIT;
        while (need) {
            uint64_t got = 0;
            int64_t phys;
            if (free_count) {   /* (decommitted units' memory, again: as many as lie one after another, in one mapping; a run
                                   was pushed lowest first, so it comes off the top highest first) */
                uint64_t k = 1;
                while (k < need / UNIT && k < free_count && free_units[free_count - 1 - k] == free_units[free_count - k] - (int64_t)UNIT) k++;
                free_count -= k;
                phys = free_units[free_count], got = k * UNIT;
            } else phys = direct_take(need, &got);
            if (phys < 0) return 0;   /* (commit_units_wait says so) */
            void *want = (void *)(HOS_PS5_GUEST_LO + u * UNIT);
            /* (zeroed before the game can reach it: the kernel hands direct memory out as it was left, PROBE.md, and a
               store another thread made between the mapping and the zeros was wiped: zero_first.h) */
            int r = 0;
            const int how = ps5_map_zeroed(want, got, phys, zero_first_on(), guest_map, guest_unmap, zero_wait, &r);
            commit_maps++, commit_late += how == 2;
            if (!how) {
                hos_ps5_klog_now("[ps5] guest commit: mapping %#llx+%#llx failed (%#x)", (unsigned long long)(uintptr_t)want,
                                 (unsigned long long)got, (unsigned)r);
                return 0;
            }
            for (uint64_t k = 0; k < got / UNIT; k++) {
                unit_phys[u + k] = phys + (int64_t)(k * UNIT);
                __atomic_store_n(&unit_state[u + k], U_COMMITTED, __ATOMIC_RELEASE);
            }
            committed_bytes += got;
            commit_bytes += got;
            u += got / UNIT, need -= got;
        }
    }
    if (now_ms() - commit_t0 >= 20)
        hos_ps5_klog_now("[ps5] guest commit: %llu MiB backed in %.0f ms", (unsigned long long)(commit_bytes >> 20), now_ms() - commit_t0);
    commit_ms_all += now_ms() - commit_t0;
    if (commit_maps >= commit_say) {   /* (what the commits cost so far, and how many were zeroed in the game's sight) */
        hos_ps5_klog_now("[ps5] guest commit: %llu mappings so far in %.0f ms, %llu of them zeroed after they were mapped",
                         (unsigned long long)commit_maps, commit_ms_all, (unsigned long long)commit_late);
        while (commit_say <= commit_maps) commit_say *= 2;
    }
    return 1;
}

/* commit_units, waiting for memory when there is none: the game gives an area's pages back while it loads the next (leaving
   Hyrule Castle Town a worker's page found none with 85 MiB free, and the game was gone), the renderer's emptied blocks and
   the heap's free segments go back too. Tried again for up to 10 s before the caller is told no; window_lock held on
   entry and on return, not while waiting */
static int commit_units_wait(uintptr_t lo, uintptr_t hi) {
    for (int tries = 0;; tries++) {
        if (commit_units(lo, hi)) {
            if (tries) hos_ps5_klog_now("[ps5] guest commit: memory found after %d ms", tries * 20);
            return 1;
        }
        if (!tries || tries == 500)
            hos_ps5_klog_now("[ps5] guest commit: no direct memory left (%llu MiB committed)%s",
                             (unsigned long long)(committed_bytes >> 20), tries ? "" : ": waiting for some");
        if (tries == 500) return 0;
        pthread_mutex_unlock(&window_lock);
#ifdef PS5_HEAP_TRIM
        if (!tries) ps5_heap_trim();
#endif
#ifdef PS5_HEAP_GIVE
        if (!tries && heap_give_on()) ps5_heap_give(0, 256);
#endif
        sceKernelUsleep(20000);
        pthread_mutex_lock(&window_lock);
    }
}

int hos_ps5_unit_backed(uintptr_t addr);

/* Guest memory the game gave back: each whole committed unit in [lo, hi) is unmapped and reserved again, its direct
   memory kept for the next commits; the parts of units only partly inside read as zero. Without it every scene the game
   loaded added memory it never returned: 7.1 GB of guest pages when Link's house loaded, and the next page found none.
   Pages a GPU import holds never come here (host/hos_mem.c keeps and zeroes those). */
int hos_ps5_decommit(void *addr, size_t size) {
    const uintptr_t lo = (uintptr_t)addr, hi = lo + size;
    if (!size || !window_reserved || !in_window(lo, hi)) return 0;
    const uintptr_t ulo = (lo + UNIT - 1) & ~(uintptr_t)(UNIT - 1), uhi = hi & ~(uintptr_t)(UNIT - 1);
    if (ulo >= uhi) {   /* (no whole unit) */
        if (hos_ps5_unit_backed(lo) && hos_ps5_unit_backed(hi - 1)) memset(addr, 0, size);
        return 1;
    }
    if (lo < ulo && hos_ps5_unit_backed(lo)) memset(addr, 0, ulo - lo);
    if (uhi < hi && hos_ps5_unit_backed(uhi)) memset((void *)uhi, 0, hi - uhi);
    /* (a run of committed units at a time, not a unit: two system calls a 64 KiB unit under the window's lock were 1.3 s of
       45 while a scene was up, and the game stood still for 1.8 s whenever it gave a large region back) */
    const double t0 = now_ms();
    uint64_t units = 0;
    window_enter();
    for (uintptr_t at = ulo; at < uhi;) {
        uint64_t u = (at - HOS_PS5_GUEST_LO) / UNIT;
        if (unit_state[u] != U_COMMITTED) { at += UNIT; continue; }
        uint64_t n = 1;
        while (at + n * UNIT < uhi && unit_state[u + n] == U_COMMITTED) n++;
        if (free_count + n > free_cap) {
            size_t cap = free_cap ? free_cap * 2 : 65536;
            while (cap < free_count + n) cap *= 2;
            int64_t *grown = realloc(free_units, cap * sizeof *grown);
            if (!grown) { memset((void *)at, 0, n * UNIT); at += n * UNIT; continue; }   /* (no room to keep them: zeroed and kept) */
            free_units = grown, free_cap = cap;
        }
        for (uint64_t k = 0; k < n; k++) {
            __atomic_store_n(&unit_state[u + k], U_RESERVED, __ATOMIC_RELEASE);
            unit_pin[u + k] = 0, unit_zero_seen[u + k] = 0;   /* (a pool's pins are its own: unit_gpu_refs stays) */
        }
        void *place = (void *)at;
        if (sceKernelMunmap(place, n * UNIT) != 0 ||
            sceKernelReserveVirtualRange(&place, n * UNIT, PS5_KERNEL_MAP_FIXED, UNIT) != 0 || place != (void *)at) {
            hos_ps5_klog_now("[ps5] guest decommit: %#llx+%#llx could not be reserved again", (unsigned long long)at,
                             (unsigned long long)(n * UNIT));
            at += n * UNIT;
            continue;   /* (their memory is lost to the game; the units read as reserved and are backed afresh if touched) */
        }
        for (uint64_t k = 0; k < n; k++) free_units[free_count++] = unit_phys[u + k];
        committed_bytes -= n * UNIT;
        units += n;
        at += n * UNIT;
    }
    pthread_mutex_unlock(&window_lock);
    if (now_ms() - t0 >= 20) hos_ps5_klog_now("[ps5] guest decommit: %llu MiB given back in %.0f ms", (unsigned long long)(units * UNIT >> 20), now_ms() - t0);
    return 1;
}

static int prot_bits(DWORD protect) {
    switch (protect & 0xFF) {
    case PAGE_NOACCESS: return 0;
    case PAGE_READONLY: case PAGE_EXECUTE_READ: return PS5_KERNEL_PROT_CPU_READ;
    default: return PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE;
    }
}

/* ---- reservations outside the window: the platform layer's ranges, with their sizes for MEM_RELEASE ---- */
static struct { uintptr_t base; size_t size; } regions[256];
static pthread_mutex_t regions_lock = PTHREAD_MUTEX_INITIALIZER;

static void *reserve_elsewhere(void *addr, SIZE_T size) {
    void *base = NULL;
    const size_t n = (size + UNIT - 1) & ~(size_t)(UNIT - 1);
    if ((addr ? ps5_vrange_reserve_at(addr, n) : ps5_vrange_reserve(n, NULL, UNIT, &base)) != 0) return NULL;
    if (addr) base = addr;
    pthread_mutex_lock(&regions_lock);
    for (int i = 0; i < 256; i++)
        if (!regions[i].base) { regions[i].base = (uintptr_t)base, regions[i].size = n; break; }
    pthread_mutex_unlock(&regions_lock);
    return base;
}

void *VirtualAlloc(void *addr, SIZE_T size, DWORD type, DWORD protect) {
    const uintptr_t a = (uintptr_t)addr;
    if (type & MEM_RESET) {   /* (the contents are not wanted: they read as zero after this) */
        if (in_window(a, a + size)) hos_ps5_decommit(addr, size);
        return addr;
    }
    if (a == HOS_PS5_GUEST_LO && size == HOS_PS5_GUEST_HI - HOS_PS5_GUEST_LO && !(type & MEM_COMMIT)) {
        window_enter();
        const int ok = reserve_window();
        pthread_mutex_unlock(&window_lock);
        if (!ok) { set_error(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
        return addr;
    }
    if (addr && in_window(a, a + size)) {
        if (!(type & MEM_COMMIT)) return addr;   /* (reserved already) */
        /* A large commit (the heap's 6.9 GB at SetHeapSize, big address regions) stays reserved: its pages are backed as
           they are first touched (mkw_glue.c commit_on_touch), as Windows and Linux back untouched committed pages with
           nothing. Committed at once, the console ran out of direct memory with 9.2 GB of guest pages, most never used.
           What the kernel or the GPU must find backed is committed with hos_ps5_commit_now (ReadFile and WriteFile
           buffers, the renderer's imported pools). */
        if (size >= LAZY_COMMIT) return addr;
        window_enter();
        const int ok = window_reserved && commit_units_wait(a & ~(uintptr_t)(UNIT - 1), a + size);
        pthread_mutex_unlock(&window_lock);
        if (!ok) { set_error(ERROR_COMMITMENT_LIMIT); return NULL; }
        return addr;
    }
    void *base = addr;
    if (!addr || (type & MEM_RESERVE)) {
        base = reserve_elsewhere(addr, size);
        if (!base) { set_error(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    }
    if (type & MEM_COMMIT) {
        const int p = (prot_bits(protect) & PS5_KERNEL_PROT_CPU_WRITE) ? PS5_SHM_READ | PS5_SHM_WRITE : PS5_SHM_READ;
        if (ps5_vrange_commit(base, size, p) != 0) { set_error(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    }
    return base;
}

/* Whether a guest address's 64 KiB unit is backed (a signal handler's question: no lock) */
int hos_ps5_unit_backed(uintptr_t addr) {
    if (!window_reserved || !in_window(addr, addr + 1)) return 0;
    return __atomic_load_n(&unit_state[(addr - HOS_PS5_GUEST_LO) / UNIT], __ATOMIC_ACQUIRE) == U_COMMITTED;
}

/* (Trinity v1.2.0) Whether a guest address's 64 KiB unit has no memory yet: it reads as zeros, and a read of it would back it. 0 too where the window does not hold
   the address. No lock: a write that comes after the look is a later one's, as it is for a look that read the unit */
int hos_ps5_unit_untouched(uintptr_t addr) {
    if (!window_reserved || !in_window(addr, addr + 1)) return 0;
    return __atomic_load_n(&unit_state[(addr - HOS_PS5_GUEST_LO) / UNIT], __ATOMIC_ACQUIRE) == U_RESERVED;
}

static uint32_t secs_now(void) { return (uint32_t)(now_ms() / 1000.0) + 1; }
/* Guest pages backed now, whatever their size (the lazy rule above is for the runtime's own commits). (v38) Pinned while the
   kernel or the GPU may write them, so the zero units' reclaim (hos_ps5_reclaim_start) leaves them be: the renderer's pools
   for good, a file's buffer for 30 s (hos_ps5_commit_io) */
static int commit_pinned(void *addr, size_t size, uint32_t until) {
    const uintptr_t a = (uintptr_t)addr;
    if (!size || !in_window(a, a + size)) return 1;
    window_enter();
    if (window_reserved)
        for (uint64_t u = (a - HOS_PS5_GUEST_LO) / UNIT; u < (a + size - HOS_PS5_GUEST_LO + UNIT - 1) / UNIT; u++) {
            if (until == UINT32_MAX) {   /* (a pool's: counted, until the renderer frees it) */
                if (unit_gpu_refs[u] != UINT16_MAX) unit_gpu_refs[u]++;
            } else if (until > unit_pin[u]) unit_pin[u] = until;
        }
    if (window_reserved && unit_ahead)   /* (HOS_PS5_ZERO_SCAN: the units backed here before the game touched them) */
        for (uint64_t u = (a - HOS_PS5_GUEST_LO) / UNIT; u < (a + size - HOS_PS5_GUEST_LO + UNIT - 1) / UNIT; u++)
            if (unit_state[u] != U_COMMITTED) unit_ahead[u] = 1;
    const int ok = window_reserved && commit_units_wait(a & ~(uintptr_t)(UNIT - 1), a + size);
    pthread_mutex_unlock(&window_lock);
    return ok;
}
int hos_ps5_commit_now(void *addr, size_t size) { return commit_pinned(addr, size, UINT32_MAX); }
/* (Longshot Trinity v1.4.2, ps5/mesa-patches/0006-import-access.patch) The driver's question before it gives a range the GPU's access: 1 where all of it is backed in
   the window. Every mapping there has the access from the start, and no change of protection takes it (the top of this file; the reclaim's does for a moment, of units
   no import has pinned). HOS_PS5_GPU_GRANT=1: 0 always, granted at each import as before */
int hos_ps5_gpu_reaches(const void *address, uint64_t bytes) {
    static int as_before = -1;
    if (as_before < 0) {
        const char *e = getenv("HOS_PS5_GPU_GRANT");
        as_before = e && e[0] == '1' && !e[1];
    }
    const uintptr_t a = (uintptr_t)address;
    if (as_before || !bytes || !window_reserved || !in_window(a, a + bytes)) return 0;
    for (uint64_t u = (a - HOS_PS5_GUEST_LO) / UNIT; u < (a + bytes - HOS_PS5_GUEST_LO + UNIT - 1) / UNIT; u++)
        if (__atomic_load_n(&unit_state[u], __ATOMIC_ACQUIRE) != U_COMMITTED) return 0;
    return 1;
}
int hos_ps5_commit_io(void *addr, size_t size) { return commit_pinned(addr, size, secs_now() + 30); }
/* (v40, vk_memory.cpp reap_mirrors) a pool's import freed, the GPU past it: its pin on [addr, addr + size) goes. A count at its
   ceiling stays (more pools than it counts: pinned for good, as before) */
void hos_ps5_gpu_unpin(void *addr, size_t size) {
    const uintptr_t a = (uintptr_t)addr;
    if (!size || !in_window(a, a + size)) return;
    window_enter();
    for (uint64_t u = (a - HOS_PS5_GUEST_LO) / UNIT; u < (a + size - HOS_PS5_GUEST_LO + UNIT - 1) / UNIT; u++)
        if (unit_gpu_refs[u] && unit_gpu_refs[u] != UINT16_MAX) unit_gpu_refs[u]--;
    pthread_mutex_unlock(&window_lock);
}

BOOL VirtualFree(void *addr, SIZE_T size, DWORD type) {
    const uintptr_t a = (uintptr_t)addr;
    if (in_window(a, a + (size ? size : 1))) {
        if (type & MEM_DECOMMIT) hos_ps5_decommit(addr, size);
        return TRUE;
    }
    if (type & MEM_DECOMMIT) return ps5_vrange_decommit(addr, size) == 0;
    if (type & MEM_RELEASE) {
        pthread_mutex_lock(&regions_lock);
        for (int i = 0; i < 256; i++)
            if (regions[i].base == a) {
                ps5_vrange_release(addr, regions[i].size);
                regions[i].base = 0;
                pthread_mutex_unlock(&regions_lock);
                return TRUE;
            }
        pthread_mutex_unlock(&regions_lock);
    }
    set_error(ERROR_INVALID_PARAMETER);
    return FALSE;
}

/* Whole 16 KiB kernel pages; guest pages keep their GPU bits (see the top of the file) */
BOOL VirtualProtect(void *addr, SIZE_T size, DWORD protect, DWORD *old) {
    const uintptr_t lo = (uintptr_t)addr & ~(uintptr_t)0x3FFF, hi = ((uintptr_t)addr + size + 0x3FFF) & ~(uintptr_t)0x3FFF;
    if (old) *old = PAGE_READWRITE;
    const int gpu = in_window(lo, hi) ? GPU_RW : 0;
    return sceKernelMprotect((void *)lo, hi - lo, prot_bits(protect) | gpu) == 0 ? TRUE : (set_error(ERROR_INVALID_PARAMETER), FALSE);
}

SIZE_T VirtualQuery(const void *addr, MEMORY_BASIC_INFORMATION *mbi, SIZE_T size) {
    if (size < sizeof *mbi) return 0;
    memset(mbi, 0, sizeof *mbi);
    const uintptr_t a = (uintptr_t)addr;
    mbi->BaseAddress = (void *)(a & ~(uintptr_t)0xFFF);
    mbi->Type = 0x20000;
    if (window_reserved && in_window(a, a + 1)) {
        const uint64_t u = (a - HOS_PS5_GUEST_LO) / UNIT;
        const uint8_t s = __atomic_load_n(&unit_state[u], __ATOMIC_ACQUIRE);
        uint64_t end = u + 1;
        while (end < GUEST_UNITS && __atomic_load_n(&unit_state[end], __ATOMIC_RELAXED) == s) end++;
        mbi->AllocationBase = (void *)HOS_PS5_GUEST_LO;
        mbi->RegionSize = HOS_PS5_GUEST_LO + end * UNIT - (uintptr_t)mbi->BaseAddress;
        mbi->State = s == U_COMMITTED ? MEM_COMMIT : MEM_RESERVE;
        mbi->Protect = mbi->AllocationProtect = s == U_COMMITTED ? PAGE_READWRITE : PAGE_NOACCESS;
        return sizeof *mbi;
    }
    /* shortcut: outside the window every address reads as committed; ask the kernel (sceKernelQueryMemoryProtection)
       when a caller needs more */
    mbi->AllocationBase = mbi->BaseAddress;
    mbi->RegionSize = 0x1000;
    mbi->State = MEM_COMMIT, mbi->Protect = mbi->AllocationProtect = PAGE_READWRITE;
    return sizeof *mbi;
}

/* ---- stacks: direct memory with an unmapped guard page below (libkernel's come from flexible memory) ---------- */
static volatile int64_t stack_bytes, stack_count;   /* (the meter's: what the stacks have backed, and how many) */

/* Stacks grow as they are used. A stack reserves its whole size (and a guard unit below it) but backs only its top
   STACK_FIRST at first; a fault in the reserved part below what is backed (mc_err: page not present) backs down to the
   faulting unit and the access is retried (hos_ps5_stack_fault, from win32_posix.c's signal handler). The handler runs
   on a small alternate stack of the thread's own (hos_ps5_signal_stack): the faulting thread has no stack left to run
   it on. Each stack was 8 or 16 MiB backed whole: 1.7 GB for 96 threads that touch a fraction of it. */
#define STACK_FIRST (256u << 10)
#define STACK_SLOTS 1024
typedef struct { uintptr_t low, high, backed; } StackRange;   /* (usable [low, high), backed from `backed` up) */
static StackRange stacks[STACK_SLOTS];
static pthread_mutex_t stacks_lock = PTHREAD_MUTEX_INITIALIZER;

void *hos_ps5_stack_alloc(size_t *size) {
    const size_t n = (*size + UNIT - 1) & ~(size_t)(UNIT - 1);
    void *base = NULL;
    if (ps5_vrange_reserve(n + UNIT, NULL, UNIT, &base) != 0) return NULL;
    const uintptr_t low = (uintptr_t)base + UNIT, high = low + n;
    const size_t first = n < STACK_FIRST ? n : STACK_FIRST;
    if (ps5_vrange_commit((void *)(high - first), first, PS5_SHM_READ | PS5_SHM_WRITE) != 0) {
        ps5_vrange_release(base, n + UNIT);
        return NULL;
    }
    pthread_mutex_lock(&stacks_lock);
    int slot = -1;
    for (int i = 0; i < STACK_SLOTS && slot < 0; i++)
        if (!stacks[i].high) slot = i;
    if (slot >= 0) __atomic_store_n(&stacks[slot].low, low, __ATOMIC_RELAXED), stacks[slot].backed = high - first,
                   __atomic_store_n(&stacks[slot].high, high, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&stacks_lock);
    if (slot < 0) {   /* (no slot: backed whole, as before) */
        if (ps5_vrange_commit((void *)low, n, PS5_SHM_READ | PS5_SHM_WRITE) != 0) {
            ps5_vrange_release(base, n + UNIT);
            return NULL;
        }
        __atomic_add_fetch(&stack_bytes, (int64_t)(n - first), __ATOMIC_RELAXED);
    }
    *size = n;
    __atomic_add_fetch(&stack_bytes, (int64_t)first, __ATOMIC_RELAXED);
    __atomic_add_fetch(&stack_count, 1, __ATOMIC_RELAXED);
    return (void *)low;   /* (the unit below stays reserved: the guard) */
}
void hos_ps5_stack_free(void *stack, size_t size) {
    const uintptr_t low = (uintptr_t)stack;
    pthread_mutex_lock(&stacks_lock);
    for (int i = 0; i < STACK_SLOTS; i++)
        if (stacks[i].high && stacks[i].low == low) {
            __atomic_sub_fetch(&stack_bytes, (int64_t)(stacks[i].high - stacks[i].backed), __ATOMIC_RELAXED);
            stacks[i].high = 0;
            goto found;
        }
    __atomic_sub_fetch(&stack_bytes, (int64_t)size, __ATOMIC_RELAXED);
found:
    pthread_mutex_unlock(&stacks_lock);
    __atomic_sub_fetch(&stack_count, 1, __ATOMIC_RELAXED);
    ps5_vrange_release((char *)stack - UNIT, size + UNIT);
}
/* A page-not-present fault at addr: 1 when it is in a stack's reserved part, now backed down to it (retry the access) */
int hos_ps5_stack_fault(uintptr_t addr) {
    for (int i = 0; i < STACK_SLOTS; i++) {
        StackRange *r = &stacks[i];
        const uintptr_t high = __atomic_load_n(&r->high, __ATOMIC_ACQUIRE);
        if (!high || addr < r->low || addr >= high) continue;
        pthread_mutex_lock(&stacks_lock);
        int ok = 1;
        if (addr < r->backed) {
            const uintptr_t from = (addr & ~(uintptr_t)(UNIT - 1)) > r->low + UNIT ? (addr & ~(uintptr_t)(UNIT - 1)) - UNIT : r->low;
            ok = ps5_vrange_commit((void *)from, r->backed - from, PS5_SHM_READ | PS5_SHM_WRITE) == 0;
            if (ok) __atomic_add_fetch(&stack_bytes, (int64_t)(r->backed - from), __ATOMIC_RELAXED), r->backed = from;
        }
        pthread_mutex_unlock(&stacks_lock);
        return ok;
    }
    return 0;
}
/* The calling thread's alternate signal stack (64 KiB of direct memory), so a stack fault can be handled */
void hos_ps5_signal_stack(void) {
    stack_t cur;
    if (sigaltstack(NULL, &cur) == 0 && !(cur.ss_flags & SS_DISABLE)) return;
    void *base = NULL;
    if (ps5_vrange_reserve(64u << 10, NULL, UNIT, &base) != 0) return;
    if (ps5_vrange_commit(base, 64u << 10, PS5_SHM_READ | PS5_SHM_WRITE) != 0) return;
    stack_t ss = {.ss_sp = base, .ss_size = 64u << 10, .ss_flags = 0};
    sigaltstack(&ss, NULL);
}

/* Threads on those stacks. A Win32 thread here is detached; its stack can only go once it has ended, so it is made
   joinable and handed at its end to a reaper thread that joins it and frees the stack. Guest threads ask for 64 MiB,
   every byte of which the console commits: they get HOS_PS5_STACK_MB (16) at most. */
typedef struct Reap {
    struct Reap *next;
    pthread_t th;
    void *stack;
    size_t size;
    void *(*fn)(void *);
    void *arg;
} Reap;
static Reap *reap_list;
static pthread_mutex_t reap_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t reap_wake = PTHREAD_COND_INITIALIZER;
static pthread_once_t reaper_once = PTHREAD_ONCE_INIT;

static void *reaper_main(void *unused) {
    (void)unused;
    pthread_mutex_lock(&reap_lock);
    for (;;) {
        while (!reap_list) pthread_cond_wait(&reap_wake, &reap_lock);
        Reap *r = reap_list;
        reap_list = r->next;
        pthread_mutex_unlock(&reap_lock);
        pthread_join(r->th, NULL);
        hos_ps5_stack_free(r->stack, r->size);
        free(r);
        pthread_mutex_lock(&reap_lock);
    }
    return NULL;
}
static void reaper_start(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, reaper_main, NULL) == 0) pthread_detach(t);
}

void hos_ps5_sample_register(void);
static void *thread_trampoline(void *p) {
    void hos_ps5_tls_thread_starts(void);
    hos_ps5_tls_thread_starts();   /* (before the first of its own variables: tls_fast.c) */
    Reap *r = (Reap *)p;
    hos_ps5_signal_stack();
    hos_ps5_sample_register();
    /* (the default MXCSR, as win32_posix.c's thread_entry: a game thread's may flush by its FPCR.FZ, and a thread it
       starts must not take that on: hos_thread.c's a64_fpn_mxcsr) */
    __builtin_ia32_ldmxcsr(0x1F80);
    void *result = r->fn(r->arg);
    pthread_mutex_lock(&reap_lock);   /* (joined once this function has returned: the stack is not freed under it) */
    r->next = reap_list, reap_list = r;
    pthread_cond_signal(&reap_wake);
    pthread_mutex_unlock(&reap_lock);
    return result;
}

static size_t stack_cap(void) {
    static size_t cap;
    if (!cap) {
        const char *e = getenv("HOS_PS5_STACK_MB");
        cap = (size_t)(e && atoi(e) > 0 ? atoi(e) : 16) << 20;
    }
    return cap;
}

int hos_ps5_thread_start(pthread_t *th, size_t stack, void *(*fn)(void *), void *arg) {
    pthread_once(&reaper_once, reaper_start);
    size_t size = stack < stack_cap() ? stack : stack_cap();
    Reap *r = (Reap *)calloc(1, sizeof *r);
    if (!r) return ENOMEM;
    r->stack = hos_ps5_stack_alloc(&size);
    if (!r->stack) { free(r); return ENOMEM; }
    r->size = size, r->fn = fn, r->arg = arg;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstack(&a, r->stack, size);
    const int e = pthread_create(&r->th, &a, thread_trampoline, r);
    pthread_attr_destroy(&a);
    if (e) {
        hos_ps5_stack_free(r->stack, size);
        free(r);
        return e;
    }
    *th = r->th;
    return 0;
}

/* ---- futexes and thread ids ---- */
long hos_ps5_futex(volatile uint32_t *word, int op, uint32_t value, const struct timespec *relative) {
    if (op == FUTEX_WAKE_PRIVATE) return _umtx_op((void *)word, UMTX_OP_WAKE_PRIVATE, value, NULL, NULL);
    struct timespec t = relative ? *relative : (struct timespec){0};
    /* (a timespec in uaddr2 with its size in uaddr is a relative timeout; FreeBSD answers ETIMEDOUT as Linux does) */
    return _umtx_op((void *)word, UMTX_OP_WAIT_UINT_PRIVATE, value, relative ? (void *)(uintptr_t)sizeof t : NULL,
                    relative ? &t : NULL);
}
pid_t hos_ps5_tid(void) { return (pid_t)pthread_getthreadid_np(); }

/* ---- modules: the libraries the Linux build loads are linked in ---- */
#define MOD_VK ((void *)(uintptr_t)0x48530001)
#define MOD_VULKAN ((void *)(uintptr_t)0x48530002)
#define MOD_SELF ((void *)(uintptr_t)0x48530003)

void *mkwvk_init(const void *host);                                      /* (gpu/vk/vk_main.cpp) */
void mkwvk_close_asked(void);
void *vk_icdGetInstanceProcAddr(void *instance, const char *name);      /* (RADV, linked in) */
extern volatile uint8_t hos_posix_keys[256] __attribute__((weak));       /* (host/posix/display_sdl.c) */
extern volatile int hos_posix_window[4] __attribute__((weak));
int hos_posix_post_message(unsigned msg, uintptr_t wp, intptr_t lp) __attribute__((weak));
int hos_posix_guest_discard(void *p, size_t n) __attribute__((weak));   /* (host/hos_main.c) */
int hos_posix_guest_memfd(void) __attribute__((weak));

void *hos_ps5_dlopen(const char *path, int mode) {
    (void)mode;
    if (!path) return MOD_SELF;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!strncasecmp(base, "longshot_vk.", 12) || !strncasecmp(base, "hookshot_vk.", 12)) return MOD_VK;
    if (!strncasecmp(base, "libvulkan.so", 12) || !strcasecmp(base, "vulkan-1.dll")) return MOD_VULKAN;
    return NULL;   /* (SDL, X11, Wayland ...: not on the console; host/ps5/hos_sdl_ps5.c stands in for SDL) */
}

void *hos_ps5_dlsym(void *module, const char *name) {
    if (!name) return NULL;
    if (module == MOD_VK) {
        if (!strcmp(name, "mkwvk_init")) return (void *)mkwvk_init;
        if (!strcmp(name, "mkwvk_close_asked")) return (void *)mkwvk_close_asked;
        return NULL;
    }
    if (module == MOD_VULKAN) return !strcmp(name, "vkGetInstanceProcAddr") ? (void *)vk_icdGetInstanceProcAddr : NULL;
    /* (RTLD_DEFAULT, or the executable: what the Linux build finds across its .so boundary) */
    if (!strcmp(name, "hos_posix_keys")) return (void *)hos_posix_keys;
    if (!strcmp(name, "hos_posix_window")) return (void *)hos_posix_window;
    if (!strcmp(name, "hos_posix_post_message")) return (void *)hos_posix_post_message;
    if (!strcmp(name, "hos_posix_guest_discard")) return (void *)hos_posix_guest_discard;
    if (!strcmp(name, "hos_posix_guest_memfd")) return NULL;   /* (no dma-bufs: pools are host-pointer imports) */
    return NULL;
}

int hos_ps5_dlclose(void *module) { (void)module; return 0; }

uintptr_t hos_ps5_exe_base(void) {
    extern char __executable_start[] __attribute__((weak));
    return (uintptr_t)__executable_start;
}

/* ---- Remote Play at the start: whether a Remote Play session (Sony's app, Chiaki) is connected as the title starts, so that
   longshot_env_remote.txt's lines go over longshot_env.txt's (host/hos_main.c). Asked of libSceSystemService, which the title has
   loaded already: sceSystemServiceGetRemoteplayStatus wrote 1 into its first buffer in a session and 0 on the TV (v0.8.52, the
   PS5 Pro on 13.60). (libSceRemoteplay itself loads from the sandbox's /<word>/common/lib, but sceKernelDlsym finds none of its
   functions by name.) Its arguments are not documented: two zeroed buffers, which either form, (int *) or (user, int *), only
   writes into. HOS_PS5_REMOTE=1 or 0 (longshot_env.txt) says so without asking. Asked once, at the start: a session joined or
   left later changes nothing until the next start ---- */
int sceSystemServiceGetRemoteplayStatus(void *a, void *b);
int hos_ps5_remote_play_now(void) {   /* (v1.5.0: asked again in play, without a line each time: host/ps5/platform.c haptics_wanted) */
    const char *e = getenv("HOS_PS5_REMOTE");
    if (e && *e) return e[0] == '1' || e[0] == 'y' || e[0] == 'Y' || !strcasecmp(e, "on") || !strcasecmp(e, "true");
    static uint64_t a[8], b[8];
    return sceSystemServiceGetRemoteplayStatus(a, b) == 0 && (uint32_t)a[0] == 1;
}
int hos_ps5_remote_play(void) {
    const char *e = getenv("HOS_PS5_REMOTE");
    if (e && *e) {
        const int on = e[0] == '1' || e[0] == 'y' || e[0] == 'Y' || !strcasecmp(e, "on") || !strcasecmp(e, "true");
        fprintf(stderr, "[ps5] remote play: %s (HOS_PS5_REMOTE=%s)\n", on ? "taken as connected" : "taken as not connected", e);
        return on;
    }
    static uint64_t a[8], b[8];
    const int r = sceSystemServiceGetRemoteplayStatus(a, b);
    const int on = r == 0 && (uint32_t)a[0] == 1;
    fprintf(stderr, "[ps5] remote play: %s (the system service's status call %#x, buffers %#llx %#llx / %#llx %#llx)\n",
            on ? "connected" : "not connected", (unsigned)r, (unsigned long long)a[0], (unsigned long long)a[1],
            (unsigned long long)b[0], (unsigned long long)b[1]);
    return on;
}

/* ---- the end: the shell closes the title (exit() and _exit are a crash report) ---- */
void hos_ps5_mic_end(void);   /* (host/ps5/hos_sdl_ps5.c: the microphone's port closed, its thread ended; HOS_PS5_MIC=1) */
void hos_ps5_exit(int code) {
    fprintf(stderr, "[ps5] exit %d: asking the shell to close the title\n", code);
    hos_ps5_trace("exit %d: the title asked the console to close it", code);
    hos_ps5_mic_end();   /* (300 ms at most; nothing when the microphone was never opened) */
    fflush(NULL);
    hos_ps5_klog_drain(1500);
    (void)sceSystemServiceLoadExec("exit", NULL);
    for (;;) sceKernelUsleep(100000);
}

/* ---- a start of its own: the title started again in place of this one (the shader preparation's launch, vk_main.cpp). Through
   the shell's LoadExec of the title's own executable (a new process: what this one held is the console's again), with
   /app0/restarted.txt beside it for the start it makes (host/hos_main.c takes it, so a run's switches that asked for a restart do
   not ask again). Should the shell refuse, the player is told to start it again and the title closes ---- */
#include <unistd.h>
static void notify_player(const char *text);
void hos_ps5_restart(const char *why) {
    fprintf(stderr, "[ps5] restart: %s: the title starts again\n", why);
    hos_ps5_mic_end();   /* (the microphone's port given back first: the start it makes opens its own) */
    fflush(NULL);
    hos_ps5_klog_drain(1500);
    /* (the start it makes knows itself by this file, which host/hos_main.c deletes: LoadExec's arguments do not reach it) */
    FILE *m = fopen("/app0/restarted.txt", "w");
    if (m) fputs(why, m), fclose(m);
    static const char *const args[] = {"--restarted", NULL};
    const int asked = strstr(why, "menu") != NULL;   /* (the menu's Restart Now, host/hos_relaunch.c) */
    if (asked) notify_player("Your settings are saved. If Longshot Trinity does not come back by itself, start it again.");   /* (first: some consoles only go to the home screen) */
    const int r = sceSystemServiceLoadExec("/app0/eboot.bin", args);
    if (r == 0)   /* (taken: the shell ends this process and starts the new one, asynchronously. v1.5.0: 10 s at most for the menu's, then it closes) */
        for (int i = 0; !asked || i < 100; i++) sceKernelUsleep(100000);
    unlink("/app0/restarted.txt");
    fprintf(stderr, "[ps5] restart: LoadExec of /app0/eboot.bin answered %#x: closing instead\n", (unsigned)r);
    if (!asked) notify_player("Longshot is ready. Start it again to play.");
    hos_ps5_exit(0);
}

/* ---- what host/posix/prof.c and the C library give the Linux build ---- */
/* shortcut: no sampling profiler on the console (prof.c reads Linux's perf events); HOS_PROFILE does nothing here */
void hos_prof_start(void) {}

/* timegm: the console's libc has none. UTC fields to seconds since 1970, days counted as civil-from-days does
   (Howard Hinnant's algorithm), any year, months normalised. shortcut: belongs in PS5_PayloadSDK's platform layer */
time_t timegm(struct tm *t) {
    long long y = t->tm_year + 1900LL, m = t->tm_mon;
    y += m / 12, m %= 12;
    if (m < 0) m += 12, y--;
    y -= m < 2;
    const long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const long long doy = (153 * (m + (m > 1 ? -2 : 10)) + 2) / 5 + t->tm_mday - 1;
    const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long long days = era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + t->tm_hour * 3600LL + t->tm_min * 60LL + t->tm_sec);
}

/* ---- three calls only libraries a title does not load export (null at run time: ps5/tools/link.sh refuses them) ---- */
int isatty(int fd) { (void)fd; return 0; }   /* (no terminal on the console: standard error goes to klog) */
void hos_ps5_sample_name(pthread_t thread, const char *name);
int pthread_setname_np(pthread_t thread, const char *name) {
    pthread_set_name_np(thread, name);
    if (pthread_equal(thread, pthread_self())) hos_ps5_sample_register();   /* (v1.4.4: the renderer's threads name themselves before anything else: they were "thread28") */
    hos_ps5_sample_name(thread, name);
    return 0;
}
/* fnmatch for the Win32 FindFirstFile patterns win32_posix.c passes: '*' and '?', FNM_CASEFOLD (the only flag used) */
int fnmatch(const char *pattern, const char *s, int flags) {
    const int fold = (flags & 0x10) != 0;   /* (FNM_CASEFOLD) */
    const char *star = NULL, *resume = NULL;
    while (*s) {
        const char a = fold && *pattern >= 'A' && *pattern <= 'Z' ? (char)(*pattern + 32) : *pattern;
        const char b = fold && *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s;
        if (*pattern == '*') { star = ++pattern, resume = s; continue; }
        if (*pattern && (*pattern == '?' || a == b)) { pattern++, s++; continue; }
        if (!star) return 1;
        pattern = star, s = ++resume;
    }
    while (*pattern == '*') pattern++;
    return *pattern ? 1 : 0;
}

/* ---- a test run's clean stop: ps5/tools/run.py puts /app0/quit-run.txt in the title folder when its measurement is done;
   the title deletes it and leaves through the shell, as a player's quit would (never a kill: PS5_Vulkan's rule) ---- */
#include <unistd.h>
int hos_ps5_restarted;   /* (host/hos_main.c: this start is the one a restart made, --restarted) */
/* (v2.0.2) A start that stands still (start_watch.h): what every thread of the game waits for goes to the log, and the title starts again by itself, once: start-stood.txt says it did,
   until the game is past its start. HOS_PS5_START_WATCH=0: off */
#include "../start_watch.h"
static void start_look(void) {
    static StartWatch w;
    static int over;
    extern volatile int64_t hos_fs_reads[3];     /* (host/nn_fs.c) */
    extern volatile long long hos_vi_presents;   /* (host/nn_vi.c) */
    extern volatile int hos_game_started;        /* (host/nn_applet.c) */
    void hos_thread_dump(void);
    void hos_kernel_dump(void);
    if (over) return;
    const int past = __atomic_load_n(&hos_game_started, __ATOMIC_ACQUIRE);
    if (past) { over = 1, unlink("/app0/start-stood.txt"); return; }
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!start_watch_step(&w, t.tv_sec * 1000000000ll + t.tv_nsec, __atomic_load_n(&hos_vi_presents, __ATOMIC_RELAXED), __atomic_load_n(&hos_fs_reads[0], __ATOMIC_RELAXED), past)) return;
    over = 1;
    const char *off = getenv("HOS_PS5_START_WATCH");
    const int again = access("/app0/start-stood.txt", F_OK) != 0 && !(off && *off && atoi(off) == 0);
    fprintf(stderr, "[ps5] the game's start stands still: 40 s of pictures, nothing read for 20 s, and not past its logo. Its threads:\n");
    hos_thread_dump(), hos_kernel_dump();
    fflush(NULL);
    sceKernelUsleep(3000000);   /* (so much of the log goes out first) */
    if (!again) return notify_player("The game stands still at its start. Close it and start it again.");
    FILE *m = fopen("/app0/start-stood.txt", "w");
    if (!m) return notify_player("The game stands still at its start. Close it and start it again.");   /* (not again and again) */
    fclose(m);
    notify_player("The game stood still at its start, so it starts again.");
    hos_ps5_restart("the game's start stood still");
}
static void *quit_watch(void *unused) {
    (void)unused;
    /* (HOS_PS5_TEST_RESTART=<seconds>: a restart that many seconds in, once (not again in the start it makes)) */
    int restart_at = 0;
    for (int ticks = 0;; ticks++) {
        if (ticks == 4) {   /* (read 2 s in: this thread starts before longshot_env.txt and the run's switches are set) */
            const char *t = getenv("HOS_PS5_TEST_RESTART");
            restart_at = t && !hos_ps5_restarted ? atoi(t) : 0;
        }
        if (restart_at > 0 && ticks == restart_at * 2) hos_ps5_restart("HOS_PS5_TEST_RESTART");
        sceKernelUsleep(500000);
        start_look();
        {   /* (a thread that faults again and again stands still now: host/posix/win32_posix.c fault_again) */
            extern volatile int hos_ps5_fault_ends;
            if (__atomic_load_n(&hos_ps5_fault_ends, __ATOMIC_ACQUIRE)) {
                notify_player("Longshot stopped after an error and was closed. Its log says what happened.");
                hos_ps5_exit(3);
            }
        }
        if (access("/app0/quit-run.txt", F_OK) == 0) {
            unlink("/app0/quit-run.txt");
            fprintf(stderr, "[ps5] quit-run.txt: the run is over\n");
            hos_ps5_exit(0);
        }
    }
    return NULL;
}
#ifdef PS5_HEAP_TRIM
/* The heap's free memory goes back to the title's pool every 10 s (the platform heap gives its pieces back only whole, and
   only when asked or every few thousand frees): what a burst of shader compiles took is the game's again soon after.
   Not more often: every 2 s, an area loading mapped and unmapped the same memory again and again (23 fps for 27). */
static void *heap_trim_loop(void *unused) {
    (void)unused;
    for (;;) {
        sceKernelUsleep(10000000);
        ps5_heap_trim();
#ifdef PS5_HEAP_GIVE
        /* (Longshot Trinity v0.8.91) and the whole units inside the blocks that stayed free since the look before: a title's heap held
           570 MiB so all through a session, in segments that small blocks kept. A few runs at a time, the arenas' locks free between
           them: the threads that allocate wait for a run's system calls at most */
        if (heap_give_on()) {
            bool more = ps5_heap_give(1, 4);
            for (int i = 0; more && i < 1000; i++) {
                sceKernelUsleep(2000);
                more = ps5_heap_give(-1, 4);
            }
        }
#endif
    }
    return NULL;
}
#endif
void hos_ps5_quit_watch(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, quit_watch, NULL) == 0) pthread_detach(t);
#ifdef PS5_HEAP_TRIM
    if (pthread_create(&t, NULL, heap_trim_loop, NULL) == 0) pthread_detach(t);
#endif
}

/* ---- HOS_PS5_TIMING=1: how long the waits the runtime builds on take on the console (each asked for the time named) ---- */
#include <sched.h>
static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
/* The console's CPUs as the title sees them, one line at the start: which logical processors the title may run on, which
   share a core, and which share a level 3 cache (the pins below and GetLogicalProcessorInformation go by it). Read on each
   processor in turn (CPUID 0x8000001e: the core; 0x8000001d, cache 3: how many share it). */
#include <cpuid.h>
uint64_t hos_ps5_l3_mask[2];   /* (the two halves of the title's processors by level 3 cache; 0: not read) */
void hos_ps5_cpu_topology(void) {
    uint64_t was = 0;
    const int got = scePthreadGetaffinity(pthread_self(), &was);
    if (got != 0 || !was) {
        fprintf(stderr, "[ps5] cpus: the thread's affinity could not be read (%#x)\n", (unsigned)got);
        return;
    }
    char line[512];
    int n = 0, first_l3 = -1;
    for (int i = 0; i < 64; i++) {
        if (!(was >> i & 1)) continue;
        if (scePthreadSetaffinity(pthread_self(), 1ull << i) != 0) continue;
        sched_yield();
        unsigned a, b, c, d, share = 0;
        __cpuid_count(0x8000001e, 0, a, b, c, d);
        const unsigned apic = a, core = b & 0xff;
        __cpuid_count(0x8000001d, 3, a, b, c, d);
        if ((a & 0x1f) && ((a >> 5) & 7) == 3) share = ((a >> 14) & 0xfff) + 1;
        int l3 = (int)apic;
        for (unsigned s = share; s > 1; s >>= 1) l3 >>= 1;   /* (the processors of one cache: the APIC id less its low bits) */
        if (first_l3 < 0) first_l3 = l3;
        if (share) hos_ps5_l3_mask[l3 != first_l3] |= 1ull << i;
        if (n < (int)sizeof line - 32) n += snprintf(line + n, sizeof line - n, " %d:c%u/L%d", i, core, l3);
    }
    scePthreadSetaffinity(pthread_self(), was);
    fprintf(stderr, "[ps5] cpus: allowed %#llx; processor:core/L3%s; L3 halves %#llx %#llx\n", (unsigned long long)was, line,
            (unsigned long long)hos_ps5_l3_mask[0], (unsigned long long)hos_ps5_l3_mask[1]);
}

/* (HOS_PS5_TIMING=1) A file written in the title's folder, and what the other threads feel of it: one that only
   computes and one that opens another file there, while 24 MB are written, closed and renamed as the renderer saves its
   pipeline cache in play. Each step's time, and the longest pause each of the two threads saw. */
static volatile int file_probe_stop;
static double file_probe_gap[2];
static void *file_probe_cpu(void *unused) {
    (void)unused;
    double last = now_ms();
    while (!file_probe_stop) {
        const double t = now_ms();
        if (t - last > file_probe_gap[0]) file_probe_gap[0] = t - last;
        last = t;
    }
    return NULL;
}
static void *file_probe_open(void *unused) {
    (void)unused;
    while (!file_probe_stop) {
        const double t = now_ms();
        FILE *f = fopen("/app0/param.json", "rb");
        if (f) fclose(f);
        if (now_ms() - t > file_probe_gap[1]) file_probe_gap[1] = now_ms() - t;
        struct timespec ms = {0, 1000000};
        nanosleep(&ms, NULL);
    }
    return NULL;
}
/* QueryPerformanceCounter's clock (host/posix/windows.h): the time stamp counter's rate as the system gives it, or
   measured against CLOCK_MONOTONIC over 20 ms where it gives none; set before main, and at the first read otherwise. */
uint64_t hos_ps5_tsc0, hos_ps5_tsc_mult;
int64_t hos_ps5_ns0;
__attribute__((constructor)) void hos_ps5_clock_init(void) {
    uint64_t sceKernelGetTscFrequency(void);
    if (hos_ps5_tsc_mult) return;
    struct timespec t;
    uint64_t hz = sceKernelGetTscFrequency();
    if (hz < 100000000ull) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        const int64_t a = (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
        const uint64_t ta = __builtin_ia32_rdtsc();
        usleep(20000);
        clock_gettime(CLOCK_MONOTONIC, &t);
        hz = (uint64_t)((__builtin_ia32_rdtsc() - ta) * 1e9 / (double)((int64_t)t.tv_sec * 1000000000LL + t.tv_nsec - a));
    }
    clock_gettime(CLOCK_MONOTONIC, &t);
    hos_ps5_tsc0 = __builtin_ia32_rdtsc();
    hos_ps5_ns0 = (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
    __atomic_store_n(&hos_ps5_tsc_mult, (uint64_t)(((unsigned __int128)1000000000ull << 32) / hz), __ATOMIC_RELEASE);
    fprintf(stderr, "[ps5] clock: the time stamp counter at %llu Hz\n", (unsigned long long)hz);
}

/* clock_gettime for the whole title: the monotonic clocks from the time stamp counter, as QueryPerformanceCounter above.
   The kernel's is a system call here, about 3.4 us each on a PS5 Pro, and the renderer and the driver read the clock
   per draw and per query: in Kokiri Forest (3,180 draws a frame) the replay thread spent 23% of its time in it, half
   under std::chrono::steady_clock::now in temporal_note_skinned_draw (four reads a skinned draw, 250 of them a
   frame) and half under RADV's vkGetQueryPoolResults (os_time_get_absolute_timeout, once a query read). Defined in the
   executable, it is the one libc++ and the driver, linked in, call. The other clocks, and the first reads before the
   counter's rate is known, are the kernel's (sceKernelClockGettime, the same function under its other name).
   HOS_PS5_FAST_CLOCK=0: the kernel's for all, for an A/B. */
int sceKernelClockGettime(int id, struct timespec *ts);
static int ps5_fast_clock = 1;
void hos_ps5_clock_env(void) {
    const char *e = getenv("HOS_PS5_FAST_CLOCK");
    if (e && *e == '0') __atomic_store_n(&ps5_fast_clock, 0, __ATOMIC_RELEASE);
    fprintf(stderr, "[ps5] clock: clock_gettime's monotonic clocks %s (HOS_PS5_FAST_CLOCK)\n",
            ps5_fast_clock ? "from the time stamp counter" : "from the kernel");
}
int clock_gettime(clockid_t id, struct timespec *ts) {
    const uint64_t mult = __atomic_load_n(&hos_ps5_tsc_mult, __ATOMIC_ACQUIRE);
    if (mult && ts && (id == CLOCK_MONOTONIC || id == CLOCK_MONOTONIC_PRECISE || id == CLOCK_MONOTONIC_FAST) &&
        __atomic_load_n(&ps5_fast_clock, __ATOMIC_RELAXED)) {
        const int64_t ns = hos_ps5_ns0 + (int64_t)(((unsigned __int128)(__builtin_ia32_rdtsc() - hos_ps5_tsc0) * mult) >> 32);
        ts->tv_sec = ns / 1000000000LL;
        ts->tv_nsec = ns % 1000000000LL;
        return 0;
    }
    if (sceKernelClockGettime((int)id, ts) != 0) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

/* The game's package on the console: HOS_PS5_NUP, else Longshot's own folder (/data/longshot/oot.nup: a player with no
   emulator installed has nowhere else to put it, and the player's longshot_env.txt takes no paths), else the copy an
   emulator there already keeps, so one 25 GB file serves both: EglantinePS5's folder (under the name its dump has),
   PS5_Lichii's, then the one that had before 2026-11-10 (when none is there, the first, for the message). */
/* (Longshot Plus, as 0.3.5 had it) The game's package wherever a player put it: a .nup with OoT's title id in its head, in the
   folders Plus and the emulators use. 0.3.6 took upstream's fixed paths alone, and a package in /data/longshotplus/roms or
   /data/longshot/roms was not found: the game started on an empty romfs/ beside it, its heaps' sizes unread, and its
   graphics heap's creation wrote to guest 0 */
#include <dirent.h>
#include "game_on_drive.h"
static int ps5_find_any_nup_in_dir(const char *dir, char *out, size_t out_sz) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        const size_t len = strlen(name);
        if (name[0] == '.' || len <= 4 || strcasecmp(name + len - 4, ".nup")) continue;
        const int n = snprintf(out, out_sz, "%s/%s", dir, name);
        if (n > 0 && (size_t)n < out_sz && access(out, R_OK) == 0 && nup_is_oot(out)) {
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    return 0;
}
/* (v1.0.1) The game's file on a USB drive or extended storage, looked for once; NULL: none */
const char *hos_ps5_nup_on_drive(void) {
    static char path[PATH_MAX];
    static int looked;
    if (!looked) {
        looked = 1;
        GameOnDrive g = {0, 0};
        const double from = now_ms();
        const int found = game_on_drive(&g, "/mnt", path, sizeof path);
        if (!found) path[0] = 0;
        if (found) fprintf(stderr, "[ps5] the game's file is on a drive: %s (found in %.0f ms). Leave the drive in while you play\n", path, now_ms() - from);
        else if (g.drives) fprintf(stderr, "[ps5] %d USB, M.2 or extended storage drives, and no .nup of the game on them, two folders deep (looked for %.0f ms)\n", g.drives, now_ms() - from);
        else fprintf(stderr, "[ps5] no USB, M.2 or extended storage drive is there for the title (ShadowMountPlus 1.7beta4 and later shows them to its titles)\n");
    }
    return path[0] ? path : NULL;
}
/* (v1.0.3) why there is none, in a sentence for the screen */
const char *hos_ps5_nup_trouble(void) {
    static char why[640];
    game_file_trouble("/data", "/app0", why, sizeof why);
    return why;
}
const char *hos_ps5_nup(void) {
    static char discovered[PATH_MAX];
    static const char *const scan_dirs[] = {"/data/longshottrinity", "/data/longshottrinity/roms", "/data/longshotplus/roms",
                                            "/data/homebrew/longshotplus/roms", "/data/longshot/roms",
                                            "/data/homebrew/longshot/roms", "/data/longshot", "/data/eglantineps5/roms",
                                            /* (v1.0.3: the title's own folder, Longshot Oberon's, which keeps it there, and the two it shares with others) */
                                            "/app0", "/data/homebrew/PPSA93339", "/data/lichii/roms/oot", "/data/prosperoeden/roms/oot"};
    static const char *const places[] = {
        "/data/longshottrinity/oot.nup", "/data/longshot/oot.nup", "/data/longshotplus/roms/oot.nup", "/data/longshot/roms/oot.nup",
        "/data/eglantineps5/roms/The Legend of Zelda Ocarina of Time [0400486024dec000][v131072].nup",
        "/data/eglantineps5/roms/oot.nup", "/data/lichii/roms/oot/oot.nup", "/data/prosperoeden/roms/oot/oot.nup"};
    const char *set = getenv("HOS_PS5_NUP");
    if (set && *set) return set;
    if (access(places[0], R_OK) == 0) return places[0];
    for (size_t i = 0; i < sizeof scan_dirs / sizeof *scan_dirs; i++)
        if (ps5_find_any_nup_in_dir(scan_dirs[i], discovered, sizeof discovered)) return discovered;
    for (size_t i = 1; i < sizeof places / sizeof *places; i++)
        if (access(places[i], R_OK) == 0) return places[i];
    const char *const drive = hos_ps5_nup_on_drive();
    return drive ? drive : places[0];
}
static double file_probe_read_gap;
static void *file_probe_read(void *unused) {   /* (the game's own reads: 64 KiB pieces of its package, here and there) */
    (void)unused;
    const char *nup = hos_ps5_nup();
    FILE *f = fopen(nup, "rb");
    if (!f) return NULL;
    static char piece[65536];
    uint64_t at = 12345;
    while (!file_probe_stop) {
        at = at * 6364136223846793005ull + 1442695040888963407ull;
        const double t = now_ms();
        fseeko(f, (off_t)((at >> 20) % (20ull << 30)) & ~(off_t)0xffff, SEEK_SET);
        if (fread(piece, 1, sizeof piece, f) == 0) clearerr(f);
        if (now_ms() - t > file_probe_read_gap) file_probe_read_gap = now_ms() - t;
    }
    fclose(f);
    return NULL;
}
static void file_probe_at(const char *dir) {
    char path[256], tmp[256];
    snprintf(path, sizeof path, "%s/probe-file.bin", dir);
    snprintf(tmp, sizeof tmp, "%s/probe-file.bin.tmp", dir);
    const size_t n = 24u << 20;
    char *data = malloc(n);
    if (!data) return;
    memset(data, 0x5a, n);
    file_probe_stop = 0, file_probe_gap[0] = file_probe_gap[1] = 0;
    pthread_t a, b, c;
    file_probe_read_gap = 0;
    pthread_create(&a, NULL, file_probe_cpu, NULL);
    pthread_create(&b, NULL, file_probe_open, NULL);
    pthread_create(&c, NULL, file_probe_read, NULL);
    { struct timespec warm = {0, 300000000}; nanosleep(&warm, NULL); }
    const double idle_read = file_probe_read_gap;
    file_probe_read_gap = 0;
    const double t0 = now_ms();
    FILE *f = fopen(tmp, "wb");
    const double t1 = now_ms();
    if (f) fwrite(data, 1, n, f);
    const double t2 = now_ms();
    if (f) fclose(f);
    const double t3 = now_ms();
    rename(tmp, path);
    const double t4 = now_ms();
    unlink(path);
    const double t5 = now_ms();
    file_probe_stop = 1;
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    pthread_join(c, NULL);
    free(data);
    fprintf(stderr, "[ps5] timing: a read of 64 KiB from the game's package: %.1f ms at most with nothing written, %.1f ms while "
            "the 24 MB went to %s\n", idle_read, file_probe_read_gap, dir);
    fprintf(stderr, "[ps5] timing: 24 MB to %s: open %.1f ms, write %.1f, close %.1f, rename %.1f, unlink %.1f; meanwhile a "
            "computing thread paused %.1f ms at most, one opening a file in /app0 %.1f ms\n", dir, t1 - t0, t2 - t1, t3 - t2,
            t4 - t3, t5 - t4, file_probe_gap[0], file_probe_gap[1]);
}
/* (HOS_PS5_TIMING=2) A file grown to 2 GiB in pieces of 24 MB, each piece timed: whether a write at the end of a large file
   costs more than one at the end of a small one (the program cache is one file of several GB, written at its end). */
static void file_probe_grow(void) {
    const size_t n = 24u << 20;
    char *data = malloc(n);
    if (!data) return;
    memset(data, 0x5a, n);
    FILE *f = fopen("/app0/probe-grow.bin", "wb");
    if (!f) { free(data); return; }
    setvbuf(f, NULL, _IONBF, 0);
    char line[1024];
    int at = 0;
    for (int i = 0; i < 86; i++) {
        const double t0 = now_ms();
        fwrite(data, 1, n, f);
        if (i % 6 == 0 && at < (int)sizeof line - 24) at += snprintf(line + at, sizeof line - at, " %d MB: %.0f ms;", i * 24, now_ms() - t0);
        if (i % 6 == 0) fprintf(stderr, "[ps5] timing: (growing) at %d MB a piece of 24 MB took %.0f ms\n", i * 24, now_ms() - t0);
    }
    const double t0 = now_ms();
    fclose(f);
    const double t1 = now_ms();
    unlink("/app0/probe-grow.bin");
    free(data);
    fprintf(stderr, "[ps5] timing: 24 MB written at the end of a file of%s close %.0f ms, unlink %.0f ms\n", line, t1 - t0, now_ms() - t1);
}
static void hos_ps5_file_probe(void) {
    if (getenv("HOS_PS5_TIMING") && *getenv("HOS_PS5_TIMING") == '2') file_probe_grow();
    file_probe_at("/app0");
    file_probe_at("/data/homebrew/PPSA99024");
    mkdir("/data/hookshot", 0777);
    file_probe_at("/data/hookshot");
}

void hos_ps5_timing_probe(void) {
    const char *e = getenv("HOS_PS5_TIMING");
    if (!e || (*e != '1' && *e != '2')) return;
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_condattr_t ca;
    pthread_cond_t cv;
    pthread_condattr_init(&ca);
    const int clock_set = pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &ca);
    struct timespec at;
    clock_gettime(CLOCK_MONOTONIC, &at);
    at.tv_nsec += 10000000;
    if (at.tv_nsec >= 1000000000) at.tv_sec++, at.tv_nsec -= 1000000000;
    pthread_mutex_lock(&mu);
    double t0 = now_ms();
    const int r = pthread_cond_timedwait(&cv, &mu, &at);
    const double cond_ms = now_ms() - t0;
    pthread_mutex_unlock(&mu);
    volatile uint32_t word = 0;
    struct timespec ten = {0, 10000000};
    t0 = now_ms();
    const long fr = hos_ps5_futex(&word, FUTEX_WAIT_PRIVATE, 0, &ten);
    const double futex_ms = now_ms() - t0;
    t0 = now_ms();
    for (int i = 0; i < 10; i++) Sleep(1);
    const double sleep_ms = (now_ms() - t0) / 10;
    struct timespec one = {0, 1000000};
    t0 = now_ms();
    for (int i = 0; i < 10; i++) nanosleep(&one, NULL);
    const double nano_ms = (now_ms() - t0) / 10;
    t0 = now_ms();
    for (int i = 0; i < 1000; i++) sched_yield();
    const double yield_us = (now_ms() - t0);
    {   /* (the log: hookshot_log.txt is unbuffered, a write a line) */
        FILE *f = fopen("/app0/probe-write.txt", "w");
        if (f) {
            setvbuf(f, NULL, _IONBF, 0);
            double worst = 0;
            const double w0 = now_ms();
            for (int i = 0; i < 200; i++) {
                const double s0 = now_ms();
                fputs("[hos probe] a line of about the length the runtime logs, eighty characters or so....\n", f);
                fflush(f);
                if (now_ms() - s0 > worst) worst = now_ms() - s0;
            }
            fprintf(stderr, "[ps5] timing: 200 unbuffered log lines to /app0 took %.1f ms (longest %.2f ms)\n", now_ms() - w0, worst);
            fclose(f);
            unlink("/app0/probe-write.txt");
        }
    }
    {   /* (the VSync thread's sleep: host/hos_thread.c sleep_ns, a waitable timer, 60 times 16.7 ms) */
        HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        double worst = 0;
        const double v0 = now_ms();
        for (int i = 0; i < 60; i++) {
            LARGE_INTEGER due;
            due.QuadPart = -166666;
            const double s0 = now_ms();
            SetWaitableTimerEx(timer, &due, 0, NULL, NULL, NULL, 0);
            WaitForSingleObject(timer, INFINITE);
            if (now_ms() - s0 > worst) worst = now_ms() - s0;
        }
        fprintf(stderr, "[ps5] timing: 60 waitable-timer sleeps of 16.7 ms took %.1f ms (longest %.1f ms)\n", now_ms() - v0, worst);
    }
    hos_ps5_file_probe();
    fprintf(stderr, "[ps5] timing: cond 10 ms (monotonic clock set %d) took %.2f ms (result %d); futex 10 ms took %.2f ms "
            "(result %ld); Sleep(1) %.2f ms; nanosleep 1 ms %.2f ms; sched_yield %.2f us\n", clock_set, cond_ms, r, futex_ms,
            fr, sleep_ms, nano_ms, yield_us);
}


/* ---- HOS_PS5_SAMPLE=<start>,<seconds>: a sampling profiler. From <start> seconds after launch, for <seconds>, every
   thread started through CreateThread is interrupted (SIGUSR1) every 2 ms in turn, and the chain of calls it was in is
   counted: the instruction, then up to 10 return addresses found through the frame pointers (everything here is built
   with them; a sample in a system library starts from the word at its stack pointer, as its system-call wrappers are
   leaf functions). /app0/ps5_samples.txt gets one line per thread and chain: "<count> <thread> <eboot offset>..."
   (ps5/tools/samples.py names them). No allocation and no thread-local storage in the handler.
   HOS_PS5_SAMPLE=busy,<seconds>[,<draws>] (Longshot Trinity v1.4.0): from the first frame of so many draws on (3500), only while the frames have as many, until
   that many seconds of them are in: a scene's heaviest view, whenever the player stands before it
   HOS_PS5_SAMPLE=self,<seconds>[,<draws>] (v1.4.7; a test build's default, self,30,3700; 0: none): in the same views the render thread alone, every millisecond, and not while the passes
   are timed (gpu/vk/vk_gprof.h). An interrupt of one thread in a thousand microseconds costs it some three, so an ordinary run brings the busiest thread's profile with it ---- */
#include <signal.h>
#include "../test_build.h"
#include <ucontext.h>
#include <ps5platform/context.h>   /* (the console's machine context: mc_rip where the fork's header puts it) */
#define SAMPLE_THREADS 256
#define SAMPLE_SLOTS 2048
#define SAMPLE_DEPTH 11
#define SAMPLE_PAIRS 8192
typedef struct { uint64_t hash; uint32_t count; uint8_t n; uintptr_t at[SAMPLE_DEPTH]; } SampleChain;
/* (Longshot Trinity v1.4.4: a chain there is no room for left is counted by its instruction and that one's caller alone: the render thread's chains filled the table in a
   few seconds, and half of its samples were lost) */
typedef struct { uintptr_t at[2]; uint32_t count; } SamplePair;
typedef struct { pthread_t th; char name[32]; volatile int used; SampleChain chain[SAMPLE_SLOTS]; SamplePair pair[SAMPLE_PAIRS]; uint32_t other; } SampleThread;
static SampleThread *sample_threads;
static volatile int sample_n;
static volatile int sample_on;
static volatile int sample_draws, sample_busy_at;   /* (busy: the last frame's draws; how many make one) */
static int sample_self;                             /* (the render thread alone: the one that says a frame's draws) */
void hos_ps5_frame_draws(int draws) {
    if (sample_self && sample_threads && !sample_threads[0].used) {
        sample_threads[0].th = pthread_self();
        snprintf(sample_threads[0].name, sizeof sample_threads[0].name, "mkw_vk_replay");
        __atomic_store_n(&sample_threads[0].used, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&sample_n, 1, __ATOMIC_RELEASE);
    }
    sample_draws = draws;
}
/* (Longshot Trinity v1.0.2) The last frame's draws, for the game's texture heap (game/oot_tex_compact.c): few on a loading screen */
int hos_ps5_last_draws(void) { return sample_draws; }

void hos_ps5_sample_register(void) {
    static _Thread_local int registered;   /* (once a thread: the renderer's own threads come by SetThreadPriority) */
    if (!sample_threads || sample_self || registered) return;
    registered = 1;
    const int i = __atomic_fetch_add(&sample_n, 1, __ATOMIC_ACQ_REL);
    if (i >= SAMPLE_THREADS) return;
    sample_threads[i].th = pthread_self();
    snprintf(sample_threads[i].name, sizeof sample_threads[i].name, "thread%d", i);
    __atomic_store_n(&sample_threads[i].used, 1, __ATOMIC_RELEASE);
}
void hos_ps5_sample_name(pthread_t thread, const char *name) {
    if (!sample_threads || sample_self) return;
    for (int i = 0; i < sample_n && i < SAMPLE_THREADS; i++)
        if (sample_threads[i].used && pthread_equal(sample_threads[i].th, thread)) {
            snprintf(sample_threads[i].name, sizeof sample_threads[i].name, "%s", name);
            for (char *c = sample_threads[i].name; *c; c++) if (*c == ' ') *c = '_';
        }
}
static void sample_handler(int sig, siginfo_t *si, void *uctx) {
    (void)sig, (void)si;
    if (!sample_on) return;
    const pthread_t me = pthread_self();
    const ucontext_t *uc = (const ucontext_t *)uctx;
    const uintptr_t base = hos_ps5_exe_base();
    uintptr_t at[SAMPLE_DEPTH];
    int n = 0;
    uintptr_t rip = (uintptr_t)uc->uc_mcontext.mc_rip - base;
    at[n++] = rip;
    const uintptr_t lo = (uintptr_t)uc->uc_mcontext.mc_rsp, hi = lo + (16u << 20);
    if (rip >= 0x7f0000000ull) at[n++] = *(const uintptr_t *)lo - base;   /* (a system-call wrapper's caller) */
    uintptr_t fp = (uintptr_t)uc->uc_mcontext.mc_rbp;
    while (n < SAMPLE_DEPTH && fp >= lo && fp < hi && !(fp & 7)) {
        at[n++] = ((const uintptr_t *)fp)[1] - base;
        const uintptr_t next = ((const uintptr_t *)fp)[0];
        if (next <= fp) break;
        fp = next;
    }
    uint64_t h = 1469598103934665603ull;
    for (int k = 0; k < n; k++) h = (h ^ at[k]) * 1099511628211ull;
    for (int i = 0; i < sample_n && i < SAMPLE_THREADS; i++) {
        SampleThread *t = &sample_threads[i];
        if (!t->used || !pthread_equal(t->th, me)) continue;
        uint32_t slot = (uint32_t)(h >> 40) & (SAMPLE_SLOTS - 1);
        for (int probe = 0; probe < 64; probe++, slot = (slot + 1) & (SAMPLE_SLOTS - 1)) {
            SampleChain *c = &t->chain[slot];
            if (c->count && c->hash != h) continue;
            if (!c->count) {
                c->hash = h, c->n = (uint8_t)n;
                for (int k = 0; k < n; k++) c->at[k] = at[k];
            }
            c->count++;
            return;
        }
        const uintptr_t caller = n > 1 ? at[1] : 0;
        slot = (uint32_t)((at[0] * 31 + caller) * 0x9E3779B97F4A7C15ull >> 40) & (SAMPLE_PAIRS - 1);
        for (int probe = 0; probe < 128; probe++, slot = (slot + 1) & (SAMPLE_PAIRS - 1)) {
            SamplePair *p = &t->pair[slot];
            if (p->count && (p->at[0] != at[0] || p->at[1] != caller)) continue;
            p->at[0] = at[0], p->at[1] = caller, p->count++;
            return;
        }
        t->other++;
        return;
    }
}
static void *sampler_main(void *arg) {
    const int start = (int)(intptr_t)arg >> 16, seconds = (int)(intptr_t)arg & 0xffff;
    sceKernelUsleep((unsigned)start * 1000000u);
    while (sample_busy_at && sample_draws < sample_busy_at) sceKernelUsleep(100000);
    sample_on = 1;
    fprintf(stderr, "[ps5] sampling %d threads for %d s%s\n", sample_n, seconds, sample_busy_at ? " of busy frames" : "");
    double left = seconds * 1000.0, last = now_ms();
    while (left > 0) {
        const int now_too = !sample_busy_at || sample_draws >= sample_busy_at;
        for (int i = 0; now_too && i < sample_n && i < SAMPLE_THREADS; i++)
            if (sample_threads[i].used) pthread_kill(sample_threads[i].th, SIGUSR1);
        sceKernelUsleep(sample_self ? (now_too ? 1000 : 50000) : 2000);
        const double t = now_ms();
        if (now_too) left -= t - last;
        last = t;
    }
    sample_on = 0;
    sceKernelUsleep(50000);
    FILE *f = fopen("/app0/ps5_samples.txt", "w");
    if (!f) return NULL;
    for (int i = 0; i < sample_n && i < SAMPLE_THREADS; i++) {
        SampleThread *t = &sample_threads[i];
        for (int k = 0; k < SAMPLE_SLOTS; k++) {
            const SampleChain *c = &t->chain[k];
            if (!c->count) continue;
            fprintf(f, "%u %s", c->count, t->name);
            for (int d = 0; d < c->n; d++) fprintf(f, " 0x%lx", (unsigned long)c->at[d]);
            fputc('\n', f);
        }
        for (int k = 0; k < SAMPLE_PAIRS; k++)
            if (t->pair[k].count) fprintf(f, "%u %s 0x%lx 0x%lx\n", t->pair[k].count, t->name, (unsigned long)t->pair[k].at[0], (unsigned long)t->pair[k].at[1]);
        if (t->other) fprintf(f, "%u %s other\n", t->other, t->name);
    }
    fclose(f);
    fprintf(stderr, "[ps5] samples written to /app0/ps5_samples.txt\n");
    return NULL;
}
void hos_ps5_sample_start(void) {
    const char *e = getenv("HOS_PS5_SAMPLE");
    int start = 0, seconds = 0, busy = 3500;
    if (!e) e = TRINITY_TEST_BUILD && TRINITY_TEST_SAMPLES ? "self,30,3700" : "";
    if (!strncmp(e, "busy,", 5) || !strncmp(e, "self,", 5)) {
        if (sscanf(e + 5, "%d,%d", &seconds, &busy) < 1 || seconds <= 0 || busy <= 0) return;
        sample_self = *e == 's';
        sample_busy_at = busy;
    } else if (sscanf(e, "%d,%d", &start, &seconds) != 2 || seconds <= 0) return;
    sample_threads = calloc(sample_self ? 1 : SAMPLE_THREADS, sizeof *sample_threads);
    if (!sample_threads) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = sample_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, NULL);
    pthread_t t;
    if (pthread_create(&t, NULL, sampler_main, (void *)(intptr_t)(start << 16 | (seconds & 0xffff))) == 0) pthread_detach(t);
}

/* The calling thread a few steps before the others of its kind (SetThreadPriority only lowers here): the renderer's helper, whose job's end the render thread
   waits for (gpu/vk/ahead.h). A lower number goes first. Its priority now, or -1: left as it was */
int scePthreadGetprio(pthread_t thread, int *priority) __attribute__((weak));
int scePthreadSetprio(pthread_t thread, int priority) __attribute__((weak));
int hos_ps5_raise_thread(int steps) {
    int was = 0;
    if (!scePthreadGetprio || !scePthreadSetprio || scePthreadGetprio(pthread_self(), &was) != 0) return -1;
    const int to = was - steps < 256 ? 256 : was - steps;
    return scePthreadSetprio(pthread_self(), to) == 0 ? to : -1;
}

/* ---- SRW locks (host/posix/windows.h): one word, zero when free. Bit 31 a writer holds it, bit 30 a thread sleeps on
   it, bits 0-29 the readers holding it. A thread that cannot take it spins a little, then sets the sleeper bit and waits
   on the word; a release that finds the bit clears it and wakes every sleeper, which try again. Readers do not come in
   while a sleeper is marked, so a waiting writer is not starved by a stream of readers. ---- */
#define SRW_W 0x80000000u
#define SRW_S 0x40000000u
#define SRW_R 0x3fffffffu
#define SRW_SPINS 100
static void srw_sleep(volatile uint32_t *w, uint32_t seen) {
    if (!(seen & SRW_S) && !__atomic_compare_exchange_n(w, &seen, seen | SRW_S, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    hos_ps5_futex(w, FUTEX_WAIT_PRIVATE, seen | SRW_S, NULL);
}
static void srw_wake(volatile uint32_t *w) {
    __atomic_fetch_and(w, ~SRW_S, __ATOMIC_RELAXED);
    hos_ps5_futex(w, FUTEX_WAKE_PRIVATE, 0x7fffffff, NULL);
}
int hos_srw_try_lock(SRWLOCK *l) {
    uint32_t s = __atomic_load_n(&l->w, __ATOMIC_RELAXED);
    while (!(s & (SRW_W | SRW_R)))
        if (__atomic_compare_exchange_n(&l->w, &s, s | SRW_W, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    return 0;
}
void hos_srw_lock(SRWLOCK *l) {
    for (int spin = 0;; spin++) {
        uint32_t s = __atomic_load_n(&l->w, __ATOMIC_RELAXED);
        if (!(s & (SRW_W | SRW_R))) {
            if (__atomic_compare_exchange_n(&l->w, &s, s | SRW_W, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
            continue;
        }
        if (spin < SRW_SPINS) __builtin_ia32_pause();
        else srw_sleep(&l->w, s);
    }
}
void hos_srw_unlock(SRWLOCK *l) {
    if (__atomic_fetch_and(&l->w, ~SRW_W, __ATOMIC_RELEASE) & SRW_S) srw_wake(&l->w);
}
int hos_srw_try_lock_shared(SRWLOCK *l) {
    uint32_t s = __atomic_load_n(&l->w, __ATOMIC_RELAXED);
    while (!(s & (SRW_W | SRW_S)))
        if (__atomic_compare_exchange_n(&l->w, &s, s + 1, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    return 0;
}
void hos_srw_lock_shared(SRWLOCK *l) {
    for (int spin = 0;; spin++) {
        uint32_t s = __atomic_load_n(&l->w, __ATOMIC_RELAXED);
        if (!(s & (SRW_W | SRW_S))) {
            if (__atomic_compare_exchange_n(&l->w, &s, s + 1, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
            continue;
        }
        if (spin < SRW_SPINS) __builtin_ia32_pause();
        else srw_sleep(&l->w, s);
    }
}
void hos_srw_unlock_shared(SRWLOCK *l) {
    const uint32_t s = __atomic_sub_fetch(&l->w, 1, __ATOMIC_RELEASE);
    if (!(s & SRW_R) && (s & SRW_S)) srw_wake(&l->w);
}
void hos_srw_release(SRWLOCK *l) {
    if (__atomic_load_n(&l->w, __ATOMIC_RELAXED) & SRW_W) hos_srw_unlock(l);
    else hos_srw_unlock_shared(l);
}

/* The title's free direct memory in all, whatever its pieces' sizes: every allocated range walked (~240 of them in play).
   (Longshot Trinity v0.8.91: but the runs the heap gave back and nobody took yet, where they lie in no whole piece the driver could
   take: the game's pages and the heap itself use them, a texture cannot, and the renderer plans its textures by this) */
static uint64_t direct_room_now(uint64_t *pieces) {
    struct { int64_t start, end; int type; } q;
    int sceKernelDirectMemoryQuery(int64_t offset, int flags, void *info, size_t size);
    const int64_t total = (int64_t)sceKernelGetDirectMemorySize();
    uint64_t held = 0, n = 0, small = 0;
    int64_t off = 0, last_end = 0;
#define GAP_SMALL(a, b) do { \
        const int64_t lo_ = ((a) + (int64_t)DRIVER_PIECE - 1) & ~(int64_t)(DRIVER_PIECE - 1), hi_ = (b) & ~(int64_t)(DRIVER_PIECE - 1); \
        small += (uint64_t)((b) - (a) - (hi_ > lo_ ? hi_ - lo_ : 0)); \
    } while (0)
    while (off < total && sceKernelDirectMemoryQuery(off, 1, &q, sizeof q) == 0 && q.end > q.start) {
        if (q.start > last_end) {
            n++;
            GAP_SMALL(last_end, q.start);
        }
        held += (uint64_t)(q.end - q.start), last_end = q.end, off = q.end;
    }
    if (last_end < total) {
        n++;
        GAP_SMALL(last_end, total);
    }
#undef GAP_SMALL
    if (pieces) *pieces = n;
    uint64_t runs = 0;
#ifdef PS5_HEAP_GIVE
    struct ps5_heap_given given;
    ps5_heap_given(&given);
    runs = given.piece_bytes < small ? given.piece_bytes : small;
#endif
    (void)small;
    return (uint64_t)total - held - runs;
}
/* The same for the renderer, which asks at every texture it makes (gpu/vk/vk_texture.cpp): counted at most every 50 ms.
   (Longshot Trinity v0.8.91: by a thread of its own while the renderer asks. The heap's runs given back made a count of ~240 ranges
   one of ~900, on the thread that records the frame. One older than 250 ms is counted where it is asked for, as before) */
static int64_t room_at, room_asked;
static uint64_t room_seen;
static int64_t room_clock(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}
static uint64_t room_count(void) {
    const uint64_t room = direct_room_now(NULL);
    __atomic_store_n(&room_seen, room, __ATOMIC_RELAXED);
    __atomic_store_n(&room_at, room_clock(), __ATOMIC_RELAXED);
    return room;
}
static void *room_count_loop(void *unused) {
    (void)unused;
    for (;;) {
        sceKernelUsleep(50000);
        if (room_clock() - __atomic_load_n(&room_asked, __ATOMIC_RELAXED) < 100000000LL) room_count();
    }
    return NULL;
}
uint64_t hos_ps5_direct_room(void) {
    static int started;
    const int64_t now = room_clock();
    __atomic_store_n(&room_asked, now, __ATOMIC_RELAXED);
    if (!__atomic_exchange_n(&started, 1, __ATOMIC_RELAXED)) {
        pthread_t t;
        if (pthread_create(&t, NULL, room_count_loop, NULL) == 0) pthread_detach(t);
    }
    const int64_t was = __atomic_load_n(&room_at, __ATOMIC_RELAXED);
    if (!was || now - was > 250000000LL) return room_count();
    return __atomic_load_n(&room_seen, __ATOMIC_RELAXED);
}
/* counted now: before an image that may bring the title near its floor (gpu/vk/room_ahead.h) */
uint64_t hos_ps5_direct_room_fresh(void) { return room_count(); }

/* ---- (Longshot Trinity v1.0.5) a first touch of the game's memory (mkw_glue.c commit_on_touch): touch_ahead.h ----
   1: backed, the access is tried again. 0: not ours, or no memory: the caller goes on as before. One unit a touch with under 1.25 GB free, by the renderer's last count of it (none yet, as
   the game starts: the whole step), or with HOS_PS5_TOUCH_AHEAD=0. *mb, *steps, *ms: every 64 MB that touches took within five seconds, for a line; 0 else */
static uint8_t touch_steps[GUEST_UNITS];
int hos_ps5_touch(uintptr_t addr, unsigned *mb, unsigned *steps, unsigned *ms) {
    static int most = -1;
    static uint64_t run_units, run_steps;
    static double run_from, run_last;
    *mb = *steps = *ms = 0;
    if (!window_reserved || !in_window(addr, addr + 1)) return 0;
    window_enter();
    if (most < 0 && getenv("HOS_PS5_TOUCH_AHEAD")) most = !strcmp(getenv("HOS_PS5_TOUCH_AHEAD"), "0") ? 1 : TOUCH_MOST;
    const uint64_t u = (addr - HOS_PS5_GUEST_LO) / UNIT, seen = __atomic_load_n(&room_at, __ATOMIC_RELAXED) ? __atomic_load_n(&room_seen, __ATOMIC_RELAXED) : UINT64_MAX;
    int ok = 1;
    if (unit_state[u] != U_COMMITTED) {   /* (or another thread touched it just before) */
        const uint32_t n = touch_ahead(unit_state, touch_steps, u, GUEST_UNITS, seen < (1280ull << 20) ? 1 : most < 0 ? TOUCH_MOST : (uint32_t)most);
        const uintptr_t at = HOS_PS5_GUEST_LO + u * UNIT;
        ok = commit_units_wait(at, at + n * UNIT);
        const double now = now_ms();
        if (now - run_last > 1000 || now - run_from > 5000) run_from = now, run_units = run_steps = 0;
        run_last = now, run_units += n, run_steps++;
        if (run_units * UNIT >= (64ull << 20)) {
            *mb = (unsigned)(run_units * UNIT >> 20), *steps = (unsigned)run_steps, *ms = (unsigned)(now - run_from);
            run_from = now, run_units = run_steps = 0;
        }
    }
    pthread_mutex_unlock(&window_lock);
    return ok;
}

/* ---- (Longshot Oberon's KU1 and KEPT_PRESSURE, 2026-12-07) the decommitted units' memory, kept, given back under pressure ----
   hos_ps5_decommit and the reclaim keep each unit's direct memory in free_units for the game's next commits, and never gave any
   back: 200-230 MiB of it sat there in long runs (the klog's "the guest window keeps N MiB of decommitted units") while the
   driver and the heap went short, out of their reach. Kept now up to 256 MiB while 1 GiB or more is free, 64 MiB under it and
   32 MiB under 512 MiB (HOS_PS5_KEPT_MB=<MB> sets the most, 32 at least); the rest goes back to the system in whole aligned
   pieces of 4 MiB, and under 1 GiB of 2 MiB and under 768 MiB of 1 MiB too, so the driver finds them as pieces of a size it can
   use (Oberon's klog_12: given back in 512 KiB runs, 2.4 GB free in 2,061 pieces and a heap segment still found no room).
   The game takes new units from the system again past it, one mapping each. HOS_PS5_KEPT_TRIM=0: kept as before */
int sceKernelReleaseDirectMemory(int64_t start, size_t len);
static uint64_t kept_given;   /* (units given back so far: the floor's lines say it) */
static int cmp_i64(const void *a, const void *b) {
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}
static uint64_t kept_cap_for(uint64_t room) {
    static uint64_t most;
    if (!most) {
        const char *e = getenv("HOS_PS5_KEPT_MB");
        const long mb = e && *e ? atol(e) : 256;
        most = (uint64_t)(mb < 32 ? 32 : mb) << 20;
    }
    const uint64_t under_1g = most < (64ull << 20) ? most : (64ull << 20), under_512 = 32ull << 20;
    return room < (512ull << 20) ? under_512 : room < (1ull << 30) ? under_1g : most;
}
/* One pass over free_units (window_lock held): sorted lowest first, as commit_units takes runs off the top; of each run of
   adjacent units, the pieces of chunk_units aligned to their own size given back while more than cap is kept */
static void kept_trim_pass(uint64_t cap, uint64_t chunk_units) {
    if ((uint64_t)free_count * UNIT <= cap) return;
    qsort(free_units, free_count, sizeof *free_units, cmp_i64);
    const int64_t size = (int64_t)(chunk_units * UNIT);
    size_t out = 0;
    for (size_t i = 0; i < free_count;) {
        size_t k = 1;
        while (i + k < free_count && free_units[i + k] == free_units[i] + (int64_t)(k * UNIT)) k++;
        for (size_t j = 0; j < k;) {
            const int64_t at = free_units[i + j];
            const int over = (uint64_t)(free_count - (i + j) + out) * UNIT > cap;
            if (over && at % size == 0 && j + chunk_units <= k && sceKernelReleaseDirectMemory(at, (size_t)size) == 0) {
                kept_given += chunk_units, j += chunk_units;
                continue;
            }
            free_units[out++] = at, j++;
        }
        i += k;
    }
    free_count = out;
}
#ifdef PS5_HEAP_PIECE_GIVE
/* (Longshot Trinity v2.0.0) What no pass above can give back, for the heap. After many warps the kept units lie in short runs: in twenty minutes through 16 places (December 28,
   2026) 450 to 530 MiB of them were kept under a cap of 64 MiB, while the heap took 650 MiB more of the system's memory and the last arrival was short of 500. The driver has no use for a run
   under 2 MiB, but the heap makes its segments of such runs already, its own given back (ps5_heap_piece). So as many of the short runs as HOS_PS5_KEPT_PIECES_MB (96; 0: none) says are
   listed there, and more as it takes them; the game's own commits take of that list too when nothing is kept. No more than that at once: each run is one more range for
   direct_room_now to walk, and what stays here can still grow into a run for the driver.
   window_lock held, free_units sorted (kept_trim_pass): the longest runs first, KEPT_PIECES_MOST a time. The units given */
enum { KEPT_PIECES_MOST = 256 };
static uint64_t kept_to_pieces(uint64_t cap, uint64_t listed, uint64_t most) {
    uint64_t given = 0;
    int calls = 0;
    for (size_t least = 16; least; least /= 4) {
        size_t out = 0;
        for (size_t i = 0; i < free_count;) {
            size_t k = 1;
            while (i + k < free_count && free_units[i + k] == free_units[i] + (int64_t)(k * UNIT)) k++;
            const uint64_t kept = (uint64_t)(free_count - i + out) * UNIT, there = listed + given * UNIT;
            size_t m = 0;
            if (k >= least && calls < KEPT_PIECES_MOST && kept >= cap + UNIT && most >= there + UNIT) {
                const uint64_t a = (kept - cap) / UNIT, b = (most - there) / UNIT;
                m = k < a ? k : (size_t)a, m = m < b ? m : (size_t)b;
                if (ps5_heap_piece_give(free_units[i], m * UNIT)) calls++, given += m;
                else m = 0, calls = KEPT_PIECES_MOST;   /* (the list is full) */
            }
            for (size_t j = m; j < k; j++) free_units[out++] = free_units[i + j];
            i += k;
        }
        free_count = out;
    }
    return given;
}
#endif
/* What is kept past the cap for room, given back; the MiB given back now */
static uint64_t kept_trim(uint64_t room) {
    static int off = -1;
    if (off < 0) {
        const char *e = getenv("HOS_PS5_KEPT_TRIM");
        off = e && e[0] == '0';
        if (off) fprintf(stderr, "[ps5] kept units: all kept (HOS_PS5_KEPT_TRIM=0)\n");
    }
    if (off || !window_reserved) return 0;
    const uint64_t cap = kept_cap_for(room);
    pthread_mutex_lock(&window_lock);
    const uint64_t before = kept_given;
    if ((uint64_t)free_count * UNIT > cap) {
        kept_trim_pass(cap, 64);   /* (4 MiB) */
        if ((uint64_t)free_count * UNIT > cap && room < (1ull << 30)) kept_trim_pass(cap, 32);
        if ((uint64_t)free_count * UNIT > cap && room < (768ull << 20)) kept_trim_pass(cap, 16);
    }
    const uint64_t now = kept_given - before;
#ifdef PS5_HEAP_PIECE_GIVE
    static uint64_t pieces_mb = UINT64_MAX, pieces_all, pieces_said;
    if (pieces_mb == UINT64_MAX) {
        const char *e = getenv("HOS_PS5_KEPT_PIECES_MB");
        pieces_mb = e && *e ? strtoull(e, NULL, 10) : 96;
    }
    if (pieces_mb && (uint64_t)free_count * UNIT > cap) {
        struct ps5_heap_given g;
        ps5_heap_given(&g);
        pieces_all += kept_to_pieces(cap, g.piece_bytes, pieces_mb << 20);
    }
#endif
    const uint64_t kept = (uint64_t)free_count * UNIT;
    pthread_mutex_unlock(&window_lock);
#ifdef PS5_HEAP_PIECE_GIVE
    if (pieces_all * UNIT >= pieces_said + (32ull << 20)) {   /* (each 32 MiB) */
        pieces_said = pieces_all * UNIT;
        fprintf(stderr, "[ps5] kept units: %llu MiB of short runs given to the heap's list so far (HOS_PS5_KEPT_PIECES_MB=%llu at once; %llu MiB still kept, %llu MiB free)\n",
                (unsigned long long)(pieces_said >> 20), (unsigned long long)pieces_mb, (unsigned long long)(kept >> 20), (unsigned long long)(room >> 20));
    }
#endif
    if (now)
        fprintf(stderr, "[ps5] kept units: %llu MiB given back to the system (%llu MiB free before; %llu MiB still kept, %llu at most "
                        "now; %llu MiB in all)\n", (unsigned long long)(now * UNIT >> 20), (unsigned long long)(room >> 20),
                (unsigned long long)(kept >> 20), (unsigned long long)(cap >> 20), (unsigned long long)(kept_given * UNIT >> 20));
    return now * UNIT >> 20;
}

/* ---- the memory floor: the title closes itself before the console runs out of direct memory ----
   A title that takes the last of its direct memory does not always just crash: on a base PS5 (12 GiB for the title) entering
   Castle Town took the whole console down twice (firmware 12.60, issue #4, measured by morpheus302). So a thread watches what is
   free in all and, below HOS_PS5_MEM_FLOOR_MB (192 MiB; 0 turns the watch off), says why on the console and in klog and asks
   the shell to close the title, the way a player's quit does. It does not make room: it only keeps the console up. Read every
   250 ms, every 25 ms once less than 1 GiB is left (a burst of render targets takes a gigabyte in a few frames there). */
struct ps5_notification { uint8_t reserved[45]; char message[3075]; };   /* (what the shell's notification request takes) */
int sceKernelSendNotificationRequest(int device, struct ps5_notification *request, size_t size, int blocking);
static void notify_player(const char *text) {   /* (a notification on the console's screen, which outlives the title) */
    static struct ps5_notification note;
    snprintf(note.message, sizeof note.message, "%s", text);
    const int r = sceKernelSendNotificationRequest(0, &note, sizeof note, 0);
    fprintf(stderr, "[ps5] on the screen: %s%s", text, r ? "" : "\n");
    if (r) fprintf(stderr, " (not shown: %#x)\n", (unsigned)r);
}
void hos_ps5_notify(const char *text) { notify_player(text); }   /* (host/ps5/migrate_id.c) */
static uint64_t floor_bytes(void) {
    const char *e = getenv("HOS_PS5_MEM_FLOOR_MB");
    return (e && *e ? strtoull(e, NULL, 10) : 192) << 20;
}
/* (Longshot Trinity v0.8.60) The floor met: before the title closes, the renderer lets go of the textures the last 60 presents
   did not use (gpu/vk/vk_texture.cpp rx_vk_memory_short: the area release, at once) and the kept units go back, and the title
   waits up to HOS_PS5_FLOOR_RESCUE_MS (1500; 0: closes at once, as before) for free memory to come back over the floor and 32
   MiB. A warp's load takes ~250 MiB a second, and the area behind it was still held until 120 presents into the new one: the
   Lake Hylia warp met the floor at 190 MiB with the driver's buffers at 3.8 GB. Under HOS_PS5_FLOOR_HARD_MB (128, never over the
   floor) it closes at once, so the console keeps that much whatever happens. 1: back over the floor (room and pieces read
   again), 0: close */
static int floor_rescue(uint64_t floor, uint64_t *room, uint64_t *pieces) {
    extern void rx_vk_memory_short(void) __attribute__((weak));
    const char *w = getenv("HOS_PS5_FLOOR_RESCUE_MS"), *h = getenv("HOS_PS5_FLOOR_HARD_MB");
    const long wait_ms = w && *w ? strtol(w, NULL, 10) : 1500;
    uint64_t hard = (h && *h ? strtoull(h, NULL, 10) : 128) << 20;
    if (hard > floor) hard = floor;
    if (wait_ms <= 0 || *room < hard) return 0;
    if (rx_vk_memory_short) rx_vk_memory_short();
    const uint64_t was = *room;
    for (long t = 0; t < wait_ms; t += 25) {
        sceKernelUsleep(25000);
        *room = direct_room_now(pieces);
        if (kept_trim(*room)) *room = direct_room_now(pieces);
        if (*room < hard) {
            fprintf(stderr, "[ps5] memory floor: %llu MiB free, under the hard line of %llu MiB while textures were let go\n",
                    (unsigned long long)(*room >> 20), (unsigned long long)(hard >> 20));
            return 0;
        }
        if (*room >= floor + (32ull << 20)) {
            fprintf(stderr, "[ps5] memory floor: %llu MiB free again after %ld ms (was %llu): textures let go, the title goes on "
                    "(HOS_PS5_FLOOR_RESCUE_MS)\n", (unsigned long long)(*room >> 20), t + 25, (unsigned long long)(was >> 20));
            return 1;
        }
    }
    fprintf(stderr, "[ps5] memory floor: still %llu MiB free after %ld ms of letting textures go\n", (unsigned long long)(*room >> 20),
            wait_ms);
    return 0;
}
static void *memory_floor_watch(void *unused) {
    (void)unused;
    const uint64_t floor = floor_bytes();
    uint64_t low = UINT64_MAX;   /* (the least seen, logged as it goes down past each 256 MiB under 1 GiB) */
    double trimmed_at = 0;
    for (;;) {
        uint64_t pieces = 0;
        uint64_t room = direct_room_now(&pieces);
        /* (KEPT_PRESSURE: the kept units past their cap given back, at most once a second, and at once before the floor is
           met: what they give back may be what keeps the title up) */
        if (room < floor || now_ms() - trimmed_at >= 1000) {
            trimmed_at = now_ms();
            if (kept_trim(room)) room = direct_room_now(&pieces);
        }
        if (room < (1ull << 30) && room >> 28 < low >> 28)
            fprintf(stderr, "[ps5] memory floor: %llu MiB of direct memory free in %llu pieces (the title closes under %llu)\n",
                    (unsigned long long)(room >> 20), (unsigned long long)pieces, (unsigned long long)(floor >> 20));
        if (room < low) low = room;
        if (room < floor && floor_rescue(floor, &room, &pieces)) continue;
        if (room < floor) {
            int64_t at = 0;
            size_t largest = 0;
            sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &at, &largest);
            struct ps5_heap_stats heap = {0};
            ps5_heap_stats(&heap);
            extern uint64_t radv_ps5_allocated_bytes;
            fprintf(stderr, "[ps5] memory floor: %llu MiB free (largest piece %llu MiB, %llu pieces) is under the floor of %llu MiB: "
                    "closing the title before the console runs out (direct memory %llu MiB: guest pages %llu MiB, heap %llu MiB, "
                    "the driver's buffers %llu MiB)\n",
                    (unsigned long long)(room >> 20), (unsigned long long)(largest >> 20), (unsigned long long)pieces,
                    (unsigned long long)(floor >> 20), (unsigned long long)(sceKernelGetDirectMemorySize() >> 20),
                    (unsigned long long)(committed_bytes >> 20), (unsigned long long)(heap.mapped_bytes >> 20),
                    (unsigned long long)(__atomic_load_n(&radv_ps5_allocated_bytes, __ATOMIC_RELAXED) >> 20));
            /* (JorgeHSantana, PS5_Longshot #127: straight to klog too, which the exit does not outrun) */
            hos_ps5_klog_now("[ps5] memory floor: %llu MiB of direct memory free (largest piece %llu MiB, %llu pieces), under the "
                             "floor of %llu MiB: the title closes itself", (unsigned long long)(room >> 20),
                             (unsigned long long)(largest >> 20), (unsigned long long)pieces, (unsigned long long)(floor >> 20));
            hos_ps5_trace("memory floor: %llu MiB of direct memory free (largest piece %llu MiB, %llu pieces), under the floor "
                          "of %llu MiB: the title closes itself (guest pages %llu MiB, heap %llu MiB, the driver's buffers %llu MiB)",
                          (unsigned long long)(room >> 20), (unsigned long long)(largest >> 20), (unsigned long long)pieces,
                          (unsigned long long)(floor >> 20), (unsigned long long)(committed_bytes >> 20),
                          (unsigned long long)(heap.mapped_bytes >> 20),
                          (unsigned long long)(__atomic_load_n(&radv_ps5_allocated_bytes, __ATOMIC_RELAXED) >> 20));
            {   /* (what the first start's pipeline build has under way, if it is building: gpu/vk/vk_draw.cpp) */
                extern void rx_vk_inflight(char *out, size_t n) __attribute__((weak));
                char inflight[1024];
                if (rx_vk_inflight) {
                    rx_vk_inflight(inflight, sizeof inflight);
                    if (inflight[0]) fprintf(stderr, "[ps5] memory floor: pipelines being built:%s\n", inflight);
                }
            }
            {   /* (the start-up's shader preparation under way, gpu/vk/vk_main.cpp: no setting of the player's to blame, and the
                   next start goes on from what was kept) */
                extern int rx_vk_preparing(void) __attribute__((weak));
                if (rx_vk_preparing && rx_vk_preparing())
                    notify_player("Longshot ran out of memory while preparing the game's graphics and was closed to keep the "
                                  "console safe. Start it again: it goes on from where it stopped.");
                else
                    notify_player("Longshot ran out of memory and was closed to keep the console safe. Lower the resolution or "
                                  "turn off frame generation in the menu, then load your last save.");
            }
            hos_ps5_exit(3);
        }
        sceKernelUsleep(room < (1ull << 30) ? 25000 : 250000);
    }
    return NULL;
}
/* (host/hos_main.c: after longshot_env.txt is read, which may set the floor) */
static void hos_ps5_reclaim_start(void);
/* (JorgeHSantana, PS5_Longshot #127) The process is about to end on a fatal error: the reason and what memory is left go
   straight to klog and to the trace file, then standard error's pipe and klog's queue are given time (the driver's own line
   about a refused submission is written there, and the exit outran it: a session of his ended on VK_ERROR_DEVICE_LOST with
   neither line in the log) */
void hos_ps5_fatal_note(const char *why) {
    int64_t at = 0;
    size_t largest = 0;
    sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &at, &largest);
    uint64_t pieces = 0;
    const uint64_t room = direct_room_now(&pieces), total = sceKernelGetDirectMemorySize();
    struct ps5_heap_stats heap = {0};
    ps5_heap_stats(&heap);
    extern uint64_t radv_ps5_allocated_bytes;
    if (!why) why = "(no reason given)";
    hos_ps5_klog_now("[ps5] fatal: %s", why);
    hos_ps5_klog_now("[ps5] fatal: direct memory %llu MiB taken, %llu free in %llu pieces, the largest %llu MiB; the driver's "
                     "buffers %llu MiB; heap %llu MiB", (unsigned long long)((total - room) >> 20),
                     (unsigned long long)(room >> 20), (unsigned long long)pieces, (unsigned long long)(largest >> 20),
                     (unsigned long long)(__atomic_load_n(&radv_ps5_allocated_bytes, __ATOMIC_RELAXED) >> 20),
                     (unsigned long long)(heap.mapped_bytes >> 20));
    hos_ps5_trace("fatal: %s (%llu MiB of direct memory free in %llu pieces, the largest %llu MiB)", why,
                  (unsigned long long)(room >> 20), (unsigned long long)pieces, (unsigned long long)(largest >> 20));
    fflush(stderr);
    hos_ps5_klog_drain(400);
}

/* (v2.0.0, gpu/vk/vk_heap_who.cpp) The heap as the console's memory has it: mapped, what of that is free in blocks of 64 KiB and up, and how much of those is given back meanwhile. Never
   ps5_heap_stats, which walks every block with its arena locked: 45 to 60 ms of every thread that allocates, every 10 s of the first test build */
void hos_ps5_heap_now(uint64_t *mapped, uint64_t *holes, uint64_t *given) {
    *mapped = *holes = *given = 0;
#ifdef PS5_HEAP_HOLES
    struct ps5_heap_holes h = {0};
    ps5_heap_holes(&h);
    *holes = h.bytes;
#endif
#ifdef PS5_HEAP_GIVE
    struct ps5_heap_given g = {0};
    ps5_heap_given(&g);
    *given = g.out_bytes, *mapped = g.mapped_bytes;
#endif
}

void hos_ps5_memory_floor_start(void) {
    hos_ps5_reclaim_start();   /* (v38: the zero units' reclaim, before the floor's switch: on with the floor off too) */
    hos_ps5_trace_start();   /* (its own switch, HOS_PS5_TRACE; before the floor's: the trace is there with the floor off too) */
    if (!floor_bytes()) {
        fprintf(stderr, "[ps5] memory floor: off (HOS_PS5_MEM_FLOOR_MB=0)\n");
        return;
    }
    fprintf(stderr, "[ps5] memory floor: the title closes itself under %llu MiB of free direct memory\n",
            (unsigned long long)(floor_bytes() >> 20));
    pthread_t t;
    if (pthread_create(&t, NULL, memory_floor_watch, NULL) == 0) pthread_detach(t);
}

/* HOS_PS5_ZERO_SCAN=1: how much of the game's backed memory holds nothing but zeros, by 64 KiB unit (pages it never wrote, or
   cleared: what a first-touch commit would not have backed). Read 64 MiB at a time under the window's lock, so no unit goes
   away under the read; units the game has made unreadable are left out */
static uint64_t zero_units_now(uint64_t *ahead) {
    uint64_t zero = 0;
    *ahead = 0;
    for (uint64_t u = 0; u < GUEST_UNITS; u += 1024) {
        pthread_mutex_lock(&window_lock);
        for (uint64_t k = u; k < u + 1024 && k < GUEST_UNITS; k++) {
            if (unit_state[k] != U_COMMITTED) continue;
            void *at = (void *)(HOS_PS5_GUEST_LO + k * UNIT), *start = NULL, *end = NULL;
            uint32_t prot = 0;
            if (sceKernelQueryMemoryProtection(at, &start, &end, &prot) != 0 || !(prot & PS5_KERNEL_PROT_CPU_READ) ||
                (uintptr_t)end < (uintptr_t)at + UNIT)
                continue;
            const uint64_t *p = at;
            size_t i = 0;
            while (i < UNIT / 8 && !p[i]) i++;
            zero += i == UNIT / 8;
            if (i == UNIT / 8 && unit_ahead && unit_ahead[k]) (*ahead)++;
        }
        pthread_mutex_unlock(&window_lock);
    }
    *ahead *= UNIT;
    return zero * UNIT;
}

/* ---- (v38) zero units given back while the game runs ----------------------------------------------------------
   The game frees memory inside its own heap and never unmaps it, so the units it once touched stay backed: a long run from
   Hyrule Field into Kokiri Forest backed 6.5 GB, 1.5 GB of it nothing but zeros (HOS_PS5_ZERO_SCAN), and the title closed at
   the memory floor. Every HOS_PS5_RECLAIM_SECS (10) the window is read; a unit all zeros on two passes in a row, not pinned for
   the GPU or a file (commit_pinned), is made read-only, read again, and given back if still all zeros: unmapped and reserved
   again, its memory kept for the next commits, as hos_ps5_decommit does. A write that meets one meanwhile waits in the signal
   handler (hos_ps5_reclaim_fault) and is tried again, on the unit as it was or backed afresh (zeros either way).
   HOS_PS5_RECLAIM=0: off */
static int unit_all_zero(uint64_t k) {
    const uint64_t *p = (const uint64_t *)(HOS_PS5_GUEST_LO + k * UNIT);
    for (size_t i = 0; i < UNIT / 8; i++)
        if (p[i]) return 0;
    return 1;
}
enum { RECLAIM_RUN = 64 };   /* (units under one hold of the lock: 4 MiB; 16 MiB until v1.4.1, up to 10 ms where all of them went back) */
/* (between two holds) while a thread waits in window_enter, 10 ms at most: the reclaim has all the time there is */
static void window_stand_back(void) {
    for (int k = 0; k < 500 && __atomic_load_n(&window_wanted, __ATOMIC_SEQ_CST); k++) sceKernelUsleep(20);
}
/* window_lock held: [u0, u0 + n) committed, unpinned, all zeros on two passes, mapped with prot */
static uint64_t reclaim_run(uint64_t u0, uint64_t n, uint32_t prot) {
    if (free_count + n > free_cap) {
        size_t cap = free_cap ? free_cap * 2 : 65536;
        while (cap < free_count + n) cap *= 2;
        int64_t *grown = realloc(free_units, cap * sizeof *grown);
        if (!grown) return 0;
        free_units = grown, free_cap = cap;
    }
    const uintptr_t lo = HOS_PS5_GUEST_LO + u0 * UNIT;
    __atomic_store_n(&reclaim_hi, lo + n * UNIT, __ATOMIC_SEQ_CST);
    __atomic_store_n(&reclaim_lo, lo, __ATOMIC_SEQ_CST);
    uint64_t given = 0;
    if (sceKernelMprotect((void *)lo, n * UNIT, PS5_KERNEL_PROT_CPU_READ) == 0) {
        uint8_t zero[RECLAIM_RUN];
        for (uint64_t k = 0; k < n; k++) zero[k] = (uint8_t)unit_all_zero(u0 + k);   /* (read again: no write gets in now) */
        for (uint64_t k = 0; k < n;) {
            uint64_t e = k + 1;
            while (e < n && zero[e] == zero[k]) e++;
            void *at = (void *)(lo + k * UNIT), *place = at;
            const uint64_t bytes = (e - k) * UNIT;
            if (!zero[k]) {   /* (written since the last pass: as it was) */
                sceKernelMprotect(at, bytes, (int)prot | GPU_RW);   /* (hos_ps5_gpu_reaches counts on it, whatever the query says) */
                for (uint64_t j = k; j < e; j++) unit_zero_seen[u0 + j] = 0;
                k = e;
                continue;
            }
            for (uint64_t j = k; j < e; j++) __atomic_store_n(&unit_state[u0 + j], U_RESERVED, __ATOMIC_RELEASE);
            if (sceKernelMunmap(at, bytes) != 0 ||
                sceKernelReserveVirtualRange(&place, bytes, PS5_KERNEL_MAP_FIXED, UNIT) != 0 || place != at) {
                hos_ps5_klog_now("[ps5] guest reclaim: %#llx+%#llx could not be reserved again", (unsigned long long)(uintptr_t)at,
                                 (unsigned long long)bytes);
                k = e;
                continue;
            }
            for (uint64_t j = k; j < e; j++) free_units[free_count++] = unit_phys[u0 + j], unit_zero_seen[u0 + j] = 0;
            committed_bytes -= bytes;
            given += bytes;
            k = e;
        }
    }
    __atomic_store_n(&reclaim_lo, UINTPTR_MAX, __ATOMIC_SEQ_CST);
    __atomic_store_n(&reclaim_hi, 0, __ATOMIC_SEQ_CST);
    return given;
}
static int reclaim_on;
/* (win32_posix.c's signal handler, a protection fault in the window) 1: tried again. A write that met a run being given back
   waits for it; the unit then is as it was (writable) or reserved, backed afresh here (all zeros it was, all zeros it is) */
int hos_ps5_reclaim_fault(uintptr_t addr) {
    if (!reclaim_on || !window_reserved || !in_window(addr, addr + 1)) return 0;
    int waited = 0;
    while (addr >= __atomic_load_n(&reclaim_lo, __ATOMIC_SEQ_CST) && addr < __atomic_load_n(&reclaim_hi, __ATOMIC_SEQ_CST))
        waited = 1, sceKernelUsleep(20);
    const uintptr_t at = addr & ~(uintptr_t)(UNIT - 1);
    if (!hos_ps5_unit_backed(addr)) {   /* (given back between the fault and here) */
        window_enter();
        const int ok = commit_units_wait(at, at + UNIT);
        pthread_mutex_unlock(&window_lock);
        return ok;
    }
    void *start = NULL, *end = NULL;
    uint32_t prot = 0;
    if (sceKernelQueryMemoryProtection((void *)at, &start, &end, &prot) != 0) return 0;
    if ((prot & (PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE)) != (PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE))
        return 0;   /* (read-only for another reason: a watch's, its own handler's) */
    static __thread uintptr_t last;
    static __thread unsigned tries;
    if (last == at && !waited) {
        if (++tries > 64) return 0;   /* (writable and faulting still: not ours) */
    } else last = at, tries = 0;
    return 1;   /* (the run ended between the fault and the look: writable again) */
}
static void *reclaim_main(void *unused) {
    (void)unused;
    const char *e = getenv("HOS_PS5_RECLAIM_SECS");
    const int secs = e && atoi(e) >= 2 ? atoi(e) : 10;
    uint64_t all = 0, passes = 0;
    for (;;) {
        sceKernelUsleep((unsigned)secs * 1000000u);
        if (!window_reserved) continue;
        const double t0 = now_ms();
        uint64_t given = 0, zero = 0, pinned = 0, filed = 0;
        for (uint64_t u = 0; u < GUEST_UNITS; u += RECLAIM_RUN) {
            pthread_mutex_lock(&window_lock);
            const uint32_t now = secs_now();
            uintptr_t prot_end = 0;
            uint32_t prot = 0;
            uint64_t run0 = 0, runn = 0;
            uint32_t run_prot = 0;
            for (uint64_t k = u; k < u + RECLAIM_RUN && k < GUEST_UNITS; k++) {
                int take = 0;
                if (unit_state[k] == U_COMMITTED) {
                    const uintptr_t at = HOS_PS5_GUEST_LO + k * UNIT;
                    if (at >= prot_end) {
                        void *start = NULL, *end = NULL;
                        if (sceKernelQueryMemoryProtection((void *)at, &start, &end, &prot) != 0) prot = 0, end = (void *)(at + UNIT);
                        prot_end = (uintptr_t)end;
                    }
                    if ((prot & PS5_KERNEL_PROT_CPU_READ) && prot_end >= at + UNIT && unit_all_zero(k)) {
                        zero += UNIT;
                        if (unit_gpu_refs[k]) pinned += UNIT, unit_zero_seen[k] = 0;
                        else if (unit_pin[k] > now) filed += UNIT, unit_zero_seen[k] = 0;
                        else {
                            if (unit_zero_seen[k] < 2) unit_zero_seen[k]++;
                            take = unit_zero_seen[k] >= 2 && (prot & PS5_KERNEL_PROT_CPU_WRITE);
                        }
                    } else unit_zero_seen[k] = 0;
                }
                if (take && runn && k == run0 + runn && prot == run_prot) { runn++; continue; }
                if (runn) given += reclaim_run(run0, runn, run_prot), runn = 0;
                if (take) run0 = k, runn = 1, run_prot = prot;
            }
            if (runn) given += reclaim_run(run0, runn, run_prot);
            pthread_mutex_unlock(&window_lock);
            window_stand_back();
        }
        all += given;
        passes++;
        if (given >= (16ULL << 20) || passes % 6 == 1)
            fprintf(stderr, "[ps5] guest reclaim: %llu MiB of zero units given back in %.0f ms (%llu MiB in all); %llu MiB all zeros "
                    "now, %llu MiB of it in the renderer's live pools, %llu MiB in a file's buffer; the window keeps %llu MiB for the next "
                    "commits\n",
                    (unsigned long long)(given >> 20), now_ms() - t0, (unsigned long long)(all >> 20),
                    (unsigned long long)((zero - given) >> 20), (unsigned long long)(pinned >> 20), (unsigned long long)(filed >> 20),
                    (unsigned long long)((uint64_t)free_count * UNIT >> 20));
    }
    return NULL;
}
static void hos_ps5_reclaim_start(void) {
    const char *e = getenv("HOS_PS5_RECLAIM");
    if (e && !strcmp(e, "0")) {
        fprintf(stderr, "[ps5] guest reclaim: off (HOS_PS5_RECLAIM=0)\n");
        return;
    }
    fprintf(stderr, "[ps5] guest reclaim: on, every %s s\n", getenv("HOS_PS5_RECLAIM_SECS") ? getenv("HOS_PS5_RECLAIM_SECS") : "10");
    reclaim_on = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, reclaim_main, NULL) == 0) pthread_detach(t);
}

/* ---- HOS_PS5_CPU=1: the whole process's CPU use every 5 s (every thread, the ones the sampler cannot see too) ----
   (Longshot Trinity v1.3.2) What the heap has in use needs every block of it walked, each arena's lock held for its part (13 to 153 ms for
   1.3 GiB on a PC, by the size of the blocks), every thread that allocates waiting: a frame of 40 to 60 ms each time, in
   every run with this line on (v1.3.1: 144 of 220 long frames on its 5.045 s beat). HOS_PS5_CPU=2: with it */
#include <sys/resource.h>
static int cpu_meter_heap;   /* (HOS_PS5_CPU=2) */
static void *cpu_meter(void *unused) {
    (void)unused;
    if (getenv("HOS_PS5_ZERO_SCAN")) {
        uint8_t *marks = calloc(GUEST_UNITS, 1);
        pthread_mutex_lock(&window_lock);
        unit_ahead = marks;
        pthread_mutex_unlock(&window_lock);
    }
    struct rusage before;
    getrusage(RUSAGE_SELF, &before);
    double t0 = now_ms();
    for (;;) {
        sceKernelUsleep(5000000);
        struct rusage now;
        getrusage(RUSAGE_SELF, &now);
        const double t = now_ms();
        const double user = (now.ru_utime.tv_sec - before.ru_utime.tv_sec) * 1e3 + (now.ru_utime.tv_usec - before.ru_utime.tv_usec) / 1e3;
        const double sys = (now.ru_stime.tv_sec - before.ru_stime.tv_sec) * 1e3 + (now.ru_stime.tv_usec - before.ru_stime.tv_usec) / 1e3;
        int64_t at = 0;
        size_t largest = 0;
        sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &at, &largest);
        struct ps5_heap_stats heap = {0};
        if (cpu_meter_heap) ps5_heap_stats(&heap);
        {   /* (who holds the title's direct memory: what is taken, what is free in how many pieces, and what the guest window
               keeps without using it (the units a decommit left, the rest of its current block)) */
            uint64_t pieces = 0;
            const uint64_t room = direct_room_now(&pieces), total = sceKernelGetDirectMemorySize();
            pthread_mutex_lock(&window_lock);
            const uint64_t kept = (uint64_t)free_count * UNIT, ahead = (uint64_t)(block_end - block_next);
            pthread_mutex_unlock(&window_lock);
            if (getenv("HOS_PS5_ZERO_SCAN")) {
                const double z0 = now_ms();
                uint64_t ahead = 0;
                const uint64_t zero = zero_units_now(&ahead);
                fprintf(stderr, "[ps5] guest pages: %llu MiB of %llu backed hold only zeros, %llu MiB of those backed for the "
                        "GPU or a file read before the game touched them (read in %.0f ms)\n", (unsigned long long)(zero >> 20),
                        (unsigned long long)(committed_bytes >> 20), (unsigned long long)(ahead >> 20), now_ms() - z0);
            }
            extern uint64_t radv_ps5_allocated_bytes;   /* (the driver's buffers, all of them: its winsys counts them) */
            fprintf(stderr, "[ps5] direct memory: %llu MiB taken, %llu free in %llu pieces; the driver's buffers %llu MiB; the guest "
                    "window keeps %llu MiB of decommitted units and %llu MiB of its block unused\n",
                    (unsigned long long)((total - room) >> 20), (unsigned long long)(room >> 20), (unsigned long long)pieces,
                    (unsigned long long)(__atomic_load_n(&radv_ps5_allocated_bytes, __ATOMIC_RELAXED) >> 20),
                    (unsigned long long)(kept >> 20), (unsigned long long)(ahead >> 20));
            /* (a driver built with its buffers counted by purpose and size, for diagnosis: PS5_Mesa's radv_ps5_bo.c) */
            extern uint64_t radv_ps5_account_bytes[6][3] __attribute__((weak)), radv_ps5_account_count[6][3] __attribute__((weak));
            if (radv_ps5_account_bytes) {
                static const char *const rows[6] = {"application", "queries", "descriptor pools", "uploads and fences",
                                                    "shader code and scratch", "command streams"};
                char line[640];
                int n = 0;
                for (int r = 0; r < 6; r++)
                    n += snprintf(line + n, sizeof line - n, "; %s %llu MiB (%llu+%llu+%llu in %llu+%llu+%llu)", rows[r],
                                  (unsigned long long)((radv_ps5_account_bytes[r][0] + radv_ps5_account_bytes[r][1] +
                                                        radv_ps5_account_bytes[r][2]) >> 20),
                                  (unsigned long long)(radv_ps5_account_bytes[r][0] >> 20),
                                  (unsigned long long)(radv_ps5_account_bytes[r][1] >> 20),
                                  (unsigned long long)(radv_ps5_account_bytes[r][2] >> 20),
                                  (unsigned long long)radv_ps5_account_count[r][0], (unsigned long long)radv_ps5_account_count[r][1],
                                  (unsigned long long)radv_ps5_account_count[r][2]);
                fprintf(stderr, "[ps5] driver buffers by purpose (under 1 MiB + under 16 + larger)%s\n", line);
            }
        }
#ifdef PS5_HEAP_TRIM   /* (a platform heap that counts what its arenas hold in blocks handed out: PS5_PayloadSDK 55a2de0) */
        if (cpu_meter_heap) fprintf(stderr, "[ps5] heap: %llu MiB mapped in %u segments, %llu MiB of it in blocks in use, %u arenas\n",
                (unsigned long long)(heap.mapped_bytes >> 20), heap.segments, (unsigned long long)(heap.in_use_bytes >> 20), heap.arenas);
#endif
#ifdef PS5_HEAP_HOLES   /* (Longshot Trinity v0.8.90, ps5/sdk-patches: once a minute, how much of the heap's free space whole units could give back) */
        static int holes_at;
        if (holes_at++ % 12 == 6) {
            struct ps5_heap_holes holes;
            const double h0 = now_ms();
            ps5_heap_holes(&holes);
            fprintf(stderr, "[ps5] heap holes: %llu MiB free in blocks of 64 KiB and up, %llu MiB of it whole 64 KiB units, %llu MiB whole 2 MiB; "
                    "%llu MiB at the arenas' ends (counted in %.2f ms)\n", (unsigned long long)(holes.bytes >> 20),
                    (unsigned long long)(holes.unit_bytes >> 20), (unsigned long long)(holes.large_bytes >> 20),
                    (unsigned long long)(holes.top_bytes >> 20), now_ms() - h0);
#ifdef PS5_HEAP_GIVE
            struct ps5_heap_given given;
            ps5_heap_given(&given);
            fprintf(stderr, "[ps5] heap give (HOS_PS5_HEAP_GIVE): %llu MiB of those units are the console's now, in %u runs (%llu MiB given back and "
                    "%llu MiB taken again in all); %llu MiB of their memory not used by anyone yet, in %u pieces; %u blocks lost\n",
                    (unsigned long long)(given.out_bytes >> 20), given.out_runs, given.given_bytes >> 20, given.taken_bytes >> 20,
                    (unsigned long long)(given.piece_bytes >> 20), given.pieces, given.lost);
#endif
        }
#endif
        char heap_said[64] = "";
        if (cpu_meter_heap)
            snprintf(heap_said, sizeof heap_said, "heap %llu MiB (peak %llu); ", (unsigned long long)(heap.mapped_bytes >> 20), (unsigned long long)(heap.peak_bytes >> 20));
        fprintf(stderr, "[ps5] cpu: %.0f%% of one core (user %.0f%%, system %.0f%%) over %.1f s; guest pages %llu MiB; %s"
                "stacks %lld MiB in %lld; direct memory %lld MiB, largest free piece %llu MiB\n",
                100 * (user + sys) / (t - t0), 100 * user / (t - t0), 100 * sys / (t - t0), (t - t0) / 1e3,
                (unsigned long long)(committed_bytes >> 20), heap_said, (long long)(stack_bytes >> 20), (long long)stack_count,
                (long long)(sceKernelGetDirectMemorySize() >> 20), (unsigned long long)(largest >> 20));
        before = now, t0 = t;
    }
    return NULL;
}
void hos_ps5_cpu_meter(void) {
    const char *e = getenv("HOS_PS5_CPU");
    if (!e || (*e != '1' && *e != '2')) return;
    cpu_meter_heap = *e == '2';
    pthread_t t;
    if (pthread_create(&t, NULL, cpu_meter, NULL) == 0) pthread_detach(t);
}

