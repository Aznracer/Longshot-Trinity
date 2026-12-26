#!/usr/bin/env python3
"""Which of the console's textures made small come back first (gpu/vk/tex_restore.h, vk_texture.cpp's restore pass): what is on the screen, what lost the most
of it first, within a number of texels a pass. After a warp to Lake Hylia the symbol under Link's feet stayed blurred for two seconds (v0.9.2).

python -I -B tests/test_ps5_tex_restore.py [--cxx g++]
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]

FIXTURE = r"""#include "tex_restore.h"
#include <cstdio>
#include <random>
#include <vector>
using namespace mkwvk::tex_restore;
constexpr One at(uint64_t f, uint32_t side, uint32_t cap = 128, bool live = false, bool first = false) { return {f, side, cap, (uint64_t)side * side, live, first}; }
static_assert(before(at(1000, 2048), at(1000, 256), 1000) && !before(at(1000, 256), at(1000, 2048), 1000), "on the screen: what lost the most first");
static_assert(before(at(995, 2048), at(1000, 256), 1000), "both on the screen, though one was drawn a few presents ago");
static_assert(before(at(1000, 256), at(900, 4096), 1000), "what is on the screen before what is not");
static_assert(before(at(900, 256), at(800, 4096), 1000), "off the screen: the last drawn first");
static_assert(before(at(700, 256, 128, false, true), at(1000, 4096), 1000), "what a fast release took off the screen before all");
static_assert(before(at(1000, 512, 128), at(1000, 1024, 512), 1000), "by what it lost, not by its size");
int main() {
    std::mt19937 rng(7);
    for (int round = 0; round < 3000; round++) {
        std::vector<One> v(1 + rng() % 60);
        for (One& o : v) o = at(900 + rng() % 101, 128u << rng() % 6, 32u << rng() % 5, rng() % 2, rng() % 9 == 0);
        std::sort(v.begin(), v.end(), [](const One& a, const One& b) { return before(a, b, 1000); });   // (an order, or this is no sort)
        for (size_t i = 0; i < v.size(); i++) for (size_t k = i + 1; k < v.size(); k++) if (before(v[k], v[i], 1000)) return puts("not in order"), 1;
        const int count = 1 + (int)(rng() % 12), live_max = (int)(rng() % 9);
        const uint64_t most = 1ull << (18 + rng() % 7);
        Pass p{count, live_max, most};
        int n = 0, live = 0;
        uint64_t texels = 0;
        for (const One& o : v) {
            if (p.full()) break;
            if (!p.takes(o)) continue;
            n++, live += o.live, texels += o.texels;
            if (n > count || live > live_max || (n > 1 && texels > most)) return puts("too much in a pass"), 1;
        }
        if (n != p.n || live != p.live || texels != p.texels) return puts("miscounted"), 1;
        bool any = false;
        for (const One& o : v) any |= !o.live || live_max > 0;
        if (any && !n) return puts("a pass brought nothing back"), 1;   // (one larger than a pass is not left small for good)
    }
    return 0;
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "restore.cpp", Path(tmp) / "restore.exe"
        src.write_text(FIXTURE, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "gpu" / "vk"), str(src), "-o", str(exe)], check=True)
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        if run.returncode: raise SystemExit("FAIL: " + run.stdout)
    tex = (ROOT / "gpu" / "vk" / "vk_texture.cpp").read_text(encoding="utf-8")
    part = tex[tex.index("std::vector<std::pair<tex_restore::One, Texture*>> back;"):tex.index("// (the governor at 128 or 32 and memory under its line")]
    order = ["if (!tex->pressed || tex->gpu_written || tex->released) continue;", "back.push_back({{it->first, std::max(w, h), tex->pressed_cap,", "tex_restore::before(a.first, b.first, frame_no)",
             "tex_restore::Pass pass{per_pass, live_max, most};", "if (!pass.takes(one)) continue;", "evict.push_back({tex, false, false, false});", "restored_keys.insert(carried_key(*tex));"]
    at = [part.find(x) for x in order]
    if -1 in at or at != sorted(at): raise SystemExit("FAIL: vk_texture.cpp's restore pass: %s" % at)
    print("PASS: the textures made small: what is on the screen and lost the most comes back first")


if __name__ == "__main__":
    main()
