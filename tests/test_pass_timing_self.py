"""gpu/vk/pass_timing_self.h and vk_gprof.cpp (Longshot Trinity v1.4.7, RX_VK_PASS_TIMING_SELF): a session times the graphics chip's passes by itself where the most is in view, for 1,200
presents, at most three times, and the rest of it takes no timestamp. The rule by itself, then the renderer's own file over a stand-in GPU that knows what each pass took: the reports say
that, by pass and then by program too. Variants with a rule left out are caught. No GPU, no game."""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
INTERNAL = r'''#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "compat/longshot_env.h"
using VkCommandBuffer = uint64_t; using VkQueryPool = uint64_t; using VkResult = int; using VkDevice = int;
#define VK_NULL_HANDLE 0
enum { VK_SUCCESS = 0, VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO = 1, VK_QUERY_TYPE_TIMESTAMP = 2, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT = 1, VK_QUERY_RESULT_64_BIT = 1 };
struct VkQueryPoolCreateInfo { int sType; const void* pNext = nullptr; int flags = 0, queryType = 0; uint32_t queryCount = 0; };
VkResult vkCreateQueryPool(VkDevice, const VkQueryPoolCreateInfo*, const void*, VkQueryPool*);
VkResult vkGetQueryPoolResults(VkDevice, VkQueryPool, uint32_t, uint32_t, size_t, void*, uint64_t, int);
void vkCmdWriteTimestamp2(VkCommandBuffer, int, VkQueryPool, uint32_t);
namespace mkwvk {
struct Dev { VkDevice device = 1; struct { struct { float timestampPeriod = 10; } limits; } props; };
extern Dev dev;
void logf(const char* f, ...);
namespace rec { void rx_vkCmdResetQueryPool(VkCommandBuffer, VkQueryPool, uint32_t, uint32_t); }
}
'''
WORK = r'''#pragma once
#include "vk_internal.h"
namespace mkwvk { bool gprof_glue_on(); struct GprofGlue { VkCommandBuffer cmd; const char* label; bool on = false; GprofGlue(VkCommandBuffer c, const char* l); ~GprofGlue(); }; }
'''
FIXTURE = r'''
#define __PROSPERO__ 1
#include "vk_gprof.cpp"
#include <memory>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using mkwvk::pass_timing::Self;
static std::string said;
namespace mkwvk {
Dev dev;
void logf(const char* f, ...) { char b[1000]; va_list v; va_start(v, f); vsnprintf(b, sizeof b, f, v); va_end(v); said += b, said += '\n'; }
}
// the stand-in: a clock of 10 ns, what each query holds (0: reset), and which were written since
static uint64_t now = 1000, held[48 * 2 * 2048];
static int64_t stamps = 0;
VkResult vkCreateQueryPool(VkDevice, const VkQueryPoolCreateInfo* i, const void*, VkQueryPool* p) { CHECK(i->queryCount <= std::size(held)); return *p = 7, VK_SUCCESS; }
VkResult vkGetQueryPoolResults(VkDevice, VkQueryPool p, uint32_t first, uint32_t n, size_t, void* to, uint64_t, int) {
    CHECK(p == 7);
    for (uint32_t i = 0; i < n; i++) { CHECK(held[first + i]); ((uint64_t*)to)[i] = held[first + i]; }
    return VK_SUCCESS;
}
void vkCmdWriteTimestamp2(VkCommandBuffer, int, VkQueryPool p, uint32_t q) { CHECK(p == 7 && !held[q]); held[q] = now, stamps++; }
void mkwvk::rec::rx_vkCmdResetQueryPool(VkCommandBuffer, VkQueryPool p, uint32_t first, uint32_t n) { CHECK(p == 7); memset(held + first, 0, n * 8); }

// ---- the rule ----
static void the_rule() {
    Self s;
    for (int i = 0; i < 100; i++) CHECK(s.presents(120, 9000) == Self::kNothing && s.level == 0);   // (off)
    s.on = true;
    const auto look = [&](double draws) {   // (from its beginning on: 600 presents by pass, 600 by program too, each read a count after)
        CHECK(s.level == 1);
        for (int i = 0; i < 5; i++) CHECK(s.level == 1 && s.presents(120, i % 2 ? draws : 100) == Self::kNothing);
        CHECK(s.level == 0 && s.presents(120, draws) == Self::kNext && s.level == 2);
        for (int i = 0; i < 5; i++) CHECK(s.level == 2 && s.presents(120, 100) == Self::kNothing);
        CHECK(s.level == 0 && s.presents(120, draws) == Self::kLast && s.level == 0);
    };
    const auto none = [&](double draws, int counts) { for (int i = 0; i < counts; i++) CHECK(s.presents(120, draws) == Self::kNothing && s.level == 0); };
    none(3399, 50), none(3500, 1), none(200, 1), none(3500, 1);   // (few; many for one count alone)
    CHECK(s.presents(120, 3500) == Self::kBegins);
    look(3500), none(4500, 29);                                   // (a rest between two)
    CHECK(s.presents(120, 4500) == Self::kBegins);
    look(4500), none(4600, 100), none(4500 * 1.07 - 1, 50);       // (only for more than before)
    none(5000, 1);
    CHECK(s.presents(120, 5000) == Self::kBegins);
    look(5000), none(9000, 200);                                  // (three are enough)
    CHECK(s.looks == 3);
    Self once;                                                    // (and one, where one is asked for)
    once.on = true, once.may = 1;
    int begun = 0;
    for (int i = 0; i < 400; i++) begun += once.presents(120, 4000 + i * 100) == Self::kBegins;
    CHECK(begun == 1 && once.looks == 1);
}

// ---- a session: frames of three recordings, each of a pass of two programs and one of its own ----
static int slot = 0;
static void recording(int k) {
    const VkCommandBuffer cmd = 100 + slot, up = 200 + slot;
    mkwvk::gprof_collect(slot);
    mkwvk::gprof_next();
    const bool timed = mkwvk::gprof_on();
    mkwvk::gprof_begin_recording(slot, cmd, up);
    now += 50;
    mkwvk::gprof_begin(cmd);
    mkwvk::gprof_run(cmd, 0xaa), now += 10000;   // (0.1 ms)
    mkwvk::gprof_run(cmd, 0xaa), now += 10000;
    mkwvk::gprof_run(cmd, 0xbb), now += 30000;
    if (mkwvk::gprof_on()) mkwvk::gprof_end(cmd, "pass big", 3);
    { mkwvk::GprofSpan b(cmd, "barrier x"); now += 1000; }
    { mkwvk::GprofSpan b(up, "copy y"); now += 2000; }
    CHECK(timed == mkwvk::gprof_on());
    mkwvk::gprof_submitted(slot, k == 0);   // (the upload one goes out once a frame)
    slot = (slot + 1) % 48;
}
static int64_t frames(int n, double draws) {
    const int64_t was = stamps;
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < 3; k++) recording(k);
        static int fps = 0;
        if (++fps == 120) fps = 0, mkwvk::gprof_report(120), mkwvk::gprof_self(120, draws);
    }
    return stamps - was;
}
static int count(const char* what) { int n = 0; for (size_t at = 0; (at = said.find(what, at)) != std::string::npos; at++) n++; return n; }
int main(int argc, char** argv) {
    if (argc > 1) {   // (RX_VK_PASS_TIMING=1: all of a session, and no looks of its own)
        CHECK(frames(1200, 5000) > 1200 * 3 * 4);
        CHECK(count("vk: GPU pass timing on (RX_VK_PASS_TIMING=1)") == 1 && count("vk: GPU pass timing, 600 presents") == 2 && count("timed now") == 0 && count("prog ") == 0);
        return 0;
    }
    the_rule();
    CHECK(frames(1200, 1000) == 0 && said.empty());
    CHECK(frames(240, 4000) == 0 && count("vk: the passes are timed now, 1 of at most 1 looks") == 1);
    const int64_t one = frames(600, 4000);
    CHECK(one == 600 * 3 * 6);
    CHECK(count("vk: GPU pass timing, ") == 0 && frames(120, 4000) == 0 && count("vk: GPU pass timing, 600 presents") == 1);
    // (three a frame of 0.5 ms each; and the upload one's, sent once a frame)
    CHECK(count("m   1.500 ms     3.0 x    500.0 us       9.0 items    0.00 MB  pass big") == 1);
    CHECK(count("m   0.030 ms     3.0 x     10.0 us       3.0 items    0.00 MB  barrier x") == 1);
    CHECK(count("u   0.020 ms     1.0 x     20.0 us       1.0 items    0.00 MB  copy y") == 1 && count("prog ") == 0);
    CHECK(frames(600, 4000) == 600 * 3 * 8);   // (one more where each program's draws begin)
    CHECK(frames(120, 4000) == 0 && count("vk: GPU pass timing, 600 presents") == 2 && count("timed no more") == 1);
    CHECK(count("m   1.500 ms     3.0 x    500.0 us       9.0 items    0.00 MB  pass big") == 2);
    CHECK(count("0.600 ms     3.0 runs    200.0 us a run       6.0 draws  100.00 us a draw  prog 00000000000000aa") == 1);
    CHECK(count("0.900 ms     3.0 runs    300.0 us a run       3.0 draws  300.00 us a draw  prog 00000000000000bb") == 1);
    CHECK(frames(2400, 1000) == 0 && count("timed now") == 1);
    return 0;
}
'''
BROKEN = {
    "one count is enough": ("pass_timing_self.h", "draws >= want && before >= want", "draws >= want"),
    "no rest": ("pass_timing_self.h", "!heavy || rest > 0 || ", "!heavy || "),
    "as many again": ("pass_timing_self.h", "most > 0 ? most * kMore : kDraws", "kDraws"),
    "no end to it": ("pass_timing_self.h", " || looks >= may) return", ") return"),
    "read before the last are done": ("pass_timing_self.h", "level = 0, draining = true;", "draining = true;"),
    "by pass alone": ("pass_timing_self.h", "if (at < kLevels) return", "if (false) return"),
    "decided in the middle": ("vk_gprof.cpp", "    now_level = set_level() ? set_level() : self.level;\n", ""),
    "a recording not timed": ("vk_gprof.cpp", "return void(cur = -1);", "return;"),
    "both ways at once": ("vk_gprof.cpp", ", normal) && !set_level();", ", normal);"),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "g++")
    a = ap.parse_args()
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    begin = replay[replay.index("Recording& begin_recording(uint64_t value) {"):]
    begin = begin[:begin.index("\n}\n")]
    assert begin.index("gprof_collect(r.slot);") < begin.index("gprof_next();") < begin.index("gprof_on()") < begin.index("gprof_begin_recording("), "what holds for a recording is known before it begins"
    assert "gprof_report(120);\n        gprof_self(120, (d - l_d) / 120.0);" in replay

    def run(d, name, change=None):
        w = Path(d) / name / "gpu" / "vk"
        (w / "compat").mkdir(parents=True)
        (w.parents[1] / "host").mkdir()
        (w.parents[1] / "host" / "test_build.h").write_text("#define TRINITY_TEST_BUILD 1\n#define TRINITY_TEST_LOOKS 1\n", encoding="utf-8")
        for f in ("vk_gprof.cpp", "vk_gprof.h", "pass_timing_self.h", "compat/longshot_env.h"):
            text = (ROOT / "gpu/vk" / f).read_text(encoding="utf-8")
            if change and change[0] == f:
                assert text.count(change[1]) == 1, "%s: %r is there %d times" % (name, change[1], text.count(change[1]))
                text = text.replace(change[1], change[2])
            (w / f).write_text(text, encoding="utf-8")
        (w / "vk_internal.h").write_text(INTERNAL, encoding="utf-8")
        (w / "vk_work.h").write_text(WORK, encoding="utf-8")
        (w / "t.cpp").write_text(FIXTURE, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-Wno-unused", str(w / "t.cpp"), "-o", str(w / "t")], check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("RX_VK_")}
        r = subprocess.run([str(w / "t")], capture_output=True, text=True, env=env)
        if r.returncode:
            return r
        return subprocess.run([str(w / "t"), "set"], capture_output=True, text=True, env=dict(env, RX_VK_PASS_TIMING="1"))

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        assert r.returncode == 0, r.stdout + r.stderr
        missed = [name for i, (name, change) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, change).returncode == 0]
        assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: a session's own look at the passes, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
