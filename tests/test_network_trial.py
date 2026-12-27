"""The game's upscaler drawn two ways, compared in play (gpu/vk/network_trial.h, RX_VK_NETWORK_TRIAL): the plan and the picture's comparison compiled as they are.

- the plan: 240 dispatches timed, each way as often as the other and there and back, so a scene that gets heavier weighs on both alike; the times read once, well after the last;
  a picture is never made while times are taken, each is read before the next one is made, and after the last nothing is done any more;
- the comparison, in steps of B10G11R11: the largest channel's difference decides, in every channel; the same picture is the same; an infinity or a NaN on one side alone is said;
- and as a screen shows them: levels of 255, brighter by the more the more light, the shift with its sign, the noise ratio as worked out by hand;
- in the renderer: the dispatch's end goes to the trial, the new way runs once more and is compared with itself, a second picture is made only of an input that is not the output, and the new way is what is shown after it.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = r"""
#include "network_trial.h"
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace mkwvk::network_trial;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
    Plan p;
    int timed[2] = {}, reads = 0, pictures = 0, compared = 0;
    double drift[2] = {};
    for (; !p.done(); p.n++) {
        if (p.timed()) timed[p.packed()]++, drift[p.packed()] += p.n;
        else CHECK(p.packed());   // (what is played)
        if (p.times_due()) { reads++; CHECK(!p.timed() && p.n >= Plan::kTimed + 8); }
        CHECK(!(p.timed() && (p.picture() || p.picture_due())));
        if (p.picture()) { CHECK(pictures == compared); pictures++; }
        if (p.picture_due()) { compared++; CHECK(compared == pictures && !p.picture()); }
        CHECK(p.n < 100000);
    }
    CHECK(timed[0] == timed[1] && timed[0] == Plan::kTimed / 2 && drift[0] == drift[1]);
    CHECK(reads == 1 && pictures == 4 && compared == 4);
    for (int i = 0; i < 1000; i++, p.n++) CHECK(p.done() && p.packed() && !p.picture() && !p.picture_due() && !p.times_due());

    const auto texel = [](uint32_t r, uint32_t g, uint32_t b) { return r | g << 11 | b << 22; };
    std::vector<uint32_t> a(1000), b;
    for (uint32_t i = 0; i < 1000; i++) a[i] = texel(i % 1900, 1900 - i % 1900, i % 900);
    b = a;
    Difference d = compare(a.data(), b.data(), a.size());
    CHECK(d.texels == 1000 && d.same == 1000 && !d.one && !d.two && !d.more && !d.largest && !d.broken);
    b[1] = a[1] + 1, b[2] = a[2] - (1u << 11), b[3] = a[3] + (2u << 22), b[4] = texel((a[4] & 0x7ff) + 1, (a[4] >> 11 & 0x7ff) - 5, a[4] >> 22);
    d = compare(a.data(), b.data(), a.size());
    CHECK(d.same == 996 && d.one == 2 && d.two == 1 && d.more == 1 && d.largest == 5 && !d.broken);
    b[5] = texel(0x7c0, 10, 10), b[6] = texel(10, 0x7ff, 10), b[7] = texel(10, 10, 0x3e0), a[8] = b[8] = texel(0x7c0, 0, 0);
    d = compare(a.data(), b.data(), a.size());
    CHECK(d.broken == 3);
    char said[320];
    CHECK(say(said, sizeof said, d) < (int)sizeof said && std::strstr(said, "BROKEN") && std::strstr(said, "99.30 % of the picture the same"));

    // as a screen shows them: a step of a dark texel is nothing, the same step count of a bright one is seen
    CHECK(level_of(0, 6) == 0 && std::fabs(level_of(15 << 6, 6) - 255 * std::pow(0.5, 1 / 2.2)) < 1e-3 && std::fabs(level_of(15 << 5, 5) - level_of(15 << 6, 6)) < 1e-6);
    for (uint32_t i = 1; i < 0x7c0; i++) CHECK((i < 0x600 ? level_of(i, 6) > level_of(i - 1, 6) : level_of(i, 6) >= level_of(i - 1, 6)) && level_of(i, 6) < 255.001f);   // (the lightest: within a float's steps)
    std::vector<uint32_t> x(3000, texel(700, 700, 350)), y = x;
    Shown s = shown(x.data(), y.data(), x.size());
    CHECK(s.db == 99 && s.shift == 0 && !s.half && !s.most && s.texels == 3000);
    for (int i = 0; i < 30; i++) y[i] = texel(700, 700 + 64, 350);          // (twice as bright in green)
    s = shown(x.data(), y.data(), x.size());
    const double by = level_of(764, 6) - level_of(700, 6);
    CHECK(by > 2 && s.two == 30 && s.half == 30 && std::fabs(s.most - by) < 1e-4 && std::fabs(s.shift - by * 30 / 9000) < 1e-6);
    CHECK(std::fabs(s.db - 10 * std::log10(255.0 * 255.0 * 9000 / (30 * by * by))) < 1e-4);
    const double up = s.shift;
    CHECK(std::fabs(shown(y.data(), x.data(), x.size()).shift + up) < 1e-9);
    std::vector<uint32_t> dark(3000, 0), darker(3000, texel(20, 0, 0));      // (20 steps, and all of them under two levels)
    s = shown(dark.data(), darker.data(), dark.size());
    CHECK(compare(dark.data(), darker.data(), dark.size()).largest == 20 && s.most < 2 && s.most > 1);
    CHECK(say(said, sizeof said, s) < (int)sizeof said && std::strstr(said, " dB, ") && std::strstr(said, " levels on average"));
    return 0;
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="c++")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as d:
        cpp, exe = Path(d) / "t.cpp", Path(d) / "t"
        cpp.write_text(SOURCE, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", f"-I{ROOT / 'gpu/vk'}", str(cpp), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0, r.stdout + r.stderr
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    picture = draw[draw.index("    void picture(VkCommandBuffer cmd, const NvnState& s, const Program& p, Again again) {"):draw.index("    void compare_later(")]
    assert "in == out || in->image == out->image" in picture
    steps = [picture.index(x) for x in ("copy_out(cmd, *out, level, 0);", "again(false);", "copy_out(cmd, *out, level, 1);", "again(true);", "copy_out(cmd, *out, level, 2);")]
    assert steps == sorted(steps)
    assert draw.index("const bool new_way = !trial || network_trials.begin(cmd);") < draw.index("network_trials.end(cmd, s, p, [&](bool packed) {")
    print("PASS: the game's upscaler, two ways compared")


if __name__ == "__main__":
    main()
