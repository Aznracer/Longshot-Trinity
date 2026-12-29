// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.0) The console's Quality presets, in place of the PC's by video memory (a player's report, December 28, 2026: they are for a PC, and nothing went back to the
// settings Trinity comes with). Each sets the Output resolution, the Upscaler (the game's own), the scaling rows, the frame rate cap and the detail rows; Frame generation and HDR stay the player's.
// The first is what ps5/settings/longshot_env.txt sets: tests/test_ps5_presets.py holds the two together.
#pragma once

#include <cstdint>

namespace ps5_preset {
struct Rows {
    const char* name;
    const char* hint;
    uint32_t w, h;    // the Output resolution (each side a multiple of 8, 16:9)
    int resolution;   // 0 by the GPU's load, from 100% down (the Dynamic resolution row, menu/upscaler.cpp), 1 100%
    int upscale;      // the Window scaling filter: 3 FSR 1
    int sharpness;
    int anisotropy;   // 3 8x, 4 16x
    int grass;        // 0 the game's, 1 2x
    int shadow;       // 0 Auto, 3 Highest
};
inline constexpr int kFirst = 1, kLast = 4;
inline constexpr Rows kRows[] = {
    {"PS5 Pro (as shipped)", "1440p output, Resolution 100%, the game's own Upscaler, FSR 1, Sharpness 70, Anisotropic filtering 16x, 60 FPS: what Longshot Trinity comes with and is measured at.",
     2560, 1440, 1, 3, 70, 4, 0, 0},
    {"PS5", "1080p output, the 3D from 100% down by the GPU's load, the game's own Upscaler, FSR 1, Sharpness 70, Anisotropic filtering 8x, 60 FPS: the lightest.",
     1920, 1080, 0, 3, 70, 3, 0, 0},
    {"1080p, more detail", "For a 1080p display: 1080p output, Resolution 100%, Sharpness 40, Anisotropic filtering 16x, Grass distance 2x, Shadow resolution Highest, 60 FPS.",
     1920, 1080, 1, 3, 40, 4, 1, 3},
    {"4K TV, sharper", "2816x1584 output, a fifth more pixels than 1440p, Resolution 100%, FSR 1, Sharpness 60, Anisotropic filtering 16x, 60 FPS. PS5 Pro. More memory and GPU time.",
     2816, 1584, 1, 3, 60, 4, 0, 0},
};
/// The rows preset p sets; nullptr for Custom and Auto
constexpr const Rows* rows_of(int p) { return p >= kFirst && p <= kLast ? &kRows[p - kFirst] : nullptr; }
/// One step of the row: Custom, the console's, Auto (kAuto, 6 in every build's options file): the numbers between are none. with_auto false, on a PS5 Pro: Auto is no stop. It is the PC's
/// rule, made for a card's memory: it took FSR 3.1 at 67%, and a player who came past it on the way to another preset was left with that Upscaler (v1.5.0's first test)
constexpr int step(int now, int dir, int kAuto, bool with_auto = true) {
    if (!with_auto) return dir > 0 ? (now >= kLast ? 0 : now + 1) : now == kAuto || now <= 0 ? kLast : now - 1;
    if (dir > 0) return now == kLast ? kAuto : now + 1;
    return now == kAuto ? kLast : now - 1;
}
} // namespace ps5_preset
