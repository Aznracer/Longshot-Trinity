"""Which render conditions are on a samples-passed count that was written here (gpu/vk/occ_words.h, vk_replay.cpp NOP_RENDER_COND and NOP_REPORT_COUNTER): read by the replay thread, never
sent to the GPU however often they change, and nothing drawn under a 0; a clear flag's (Hyrule Field's clouds) goes by the GPU as before. The real lines over stand-ins, and with each
rule broken. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from srccut import between, block  # noqa: E402

MAIN = r"""
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <unordered_map>
#include "occ_words.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
using namespace mkwvk;
static int64_t presents_now = 1000;
static int mode_now = 1, sent = 0, others_calls = 0;
static bool env_on_or(const char*, int d) { return d != 0; }
static int cond_gpu_mode() { return mode_now; }
static bool cond_differs(uint64_t) { return false; }
//FUNCTIONS
struct State { bool render_enabled = true; };
struct CondSt { bool cpu; };
static CondSt cond_state_;
static CondSt& cond_state(State&) { return cond_state_; }
static bool cond_gpu_eval(int, State&, uint64_t, int, bool, uint64_t) { return sent++, true; }
static std::map<uint64_t, uint64_t> guest;
// the condition as the replay takes it: true when what is under it is recorded
static bool condition(uint64_t addr) {
    State s;
    const int cmd = 0;
    const bool always = false;
    struct { uint64_t addr; int mode; int snapped; } r{addr, 1, 0};
    s.render_enabled = guest[addr] != guest[addr + 16];
//COND
    return s.render_enabled;
}
static void report(uint64_t addr, bool samples, uint64_t value) {
    struct { uint64_t addr; } c{addr};
    const bool flag_written = false;
    guest[addr] = value;
//REPORT
}
int main() {
    // things asked about each frame, every other one hidden, now and then the other way round
    constexpr uint64_t kAt = 0x42f700000;
    int recorded = 0, asked = 0;
    for (int f = 0; f < 5000; f++, presents_now++)
        for (int i = 0; i < 40; i++) {
            const uint64_t a = kAt + 32ull * 131 * i;
            const bool seen = (i + f / 100) & 1;
            report(a, true, 4096);
            guest[a] = seen ? 77 : 0;   // (its count, known a little later)
            asked++;
            const bool on = condition(a);
            CHECK(on == seen);
            recorded += on;
        }
    CHECK(sent == 0 && recorded == asked / 2 && st_cond_counts[0] == asked && st_cond_counts[1] == asked - recorded);
    // the count is the second of the two words
    for (int f = 0; f < 40; f++, presents_now++) {
        report(kAt + 0x3f0, true, 4096), guest[kAt + 0x3f0] = f & 1, guest[kAt + 0x3e0] = 0;
        CHECK(condition(kAt + 0x3e0) == bool(f & 1) && sent == 0);
    }
    // a clear flag: the CPU sets it, a timestamp's report resets it, and it goes by the GPU once it changed
    constexpr uint64_t kFlag = 0x40d163b80;
    for (int f = 0; f < 50; f++, presents_now++) {
        guest[kFlag] = f & 1;
        condition(kFlag);
        report(kFlag, false, 0);
    }
    CHECK(sent > 45);
    // ... in the page of a count too, and where a count was once
    sent = 0;
    report(kFlag + 0x100, true, 4096);
    report(kFlag, true, 4096), report(kFlag, false, 0);
    for (int f = 0; f < 50; f++, presents_now++) guest[kFlag] = f & 1, condition(kFlag);
    CHECK(sent == 50);
    // memory no count was written in for long is something else's by now
    sent = 0;
    report(kAt, true, 4096);
    presents_now += 601;
    for (int f = 0; f < 40; f++) guest[kAt] = f & 1, condition(kAt);
    CHECK(sent >= 39);
    report(kAt + 32, true, 4096);   // (a new count in the page brings none of the old ones back)
    sent = 0, guest[kAt] ^= 1, condition(kAt);
    CHECK(sent == 1);
    // two pages in one place: the later one's count is known, the earlier one's goes the old way and is never taken for it
    OccWords w;
    uint64_t other = 0;
    for (uint64_t p = 1; !other; p++) if (OccWords::place((kAt >> 14) + p) == OccWords::place(kAt >> 14)) other = kAt + (p << 14);
    w.mark(kAt, 5), w.mark(other, 6);
    CHECK(w.holds(other, 6) && !w.holds(kAt, 6) && !w.holds(other + 16, 6) && !w.holds(other + 8, 6));
    w.forget(kAt);
    CHECK(w.holds(other, 6));
    // RX_VK_COND_GPU=2 (test): every one by the GPU
    mode_now = 2, sent = 0;
    report(kAt, true, 4096), condition(kAt);
    CHECK(sent == 1);
    puts("OK");
}
"""
BROKEN = {
    "counts by the GPU like the others": ("return on && cond_gpu_mode() < 2 && occ_words.decides(addr, presents_now);", "return false;"),
    "every condition by the CPU": ("return on && cond_gpu_mode() < 2 && occ_words.decides(addr, presents_now);", "return true;"),
    "any report a count": ("if (samples && !flag_written) occ_words.mark", "if (!flag_written) occ_words.mark"),
    "a flag where a count was": ("else occ_words.forget(c.addr);", ""),
}
HEADER_BROKEN = {
    "a page's age not looked at": ("p.page == addr >> kShift && now - p.at <= kLife && (addr & 15) == 0", "p.page == addr >> kShift && (addr & 15) == 0"),
    "an old page's counts kept": ("if (p.page != page || now - p.at > kLife) p.page", "if (p.page != page) p.page"),
    "another page's counts taken": ("return p.page == addr >> kShift && now", "return now"),
    "another page's count forgotten": ("        if (p.page != addr >> kShift) return;\n", ""),
    "the second word not looked at": ("return holds(addr, now) || holds(addr + 16, now);", "return holds(addr, now);"),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    header = (ROOT / "gpu/vk/occ_words.h").read_text(encoding="utf-8")
    functions = between(replay, "OccWords occ_words;", "/// (Longshot Trinity) whether the render condition") + block(replay, "bool cond_wanted_on_gpu(")
    cond = between(replay, "                if (!always && !r.snapped && cond_on_a_count(r.addr))", "            }\n            if (dump_on())")
    assert cond.rstrip().endswith("s.render_enabled = true;"), cond
    marks = between(replay, "            if (samples && !flag_written) occ_words.mark(", "            // (longshot) the GPU's count over it once")
    code = MAIN.replace("//FUNCTIONS", functions).replace("//COND", cond).replace("//REPORT", marks)

    with tempfile.TemporaryDirectory(prefix="occ-words-") as d:
        def run(text, head):
            (Path(d) / "occ_words.h").write_text(head, encoding="utf-8")
            src, exe = Path(d) / "t.cpp", Path(d) / ("t.exe" if sys.platform == "win32" else "t")
            src.write_text(text, encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", d, str(src), "-o", str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            return r.returncode == 0 and r.stdout == "OK\n", r.stderr

        good, why = run(code, header)
        assert good, why
        for what, (old, new) in BROKEN.items():
            assert code.count(old) == 1, what
            assert not run(code.replace(old, new), header)[0], "not caught: " + what
        for what, (old, new) in HEADER_BROKEN.items():
            assert header.count(old) == 1, what
            assert not run(code, header.replace(old, new))[0], "not caught: " + what
    print("PASS: conditions on what is hidden are read where they were counted, and %d broken variants caught" % (len(BROKEN) + len(HEADER_BROKEN)))


if __name__ == "__main__":
    main()
