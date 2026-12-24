"""Longshot #4499: a texture that is let go is written back into memory the game may be using again (gpu/vk/vk_memory.cpp
memory_publish, gpu/vk/guarded_write.h). The renderer's own functions over a small guest memory: what the game has written since
stays, wherever its write is recorded (a mark, a capture's scan, a queued capture, a stamp), and so does a store made during the
write; without one the texels go in. Each deliberate bug below makes a case fail."""
import argparse, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parent.parent
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
MAIN = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include "guarded_write.h"
constexpr uint64_t kPageShift = 12, kGuest = 0x100000, kGpu = 0x9000000000ull, kSize = 0x30000;
alignas(4096) uint8_t mem[kSize];
uint8_t marks[kSize >> 12];
uint64_t gens[kSize >> 12];
std::function<void(int)> on_look;   // (called at each question for a mark: a game's thread running just then)
int looks;
struct Host {
    uint8_t* gpu_ptr(uint64_t g, uint64_t* n) { if (g < kGpu || g >= kGpu + kSize) return *n = 0, nullptr; *n = kGpu + kSize - g; return mem + (g - kGpu); }
    uint64_t gpu_guest(uint64_t g) { return g - kGpu + kGuest; }
    int (*page_written)(uint64_t) = [](uint64_t p) -> int { if (on_look) on_look(++looks); return marks[p - (kGuest >> 12)]; };
    void mark_written(const void* p, uint64_t n) { for (uint64_t a = ((const uint8_t*)p - mem) >> 12; a <= ((const uint8_t*)p - mem + n - 1) >> 12; a++) marks[a] = 1; }
} host_, *host = &host_;
uint64_t page_gen(uint64_t p) { return gens[p - (kGuest >> 12)]; }
void guest_cpu_wrote(uint64_t, uint64_t) {}
struct WrittenBack { std::vector<std::pair<uint64_t, uint64_t>> wrote; ~WrittenBack(); };
struct Capture { std::vector<uint32_t> pages; };
std::mutex collect_mu, cap_mu;
std::deque<std::unique_ptr<Capture>> captures;
std::vector<uint32_t> moves_marked;
@SCANNED@
@PUBLISH@
int fails;
#define CHECK(x) do { if (!(x)) fails++, printf("FAIL line %d: %s\n", __LINE__, #x); } while (0)
constexpr uint64_t N = 0x24000 - 0x300, AT = 0x1300;   // (a texture that starts and ends inside a page)
std::vector<uint8_t> texels(N), was(N);
void reset() {
    for (uint64_t i = 0; i < kSize; i++) mem[i] = (uint8_t)(i * 7 + 3);
    for (uint64_t i = 0; i < N; i++) texels[i] = (uint8_t)(i * 13 + (i >> 8) + 1);
    for (uint64_t i = 0x9000 - AT; i < 0x9040 - AT; i++) texels[i] = 0;   // (a dark corner: a word of 0 does not come out again)
    std::memset(marks, 0, sizeof marks), std::fill(std::begin(gens), std::end(gens), 5);
    captures.clear(), moves_marked.clear(), scanned_unqueued.clear(), on_look = nullptr, looks = 0;
    std::memcpy(was.data(), mem + AT, N);
}
uint64_t kept;
void publish(bool gone = true) { kept = 0; WrittenBack b; CHECK(memory_publish(kGpu + AT, was.data(), texels.data(), N, 5, gone, kept, b)); }
void game(uint64_t page) { std::memset(mem + (page << 12), 0xA5, 4096); }
bool games(uint64_t page) { for (int i = 0; i < 4096; i++) if (mem[(page << 12) + i] != 0xA5) return false; return true; }
bool all_but(uint64_t page) {   // (the texels everywhere else in the range, and nothing outside it)
    for (uint64_t i = 0; i < kSize; i++) {
        if (i >> 12 == page) continue;
        const uint8_t want = i >= AT && i < AT + N ? texels[i - AT] : (uint8_t)(i * 7 + 3);
        if (mem[i] != want) return false;
    }
    return true;
}
int main() {
    reset(), publish(); CHECK(all_but(~0ull)); CHECK(!kept); CHECK(marks[1] && marks[0x24] && !marks[0] && !marks[0x25]);
    // recorded before the write, the bytes read before or after the game's: a mark, a stamp, a capture's scan, a queued capture, a move
    const auto held = [](int how) {
        const uint32_t p = (uint32_t)(kGuest >> 12) + 9;
        reset(), game(9);
        if (how == 0) marks[9] = 1;
        if (how == 1) gens[9] = 6;
        if (how == 2) scanned_note(&p, 1);
        if (how == 3) captures.push_back(std::make_unique<Capture>(Capture{{p}}));
        if (how == 4) moves_marked = {p};
        std::memcpy(was.data(), mem + AT, N);   // (its bytes in the snapshot already: only the record tells)
        publish(); CHECK(games(9)); CHECK(kept == 4096); CHECK(all_but(9));
        { ScannedUntilQueued q; } CHECK(scanned_unqueued.empty());
    };
    for (int how = 0; how < 5; how++) held(how);
    // written after the snapshot, no mark at all yet: the bytes differ from it, and stay
    reset(), game(9), publish(); CHECK(games(9)); CHECK(all_but(9));
    // a store of what was there, its mark set between the two looks: the texels come out again
    reset(); on_look = [](int) { if (mem[0x9000 + 100] == texels[0x9000 + 100 - AT]) marks[9] = 1; };
    publish(); bool back = true; for (int i = 0; i < 4096; i++) back &= mem[0x9000 + i] == (uint8_t)((0x9000 + i) * 7 + 3) || !texels[0x9000 + i - AT] || mem[0x9000 + i] == 0;
    CHECK(back); CHECK(kept == 4096); CHECK(all_but(9));
    // about to be read or mapped elsewhere: a mark alone keeps nothing, a stamp does
    reset(), marks[9] = 1, publish(false); CHECK(all_but(~0ull)); reset(), game(9), gens[9] = 6, std::memcpy(was.data(), mem + AT, N), publish(false); CHECK(games(9));
    // memory_marked: pages wholly inside alone
    reset(); CHECK(!memory_marked(kGpu + AT, N)); marks[1] = 1; CHECK(!memory_marked(kGpu + AT, N)); marks[9] = 1; CHECK(memory_marked(kGpu + AT, N));
    // a game's thread storing all along: none of its stores is lost
    for (int round = 0; round < 200; round++) {
        reset(); std::atomic<bool> go{false};
        std::thread t([&] { while (!go) {} for (uint32_t i = 0; i < 1024; i++) { reinterpret_cast<std::atomic<uint32_t>*>(mem + 0x9000)[i].store(0xA5A5A5A5u); std::atomic_ref<uint8_t>(marks[9]).store(1); } });
        go = true, publish(), t.join(); CHECK(games(9));
        if (fails) break;
    }
    if (!fails) puts("ok");
    return fails != 0;
}
'''
def cut(text, a, b):
    i = text.index(a); return text[i:text.index(b, i)]
def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--cxx", default="g++"); a = ap.parse_args()
    src = (ROOT / "gpu/vk/vk_memory.cpp").read_text(encoding="utf-8")
    scanned = cut(src, "std::mutex scanned_mu;", "struct ScannedUntilQueued {")
    scanned += cut(src, "struct ScannedUntilQueued {", "\n};\n") + "\n};\n"
    publish = cut(src, "namespace {\n/// (collect_mu held) f(page) for each guest page", "// A run of a pool (offsets, in whole words)")
    bugs = [("no question for a mark", "page_gen(p) > gen || (gone && page_marked(p))) {", "page_gen(p) > gen) {"), ("the scans are not asked", "for (const auto& e : scanned_unqueued) in(e.second);", ""),
            ("the queued captures are not asked", "for (const auto& c : captures) in(c->pages);", ""), ("the moves are not asked", "if (p >= lo && p <= hi) f(p);", ";"),
            ("no stamp", "page_gen(p) > gen ||", ""), ("no second look", "if (gone && page_marked(p)) guarded_write::take_out", "if (false) guarded_write::take_out"),
            ("a plain copy", "guarded_write::put(mem + off, was + at + off, to + at + off, (size_t)k, put);", "std::memset(&put, 0, sizeof put), std::memcpy(mem + off, to + at + off, k);"),
            ("a read keeps a marked page", "(gone && page_marked(p))) {", "page_marked(p)) {")]
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        def run(pub, name):
            (d / f"{name}.cpp").write_text(MAIN.replace("@SCANNED@", scanned).replace("@PUBLISH@", pub), encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O2", "-w", "-I", str(ROOT / "gpu/vk"), str(d / f"{name}.cpp"), "-o", str(d / name), "-pthread"], check=True)
            return subprocess.run([str(d / name)], capture_output=True, text=True, timeout=120)
        r = run(publish, "t")
        if r.returncode: sys.exit("FAIL\n" + r.stdout[-1500:])
        for i, (what, old, new) in enumerate(bugs):
            if publish.count(old) != 1: sys.exit(f"FAIL: the bug '{what}' does not apply")
            if run(publish.replace(old, new), f"b{i}").returncode == 0: sys.exit(f"FAIL: not caught: {what}")
    print(f"ok: the game's writes stay wherever they are recorded; {len(bugs)} deliberate bugs caught")
main()
