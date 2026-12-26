// SPDX-License-Identifier: GPL-3.0-or-later
// gpu/vk/early_reads.h against a plain reckoning (tests/test_early_reads.py)
#include "early_reads.h"
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
using namespace mkwvk::early_reads;
#define CHECK(x) do { if (!(x)) { printf("failed: %s (line %d)\n", #x, __LINE__); return 1; } } while (0)

int main() {
    std::mt19937 rng(3);
    LastReads last;
    std::map<std::pair<uint64_t, uint64_t>, std::vector<uint8_t>> was;
    Tally t;
    int64_t same = 0, changed = 0, fresh = 0, late = 0, reads = 0, frames_changed = 0, evicted = 0;
    const int frames = 600;
    for (int f = 0; f < frames; f++) {
        t.frame_begin(4000000);
        bool any = false;
        for (int i = 0; i < 300; i++) {
            const uint64_t place = 0x10000000ull + (rng() % 1500) * 4, n = i % 7 ? 4 : 24;
            std::vector<uint8_t> b(n, (uint8_t)(place >> 2));
            if (rng() % 400 == 0) b[rng() % n] = (uint8_t)rng();   // (a word that is another one now and then, the last bytes too)
            const bool l = rng() % 3 == 0;
            LastReads::Was w = LastReads::kNew;
            if (l) {
                w = last.look(place, b.data(), n);
                auto it = was.find({place, n});
                const LastReads::Was want = it == was.end() ? LastReads::kNew : it->second == b ? LastReads::kSame : LastReads::kChanged;
                if (w != want) {   // (only a place another took the entry of may be new again)
                    CHECK(w == LastReads::kNew);
                    evicted++;
                }
                was[{place, n}] = b;
                late++, (w == LastReads::kSame ? same : w == LastReads::kChanged ? changed : fresh)++, any |= w == LastReads::kChanged;
            }
            reads++;
            t.read(kWord, n, l, w);
        }
        t.read(kCopy, 256, true, LastReads::kNew);
        t.works += 700, frames_changed += any;
    }
    CHECK(changed > 50 && same > 10000 && evicted < late / 10);
    const auto& o = t.of[kWord];
    CHECK(o.reads == reads && o.late == late && o.same == same && o.changed == changed && o.fresh == fresh);
    CHECK(t.of[kCopy].reads == frames && t.of[kCopy].late_bytes == 256 * frames && !t.of[kCopy].fresh && !t.of[kCopy].same);
    char line[900], small[90];
    Tally copy = t;
    const int n = t.line(line, sizeof line, frames);
    puts(line);
    CHECK(n > 0 && n < 860 && (int)strlen(line) == n);
    const std::string s = line;
    CHECK(s.find("4.00 ms a frame with its commands in hand before the signal (600 frames), 700 draws and dispatches recorded in as long after it") == 0);
    CHECK(s.find("copies for the GPU: 1.0 (0.2 KB), 1.0 (0.2 KB) of pages that came with the signal; handles") != s.npos);
    CHECK(s.find("frames with a changed one: " + std::to_string(frames_changed)) != s.npos);
    CHECK(!t.frames && !t.works && !t.of[kWord].reads && !t.lead_ns);
    copy.line(small, sizeof small, 1.0);   // (cut off, not past its end)
    CHECK(strlen(small) < sizeof small);
    puts("OK");
}
