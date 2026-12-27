// (Longshot Trinity v1.4.9) A test build's comparison of the game's upscaler drawn two ways: its multiplies one at a time, as the translator
// writes them, and two at a time (mma_packed.h). In play, on the frames the game asks for:
// - time: 240 frames, the two ways in turn (A B B A, so that a scene getting heavier weighs on both), each dispatch between two time stamps;
// - picture: now and then one frame's upscale is done both ways over the same input, both copied out, and compared on a worker, in the picture
//   format's own steps (B10G11R11: 6 and 5 bits of mantissa, one step about 1.6 and 3.1 % of a value).
// The log then says both, so whether the faster way stays is decided by numbers. RX_VK_NETWORK_TRIAL=0 or 1 over the test build's own answer.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>

namespace mkwvk::network_trial {

/// How two pictures of n B10G11R11 texels differ, in the format's steps (each channel's bits are in the order of its values)
struct Difference {
    uint64_t texels = 0, same = 0, one = 0, two = 0, more = 0;   // (by a texel's largest channel difference: 0, 1, 2, 3 steps and over)
    uint32_t largest = 0;
    uint64_t broken = 0;   // (infinities or NaNs in one picture and not in the other)
};
inline Difference compare(const uint32_t* a, const uint32_t* b, uint64_t n) {
    Difference d;
    d.texels = n;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t x = a[i], y = b[i];
        if (x == y) { d.same++; continue; }
        const auto apart = [](uint32_t p, uint32_t q) { return p > q ? p - q : q - p; };
        const std::array<uint32_t, 3> p{x & 0x7ff, x >> 11 & 0x7ff, x >> 22}, q{y & 0x7ff, y >> 11 & 0x7ff, y >> 22};
        const auto whole = [](const std::array<uint32_t, 3>& c) { return c[0] < 0x7c0 && c[1] < 0x7c0 && c[2] < 0x3e0; };
        d.broken += whole(p) != whole(q);
        const uint32_t most = std::max({apart(p[0], q[0]), apart(p[1], q[1]), apart(p[2], q[2])});
        d.largest = std::max(d.largest, most);
        (most == 1 ? d.one : most == 2 ? d.two : d.more)++;
    }
    return d;
}
inline int say(char* out, size_t size, const Difference& d) {
    const double n = d.texels ? (double)d.texels / 100.0 : 1.0;
    return std::snprintf(out, size, "%.2f %% of the picture the same, %.2f %% one step of its format apart, %.3f %% two, %.4f %% more (at most %u)%s",
                         (double)d.same / n, (double)d.one / n, (double)d.two / n, (double)d.more / n, d.largest,
                         d.broken ? ", AND BROKEN TEXELS" : "");
}

/// Which frames do what, by the count of the upscaler's dispatches since both ways are there
struct Plan {
    static constexpr uint32_t kTimed = 240, kRead = kTimed + 16;
    static constexpr std::array<uint32_t, 4> kPictures{300, 3600, 14400, 36000};   // (at 60 fps: 5 s, 1, 4 and 10 minutes)
    static constexpr uint32_t kPictureRead = 16;
    uint32_t n = 0;
    bool timed() const { return n < kTimed; }
    bool packed() const { return !timed() || ((n ^ n >> 1) & 1); }   // (A B B A)
    bool times_due() const { return n == kRead; }
    bool picture() const { return std::find(kPictures.begin(), kPictures.end(), n) != kPictures.end(); }
    bool picture_due() const { return n >= kPictureRead && std::find(kPictures.begin(), kPictures.end(), n - kPictureRead) != kPictures.end(); }
    bool done() const { return n > kPictures.back() + kPictureRead; }
};

}   // namespace mkwvk::network_trial
