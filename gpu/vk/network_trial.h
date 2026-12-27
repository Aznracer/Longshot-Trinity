// (Longshot Trinity v1.4.9) A test build's comparison of the game's upscaler drawn two ways: its multiplies one at a time, as the translator
// writes them, and two at a time (mma_packed.h). In play, on the frames the game asks for:
// - time: 240 frames, the two ways in turn (A B B A, so that a scene getting heavier weighs on both), each dispatch between two time stamps;
// - picture: now and then one frame's upscale is done both ways over the same input, both copied out, and compared on a worker, in the picture
//   format's own steps (B10G11R11: 6 and 5 bits of mantissa, one step about 1.6 and 3.1 % of a value).
//   v1.5.0's log had 5 to 13 % of the texels three steps apart and more, which says too little: a step of a dark texel is nothing one sees, and a program that
//   reads what it wrote itself the last time gives another picture each time it runs. So (v1.6.0) the new way runs a second time, and that pair is compared too:
//   what differs there is not the sums' doing. And both pairs are said in levels of 255 as a screen shows them, with the mean shift: whether one way is brighter.
// The log then says both, so whether the faster way stays is decided by numbers. RX_VK_NETWORK_TRIAL=0 or 1 over the test build's own answer.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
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

/// The same two pictures as a screen shows them: each channel's value x as 255 (x / (1 + x)) ^ (1 / 2.2), so 0.18 is level 108 and nothing is clipped
struct Shown {
    double db = 0, shift = 0;                         // (the peak signal to noise ratio, 99 at most; the mean of b less a, in levels)
    uint64_t texels = 0, half = 0, two = 0, four = 0, eight = 0;   // (by a texel's largest channel difference: over 0.5, 2, 4, 8 levels)
    double most = 0;
};
inline float level_of(uint32_t c, uint32_t mantissa_bits) {
    const uint32_t e = c >> mantissa_bits, m = c & ((1u << mantissa_bits) - 1);
    const float part = (float)m / (float)(1u << mantissa_bits);
    const float x = e == 0 ? std::ldexp(part, -14) : e < 31 ? std::ldexp(1.0f + part, (int)e - 15) : 65536.0f;   // (an infinity or a NaN: compare says those)
    return 255.0f * std::pow(x / (1.0f + x), 1.0f / 2.2f);
}
inline Shown shown(const uint32_t* a, const uint32_t* b, uint64_t n) {
    std::array<float, 2048> eleven;
    std::array<float, 1024> ten;
    for (uint32_t i = 0; i < 2048; i++) eleven[i] = level_of(i, 6);
    for (uint32_t i = 0; i < 1024; i++) ten[i] = level_of(i, 5);
    Shown d;
    d.texels = n;
    double squares = 0, sum = 0;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t x = a[i], y = b[i];
        if (x == y) continue;
        const float by[3] = {eleven[y & 0x7ff] - eleven[x & 0x7ff], eleven[y >> 11 & 0x7ff] - eleven[x >> 11 & 0x7ff], ten[y >> 22] - ten[x >> 22]};
        float most = 0;
        for (const float v : by) squares += (double)v * v, sum += v, most = std::max(most, std::fabs(v));
        d.half += most > 0.5f, d.two += most > 2, d.four += most > 4, d.eight += most > 8;
        d.most = std::max(d.most, (double)most);
    }
    const double count = 3.0 * (double)std::max<uint64_t>(n, 1);
    d.shift = sum / count;
    d.db = squares > 0 ? std::min(99.0, 10 * std::log10(255.0 * 255.0 * count / squares)) : 99.0;
    return d;
}
inline int say(char* out, size_t size, const Shown& d) {
    const double n = d.texels ? (double)d.texels / 100.0 : 1.0;
    return std::snprintf(out, size, "%.1f dB, %.3f %% over half a level of 255, %.4f %% over 2, %.4f %% over 4, %.4f %% over 8 (at most %.1f), %+.4f levels on average",
                         d.db, (double)d.half / n, (double)d.two / n, (double)d.four / n, (double)d.eight / n, d.most, d.shift);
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
