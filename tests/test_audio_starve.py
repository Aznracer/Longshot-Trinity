#!/usr/bin/env python3
"""The count of the game feeding its own mix late (Longshot Trinity v0.8.72, host/nn_audio.c starve_fed): a voice fed buffer by
buffer that wants a frame, has none and is fed again within half a second is counted, with its length; one fed in time, a sound
that ended and one that starts anew later are not. And that render_voice, apply and the mixer's thread use it."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN = r'''
static int bad;
#define CHECK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), bad++; } while (0)
int main(void) {
    Voice v = {.state = PLAY_STARTED};
    for (int i = 0; i < 40; i++) starve_fed(&v);          /* fed in time */
    CHECK(!starve_n && v.fed == STREAM_FED);
    v.hungry = 3, v.nwb = 0; starve_fed(&v);              /* 15 ms with nothing */
    CHECK(starve_n == 1 && starve_frames == 3 && starve_worst == 3 && !v.hungry);
    v.hungry = 2, v.nwb = 1; starve_fed(&v);              /* (a buffer still there: no hole) */
    CHECK(starve_n == 1);
    v.nwb = 0, v.hungry = HUNGRY_MOST + 1; starve_fed(&v);   /* silent for over half a second: a new sound */
    CHECK(starve_n == 1 && v.fed == 1);
    v.hungry = 4; starve_fed(&v);                         /* a short sound's second buffer: no stream */
    CHECK(starve_n == 1);
    return bad != 0;
}
'''


def main():
    src = (ROOT / "host/nn_audio.c").read_text(encoding="utf-8")
    code = src[src.index("enum { STREAM_FED"):src.index("/* the next source frame of the voice into v->cur")]
    pre = "#include <stdio.h>\nenum { PLAY_STARTED = 0 };\ntypedef struct { int nwb, fed, hungry, state; } Voice;\n"
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(pre + code + MAIN)
        subprocess.run(["cc", "-Wall", "-Werror", str(c), "-o", str(Path(d) / "t")], check=True)
        r = subprocess.run([str(Path(d) / "t")], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("FAIL: " + r.stdout)
    for need in ("v->hungry += hungry && v->hungry <= HUNGRY_MOST;", "starve_fed(v);\n                v->wbc[v->nwb] = k->wb;",
                 "        starve_report();\n", "v->fed = v->hungry = 0;"):
        if need not in src:
            raise SystemExit("FAIL: nn_audio.c has no: " + need)
    print("PASS: the game's late feeding is counted")


if __name__ == "__main__":
    main()
