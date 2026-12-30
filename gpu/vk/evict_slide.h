// (grapnel, from rimidalv333's Longshot Oberon, "TH1") The eviction's slide: over the textures' budget, how long a texture must have
// gone unused before it goes slides with the free memory, and a budget pass lets go of a few live textures at most.
//
// Why: the budget (RX_VK_VRAM_MB, 1024 on the console) is under what a view holds (1.7 GB sampled in a 3-minute session), so the
// pass runs all the time and lets go of what is behind the camera; turning back made it all again in one frame. One session made
// 784 textures again within 600 presents of their eviction, in the same windows as its stutter. And the ages are counted in
// presents: unlocked at 120 fps, 60 presents is half a second, where Oberon, at 30, measured its 60 as two seconds.
//
// So, while more than RX_VK_EVICT_KEEP_ROOM_MB is free (the texture reserve and 512 MB: 1536), a texture is kept until unused for
// 300 presents at 30 fps (10 s); at the reserve (1024) and less, 60 as before; linear between. Both scale with the present rate
// (presents a second / 30, 1 to 4), so the time is the same at 120 fps as at 30. Under the reserve the memory-pressure rule has
// the pass, as before. A burst's shorter age (RX_VK_EVICT_BURST_UNUSED) applies only under the keep room: over it there is room
// for the view behind. And a budget pass lets go of RX_VK_EVICT_CAP_N live textures (64) or RX_VK_EVICT_CAP_MB (64) at most,
// oldest first, so a dip doesn't let go of a turn's worth at once; not capped: render targets drawn over, the memory pressure's
// pass, a sweep, the compaction's hold. RX_VK_EVICT_SLIDE=0: as before.
//
// The plain rules, no Vulkan: tests/test_evict_slide.py checks them, and that vk_texture.cpp keeps to them.
#pragma once
#include <algorithm>
#include <cstdint>

namespace evict_slide {

/// The presents (at 30 fps) a texture must have gone unused: `top` at `hi` bytes free and more, `floor` at `lo` and less, linear
/// between
inline uint64_t keep_presents(uint64_t room, uint64_t lo, uint64_t hi, uint64_t floor, uint64_t top) {
    top = std::max(top, floor);
    if (hi <= lo) return floor;   // (no room line over the reserve: never kept longer)
    if (room >= hi) return top;
    if (room <= lo) return floor;
    return floor + (uint64_t)((double)(top - floor) * (double)(room - lo) / (double)(hi - lo));
}

/// (Longshot Trinity v1.0.1) And with far more than that free, far longer: from `top` at `from` free to `far_top` at `far` and more. 10 s was the longest whatever was free: riding
/// through Hyrule Field for five minutes with 1.4 to 2.8 GB free let go of 15,000 textures and made nearly all of them again, up to 110 MB in the frame that turned the camera back.
/// `from` is 2 GB, not `hi`: in this version's test build, with `hi`, the textures kept so took the free memory down to 1.6 GB, a warp then had less to begin with, and textures were
/// made small for a moment five times in a run where v1.0.0 did once
inline uint64_t keep_presents(uint64_t room, uint64_t lo, uint64_t hi, uint64_t from, uint64_t far, uint64_t floor, uint64_t top, uint64_t far_top) {
    from = std::max(from, hi);
    if (room <= from || far <= from || far_top <= top) return keep_presents(room, lo, hi, floor, top);
    const uint64_t near_top = std::max(top, floor);
    if (room >= far) return far_top;
    return near_top + (uint64_t)((double)(far_top - near_top) * (double)(room - from) / (double)(far - from));
}

/// (Longshot Trinity v1.0.4) And between the two: `mid_top` at `from` free, so that the time grows from `hi` on and does not stand at 10 s up to 2 GB. v1.0.3's run had 1.2 to 2 GB free for more than
/// half of its time, let go of what 10 s had not used all the while, and made 17,000 textures again within a minute of letting them go. 30 s at 2 GB is a third of what v1.0.1's test build
/// had there, and `falling` (the free memory going down by more than kFalling a second: a warp, an arrival, a quick turn) is 10 s at the most, whatever is free: by the time a load has
/// taken its gigabyte, only what was looked at lately is held
constexpr long long kFalling = 256ll << 20;
inline uint64_t keep_presents(uint64_t room, uint64_t lo, uint64_t hi, uint64_t from, uint64_t far, uint64_t floor, uint64_t top, uint64_t mid_top, uint64_t far_top, bool falling) {
    if (falling || room <= hi || mid_top <= top || from <= hi) return falling ? keep_presents(room, lo, hi, floor, top) : keep_presents(room, lo, hi, from, far, floor, top, far_top);
    const uint64_t near_top = std::max(top, floor);
    if (room < from) return near_top + (uint64_t)((double)(mid_top - near_top) * (double)(room - hi) / (double)(from - hi));
    return std::max(mid_top, keep_presents(room, lo, hi, from, far, floor, mid_top, far_top));
}

/// (Longshot Trinity v1.5.1) And `more` on top while the memory is calm: all of it from kCalmHi free on, less down to kCalmLo, none under that or while memory is being taken fast. Of the 18,000
/// textures made again within a minute in 8 minutes on Epona and through three warps, 7,500 had been let go less than 5 s before: a look over the shoulder and back takes just longer than they
/// were kept with 1.1 to 1.5 GB free. With 5 s more, on a like route, 600 of 10,800 let go came back that soon, where it was 7,500 of
/// 31,300; some 130 MB more are held. (v2.0.0: from 1.25 to 1.44 GB free, where it was 1.06 to 1.19: twenty minutes of play had 1.1 to 1.3 free before the last of 16 places, and an arrival
/// there, which takes 0.7 at up to 1 GB a second, was short of what was held so)
constexpr uint64_t kCalmLo = 1280ull << 20, kCalmHi = 1472ull << 20;
inline uint64_t calm_more(uint64_t room, bool falling, uint64_t more) {
    if (falling || room <= kCalmLo) return 0;
    return room >= kCalmHi ? more : (uint64_t)((double)more * (double)(room - kCalmLo) / (double)(kCalmHi - kCalmLo));
}

/// How many presents of this rate make one at 30 fps: 1 to 4 (a rate not yet measured, or under 30: 1)
inline double rate_scale(double presents_a_second) {
    if (!(presents_a_second > 30.0)) return 1.0;
    return std::min(presents_a_second / 30.0, 4.0);
}

/// `presents` at 30 fps, at the rate whose rate_scale is `scale`
inline uint64_t scaled(uint64_t presents, double scale) { return (uint64_t)((double)presents * std::max(1.0, scale) + 0.5); }

/// The free bytes over which a texture is kept the longest: RX_VK_EVICT_KEEP_ROOM_MB as read (MiB; null or empty: the reserve and
/// 512 MB), never under the reserve and 256 MB
inline uint64_t keep_room(const char* env, uint64_t reserve) {
    const uint64_t floor = reserve + (256ull << 20);
    if (env && *env) {
        uint64_t mb = 0;
        for (const char* c = env; *c >= '0' && *c <= '9'; c++) mb = mb * 10 + (uint64_t)(*c - '0');
        return std::max(mb << 20, floor);
    }
    return reserve + (512ull << 20);
}

/// The pass's cap reached: `n` live textures or `bytes` of them chosen already
inline bool cap_full(uint64_t n, uint64_t bytes, uint64_t cap_n, uint64_t cap_bytes) { return n >= cap_n || bytes >= cap_bytes; }

/// The present rate, smoothed: each pass gives the presents and nanoseconds since the last one
struct Rate {
    double per_s = 0;
    void note(uint64_t presents, int64_t ns) {
        if (!presents || ns <= 0) return;
        const double now = (double)presents * 1e9 / (double)ns;
        per_s = per_s <= 0 ? now : per_s * 0.75 + now * 0.25;
    }
};

}  // namespace evict_slide
