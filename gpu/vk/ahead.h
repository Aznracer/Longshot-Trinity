// (Longshot Trinity v1.4.0, after PC Longshot's #4220 by Veix and HumanBean, RX_VK_DRAW_AHEAD) A second thread beside the render thread: it walks the submission's command buffers
// up to kLead draws ahead of it with a copy of the state, and says of each plain draw which program and which pipeline it needs. The render thread takes that where everything it hangs
// on is as it was for the helper, and finds them itself, as before, where it is not. On the way the helper asks for the uniform blocks the draws will copy, so they are in the cache
// the two cores share.
//
// Not #4220's packets: those hold a draw's descriptors and buffers too. Here ~2,000 blocks a frame are copied into the recording as they are bound (console_order.h), a frame begins
// before the game's signal (early_start.h) and most draws of a busy scene go the short way (draw_runs.h), which a helper knows nothing of. A program and a pipeline are two pointers:
// one cache line a draw between the cores.
//
// This file is the hand-over alone: who is where, what may be read when. ahead_draw.h has what a packet says and when it holds, ahead_walk.h the helper's walk.
// No GPU, no game: tests/test_draw_ahead.py
#pragma once

#include <atomic>
#include <cstdint>

namespace mkwvk::ahead {

constexpr uint32_t kRing = 512, kLead = 320;   // (packets; how many draws ahead. A slot is written again only once the render thread is well past it)
static_assert(kLead < kRing / 2 + kRing / 4 && (kRing & (kRing - 1)) == 0);

inline void rest() {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

/// One draw as the helper found it. What the key says is there: the rest was written before it
struct alignas(64) Packet {
    std::atomic<uint64_t> key{0};   // (the draw's op and its job: key_of)
    const void* program = nullptr;  // (null: not known to the helper)
    void* pipeline = nullptr;       // (null: not known)
    uint64_t pipe_key = 0;          // (then its key, for the render thread to say)
    uint64_t reg = 0;               // (registrations_generation: what the textures' slots held)
    uint64_t targets = 0;           // (targets_sign)
    uint32_t pipes = 0;             // (pr_epoch: pipelines let go)
    uint8_t tonemap = 0;            // (which programs are the scene's: scene_tonemap_on)
};
static_assert(sizeof(Packet) == 64);

/// Between the two threads
struct Desk {
    // the render thread's
    alignas(64) std::atomic<uint32_t> asked{0};    // (jobs given)
    std::atomic<uint32_t> at{0};                   // (the draw it is at in this job, from 1)
    std::atomic<bool> stop{false};
    // the helper's
    alignas(64) std::atomic<uint32_t> done{0};     // (the last job it ended)
    std::atomic<uint32_t> asleep{0};
    // either's
    alignas(64) std::atomic<uint32_t> claimed{0};  // (the last job begun by the helper, or called off before it began)
    Packet ring[kRing];

    /// (an address has 47 bits; the job's low 16 above them, so a packet of an earlier job whose stream lay in the same place is none of this one's)
    static uint64_t key_of(const uint8_t* op, uint32_t job) { return ((uint64_t)(uintptr_t)op & 0xFFFFFFFFFFFFull) | (uint64_t)(job & 0xFFFF) << 48; }

    // ---- the render thread ----
    /// A job is given: what it says has been written, and nothing of it is written again before end(). True: the helper sleeps and is to be woken
    bool begin() {
        const uint32_t job = asked.load(std::memory_order_relaxed) + 1;
        if (!(job & 0xFFFF)) for (Packet& k : ring) k.key.store(0, std::memory_order_relaxed);   // (the numbers come round: nothing old is left. The helper is idle)
        at.store(0, std::memory_order_relaxed), stop.store(false, std::memory_order_relaxed);
        asked.store(job, std::memory_order_seq_cst);
        return asleep.load(std::memory_order_seq_cst) != 0;
    }
    /// It is over: called off if the helper has not begun it (a thread woken may take its time), else waited for, a draw's length at most
    void end() {
        const uint32_t job = asked.load(std::memory_order_relaxed);
        uint32_t before = job - 1;
        if (claimed.compare_exchange_strong(before, job, std::memory_order_acq_rel)) return;
        stop.store(true, std::memory_order_release);
        while (done.load(std::memory_order_acquire) != job) rest();
    }
    /// The next plain draw, its number in the job
    void draw(uint32_t n) { at.store(n, std::memory_order_release); }
    /// The helper's packet for it, or null
    const Packet* find(uint32_t n, const uint8_t* op) const {
        const Packet& k = ring[n & (kRing - 1)];
        return k.key.load(std::memory_order_acquire) == key_of(op, asked.load(std::memory_order_relaxed)) ? &k : nullptr;
    }

    // ---- the helper ----
    /// Whether the job is its own now
    bool claim(uint32_t job) {
        uint32_t before = job - 1;
        return claimed.compare_exchange_strong(before, job, std::memory_order_acq_rel);
    }
    void finish(uint32_t job) { done.store(job, std::memory_order_release); }
    enum Place { kOff, kLate, kReady };
    /// Draw n is next: ready to be prepared, already begun over there, or the job is over. Waits while it is too far ahead
    Place place(uint32_t n) const {
        for (;;) {
            const uint32_t over_there = at.load(std::memory_order_acquire);
            if (stop.load(std::memory_order_acquire)) return kOff;
            if (n <= over_there) return kLate;
            if (n - over_there <= kLead) return kReady;
            for (int i = 0; i < 32; i++) rest();
        }
    }
    /// The packet of draw n, to be filled in; put() gives it
    Packet& open(uint32_t n) {
        Packet& k = ring[n & (kRing - 1)];
        k.key.store(0, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        return k;
    }
    static void put(Packet& k, const uint8_t* op, uint32_t job) { k.key.store(key_of(op, job), std::memory_order_release); }
};

/// What the render thread tells the helper: programs and pipelines it did not know. One writes, one reads; full: not told, it asks again
template <class T, uint32_t N>
struct Letters {
    static_assert((N & (N - 1)) == 0);
    alignas(64) std::atomic<uint32_t> w{0};
    alignas(64) std::atomic<uint32_t> r{0};
    T at[N];
    bool send(const T& t) {
        const uint32_t i = w.load(std::memory_order_relaxed);
        if (i - r.load(std::memory_order_acquire) >= N) return false;
        at[i & (N - 1)] = t;
        w.store(i + 1, std::memory_order_release);
        return true;
    }
    template <class F> void read(F&& f) {
        uint32_t i = r.load(std::memory_order_relaxed);
        const uint32_t to = w.load(std::memory_order_acquire);
        for (; i != to; i++) f(at[i & (N - 1)]);
        r.store(i, std::memory_order_release);
    }
};

/// Whether packets are taken: not before kFirst of them were compared with what the render thread found, and one in kOneIn goes on being compared; the third that was wrong ends it
/// for the session
struct Proof {
    static constexpr int64_t kFirst = 4096;
    static constexpr uint32_t kOneIn = 64;
    int64_t same = 0;
    int wrong = 0;
    uint32_t turn = 0;
    bool off() const { return wrong >= 3; }
    /// This one: compared, not taken
    bool look() { return same < kFirst || ++turn % kOneIn == 0; }
    /// What came of it. True: that was one too many
    bool said(bool equal) {
        if (equal) return same++, false;
        return ++wrong == 3;
    }
};

} // namespace mkwvk::ahead
