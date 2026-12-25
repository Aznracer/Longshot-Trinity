// Black flicker of one frame (vk_flicker.cpp, RX_VK_FLICKER_LOG): three small pictures of presents one after another, and where the
// middle one is black while the two around it are lit and agree. Of the header alone, for its test (tests/test_flicker_find.py).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace flicker_find {
constexpr uint32_t kW = 640, kH = 360, kStep = 4, kCw = kW / kStep, kCh = kH / kStep;   // (a cell: one pixel of 16, of the small picture)
struct Found {
    uint32_t cells = 0;                       // (0: none)
    uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // (their box, in percent of the picture)
    uint32_t before = 0, now = 0, after = 0;   // (their mean brightness, 0 to 255)
};
inline uint32_t bright(const uint8_t* rgba, uint32_t cx, uint32_t cy) {
    const uint8_t* p = rgba + ((size_t)(cy * kStep + kStep / 2) * kW + cx * kStep + kStep / 2) * 4;
    return (2u * p[0] + 5u * p[1] + p[2]) >> 3;
}
/// `b` between `a` and `c`. A cell counts with six more around it: a trunk or a post the camera passes is narrower
inline Found black(const uint8_t* a, const uint8_t* b, const uint8_t* c, uint32_t least = 10) {
    static thread_local std::vector<uint8_t> hit;
    hit.assign((size_t)kCw * kCh, 0);
    uint32_t any = 0;
    for (uint32_t y = 0; y < kCh; y++)
        for (uint32_t x = 0; x < kCw; x++) {
            const uint32_t now = bright(b, x, y);
            if (now > 20) continue;
            const uint32_t was = bright(a, x, y), next = bright(c, x, y), low = std::min(was, next);
            if (low < 30 || now * 4 > low || (uint32_t)std::abs((int)was - (int)next) > 12 + low / 4) continue;
            hit[(size_t)y * kCw + x] = 1, any++;
        }
    Found f;
    if (any < least) return f;
    uint32_t bx0 = kCw, by0 = kCh, bx1 = 0, by1 = 0;
    uint64_t sa = 0, sb = 0, sc = 0;
    for (uint32_t y = 1; y + 1 < kCh; y++)
        for (uint32_t x = 1; x + 1 < kCw; x++) {
            if (!hit[(size_t)y * kCw + x]) continue;
            uint32_t n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) n += hit[(size_t)(y + dy) * kCw + (x + dx)];
            if (n < 7) continue;
            f.cells++;
            bx0 = std::min(bx0, x), bx1 = std::max(bx1, x), by0 = std::min(by0, y), by1 = std::max(by1, y);
            sa += bright(a, x, y), sb += bright(b, x, y), sc += bright(c, x, y);
        }
    if (f.cells < least) return Found{};
    f.x0 = bx0 * 100 / kCw, f.x1 = (bx1 + 1) * 100 / kCw, f.y0 = by0 * 100 / kCh, f.y1 = (by1 + 1) * 100 / kCh;
    f.before = (uint32_t)(sa / f.cells), f.now = (uint32_t)(sb / f.cells), f.after = (uint32_t)(sc / f.cells);
    return f;
}
}  // namespace flicker_find
