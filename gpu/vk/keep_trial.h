// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.1) HOS_VCORE_KEEP=2: a virtual core kept for the game's worker that left it (host/vcore_keep.h) and the cores given out as before, in turn, kTurn presents each, so
// that one run says which is better: the frames' lengths, how long the renderer waited for the game's word that a frame's data is there, and the waits for the cores. The seconds in which the
// game reads the next place while this one is drawn are counted apart, as a warp song falls there. What it said is in host/vcore_keep.h: better there, no difference else, so a build has the
// cores kept there (HOS_VCORE_KEEP=1). The rule alone: tests/test_keep_trial.py.
#pragma once
#include <cstdint>

namespace mkwvk::keep_trial {

constexpr int kCounts = 8;   // (host/vcore_keep.h VCK_N)
struct Side { int64_t frames = 0, ns = 0, late = 0, words = 0, word_ns = 0, count[kCounts] = {}; };
struct Trial {
    static constexpr int kTurn = 40, kSettle = 4;
    static constexpr int64_t kLateNs = 20'800'000;   // (a refresh and a quarter late)
    Side side[2][2];   // [the game reads the next place][0: as before, 1: kept]
    int now = 0, at = 0;
    /// One more present in play; words, word_ns, counts: all so far, of both ways. True: the other way from now on
    bool present(bool reading, int64_t took_ns, int64_t words, int64_t word_ns, const int64_t (&counts)[2][kCounts]) {
        const bool begins = reading && !reading_;
        if (at >= kSettle && !begins) {
            Side& s = side[reading][now];
            s.frames++, s.ns += took_ns, s.late += took_ns >= kLateNs, s.words += words - words_, s.word_ns += word_ns - word_ns_;
            for (int i = 0; i < kCounts; i++) s.count[i] += counts[now][i] - counts_[now][i];
        }
        reading_ = reading, words_ = words, word_ns_ = word_ns;
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < kCounts; i++) counts_[k][i] = counts[k][i];
        if (begins) {   // (each reading begins with the way that the last one did not)
            const int was = now;
            return at = 0, now = first_ ^= 1, now != was;
        }
        if (++at < kTurn) return false;
        return at = 0, now ^= 1, true;
    }
    /// Play stopped: the next present is not measured from here
    void rest() { at = 0, reading_ = false; }

private:
    bool reading_ = false;
    int first_ = 0;
    int64_t words_ = 0, word_ns_ = 0, counts_[2][kCounts] = {};
};

}   // namespace mkwvk::keep_trial
