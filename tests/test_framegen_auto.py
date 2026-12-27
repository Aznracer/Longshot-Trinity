"""Frame generation's Auto: a frame for each of the display's refreshes, at its place between the game's frames.

The real auto_cap, multiplier and auto_slots of gpu/vk/vk_framegen.cpp, with the display's refresh set by the fixture:
45 fps on 60 Hz gives one refresh to two game frames in three and two to the third (60 shown a second, three of four
made, at 3/4, 1/2 and 1/4), 60 fps on 60 Hz one refresh a frame at the game's own frame, also with the frames
some ms early or late (a refresh within a quarter period of a game frame shows it), faster than the display some
game frames none, 45 fps on 120 Hz 120 a second; the most a game frame may be given is the refresh over 30 fps (2 to
4), a timeline outside the interval starts again at the game's frame, and display_refresh_mhz is declared where
vk_main.cpp defines it (in the unnamed namespace the shared library linked with it undefined).
(Longshot Trinity v1.4.5) auto_catch_up: a display that is behind leaves made frames out. The real functions in a model of the game, its three sets, the display's thread and
the screen: a game at 60.00 on 119.88 Hz drifts a refresh every eight seconds and ends with three sets waiting, and one that could do 57 is held to less, unless frames go.
python -I -B tests/test_framegen_auto.py [--cxx g++]
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def block(text, marker):
    start = text.index(marker)
    end = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


PREFIX = r'''#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL:%d %s\n", __LINE__, #x); std::exit(1); } } while (0)
constexpr int kMaxMult = 8;
struct { int framegen = 1; } opts;
int framegen_now() { return opts.framegen; }   // (vk_framegen.cpp: the row's, as no DLSS FG top caps it here)
static int refresh_mhz = 60000;
int display_refresh_mhz() { return refresh_mhz; }
'''

MAIN = r'''
/* the game, its three sets, the display's thread and the screen */
struct Shown { double fps = 0, late_ms = 0, most_ms = 0, held_ms = 0; int out = 0, frames = 0; };   /* held: the render thread's waits for a set */
static Shown play(double cost_ms, double gpu_ms, double long_ms, bool catches, bool asks_gpu = true) {   /* long_ms: one frame's, after a minute; the minute after it counts */
    refresh_mhz = 119880;
    const int64_t period = (int64_t)(1e12 / refresh_mhz), ms = 1000000, cap = 16666667;
    const double real = 1e12 / 119880;   /* (the screen's own) */
    int64_t hand = 1000 * ms, free = hand, before = 0, next = 0, game_ns = 0, tick = hand, set_free[3] = {}, thread = 0, slot = 0, begin = 0, done = 0;
    double flips[3] = {};   /* (when the last presents were shown) */
    Shown r;
    int counted = 0;
    double late = 0;
    constexpr int kMinute = 60 * 60;
    for (int i = 0; i < 2 * kMinute; i++) {
        before = hand;
        const int64_t ready = free + (i == kMinute ? (int64_t)(long_ms * 1e6) : (int64_t)(cost_ms * 1e6 * (1 + 0.08 * ((i * 7919 % 13) - 6) / 6.0)));
        tick = std::max(tick + cap, ready - cap / 2);   /* (the game's cap) */
        hand = std::max(ready, tick), free = std::max(hand, set_free[i % 3]);   /* (handed over, then the render thread waits for a set of its three) */
        float t[kMaxMult];
        int64_t at[kMaxMult], due[kMaxMult];
        const int64_t d = hand - before;
        const bool gap = d > 100 * ms;
        if (!gap) game_ns = game_ns ? (game_ns * 7 + d) / 8 : d;
        int n;
        if (i && !gap) n = auto_slots(before, hand, period, next, t, at, auto_cap());
        else n = 1, t[0] = 1, at[0] = hand, next = hand + period;
        for (int k = 0; k < n; k++) due[k] = at[k] + game_ns;
        done = std::max(done, hand - (int64_t)(2 * ms)) + (int64_t)(gpu_ms * 1e6);
        const int64_t gpu = done;
        done = hand + 2 * ms > done ? hand : done - (int64_t)(gpu_ms * 1e6) + 2 * ms;   /* (the next frame's work begins where this one's allows) */
        /* the display's thread */
        int64_t now = std::max(thread, free);
        const int out = catches ? auto_catch_up(n, due, slot, period, now, !asks_gpu || gpu <= now) : 0;
        r.out += out;
        now = std::max(now, gpu);
        double on = 0;
        for (int k = out; k < n; k++) {
            int64_t go = std::max(catches ? fifo_slot(due[k], slot, period, now) : due[k], now);
            slot = go;
            now = std::max<int64_t>(go, (int64_t)flips[0]);   /* (room in the queue once the one three before it is shown) */
            if (now > slot + ms) slot = now;
            on = std::max(flips[2] + real, std::ceil((double)now / real) * real);
            flips[0] = flips[1], flips[1] = flips[2], flips[2] = on;
        }
        thread = set_free[i % 3] = now;
        if (i == kMinute) begin = hand, r.out = 0;
        if (i > kMinute) r.held_ms += (free - hand) / 1e6;
        if (i > kMinute && n) late += (on - (double)hand) / 1e6, r.most_ms = std::max(r.most_ms, (on - (double)hand) / 1e6), counted++, r.frames += n - out;
    }
    r.fps = (kMinute - 1) / ((double)(hand - begin) / 1e9), r.late_ms = late / counted;
    std::printf("  a frame in %.1f ms, the GPU %.0f ms behind, %s: %.2f frames a second, shown %.1f ms after the hand-over (%.1f at most), %d left out of %d, the render thread held %.0f ms\n", cost_ms, gpu_ms,
                !catches ? "as before" : "catching up", r.fps, r.late_ms, r.most_ms, r.out, r.out + r.frames, r.held_ms);
    return r;
}
/* a second of game frames at fps on a display at hz: the refreshes given, and the made ones' places */
struct Run { int shown = 0, made = 0, most = 0, none = 0; float min_t = 1, max_t = 0; };
static Run second(double fps, int hz, int64_t jitter = 0) {
    refresh_mhz = hz * 1000;
    const int64_t period = (int64_t)(1e12 / refresh_mhz), frame = (int64_t)(1e9 / fps);
    int64_t next = 0, last = 1000000000, steady = last;
    uint32_t seed = 12345;
    Run r;
    for (int i = 0; i < (int)fps; i++) {
        steady += frame;
        seed = seed * 1664525u + 1013904223u;
        const int64_t now = steady + (jitter ? (int64_t)(seed >> 8) % (2 * jitter + 1) - jitter : 0);
        float t[kMaxMult];
        int64_t at[kMaxMult];
        const int n = auto_slots(last, now, period, next, t, at, auto_cap());
        for (int k = 0; k < n; k++) {
            CHECK(t[k] > 0 && t[k] <= 1.0001f);
            CHECK(at[k] > last && at[k] <= now);
            if (k && t[k] <= 0.999f) CHECK(at[k] - at[k - 1] > period * 3 / 4 && at[k] - at[k - 1] < period * 5 / 4);   /* a refresh apart (the game frame: its own time) */
            if (t[k] <= 0.999f) r.made++, r.min_t = std::min(r.min_t, t[k]), r.max_t = std::max(r.max_t, t[k]);
        }
        r.shown += n, r.most = std::max(r.most, n), r.none += n == 0;
        last = now;
    }
    return r;
}
int main() {
    refresh_mhz = 60000;
    CHECK(auto_cap() == 2 && multiplier() == 2);
    Run r = second(45, 60);
    CHECK(r.shown >= 59 && r.shown <= 61);                   /* the display's 60, not 2x's 90 */
    CHECK(r.most == 2 && r.none == 0);
    CHECK(r.made >= 43 && r.made <= 46);                     /* three of four made */
    CHECK(r.min_t > 0.2f && r.max_t < 0.8f);                 /* at 1/4, 1/2, 3/4 */
    r = second(60, 60);
    CHECK(r.shown >= 59 && r.shown <= 61 && r.most == 1);    /* none made, or one a frame at most */
    for (int64_t j : {200000, 1000000, 2000000}) {             /* the game's frames come early or late (present jitter) */
        r = second(60, 60, j);
        CHECK(r.made == 0 && r.none == 0 && r.most == 1);     /* each game frame shown once, as itself */
        r = second(45, 60, j);
        CHECK(r.shown >= 58 && r.shown <= 62 && r.none == 0);
    }
    r = second(75, 60);
    CHECK(r.shown >= 59 && r.shown <= 61 && r.none > 0);     /* faster than the display: some frames given none */
    refresh_mhz = 120000;
    CHECK(auto_cap() == 4);
    r = second(45, 120);
    CHECK(r.shown >= 117 && r.shown <= 121 && r.most == 3);   /* (the first frame starts the timeline: one) */
    refresh_mhz = 240000;
    CHECK(auto_cap() == 4);                                  /* the most is 4, whatever the refresh */
    r = second(30, 240);
    CHECK(r.shown >= 117 && r.shown <= 121 && r.most == 4);  /* capped: 4 of the 8 refreshes a frame */
    refresh_mhz = 0;
    CHECK(auto_cap() == 2);                                  /* unknown: as 60 Hz */

    int64_t next = 5;                                        /* a timeline behind the interval (a hitch) */
    float t[kMaxMult];
    int64_t at[kMaxMult];
    CHECK(auto_slots(1000, 2000, 300, next, t, at, 4) == 1 && at[0] == 2000 && t[0] == 1.0f && next == 2300);
    CHECK(auto_slots(2000, 2000, 300, next, t, at, 4) == 0); /* no interval */

    {   /* the catch-up itself */
        const int64_t R = 8341675, now = 1000000000;
        const auto dues = [](int64_t first, int64_t step) { static int64_t d[4]; for (int k = 0; k < 4; k++) d[k] = first + k * step; return d; };
        CHECK(auto_catch_up(2, dues(now + 5000000, R), now - R, R, now, true) == 0);        /* in time */
        CHECK(auto_catch_up(2, dues(now - R + 1, R), now - R, R, now, true) == 0);          /* less than a refresh behind */
        CHECK(auto_catch_up(2, dues(now - R, R), now - R, R, now, true) == 1);              /* a refresh */
        CHECK(auto_catch_up(3, dues(now - 2 * R, R), now - R, R, now, true) == 2);
        CHECK(auto_catch_up(3, dues(now - 9 * R, R), now - R, R, now, true) == 2);          /* never the last */
        CHECK(auto_catch_up(1, dues(now - 9 * R, R), now - R, R, now, true) == 0 && auto_catch_up(0, dues(now, R), now, R, now, true) == 0);
        CHECK(auto_catch_up(3, dues(now - 9 * R, R), now - R, R, now, false) == 0);         /* the GPU is not done: it is what is waited for */
        CHECK(auto_catch_up(3, dues(now - 9 * R, R), now - R, 0, now, true) == 0);          /* no refresh known */
        CHECK(auto_catch_up(2, dues(now, R), now, R, now, true) == 1);                      /* the last one was given its time just now: the next refresh is one later */
        CHECK(auto_catch_up(2, dues(now - R + 1, R), 0, R, now, true) == 0);                /* nothing shown yet */
        const Shown was = play(13, 8, 13, false), is = play(13, 8, 13, true);               /* (a game at its cap) */
        CHECK(was.late_ms > 50 && was.held_ms > 1000 && is.late_ms < 32 && is.most_ms < 42 && is.fps > 59.9 && is.out < 25 && is.held_ms == 0);
        const Shown slow = play(13, 8, 60, false), quick = play(13, 8, 60, true);           /* (one long frame) */
        CHECK(slow.late_ms > 50 && slow.held_ms > 1000 && quick.late_ms < 32 && quick.fps > 59.9 && quick.held_ms == 0);
        const Shown gpu = play(20, 24, 20, true), all = play(20, 24, 20, true, false);        /* (the GPU is what it waits for: few go; a third would, were it not asked) */
        CHECK(gpu.out < 200 && all.out > 2000 && gpu.held_ms == 0);
    }

    opts.framegen = 3;
    CHECK(multiplier() == 3);                                /* a fixed setting is not Auto's */
    opts.framegen = 0;
    CHECK(multiplier() == 1);
    std::printf("PASS: Auto gives each of the display's refreshes a frame, and no more\n");
}
'''


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cxx", default="g++")
    a = p.parse_args()
    source = (ROOT / "gpu" / "vk" / "vk_framegen.cpp").read_text(encoding="utf-8")
    decl = source.index("int display_refresh_mhz();")
    if source.find("namespace {") < decl:
        raise SystemExit("display_refresh_mhz is declared in the unnamed namespace: vk_main.cpp's is another function")
    fixture = PREFIX + "\n".join(block(source, m) for m in ("int auto_cap()", "int multiplier()", "int auto_slots(", "int auto_catch_up(", "int64_t fifo_slot(")) + MAIN
    # (display_main asks it with the set's own times and whether the GPU is past the game's frame, and shows the last of them)
    take = source[source.index("const auto take = [&](Taken& s, const Job& j, int room, int left) {"):source.index("const auto take_early = [&]")]
    assert "auto_catch_up(s.shown, j.set->due, slot," in take and "vk_timeline_completed() >= j.value" in take and take.index("auto_catch_up(") < take.index("copy_up_to(s, room)")
    assert "return !first ? k : auto_timed ? first + k : fifo_pick(j.set->made + 1, shown, k);" in source and source.count("= s.pick(k);") == 2
    with tempfile.TemporaryDirectory(prefix="framegen-auto-") as tmp:
        cpp = Path(tmp) / "fixture.cpp"
        exe = Path(tmp) / "fixture"
        cpp.write_text(fixture, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
