"""gpu/vk/frame_notes.h: what counts as a load, how long it was, what its place's first ten seconds were, and which frames get a line. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
CODE = r"""
#include <cstdio>
#include <cstdlib>
#include "frame_notes.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace mkwvk::frame_notes;
constexpr int64_t ms = 1'000'000;
int64_t now = 1000 * ms;
Loads l;
Loads::What go(int64_t took, int64_t draws) { return l.frame(now += took * ms, took * ms, draws); }
int main() {
    for (int i = 0; i < 100; i++) CHECK(go(17, 1500) == Loads::kNothing);        // (a place)
    for (int i = 0; i < 30; i++) CHECK(go(17, 5) == Loads::kNothing);             // (half a second of black: a cut)
    CHECK(go(17, 900) == Loads::kNothing && !l.arrived);
    for (int i = 0; i < 60; i++) CHECK(go(17, 100) == Loads::kNothing);           // (a menu: few draws, not a black screen)
    for (int i = 0; i < 120; i++) CHECK(go(17, 7) == Loads::kNothing);            // (a warp)
    CHECK(go(20, 100) == Loads::kNothing);                                        // (fading in: not the place yet)
    CHECK(go(230, 1200) == Loads::kArrived);
    CHECK(l.first_ns == 230 * ms && l.load_ns == (119 * 17 + 20 + 230) * ms);
    int64_t frames = 0;
    for (;;) {
        const auto w = go(frames == 10 ? 50 : frames == 20 ? 33 : 17, 1500);
        frames++;
        if (w == Loads::kWatched) break;
        CHECK(w == Loads::kNothing && frames < 700);
    }
    CHECK(l.frames == frames && l.longest_ns == 50 * ms && l.longs == 2 && frames > 580 && !l.arrived);
    for (int i = 0; i < 100; i++) CHECK(go(60, 1500) == Loads::kNothing);        // (watched no more)
    for (int i = 0; i < 100; i++) CHECK(go(17, 6) == Loads::kNothing);
    CHECK(go(17, 300) == Loads::kArrived);
    for (int i = 0; i < 9; i++) CHECK(go(17, 300) == Loads::kNothing);
    CHECK(go(17, 6) == Loads::kWatched && l.frames == 9);                         // (another load ends the watch)
    for (int i = 0; i < 100; i++) CHECK(go(17, 6) == Loads::kNothing);
    CHECK(go(17, 300) == Loads::kArrived);
    Longs g(3);
    CHECK(!g.frame(32 * ms, 900) && !g.frame(500 * ms, 7) && g.all == 0);          // (short; of a black screen)
    for (int i = 0; i < 3; i++) CHECK(g.frame(33 * ms, 900));
    CHECK(!g.frame(33 * ms, 900) && g.all == 4 && g.said == 3);
    Lates t;
    CHECK(!t.frame(20 * ms, 900) && t.frame(21 * ms, 900) && t.frame(32 * ms, 900) && !t.frame(33 * ms, 900) && !t.frame(25 * ms, 7));   // (late by a refresh; the long ones have lines of their own)
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    tick = replay[replay.index("\nvoid status_tick() {"):]
    assert tick.index("frame_draws = draws - l_draws;") < tick.index("frame_notes_tick(now_ns, now_ns - last_ns, frame_draws);") < tick.index("last_ns = now_ns;"), "each present's frame"
    with tempfile.TemporaryDirectory() as d:
        src, exe = Path(d) / "t.cpp", Path(d) / ("t.exe" if sys.platform == "win32" else "t")
        src.write_text(CODE, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-I", str(ROOT / "gpu/vk"), str(src), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0 and r.stdout == "OK\n", r.stdout
    print("PASS: loads and long frames")


if __name__ == "__main__":
    main()
