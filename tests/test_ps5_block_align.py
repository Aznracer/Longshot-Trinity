#!/usr/bin/env python3
"""Guest blocks at the GPU driver's 2 MiB boundaries (host/ps5/win32_ps5.c direct_take, Longshot Trinity v0.8.63): the function
compiled from the source beside a stand-in for the kernel's allocator (first fit, at the alignment asked, from free ranges given),
then asked for blocks over free memory of several shapes. What it must do: take a block of 2 MiB and more at a 2 MiB boundary
when one is free at that size; else at a unit's (64 KiB), as before, rather than a smaller block; below 2 MiB at a unit's; halve
down to one unit when nothing is free at a size; HOS_PS5_BLOCK_ALIGN=0: a unit's always."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define UNIT 0x10000ULL
#define BLOCK (64ULL << 20)
#define DIRECT_TYPE 3
static int64_t block_next, block_end;
static int64_t ranges[16][2];   /* (free [start, end)) */
static int nranges, calls;
static uint64_t asked_align[64];
static uint64_t sceKernelGetDirectMemorySize(void) { return 1ULL << 34; }
static int sceKernelAllocateDirectMemory(int64_t lo, uint64_t hi, uint64_t size, uint64_t align, int type, int64_t *out) {
    (void)lo, (void)hi, (void)type;
    asked_align[calls++ & 63] = align;
    for (int i = 0; i < nranges; i++) {
        const int64_t at = (ranges[i][0] + (int64_t)align - 1) & ~((int64_t)align - 1);
        if (at + (int64_t)size <= ranges[i][1]) {
            /* (taken: the range split around it) */
            const int64_t a = ranges[i][0], b = ranges[i][1];
            ranges[i][0] = at + (int64_t)size;
            if (at > a) ranges[nranges][0] = a, ranges[nranges][1] = at, nranges++;
            (void)b;
            *out = at;
            return 0;
        }
    }
    return -1;
}
'''

MAIN = r'''
#define MIB (1LL << 20)
static void set(const int64_t (*r)[2], int n) {
    for (int i = 0; i < n; i++) ranges[i][0] = r[i][0], ranges[i][1] = r[i][1];
    nranges = n, calls = 0, block_next = block_end = 0;
}
int main(void) {
    int bad = 0;
    uint64_t got;
    {   /* free from 1 MiB on: the block at 2 MiB, not at 1 */
        const int64_t r[][2] = {{1 * MIB, 200 * MIB}};
        set(r, 1);
        const int64_t at = direct_take(4 * MIB, &got);
        if (at != 2 * MIB || block_end - (2 * MIB) != 64 * MIB) printf("aligned: at %lld, block %lld MiB\n", (long long)at, (long long)((block_end - at) / MIB)), bad++;
    }
    {   /* exactly 64 MiB free from 1 MiB: no 2 MiB boundary has it, a unit's does: taken whole there */
        const int64_t r[][2] = {{1 * MIB, 65 * MIB}};
        set(r, 1);
        const int64_t at = direct_take(4 * MIB, &got);
        if (at != 1 * MIB || block_end - at != 64 * MIB) printf("fallback: at %lld, block %lld MiB\n", (long long)at, (long long)((block_end - at) / MIB)), bad++;
    }
    {   /* only pieces of 1.5 MiB: halved down to 1 MiB, taken at a unit's */
        const int64_t r[][2] = {{1 * MIB, 1 * MIB + 3 * MIB / 2}, {5 * MIB, 5 * MIB + 3 * MIB / 2}};
        set(r, 2);
        const int64_t at = direct_take(1 * MIB, &got);
        if (at != 1 * MIB || block_end - at != 1 * MIB) printf("small: at %lld, block %lld KiB\n", (long long)at, (long long)((block_end - at) >> 10)), bad++;
        if (asked_align[calls - 1] != 0x10000) printf("small: asked at %llu\n", (unsigned long long)asked_align[calls - 1]), bad++;
    }
    {   /* nothing free: -1 */
        const int64_t r[][2] = {{0, 0}};
        set(r, 1);
        if (direct_take(1 * MIB, &got) != -1) printf("none: not -1\n"), bad++;
    }
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''

OFF = r'''
#define MIB (1LL << 20)
int main(void) {
    setenv("HOS_PS5_BLOCK_ALIGN", "0", 1);
    ranges[0][0] = 1 * MIB, ranges[0][1] = 200 * MIB, nranges = 1;
    uint64_t got;
    const int64_t at = direct_take(4 * MIB, &got);
    if (at != 1 * MIB) { printf("off: at %lld\n", (long long)at); return 1; }
    printf("ok\n");
    return 0;
}
'''


def cut(src):
    i = src.index("#define DRIVER_PIECE")
    j = src.index("static int64_t direct_take(")
    j = src.index("\n}\n", j) + 3
    return src[i:j]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="cc")
    a = ap.parse_args()
    fn = cut((ROOT / "host/ps5/win32_ps5.c").read_text())
    with tempfile.TemporaryDirectory() as d:
        for name, tail in (("on", MAIN), ("off", OFF)):
            c = Path(d) / (name + ".c")
            c.write_text(HEAD + fn + tail)
            exe = Path(d) / name
            subprocess.run([a.cc, "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-o", str(exe), str(c)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode:
                print("test_ps5_block_align: failed")
                return 1
    print("test_ps5_block_align: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
