"""When the GPU's occlusion counts are believed (gpu/vk/occ_trust.h, vk_replay.cpp occ_collect and occ_room): no 0 in a menu or just after, none where
nearly every count of a look is 0, none before the chip's own count of a square came out right, and nothing read from the query pool on the PS5. The real
functions over test_vk_occlusion_queries.py's stand-ins, and with each rule broken. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from srccut import block
from test_vk_occlusion_queries import DRAW, FIXTURE, REPLAY, batch_code, guard_code, ring_code

MAIN = r"""
using occ_trust::Chip;
constexpr int64_t ms = 1'000'000;
// n things asked about at once, the first `hidden` of them hidden: their reports once the GPU is done (each at 0x10000 + 16 i)
void look(int n, int hidden) {
    NvnState none;
    begin(S, none);
    std::vector<uint32_t> all;
    std::vector<uint64_t> counts;
    for (int i = 0; i < n; i++) {
        reset();
        for (uint32_t q : draws(1)) all.push_back(q), counts.push_back(i < hidden ? 0 : 5);
        report(0x10000 + 16 * i, 100 + i);
    }
    occ_end_buffer(S);
    ran(all, counts);
    done_value = value++;
    occ_collect();
    occ_collect();   // (their queries reset)
    CHECK(occ_pending.empty());
}
int zeros(int n) {
    int z = 0;
    for (int i = 0; i < n; i++) z += guest[0x10000 + 16 * i] == 0;
    return z;
}
int main() {
    // ---- the rules alone
    CHECK(occ_trust::judge(true, 1024 * 1024) == Chip::kRight && occ_trust::judge(false, 1024 * 1024) == Chip::kWrong);
    CHECK(occ_trust::judge(true, 1024 * 1024 * 2 / 3) == Chip::kWrong && occ_trust::judge(true, 0) == Chip::kWrong && occ_trust::judge(true, 2 << 20) == Chip::kWrong);
    CHECK(occ_trust::units(1024 * 1024 * 2 / 3, 16) == 24 && occ_trust::units(1 << 19, 16) == 32 && occ_trust::units(0, 16) == 0 && occ_trust::units(1 << 20, 16) == 0);
    CHECK(occ_trust::nearly_all(32, 32) && occ_trust::nearly_all(97, 100) && !occ_trust::nearly_all(96, 100) && !occ_trust::nearly_all(31, 31));
    occ_trust::Hold h;
    CHECK(h.now(0, 10, 0, 0, 1500 * ms));                      // (no world drawn yet)
    CHECK(h.now(1000 * ms, 100, 100, 0, 1500 * ms));           // (in play, the menu's time not over)
    CHECK(!h.now(1500 * ms, 130, 130, 0, 1500 * ms));
    CHECK(!h.now(1520 * ms, 132, 130, 0, 1500 * ms));          // (two frames without the world: a frame made twice)
    CHECK(h.now(1540 * ms, 133, 130, 0, 1500 * ms));           // (a menu)
    CHECK(h.now(60000 * ms, 900, 130, 0, 1500 * ms));          // (a long one, looked at all the while)
    CHECK(h.now(61499 * ms, 901, 901, 0, 1500 * ms) && !h.now(61500 * ms, 902, 902, 0, 1500 * ms));
    CHECK(h.now(61600 * ms, 930, 930, 900, 1500 * ms) && h.now(63000 * ms, 931, 931, 900, 1500 * ms) && !h.now(63100 * ms, 940, 940, 900, 1500 * ms));   // (the wheel)
    // ---- in the ring
    occ_pool = (VkQueryPool)1;
    std::fill(host_mem.begin(), host_mem.end(), kOccUnread);
    look(40, 20);
    CHECK(zeros(40) == 20);                                    // (in play: half of them hidden, and left out)
    look(40, 39);
    CHECK(zeros(40) == 0 && occ_sum.all == 39);                // (nearly all: left visible)
    CHECK(guest[0x10000 + 16 * 39] == 5);                      // (what counts something is written all the same)
    look(20, 20);
    CHECK(zeros(20) == 20);                                    // (few: believed)
    presents_now += 10;                                        // (a menu: ten frames with no world)
    look(40, 20);
    CHECK(zeros(40) == 0 && occ_sum.menu == 20 && guest[0x10000 + 16 * 30] == 5);
    world_drawn_at = presents_now;
    look(40, 20);
    CHECK(zeros(40) == 0 && occ_sum.menu == 40);               // (just after)
    occ_hold.until = 0;                                        // (1.5 s later)
    look(40, 20);
    CHECK(zeros(40) == 20);
    // (a look that finds nothing to read still says the menu is up: its time would run out inside it)
    presents_now += 10;
    CHECK(occ_pending.empty());
    occ_collect();
    CHECK(occ_hold.until > 0);
    world_drawn_at = presents_now, occ_hold.until = 0;
    // ---- the chip's check: nothing asked before it came out right
    NvnState none;
    for (Chip c : {Chip::kUnknown, Chip::kWrong, Chip::kRight}) {
        occ_chip.is = c;
        begin(S, none);
        reset();
        CHECK(draws(1).size() == (c == Chip::kRight ? 1u : 0u) && occ_asks == (c == Chip::kRight));
        report(0x30000, 9);
        occ_end_buffer(S);
        CHECK(guest[0x30000] == 4096);
    }
    gpu_runs(), ran({(uint32_t)(S.occ_next - 1)}, {4});
    done_value = value++;
    occ_collect(), occ_collect();
    CHECK(guest[0x30000] == 4 && occ_pending.empty());
    // ---- copies: what a copy did not have is read from the pool, on the PS5 left visible at once
    occ_host = host_mem.data();
    begin(S, none);
    reset();
    auto q = draws(1);
    report(0x40000, 11);
    occ_end_buffer(S);
    occ_copy_part(cmd);
    gpu_copies();                                              // (its draw did not draw: never begun, the copy says so)
    done_value = value++;
    reads = 0;
    occ_collect();
#ifdef __PROSPERO__
    CHECK(reads == 0);
#else
    CHECK(reads == 1);
#endif
    CHECK(guest[0x40000] == 4096 && occ_pending.empty());
    std::puts("OK");
}
"""
# (what each broken version changes: the file's text, or the header's)
BROKEN = {
    "a 0 believed in a menu": ("if (!sum && (in_menu || too_many)) {", "if (!sum && too_many) {"),
    "a 0 believed with nearly all hidden": ("if (!sum && (in_menu || too_many)) {", "if (!sum && in_menu) {"),
    "what is seen held back too": ("if (!sum && (in_menu || too_many)) {", "if (in_menu || too_many) {"),
    "the menu looked for only with counts to read": ("    const bool in_menu = hold_ns", "    if (occ_pending.empty()) return;\n    const bool in_menu = hold_ns"),
    "asked before the chip's count is known": ("occ_chip.is == occ_trust::Chip::kRight", "occ_chip.is != occ_trust::Chip::kWrong"),
    "a wrong chip's counts used": ("occ_chip.is == occ_trust::Chip::kRight", "occ_chip.is != occ_trust::Chip::kUnknown"),
    "the pool read on the PS5": ("occ_host && occ_pool_reads() && o.value", "occ_host && o.value"),
}
HEADER_BROKEN = {
    "a count too big taken": ("counted && count == kSquare", "counted && count >= kSquare"),
    "an unfinished count taken": ("counted && count == kSquare", "count == kSquare"),
    "no time after a menu": ("return menu || now_ns < until;", "return menu;"),
    "the wheel not a menu": (" || (wheel && presents - wheel <= 30)", ""),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    replay, draw = REPLAY.read_text(encoding="utf-8"), DRAW.read_text(encoding="utf-8")
    header = (ROOT / "gpu/vk/occ_trust.h").read_text(encoding="utf-8")
    # where it is called: the square before the recording's own work, its answer before the first report is asked about
    begin = block(replay, "Recording& begin_recording(uint64_t value)")
    assert begin.index("draw_begin_recording(r.slot, r.cmd, value);") < begin.index("occ_chip_step(r.cmd, value);")
    step = block(replay, "void occ_chip_step(")
    assert step.index("if (completed() < occ_chip.value) return;") < step.index("vkGetQueryPoolResults(") < step.index("occ_square_free(")
    square = block(draw, "bool occ_draw_square(")
    order = [square.index(x) for x in ("vkCmdBeginRendering(", "vkCmdBeginQuery(", "vkCmdDraw(cmd, 3, 1, 0, 0);", "vkCmdEndQuery(", "vkCmdEndRendering(")]
    assert order == sorted(order) and "descriptors_disturbed();" in square and "bound().reset_keeping_index();" in square

    with tempfile.TemporaryDirectory(prefix="occ-trust-") as d:
        def run(ring, head, ps5):
            (Path(d) / "occ_trust.h").write_text(head, encoding="utf-8")
            fixture = FIXTURE[:FIXTURE.index("int main() {")] + MAIN
            code = fixture.replace("%RING%", ring).replace("%GUARD%", guard_code(draw)).replace("%BATCH%", batch_code(draw))
            src, exe = Path(d) / "t.cpp", Path(d) / ("t.exe" if sys.platform == "win32" else "t")
            src.write_text(code, encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", *(["-D__PROSPERO__"] if ps5 else []), "-I", d, str(src), "-o", str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            return r.returncode == 0 and r.stdout == "OK\n", r.stderr

        ring = ring_code(replay)
        for ps5 in (False, True):
            good, why = run(ring, header, ps5)
            assert good, why
        for what, (old, new) in BROKEN.items():
            assert ring.count(old) == 1, what
            assert not run(ring.replace(old, new), header, True)[0], "not caught: " + what
        for what, (old, new) in HEADER_BROKEN.items():
            assert header.count(old) == 1, what
            assert not run(ring, header.replace(old, new), True)[0], "not caught: " + what
    print("PASS: when the occlusion counts are believed, and %d broken variants caught" % (len(BROKEN) + len(HEADER_BROKEN)))


if __name__ == "__main__":
    main()
