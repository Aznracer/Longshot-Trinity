"""gpu/vk/evict_slide.h: how long a texture not used is kept, by the console's free memory and the present rate; and that vk_texture.cpp keeps to it."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "evict_slide.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace evict_slide;
constexpr uint64_t MB = 1ull << 20;
int main() {
    const uint64_t lo = 1000 * MB, hi = keep_room(nullptr, lo);
    CHECK(hi == 1512 * MB && keep_room("", lo) == hi && keep_room("1200", lo) == 1256 * MB && keep_room("3000", lo) == 3000 * MB);
    const auto keep = [&](uint64_t room) { return keep_presents(room, lo, hi, 60, 300); };
    CHECK(keep(0) == 60 && keep(lo) == 60 && keep(hi) == 300 && keep(8000 * MB) == 300 && keep((lo + hi) / 2) == 180);
    uint64_t was = 0;
    for (uint64_t room = 0; room < 3000 * MB; room += 7 * MB) { CHECK(keep(room) >= was); was = keep(room); }   // (never shorter with more free)
    const auto longer = [&](uint64_t room) { return keep_presents(room, lo, hi, 2048 * MB, 2560 * MB, 60, 300, 3600); };
    was = 0;
    for (uint64_t room = 0; room < 3000 * MB; room += 7 * MB) {   // (v1.0.1: the same with 2 GB and less free, longer with more, never shorter with more)
        CHECK(longer(room) >= was && (room > 2048 * MB || longer(room) == keep(room)));
        was = longer(room);
    }
    CHECK(longer(2048 * MB) == 300 && longer(2304 * MB) == 1950 && longer(2560 * MB) == 3600 && longer(8000 * MB) == 3600);
    CHECK(keep_presents(3200 * MB, lo, 3000 * MB, 2048 * MB, 2560 * MB, 60, 300, 3600) == 300);   // (RX_VK_EVICT_KEEP_ROOM_MB over it all: no longer than that)
    CHECK(keep_presents(8000 * MB, lo, hi, 2048 * MB, 2560 * MB, 60, 300, 300) == 300);   // (RX_VK_EVICT_FAR_PRESENTS=300: as before)
    const auto now = [&](uint64_t room, bool falling) { return keep_presents(room, lo, hi, 2048 * MB, 2560 * MB, 60, 300, 900, 3600, falling); };
    was = 0;
    for (uint64_t room = 0; room < 3000 * MB; room += 7 * MB) {   // (v1.0.4: longer from 1.5 GB on, never shorter with more free nor than before; as before at 10 s while it falls)
        CHECK(now(room, false) >= was && now(room, false) >= longer(room) && now(room, true) == keep(room) && now(room, true) <= 300);
        CHECK(room > hi || now(room, false) == keep(room));
        was = now(room, false);
    }
    CHECK(now(hi, false) == 300 && now(1780 * MB, false) == 600 && now(2048 * MB, false) == 900 && now(2304 * MB, false) == 2250 && now(2560 * MB, false) == 3600 && now(8000 * MB, false) == 3600);
    CHECK(keep_presents(1780 * MB, lo, hi, 2048 * MB, 2560 * MB, 60, 300, 300, 3600, false) == 300);   // (RX_VK_EVICT_MID_PRESENTS=300: as before)
    CHECK(keep_presents(2304 * MB, lo, hi, 2048 * MB, 2560 * MB, 60, 300, 300, 3600, false) == longer(2304 * MB));
    CHECK(keep_presents(3000 * MB, lo, 3200 * MB, 2048 * MB, 2560 * MB, 60, 300, 900, 3600, false) <= 300);   // (RX_VK_EVICT_KEEP_ROOM_MB over it all)
    CHECK(!calm_more(1280 * MB, false, 150) && !calm_more(500 * MB, false, 150) && calm_more(1376 * MB, false, 150) == 75 && calm_more(1472 * MB, false, 150) == 150 && calm_more(9000 * MB, false, 150) == 150);
    CHECK(!calm_more(9000 * MB, true, 150) && !calm_more(9000 * MB, false, 0));   // (while memory is taken fast: none; RX_VK_EVICT_CALM_PRESENTS=0)
    CHECK(scaled(300, rate_scale(60)) == 600 && scaled(300, rate_scale(20)) == 300 && scaled(300, rate_scale(500)) == 1200);
    CHECK(cap_full(64, 0, 64, 64 * MB) && cap_full(1, 64 * MB, 64, 64 * MB) && !cap_full(63, 63 * MB, 64, 64 * MB));
    Rate r;
    r.note(0, 5), r.note(5, 0);
    CHECK(r.per_s == 0);
    r.note(10, 200000000);
    CHECK(r.per_s > 49.9 && r.per_s < 50.1);
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    a = ap.parse_args()
    tex = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    assert "evict_slide::scaled(evict_slide::keep_presents(room, lo, hi, 2048ull << 20, 2560ull << 20, min_unused, top, mid_top, far_top, falling) +\n" in tex and "evict_slide::calm_more(room, falling, calm)," in tex, "the wait is not asked of evict_slide.h"
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.cpp"
        c.write_text(TEST, encoding="utf-8")
        exe = Path(d) / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-I", str(ROOT / "gpu/vk"), str(c), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0, r.stdout + r.stderr
    print("PASS: how long textures stay, by the memory free")


if __name__ == "__main__":
    main()
