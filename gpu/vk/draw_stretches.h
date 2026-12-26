// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v0.8.99) How much of a frame's recording could go to other cores: the runs of draws into the same targets with nothing between them that writes memory.
// Rekarina (hooxielooxie, GPL-3.0) cuts such stretches into chunks of about 64 draws, each recorded by a thread of its own, and its replay thread's frame went from 11.7 to
// 7.9 ms in Kokiri Forest on a PC; Longshot Oberon split the look-ups of single draws on a PS5 and lost 2.4 ms. Here they are only counted: how many draws are in long ones, how
// long they take, and what ends them. A clock read at a stretch's ends, not at its draws.
//
// No Vulkan: tests/test_draw_stretches.py
#pragma once
#include <cstdint>
#include <cstdio>

namespace mkwvk::draw_stretches {

enum Kind { kShadow, kDepth, kColour, kKinds };              // (depth alone into a square, depth alone otherwise, with colour)
enum End { kTargets, kUniform, kDispatch, kBarrier, kMesh, kCopy, kClear, kSignal, kOther, kEnds };
enum Size { kUnder16, kUnder64, kUnder256, kLong, kSizes };  // (draws)
inline const char* const kKindName[kKinds] = {"shadows", "depth alone", "with colour"};
inline const char* const kEndName[kEnds] = {"other targets", "a uniform update", "a dispatch", "a barrier", "a mesh or indirect draw", "a copy", "a clear", "a signal or wait", "other"};
inline Size size_of(uint32_t draws) { return draws < 16 ? kUnder16 : draws < 64 ? kUnder64 : draws < 256 ? kUnder256 : kLong; }

/// One way of telling where a stretch ends. The replay's thread alone
struct Meter {
    struct Sum { int64_t n = 0, draws = 0, ns = 0; };
    Sum sum[kKinds][kSizes]{};
    int64_t ends[kEnds]{}, end_draws[kEnds]{};
    uint64_t targets = 0;
    int64_t began = 0;
    uint32_t draws = 0;
    Kind kind = kColour;

    /// A plain draw comes: into these targets (a number for them). now: the clock, asked only where one begins
    template <class Now> void draw(uint64_t to, Kind k, Now now) {
        if (draws && to != targets) end(kTargets, now());
        if (!draws) began = now(), targets = to, kind = k;
        draws++;
    }
    /// Something that ends one: before it runs
    void end(End why, int64_t now) {
        if (!draws) return;
        Sum& s = sum[kind][size_of(draws)];
        s.n++, s.draws += draws, s.ns += now - began;
        ends[why]++, end_draws[why] += draws;
        draws = 0;
    }
    /// The lengths' line, and them from zero (a log line holds some 900 letters)
    int lengths(char* out, size_t size, double frames) {
        int n = 0;
        const auto add = [&](const char* f, auto... v) {
            if (n >= 0 && (size_t)n < size) n += snprintf(out + n, size - (size_t)n, f, v...);
        };
        for (int z = kLong; z >= 0; z--) {
            static const char* const what[kSizes] = {"under 16", "16 to 63", "64 to 255", "256 and more"};
            Sum all;
            for (const auto& k : sum) all.n += k[z].n, all.draws += k[z].draws, all.ns += k[z].ns;
            if (all.n) add("%s%s draws: %.1f with %.0f draws, %.2f ms (", n ? "; " : "", what[z], (double)all.n / frames, (double)all.draws / frames, (double)all.ns / 1e6 / frames);
            const char* between = "";
            for (int k = 0; k < kKinds; k++)
                if (sum[k][z].n) add("%s%s %.0f, %.2f ms", between, kKindName[k], (double)sum[k][z].draws / frames, (double)sum[k][z].ns / 1e6 / frames), between = ", ";
            if (all.n) add("%s", ")");
        }
        if (!n) add("%s", "none");
        for (auto& k : sum)
            for (auto& z : k) z = {};
        return n;
    }
    /// What ended them, and that from zero
    int ended(char* out, size_t size, double frames) {
        int n = 0;
        for (int e = 0; e < kEnds; e++) {
            if (ends[e] && n >= 0 && (size_t)n < size)
                n += snprintf(out + n, size - (size_t)n, "%s%s %.1f (%.0f draws)", n ? ", " : "", kEndName[e], (double)ends[e] / frames, (double)end_draws[e] / frames);
            ends[e] = end_draws[e] = 0;
        }
        if (!n) n = snprintf(out, size, "nothing");
        return n;
    }
};

}  // namespace mkwvk::draw_stretches
