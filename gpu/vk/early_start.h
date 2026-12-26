// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v0.9.0, RX_VK_EARLY_START) A frame's recording begun before the game's signal.
//
// The game hands a frame's commands over and then, once the GPU is done with the frame before (console_order.h step 1), writes the last of the frame's data, some
// 100 pages, and signals the event the commands wait for. The render thread is the GPU's front end here, and stopped at that wait like the console's: 4 to 5 ms a frame
// with the whole frame in hand, after which the GPU waited as long for the first parts of it. Now it goes on past the wait, into one part of a recording that is
// handed to nobody. What the game may still change by the signal is kept account of here, and put right once the signal and its pages are there. Only then does the part end
// and go to the GPU, and the frame goes on as ever.
//
// What recording takes from the game's memory, or leaves there, and what becomes of it:
//  - what the GPU reads where it lies: nothing to do, it reads it after the signal as before;
//  - a copy made for the GPU: made again if its pages have changed since;
//  - bytes the frame before is still writing on the GPU: a copy of them is made as they are now and made again at the signal, whatever became of their pages; a word
//    is gone by as it is and compared at the signal, the stream's own updates over both. (v0.9.1: waiting for them, once a frame, took 80 % of the lead: 3.7 of
//    4.6 ms.) A page whose word was another one by then is waited for from there on;
//  - the small buffers searched for pointers (vk_bank.cpp pointer_table), to bind the pools they point into: what counts is the pool each word points into, if any.
//    The GPU's own counters lie in one of them (OoT's mesh draws): that search was the one wait a frame left in v0.9.1, 3.4 of the 4.7 ms;
//  - words the recording goes by itself (textures' handles, a dispatch's size, a condition's two values): compared with what is there at the signal. One that
//    changed was gone by wrongly, for that frame: counted, told, and with many of them the early start rests (Guard). Measured on v0.8.100, a PS5 Pro in Hyrule
//    Field, Kakariko and at Lake Hylia: 45 frames of some 24,000, a thing that appeared or went that frame;
//  - what it writes there itself on the CPU (counters' reports, small clears): kept back until the signal, when it may first be there on the console, and seen
//    meanwhile by its own reads alone;
//  - the marks of what the GPU will have written, which the game's reads of results are timed by: kept back too.
//
// One thread's, no Vulkan: tests/test_early_start.py
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mkwvk::early_start {

class Account {
public:
    struct Result {
        int64_t copies = 0, copy_bytes = 0, again = 0, again_bytes = 0;   // (copies made; those of them made again)
        int64_t words = 0, looked = 0, changed = 0;                       // (words gone by; those on pages that changed; those that did)
        int64_t conditions = 0, turned = 0;                               // (conditions gone by; those that are the other way round now)
        int64_t writes = 0, marks = 0;
        int64_t left = 0;                                                 // (copies and words taken while the GPU still wrote there)
    };
    /// A copy of [gpu, gpu + n) was made at dst (memory the GPU has not been given yet), with the newest page generation gen. left: the GPU still writes there, for
    /// the frame before: it is made again at the signal in any case
    void copy(uint64_t gpu, uint8_t* dst, uint64_t n, uint64_t gen, bool left = false) { add({kCopy, gpu, n, gen, 0, dst, 0, 0, false, left}); }
    /// The same, with the first `lim` (from `first` on) of the stream's own updates over it
    void overlay(uint64_t gpu, uint8_t* dst, uint64_t n, uint64_t gen, size_t first, size_t lim, bool left = false) { add({kOverlay, gpu, n, gen, 0, dst, first, lim, false, left}); }
    /// The recording goes by these bytes, read from there
    void word(uint64_t gpu, const void* bytes, uint64_t n, uint64_t gen) { add({kWord, gpu, n, gen, keep(bytes, n), nullptr, 0, 0, false, false}); }
    /// Bytes searched for pointers: the recording goes by the pool each of their 8 byte words points into (settle's region), not by the words
    void pointers(uint64_t gpu, const void* bytes, uint64_t n, uint64_t gen, bool left) { add({kPointers, gpu, n & ~7ull, gen, keep(bytes, n & ~7ull), nullptr, 0, 0, false, left}); }
    /// The same with the GPU still writing there: the bytes with the first `lim` of the stream's updates over them, looked at again at the signal in any case
    void word_left(uint64_t gpu, const void* bytes, uint64_t n, size_t lim) { add({kWord, gpu, n, 0, keep(bytes, n), nullptr, 0, lim, false, true}); }
    /// The recording goes by whether the 8 bytes at gpu and those at gpu + 16 are the same, read as they lay there (a condition: the GPU may write them)
    void condition(uint64_t gpu, bool same) { add({kCondition, gpu, 24, 0, 0, nullptr, 0, 0, same, false}); }
    /// Bytes the recording writes there itself
    void write(uint64_t gpu, const void* bytes, uint64_t n) {
        if (!n) return;
        const size_t b = keep(bytes, n);
        writes_.push_back({at_.size(), gpu, n, b});
        add({kWrite, gpu, n, 0, b, nullptr, 0, 0, false, false});
        w_lo_ = std::min(w_lo_, gpu), w_hi_ = std::max(w_hi_, gpu + n);
    }
    /// Bytes just read from there, with what the recording has written so far over them
    void see(uint64_t gpu, void* bytes, uint64_t n) const {
        if (gpu < w_hi_ && w_lo_ < gpu + n) over(gpu, bytes, n, at_.size());
    }
    /// A mark of a GPU write (kind: the caller's)
    void mark(int kind, uint64_t lo, uint64_t hi, uint64_t value, uint64_t part) { marks_.push_back({kind, lo, hi, value, part}); }

    /// The signal is there, and the pages that came with it. H:
    ///   bool changed(gpu, n, gen)                 any page of it written since generation gen
    ///   bool read(gpu, dst, n, live)              the bytes as submitted, or (live) as they lie there
    ///   void write(gpu, bytes, n)                 into the game's memory
    ///   void updates(gpu, dst, n, first, lim)     the stream's own updates over dst
    ///   uint64_t region(v)                        the pool a word found there points into, 0: none
    ///   void mark(kind, lo, hi, value, part)
    ///   void wrong(gpu, was, is, n)               a word gone by was another one
    ///   void turned(gpu, same)                    a condition's two values are the same now and were not, or the other way round
    /// In the order of the recording, so that each read sees what was written before it and nothing after
    template <class H>
    Result settle(H&& h) {
        Result r;
        for (size_t i = 0; i < at_.size(); i++) {
            const Entry& e = at_[i];
            switch (e.kind) {
            case kWrite: h.write(e.gpu, bytes_.data() + e.bytes, e.n), r.writes++; break;
            case kCopy: case kOverlay:
                r.copies++, r.copy_bytes += (int64_t)e.n, r.left += e.left;
                if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;
                tmp_.resize((size_t)e.n);   // (dst may be memory that is slow to read)
                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;
                over(e.gpu, tmp_.data(), e.n, i);
                if (e.kind == kOverlay) h.updates(e.gpu, tmp_.data(), e.n, e.first, e.lim);
                std::memcpy(e.dst, tmp_.data(), (size_t)e.n);
                r.again++, r.again_bytes += (int64_t)e.n;
                break;
            case kWord:
                r.words++, r.left += e.left;
                if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;
                r.looked++;
                tmp_.resize((size_t)e.n);
                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;
                over(e.gpu, tmp_.data(), e.n, i);
                if (e.left) h.updates(e.gpu, tmp_.data(), e.n, e.first, e.lim);
                if (std::memcmp(tmp_.data(), bytes_.data() + e.bytes, (size_t)e.n)) r.changed++, h.wrong(e.gpu, bytes_.data() + e.bytes, tmp_.data(), e.n);
                break;
            case kPointers: {
                r.words++, r.left += e.left;
                if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;
                r.looked++;
                tmp_.resize((size_t)e.n);
                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;
                over(e.gpu, tmp_.data(), e.n, i);
                bool same = true;
                for (size_t k = 0; k < e.n; k += 8) {
                    uint64_t was, is;
                    std::memcpy(&was, bytes_.data() + e.bytes + k, 8), std::memcpy(&is, tmp_.data() + k, 8);
                    same &= was == is || h.region(was) == h.region(is);
                }
                if (!same) r.changed++, h.wrong(e.gpu, bytes_.data() + e.bytes, tmp_.data(), e.n);
                break;
            }
            case kCondition: {
                r.conditions++;
                uint8_t v[24]{};
                if (!h.read(e.gpu, v, sizeof v, true)) break;
                over(e.gpu, v, sizeof v, i);
                const bool same = !std::memcmp(v, v + 16, 8);
                if (same != e.same) r.turned++, h.turned(e.gpu, same);
                break;
            }
            }
        }
        for (const Mark& m : marks_) h.mark(m.kind, m.lo, m.hi, m.value, m.part), r.marks++;
        clear();
        return r;
    }
    void clear() { at_.clear(), bytes_.clear(), marks_.clear(), writes_.clear(), w_lo_ = ~0ull, w_hi_ = 0; }
    bool empty() const { return at_.empty() && marks_.empty(); }

private:
    enum Kind : uint8_t { kCopy, kOverlay, kWord, kPointers, kCondition, kWrite };
    struct Entry { Kind kind; uint64_t gpu, n, gen; size_t bytes; uint8_t* dst; size_t first, lim; bool same, left; };
    struct Write { size_t at; uint64_t gpu, n; size_t bytes; };
    struct Mark { int kind; uint64_t lo, hi, value, part; };
    void add(const Entry& e) { if (e.n) at_.push_back(e); }
    size_t keep(const void* b, uint64_t n) {
        const size_t at = bytes_.size();
        bytes_.insert(bytes_.end(), (const uint8_t*)b, (const uint8_t*)b + n);
        return at;
    }
    /// The writes among the first `upto` entries over dst, the bytes of [gpu, gpu + n)
    void over(uint64_t gpu, void* dst, uint64_t n, size_t upto) const {
        if (gpu >= w_hi_ || w_lo_ >= gpu + n) return;
        for (const Write& w : writes_) {
            if (w.at >= upto) return;
            const uint64_t lo = std::max(gpu, w.gpu), hi = std::min(gpu + n, w.gpu + w.n);
            if (lo < hi) std::memcpy((uint8_t*)dst + (lo - gpu), bytes_.data() + w.bytes + (lo - w.gpu), (size_t)(hi - lo));
        }
    }
    std::vector<Entry> at_;
    std::vector<uint8_t> bytes_, tmp_;
    std::vector<Mark> marks_;
    std::vector<Write> writes_;
    uint64_t w_lo_ = ~0ull, w_hi_ = 0;   // (all the writes lie in it)
};

/// When a frame may begin early: all of its submissions are in hand, as many as the last frames had, and nothing went wrong lately
class Guard {
public:
    static constexpr int kSame = 4;                      // (frames in a row with as many submissions)
    static constexpr int64_t kWindow = 600, kMostWrong = 40, kMostLost = 6, kRest = 3600;   // (frames)
    void submit() { now_++; }
    /// The signal of a frame: how many submissions it had
    void signal() {
        same_ = now_ == expect_ ? std::min(same_ + 1, kSame) : 0;
        expect_ = now_, now_ = 0, frame_++;
        if (frame_ % kWindow == 0) wrong_ = lost_ = 0;
    }
    bool due() const { return expect_ > 0 && same_ >= kSame && now_ == expect_ && frame_ >= rest_until_; }
    /// A frame that went by a word which changed; a signal that did not come in time. true: a rest begins with it
    bool wrong() { return ++wrong_ >= kMostWrong && rest(); }
    bool lost() { return ++lost_ >= kMostLost && rest(); }
    bool resting() const { return frame_ < rest_until_; }

private:
    bool rest() {
        rest_until_ = frame_ + kRest, wrong_ = lost_ = 0;
        return true;
    }
    int now_ = 0, expect_ = 0, same_ = 0;
    int64_t frame_ = 0, rest_until_ = 0, wrong_ = 0, lost_ = 0;
};

}  // namespace mkwvk::early_start
