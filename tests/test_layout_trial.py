"""Where a PS5's renderer threads run, tried in turn in play (gpu/vk/layout_trial.h, RX_VK_LAYOUT_TRIAL): the rule compiled as it is and driven with frames.

- the layouts: each within the 13 logical processors a title has, the render thread's core nobody else's, and the first one the shipped cores (RX_VK_RENDER_CORE=6, the helper on 5);
- turns only in a view of many draws that has stayed half a second, never while the passes are timed, and back to the shipped layout at once when the view changes;
- a round goes there and back, so a cost that grows from frame to frame weighs on every layout alike, and the frames right after a move do not count;
- whole rounds only are added up; after ten there are no more, and the shipped layout stays.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = r"""
#include "layout_trial.h"
#include <cstdlib>
#include <cstring>
using namespace mkwvk::layout_trial;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
    for (const Layout& l : kLayouts) {
        CHECK(__builtin_popcountll(l.render) == 2 && !(l.render & (l.ahead | l.others | l.recorder)) && !((l.render | l.ahead | l.recorder | l.others) & ~0x1fffull));
        CHECK(l.ahead && l.recorder && __builtin_popcountll(l.others) >= 8);
    }
    CHECK(kLayouts[0].render == 3ull << 10 && kLayouts[0].ahead == 3ull << 8 && kLayouts[0].others == (0x1fffull & ~(3ull << 10)) && kLayouts[0].recorder == kLayouts[0].others);
    {   // few draws, or many for a moment: nothing moves
        Trial t;
        for (int i = 0; i < 1000; i++) CHECK(t.present(2000, 8, 16.7, true) == Trial::kStay && t.now == 0);
        for (int i = 0; i < 1000; i++) CHECK(t.present(i % 20 ? 4000 : 500, 8, 16.7, true) == Trial::kStay && t.now == 0);
        for (int i = 0; i < 1000; i++) CHECK(t.present(4000, 8, 16.7, false) == Trial::kStay && t.now == 0);
    }
    {   // a view that gets heavier by the frame: each layout's cost comes out as it is. Frames right after a move are ten times as dear, and do not count
        Trial t;
        const double cost[3] = {3.7, 3.5, 3.9};
        int rounds = 0, moves = 0, since = 0, frames = 0;
        double draws = 3600;
        for (int i = 0; i < 40000 && rounds < Trial::kRounds; i++) {
            draws += 0.05, since++;
            const int was = t.now;
            const auto w = t.present(draws, cost[was] * draws / 1000 * (since <= 5 && moves ? 10 : 1) + 0.001 * i, 16.7 + was, true);
            frames++;
            if (w == Trial::kRound) CHECK(++rounds == t.rounds && t.now == 0);
            if (t.now != was) moves++, since = 0;
            else CHECK(w != Trial::kMove);
            if (frames > 6 * Trial::kTurn + 40) { CHECK(rounds); frames = 0, draws = 3600; }
        }
        CHECK(rounds == Trial::kRounds && moves == rounds * 4);
        double per[3];
        for (int k = 0; k < 3; k++) {
            CHECK(t.sums[k].frames == rounds * 2.0 * (Trial::kTurn - Trial::kSettle));
            per[k] = t.sums[k].render / t.sums[k].draws * 1000;
            CHECK(std::fabs(t.sums[k].took / t.sums[k].frames - 16.7 - k) < 1e-6);
        }
        CHECK(std::fabs((per[1] - per[0]) + 0.2) < 0.002 && std::fabs((per[2] - per[0]) - 0.2) < 0.002);   // (what grows with the session weighs on all alike)
        CHECK(t.sums[0].late == 0 && t.sums[1].late == t.sums[1].frames);
        for (int i = 0; i < 5000; i++) CHECK(t.present(4000, 8, 16.7, true) == Trial::kStay && t.now == 0);
        char said[900];
        CHECK(t.say(said, sizeof said) < (int)sizeof said && std::strstr(said, "10 rounds of ") && std::strstr(said, kLayouts[2].name) && std::strstr(said, " 100.0 % late"));
        std::printf("%s\n", said);
    }
    {   // the view changes, or the passes are timed, or a load: back to the shipped layout at once, and the round is not counted
        for (int how = 0; how < 4; how++) {
            Trial t;
            int i = 0;
            while (t.now != 2) CHECK(t.present(4000, 8, 16.7, true) != Trial::kRound && ++i < 1000);
            const auto w = how == 0 ? t.present(2500, 8, 16.7, true) : how == 1 ? t.present(5100, 8, 16.7, true) : how == 2 ? t.present(4000, 8, 16.7, false) : t.present(4000, 8, 900, true);
            CHECK(w == Trial::kMove && t.now == 0 && t.rounds == 0 && t.sums[0].frames == 0);
        }
    }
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
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-Werror", f"-I{ROOT / 'gpu/vk'}", str(cpp), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0, r.stdout + r.stderr
        print(r.stdout, end="")
    posix = (ROOT / "host/posix/win32_posix.c").read_text(encoding="utf-8")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    for name in ("mkw_vk draws ahead", "mkw_vk recorder"):
        assert f'strcmp(t->name, "{name}")' in posix and f'L"{name}"' in replay, "a thread is looked for by another name than it has: " + name
    print("PASS: where the renderer's threads run, tried in turn")


if __name__ == "__main__":
    main()
