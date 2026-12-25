#!/usr/bin/env python3
"""RX_VK_FLICKER_LOG (Longshot Trinity v0.8.91, gpu/vk/flicker_find.h, vk_flicker.cpp): what is black for one frame between two that
agree is found and boxed; a camera that moves, a fade, a narrow post passing, a dark picture and a part that stays black are not.
And that the renderer asks for it only with the switch on."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CODE = r'''
#include "flicker_find.h"
#include <cstdio>
#include <functional>
using namespace flicker_find;
using Picture = std::vector<uint8_t>;
static Picture draw(const std::function<int(int, int)>& at) {
    Picture p((size_t)kW * kH * 4);
    for (uint32_t y = 0; y < kH; y++)
        for (uint32_t x = 0; x < kW; x++)
            for (int k = 0; k < 4; k++) p[((size_t)y * kW + x) * 4 + k] = (uint8_t)at((int)x, (int)y);
    return p;
}
static int bad = 0;
static void check(const char* what, const Found& f, bool want) {
    if ((f.cells != 0) != want) printf("%s: %u cells, %s\n", what, f.cells, want ? "none found" : "found"), bad++;
}
int main() {
    auto land = [](int shift) { return [shift](int x, int y) { return 60 + ((x + shift) * 7 / 40 + y / 9) % 90; }; };
    const Picture a = draw(land(0)), c = draw(land(3));
    auto rocks = [&](int x, int y) { return x >= 64 && x < 160 && y >= 120 && y < 180; };
    Picture b = draw([&](int x, int y) { return rocks(x, y) ? 2 : land(1)(x, y); });
    Found f = black(a.data(), b.data(), c.data());
    check("rocks", f, true);
    if (f.x0 < 9 || f.x0 > 11 || f.x1 < 24 || f.x1 > 25 || f.y0 < 33 || f.y0 > 35 || f.y1 < 48 || f.y1 > 50 || f.now > 4 || f.before < 50)
        printf("the box %u..%u %u..%u, %u %u %u\n", f.x0, f.x1, f.y0, f.y1, f.before, f.now, f.after), bad++;
    check("nothing", black(a.data(), draw(land(1)).data(), c.data()), false);
    check("stays black", black(a.data(), b.data(), b.data()), false);
    check("was black", black(b.data(), b.data(), c.data()), false);
    check("a post passing", black(a.data(), draw([&](int x, int y) { return x >= 200 && x < 207 ? 0 : land(1)(x, y); }).data(), c.data()), false);
    const Picture dark = draw([](int, int) { return 8; });
    check("dark", black(dark.data(), draw([](int, int) { return 0; }).data(), dark.data()), false);
    check("a cut", black(a.data(), draw([](int, int) { return 0; }).data(), draw([](int, int) { return 250; }).data()), false);
    check("the whole picture", black(a.data(), draw([](int, int) { return 0; }).data(), c.data()), true);
    check("a small spot", black(a.data(), draw([&](int x, int y) { return x < 8 && y < 8 ? 0 : land(1)(x, y); }).data(), c.data()), false);
    puts(bad ? "bad" : "ok");
    return bad != 0;
}
'''


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--headers")
    ap.parse_known_args()
    with tempfile.TemporaryDirectory() as d:
        src, exe = Path(d) / "t.cpp", Path(d) / "t"
        src.write_text(CODE, encoding="utf-8")
        subprocess.run(["g++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'gpu' / 'vk'}", str(src), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        print(r.stdout, end="")
        if r.returncode:
            return 1
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "if (flicker_on) [[unlikely]] flicker_present(r.cmd, src, sw, sh, value, texture_frame_no() - 1);" in replay
    texture = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    for i in range(len(texture)):
        i = texture.find("flicker_note(", i)
        if i < 0:
            break
        assert "flicker_on" in texture[max(0, i - 260):i], texture[i:i + 60]
        texture = texture[:i] + "noted_______(" + texture[i + 13:]
    log = (ROOT / "gpu/vk/vk_flicker.cpp").read_text(encoding="utf-8")
    assert "if (recorded >= looked - 2 + kSlots) return;" in log and "a.frame + 1 != b.frame" in log
    print("PASS: one frame's black is found where the frames around it agree, and nothing else is")
    return 0


if __name__ == "__main__":
    sys.exit(main())
