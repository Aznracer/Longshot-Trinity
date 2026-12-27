"""gpu/vk/part_plan.h (Longshot Trinity v1.4.5, RX_VK_PART_PLAN): a frame's parts where the GPU sets the pace. A thread that records and a GPU that runs what it is given are
modelled here, with frames as Hyrule Field's: draws that cost the GPU little at first (the shadows) and much later (the scene). What the plan knows of the GPU's time comes to
what the draws cost; the GPU waits less than with the ramp of parts there was before; a part ends early only where the GPU sets the pace and holds enough to be worth it; and a
frame the recording thread holds up is cut as before. The hooks in vk_replay.cpp are checked by their text."""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

MODEL = r'''
#include "part_plan.h"
#include <cmath>
#include <cstdio>
#include <vector>
using namespace mkwvk::part_plan;
#define CHECK(x) do { if (!(x)) return std::printf("line %d: %s\n", __LINE__, #x), 1; } while (0)
struct Frame { int draws; double record, gpu_scale; };   // (ns a draw to record; the GPU's own: gpu())
double gpu(int at, const Frame& f) { return (at < 1200 ? 700.0 : at < 2600 ? 7800.0 : 2400.0) * f.gpu_scale; }
struct Run { double idle = 0, frame = 0; int most = 0; double parts = 0, early = 0, worst = 0; bool paced = false; };
/// mode 0: the ramp (32, 120, 240, then 512 draws); 1: the plan. A pass of the game's ends every 340 draws, but for the scene's, which goes on for 1,400
Run run(const Frame& f, int mode, int frames = 400) {
    Plan plan; Pace pace; Cut cut;
    std::vector<double> ends(1, 0.0);      // (when the GPU is through with recording n)
    double t = 0, gpu_at = 0; int64_t gpu_ns = 0, jobs = 0;
    uint64_t seq = 0; int slot = 0; std::vector<double> took(Plan::kSlots, 0.0); std::vector<bool> held(Plan::kSlots, false);
    Run r;
    for (int n = 0; n < frames; n++) {
        const double t0 = t; int parts = 0, part = 0, begun = 0; double part_ns = 0, idle = 0;
        const auto done = [&]() -> uint64_t { uint64_t d = seq; while (d && ends[d] > t) d--; return d; };
        const auto end = [&](int at) {
            t += 45e3;   // (a part's own cost)
            plan.sent((uint32_t)slot, ++seq);
            if (gpu_at < t) idle += t - gpu_at, gpu_at = t;
            gpu_at += part_ns + 30e3, ends.push_back(gpu_at), took[slot] = part_ns + 30e3, held[slot] = true;
            slot = (slot + 1) % 48;
            if (held[slot]) plan.took((uint32_t)slot, (int64_t)took[slot]), gpu_ns += (int64_t)took[slot], held[slot] = false;
            parts++, part = 0, part_ns = 0, begun = at + 1;
        };
        for (int at = 0; at < f.draws; at++) {
            t += f.record, part++, part_ns += gpu(at, f);
            const bool open = at < 1200 ? at % 340 != 339 : at < 2600 ? at != 2599 : at % 340 != 339;
            int need = parts == 0 ? 32 : parts == 1 ? 120 : parts == 2 ? 240 : 512;
            bool early = false;
            if (mode == 1) {
                plan.work();
                const float ahead = pace.gpu() && parts >= 2 && part >= 120 ? plan.ahead_ns(done()) : 0;
                if (pace.gpu() && parts >= 2 && part >= 120) need = ahead > 5e6f ? 512 : ahead > 2.5e6f ? 240 : 120;
                early = pace.gpu() && parts + 1 < 16 && cut.now(plan, done);
                if (early) { r.early++; if (part < 24) return r.worst = -1, r; }
            }
            if (parts + 1 < 32 && ((part >= need && (!open || part >= 512)) || early)) end(at);
        }
        plan.frame_end(), pace.present(gpu_ns, jobs);
        end(f.draws);
        jobs += (int64_t)(t - t0);
        if (n >= frames / 2) r.idle += idle, r.frame += t - t0, r.parts += parts, r.most = std::max(r.most, parts), r.paced |= pace.gpu();
        // (the game is let on once the GPU is 5 ms from the frame's end: the next frame is recorded then, while the GPU does the rest)
        t = std::max(t, gpu_at - 5e6);
        if (n < frames / 2) r.early = 0;
    }
    const double k = frames - frames / 2;
    r.idle /= k, r.parts /= k, r.early /= k;
    r.frame = gpu_at / frames;
    return r;
}
int main() {
    // what is known of a draw's place comes to what it costs
    {
        const Frame f{3200, 4300, 1.0};
        Plan p; uint64_t seq = 0;
        for (int n = 0; n < 60; n++) {
            int first = 0;
            for (int at = 0; at < f.draws; at++) {
                p.work();
                if ((at + n * 7) % 97 == 96 || at == f.draws - 1) {
                    double ns = 0;
                    for (int i = first; i <= at; i++) ns += gpu(i, f);
                    if (n == 59 && ns > 1) CHECK(std::fabs(p.part_ns() / ns - 1) < 0.35);
                    p.sent((uint32_t)(seq % 48), seq + 1), seq++, p.took((uint32_t)((seq - 1) % 48), (int64_t)ns), first = at + 1;
                }
            }
            p.frame_end();
        }
    }
    // what the GPU has left: the recordings it is not through with, the one it is at by half
    {
        Plan p;
        const auto part = [&](uint32_t slot, uint64_t seq, int n) { for (int i = 0; i < n; i++) p.work(); p.sent(slot, seq); };
        part(0, 1, 32), p.took(0, 3200000);
        p.frame_end();
        part(1, 2, 32), p.frame_end(), part(2, 3, 32), p.frame_end(), part(3, 4, 32);
        CHECK(std::fabs(p.ahead_ns(1) - 8.0e6f) < 1e3f);     // (half of one, and two)
        CHECK(std::fabs(p.ahead_ns(3) - 1.6e6f) < 1e3f);
        CHECK(p.ahead_ns(4) == 0);
        const float before = p.ahead_ns(1);
        p.took(1, 0), p.took(9, 5000000), p.took(1, 9000000);   // (0: not known, and said once; a slot that held nothing)
        CHECK(p.ahead_ns(1) == before);
        p.frame_end();
        for (int i = 0; i < 32; i++) p.work();
        CHECK(std::fabs(p.part_ns() - 3.2e6f) < 1e3f);
    }
    // draws that cost much: enough of them all the same, and asked one time in eight
    {
        Plan p; Cut c; int asked = 0, at = 0;
        for (int i = 0; i < 64; i++) p.work();
        p.sent(0, 1), p.took(0, 6400000), p.frame_end();
        while (at < 64 && !(p.work(), at++, c.now(p, [&] { return asked++, (uint64_t)1; }))) {}
        CHECK(at >= 24 && at <= 32 && asked == 1);
    }
    // the pace, with room between on and off
    {
        Pace p; int64_t g = 0, r = 0;
        const auto frames = [&](int n, double gpu_ms, double rec_ms) { for (int i = 0; i < n; i++) g += (int64_t)(gpu_ms * 1e6), r += (int64_t)(rec_ms * 1e6), p.present(g, r); return p.gpu(); };
        CHECK(!frames(60, 13.3, 12)); CHECK(frames(60, 14, 12)); CHECK(frames(60, 13.3, 12)); CHECK(!frames(60, 12.5, 12));
        CHECK(frames(60, 15, 15)); CHECK(frames(60, 15, 15.7)); CHECK(!frames(60, 15, 16.2)); CHECK(!frames(60, 15, 15.7));
    }
    const Frame field{3200, 4300, 1.18}, forest{4200, 4300, 0.72}, quiet{1500, 4300, 0.8};
    const Run was = run(field, 0), now = run(field, 1);
    std::printf("the field: the GPU waits %.2f ms a frame with the ramp (%.1f parts, %.2f ms a frame), %.2f with the plan (%.1f parts, %.1f of them early, %.2f ms)\n", was.idle / 1e6, was.parts, was.frame / 1e6,
                now.idle / 1e6, now.parts, now.early, now.frame / 1e6);
    CHECK(now.worst == 0 && now.paced && now.early > 0.5 && now.most <= 18);
    CHECK(now.idle < was.idle * 0.85 && now.frame < was.frame - 0.2e6);
    // the recording thread holds the frame up: as before
    const Run a = run(forest, 0), b = run(forest, 1);
    CHECK(!b.paced && b.early == 0 && std::fabs(a.frame / b.frame - 1) < 1e-6);
    const Run c = run(quiet, 0), d = run(quiet, 1);
    CHECK(!d.paced && d.early == 0 && std::fabs(c.frame / d.frame - 1) < 1e-6);
    return 0;
}
'''
BROKEN = {
    "a place's time not spread": ("const float each = (float)ns / (float)h.n;", "const float each = (float)ns;"),
    "the next frame goes on from the last": ("void frame_end() { at_ = 0; }", "void frame_end() {}"),
    "a slot's time counted twice": ("        of_[slot] = {};\n", ""),
    "what is done counts as left": ("for (uint64_t s = from + 1; s <= last_; s++)", "for (uint64_t s = 1; s <= last_; s++)"),
    "the one it is at counts whole": ("s == from + 1 ? o.ns * 0.5f : o.ns", "o.ns"),
    "no room between on and off": ("on_ ? g >= kGpuOff && r <= kReplayOff : ", "false ? false : "),
    "cut where the recording thread is behind": ("g >= kGpuOn && r <= kReplayOn", "g >= kGpuOn"),
    "a part of a few draws": ("p.part_n() < least", "false"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    head = (ROOT / "gpu/vk/part_plan.h").read_text(encoding="utf-8")

    def run(d, name, text):
        w = Path(d) / name
        w.mkdir()
        (w / "part_plan.h").write_text(text, encoding="utf-8")
        (w / "t.cpp").write_text(MODEL, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-w", "-I", str(w), str(w / "t.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good", head)
        print(r.stdout.strip())
        assert r.returncode == 0, "the plan"
        for i, (what, (old, new)) in enumerate(BROKEN.items()):
            assert head.count(old) == 1, what
            assert run(d, "b%d" % i, head.replace(old, new)).returncode, "not caught: " + what
    s = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")

    def order(*parts):
        at = 0
        for p in parts:
            at = s.find(p, at)
            assert at >= 0, p
            at += len(p)

    order("void gpu_time_collect(Recording& r) {", "gs.plan.took((uint32_t)r.slot, ns);")
    order("    r.adaptive_mode = adaptive_mode;\n    gs.on = part_plan_on();\n")
    order("seq = ++rec_seq;\n        gs.plan.sent((uint32_t)r.slot, seq);")
    order("void maybe_split(VkCommandBuffer& cmd) {", "const bool early = gs_ends_part();", "if ((++part_work < need && !early) || !rec_cur", "if (!ceiling && !early && draw_pass_open()) return;", "split_part(cmd);")
    order("memory_co_frame_end();", "gs.plan.frame_end(), gs.pace.present(st_gpu_ns, gs.jobs_ns);", "submit_recording(r);")
    assert len(re.findall(r"gs\.jobs_ns \+= took;", s)) == 3 == len(re.findall(r"bh_st\.job_ns\[[^\n]*\] \+= took", s))
    print("PASS: the parts' plan, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
