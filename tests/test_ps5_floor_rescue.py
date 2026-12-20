#!/usr/bin/env python3
"""The memory floor's rescue (host/ps5/win32_ps5.c floor_rescue, Longshot Trinity v0.8.60): the function compiled from the source
beside stand-ins for the system's reads, then run over free memory that comes back, falls under the hard line, or stays. What it
must do: ask the renderer to let textures go once; go on (1) only once free memory is over the floor and 32 MiB; close (0) at once
under the hard line (128 MiB, never over the floor), after HOS_PS5_FLOOR_RESCUE_MS without coming back, and with it 0; and the
renderer is not asked when it closes at once. And that memory_floor_watch calls it before it closes."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MIB = 1 << 20


def block(text, start):
    i = text.index(start)
    j = text.index("\n}\n", i) + 3
    return text[i:j]


HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t script[256];
static int script_n, script_at, slept, asked, trims;
static uint64_t direct_room_now(uint64_t *pieces) {
    *pieces = 7;
    return script[script_at < script_n ? script_at++ : script_n - 1];
}
static uint64_t kept_trim(uint64_t room) { (void)room; trims++; return 0; }
static int sceKernelUsleep(unsigned us) { (void)us; slept++; return 0; }
__attribute__((weak)) void rx_vk_memory_short(void) { asked++; }
'''

MAIN = r'''
static int run(uint64_t start, const uint64_t *after, int n, int *out_asked, int *out_slept) {
    for (int i = 0; i < n; i++) script[i] = after[i];
    script_n = n, script_at = 0, slept = asked = trims = 0;
    uint64_t room = start, pieces = 0;
    const int r = floor_rescue(192ull << 20, &room, &pieces);
    *out_asked = asked, *out_slept = slept;
    return r;
}
#define M(x) ((uint64_t)(x) << 20)
int main(void) {
    int bad = 0, a, s;
    {   /* comes back over the floor and 32 MiB on the third read: goes on, asked once */
        const uint64_t v[] = {M(180), M(200), M(230)};
        int r = run(M(190), v, 3, &a, &s);
        if (r != 1 || a != 1 || s != 3) printf("back: %d asked %d slept %d\n", r, a, s), bad++;
    }
    {   /* over the floor but not by 32 MiB: not yet; then back */
        const uint64_t v[] = {M(210), M(220), M(224)};
        int r = run(M(190), v, 3, &a, &s);
        if (r != 1 || s != 3) printf("not by 32: %d slept %d\n", r, s), bad++;
    }
    {   /* under the hard line: closes at once */
        const uint64_t v[] = {M(150), M(120), M(400)};
        int r = run(M(190), v, 3, &a, &s);
        if (r != 0 || s != 2) printf("hard: %d slept %d\n", r, s), bad++;
    }
    {   /* never comes back: closes after 1500 ms (60 waits of 25) */
        const uint64_t v[] = {M(185)};
        int r = run(M(190), v, 1, &a, &s);
        if (r != 0 || s != 60) printf("stays: %d slept %d\n", r, s), bad++;
    }
    {   /* already under the hard line: closes, the renderer not asked */
        const uint64_t v[] = {M(400)};
        int r = run(M(100), v, 1, &a, &s);
        if (r != 0 || a != 0 || s != 0) printf("under at once: %d asked %d slept %d\n", r, a, s), bad++;
    }
    setenv("HOS_PS5_FLOOR_RESCUE_MS", "0", 1);
    {
        const uint64_t v[] = {M(400)};
        int r = run(M(190), v, 1, &a, &s);
        if (r != 0 || a != 0 || s != 0) printf("off: %d asked %d slept %d\n", r, a, s), bad++;
    }
    setenv("HOS_PS5_FLOOR_RESCUE_MS", "100", 1);
    {
        const uint64_t v[] = {M(185)};
        int r = run(M(190), v, 1, &a, &s);
        if (r != 0 || s != 4) printf("100 ms: %d slept %d\n", r, s), bad++;
    }
    unsetenv("HOS_PS5_FLOOR_RESCUE_MS");
    setenv("HOS_PS5_FLOOR_HARD_MB", "500", 1);   /* (never over the floor: 192) */
    {
        const uint64_t v[] = {M(260)};
        int r = run(M(190), v, 1, &a, &s);
        if (r != 0 || a != 0) printf("hard over the floor: %d asked %d\n", r, a), bad++;   /* (the floor's: under it, closed) */
    }
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="cc")
    a = ap.parse_args()
    src = (ROOT / "host/ps5/win32_ps5.c").read_text()
    fn = block(src, "static int floor_rescue(")
    watch = block(src, "static void *memory_floor_watch(")
    if "floor_rescue(floor, &room, &pieces)" not in watch or watch.index("floor_rescue(") > watch.index("hos_ps5_exit(3)"):
        print("test_ps5_floor_rescue: memory_floor_watch does not call floor_rescue before it closes")
        return 1
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(HEAD + fn + MAIN)
        exe = Path(d) / "t"
        subprocess.run([a.cc, "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-address", "-o", str(exe), str(c)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(r.stdout + r.stderr)
        if r.returncode:
            print("test_ps5_floor_rescue: failed")
            return 1
    print("test_ps5_floor_rescue: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
