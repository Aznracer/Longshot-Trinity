"""gpu/vk/evict_slide.h: how long a texture not used is kept, by the console's free memory and the present rate; that vk_texture.cpp keeps to it, and what the renderer may
hold in all on a PS5 (gpu/vk/vk_vma.cpp ps5_render_budget)."""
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
    vma = (ROOT / "gpu/vk/vk_vma.cpp").read_text(encoding="utf-8")
    assert "evict_slide::scaled(evict_slide::keep_presents(room, lo, hi, min_unused, top)," in tex, "the wait is not asked of evict_slide.h"
    budget = vma[vma.index("static uint64_t ps5_render_budget(uint64_t own) {"):]
    budget = budget[:budget.index("\n}\n")]
    assert "platform_is_pro() != 1 ? 0" in budget and "return std::min(cap, room);" in budget and "own + (free_now > reserve ? free_now - reserve : 0)" in budget, \
        "the allowance grows on a base PS5, or past what is free beside the reserve"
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
