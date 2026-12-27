#!/usr/bin/env python3
"""Where a submission's parts end by what the GPU still has (Longshot Trinity v0.8.77, RX_VK_PART_ADAPTIVE=5, from PC Longshot #3903):
vk_replay.cpp's maybe_split, part_need and feedback_index, cut and run over a stream of draws beside a GPU of the check's own. With the GPU out
of work the parts stay 120 draws long, with a backlog they grow as the ramp's did, and the GPU is asked once a part."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

CPP = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "gpu/vk/part_adaptive_fast.h"
#include "gpu/vk/part_plan.h"
using namespace mkwvk;
using VkCommandBuffer = int;
struct Recording { uint64_t part = 1; int adaptive_mode = 5; } rec0, *rec_cur = &rec0;
struct { std::atomic<bool> active{false}; std::atomic<uint64_t> mismatches{0}; } part_adaptive_check;
struct { int64_t at_pass_end = 0, ceiling = 0; } part_st;
struct { int device = 0; } dev;
constexpr int kMaxParts = 32, VK_SUCCESS = 0;
int rec_parts = 0, rec_timeline = 1, looks = 0;
int64_t part_work = 0;
uint64_t rec_seq = 0, backlog = 0;
std::atomic<uint64_t> rec_seq_sent{0};
bool part_end_wanted = false, threaded = true;
namespace rec { bool parts_wanted() { return threaded; } }
namespace vkx { int vkGetSemaphoreCounterValue(int, int, uint64_t* done) { return looks++, *done = (threaded ? rec_seq_sent.load() : rec_seq) - backlog, VK_SUCCESS; } }
bool dump_on() { return false; }
bool draw_pass_open() { return false; }
bool part_ends_before_draw() { return false; }
int part_adaptive_mode() { return 5; }
int64_t env_int(const char*, int64_t v) { return v; }
void logf(const char*, ...) {}
std::vector<int64_t> parts;
void split_part(VkCommandBuffer&) { parts.push_back(part_work), part_work = 0, rec_parts++, rec0.part++, rec_seq++, rec_seq_sent++; }
CUTS
std::vector<int64_t> submission(int draws, uint64_t left, int mode) {
    parts.clear(), rec_parts = 0, part_work = 0, looks = 0, backlog = left, rec0.adaptive_mode = mode, rec0.part += 2;
    VkCommandBuffer cmd = 0;
    for (int i = 0; i < draws; i++) maybe_split(cmd);
    return parts;
}
int main() {
    rec_seq = 100, rec_seq_sent = 100;
    using V = std::vector<int64_t>;
    int bad = 0;
    const auto want = [&](const char* what, const V& got, const V& w) { if (got != w) { bad++; printf("%s:", what); for (int64_t v : got) printf(" %lld", (long long)v); puts(""); } };
    for (const bool t : {true, false}) {
        threaded = t;
        want("the GPU out of work", submission(900, 0, 5), V{32, 120, 120, 120, 120, 120, 120, 120});
        if (looks != 6) bad++, printf("asked %d times\n", looks);   // (each of the eight parts but the first two)
        want("a backlog", submission(1500, 6, 5), V{32, 120, 240, 512, 512});
        want("three left", submission(900, 3, 5), V{32, 120, 240, 240, 240});
        want("the ramp", submission(1500, 0, 1), V{32, 120, 240, 512, 512});
        if (looks) bad++, puts("the ramp asked the GPU");
        want("fixed", submission(500, 0, 0), V{32, 120, 120, 120});
    }
    submission(32 + 120 * 40, 0, 5);
    if (parts.size() != kMaxParts - 1 || looks != kMaxParts - 3) bad++, printf("%zu parts, asked %d times\n", parts.size(), looks);
    puts(bad ? "FAIL" : "PASS: a part's length follows what the GPU still has, asked once a part");
    return bad != 0;
}
'''


def main():
    rp = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    # (part_plan.h's side of it, RX_VK_PART_PLAN: off here, tests/test_part_plan.py has it on)
    plan = rp[rp.index("struct {\n    part_plan::Plan plan;"):]
    plan = plan[:plan.index("} gs;\n") + 6]
    cut = plan + "\n".join(block(rp, m) for m in ("uint64_t gs_done() {", "int64_t gs_need(uint64_t part, int64_t min, int64_t max) {", "[[gnu::noinline]] bool gs_ends_part() {",
                                           "int feedback_index(uint64_t part, int parts) {",
                                           "[[gnu::always_inline]] inline int64_t part_need(int mode, int64_t first, int64_t min, int64_t max, bool ramp) {",
                                           "void maybe_split(VkCommandBuffer& cmd) {"))
    broken = {"the longest part whatever the GPU has": ("look ? feedback_index(rec_cur->part, rec_parts) : rec_parts", "rec_parts"),
              "submits made directly not counted": ("rec::parts_wanted() ? rec_seq_sent.load(std::memory_order_acquire) : rec_seq", "backlog")}
    with tempfile.TemporaryDirectory() as tmp:
        for name, change in [(None, None), *broken.items()]:
            text = cut
            if change:
                assert text.count(change[0]) == 1, name
                text = text.replace(*change)
            src, exe = Path(tmp) / "t.cpp", Path(tmp) / "t"
            src.write_text(CPP.replace("CUTS", text), encoding="utf-8")
            subprocess.run(["c++", "-std=c++20", "-O1", "-w", "-I", str(ROOT), str(src), "-o", str(exe)], check=True)
            p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            if name is None:
                print(p.stdout.strip())
            if (p.returncode == 0) != (name is None):
                raise SystemExit(f"FAIL: {name or 'as it is'}\n{p.stdout}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
