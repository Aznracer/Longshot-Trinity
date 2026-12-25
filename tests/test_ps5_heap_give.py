#!/usr/bin/env python3
"""The heap's free units given back (Longshot Trinity v0.8.91; the heap itself: ps5/sdk-patches/0001-title-heap.patch, whose own test is
platform/tests/test_heap_give.c). Here: host/ps5/win32_ps5.c's count of free direct memory, compiled from the source over a made-up
map of it, leaves out the runs given back that no whole 2 MiB piece of the driver's could use, and nothing else; the game's pages take
those runs before a new block; and the switch HOS_PS5_HEAP_GIVE=0 stops all of it."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")


def block(start):
    i = SRC.index(start)
    return SRC[i:SRC.index("\n}\n", i) + 3]


CODE = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define MIB (1ull << 20)
#define DRIVER_PIECE (2ULL << 20)
#define PS5_HEAP_GIVE 1
struct ps5_heap_given { size_t out_bytes; unsigned out_runs; unsigned long long given_bytes, taken_bytes; size_t piece_bytes; unsigned pieces, lost; };
static size_t given_free;
static void ps5_heap_given(struct ps5_heap_given *g) { g->piece_bytes = given_free; }
static int64_t sceKernelGetDirectMemorySize(void) { return 64 * MIB; }
static struct { int64_t start, end; int type; } held[8];
static int held_n;
int sceKernelDirectMemoryQuery(int64_t off, int flags, void *info, size_t size) {
    (void)flags, (void)size;
    for (int i = 0; i < held_n; i++)
        if (held[i].end > off) { *(__typeof__(held[0]) *)info = held[i]; return 0; }
    return -1;
}
''' + block("static uint64_t direct_room_now(uint64_t *pieces) {") + r'''
static int bad;
static void check(const char *what, uint64_t got, uint64_t want) {
    if (got != want) printf("%s: %llu KiB, not %llu\n", what, (unsigned long long)(got >> 10), (unsigned long long)(want >> 10)), bad++;
}
static void hold(int i, uint64_t from, uint64_t to) { held[i].start = (int64_t)from, held[i].end = (int64_t)to, held_n = i + 1; }
int main(void) {
    uint64_t n = 0;
    /* 0..10 held, 10..11.5 free (small), 11.5..20 held, 20..30 free (whole pieces), 30..40.5 held, 40.5..64 free (1.5 of it small) */
    hold(0, 0, 10 * MIB), hold(1, 23 * MIB / 2, 20 * MIB), hold(2, 30 * MIB, 81 * MIB / 2);
    given_free = 0;
    check("nothing given back", direct_room_now(&n), (3 * MIB) / 2 + 10 * MIB + 47 * MIB / 2);
    check("pieces", n, 3);
    given_free = 1 * MIB;
    check("less given back than lies in small gaps", direct_room_now(NULL), (3 * MIB) / 2 + 10 * MIB + 47 * MIB / 2 - 1 * MIB);
    given_free = 50 * MIB;   /* (most of it whole pieces again: the driver's) */
    check("more given back", direct_room_now(NULL), 10 * MIB + 22 * MIB);
    held_n = 0, given_free = 0;
    check("all free", direct_room_now(&n), 64 * MIB);
    check("one piece", n, 1);
    puts(bad ? "bad" : "ok");
    return bad != 0;
}
'''


def main() -> int:
    with tempfile.TemporaryDirectory() as d:
        src, exe = Path(d) / "t.c", Path(d) / "t"
        src.write_text(CODE, encoding="utf-8")
        subprocess.run(["cc", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        print(r.stdout, end="")
        if r.returncode:
            return 1
    take = block("static int64_t direct_take(uint64_t n, uint64_t *got) {")
    assert take.index("ps5_heap_piece(n, DIRECT_TYPE, &run)") < take.index("uint64_t size = n > BLOCK")
    assert "block_next >= block_end && n <= DRIVER_PIECE" in take
    loop = block("static void *heap_trim_loop(void *unused) {")
    assert loop.index("ps5_heap_trim();") < loop.index("if (heap_give_on())") < loop.index("ps5_heap_give(1, 4)") < loop.index("ps5_heap_give(-1, 4)")
    for i, line in enumerate(SRC.splitlines()):
        if "ps5_heap_give(" in line:
            assert "heap_give_on()" in "\n".join(SRC.splitlines()[max(0, i - 8):i + 1]), line
    patch = (ROOT / "ps5/sdk-patches/0001-title-heap.patch").read_text(encoding="utf-8")
    for need in ("+#define PS5_HEAP_GIVE 1", "+ps5p_heap_take(void *address, size_t bytes)", "+++ b/platform/tests/test_heap_give.c"):
        assert need in patch, need
    print("PASS: the heap's runs are left out of the renderer's free memory, the game's pages take them first, and the switch stops it")
    return 0


if __name__ == "__main__":
    sys.exit(main())
