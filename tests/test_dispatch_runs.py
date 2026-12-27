"""gpu/vk/dispatch_runs.h: a dispatch waits for the work before it, but for one of the same program right before it with no barrier of the game's between, both writing buffers alone. Over
random streams of dispatches, draws, copies, the game's barriers and command buffers, against a model that knows what each may have written; and the rule with one of its questions left
out is caught. No GPU, no game. Also where dispatch() asks it."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
BROKEN = {
    "other work between": ("now != epoch", "false"),
    "another command buffer": ("c != cmd || ", ""),
    "one that is not plain now": ("!plain || !prog", "!prog"),
    "one that was not plain before": ("prog = plain ? p : nullptr", "prog = p"),
    "another program": ("(mode == 1 && p == prog)", "mode == 1"),
    "a recording's first": ("mode = m, prog = nullptr;", "mode = m;"),
    "off": ("mode >= 2 || (mode == 1", "mode >= 2 || (mode >= 0"),
}
TEST = r"""
#include "dispatch_runs.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    std::mt19937 rng{7};
    const auto under = [&](unsigned n) { return (unsigned)(rng() % n); };
    int programs[6], buffers[3];
    int64_t beside[3] = {}, waited[3] = {};
    for (int mode = 0; mode < 3; mode++) {
        mkwvk::dispatch_runs::Runs r;
        r.begin(mode);
        uint64_t epoch = 100;
        const void* cmd = &buffers[0];
        // (the model: what the last thing recorded was, and whether it has been waited for)
        struct { const void *cmd, *prog; bool plain, dispatch; } last{nullptr, nullptr, false, false};
        for (int i = 0; i < 200000; i++) {
            const unsigned what = under(20);
            if (what < 14) {
                const int* const p = &programs[under(3) ? 0 : under(6)];
                const bool plain = p != &programs[5] && under(12) != 0;
                if (under(15) == 0) epoch++, last.dispatch = false;   // (its descriptors brought a texture over: a barrier)
                const bool may = mode && last.dispatch && last.plain && plain && last.cmd == cmd && (mode == 2 || last.prog == p);
                const bool on = r.goes_on(cmd, epoch, p, plain);
                CHECK(on == may);
                (on ? beside : waited)[mode]++;
                if (!on) epoch++;   // (the barrier)
                epoch++;            // (the dispatch)
                r.done(cmd, epoch, p, plain);
                last = {cmd, p, plain, true};
                if (under(10) == 0) epoch++, last.dispatch = false;   // (what the renderer adds after it)
            } else if (what < 17) {
                epoch++, last.dispatch = false;   // (a draw, a copy, or the game's barrier: each is recorded)
            } else if (what == 17) {
                cmd = &buffers[under(3)];
                if (under(2)) r.begin(mode), last.dispatch = false;   // (a recording of its own, or the uploads' beside it)
            }
        }
        CHECK(r.all == beside[mode] + waited[mode] && r.beside == beside[mode]);
        CHECK(mode ? r.others > 1000 : r.beside == 0);
    }
    CHECK(beside[1] > 5000 && beside[2] > beside[1]);
    printf("of 200,000: %lld beside the one before, %lld with other programs' too\nOK\n", (long long)beside[1], (long long)beside[2]);
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    text = (ROOT / "gpu/vk/dispatch_runs.h").read_text(encoding="utf-8")
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    f = block(draw, "void dispatch(VkCommandBuffer cmd, NvnState& s, uint32_t x, uint32_t y, uint32_t z, uint64_t indirect) {")
    # (asked after the descriptors, whose transitions are work; noted right after the dispatch itself, before what the renderer adds; and plain as the header says it)
    order = [f.index(w) for w in ("build_descriptors(s, p);", "const bool plain = !indirect && !sums && !p.stages.empty() && p.stages[0].info.image_descriptors.empty()",
                                  "if (work_since_barrier && !row.goes_on(cmd, work_epoch, &p, plain)) full_barrier(cmd, \"barrier (dispatch)\");", "vkCmdDispatch(cmd, x, y, z);",
                                  "row.done(cmd, work_epoch, &p, plain);", "the exposure's sums copied out", "sim_turf_sample_demand(cmd, s, p);")]
    assert order == sorted(order)
    assert "dispatch_runs_begin_recording();" in block(draw, "void draw_begin_recording(int slot, VkCommandBuffer cmd, uint64_t value) {")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    game = replay[replay.index("case NOP_BARRIER: {"):]
    game = game[:game.index("break;")]
    assert "if (!game_fragment_barrier(cmd, bits)) full_barrier(" in game, "a barrier of the game's is recorded, whatever it asks for"
    texture = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    assert "other_work_since_barrier || work_epoch == last_barrier_epoch) return false;" in block(texture, "bool game_fragment_barrier(VkCommandBuffer cmd, int32_t bits) {"), \
        "after a dispatch it is a whole one"

    def run(d, name, change=None):
        t = text
        if change:
            assert t.count(change[0]) == 1, "%s: %r is there %d times" % (name, change[0], t.count(change[0]))
            t = t.replace(*change)
        w = Path(d) / name
        w.mkdir()
        (w / "dispatch_runs.h").write_text(t, encoding="utf-8")
        (w / "t.cpp").write_text(TEST, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Wno-unused", str(w / "t.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), r.stdout + r.stderr
        missed = [n for i, (n, c) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, c).returncode == 0]
        assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: dispatches in a row, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
