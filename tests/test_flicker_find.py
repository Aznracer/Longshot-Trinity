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
    // the faint one: the fog over the left half, three levels lighter for a frame
    auto fog = [&](int by) { return means(draw([&](int x, int y) { return land(1)(x, y) + (x < 320 && y > 180 ? by : 0); }).data()); };
    const Means a1 = means(draw(land(0)).data()), c1 = means(draw(land(2)).data());
    const Found g = faint(a1, fog(3), c1), h = faint(a1, fog(-3), c1);
    check("fog lighter", g, true), check("fog darker", h, true);
    if (g.x0 != 0 || g.x1 != 50 || g.y0 < 45 || g.y0 > 55 || g.y1 != 100 || g.now < g.before + 25 || g.now > g.before + 35 || h.now + 25 > h.before)
        printf("the fog %u..%u %u..%u, %u %u %u and %u\n", g.x0, g.x1, g.y0, g.y1, g.before, g.now, g.after, h.now), bad++;
    check("no fog", faint(a1, fog(0), c1), false);
    check("fog that stays", faint(a1, fog(3), fog(3)), false);
    check("fog that comes", faint(a1, fog(3), fog(6)), false);
    check("fog in one part", faint(a1, means(draw([&](int x, int y) { return land(1)(x, y) + (x < 32 && y < 30 ? 20 : 0); }).data()), c1), false);
    check("a cut", faint(a1, means(draw([](int, int) { return 20; }).data()), means(draw([](int, int) { return 200; }).data())), false);
    // the camera turns: every part gets lighter by two levels from frame to frame, and the fog of the middle one is five lighter still
    auto turning = [&](int step, int by) { return means(draw([&](int x, int y) { return land(step)(x, y) + 2 * step + (x < 320 && y > 180 ? by : 0); }).data()); };
    check("fog as the camera turns", faint(turning(0, 0), turning(1, 7), turning(2, 0)), true);
    check("the camera turns", faint(turning(0, 0), turning(1, 0), turning(2, 0)), false);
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
    # (v1.5.0) every picture shown is looked at too, and each place has its own share of the lines
    assert "if (flicker_on && src && framegen_on()) [[unlikely]] flicker_shown(f.cmd, src, sw, sh, crop, present_kind.load(std::memory_order_relaxed) == 1);" in replay
    assert replay.index("case frame_notes::Loads::kArrived:") < replay.index("if (flicker_on) [[unlikely]] flicker_place();") < replay.index("case frame_notes::Loads::kWatched:")
    assert "kBehind = kPresentSlotsMax + 1" in log and "looked + kBehind <= taken" in log and "told_black = told_faint = place_pictures = 0" in log
    print("PASS: one frame's black is found where the frames around it agree, and nothing else is")
    return 0


if __name__ == "__main__":
    sys.exit(main())
