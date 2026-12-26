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
//   1. returns once N-2 is recorded and the GPU is past the last work of it that reads the game's memory where it lies (InPlaceParts), when
//      step 3 is still to come; the rest of that wait is owed,
//   3. is made, and the same thread then waits for the GPU to be done with N-2: the render thread records N-1 meanwhile, and N starts
//      with N-2 finished, as on the console. Nothing of the game's runs further ahead of the GPU than there.
//   A read of GPU results waits for nothing newer than what the game has waited for (read_rule).
// Step 2 now runs while the GPU finishes N-2's tail: the passes over the whole picture, the interface, the present. A part of the submission
// ends right before it (Tail, by where the frame before's began), and from there on every bind of the game's memory is a copy made as the
// work is recorded (vk_memory.cpp memory_co_bind). What cannot be one, or reads by pointers alone, is noted and waited for in step 1. So nothing
// step 2 writes is under the GPU, wherever the tail was thought to begin: a wrong guess costs time, never a picture.
// Before the tail there are copies too, for another reason: the game changes some blocks before step 1, as soon as it has handed a frame over (WindowPages),
// with the frame before still on the GPU here. Far rocks in Hyrule Field went black for a frame as Epona dashed. v0.8.93 copied those pages and the
// rocks held, but took their bytes as captured alone, without what the GPU itself had written there since: grass and foliage shimmered. v0.8.94 made no copies
// before the tail, and the rocks were back. Now a copy is made where the captured bytes are the ones that lie there, or where the CPU alone has written since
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

/// The newest part recorded that reads the game's memory where it lies, as it was when each submission was recorded whole. In the order of the recording, not
/// by the parts' own submissions: one recording may hold several. One lock's (vk_memory.cpp)
class InPlaceParts {
public:
    void note(uint64_t part) { newest_ = std::max(newest_, part); }
    /// Submission `value` is recorded whole now (they only grow)
    void recorded(uint64_t value) { at_[n_++ % kKept] = {value, newest_}; }
    /// The newest such part recorded up to submission `value`: false when that is not known
    bool upto(uint64_t value, uint64_t* part) const {
        const At* found = nullptr;
        for (const At& a : at_)
            if (a.value >= value && (!found || a.value < found->value)) found = &a;
        if (!value || !found) return false;
        *part = found->part;
        return true;
    }

private:
    static constexpr size_t kKept = 64;
    struct At { uint64_t value = 0, part = 0; };
    At at_[kKept];
    size_t n_ = 0;
    uint64_t newest_ = 0;
};

/// The pages the game writes between handing a frame over and its signal, that the frame before had bound: it is still on the GPU then (WindowPages::window). On
/// the console the GPU has passed those binds by that time; here it is several milliseconds behind, and draws with whatever half of the change it meets. Each is
/// learned the first time, and bound as a copy from then on (vk_memory.cpp memory_co_bind). The render thread's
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

/// The guest pages something was noted in lately: for 64 to 128 frames. The render thread's
class RecentPages {
public:
    static constexpr uint64_t kFrames = 64;
    void note(uint64_t guest, uint64_t size) {
        each(guest, size, [&](uint64_t chunk, uint64_t word, uint64_t bits) {
            auto& c = now_[chunk];
            if (!c) c = std::make_unique<uint64_t[]>(kWords);
            c[word] |= bits;
            return false;
        });
    }
    bool any(uint64_t guest, uint64_t size) const {
        return each(guest, size, [&](uint64_t chunk, uint64_t word, uint64_t bits) {
            return (now_[chunk] && now_[chunk][word] & bits) || (old_[chunk] && old_[chunk][word] & bits);
        });
    }
    void frame_end() {
        if (++frame_ % kFrames) return;
        for (size_t i = 0; i < kChunks; i++) {
            std::swap(now_[i], old_[i]);
            if (now_[i]) std::fill_n(now_[i].get(), kWords, 0ull);
        }
    }

private:
    static constexpr unsigned kPageShift = 12, kChunkShift = 18;   // (1 GB of guest memory a chunk)
    static constexpr uint64_t kPages = 1ull << 27, kWords = (1ull << kChunkShift) / 64;
    static constexpr size_t kChunks = (size_t)(kPages >> kChunkShift);
    template <class F>
    static bool each(uint64_t guest, uint64_t size, F f) {
        if (!size || guest >> kPageShift >= kPages) return false;
        const uint64_t e = std::min((guest + size - 1) >> kPageShift, kPages - 1);
        for (uint64_t p = guest >> kPageShift; p <= e; p = (p | 63) + 1) {
            uint64_t bits = ~0ull << (p & 63);
            if (e - (p & ~63ull) < 63) bits &= (2ull << (e & 63)) - 1;
            if (f(p >> kChunkShift, (p & ((1ull << kChunkShift) - 1)) >> 6, bits)) return true;
        }
        return false;
    }
    std::unique_ptr<uint64_t[]> now_[kChunks], old_[kChunks];
    uint64_t frame_ = 0;
};

/// Where a frame's tail begins: at the program that came first after the last work of the frame before that reads the game's memory where it lies, the
/// so-manyth time it runs outside such work. A guess, that InPlaceParts makes safe. A program whose binds in the tail could not be copies twice in a
/// short time counts as such work for a while (stubborn), or the guess would swing between two places. The render thread's
class Tail {
public:
    static constexpr int kLeast = 3;               // (a tail of fewer works is not worth a part's end)
    static constexpr uint64_t kSoon = 240, kHeld = 1800;   // (frames)

    /// Right before a work of program `serial` (0: none bound): whether the frame's tail begins with it
    bool due(uint64_t serial) {
        if (began_ || !at_ || serial != at_ || stubborn(serial)) return false;
        return seen(serial).n + 1 == at_n_;
    }
    void begin() { began_ = true, begins_++; }
    bool began() const { return began_; }
    /// After a work: in_place, whether it read the game's memory where it lies. In the tail that is what its binds could not avoid
    void work(uint64_t serial, bool in_place) {
        works_++;
        if (in_place && began_) {
            Seen& s = seen(serial);
            if (s.failed && frame_ - s.failed < kSoon && s.failed != frame_) s.held = frame_ + kHeld;
            s.failed = frame_;
        }
        if (in_place || stubborn(serial)) {
            next_ = 0;
            return;
        }
        Seen& s = seen(serial);
        ++s.n;
        if (!next_) next_ = serial, next_n_ = s.n, next_work_ = works_;
    }
    /// A frame's present is recorded. Its works, and how many of them came after the last that read in place
    void frame_end(int64_t* works, int64_t* after) {
        *works = works_, *after = next_ ? works_ - next_work_ + 1 : 0;
        at_ = *after >= kLeast ? next_ : 0, at_n_ = next_n_;
        works_ = 0, next_ = 0, began_ = false, frame_++;
    }
    int64_t begins() const { return begins_; }

private:
    struct Seen { uint64_t serial = 0, frame = 0, failed = 0, held = 0; uint32_t n = 0; };
    Seen& seen(uint64_t serial) {
        Seen& s = seen_[(serial * 0x9E3779B97F4A7C15ull) >> 55];
        if (s.serial != serial) s = {serial, frame_, 0, 0, 0};
        if (s.frame != frame_) s.frame = frame_, s.n = 0;
        return s;
    }
    bool stubborn(uint64_t serial) const {
        const Seen& s = seen_[(serial * 0x9E3779B97F4A7C15ull) >> 55];
        return s.serial == serial && s.held > frame_;
    }
    Seen seen_[512]{};
    uint64_t at_ = 0, next_ = 0, frame_ = 1;
    uint32_t at_n_ = 0, next_n_ = 0;
    int64_t works_ = 0, next_work_ = 0, begins_ = 0;
    bool began_ = false;
};

}   // namespace console_order
