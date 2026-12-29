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

/// (Longshot Trinity v1.5.0) The faint one: the fog in the graveyard, a little lighter or darker for one frame. By the mean brightness of kZw x kZh parts of the picture, in sixteenths of
/// a level: a part whose frame lies outside the two around it by kFaint or more, those two no further apart than that, nor than eight levels (a cut). Three such parts next to each other, all the same way.
/// (No further than a third of it at first: as the camera turns, when the player sees it, every part changes from frame to frame, and none was found)
constexpr uint32_t kZw = 20, kZh = 12;
constexpr int kFaint = 32;   // (two levels of 255)
struct Means { int at[kZw * kZh]; };
inline Means means(const uint8_t* rgba) {
    Means m;
    for (uint32_t zy = 0; zy < kZh; zy++)
        for (uint32_t zx = 0; zx < kZw; zx++) {
            uint32_t sum = 0, n = 0;
            for (uint32_t y = zy * kCh / kZh; y < (zy + 1) * kCh / kZh; y++)
                for (uint32_t x = zx * kCw / kZw; x < (zx + 1) * kCw / kZw; x++) sum += bright(rgba, x, y), n++;
            m.at[zy * kZw + zx] = (int)(sum * 16 / n);
        }
    return m;
}
inline Found faint(const Means& a, const Means& b, const Means& c) {
    int way[kZw * kZh];
    for (uint32_t i = 0; i < kZw * kZh; i++) {
        const int low = std::min(a.at[i], c.at[i]), high = std::max(a.at[i], c.at[i]);
        const int off = b.at[i] > high ? b.at[i] - high : b.at[i] < low ? b.at[i] - low : 0;
        way[i] = std::abs(off) >= kFaint && high - low <= std::min(std::abs(off), 8 * 16) ? (off > 0 ? 1 : -1) : 0;
    }
    Found f;
    uint32_t x0 = kZw, y0 = kZh, x1 = 0, y1 = 0;
    int64_t sa = 0, sb = 0, sc = 0;
    for (uint32_t y = 0; y < kZh; y++)
        for (uint32_t x = 0; x < kZw; x++) {
            const uint32_t i = y * kZw + x;
            if (!way[i]) continue;
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const int px = (int)x + dx, py = (int)y + dy;
                    n += px >= 0 && py >= 0 && px < (int)kZw && py < (int)kZh && way[py * (int)kZw + px] == way[i];
                }
            if (n < 3) continue;
            f.cells++;
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            sa += a.at[i], sb += b.at[i], sc += c.at[i];
        }
    if (f.cells < 3) return Found{};
    f.x0 = x0 * 100 / kZw, f.x1 = (x1 + 1) * 100 / kZw, f.y0 = y0 * 100 / kZh, f.y1 = (y1 + 1) * 100 / kZh;
    f.before = (uint32_t)(sa * 10 / 16 / f.cells), f.now = (uint32_t)(sb * 10 / 16 / f.cells), f.after = (uint32_t)(sc * 10 / 16 / f.cells);   // (tenths of a level)
    return f;
}
}  // namespace flicker_find
