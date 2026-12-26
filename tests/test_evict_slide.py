"""gpu/vk/evict_slide.h: how long a texture not used is kept, by the console's free memory and the present rate; and that vk_texture.cpp and vk_vma.cpp keep to it."""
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
    const uint64_t lo = 1000 * MB, hi = keep_room(nullptr, lo), far = hi + kFar;
    CHECK(hi == 1512 * MB && keep_room("", lo) == hi && keep_room("1200", lo) == 1256 * MB && keep_room("3000", lo) == 3000 * MB);
    CHECK(kKeepArea < kFar);
    const auto keep = [&](uint64_t room, uint64_t top) { return keep_far(keep_presents(room, lo, hi, 60, 300), room, hi, far, top); };
    CHECK(keep(0, 5400) == 60 && keep(lo, 5400) == 60 && keep(hi, 5400) == 300 && keep(far, 5400) == 5400 && keep(8000 * MB, 5400) == 5400);
    CHECK(keep((lo + hi) / 2, 5400) == 180 && keep((hi + far) / 2, 5400) == 2850);
    uint64_t was = 0;
    for (uint64_t room = 0; room < 3000 * MB; room += 7 * MB) {
        const uint64_t k = keep(room, 5400);
        CHECK(k >= was && k >= 60 && k <= 5400);   // (never shorter with more free)
        CHECK(keep(room, 0) == keep_presents(room, lo, hi, 60, 300) && keep(room, 100) == keep(room, 0));   // (off: as before)
        CHECK(room > hi || k == keep(room, 0));    // (up to the keep room nothing is new)
        was = k;
    }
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
    assert "evict_slide::keep_far(near_keep, room, hi, hi + evict_slide::kFar, evict_far_presents())" in tex, "the long keep is not asked"
    at = tex.index("evict_slide::keep_room(getenv(\"RX_VK_EVICT_KEEP_ROOM_MB\"), ps5_tex_reserve()) + evict_slide::kKeepArea)")
    assert tex.index("if (!on || !at || at == done || frame_no < at + 120) return 0;") < at < tex.index("let go (RX_VK_AREA_RELEASE;"), "an area behind is let go with memory to spare"
    # (memory running short comes first: a load's release and the game's own asking)
    assert tex.index("(RX_VK_LOAD_RELEASE_MB)\"") < tex.index("(RX_VK_SHORT_RELEASE;") < at, "the releases for memory running short do not come first"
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
