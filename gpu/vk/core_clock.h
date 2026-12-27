// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.7) The clock the calling thread's core runs at. A PS5 Pro in its high CPU clock mode, which the title asks for (docs/PS5.md attribute3), is said to run at up to
// 3.85 GHz; the console's own log says 3.2 as the title starts, and what the processor has left beside the graphics chip in a heavy view nobody had looked at. A chain of rotations that
// each wait for the one before takes a cycle each, whatever the core does beside it. tests/test_core_clock.py
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace mkwvk {
/// In GHz; some 20 us. 0: not known on this processor
inline double core_ghz() {
#if defined(__x86_64__) && (defined(__clang__) || defined(__GNUC__))
    constexpr uint64_t kRounds = 400, kChain = 64;
    double best = 0;
    for (int k = 0; k < 3; k++) {   // (an interrupt makes a look slower, never quicker)
        uint64_t n = kRounds, x = (uint64_t)k + 1;
        const auto t0 = std::chrono::steady_clock::now();
        __asm__ volatile("1:\n\t.rept 64\n\trol $1, %1\n\t.endr\n\tdec %0\n\tjnz 1b" : "+r"(n), "+r"(x) : : "cc");
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
        if (ns > 0) best = std::max(best, (double)(kRounds * kChain) / ns);
    }
    return best;
#else
    return 0;
#endif
}
/// A look at every 120 presents, said at every fifth
struct CoreClock {
    double sum = 0, least = 0;
    int looks = 0;
    void look() {
        const double g = core_ghz();
        if (g <= 0) return;
        least = looks ? std::min(least, g) : g, sum += g, looks++;
    }
};
}   // namespace mkwvk
