// Which words of the game's memory hold a samples-passed count that this port wrote there itself (vk_replay.cpp; Longshot Trinity v1.3.3).
//
// The game draws a thing and more a frame under a condition on such a count (nvnCommandBufferSetRenderEnableConditional: Kokiri Forest has ~1,400 a frame). A count is written
// by the replay's own thread, in the stream's order: "visible" at its report, what the GPU counted once that is known (occ_collect), and never by the GPU. So what that thread
// reads there is right, and nothing on the GPU could know better. Until v1.3.0 every count read 4096 and no such condition ever changed. With real counts they do, and the rule made
// for Hyrule Field's clouds (cond_wanted_on_gpu: a reading that changed lately goes by the GPU for 2,400 frames) sent them all there: a pass ended, a dispatch and a pass begun
// for each, 1,489 passes a frame for 291 (5 ms of the GPU's time and 3 of the render thread's in a PS5 Pro's busiest view), and the hidden things recorded all the same.
//
// The clouds' own words are the clear flags the game's CPU sets and a timestamp's report resets: not a count's, and they go by the GPU as before.
// No GPU, no game: tests/test_occ_words.py
#pragma once

#include <cstdint>
#include <cstring>

namespace mkwvk {

struct OccWords {
    static constexpr uint32_t kShift = 14, kPages = 1024;   // (16 KB of the game's memory a page, a report every 16 bytes at most)
    static constexpr int64_t kLife = 600;                   // (presents after a page's last count: its memory may be another thing's by then)
    struct Page {
        uint64_t page = ~0ull;
        int64_t at = 0;
        uint64_t bits[(1u << kShift) / 16 / 64] = {};
    };
    Page pages[kPages];

    static uint32_t place(uint64_t page) { return (uint32_t)(page * 0x9E3779B97F4A7C15ull >> 54); }
    static_assert(kPages == 1024);
    /// A count written at addr, at this present
    void mark(uint64_t addr, int64_t now) {
        const uint64_t page = addr >> kShift;
        Page& p = pages[place(page)];
        if (p.page != page || now - p.at > kLife) p.page = page, std::memset(p.bits, 0, sizeof p.bits);   // (one page takes another's place: that one's go the old way)
        p.at = now;
        const uint32_t bit = (uint32_t)(addr >> 4 & 1023);
        p.bits[bit >> 6] |= 1ull << (bit & 63);
    }
    /// Another kind of report written there: the word is no count's any more
    void forget(uint64_t addr) {
        Page& p = pages[place(addr >> kShift)];
        if (p.page != addr >> kShift) return;
        const uint32_t bit = (uint32_t)(addr >> 4 & 1023);
        p.bits[bit >> 6] &= ~(1ull << (bit & 63));
    }
    bool holds(uint64_t addr, int64_t now) const {
        const Page& p = pages[place(addr >> kShift)];
        const uint32_t bit = (uint32_t)(addr >> 4 & 1023);
        return p.page == addr >> kShift && now - p.at <= kLife && (addr & 15) == 0 && (p.bits[bit >> 6] >> (bit & 63) & 1);
    }
    /// A condition compares the word at addr with the one 16 bytes on: whether one of them is a count
    bool decides(uint64_t addr, int64_t now) const { return holds(addr, now) || holds(addr + 16, now); }
};

} // namespace mkwvk
