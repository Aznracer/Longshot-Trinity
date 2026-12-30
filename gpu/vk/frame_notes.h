// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.2.0) What the log says of a load and of the long frames after it.
// A warp fades to black, and while the place behind it loads the game draws a handful of things a frame (5 to 7 in OoT, against 800 and more in a place).
// A load is such a stretch; how long it was, and how the first ten seconds of the new place ran, is one line. A long frame in play is a line of its own, with
// what the render thread and the game's main thread did meanwhile: the stutters no other line gave a reason for. vk_replay.cpp status_tick feeds it once a present.
//
// No Vulkan: tests/test_frame_notes.py
#pragma once
#include <algorithm>
#include <cstdint>

namespace mkwvk::frame_notes {

constexpr int64_t kFew = 40, kMany = 200;             // (draws in a frame: of a black screen at most; of a place at least)
constexpr int64_t kLoadNs = 700'000'000;              // (a stretch shorter than this is a cut, not a load)
constexpr int64_t kWatchNs = 10'000'000'000;          // (how long a new place is watched)
constexpr int64_t kLongNs = 33'000'000;

struct Loads {
    int64_t black_from = 0;     // (since when nearly nothing is drawn; 0: it is not so)
    int64_t arrived = 0;        // (when the place came; 0: none watched)
    int64_t load_ns = 0, first_ns = 0, longest_ns = 0;
    int64_t frames = 0, longs = 0;
    enum What { kNothing, kArrived, kWatched };

    /// A frame came at `now`, `took` after the one before, of so many draws. kArrived: the first of a place (load_ns, first_ns: how long that frame was);
    /// kWatched: ten seconds of it are over, or another load began in them (longest_ns, longs, frames: the frames after its first)
    What frame(int64_t now, int64_t took, int64_t draws) {
        if (draws < kFew) {
            if (!black_from) black_from = now;
            if (arrived) return arrived = 0, kWatched;
            return kNothing;
        }
        if (black_from && draws >= kMany) {
            const int64_t was = now - black_from;
            black_from = 0;
            if (was >= kLoadNs) return arrived = now, load_ns = was, first_ns = took, longest_ns = frames = longs = 0, kArrived;
        }
        if (!arrived) return kNothing;
        frames++, longest_ns = std::max(longest_ns, took), longs += took >= kLongNs;
        if (now - arrived < kWatchNs) return kNothing;
        return arrived = 0, kWatched;
    }
};

/// Whether a frame is one to say something of: long, of a place, and the log not full of them
struct Longs {
    int64_t said = 0, all = 0;
    int64_t most;
    explicit Longs(int64_t most_lines) : most(most_lines) {}
    bool frame(int64_t took, int64_t draws) {
        if (took < kLongNs || draws < kMany) return false;
        return all++, said < most && ++said;
    }
};

/// (v1.0.0) The frames of play late by a refresh or more but no long ones (21 to 33 ms): how many since the last line, and what the threads did in them on average.
/// Each run of 600 frames has one or a few
struct Lates {
    static constexpr int64_t kLateNs = 21'000'000;
    static constexpr int kPlaces = 8;
    int64_t n = 0, took = 0, render = 0, uploads = 0, programs = 0, main_ran = 0, main_blocked = 0, bytes = 0;
    int at[kPlaces] = {};   // (v1.0.1) the first ones' places in the 600 presents
    static constexpr int64_t kNear = 3;     // (v1.0.2) how many frames after a round of the game's texture heap compaction one counts as its
    int64_t rounds = 0, near_round = 0;     // (the rounds given out, and the late frames so near one)
    bool frame(int64_t took_ns, int64_t draws) { return took_ns >= kLateNs && took_ns < kLongNs && draws >= kMany; }
};

/// (v2.0.1) How a session runs, in a line now and then, for longshot_trace.txt on the console: the one file a player sends in, which said nothing of "it stutters".
/// Frames of a place alone count (a load's and a menu's do not); each stop of 33 ms or more is the one thing's that took the most of it
struct Session {
    enum Cause { kShaders, kTextures, kGpu, kGame, kCauses };
    static constexpr int64_t kFirstNs = 60'000'000'000, kEachNs = 300'000'000'000;   // (a line after the first minute of play, then every five)
    int64_t ns = 0, frames = 0, longest = 0, lines = 0;
    int64_t by[kCauses] = {};
    static Cause cause(int64_t took, int64_t shaders, int64_t textures, int64_t gpu) {
        const int64_t most = std::max({shaders, textures, gpu});
        return most * 4 < took ? kGame : most == shaders ? kShaders : most == textures ? kTextures : kGpu;
    }
    int64_t longs() const { return by[kShaders] + by[kTextures] + by[kGpu] + by[kGame]; }
    /// true: a line is due (what it says is there until next())
    bool frame(int64_t took, int64_t draws, int64_t shaders, int64_t textures, int64_t gpu) {
        if (draws < kMany) return false;
        ns += took, frames++;
        if (took >= kLongNs) by[cause(took, shaders, textures, gpu)]++, longest = std::max(longest, took);
        return ns >= (lines ? kEachNs : kFirstNs);
    }
    void next() {
        const int64_t said = lines + 1;
        *this = {};
        lines = said;
    }
};

}  // namespace mkwvk::frame_notes
