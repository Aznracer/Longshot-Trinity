// (Longshot Trinity v1.5.0) What the end of a frame costs the graphics chip, by its own clock, all the time in a test build: frame generation, and each picture's way to the screen. The
// passes' timing (vk_gprof.cpp) names neither: the first was in its "glue", the second not in it at all, and a TV at 4K and 120 Hz has the second twice for every frame of the game.
//
// A clock belongs to one place in the code and one thread at a time: begin and end around the work, in one command buffer and outside a render pass. Two time stamps a span, in a ring of
// 64 spans; a span's are read when its place in the ring comes round again, long after the GPU was past it, so nothing waits. way: 0 or 1, for two ways of one job timed in turn.
// Included after vk_internal.h and vk_work.h (the commands go through the recorder). RX_VK_END_TIMES=0 or 1 over the test build's own answer.
#pragma once

#include <array>
#include <cstdint>

#include "../../host/test_build.h"

namespace mkwvk::end_times {

inline bool on() {
#ifdef __PROSPERO__
    constexpr int normal = TRINITY_TEST_BUILD && TRINITY_TEST_ENDS;
#else
    constexpr int normal = 0;
#endif
    static const bool is = env_on_or("RX_VK_END_TIMES", normal);
    return is;
}

/// One count's sums, and what they are of
struct Sum {
    double ms = 0;
    uint32_t spans = 0;
    double mean() const { return spans ? ms / spans : 0.0; }
};

/// (the ring's rule alone, without Vulkan: tests/test_present_one.py) Which place the next span takes, and whether what stands there is to be read first
struct Ring {
    static constexpr uint32_t kSpans = 64;
    std::array<int8_t, kSpans> way{};   // (0: nothing there; else 1 + its way)
    uint32_t next = 0;
    uint32_t place() const { return next % kSpans; }
    int standing() const { return way[place()] - 1; }
    void took(int w) { way[place()] = (int8_t)(1 + w), next++; }
    void drop() { way[place()] = 0; }
};

struct Clock {
    VkQueryPool pool = VK_NULL_HANDLE;
    Ring ring;
    std::array<Sum, 2> sums{};
    bool failed = false, open = false;
    void begin(VkCommandBuffer cmd) {
        open = false;
        if (failed || !on()) return;
        if (!pool) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 2 * Ring::kSpans;
            if (vkCreateQueryPool(dev.device, &qi, nullptr, &pool) != VK_SUCCESS) return pool = VK_NULL_HANDLE, failed = true, void();
        }
        const uint32_t first = 2 * ring.place();
        if (const int way = ring.standing(); way >= 0) {
            uint64_t at[2] = {};
            if (vkGetQueryPoolResults(dev.device, pool, first, 2, sizeof at, at, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && at[1] > at[0])
                sums[(size_t)way].ms += (double)(at[1] - at[0]) * dev.props.limits.timestampPeriod / 1e6, sums[(size_t)way].spans++;
            ring.drop();
        }
        vkCmdResetQueryPool(cmd, pool, first, 2);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, first);
        open = true;
    }
    void end(VkCommandBuffer cmd, int way = 0) {
        if (!open) return;
        open = false;
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, 2 * ring.place() + 1);
        ring.took(way);
    }
    /// The sums since the last take, once the spans are that many; false: not yet
    bool take(uint32_t spans, std::array<Sum, 2>& out) {
        if (sums[0].spans + sums[1].spans < spans) return false;
        out = sums, sums = {};
        return true;
    }
};

/// How two pictures of n RGB10A2 texels differ: by a texel's largest channel difference, in the format's 1,023 steps
struct Apart {
    uint64_t texels = 0, same = 0, close = 0, some = 0, far = 0;   // (0; 1 or 2; 3 to 8; more)
    uint32_t largest = 0;
};
inline Apart compare(const uint32_t* a, const uint32_t* b, uint64_t n) {
    Apart d;
    d.texels = n;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t x = a[i], y = b[i];
        uint32_t most = 0;
        for (int c = 0; c < 30; c += 10) {
            const uint32_t p = x >> c & 1023, q = y >> c & 1023, by = p > q ? p - q : q - p;
            most = by > most ? by : most;
        }
        (most == 0 ? d.same : most <= 2 ? d.close : most <= 8 ? d.some : d.far)++;
        d.largest = most > d.largest ? most : d.largest;
    }
    return d;
}

/// Which presents are tried both ways (a test build's): the count of presents that could take the one step
struct Plan {
    static constexpr uint32_t kFrom = 9600, kTimed = 960, kRing = 2 * Ring::kSpans;   // (in play, some 80 s after the start; in turn: 960 presents, 8 s at 120 Hz; pairs, so that a made frame and the game's own are of each)
    static constexpr std::array<uint32_t, 2> kPictures{12000, 48000};
    static constexpr uint32_t kLater = 32;
    uint32_t n = 0;
    bool timed() const { return n >= kFrom && n < kFrom + kTimed; }
    bool one() const { const uint32_t pair = n >> 1; return !timed() || ((pair ^ pair >> 1) & 1); }   // (A A B B B B A A)
    bool said() const { return n == kFrom + kTimed + kRing; }
    bool starts() const { return n == kFrom - kRing; }
    bool picture() const { return n == kPictures[0] || n == kPictures[1]; }
    bool picture_due() const { return n == kPictures[0] + kLater || n == kPictures[1] + kLater; }
};

}   // namespace mkwvk::end_times
