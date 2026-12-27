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
#pragma once
#include <cstdint>

namespace mkwvk::play_cores {

/// Where each may run: a bit a logical processor
struct Cores { uint64_t render, ahead, recorder, others; };
inline constexpr Cores kLoading{0x0C00, 0x0300, 0x13FF, 0x13FF};
inline constexpr Cores kPlaying{0x0C00, 0x0300, 0x1300, 0x00FF};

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

}   // namespace mkwvk::play_cores
