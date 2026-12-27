#!/usr/bin/env python3
"""The game's memory imported without a change of its protection, and the window's lock given to who waits for it (Longshot Trinity v1.4.2: host/ps5/win32_ps5.c,
ps5/mesa-patches/0006-import-access.patch).

The driver granted the GPU's access at every import, page by page: 18 ms for a 240 MiB pool, though the window's mappings have that access from the start. It asks
hos_ps5_gpu_reaches now, and leaves the range as it is when the answer is 1. So nothing may take the access from a backed unit: the zero units' reclaim
runs here over a stand-in for the kernel whose answers never name the GPU's bits, with writes that meet it halfway, and every backed unit must have them afterwards.
And a thread that wants the lock beside a pass of the reclaim gets it after the hold under way, not after a row of them.

Broken variants of the source must fail: the bits not given back, a unit without memory taken for one the GPU reaches, no standing back."""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

HEAD = r'''
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#define UNIT 0x10000ULL
#define GUEST_UNITS 4096ULL
#define GPU_RW 0x30
#define PS5_KERNEL_PROT_CPU_READ 1
#define PS5_KERNEL_PROT_CPU_WRITE 2
#define PS5_KERNEL_MAP_FIXED 0x10
static uint8_t *window;
#define HOS_PS5_GUEST_LO ((uintptr_t)window)
#define HOS_PS5_GUEST_HI (HOS_PS5_GUEST_LO + GUEST_UNITS * UNIT)
enum { U_RESERVED = 0, U_COMMITTED = 1 };
static uint8_t unit_state[GUEST_UNITS], unit_zero_seen[GUEST_UNITS];
static uint16_t unit_gpu_refs[GUEST_UNITS];
static uint32_t unit_pin[GUEST_UNITS];
static int64_t unit_phys[GUEST_UNITS], *free_units;
static size_t free_count, free_cap;
static uint64_t committed_bytes;
static uintptr_t reclaim_lo = UINTPTR_MAX, reclaim_hi;
static int window_reserved = 1;
static int prot_of[GUEST_UNITS];   /* (what the kernel has for each unit) */
static int looks, passes_done, meets;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static uint32_t secs_now(void) { return 1; }
static int in_window(uintptr_t lo, uintptr_t hi) { return lo >= HOS_PS5_GUEST_LO && hi <= HOS_PS5_GUEST_HI && lo < hi; }
static void hos_ps5_klog_now(const char *f, ...) { (void)f; }
static int sceKernelUsleep(unsigned us) { if (us >= 1000000) passes_done++, usleep(1000); else usleep(us); return 0; }
static int sceKernelMprotect(const void *at, size_t bytes, int prot) {
    const uint64_t u = ((uintptr_t)at - HOS_PS5_GUEST_LO) / UNIT;
    if (prot == PS5_KERNEL_PROT_CPU_READ && meets) ((uint64_t *)(HOS_PS5_GUEST_LO + (u + bytes / UNIT / 2) * UNIT))[7] = 1;   /* (a store that came just before) */
    for (uint64_t k = u; k < u + bytes / UNIT; k++) prot_of[k] = prot;
    return 0;
}
static int sceKernelQueryMemoryProtection(void *at, void **start, void **end, uint32_t *prot) {
    __atomic_add_fetch(&looks, 1, __ATOMIC_SEQ_CST);
    *start = window, *end = (void *)HOS_PS5_GUEST_HI;
    *prot = (uint32_t)prot_of[((uintptr_t)at - HOS_PS5_GUEST_LO) / UNIT] & 3;   /* (the GPU's bits not named) */
    return 0;
}
static int sceKernelMunmap(void *at, size_t bytes) { return madvise(at, bytes, MADV_DONTNEED); }
static int sceKernelReserveVirtualRange(void **at, size_t bytes, int flags, size_t align) { (void)at, (void)bytes, (void)flags, (void)align; return 0; }
'''

MAIN = r'''
static void back(uint64_t u, int zero) {
    unit_state[u] = U_COMMITTED, prot_of[u] = 3 | GPU_RW, committed_bytes += UNIT;
    ((uint64_t *)(HOS_PS5_GUEST_LO + u * UNIT))[100] = !zero;
}
int main(int argc, char **argv) {
    window = mmap(NULL, GUEST_UNITS * UNIT, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    setenv("HOS_PS5_RECLAIM_SECS", "2", 1);
    if (argc > 1 && !strcmp(argv[1], "as before")) {
        setenv("HOS_PS5_GPU_GRANT", "1", 1);
        for (uint64_t u = 0; u < 8; u++) back(u, 0);
        if (hos_ps5_gpu_reaches(window, 4 * UNIT)) return puts("HOS_PS5_GPU_GRANT=1: still not granted"), 1;
        return 0;
    }
    int bad = 0;
    for (uint64_t u = 0; u < GUEST_UNITS; u++)
        if (u % 97) back(u, u % 5 != 0 || (u > 512 && u < 1024));   /* (runs of zeros, a few units with something, a few with no memory) */
    for (uint64_t u = 600; u < 700; u++) unit_gpu_refs[u] = 1;
#define WANT(is, lo, n, what) if (hos_ps5_gpu_reaches(window + (lo), n) != is) printf("%s: not %d\n", what, is), bad++
    WANT(1, UNIT, 96 * UNIT, "backed units");
    WANT(1, UNIT + 16384, 16384, "a part of one");
    WANT(0, 90 * UNIT, 8 * UNIT, "one without memory at the end");
    WANT(0, 0, 2 * UNIT, "one without memory at the start");
    WANT(0, UNIT, 0, "nothing");
    WANT(0, (GUEST_UNITS - 1) * UNIT, 2 * UNIT, "past the window");
    if (hos_ps5_gpu_reaches(&bad, sizeof bad)) puts("memory outside the window"), bad++;
    meets = 1;
    pthread_t t;
    pthread_create(&t, NULL, reclaim_main, NULL);
    /* a frame's thread, that wants the lock now and then: how many of the reclaim's holds go by before it has it */
    int most = 0, waited = 0;
    double longest = 0;
    for (int k = 0; k < 4000 && passes_done < 40; k++) {
        const int before = __atomic_load_n(&looks, __ATOMIC_SEQ_CST);
        const double t0 = now_ms();
        window_enter();
        const int went = __atomic_load_n(&looks, __ATOMIC_SEQ_CST) - before;
        const double took = now_ms() - t0;
        if (passes_done > 4 && passes_done < 8)   /* (and new zeros, for the passes to come) */
            for (uint64_t u = 1100; u < 1400; u++) if (unit_state[u] != U_COMMITTED) back(u, 1);
        pthread_mutex_unlock(&window_lock);
        if (went) waited++;
        if (went > most) most = went;
        if (took > longest) longest = took;
        usleep(300);
    }
    pthread_mutex_lock(&window_lock);
    uint64_t given = 0, lost = 0, pinned = 0;
    for (uint64_t u = 0; u < GUEST_UNITS; u++) {
        if (unit_state[u] != U_COMMITTED) { given += u % 97 != 0; continue; }
        lost += (prot_of[u] & GPU_RW) != GPU_RW || !(prot_of[u] & PS5_KERNEL_PROT_CPU_WRITE);
        pinned += u >= 600 && u < 700;
    }
    printf("%llu units given back, %llu backed ones the GPU or the game does not reach, %llu of the pinned ones there; the lock: %d waits, %d holds at most, %.2f ms\n",
           (unsigned long long)given, (unsigned long long)lost, (unsigned long long)pinned, waited, most, longest);
    if (given < 1000 || pinned < 98) puts("the reclaim did not do its work"), bad++;
    if (lost) puts("LOST"), bad++;
    if (most > 3) puts("WAITED"), bad++;
    return bad != 0;
}
'''

BROKEN = {
    "the GPU's bits after a store met halfway": ("(int)prot | GPU_RW);", "(int)prot);", "LOST"),
    "a unit without memory": ("if (__atomic_load_n(&unit_state[u], __ATOMIC_ACQUIRE) != U_COMMITTED) return 0;\n    return 1;", "(void)u;\n    return 1;", "one without memory"),
    "no standing back": ("            window_stand_back();\n", "", "WAITED"),
}


def function(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="cc")
    a = ap.parse_args()
    src = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")
    parts = [src[src.index("static pthread_mutex_t window_lock"):src.index("static void window_enter(void)")], function(src, "static void window_enter(void) {"),
             function(src, "int hos_ps5_gpu_reaches("), function(src, "static int unit_all_zero("),
             src[src.index("enum { RECLAIM_RUN ="):src.index("/* window_lock held: [u0, u0 + n) committed")], function(src, "static uint64_t reclaim_run("), function(src, "static void *reclaim_main(")]
    code = "".join(parts)
    # everything a frame or the game waits for takes the lock as one who may wait
    for head in ("int hos_ps5_decommit(", "void *VirtualAlloc(", "static int commit_pinned(", "void hos_ps5_gpu_unpin("):
        body = function(src, head)
        assert "window_enter();" in body and "pthread_mutex_lock(&window_lock)" not in body, head
    # the driver asks first, by a name the title may lack, and grants as before otherwise
    patch = (ROOT / "ps5/mesa-patches/0006-import-access.patch").read_text(encoding="utf-8")
    assert "without changing the driver's build id" in patch
    added = "\n".join(l[1:] for l in patch.splitlines() if l.startswith("+") and not l.startswith("+++"))
    assert re.search(r"__attribute__\(\(weak\)\) int hos_ps5_gpu_reaches\(const void \*address, uint64_t bytes\);", added)
    assert "if (hos_ps5_gpu_reaches && hos_ps5_gpu_reaches(address, bytes))\n      return true;" in added
    assert "int hos_ps5_gpu_reaches(const void *address, uint64_t bytes) {" in src
    assert not [l for l in patch.splitlines() if l.startswith("-") and not l.startswith("---")], "the patch takes nothing away"

    with tempfile.TemporaryDirectory() as d:
        def run(name, text, *args):
            c, exe = Path(d) / (name + ".c"), Path(d) / name
            c.write_text(HEAD + text + MAIN, encoding="utf-8")
            subprocess.run([a.cc, "-O2", "-Wall", "-Wno-unused-function", "-o", str(exe), str(c), "-lpthread"], check=True)
            r = subprocess.run([str(exe), *args], capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout
        rc, out = run("whole", code)
        print(out, end="")
        if rc:
            return 1
        rc, out = run("before", code, "as before")
        if rc:
            print(out, end="")
            return 1
        for i, (name, (old, new, sign)) in enumerate(BROKEN.items()):
            assert code.count(old) == 1, name
            for _ in range(3):   # (a wait is a matter of luck on a busy machine)
                rc, out = run("broken%d" % i, code.replace(old, new))
                if rc and sign in out:
                    break
            else:
                print("NOT CAUGHT: %s\n%s" % (name, out))
                return 1
    print("PASS: the game's memory imported as it is, the window's lock given to who waits; %d broken variants caught" % len(BROKEN))
    return 0


if __name__ == "__main__":
    sys.exit(main())
