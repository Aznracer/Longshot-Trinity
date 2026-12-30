// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// pcache_entries.h against a small file: every entry read again as it was, from several threads, during a save, after the file was replaced; and one that is not what it was is told
#include "pcache_entries.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

struct Entry { size_t from, n; uint64_t at; uint32_t mark; };

static void put(const std::string& path, const std::vector<uint8_t>& bytes, bool over = false) {
    FILE* f = fopen(path.c_str(), over ? "r+b" : "wb");
    CHECK(f && fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size());
    fclose(f);
}

int main(int argc, char** argv) {
    CHECK(argc > 1);
    const std::string path = std::string(argv[1]) + "/cache.bin";
    std::mt19937 rng(7);
    std::vector<uint8_t> all(3 << 20);
    for (auto& b : all) b = (uint8_t)rng();
    put(path, all);
    const int fd = open(path.c_str(), O_RDONLY);
    void* const view = mmap(nullptr, all.size(), PROT_READ, MAP_PRIVATE, fd, 0);
    CHECK(fd >= 0 && view != MAP_FAILED);
    const uint8_t* const base = (const uint8_t*)view;

    pcache_entries::File f;
    uint32_t mark = 0;
    CHECK(!f.at(base, 10, &mark));   // (nothing before a file is said)
    CHECK(!f.begin((path + ".none").c_str(), view, all.size()) && errno == ENOENT && !f.begin(path.c_str(), view, all.size() - 1) && errno == ESTALE);
    {   // (as long, but another)
        auto otherwise = all;
        otherwise.back() ^= 1;
        CHECK(!f.begin(path.c_str(), otherwise.data(), otherwise.size()) && errno == ESTALE);
    }
    CHECK(f.begin(path.c_str(), view, all.size()));
    std::vector<Entry> es;
    for (size_t at = 32; at + 9000 < all.size();) {
        const size_t n = 1 + rng() % 9000;
        Entry e{at, n, 0, 0};
        e.at = f.at(base + at, n, &e.mark);
        CHECK(e.at && e.mark);
        es.push_back(e), at += n + rng() % 8;
    }
    CHECK(!f.at(all.data(), 10, &mark) && !f.at(base + all.size() - 4, 5, &mark) && !f.at(base - 1, 4, &mark) && f.at(base + all.size() - 4, 4, &mark));
    f.end();
    munmap(view, all.size());
    close(fd);                       // (its own descriptor)
    CHECK(!f.at(base + 32, 10, &mark));
    CHECK(!f.begin(path.c_str(), all.data(), all.size()) && !errno);   // (one file, for good)

    const auto read_all = [&](unsigned seed) {
        std::mt19937 r(seed);
        std::vector<uint8_t> got(9000);
        for (int i = 0; i < 4000; i++) {
            const Entry& e = es[r() % es.size()];
            CHECK(f.read(e.at, e.mark, got.data(), e.n) && !memcmp(got.data(), all.data() + e.from, e.n));
        }
    };
    {
        std::vector<std::thread> ts;
        for (unsigned i = 0; i < 4; i++) ts.emplace_back(read_all, i);
        for (int i = 0; i < 200; i++) f.whole(i % 2 == 0), std::this_thread::sleep_for(std::chrono::microseconds(100));
        for (auto& t : ts) t.join();
    }
    // a save: another file under the name
    put(path + ".tmp", std::vector<uint8_t>(all.size(), 1));
    CHECK(!rename((path + ".tmp").c_str(), path.c_str()));
    read_all(9);
    f.whole(true), read_all(10), f.whole(false);
    CHECK(f.failed() == 0);
    // what can't be one of its places, or isn't what it was
    std::vector<uint8_t> got(9000);
    CHECK(!f.read(0, es[0].mark, got.data(), es[0].n) && !f.read(es[0].at, es[0].mark ^ 1, got.data(), es[0].n) && !f.read(es[0].at + 1, es[0].mark, got.data(), es[0].n) &&
          !f.read(all.size(), es[0].mark, got.data(), es[0].n) && !f.read(all.size() + 9, es[0].mark, got.data(), 1));
    CHECK(f.failed() == 5);

    // written over in place, and cut short
    const std::string other = std::string(argv[1]) + "/other.bin";
    put(other, all);
    pcache_entries::File g;
    CHECK(g.begin(other.c_str(), all.data(), all.size()));
    const Entry e = es[es.size() / 2], last = es.back();
    uint32_t m = 0, ml = 0;
    const uint64_t at = g.at(all.data() + e.from, e.n, &m), at_last = g.at(all.data() + last.from, last.n, &ml);
    g.end();
    CHECK(g.read(at, m, got.data(), e.n) && g.read(at_last, ml, got.data(), last.n));
    auto changed = all;
    changed[e.from + e.n - 1] ^= 0x10;
    put(other, changed, true);
    CHECK(!g.read(at, m, got.data(), e.n) && g.read(at_last, ml, got.data(), last.n));
    CHECK(!truncate(other.c_str(), (off_t)last.from) && !g.read(at_last, ml, got.data(), last.n) && g.failed() == 2);
    const auto s = f.stats();
    CHECK(s.left_n == (int64_t)es.size() + 1 && s.reads == 6 * 4000 && s.failed == 5 && s.longest_ns > 0 && f.stats().longest_ns == 0);
    // (a mark tells lengths and single bits apart)
    std::vector<uint8_t> z(64, 0);
    for (size_t n = 1; n < 64; n++) CHECK(pcache_entries::mark_of(z.data(), n) != pcache_entries::mark_of(z.data(), n + 1));
    for (size_t i = 0; i < 64 * 8; i++) {
        const uint32_t was = pcache_entries::mark_of(z.data(), 61);
        z[i / 8] ^= 1 << i % 8;
        CHECK((pcache_entries::mark_of(z.data(), 61) == was) == (i / 8 >= 61));
        z[i / 8] ^= 1 << i % 8;
    }
    printf("%zu entries\nOK\n", es.size());
}
