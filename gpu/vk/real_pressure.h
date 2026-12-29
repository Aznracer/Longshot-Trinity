// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.0.5) How short the console really is of memory, for the pools that keep things to use them again.
// On a PC they go by the driver's allowance (mem_account.h): past 90% of it the render targets' pool is halved, past 97% emptied. The console's allowance is a number of ours
// (HOS_PS5_RENDER_MB, 2560), and Trinity's own renderer holds more than that from the first place on, with 1.5 to 2.5 GB of the console's memory free: so the pool was empty at every
// look of every run, 22,900 render targets were made anew in 12 minutes of v1.0.3 (4,200 came from the pool), every spare buffer went back each frame, and the textures' memory was
// compacted 172 times, 5,400 textures moved, for memory nobody wanted. Here the free memory itself says it.
//
// No Vulkan: tests/test_real_pressure.py
#pragma once
#include <cstdint>

namespace mkwvk::real_pressure {

constexpr uint64_t kEasy = 1536ull << 20;    // (from here on up: no pressure, until it is under kCalm again)
constexpr uint64_t kCalm = 1408ull << 20;
constexpr uint64_t kShort = 1088ull << 20;   // (under it: as the driver's count says. The fast release begins at 1 GB, fast_release.h)

struct Level {
    bool easy = false;
    /// The level the pools go by, of the driver's count's (0 to 2) and what is free: never above the count's. `falling`: memory is being taken fast, a warp or an arrival
    int of(int counted, uint64_t free_bytes, bool falling) {
        easy = !falling && free_bytes >= (easy ? kCalm : kEasy);
        if (easy) return 0;
        if (free_bytes >= kShort) return counted < 1 ? counted : 1;
        return counted;
    }
};

}  // namespace mkwvk::real_pressure
