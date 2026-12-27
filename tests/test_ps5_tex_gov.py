"""The console's textures' governor (gpu/vk/tex_gov.h, vk_texture.cpp, RX_VK_TEX_GOV).

The line of the reserve kept textures small for a whole session over memory that was never short.

python -I -B tests/test_ps5_tex_gov.py [--cxx g++]
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]

FIXTURE = r"""#include "tex_gov.h"
using namespace mkwvk::tex_gov;
constexpr unsigned long long M = 1ull << 20;
constexpr Lines G{700 * M, 1000 * M, 192 * M};
constexpr long long MS = 1 << 20;
static_assert(step(Gov{}, 1500 * M, 0, 10000, G).level == 0, "memory far from the floor and still: its own size");
static_assert(step(Gov{}, 1500 * M, 100 * MS, 10000, G).level == 0, "falling, but still above the line in two seconds: its own size");
static_assert(step(Gov{}, 1500 * M, 450 * MS, 10000, G).level == 1, "will be under the line in two seconds: a level down already");
static_assert(step(Gov{}, 1800 * M, 700 * MS, 10000, G).level == 3, "will be half way to the floor in two seconds: 128 at once");
static_assert(step(Gov{}, 2500 * M, 600 * MS, 10000, G).level == 0, "a second of the game taking 600 MiB with 2,500 free: nothing yet");
static_assert(step(Gov{1, 10000}, 650 * M, 0, 10100, G).level == 1 && step(Gov{1, 10000}, 650 * M, 0, 10300, G).level == 2, "under the line: a level each 300 ms");
static_assert(step(Gov{3, 0}, 650 * M, 0, 10000, G).level == 3, "and no further than 128 by the line alone");
static_assert(step(Gov{0, 0}, 300 * M, 0, 10000, G).level == 4, "the last quarter above the floor: 32");
static_assert(step(Gov{4, 0}, 800 * M, 0, 2999, G).level == 4 && step(Gov{4, 0}, 800 * M, 0, 3000, G).level == 3, "out of it for three seconds: 128 again");
static_assert(step(Gov{3, 0}, 999 * M, 0, 9000, G).level == 3 && step(Gov{3, 0}, 1000 * M, 0, 2999, G).level == 3, "back up only from the high line, after three seconds");
static_assert(step(Gov{3, 0}, 1000 * M, 0, 3000, G).level == 2 && step(Gov{1, 0}, 1200 * M, 0, 3000, G).level == 0, "a level at a time");
static_assert(step(Gov{2, 0}, 1200 * M, 50 * MS, 9000, G).level == 2, "not back up while it falls");
constexpr Lines Q{500 * M, 800 * M, 192 * M, 1000, 8, 1104 * M};
static_assert(step(Gov{3, 0}, 900 * M, 0, 999, Q).level == 3 && step(Gov{3, 0}, 900 * M, 0, 1000, Q).level == 2, "v42: a level each second");
static_assert(step(Gov{3, 0}, 1200 * M, 30 * MS, 1000, Q).level == 0, "v42: from the full line straight to its own size, the game's churn let by");
static_assert(step(Gov{2, 0}, 1200 * M, 60 * MS, 5000, Q).level == 2, "v42: not while it falls faster than an eighth of the span");
constexpr Lines A{500 * M, 800 * M, 192 * M, 1000, 8, 1104 * M, 1};
static_assert(step(Gov{0, 0}, 653 * M, 170 * MS, 5000, A).level == 1, "v45: a second ahead, the game's churn at 650 free is a level, not 128");
static_assert(step(Gov{0, 0}, 653 * M, 170 * MS, 5000, Q).level == 3, "v45: two seconds ahead it was 128");
// v1.0.0: 300 ms ahead from the high line up. What v0.9.2's run said at its warps, and what it does under the line
constexpr Lines W{700 * M, 1000 * M, 192 * M, 1000, 8, 1404 * M, 1, 300}, V{700 * M, 1000 * M, 192 * M, 1000, 8, 1404 * M, 1};
constexpr bool whole(unsigned long long mib, long long fall) { return step(Gov{0, 0}, mib * M, fall * MS, 5000, W).level == 0 && step(Gov{0, 0}, mib * M, fall * MS, 5000, V).level > 0; }
static_assert(whole(1151, 846) && whole(1328, 1000) && whole(1352, 904) && whole(1955, 1555) && whole(1905, 1578) && whole(1078, 642), "v1.0.0: a warp with over 1,000 MiB free keeps its textures whole");
static_assert(step(Gov{0, 0}, 999 * M, 846 * MS, 5000, W).level == 3 && step(Gov{0, 0}, 869 * M, 559 * MS, 5000, W).level == 3, "v1.0.0: under it a second ahead, as before");
static_assert(step(Gov{0, 0}, 1000 * M, 1900 * MS, 5000, W).level == 3 && step(Gov{0, 0}, 1050 * M, 1300 * MS, 5000, W).level == 1, "v1.0.0: and what gets there in 300 ms is answered at once");
// v1.4.3: 300 ms ahead from half way between the lines up, and what nothing uses asked for by the second's look. The PS5's lines (longshot_env.txt)
constexpr Lines P{500 * M, 800 * M, 192 * M, 1000, 8, 1104 * M, 1, 300, 650 * M}, O{500 * M, 800 * M, 192 * M, 1000, 8, 1104 * M, 1, 300};
constexpr bool freed(unsigned long long mib, long long fall) {   // (went small, now what is unused goes instead)
    return step(Gov{0, 0}, mib * M, fall * MS, 5000, P).level == 0 && step(Gov{0, 0}, mib * M, fall * MS, 5000, O).level > 0 && make_room(mib * M, fall * MS, P);
}
static_assert(freed(785, 711) && freed(718, 274) && freed(746, 502) && freed(781, 626) && freed(681, 434) && freed(750, 490) && freed(779, 577), "v1.4.3: what three runs said in play");
static_assert(step(Gov{0, 0}, 875 * M, 1526 * MS, 5000, P).level == 1 && step(Gov{0, 0}, (875 + 288) * M, 1526 * MS, 5000, P).level == 0 &&
              step(Gov{0, 0}, 755 * M, 1558 * MS, 5000, P).level == 3 && step(Gov{0, 0}, (755 + 288) * M, 1558 * MS, 5000, P).level == 0,
              "v1.4.3: a warp into Hyrule Field, and the same with the map before's shadows gone (map_left.h)");
static_assert(step(Gov{0, 0}, 649 * M, 400 * MS, 5000, P).level == 3 && step(Gov{0, 0}, 600 * M, 50 * MS, 5000, P).level == 0 && step(Gov{0, 0}, 260 * M, 0, 5000, P).level == 4,
              "v1.4.3: under it a second ahead, as before");
static_assert(!make_room(1500 * M, 900 * MS, P) && !make_room(700 * M, -400 * MS, P) && make_room(499 * M, 0, P) && make_room(900 * M, 5000 * MS, P), "v1.4.3: nothing asked for with room to spare");
static_assert(step(Gov{0, 0}, 799 * M, 400 * MS, 5000, O).level == 1 && step(Gov{0, 0}, 800 * M, 400 * MS, 5000, O).level == 0, "with no line of its own the look changes at the high line");
static_assert(cap_of(0) == 0 && cap_of(1) == 512 && cap_of(2) == 256 && cap_of(3) == 128 && cap_of(4) == 32, "the levels' caps");
static_assert(larger(256, 128) && larger(0, 512) && !larger(128, 128) && !larger(128, 256) && !larger(0, 0), "made again larger only above the cap it was made under");
static_assert(smaller(128, 0, 4 * M, 1) && smaller(128, 512, 1 * M, 1) && smaller(32, 128, 80 * 1024, 1), "a larger one is made again under the cap");
static_assert(!smaller(128, 128, 4 * M, 1) && !smaller(128, 0, 100 * 1024, 1) && !smaller(0, 0, 64 * M, 1) && !smaller(128, 0, 600 * 1024, 6), "not one made under it, one that fits it, or with no cap");
int main() {}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "gov.cpp"
        src.write_text(FIXTURE, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", "-I", str(ROOT / "gpu" / "vk"), str(src)], check=True)
    tex = (ROOT / "gpu" / "vk" / "vk_texture.cpp").read_text(encoding="utf-8")
    checks = [
        ("const uint32_t cap = gov ? ps5_gov_cap() : room < reserve / 2 ? 32 : 128;" in tex, "a new texture's cap is not the governor's with RX_VK_TEX_GOV, the line's without"),
        ("x.pressed_cap = (uint16_t)cap;" in tex, "a texture made small does not keep the cap it was made under"),
        ("gov && !tex_gov::larger(gov_cap, tex->pressed_cap)" in tex, "the governor makes a texture again at the cap it already has"),
        ("hos_ps5_direct_room() < ps5_gov_low()" in tex, "the loaded textures are made smaller on the forecast alone"),
    ]
    bad = [why for ok, why in checks if not ok]
    if bad:
        raise SystemExit("FAIL: " + "; ".join(bad))
    print("PASS: the console's textures' governor: its own size far from the floor, down by the fall, back a level at a time")


if __name__ == "__main__":
    main()
