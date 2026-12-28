#!/usr/bin/env python3
"""The release while the console's free memory runs out (Longshot Trinity v0.8.71, gpu/vk/fast_release.h): when it is wanted, over the
free memory and falls of real runs; how often; and which textures it keeps, an area drawn until the warp's last frames against
what the 60 presents before kept. And that vk_texture.cpp asks before the pass that runs at every tenth present alone."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
MAIN = r"""
#include <cstdio>
#include "fast_release.h"
using namespace mkwvk::fast_release;
static int bad;
#define CHECK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), bad++; } while (0)
int main() {
    constexpr uint64_t M = 1ull << 20, line = 640 * M;
    // (klog v0.8.67, the Lake Hylia warp that closed: free MiB, falling MiB/s)
    CHECK(!wanted(534 * M, 41 * (long long)M, line));
    CHECK(wanted(383 * M, 108 * (long long)M, line));
    CHECK(wanted(289 * M, 0, line));
    CHECK(wanted(262 * M, 169 * (long long)M, line));
    // (its earlier loads: a steep fall is seen with 625 left; play about 600 to 800 MiB is left alone)
    CHECK(wanted(625 * M, 421 * (long long)M, line));
    CHECK(!wanted(600 * M, 109 * (long long)M, line));
    CHECK(!wanted(747 * M, 558 * (long long)M, line));
    CHECK(!wanted(400 * M, -170 * (long long)M, line));
    CHECK(wanted(320 * M, -170 * (long long)M, line));
    CHECK(wanted(0, 0, line) && !wanted(0, 0, 0));
    // (v1.0.3's line, over v1.0.2's run: the bursts the governor met first, and play as it is)
    constexpr uint64_t now = kLineMb * M;
    CHECK(wanted(951 * M, 2121 * (long long)M, now) && wanted(981 * M, 596 * (long long)M, now) && wanted(730 * M, 888 * (long long)M, now) && wanted(647 * M, 596 * (long long)M, now));
    CHECK(!wanted(1086 * M, 700 * (long long)M, now) && !wanted(900 * M, 170 * (long long)M, now) && !wanted(700 * M, 100 * (long long)M, now) && !wanted(800 * M, -300 * (long long)M, now));
    CHECK(wanted(500 * M, 0, now));
    // (every 8 presents while it lasts; one asked for by the governor, every 30)
    CHECK(due(100, 0, true) && !due(107, 100, true) && due(108, 100, true));
    CHECK(!due(129, 100, false) && due(130, 100, false));
    // (the area behind drawn until 10 presents ago: kept by 60 presents, gone now; what is on the screen stays)
    CHECK(since(1000, 0, false) == 940 && since(1000, 0, true) == 992);
    CHECK(990 >= since(1000, 0, false) && 990 < since(1000, 0, true) && 999 >= since(1000, 0, true));
    CHECK(since(1000, 995, true) == 995 && since(1000, 995, false) == 995 && since(1000, 900, false) == 940);
    return bad != 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.cpp"
        c.write_text(MAIN)
        exe = Path(d) / "t"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", "-I", str(VK), "-o", str(exe), str(c)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        if r.returncode:
            print(r.stdout)
            raise SystemExit("FAIL: fast_release.h")
    tex = (VK / "vk_texture.cpp").read_text(encoding="utf-8")
    frame = tex[tex.index("void texture_frame(uint64_t completed) {"):]
    asked = frame.index("const bool fast_now = fast && frame_no > 60 && fast_release::due(frame_no, short_at, true);")
    gate = frame.index("if (!dead_targets::pass_due(frame_no) && !fast_now && !map_now) {")
    if not asked < gate < frame.index("load_now || fast_now ||"):
        raise SystemExit("FAIL: the release waits for the pass of every tenth present")
    if frame[:gate].count("ps5_gov_cap()") != 1:
        raise SystemExit("FAIL: the fall is not read again before it is asked")
    print("PASS: memory running out lets go of what the last 8 presents did not use, on the present that finds it")


if __name__ == "__main__":
    sys.exit(main())
