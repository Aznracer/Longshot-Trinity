// (Longshot Trinity v1.4.0) gpu/vk/ahead.h between two real threads (tests/test_draw_ahead.py): jobs of draws of random lengths, over the same few streams again and again, ended early now and
// then or before the helper came to them, the render thread now slower and now faster. A packet taken is always this job's and this draw's, whole; nobody waits for ever
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>
#include "ahead.h"
using namespace mkwvk::ahead;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); fflush(stderr); _Exit(1); } } while (0)
static uint64_t mix(uint64_t a, uint64_t b) { a = (a ^ b) * 0x9E3779B97F4A7C15ull; return a ^ a >> 31; }
static Desk desk;
static std::vector<uint8_t> streams[3];
static struct { int stream = 0; uint32_t draws = 0; uint64_t salt = 0; } job;   // (written before begin(), read by the helper until the job is over)
static std::atomic<bool> over{false};
static std::atomic<uint64_t> made{0}, late{0}, off{0};
static void helper() {
    std::mt19937 r(3);
    for (uint32_t seen = 0;;) {
        for (int i = 1; desk.asked.load(std::memory_order_acquire) == seen; i++) {
            if (over) return;
            rest();
            if (i & 255) continue;
            desk.asleep.store(1, std::memory_order_seq_cst);   // (asleep until somebody wakes it: begin() says whom to)
            while (desk.asked.load(std::memory_order_seq_cst) == seen && desk.asleep.load() && !over) std::this_thread::yield();
            desk.asleep.store(0, std::memory_order_relaxed);
        }
        seen = desk.asked.load(std::memory_order_acquire);
        if (r() % 16 == 0) std::this_thread::sleep_for(std::chrono::microseconds(r() % 60));   // (woken late)
        if (!desk.claim(seen)) continue;
        const auto j = job;
        for (uint32_t n = 1; n <= j.draws; n++) {
            const Desk::Place at = desk.place(n);
            if (at == Desk::kOff) { off++; break; }
            if (at == Desk::kLate) { late++; continue; }
            CHECK(n <= desk.at.load() + kLead);
            const uint8_t* op = streams[j.stream].data() + n;
            const uint64_t v = mix(mix(j.salt, n), (uint64_t)(uintptr_t)op);
            Packet& k = desk.open(n);
            k.program = (void*)(uintptr_t)v, k.pipeline = (void*)(uintptr_t)(v + 1), k.pipe_key = v + 2, k.reg = v + 3, k.targets = v + 4, k.pipes = (uint32_t)v + 5;
            Desk::put(k, op, seen);
            made++;
        }
        CHECK(job.salt == j.salt && job.draws == j.draws && job.stream == j.stream);   // (nobody writes the next one before this is over)
        desk.finish(seen);
    }
}
int main(int argc, char** argv) {
    const int jobs = argc > 1 ? atoi(argv[1]) : 70000;
    for (auto& s : streams) s.resize(4096);
    std::thread watchdog([] {
        for (int i = 0; i < 1000 && !over; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!over) fprintf(stderr, "FAIL: one thread waits for the other for ever\n"), _Exit(3);
    });
    std::thread h(helper);
    std::mt19937_64 r(1);
    uint64_t taken = 0, asked = 0, early = 0;
    for (int j = 0; j < jobs; j++) {
        job.stream = (int)(r() % 3), job.draws = (uint32_t)(r() % 8 ? r() % 40 : r() % 2000), job.salt = r();
        if (desk.begin()) desk.asleep.store(0);   // (the wake-up)
        const uint32_t until = r() % 6 == 0 && job.draws ? (uint32_t)(r() % job.draws) : job.draws;
        const int pace = (int)(r() % 3) * 30;
        for (uint32_t n = 1; n <= until; n++) {
            desk.draw(n), asked++;
            const uint8_t* op = streams[job.stream].data() + n;
            for (int w = 0; w < pace; w++) rest();
            if (const Packet* k = desk.find(n, op)) {
                const uint64_t v = mix(mix(job.salt, n), (uint64_t)(uintptr_t)op);
                CHECK(k->program == (void*)(uintptr_t)v && k->pipeline == (void*)(uintptr_t)(v + 1) && k->pipe_key == v + 2 && k->reg == v + 3 && k->targets == v + 4 && k->pipes == (uint32_t)v + 5);
                taken++;
            }
            CHECK(!desk.find(n, op + 1));   // (another draw's)
        }
        early += until < job.draws;
        desk.end();
    }
    over = true;
    h.join(), watchdog.join();
    // what is told: in order, none twice, none lost but where it was full
    Letters<uint32_t, 8> box;
    uint32_t sent = 0, got = 0;
    std::thread reader([&] { uint32_t last = 0; while (last < 50000) box.read([&](uint32_t v) { CHECK(v == last + 1); last = v, got++; }); });
    while (sent < 50000) if (box.send(sent + 1)) sent++;
    reader.join();
    CHECK(got == sent);
    // the proof
    Proof p;
    int64_t compared = 0;
    for (int i = 0; i < 100000; i++) if (p.look()) { compared++; CHECK(!p.said(true)); }
    CHECK(compared > Proof::kFirst + 90000 / 64 && compared < Proof::kFirst + 100000 / 60 && !p.off());
    CHECK(!p.said(false) && !p.off() && !p.said(false) && p.said(false) && p.off() && !p.said(false));
    printf("%d jobs, %llu draws: %llu packets made, %llu taken, %llu draws begun before the helper got there, %llu jobs called off within, %llu ended early\n", jobs, (unsigned long long)asked,
           (unsigned long long)made.load(), (unsigned long long)taken, (unsigned long long)late.load(), (unsigned long long)off.load(), (unsigned long long)early);
    return taken > asked / 8 ? 0 : 2;
}
