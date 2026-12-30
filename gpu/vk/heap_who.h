// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v2.0.0) Who holds the title's heap: one block noted in each kEvery bytes a thread asks for, with where it was asked for, until it is freed. What is held is then known by
// its askers, whatever its sizes. A test build's (host/test_build.h TRINITY_TEST_HEAP; vk_heap_who.cpp has operator new and delete, and the log's lines).
//
// In twenty minutes of play through 16 places (December 28, 2026) what is neither the game's memory nor the graphics driver's grew from 1.4 to 2.05 GB, with every place new to the session and
// never for one seen before, and the last warp was short of just that. Nothing in the log said whose it is.
//
// Nothing here asks for memory. The rule alone: tests/test_heap_who.py
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

namespace mkwvk::heap_who {

/// A lock that is ready before any constructor has run: the first blocks are asked for by those
struct Lock {
    std::atomic<bool> held{false};
    void lock() {
        for (int tries = 0; held.exchange(true, std::memory_order_acquire); tries++)
            if (tries > 200) std::this_thread::yield();
    }
    void unlock() { held.store(false, std::memory_order_release); }
};

constexpr int64_t kEvery = 256 << 10;
constexpr int kDepth = 12;

struct Stack { uintptr_t pc[kDepth]; int64_t bytes, blocks; };

/// A count: how many bytes the block of `n` just asked for stands for, 0 for most
struct alignas(64) Pace {
    std::atomic<int64_t> left{kEvery};
    int64_t step(size_t n) {
        int64_t was = left.load(std::memory_order_relaxed);
        for (;;) {
            const int64_t now = was - (int64_t)n, k = now > 0 ? 0 : 1 + -now / kEvery;
            if (left.compare_exchange_weak(was, now + k * kEvery, std::memory_order_relaxed)) return k * kEvery;
        }
    }
};
/// Some of those, for threads to take by where their stack is, so that two at once seldom meet at one. Not one a thread: the console's thread-local storage is emulated, and asks the
/// heap for its memory at a thread's first look at it
struct Paces {
    Pace all[64];
    int64_t step(uintptr_t stack, size_t n) { return all[(uint64_t)(stack >> 16) * 0x9E3779B97F4A7C15ull >> 58].step(n); }
};

class Table {
public:
    static constexpr size_t kStacks = 8192, kBlocks = 65536, kFilter = 1 << 18;

    void note(void* p, int64_t bytes, const uintptr_t (&pc)[kDepth]) {
        std::lock_guard lk(mu_);
        const int32_t s = stack(pc);
        const int32_t b = s < 0 ? -1 : free_ ? free_ - 1 : used_ < (int32_t)kBlocks ? used_ : -1;
        if (b < 0) return void(lost_ += bytes);
        if (free_) free_ = blocks_[b].next;
        else used_++;
        int32_t& head = heads_[slot(p) % kHeads];
        blocks_[b] = {p, bytes, s, head};
        head = b + 1;
        stacks_[s].bytes += bytes, stacks_[s].blocks++, bytes_ += bytes, n_++;
        __atomic_fetch_add(&filter_[slot(p) % kFilter], 1, __ATOMIC_RELEASE);
    }
    /// A block is freed. (Before it is: another thread may be given it at once)
    void gone(void* p) {
        if (!__atomic_load_n(&filter_[slot(p) % kFilter], __ATOMIC_ACQUIRE)) return;
        std::lock_guard lk(mu_);
        for (int32_t* at = &heads_[slot(p) % kHeads]; *at; at = &blocks_[*at - 1].next) {
            Block& b = blocks_[*at - 1];
            if (b.p != p) continue;
            const int32_t i = *at;
            *at = b.next;
            stacks_[b.stack].bytes -= b.bytes, stacks_[b.stack].blocks--, bytes_ -= b.bytes, n_--;
            b = {nullptr, 0, 0, free_}, free_ = i;
            __atomic_fetch_sub(&filter_[slot(p) % kFilter], 1, __ATOMIC_RELEASE);
            return;
        }
    }
    /// The `most` askers that hold the most now, the largest first
    int top(Stack* out, int most) {
        std::lock_guard lk(mu_);
        int n = 0;
        for (const Stack& s : stacks_) {
            if (s.bytes <= 0) continue;
            int at = n < most ? n++ : most;
            for (; at > 0 && out[at - 1].bytes < s.bytes; at--)
                if (at < most) out[at] = out[at - 1];
            if (at < most) out[at] = s;
        }
        return n;
    }
    int64_t bytes() const { return bytes_; }
    int64_t blocks() const { return n_; }
    int64_t lost() const { return lost_; }

private:
    static constexpr size_t kHeads = 16384;
    struct Block { void* p; int64_t bytes; int32_t stack, next; };   // (next: its place + 1)
    static size_t slot(const void* p) { return (size_t)(((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull >> 40); }
    int32_t stack(const uintptr_t (&pc)[kDepth]) {
        uint64_t h = 0;
        for (const uintptr_t x : pc) h = (h ^ x) * 0x100000001B3ull;
        for (size_t i = (size_t)(h >> 20) % kStacks, tries = 0; tries < 64; tries++, i = (i + 1) % kStacks) {
            if (!stacks_[i].pc[0]) return std::memcpy(stacks_[i].pc, pc, sizeof pc), (int32_t)i;
            if (!std::memcmp(stacks_[i].pc, pc, sizeof pc)) return (int32_t)i;
        }
        return -1;
    }
    Lock mu_;
    Stack stacks_[kStacks]{};
    Block blocks_[kBlocks]{};
    int32_t heads_[kHeads]{}, used_ = 0, free_ = 0;
    uint16_t filter_[kFilter]{};   // (plain, with the compiler's atomics: a quarter of a million constructors are more than a compiler runs for a table that must be there from the start)
    int64_t bytes_ = 0, n_ = 0, lost_ = 0;
};

}  // namespace mkwvk::heap_who
