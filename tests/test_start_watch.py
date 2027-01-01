#!/usr/bin/env python3
"""host/start_watch.h (Longshot Trinity v2.0.2): a start of the game that stands still, black, is known from a slow one; the title starts again by itself, once."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="start-watch-") as d:
    (Path(d) / "t.c").write_text(r"""
#include "start_watch.h"
#include <stdio.h>
#define S 1000000000ll
/* when it is said to stand, in half seconds, or 0. first: the second of its first picture; until: the last second with a read, one every gap seconds; past: when its logo is over */
static int stands(int first, int until, int gap, int past) {
    StartWatch w = {0};
    for (int i = 1; i < 600; i++) {
        const int t = i / 2, r = (t < until ? t : until) / gap;
        if (start_watch_step(&w, i * S / 2, t < first ? 0 : (t - first) * 60 + 1, r, past && t >= past)) return i;
    }
    return 0;
}
/* the same black start: a picture every slow half seconds, or the console in rest mode from 10 s after its first picture for an hour */
static int other(int slow, int rest) {
    StartWatch w = {0};
    for (int i = 1; i < 600; i++)
        if (start_watch_step(&w, i * S / 2 + (rest && i > 60 ? 3600 * S : 0), i < 40 ? 0 : slow ? 1 + (i - 40) / slow : (i - 40) * 30 + 1, 7, 0)) return i;
    return 0;
}
#define NEED(c) do { if (!(c)) return printf("line %d: %s\n", __LINE__, #c), 1; } while (0)
int main(void) {
    NEED(!stands(21, 37, 1, 38));            /* the good start */
    NEED(stands(21, 30, 1, 0) == 122);       /* the black one: 40 s after its first picture */
    NEED(!stands(20, 200, 15, 210));         /* a slow disk, a read each 15 s */
    NEED(stands(20, 100, 1, 0) >= 240);      /* and one that stands later: 20 s after its last read */
    NEED(!stands(290, 10, 1, 0));            /* no picture yet: the shaders are being made */
    NEED(!other(2, 0));                      /* a picture a second: it waits for something being made */
    NEED(other(0, 0) == 120);
    NEED(other(0, 1) >= 120 && other(0, 1) <= 122);   /* rest mode does not count */
    return puts("OK"), 0;
}
""", encoding="utf-8")
    subprocess.run(["gcc", "-Wall", "-Werror", "-I" + str(ROOT / "host"), d + "/t.c", "-o", d + "/t"], check=True)
    r = subprocess.run([d + "/t"], capture_output=True, text=True)
    assert r.stdout == "OK\n", r.stdout
ps5 = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")
look = ps5[ps5.index("static void start_look(void) {"):]
look = look[:look.index("\n}\n")]
at = [look.index(s) for s in ('unlink("/app0/start-stood.txt")', "start_watch_step(", 'access("/app0/start-stood.txt", F_OK) != 0', "hos_thread_dump()", "if (!again) return",
                              'fopen("/app0/start-stood.txt", "w")', "if (!m) return", "hos_ps5_restart(")]
assert at == sorted(at), at
assert "start_look();" in ps5[ps5.index("static void *quit_watch("):] and "&hos_game_started, 1" in (ROOT / "host/nn_applet.c").read_text(encoding="utf-8")
print("PASS")
