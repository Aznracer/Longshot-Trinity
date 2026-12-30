// SPDX-License-Identifier: GPL-3.0-or-later
// gpu/vk/early_start.h against a recording made after the signal, as the renderer made it before (tests/test_early_start.py). The game's memory is pages of bytes; what it
// changes by the signal comes to them in any order while the early recording reads
#include "early_start.h"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>
using namespace mkwvk::early_start;
#define CHECK(x) do { if (!(x)) { printf("failed: %s (line %d, round %d)\n", #x, __LINE__, round); return 1; } } while (0)

constexpr uint64_t kPage = 64, kPages = 40, kBytes = kPage * kPages;
struct Update { uint64_t at, n; uint8_t v; };
struct Op { int kind; uint64_t at, n; uint8_t v; size_t first, lim; };   // 0 a copy, 1 a word, 2 a write, 3 a copy with updates over it, 4 a condition, 5 a mark

static void updates_over(const std::vector<Update>& ups, uint64_t at, uint8_t* dst, uint64_t n, size_t first, size_t lim) {
    for (size_t i = first; i < lim; i++)
        for (uint64_t b = 0; b < ups[i].n; b++)
            if (ups[i].at + b >= at && ups[i].at + b < at + n) dst[ups[i].at + b - at] = ups[i].v;
}

/// The pool a word points into: a fifth of all words point into one of four, as the words here are
uint64_t pool_of(uint64_t v) { return v % 5 ? 0 : 1 + (v >> 8) % 4; }

/// The rest of a tail's wait: in real time, short, longer each time nothing comes, cleared by a signal that came
static int tail_wait() {
    const int round = -1;
    using mkwvk::early_start::TailWait;
    constexpr int64_t s = 1'000'000'000, frame = s / 60;
    TailWait t;
    int64_t now = 100 * s;
    // (an area's load: every wait for nothing)
    int waits = 0;
    int64_t longest = 0;
    for (const int64_t end = now + 60 * s; now < end; now += frame) {
        if (!t.due(now)) continue;
        waits++;
        longest = std::max(longest, t.missed(now));
    }
    CHECK(waits <= 3 * 6 && longest == 32 * s);
    // (then a fight: answered at once from the first one on, which comes within the last rest)
    int64_t answered = 0, frames = 0, first = -1;
    for (const int64_t begin = now; now < begin + 60 * s; now += frame, frames++)
        if (t.due(now)) t.came(), answered++, first = first < 0 ? now - begin : first;
    CHECK(first <= 32 * s && answered >= frames - first / frame - 2);
    // (and the next load's first rest is the short one again)
    CHECK(!t.missed(now) && !t.missed(now) && t.missed(now) == 2 * s && !t.due(now + 2 * s - 1) && t.due(now + 2 * s));
    // (one in ten for nothing: no rest; one in two: soon)
    TailWait few, many;
    for (int i = 0; i < 3000; i++) {
        if (i % 10) few.came();
        else CHECK(!few.missed(now));
    }
    int rest = 0;
    for (int i = 0; i < 40 && !rest; i++) {
        if (i % 2) many.came();
        else rest = many.missed(now) ? i : 0;
    }
    CHECK(rest && rest < 12);
    return 0;
}
/// Where the signal is found: S, l a job it may be taken from behind, x one it may not
int signal_ahead_test() {
    const auto look = [](std::string q, int& stop) {
        return signal_ahead(q, [](char c) { return c == 'S' ? Stands::kSignal : c == 'l' ? Stands::kLets : Stands::kStops; }, stop);
    };
    const struct { const char* q; int at, stop; } t[] = {{"", -1, -1}, {"S", 0, -1}, {"l", -1, -1}, {"llllS", 4, -1}, {"lSxS", 1, -1}, {"x", -1, 0}, {"xS", -1, 0}, {"llxS", -1, 2}, {"llllll", -1, -1}};
    int round = 0;
    for (const auto& r : t) {
        int stop = 77;
        CHECK(look(r.q, stop) == r.at && stop == r.stop);
        round++;
    }
    return 0;
}

int main() {
    if (tail_wait() || signal_ahead_test()) return 1;
    std::mt19937 rng(11);
    const auto R = [&](uint64_t n) { return (uint64_t)(rng() % n); };
    int64_t all_changed = 0, all_again = 0, all_turned = 0, all_seen = 0, all_left = 0, others = 0;
    Account a;
    for (int round = 0; round < 6000; round++) {
        std::vector<uint8_t> before(kBytes), after;
        for (auto& b : before) b = round % 4 == 1 ? 0 : (uint8_t)R(round % 3 ? 3 : 250);
        after = before;
        std::vector<uint64_t> gen(kPages, 1);
        std::vector<uint8_t> stamped(kPages, 0), late(kPages, 0);   // (late: the GPU still writes there for the frame before, and stamps nothing)
        const int changes = (int)R(8);
        for (int i = 0; i < changes; i++) {
            const uint64_t p = R(kPages), at = p * kPage + R(kPage - 8);
            for (int k = 0; k < 8; k++) after[at + k] = (uint8_t)(R(round % 4 == 1 ? 8 : 1) ? 0 : R(5));
            stamped[p] = 1;   // (a page written is a page stamped, whether its bytes are others or not)
        }
        for (uint64_t i = R(4); i-- > 0;) {
            const uint64_t p = R(kPages), at = p * kPage + R(kPage - 8);
            if (stamped[p]) continue;
            for (int k = 0; k < 8; k++) after[at + k] = (uint8_t)R(5);
            late[p] = 1, gen[p] = 0;
        }
        const auto left = [&](uint64_t at, uint64_t n) {
            for (uint64_t p = at / kPage; p <= (at + n - 1) / kPage; p++) if (late[p]) return true;
            return false;
        };
        std::vector<Update> ups;
        std::vector<Op> ops;
        const int nops = 3 + (int)R(60);
        for (int i = 0; i < nops; i++) {
            Op o{};
            o.kind = (int)R(7), o.v = (uint8_t)R(5);
            if (R(5) == 0) ups.push_back({R(kBytes - 40), 1 + R(40), (uint8_t)(200 + R(9))});
            o.n = o.kind == 1 ? (R(4) ? 4 : 24) : o.kind == 2 ? (R(40) ? 1 + R(20) : 2050 + R(200)) : o.kind == 4 ? 24 : o.kind == 6 ? 8 * (1 + R(8)) : R(80) ? 16 + R(150) : 2050 + R(200);   // (now and then over more than 32 lines)
            o.at = R(kBytes - o.n);
            if (o.kind == 4 && R(2)) o.at &= ~7ull;
            o.lim = ups.size(), o.first = R(ups.size() + 1);
            ops.push_back(o);
        }
        // recorded after the signal: what each op reads
        std::vector<std::vector<uint8_t>> want;
        std::vector<uint8_t> mem = after;
        for (const Op& o : ops) {
            std::vector<uint8_t> got;
            if (o.kind == 2) std::fill_n(mem.begin() + (int64_t)o.at, o.n, o.v);
            else if (o.kind != 5) got.assign(mem.begin() + (int64_t)o.at, mem.begin() + (int64_t)(o.at + o.n));
            if (o.kind == 3) updates_over(ups, o.at, got.data(), o.n, o.first, o.lim);
            if (o.kind == 1 && left(o.at, o.n)) updates_over(ups, o.at, got.data(), o.n, 0, o.lim);
            want.push_back(got);
        }
        // recorded early: the changes come meanwhile, a byte here and there, on the pages that will be stamped alone
        a.clear();
        std::vector<uint8_t> now = before;
        std::vector<std::vector<uint8_t>> made(ops.size());
        std::vector<uint8_t> conds(ops.size());
        int marks = 0, lefts = 0;
        for (size_t i = 0; i < ops.size(); i++) {
            const Op& o = ops[i];
            for (int k = 0; k < 30; k++) {
                const uint64_t b = R(kBytes);
                if (stamped[b / kPage] || late[b / kPage]) now[b] = after[b];
            }
            if (o.kind == 0 || o.kind == 3) {
                made[i].assign(now.begin() + (int64_t)o.at, now.begin() + (int64_t)(o.at + o.n));
                a.see(o.at, made[i].data(), o.n), lefts += left(o.at, o.n);
                if (o.kind == 0) a.copy(o.at, made[i].data(), o.n, 1, left(o.at, o.n));
                else a.overlay(o.at, made[i].data(), o.n, 1, o.first, o.lim, left(o.at, o.n)), updates_over(ups, o.at, made[i].data(), o.n, o.first, o.lim);
            } else if (o.kind == 1) {
                made[i].assign(now.begin() + (int64_t)o.at, now.begin() + (int64_t)(o.at + o.n));
                a.see(o.at, made[i].data(), o.n);
                if (left(o.at, o.n)) updates_over(ups, o.at, made[i].data(), o.n, 0, o.lim), a.word_left(o.at, made[i].data(), o.n, o.lim), lefts++;
                else a.word(o.at, made[i].data(), o.n, 1);
            } else if (o.kind == 6) {   // (a buffer searched for pointers: the updates are not asked)
                made[i].assign(now.begin() + (int64_t)o.at, now.begin() + (int64_t)(o.at + o.n));
                a.see(o.at, made[i].data(), o.n), a.pointers(o.at, made[i].data(), o.n, 1, left(o.at, o.n)), lefts += left(o.at, o.n);
            } else if (o.kind == 2) {
                std::vector<uint8_t> b(o.n, o.v);
                a.write(o.at, b.data(), o.n);
            } else if (o.kind == 4) {
                uint8_t v[24];
                std::memcpy(v, now.data() + o.at, 24);
                a.see(o.at, v, 8), a.see(o.at + 16, v + 16, 8);
                conds[i] = !std::memcmp(v, v + 16, 8), a.condition(o.at, conds[i]);
            } else a.mark((int)i, o.at, o.at + o.n, 5, 6), marks++;
        }
        for (uint64_t b = 0; b < kBytes; b++)   // (nothing the recording writes itself is there before the signal)
            CHECK(now[b] == before[b] || ((stamped[b / kPage] || late[b / kPage]) && now[b] == after[b]));
        // the signal
        now = after;
        for (uint64_t p = 0; p < kPages; p++) if (stamped[p]) gen[p] = 2;
        struct Host {
            std::vector<uint8_t>& mem;
            const std::vector<uint64_t>& gen;
            const std::vector<Update>& ups;
            int wrong_n = 0, turned_n = 0, marks = 0, last_mark = -1;
            bool in_order = true;
            bool changed(uint64_t at, uint64_t n, uint64_t g) const {
                for (uint64_t p = at / kPage; p <= (at + n - 1) / kPage; p++) if (gen[p] > g) return true;
                return false;
            }
            bool read(uint64_t at, uint8_t* dst, uint64_t n, bool) const { return std::memcpy(dst, mem.data() + at, n), true; }
            void write(uint64_t at, const uint8_t* b, uint64_t n) { std::memcpy(mem.data() + at, b, n); }
            void updates(uint64_t at, uint8_t* dst, uint64_t n, size_t first, size_t lim) const { updates_over(ups, at, dst, n, first, lim); }
            uint64_t region(uint64_t v) const { return pool_of(v); }
            void mark(int kind, uint64_t, uint64_t, uint64_t v, uint64_t p) { in_order = in_order && kind > last_mark && v == 5 && p == 6, last_mark = kind, marks++; }
            void wrong(uint64_t, const uint8_t* was, const uint8_t* is, uint64_t n) { wrong_n += std::memcmp(was, is, n) != 0; }
            void turned(uint64_t, bool) { turned_n++; }
        } h{now, gen, ups};
        const Account::Result r = a.settle(h);
        CHECK(a.empty() && now == mem);   // (the game's memory as it would be)
        int wrong = 0, turned = 0, copies = 0;
        for (size_t i = 0; i < ops.size(); i++) {
            const Op& o = ops[i];
            if (o.kind == 0 || o.kind == 3) copies++;
            if (o.kind == 0 || o.kind == 3) CHECK(made[i] == want[i]);   // (each copy as it would be)
            if (o.kind == 1) wrong += made[i] != want[i];                // (each word that would be another one is told of)
            if (o.kind == 6) {                                            // (and each search that would have found another pool)
                bool same = true, bytes = made[i] == want[i];
                for (size_t k = 0; k < o.n; k += 8) {
                    uint64_t x, y;
                    std::memcpy(&x, made[i].data() + k, 8), std::memcpy(&y, want[i].data() + k, 8);
                    same = same && pool_of(x) == pool_of(y);
                }
                wrong += !same, others += same && !bytes;
            }
            if (o.kind == 4) turned += conds[i] != !std::memcmp(want[i].data(), want[i].data() + 16, 8);
        }
        CHECK(r.changed == wrong && h.wrong_n == wrong && r.turned == turned && h.turned_n == turned);
        CHECK(r.copies == copies && r.left == lefts && r.marks == marks && h.marks == marks && h.in_order);
        all_changed += wrong, all_again += r.again, all_turned += turned, all_seen += r.writes, all_left += r.left;
    }
    const int round = -1;
    printf("%lld words changed, %lld copies made again, %lld conditions turned, %lld writes kept back\n", (long long)all_changed, (long long)all_again, (long long)all_turned, (long long)all_seen);
    CHECK(all_changed > 500 && all_again > 5000 && all_turned > 40 && all_seen > 5000 && all_left > 5000 && others > 100);
    // when a frame may begin early
    Guard g;
    const auto frame = [&](int submits) { bool due = false; for (int i = 0; i < submits; i++) due = g.due(), g.submit(); const bool all = g.due(); g.signal(); return all && !due; };
    CHECK(!g.due());
    for (int i = 0; i < 5; i++) CHECK(!frame(6));
    for (int i = 0; i < 50; i++) CHECK(frame(6));     // (with the sixth, not before)
    CHECK(!frame(5) && !frame(6));
    for (int i = 0; i < 4; i++) CHECK(!frame(6));
    CHECK(frame(6) && !g.resting());
    int rests = 0;
    for (int64_t i = 0; i < 2 * Guard::kWindow; i++) { if (i % 40 == 0) rests += g.wrong(); if (i % 200 == 0) rests += g.lost(); CHECK(frame(6)); }
    CHECK(!rests);                                    // (now and then is no reason to rest)
    int64_t n = 0;
    while (!g.wrong()) n++, frame(6);
    CHECK(n < Guard::kWindow && g.resting() && !g.due());
    for (n = 0; !frame(6); n++) CHECK(n < Guard::kRest + 5);
    CHECK(n >= Guard::kRest - 5);
    n = 0;
    while (!g.lost()) n++;
    CHECK(n == Guard::kMostLost - 1 && g.resting());
    puts("OK");
}
