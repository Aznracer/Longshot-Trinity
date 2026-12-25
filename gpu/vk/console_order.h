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
// step 2 writes is under the GPU, wherever the tail was thought to begin: a wrong guess costs time, never a picture. (v0.8.93 let the game
// on at once and copied only pages seen written under a frame before. The scene's draws were among those with copies, some 800 a frame, and what programs
// read by pointers, the grass's among them, was not guarded)
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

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
