// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.6.0) RX_VK_PLAY_CORES: where a PS5's threads run in play, and where while the game loads. The rule alone: tests/test_play_cores.py.
//
// A title has logical processors 0 to 12: 0 to 7 share one half of the last cache (4 MB), 8 to 12 the other. The render thread has core 6 (10, 11) to itself, the thread that prepares
// draws core 5 (8, 9). Until v1.5.0 the recorder and the game's threads went wherever there was room, in either half. v1.4.9 and v1.5.0 tried three layouts in turn, a second each, there
// and back, in views of 2,800 draws and more; ten rounds on a PS5 Pro, 3,681 draws a frame, 1,040 frames of each:
//   as it was                                               4.281 ms of the render thread's time for 1,000 draws, 21.5 % of the frames late
//   the renderer's three threads alone in their half        3.868                                                  15.7 %
//   the render thread in the half with the game's threads   4.234                                                  20.4 %
// The second had the render thread's least time in the sums after every round. It leaves the game's threads 8 processors of 11, so while the game loads, when many of them work and little is drawn, they
// have all of them as before.
//
// (v1.5.0) And a third for the seconds in which the game reads the next place while this one is still drawn: the effect of a warp song. Its two to four decompressing threads run beside
// the three the game may have at work (the Switch 2's cores, given up while one decompresses), so five to seven share the four cores of that half. In Kakariko the game's own word that a
// frame's data is there, which the last of its workers gives, came 11 ms after the renderer could have begun, where it is 1 ms else (v1.0.5's run and the first v1.5.0's): 43 to 49 fps for
// two seconds. There the decompressing has one core (0, 1: the first is where a system's interrupts go too) and the game's threads the three others, one for each that may be at work.
// Tried in turn with the layout of play, 40 presents each, over twelve such readings of one run (December 28, 2026): 7.8 % of the frames late with it and 8.4 % without, and in Kakariko,
// where it matters, 11.1 and 10.9. So it is not where the threads run, and the layout of play stays (RX_VK_PLAY_CORES=2: this one).
// The first v1.5.0 gave the game's main thread a core of its own instead, by a clock that said the render thread's time for it (host/posix/win32_posix.c GetThreadTimes): its workers had
// three cores with the decompressing, and 124 frames of 600 were late where 85 had been.
#pragma once
#include <cstdint>

namespace mkwvk::play_cores {

/// Where each may run: a bit a logical processor
struct Cores { uint64_t render, ahead, recorder, others, decoders; };
inline constexpr Cores kLoading{0x0C00, 0x0300, 0x13FF, 0x13FF, 0x13FF};
inline constexpr Cores kPlaying{0x0C00, 0x0300, 0x1300, 0x00FF, 0x00FF};
inline constexpr Cores kReading{0x0C00, 0x0300, 0x1300, 0x00FC, 0x0003};   // (v1.5.0: play, and the game decompresses much)

struct Rule {
    static constexpr int64_t kFew = 40, kMany = 200, kLongNs = 100'000'000;   // (draws in a frame, as frame_notes.h: of a black screen at most, of a place at least; and a frame of a load)
    static constexpr int kIn = 60, kOut = 10;                                 // (so many frames in a row of the one or the other)
    bool playing = false;
    /// One more present: its draws, and how long after the one before. True: playing has changed
    bool present(int64_t draws, int64_t took_ns) {
        const bool counts = playing ? draws < kFew : draws >= kMany && took_ns < kLongNs;
        run = counts ? run + 1 : 0;
        if (run < (playing ? kOut : kIn)) return false;
        return run = 0, playing = !playing, true;
    }

private:
    int run = 0;
};

/// (v1.5.0) Whether the game reads the next place while it plays: its threads' decompression, in all, over the last kOver presents. From a quarter of one core on; over once kAfter presents
/// in a row had less than a twentieth (every change moves a hundred threads: not for a texture or two)
struct Reading {
    static constexpr int kOver = 8, kAfter = 90;
    bool on = false;
    int64_t times = 0, presents = 0;   // (how often, and for how many presents in all)
    /// One more present, `took_ns` after the one before; decoding_ns: the time spent decompressing so far. True: `on` has changed
    bool present(bool playing, int64_t decoding_ns, int64_t took_ns) {
        const int64_t d = last_ ? decoding_ns - last_ : 0;
        last_ = decoding_ns ? decoding_ns : 1;
        busy_ += d - busy_n_[at_], took_ += took_ns - took_n_[at_];
        busy_n_[at_] = d, took_n_[at_] = took_ns, at_ = (at_ + 1) % kOver, seen_ += seen_ < kOver;
        if (!on) {
            if (!playing || seen_ < kOver || busy_ * 4 < took_) return false;
            return on = true, quiet_ = 0, times++, true;
        }
        presents++;
        quiet_ = busy_ * 20 < took_ ? quiet_ + 1 : 0;
        if (playing && quiet_ < kAfter) return false;
        return on = false, true;
    }

private:
    int64_t last_ = 0, busy_ = 0, took_ = 0, busy_n_[kOver] = {}, took_n_[kOver] = {};
    int at_ = 0, seen_ = 0, quiet_ = 0;
};

/// (a test build) The two layouts in turn while the game reads in play, kTurn presents each, so that one run says which is better: what each was like, the first kSettle after a change left out
struct Trial {
    static constexpr int kTurn = 40, kSettle = 4;
    static constexpr int64_t kLateNs = 20'800'000;   // (a refresh and a quarter late)
    struct Side { int64_t frames = 0, ns = 0, late = 0; } side[2];   // (0: as in play, 1: the decompressing on a core of its own)
    int now = 1, at = 0;
    /// A reading begins: the side that the last one did not begin with
    int begin() { return at = 0, now = first_ ^= 1; }
    /// One more present of it. True: the other side from now on
    bool present(int64_t took_ns) {
        if (at >= kSettle) side[now].frames++, side[now].ns += took_ns, side[now].late += took_ns >= kLateNs;
        if (++at < kTurn) return false;
        return at = 0, now ^= 1, true;
    }

private:
    int first_ = 0;
};

}   // namespace mkwvk::play_cores
