// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.9) RX_VK_LAYOUT_TRIAL: which of a PS5's cores the renderer's threads are best on, found out in play. The rule alone: tests/test_layout_trial.py.
//
// A title has logical processors 0 to 12: 0 to 7 share one half of the last cache (4 MB), 8 to 12 the other. The render thread has core 6 (10, 11) to itself, the thread that prepares
// draws core 5 (8, 9); the recorder and the game's threads go wherever there is room, in either half. Half of the render thread's time is waiting for memory (v1.4.8's samples), and how
// long a line takes hangs on which half it was last written in, so the layout may be worth more than any one of its functions. That cannot be worked out, only tried: in a view of many
// draws the layouts take turns of a second, there and back (0 1 2 2 1 0: a view that gets heavier weighs on all of them), and only whole rounds of one view count.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace mkwvk::layout_trial {

/// Where each may run: a bit a logical processor
struct Layout { uint64_t render, ahead, recorder, others; const char* name; };
inline constexpr std::array<Layout, 3> kLayouts{{
    {0x0C00, 0x0300, 0x13FF, 0x13FF, "as it is"},
    {0x0C00, 0x0300, 0x1300, 0x00FF, "the renderer's three threads alone in their half of the cache"},
    {0x00C0, 0x0030, 0x1F3F, 0x1F3F, "the render thread in the half most of the game's threads are in"},
}};

struct Trial {
    static constexpr int kTurn = 60, kSettle = 8, kRounds = 10;          // (presents a turn; those of them after a move that do not count)
    static constexpr double kDraws = 2800, kSpread = 0.25;               // (a view worth trying in; how far from the round's first turn a frame's draws may be)
    static constexpr std::array<int, 6> kOrder{0, 1, 2, 2, 1, 0};
    struct Sum { double draws = 0, render = 0, frames = 0, took = 0, late = 0; };   // (render, took: ms)
    std::array<Sum, 3> sums{};                                           // (of the whole rounds)
    int rounds = 0;
    enum What { kStay, kMove, kRound };                                  // (kRound: one more whole round is in; and the layout may have changed)
    int now = 0;                                                         // (the layout that is to be on)
    /// One more present: its draws, the render thread's work and the time since the last one, in ms. can: nothing else is being measured
    What present(double draws, double render, double took, bool can) {
        if (rounds >= kRounds) return kStay;
        if (step >= 0 && (!can || draws < kDraws || took > 100 || (first > 0 && std::fabs(draws - first) > kSpread * first))) return drop();
        if (step < 0) {
            seen = can && draws >= kDraws ? seen + 1 : 0;                // (a view that stays: half a second of it)
            if (seen < 30) return kStay;
            step = at = 0, seen = 0, round = {}, first = 0;
            return go(kOrder[0]);
        }
        if (at++ >= kSettle) {
            Sum& s = round[(size_t)now];
            s.draws += draws, s.render += render, s.frames++, s.took += took, s.late += took > 17.5;
            if (step == 0) first = s.draws / s.frames;
        }
        if (at < kTurn) return kStay;
        at = 0;
        if (++step < (int)kOrder.size()) return go(kOrder[(size_t)step]);
        for (size_t i = 0; i < sums.size(); i++)
            sums[i].draws += round[i].draws, sums[i].render += round[i].render, sums[i].frames += round[i].frames, sums[i].took += round[i].took, sums[i].late += round[i].late;
        rounds++, step = -1, now = 0;
        return kRound;
    }
    int say(char* out, size_t size) const {
        int n = std::snprintf(out, size, "%d rounds of %.0f draws a frame:", rounds, sums[0].frames ? sums[0].draws / sums[0].frames : 0.0);
        for (size_t i = 0; i < sums.size() && n > 0 && n < (int)size; i++) {
            const Sum& s = sums[i];
            if (s.frames > 0 && s.draws > 0)
                n += std::snprintf(out + n, size - (size_t)n, "%s %s: the render thread %.3f ms per 1,000 draws, %.2f ms a frame, %.1f %% late", i ? ";" : "", kLayouts[i].name, s.render / s.draws * 1000,
                                   s.took / s.frames, 100 * s.late / s.frames);
        }
        return n;
    }

private:
    What go(int to) { return now == to ? kStay : (now = to, kMove); }
    What drop() { return step = -1, seen = 0, at = 0, go(0); }
    std::array<Sum, 3> round{};
    int step = -1, at = 0, seen = 0;
    double first = 0;
};

}   // namespace mkwvk::layout_trial
