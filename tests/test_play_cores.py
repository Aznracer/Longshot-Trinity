"""Where a PS5's threads run in play and while the game loads (gpu/vk/play_cores.h, RX_VK_PLAY_CORES): the rule compiled as it is and driven with frames.

- both layouts within the 13 logical processors a title has, the render thread's core nobody else's in either; while loading as RX_VK_RENDER_CORE=6 with the helper on 5 has it, in
  play the renderer's three threads in the half of the cache with processors 8 to 12 and everyone else in the other;
- in play after a second of a place without a long frame; back after a few black frames, not for a cut of one or two, and not for a heavy or a light view;
- the renderer asks once a present, on the console alone, and only where the cores are the shipped ones.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = r"""
#include "play_cores.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using namespace mkwvk::play_cores;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
constexpr int64_t ms = 1'000'000;
int main() {
    for (const Cores& c : {kLoading, kPlaying, kReading}) {
        CHECK(__builtin_popcountll(c.render) == 2 && !(c.render & (c.ahead | c.others | c.recorder)) && !((c.render | c.ahead | c.recorder | c.others) & ~0x1fffull));
        CHECK(c.render == 3ull << 10 && c.ahead == 3ull << 8 && __builtin_popcountll(c.others) >= 6 && c.decoders && !(c.decoders & c.render) && !(c.decoders & ~0x1fffull));
    }
    CHECK(kLoading.others == (0x1fffull & ~kLoading.render) && kLoading.recorder == kLoading.others);
    CHECK(!((kPlaying.render | kPlaying.ahead | kPlaying.recorder) & 0xffull) && kPlaying.others == 0xffull);

    Rule r;
    for (int i = 0; i < 1000; i++) CHECK(!r.present(5, 17 * ms) && !r.playing);              // (a load, or the title before it)
    for (int i = 0; i < 1000; i++) CHECK(!r.present(4000, (i % 40 ? 17 : 150) * ms));        // (a place that still comes in)
    for (int i = 0; i < 1000; i++) CHECK(!r.present(100, 17 * ms) && !r.playing);
    for (int i = 0; i < 59; i++) CHECK(!r.present(900, 17 * ms));
    CHECK(r.present(900, 17 * ms) && r.playing);
    for (int i = 0; i < 5000; i++) CHECK(!r.present(i % 3 ? 5000 : 60, (i % 100 ? 17 : 400) * ms) && r.playing);   // (light views, heavy ones, a long frame)
    for (int i = 0; i < 1000; i++) CHECK(!r.present(i % 10 ? 0 : 3000, 17 * ms) && r.playing);                     // (cuts)
    CHECK(!r.present(3000, 17 * ms));
    for (int i = 0; i < 9; i++) CHECK(!r.present(6, 17 * ms));
    CHECK(r.present(6, 17 * ms) && !r.playing);
    for (int i = 0; i < 59; i++) CHECK(!r.present(200, 17 * ms));
    CHECK(r.present(200, 17 * ms) && r.playing);

    // the next place read in play: the decompressing on a core nobody of the game's has, all of it in the game's half
    CHECK(kPlaying.decoders == kPlaying.others && kLoading.decoders == kLoading.others);
    CHECK(kReading.decoders == 3 && !(kReading.decoders & kReading.others) && (kReading.decoders | kReading.others) == kPlaying.others && kReading.recorder == kPlaying.recorder);
    Reading d;
    int64_t spent = 0;
    CHECK(!d.present(true, spent, 17 * ms));
    for (int i = 0; i < 300; i++) CHECK(!d.present(true, spent += i % 60 ? 0 : 20 * ms, 17 * ms) && !d.on);   // (a texture or two a second)
    for (int i = 0; i < 300; i++) CHECK(!d.present(false, spent += 40 * ms, 17 * ms) && !d.on);                // (a load's black screen: not play)
    Reading w;
    for (int i = 0; i < 9; i++) w.present(true, spent, 17 * ms);
    int n = 0;
    while (!w.present(true, spent += 40 * ms, 17 * ms)) CHECK(++n < 4);
    CHECK(w.on && w.times == 1);
    for (int i = 0; i < 200; i++) CHECK(!w.present(true, spent += i % 40 < 20 ? 30 * ms : 0, 20 * ms) && w.on);   // (with short breaks)
    n = 0;
    while (!w.present(true, spent, 17 * ms)) CHECK(++n < 120);
    CHECK(!w.on && n >= 60 && w.presents > 200);
    while (!w.present(true, spent += 40 * ms, 17 * ms)) {}
    CHECK(w.on && w.present(false, spent, 17 * ms) && !w.on && w.times == 2);                                     // (the screen goes black: the load's own rule)

    // both ways in turn: the same number of frames each, the first after a change left out, each reading beginning with the other one
    Trial t;
    int began[2] = {};
    for (int k = 0; k < 4; k++) {
        began[t.begin()]++;
        for (int i = 0; i < 160; i++) {
            const int was = t.now;
            const bool turned = t.present(was ? 17 * ms : 25 * ms);
            CHECK(turned == (i % Trial::kTurn == Trial::kTurn - 1) && t.now == (was ^ (int)turned));
        }
    }
    CHECK(began[0] == 2 && began[1] == 2);
    CHECK(t.side[0].frames == 4 * 2 * (Trial::kTurn - Trial::kSettle) && t.side[1].frames == t.side[0].frames);
    CHECK(t.side[0].late == t.side[0].frames && !t.side[1].late && t.side[1].ns == t.side[1].frames * 17 * ms);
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
    posix = (ROOT / "host/posix/win32_posix.c").read_text(encoding="utf-8")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    for name in ("mkw_vk draws ahead", "mkw_vk recorder"):
        assert f'strcmp(t->name, "{name}")' in posix and f'L"{name}"' in replay, "a thread is looked for by another name than it has: " + name
    zstd = (ROOT / "host/hos_zstd.c").read_text(encoding="utf-8")
    assert zstd.count("__atomic_fetch_add(&zs_busy_ns, hos_now_ns() - began, __ATOMIC_RELAXED);") == 2, "a decompression that is not counted"
    # moved only with none of the game's cores in hand, and back before one is taken again
    assert zstd.count("moved = away && zs_core_begin();") == 2
    for call in zstd.split("zs_core_end(moved);\n")[1:]:
        assert call.lstrip().startswith("if (away) hos_vcore_back();"), "a core of the game's taken on the decompressing's"
    # the console's clock of another thread is its caller's: a thread says its own
    times = posix[posix.index("BOOL GetThreadTimes("):posix.index("DWORD SuspendThread(")]
    assert times.index("#ifdef __PROSPERO__") < times.index("cpu_ns") < times.index("#else") < times.index("pthread_getcpuclockid")
    assert replay.count("    play_cores_tick(took_ns, draws);\n") == 1
    tick = replay[replay.index("void play_cores_tick("):replay.index("void frame_notes_tick(")]
    assert 'env_on_or("RX_VK_PLAY_CORES", 1) && env_int("RX_VK_RENDER_CORE", 6) == 6' in tick and tick.index("#ifdef __PROSPERO__") < tick.index("hos_ps5_layout(")
    print("PASS: where the threads run, in play and while loading")


if __name__ == "__main__":
    main()
