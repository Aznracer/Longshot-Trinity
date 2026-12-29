// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE), and the authors named below
// (Longshot Trinity v1.5.0, after Longshot Oberon's sky fix by rimidalv333, GPL-3.0, github.com/rimidalv333/longshot-oberon) What a new depth image holds before the game draws in it.
// The game keeps the scene's depth at half its size in memory it uses again from frame to frame, and clears it only when it asks to: the copy into it writes all of it but the sky. On the
// console the sky's part still holds the frame before's far plane. Here a depth image made again, because the game moved it a few pages, began at 0, the nearest there is: for that one
// frame the clouds, and the fog that reads this depth, had the sky right in front of them. So one half the size of a depth image of the screen's begins at the far plane, 1.0. The others at
// 0 as before: Oberon had them all at 1.0 for a while, and a quarter-size one washed the whole picture white for a frame.
#pragma once
#include <cstdint>

namespace mkwvk::new_depth {

struct Screens {
    static constexpr int kMost = 32;
    uint32_t w[kMost], h[kMost];
    int n = 0;
    /// One more depth image is made: where it begins. (A shadow map is square, the screen's never; a screen's is 1024 wide and more)
    float start(uint32_t width, uint32_t height) {
        if (width == height || width < 32 || height < 32) return 0.0f;
        bool known = false, half = false;
        for (int i = 0; i < n; i++) {
            known |= w[i] == width && h[i] == height;
            half |= (width == w[i] / 2 || width == (w[i] + 1) / 2) && (height == h[i] / 2 || height == (h[i] + 1) / 2);
        }
        if (width >= 1024 && !known && n < kMost) w[n] = width, h[n] = height, n++;
        return half ? 1.0f : 0.0f;
    }
};

}  // namespace mkwvk::new_depth
