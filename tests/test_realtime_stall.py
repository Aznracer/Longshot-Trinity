#!/usr/bin/env python3
"""The step after a long frame (Longshot Trinity v0.8.73, as PC Longshot 4.3's #4387; host/nn_vi.c realtime_step's average): one frame
of 200 ms in 25 ms play steps 1/15 s and the frames after it their own 25 ms, where the average gave them 60; even play and frames
under 1/15 s are averaged as before. v0.8.74: with HOS_REALTIME_STALL=1 only."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN = r'''
static int env_on_or(const char *k, int d) { const char *e = getenv(k); return e ? atoi(e) != 0 : d; }
static double samples[5];
static unsigned count, next;
static double step(double dt) {
    const int window = 5;
%s
    const double most = 4.0 / 60.0;
    return mean > most ? most : mean;
}
int main(void) {
    for (int i = 0; i < 10; i++) if (step(0.025) < 0.02499 || step(0.025) > 0.02501) return 1;
    const double hit = step(0.2);
    if (env_on_or("HOS_REALTIME_STALL", 0) && hit < 0.0666) return 2;
    double after = 0;
    for (int i = 0; i < 4; i++) after += step(0.025);
    printf("the four frames after a 200 ms one: %%.1f ms of game time in 100\n", after * 1e3);
    if (env_on_or("HOS_REALTIME_STALL", 0) ? after > 0.1001 : after < 0.2) return 3;
    for (int i = 0; i < 10; i++) step(0.025);
    const double s = step(0.050);   /* (under 1/15 s: averaged, (4 x 25 + 50) / 5) */
    return s < 0.0299 || s > 0.0301 ? 4 : 0;
}
'''


def main():
    s = (ROOT / "host/nn_vi.c").read_text(encoding="utf-8")
    cut = s[s.index("    static int stall_on = -1;"):]
    cut = cut[:cut.index("    if (stall) count = next = 0;\n", cut.index("const double mean")) + len("    if (stall) count = next = 0;\n")]
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t"
        c.write_text("#include <stdio.h>\n#include <stdlib.h>\n" + MAIN % cut)
        subprocess.run(["cc", "-Wall", "-Werror", str(c), "-o", str(exe)], check=True)
        for env in ({}, {"HOS_REALTIME_STALL": "1"}):
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            print(env, r.stdout.strip())
            if r.returncode:
                raise SystemExit("FAIL: %d with %s" % (r.returncode, env))
    print("PASS: a long frame is not made up for in the ones after it")


if __name__ == "__main__":
    main()
