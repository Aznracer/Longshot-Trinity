// SPDX-License-Identifier: GPL-3.0-or-later
// gpu/vk/draw_stretches.h against a slow reckoning of the same ops: random draws, targets and ends (tests/test_draw_stretches.py)
#include "draw_stretches.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>
using namespace mkwvk::draw_stretches;

#define CHECK(x) do { if (!(x)) { printf("failed: %s (line %d)\n", #x, __LINE__); return 1; } } while (0)

int main() {
    std::mt19937 rng(7);
    struct Op { bool draw; uint64_t to; Kind kind; End why; int64_t at; };
    for (int round = 0; round < 400; round++) {
        std::vector<Op> ops;
        int64_t t = 1000;
        uint64_t to = 1;
        for (int i = 0; i < 3000; i++) {
            t += 1 + rng() % 9;
            const uint32_t r = rng() % 1000;
            const uint32_t rare = round % 4 == 0 ? 200 : round % 4 == 1 ? 40 : round % 4 == 2 ? 10 : 2;
            if (r < rare) ops.push_back({false, 0, kColour, (End)(1 + rng() % (kEnds - 1)), t});
            else {
                if (r < rare * 2) to = 1 + rng() % 5;
                ops.push_back({true, to, (Kind)(to % 3), kOther, t});
            }
        }
        ops.push_back({false, 0, kColour, kSignal, t + 5});
        // the slow way: each stretch found by its first and last draw
        Meter::Sum want[kKinds][kSizes]{};
        int64_t ends[kEnds]{}, end_draws[kEnds]{};
        for (size_t i = 0; i < ops.size();) {
            if (!ops[i].draw) { i++; continue; }
            size_t j = i;
            while (ops[j].draw && ops[j].to == ops[i].to) j++;
            const int64_t n = (int64_t)(j - i);
            const int z = n >= 256 ? 3 : n >= 64 ? 2 : n >= 16 ? 1 : 0;
            Meter::Sum& s = want[ops[i].kind][z];
            s.n++, s.draws += n, s.ns += ops[j].at - ops[i].at;
            const End why = ops[j].draw ? kTargets : ops[j].why;
            ends[why]++, end_draws[why] += n;
            i = j;
        }
        Meter m;
        int64_t clock_reads = 0, firsts = 0;
        for (const Op& o : ops)
            if (o.draw) m.draw(o.to, o.kind, [&] { return clock_reads++, o.at; });
            else m.end(o.why, o.at);
        for (const auto& k : want) for (const auto& z : k) firsts += z.n;
        CHECK(clock_reads == firsts + ends[kTargets]);   // (none at the draws within one)
        CHECK(!memcmp(want, m.sum, sizeof want));
        CHECK(!memcmp(ends, m.ends, sizeof ends) && !memcmp(end_draws, m.end_draws, sizeof ends));
        char line[800], small[60];
        Meter copy = m;
        int n = m.lengths(line, sizeof line, 10.0);
        CHECK(n > 0 && n < (int)sizeof line && (int)strlen(line) == n);
        n = m.ended(line, sizeof line, 10.0);
        CHECK(n > 0 && n < (int)sizeof line && (int)strlen(line) == n);
        const Meter none;
        CHECK(!memcmp(none.sum, m.sum, sizeof none.sum) && !memcmp(none.ends, m.ends, sizeof ends));
        copy.lengths(small, sizeof small, 1.0);   // (cut off, not past its end)
        CHECK(strlen(small) < sizeof small);
        copy.ended(small, sizeof small, 1.0);
        CHECK(strlen(small) < sizeof small);
    }
    // the words, once
    Meter m;
    for (int i = 0; i < 300; i++) m.draw(9, kShadow, [] { return (int64_t)0; });
    m.end(kDispatch, 3000000);
    for (int i = 0; i < 20; i++) m.draw(8, kColour, [] { return (int64_t)0; });
    m.end(kUniform, 1000000);
    char line[800], ended[800];
    m.lengths(line, sizeof line, 1.0), m.ended(ended, sizeof ended, 1.0);
    puts(line), puts(ended);
    CHECK(!strcmp(line, "256 and more draws: 1.0 with 300 draws, 3.00 ms (shadows 300, 3.00 ms); 16 to 63 draws: 1.0 with 20 draws, 1.00 ms (with colour 20, 1.00 ms)"));
    CHECK(!strcmp(ended, "a uniform update 1.0 (20 draws), a dispatch 1.0 (300 draws)"));
    m.lengths(line, sizeof line, 1.0), m.ended(ended, sizeof ended, 1.0);
    CHECK(!strcmp(line, "none") && !strcmp(ended, "nothing"));
    // the longest lines there can be fit a log line
    for (auto& k : m.sum) for (auto& z : k) z = {999, 99999, 99000000};
    for (int e = 0; e < kEnds; e++) m.ends[e] = 9999, m.end_draws[e] = 99999;
    CHECK(m.lengths(line, sizeof line, 1.0) < (int)sizeof line - 1 && m.ended(ended, sizeof ended, 1.0) < (int)sizeof ended - 1);
    puts("OK");
}
