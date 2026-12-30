// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.1) RX_VK_TEXEL_THREADS: a texture's block-linear levels are laid out row by row by helper threads, into the staging memory that the recording's copies read, while the
// render thread goes on recording. The pool alone, no Vulkan: tests/test_texel_pool.py; vk_texture.cpp has what is handed over and vk_replay.cpp where it is waited for.
//
// Turning the camera back in Hyrule Field makes 100 to 500 textures again in one frame, 40 to 170 MB, and an arrival more. The render thread laid them out one after another at some 7 GB a
// second: 9 of the 23 ms of such a frame, 27 of the 48 of the worst (v1.5.1's first run, December 28, 2026). Several threads did it for a level of 16 MB and more alone.
//
// finish() is called before anything recorded is sent to the GPU: the caller lays out what nobody has begun and waits for the rest. So the GPU never reads a texel that is not there yet, and
// the game's memory is read before the submission whose end lets the game change it, as before.
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace mkwvk::texel_pool {

/// A level's rows, or some of them. `own`: their bytes where they were gathered (src points into it), empty where they are read in place
struct Job {
    uint8_t* out = nullptr;
    uint64_t out_n = 0;
    const uint8_t* src = nullptr;
    uint64_t src_n = 0;
    uint32_t bpb = 0, width = 0, height = 0, depth = 1, tile_h = 0, tile_d = 0;
    void* memory = nullptr;   // (out's allocation and place in it: whoever writes it publishes it)
    uint64_t memory_at = 0;
    std::vector<uint8_t> own;
};

constexpr uint64_t kLeast = 16u << 10;    // (bytes: a smaller level is laid out faster than it is handed over)
constexpr uint64_t kPiece = 1u << 20;     // (a level of 2D is handed over in pieces of about so much)
constexpr int64_t kLookNs = 50'000;       // (a helper with nothing to do looks for so long before it sleeps: a turn's textures come one every 50 to 70 us)

/// How many of a level's `rows` rows of GOB blocks, `row_bytes` each once laid out, go into one piece
inline uint32_t piece_rows(uint32_t rows, uint64_t row_bytes) {
    const uint64_t n = row_bytes ? kPiece / row_bytes : rows;
    return n < 1 ? 1 : n > rows ? rows : (uint32_t)n;
}

struct Counts { int64_t jobs = 0, bytes = 0, helpers_ns = 0, own_ns = 0, wait_ns = 0, waits = 0, most_bytes = 0, most_wait_ns = 0; };

class Pool {
public:
    using Run = void (*)(Job&);
    using Start = void (*)();
    /// `n` helpers; run lays one job out (it must not throw), start is called in each as it begins
    Pool(int n, Run run, Start start) : run_(run), start_(start), wanted_(n) {}
    Pool(const Pool&) = delete;
    ~Pool() {
        {
            std::lock_guard lk(mu_);
            stop_ = true;
        }
        some_.notify_all();
        for (std::thread& t : threads_) t.join();
    }
    /// Whether there are helpers: they are started here, the first time (none could be: false, and the caller does its own)
    bool ready() {
        if (state_.load(std::memory_order_acquire)) return state_.load(std::memory_order_relaxed) > 0;
        std::lock_guard lk(mu_);
        if (state_.load(std::memory_order_relaxed)) return state_.load(std::memory_order_relaxed) > 0;
        for (int i = 0; i < wanted_; i++) {
            try {
                threads_.emplace_back([this] { helper(); });
            } catch (...) {
                break;   // (as many as there are)
            }
        }
        state_.store(threads_.empty() ? -1 : (int)threads_.size(), std::memory_order_release);
        return !threads_.empty();
    }
    void push(Job&& j) {
        bool wake;
        {
            std::lock_guard lk(mu_);
            counts_.jobs++, counts_.bytes += (int64_t)j.out_n, since_ += (int64_t)j.out_n;
            queue_.push_back(std::move(j));
            queued_.store((int)queue_.size(), std::memory_order_release);
            wake = asleep_ > 0 && (int)queue_.size() > looking_;
        }
        if (wake) some_.notify_one();
    }
    /// Everything handed over so far is laid out when it returns; the caller takes its share of what nobody has begun
    void finish() {
        // (the queue first: whoever takes the last job counts it as open before the queue is seen empty. The other way round one could be taken between the two looks)
        if (!queued_.load(std::memory_order_acquire) && !open_.load(std::memory_order_acquire)) return;
        std::unique_lock lk(mu_);
        int64_t own = 0, waited = 0;
        while (!queue_.empty()) {
            Job j = take();
            lk.unlock();
            const auto t0 = now();
            run_(j);
            own += since(t0);
            j = {};
            lk.lock();
            open_.fetch_sub(1, std::memory_order_release);
        }
        if (open_.load(std::memory_order_acquire)) {
            const auto t0 = now();
            waiting_++;
            done_.wait(lk, [&] { return queue_.empty() && !open_.load(std::memory_order_acquire); });
            waiting_--;
            waited = since(t0);
            counts_.waits++;
        }
        counts_.own_ns += own, counts_.wait_ns += waited;
        if (since_ > counts_.most_bytes) counts_.most_bytes = since_;
        if (own + waited > counts_.most_wait_ns) counts_.most_wait_ns = own + waited;
        since_ = 0;
    }
    /// What it did since it was asked last
    Counts counts() {
        std::lock_guard lk(mu_);
        return std::exchange(counts_, {});
    }

private:
    using Clock = std::chrono::steady_clock;
    static Clock::time_point now() { return Clock::now(); }
    static int64_t since(Clock::time_point t0) { return std::chrono::duration_cast<std::chrono::nanoseconds>(now() - t0).count(); }
    Job take() {   // (mu_ held)
        Job j = std::move(queue_.front());
        queue_.pop_front();
        open_.fetch_add(1, std::memory_order_relaxed);   // (before the queue is seen shorter: finish() looks at both)
        queued_.store((int)queue_.size(), std::memory_order_release);
        return j;
    }
    void helper() {
        if (start_) start_();
        std::unique_lock lk(mu_);
        while (!stop_) {
            if (queue_.empty()) {
                looking_++;
                lk.unlock();
                for (const auto t0 = now(); !queued_.load(std::memory_order_acquire) && since(t0) < kLookNs;) {
#if defined(__x86_64__) || defined(_M_X64)
                    __builtin_ia32_pause();
#endif
                }
                lk.lock();
                looking_--;
                if (queue_.empty() && !stop_) {
                    asleep_++;
                    some_.wait(lk, [&] { return stop_ || !queue_.empty(); });
                    asleep_--;
                }
                continue;
            }
            Job j = take();
            lk.unlock();
            const auto t0 = now();
            run_(j);
            const int64_t ns = since(t0);
            j = {};   // (its bytes given back here, not under the lock)
            lk.lock();
            counts_.helpers_ns += ns;
            if (open_.fetch_sub(1, std::memory_order_release) == 1 && queue_.empty() && waiting_) done_.notify_all();
        }
    }

    const Run run_;
    const Start start_;
    const int wanted_;
    std::atomic<int> state_{0};   // (0: not started, -1: none could be, else how many)
    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable some_, done_;
    std::deque<Job> queue_;               // (mu_)
    std::atomic<int> queued_{0}, open_{0};   // (written under mu_; open_: taken and not laid out yet)
    int asleep_ = 0, looking_ = 0, waiting_ = 0;   // (mu_)
    bool stop_ = false;
    int64_t since_ = 0;   // (bytes handed over since the last finish)
    Counts counts_;
};

}   // namespace mkwvk::texel_pool
