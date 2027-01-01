// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v2.0.1) VRR on the console: when the game's frames set the TV's refresh, and what the menu's row and the log say of it. The driver does it at
// its flips (ps5/mesa-patches/0010-vrr.patch); param.json's attribute3 has to ask the console for it (docs/PS5.md).
#pragma once

#include <atomic>
#include <cstdint>

#ifdef __PROSPERO__   // (weak: the shader preparation on a computer has neither)
extern "C" int wsi_videoout_set_vrr(int on) __attribute__((weak));
extern "C" int wsi_videoout_vrr_state(uint64_t counts[4]) __attribute__((weak));
extern "C" int wsi_videoout_size_kept(void) __attribute__((weak));   // (ps5/mesa-patches/0012-output-size.patch)
extern "C" int hos_ps5_remote_play_now(void) __attribute__((weak));   // (host/ps5/win32_ps5.c)
#endif

namespace vrr {
enum Why { kUnknown = -1, kAsked, kOff, kFramegen, kCap, kRemote };
/// The console's VRR goes down to 48 Hz: a game held under that has no use for it
inline constexpr int kLeastCap = 50;

/// Whether the TV follows the game's frames now, or why it stays at its fixed 120 Hz. Made frames are timed for the fixed refresh (vk_framegen.cpp), and Remote Play
/// takes its picture at one. row: the menu's; cap: the frame rate cap in effect, 0 none
inline Why why(int row, int framegen, int cap, bool remote) {
    if (!row) return kOff;
    if (remote) return kRemote;
    if (framegen >= 1) return kFramegen;
    if (cap > 0 && cap < kLeastCap) return kCap;
    return kAsked;
}

/// What the driver says (wsi_videoout_vrr_state): 1 the flips set the refresh, 0 a fixed rate, 2 asked for and not had, -1 nothing yet, -2 not on this output;
/// -3: nor can it be, 120 Hz was given up as the TV would have been sent a smaller picture (wsi_videoout_size_kept)
inline std::atomic<int> state{-1};
inline std::atomic<bool> remote{false};

/// The menu's line for the row
inline const char* line(Why w, int driver) {
    switch (w) {
    case kOff: return "The TV stays at its fixed refresh rate.";
    case kFramegen: return "Waits for Frame generation to be Off: its frames are timed for the TV's fixed 120 Hz.";
    case kCap: return "Waits: VRR goes down to 48 frames a second, and the frame rate cap is under that.";
    case kRemote: return "Waits: Remote Play is connected, which shows a fixed rate.";
    default: break;
    }
    if (driver == 1) return "On now: the TV shows each frame when it is done.";
    if (driver == 2) return "The TV keeps a fixed rate. Turn VRR on in the PS5's Settings, Screen and Video, Video Output, and in the TV's own settings.";
    if (driver == -3) return "At 120 Hz the PS5 sends this TV a smaller picture, so the game stays at 4K 60 Hz. 4K Video Transfer Rate at Automatic, in the PS5's Screen and Video, may bring 4K 120 Hz.";
    if (driver == -2) return "Not on this output: it needs a TV with VRR that the PS5 sends 120 Hz to.";
    return "The TV shows each frame when it is done, not at the next of its 120 refreshes a second.";
}
/// The log's
inline const char* told(Why w) {
    return w == kAsked ? "asked for" : w == kOff ? "off (the menu's row)" : w == kFramegen ? "not asked for: Frame generation is on" : w == kCap ? "not asked for: the frame rate cap is under 50"
         : w == kRemote ? "not asked for: Remote Play is connected" : "not known";
}
} // namespace vrr
