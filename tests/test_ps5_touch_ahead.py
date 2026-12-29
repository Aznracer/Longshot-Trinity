"""host/ps5/touch_ahead.h (Longshot Trinity v1.0.5): touches one after another take more each time, any other its one unit, and none takes a unit that has memory already; and that the
first-touch handler goes by it.

python -I -B tests/test_ps5_touch_ahead.py [--cc cc]"""
import argparse
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "gcc"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "touch_ahead.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
enum { N = 4096 };
static uint8_t have[N], steps[N];
static uint32_t touch(uint64_t u, uint32_t most) {
    CHECK(!have[u]);
    const uint32_t n = touch_ahead(have, steps, u, N, most);
    CHECK(n >= 1 && n <= TOUCH_MOST && u + n <= N);
    for (uint32_t k = 0; k < n; k++) { CHECK(!have[u + k]); have[u + k] = 1; }
    return n;
}
int main(void) {
    /* front to back: 1, 2, 4, 8, 16, 16 ... */
    CHECK(touch(10, 16) == 1 && touch(11, 16) == 2 && touch(13, 16) == 4 && touch(17, 16) == 8 && touch(25, 16) == 16 && touch(41, 16) == 16);
    int faults = 6;
    for (uint64_t u = 57; u < 1057; faults++) u += touch(u, 16);
    CHECK(faults < 75);   /* (a thousand units: seventy touches) */
    /* anywhere else: one, and next to memory that no touch backed: one */
    CHECK(touch(2000, 16) == 1 && touch(2100, 16) == 1);
    have[2200] = 1;
    CHECK(touch(2201, 16) == 1 && touch(2202, 16) == 2);
    /* two threads, each at its own stretch */
    CHECK(touch(3000, 16) == 1 && touch(3500, 16) == 1 && touch(3001, 16) == 2 && touch(3501, 16) == 2 && touch(3003, 16) == 4 && touch(3503, 16) == 4);
    /* up to what has memory already, and the next step goes by what was taken */
    have[3009] = 1;
    CHECK(touch(3007, 16) == 2);
    CHECK(touch(3010, 16) == 1);
    /* memory short: one at a time; and after it from there on again */
    CHECK(touch(3507, 1) == 1 && touch(3508, 1) == 1 && touch(3509, 16) == 2);
    /* the window's end */
    CHECK(touch(N - 3, 16) == 1 && touch(N - 2, 16) == 2);
    puts("PASS");
    return 0;
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="gcc")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as t:
        src, exe = Path(t) / "t.c", Path(t) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "host" / "ps5"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    ps5, glue = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8"), (ROOT / "host/mkw_glue.c").read_text(encoding="utf-8")
    touch = ps5[ps5.index("int hos_ps5_touch("):]
    assert touch.index("window_enter();") < touch.index("touch_ahead(unit_state") < touch.index("commit_units_wait(at, at + n * UNIT)") < touch.index("pthread_mutex_unlock(&window_lock)")
    handler = glue[glue.index("static LONG CALLBACK commit_on_touch("):]
    assert handler.index("if (mbi.State != MEM_RESERVE)") < handler.index("hos_ps5_touch((uintptr_t)p") < handler.index("VirtualAlloc(GP(guest & ~0xFFFFULL), 0x10000")
    print("PASS: a run of first touches takes bigger steps")


if __name__ == "__main__":
    main()
