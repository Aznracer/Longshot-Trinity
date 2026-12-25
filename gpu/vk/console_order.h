// (Longshot Trinity v0.8.93, from Longshot Oberon 4.5.0's TURBO5 by rimidalv333: the frame loop in the console's order)
// The rules alone, no Vulkan (tests/test_console_order.py). vk_replay.cpp ("the console's order") has the waits, vk_memory.cpp the copies.
//
// The game's frame. While its main thread makes frame N, frame N-2 is finished on the console's GPU and N-1 is in flight there. At the end
// of N-1's work on the CPU the main thread
//   1. waits for N-2's fence (nvnSyncWait at 0x8042cde0),
//   2. does what may change only while the GPU is idle (~20 pages a frame), and reads some of N-2's results,
//   3. signals the event N-1's command buffers wait for (nvnEventSignal at 0x8348c78c), and goes on to N.
//
// Here the render thread is the GPU's front end, and it needs step 3 before it can record N-1's draws. With the plain wait at step 1 the GPU
// therefore had nothing to do from the end of N-2 until the first parts of N-1 were recorded, and again between them: 2.5 to 4.5 ms of an 18 to 20 ms frame in Hyrule
// Field at 1440p on a PS5 Pro (the `vk: frame overlap` lines). In the console's order:
//   1. returns once N-2 is recorded, when step 3 is still to come; the rest of that wait is owed,
//   3. is made, and the same thread then waits for the GPU to be done with N-2: the render thread records N-1 meanwhile, and N starts
//      with N-2 finished, as on the console. Nothing of the game's runs further ahead of the GPU than there.
//   A read of GPU results waits for nothing newer than what the game has waited for (read_rule).
// What is left to guard is step 2, which now runs while the GPU finishes N-2: a page it writes that N-2 had bound where it lies is learned,
// and bound as a copy from then on (WindowPages).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <vector>

namespace console_order {

/// What a read of GPU results waits for before the CPU goes on
enum class Read {
    Nothing,   // what wrote the range last is done
    Newer,     // the frame in flight writes it: the console's CPU reads what is there, and so does this one
    Writer,    // written by the frame the game was let on ahead of: that writer's part of it
    Owed,      // the same, with a newer writer over it: that whole frame
};
/// writer: the newest submission that wrote any of the range (its timeline value; 0: none), done: how far the GPU is, owed: the
/// fence the game was let on with before the GPU had reached it (0: none, all it has waited for is done)
inline Read read_rule(uint64_t writer, uint64_t done, uint64_t owed) {
    if (!writer || writer <= done) return Read::Nothing;
    if (!owed || owed <= done) return Read::Newer;
    return writer <= owed ? Read::Writer : Read::Owed;
}

/// The last presents' values and the submission before each: whether a fence the game waits for ends a frame. One lock's (vk_replay.cpp)
class FrameFences {
public:
    void submit(uint64_t v) { last_submit_ = v; }
    void present(uint64_t v) { at_[n_++ % kKept] = {v, last_submit_}; }
    bool ends_frame(uint64_t f) const {
        if (!f) return false;
        for (const Frame& a : at_)
            if (a.present && (a.present == f || a.submit == f)) return true;
        return false;
    }

private:
    static constexpr size_t kKept = 32;
    struct Frame { uint64_t present = 0, submit = 0; };
    Frame at_[kKept];
    size_t n_ = 0;
    uint64_t last_submit_ = 0;
};

/// Where the GPU last read a range that step 2 reads and then writes itself (a sum set back to zero, a block filled anew): done with its
/// writer's part, the GPU may still have a later part of the same frame that reads what the writer made. The newest reading part of the last two
/// submissions that had one, by the submission's value: the one asked for may have a newer one behind it already
struct Readers {
    uint64_t value = 0, part = 0, value_before = 0, part_before = 0;
    void read(uint64_t v, uint64_t p) {
        if (v != value) value_before = value, part_before = part, value = v;
        part = p;
    }
    /// The newest part up to submission v that read it (0: none known)
    uint64_t upto(uint64_t v) const { return value <= v ? part : value_before <= v ? part_before : 0; }
};

/// The pages step 2 writes that the frame before had bound, learned as the game runs. The GPU may still read them for that
/// frame when the CPU changes them, so from then on a bind that touches one is made as a copy (vk_memory.cpp memory_co_bind).
/// Nearly all step 2 writes is N-1's own half of double-buffered blocks, which N-2 never bound, so this stays small or empty.
/// One thread (the render thread's). A page is learned after it was written under a frame once: that one time it was not guarded
class WindowPages {
public:
    static constexpr unsigned kPageShift = 12;
    static constexpr uint64_t kPages = 1ull << 27;               // (the guest window: 512 GB)
    static constexpr unsigned kChunkShift = 18;                  // (1 GB of guest memory a chunk: 32 KB of bits)
    static constexpr size_t kChunks = (size_t)(kPages >> kChunkShift);
    static constexpr size_t kMostRanges = 1u << 15;              // (a frame's distinct ranges kept: the log is 256 KB at most)
    static constexpr size_t kMostLearned = 1u << 14;
    static constexpr uint64_t kForget = 3600;                    // (frames a learned page may go unwritten before it is let go)
    static constexpr uint64_t kWarm = 240, kEvery = 7;           // (every frame noted this long after a find; one in this many else:
                                                                 // an odd count, so both halves of double-buffered blocks are looked at)

    /// The frame recorded now is over; the next one's binds follow
    void frame_end() {
        frame_++;
        prev_.swap(cur_), cur_.clear();
        prev_noted_ = noting_;
        noting_ = frame_ < warm_until_ || frame_ % kEvery == 0;
        if (noting_) std::fill(std::begin(filter_), std::end(filter_), ~0ull);
        if (frame_ % 512 == 0) forget();
    }
    bool noting() const { return noting_; }
    bool any() const { return any_; }
    size_t learned() const { return learned_.size(); }
    /// How often the learned pages have changed, and each of them
    uint64_t changes() const { return changes_; }
    template <class F>
    void each_learned(F f) const {
        for (const auto& [p, at] : learned_) f(p);
    }
    uint64_t frame() const { return frame_; }

    /// (while noting()) a range bound where the game keeps it
    void note(uint64_t guest, uint64_t size) {
        if (!size || guest >> kPageShift >= kPages) return;
        const uint64_t a = guest >> kPageShift, b = std::min((guest + size - 1) >> kPageShift, kPages - 1);
        const uint64_t key = a << 32 | b;
        uint64_t& f = filter_[(a ^ a >> 7 ^ b << 3) & (kFilter - 1)];
        if (f == key) return;
        f = key;
        if (cur_.size() < kMostRanges) cur_.push_back(key);
    }
    /// Whether a learned page is in the range
    bool hit(uint64_t guest, uint64_t size) const {
        if (!any_ || !size) return false;
        uint64_t p = guest >> kPageShift;
        const uint64_t e = std::min((guest + size - 1) >> kPageShift, kPages - 1);
        while (p <= e) {
            const uint64_t* c = chunks_[p >> kChunkShift].get();
            if (!c) {
                p = ((p >> kChunkShift) + 1) << kChunkShift;
                continue;
            }
            const uint64_t in = p & ((1ull << kChunkShift) - 1), bit = in & 63, left = e - p;
            uint64_t w = c[in >> 6] >> bit;
            if (left < 63 - bit) w &= (2ull << left) - 1;
            if (w) return true;
            p += 64 - bit;
        }
        return false;
    }
    /// Step 2's pages (ascending or not) as the signal brings them: those the frame before bound are learned. How many are new
    /// (the frame before's binds: its present was recorded before this signal's job, so they are prev_)
    size_t window(const uint32_t* pages, size_t n) {
        if (!n) return 0;
        if (any_)
            for (size_t i = 0; i < n; i++)
                if (auto it = learned_.find(pages[i]); it != learned_.end()) it->second = frame_;
        if (!prev_noted_ || prev_.empty()) return 0;
        sorted_.assign(pages, pages + n);
        std::sort(sorted_.begin(), sorted_.end());
        size_t added = 0;
        for (const uint64_t key : prev_) {
            const uint32_t a = (uint32_t)(key >> 32), b = (uint32_t)key;
            if (b < sorted_.front() || a > sorted_.back()) continue;
            for (auto it = std::lower_bound(sorted_.begin(), sorted_.end(), a); it != sorted_.end() && *it <= b; ++it) added += learn(*it);
        }
        if (added) warm_until_ = frame_ + kWarm;
        return added;
    }
    void clear() {
        learned_.clear();
        changes_++;
        for (auto& c : chunks_) c.reset();
        any_ = false;
        warm_until_ = frame_ + kWarm;
    }

private:
    static constexpr size_t kFilter = 256;

    bool learn(uint32_t page) {
        if (page >= kPages) return false;
        if (learned_.size() >= kMostLearned && !learned_.count(page)) clear();   // (a pool being filled, not a frame's update: start over)
        const auto [it, fresh] = learned_.try_emplace(page, frame_);
        if (!fresh) return false;
        changes_++;
        auto& c = chunks_[page >> kChunkShift];
        if (!c) c = std::make_unique<uint64_t[]>((1ull << kChunkShift) / 64);
        const uint32_t in = page & ((1u << kChunkShift) - 1);
        c[in >> 6] |= 1ull << (in & 63);
        any_ = true;
        return true;
    }
    void forget() {
        for (auto it = learned_.begin(); it != learned_.end();) {
            if (frame_ - it->second < kForget) { ++it; continue; }
            const uint32_t in = it->first & ((1u << kChunkShift) - 1);
            if (auto& c = chunks_[it->first >> kChunkShift]) c[in >> 6] &= ~(1ull << (in & 63));
            it = learned_.erase(it);
            changes_++;
        }
        any_ = !learned_.empty();
    }

    std::unique_ptr<uint64_t[]> chunks_[kChunks];
    std::unordered_map<uint32_t, uint64_t> learned_;   // page -> the frame it was last written in step 2
    std::vector<uint64_t> cur_, prev_;                 // first page << 32 | last page: this frame's binds, the one before's
    std::vector<uint32_t> sorted_;
    uint64_t filter_[kFilter]{};
    uint64_t frame_ = 0, warm_until_ = kWarm, changes_ = 0;
    bool noting_ = false, prev_noted_ = false, any_ = false;
};

}   // namespace console_order
