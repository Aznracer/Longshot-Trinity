// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.7) RX_VK_PASS_TIMING_SELF: when the graphics chip's work is timed pass by pass (vk_gprof.h) without a setting. The rule alone: tests/test_pass_timing_self.py.
//
// RX_VK_PASS_TIMING times a whole session, from a line in the settings file. What it is wanted for is where the most is in view, for some seconds. So a session looks for that itself:
// once two counts of 120 presents in a row had many draws, the next 600 presents are timed by pass, the 600 after them by program too. Again where still more is in view, at most
// kMost times. Only the timestamps come on top, and draws go the way they went before
#pragma once
#include <algorithm>

namespace mkwvk::pass_timing {

struct Self {
    static constexpr int kMost = 3, kPresents = 600, kRest = 3600, kLevels = 2;   // (kRest: presents between two looks)
    static constexpr double kDraws = 3400, kMore = 1.07;                          // (from how many draws a frame on; and how many more than the look before for another)
    bool on = false;
    int level = 0;                  // (what a recording that begins now is timed by: 0 nothing, 1 passes, 2 programs too)
    int looks = 0;                  // (taken so far, the one under way among them)
    int may = kMost;                // (v1.4.9: how many at most)
    enum What : int { kNothing, kBegins, kNext, kLast };
    /// n more presents, of so many draws each. What it comes to: a look begins (kBegins); or what was timed is to be said, and the next level begins (kNext) or the look is over (kLast)
    What presents(int n, double draws) {
        if (!on) return kNothing;
        if (left > 0) {   // (being timed)
            if ((left -= n) <= 0) level = 0, draining = true;   // (the recordings that were timed are read as their turn comes again: by the next count all of them are)
            return kNothing;
        }
        if (draining) {
            draining = false;
            if (at < kLevels) return begin(at + 1), kNext;
            return at = 0, rest = kRest, kLast;
        }
        rest -= std::min(rest, n);
        const double want = most > 0 ? most * kMore : kDraws;
        const bool heavy = draws >= want && before >= want;
        before = draws;
        if (!heavy || rest > 0 || looks >= may) return kNothing;
        looks++, most = draws;
        return begin(1), kBegins;
    }

private:
    void begin(int l) { at = level = l, left = kPresents; }
    int left = 0, at = 0, rest = 0;
    bool draining = false;
    double before = 0, most = 0;
};

}   // namespace mkwvk::pass_timing
