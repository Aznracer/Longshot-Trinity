"""gpu/vk/keep_trial.h (Longshot Trinity v1.5.1, HOS_VCORE_KEEP=2): both ways in turn, 40 presents each, each credited with its own frames, waits for the game's word and waits for a core;
the seconds of reading apart, begun with each way by turns; nothing from a change's first presents, nor over a load. Broken variants are caught. And the row of the switch, the test build's
part and the renderer's use of it are there."""
import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
FIXTURE = r'''
#include "keep_trial.h"
#include <cstdio>
#include <cstdlib>
using namespace mkwvk::keep_trial;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static Trial t;
static int64_t words, word_ns, counts[2][kCounts];
static bool one(bool reading, int from_way = -1) {   // (a frame of the way in force: kept ones are shorter, their word 2 ms late and not 9, 10 waits and not 60)
    const int w = from_way < 0 ? t.now : from_way;
    words++, word_ns += w ? 2'000'000 : 9'000'000, counts[w][1] += w ? 10 : 60, counts[w][0] += 100;
    return t.present(reading, w ? 16'700'000 : reading ? 24'000'000 : 17'000'000, words, word_ns, counts);
}
int main() {
    words = 5000, word_ns = 1'000'000'000, counts[0][1] = 777, counts[1][1] = 888;   // (what was before is no frame's)
    int turns = 0;
    for (int i = 0; i < 400; i++) turns += one(false);
    CHECK(turns == 10);
    for (int k = 0; k < 2; k++) {
        const Side& s = t.side[0][k];
        CHECK(s.frames == 5 * 36 && s.words == s.frames && s.word_ns == s.frames * (k ? 2'000'000 : 9'000'000) && s.count[1] == s.frames * (k ? 10 : 60) && s.count[0] == s.frames * 100 && !s.late);
        CHECK(!t.side[1][k].frames);
    }
    int began[2] = {};
    for (int r = 0; r < 6; r++) {
        one(true), began[t.now]++;
        for (int i = 0; i < 50; i++) one(true);
        for (int i = 0; i < 33; i++) one(false);
    }
    CHECK(began[0] == 3 && began[1] == 3);   // (short readings too are measured both ways)
    CHECK(t.side[1][0].frames && t.side[1][1].frames && std::abs((int)(t.side[1][0].frames - t.side[1][1].frames)) <= 6);
    CHECK(t.side[1][0].late == t.side[1][0].frames && !t.side[1][1].late);
    CHECK(t.side[1][1].word_ns == t.side[1][1].words * 2'000'000 && t.side[1][0].word_ns == t.side[1][0].words * 9'000'000);
    for (int i = 0; i < 10; i++) one(false);
    const Side a = t.side[0][0], b = t.side[0][1];
    t.rest();
    words += 900, word_ns += 90'000'000'000, counts[0][1] += 100000, counts[1][1] += 100000;   // (a load)
    for (int i = 0; i < 80; i++) one(false);
    CHECK(t.side[0][0].frames - a.frames + t.side[0][1].frames - b.frames == 72);
    CHECK(t.side[0][0].count[1] - a.count[1] == 36 * 60 && t.side[0][1].count[1] - b.count[1] == 36 * 10);
    puts("ok");
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="clang++")
    cxx = shutil.which(ap.parse_args().cxx)
    if not cxx:
        raise SystemExit("no C++ compiler")
    head = (ROOT / "gpu/vk/keep_trial.h").read_text(encoding="utf-8")
    broken = [("a change's first presents", "at >= kSettle && !begins", "true"), ("the other way's counts", "counts[now][i] - counts_[now][i]", "counts[now ^ 1][i] - counts_[now ^ 1][i]"),
              ("reading not apart", "Side& s = side[reading][now];", "Side& s = side[0][now];"), ("always begun alike", "now = first_ ^= 1, now != was", "first_ = now = 0, now != was"),
              ("a load counted", "void rest() { at = 0, reading_ = false; }", "void rest() {}"), ("never the other", "at = 0, now ^= 1, true", "at = 0, true")]
    with tempfile.TemporaryDirectory(prefix="keep-trial-") as tmp:
        def run(i, text):
            d = Path(tmp) / str(i)
            d.mkdir()
            (d / "keep_trial.h").write_text(text, encoding="utf-8")
            (d / "t.cpp").write_text(FIXTURE, encoding="utf-8")
            subprocess.run([cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", str(d / "t.cpp"), "-o", str(d / "t")], check=True, timeout=60)
            r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=30)
            return r.returncode == 0 and "ok" in r.stdout, r.stdout
        good, said = run("good", head)
        if not good:
            raise SystemExit(said)
        for i, (what, old, new) in enumerate(broken):
            assert head.count(old) == 1, what
            if run(i, head.replace(old, new))[0]:
                raise SystemExit("not caught: " + what)
    read = lambda p: (ROOT / p).read_text(encoding="utf-8")
    assert int(re.search(r"kCounts = (\d+)", head).group(1)) == len(re.search(r"enum \{ (VCK_TAKES.*?), VCK_N \}", read("host/vcore_keep.h")).group(1).split(","))
    tick = read("gpu/vk/vk_replay.cpp")
    assert 'env_int("HOS_VCORE_KEEP", TRINITY_TEST_BUILD && TRINITY_TEST_KEEP ? 2 : 1)' in tick and "keep_cores_tick(took_ns, rule.playing);" in tick
    assert "SW(HOS_VCORE_KEEP," in read("gpu/vk/switches.def")
    print("PASS: a core kept and not, in turn, and %d broken variants caught" % len(broken))


if __name__ == "__main__":
    main()
