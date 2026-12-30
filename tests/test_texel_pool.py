"""gpu/vk/texel_pool.h (Longshot Trinity v1.5.1, RX_VK_TEXEL_THREADS): what is handed over is laid out, whole and right, when finish() returns, by the helpers and the caller, over many rounds
of all sizes, gathered bytes and bytes in place; nothing is left of a round in the next; no helper at all is said. With --tsan the same under ThreadSanitizer. Broken variants are caught. And
the renderer: nothing recorded goes to the GPU before finish()."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
FIXTURE = r'''
#include "texel_pool.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
using namespace mkwvk::texel_pool;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)
static std::atomic<int> started, ran;
static void run(Job& j) {   // (each byte out: the source's and the job's own numbers)
    for (uint64_t i = 0; i < j.out_n; i++) j.out[i] = (uint8_t)(j.src[i % j.src_n] * 3 + j.bpb + j.width);
    ran++;
}
int main() {
    CHECK(piece_rows(100, 1 << 20) == 1 && piece_rows(100, 4 << 20) == 1 && piece_rows(100, 64 << 10) == 16 && piece_rows(3, 1024) == 3 && piece_rows(5, 0) == 5);
    {
        Pool none(0, run, nullptr);
        CHECK(!none.ready());
        none.finish();
    }
    std::mt19937 rng(7);
    std::vector<uint8_t> guest(1 << 20), staging(8 << 20);
    for (auto& b : guest) b = (uint8_t)rng();
    Pool p(3, run, [] { started++; });
    CHECK(p.ready() && p.ready());
    int64_t jobs = 0, bytes = 0;
    for (int round = 0; round < ROUNDS; round++) {
        struct Want { uint64_t at, n, src, src_n; uint32_t bpb, width; };
        std::vector<Want> want;
        std::memset(staging.data(), 0xEE, 1 << 16);
        uint64_t at = 0;
        const int n = round % 7 == 6 ? 0 : 1 + (int)(rng() % 40);
        for (int i = 0; i < n; i++) {
            Job j;
            const uint64_t size = 1 + rng() % (round % 5 ? 30000 : 190000), from = rng() % (guest.size() - 5000);
            if (at + size > staging.size()) break;
            j.out = staging.data() + at, j.out_n = size, j.src_n = 1 + rng() % 5000, j.bpb = rng() % 100, j.width = rng() % 100;
            if (i % 3 == 0) {
                j.own.assign(guest.begin() + (ptrdiff_t)from, guest.begin() + (ptrdiff_t)(from + j.src_n)), j.src = j.own.data();
            } else {
                j.src = guest.data() + from;
            }
            want.push_back({at, size, from, j.src_n, j.bpb, j.width});
            at += size, jobs++, bytes += (int64_t)size;
            p.push(std::move(j));
            if (round % 11 == 0) std::this_thread::sleep_for(std::chrono::microseconds(rng() % 120));   // (the helpers fall asleep between two)
        }
        p.finish();
        for (const Want& w : want)
            for (uint64_t i = 0; i < w.n; i += 1 + i % 61) CHECK(staging[w.at + i] == (uint8_t)(guest[w.src + i % w.src_n] * 3 + w.bpb + w.width));
        for (auto& b : guest) b++;   // (the game changes its memory once it may: nobody still reads it)
        if (round % 50 == 0) std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    p.finish();
    const Counts c = p.counts();
    CHECK(c.jobs == jobs && c.bytes == bytes && ran == jobs && c.helpers_ns > 0 && c.most_bytes > 0);
    CHECK(p.counts().jobs == 0 && started == 3);
    puts("ok");
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="clang++")
    ap.add_argument("--tsan", action="store_true")
    a = ap.parse_args()
    cxx = shutil.which(a.cxx)
    if not cxx:
        raise SystemExit("no C++ compiler")
    head = (ROOT / "gpu/vk/texel_pool.h").read_text(encoding="utf-8")
    broken = [("what is in a helper's hands is not waited for", "return queue_.empty() && !open_.load(std::memory_order_acquire); });\n            waiting_--;", "return true; });\n            waiting_--;"),
              ("what nobody began is left", "while (!queue_.empty()) {\n            Job j = take();", "while (false) {\n            Job j = take();"),
              ("one taken is not seen as open", "open_.fetch_add(1, std::memory_order_relaxed);   // (before", "(void)0;   // (before"),
              ("a job lost", "queue_.push_back(std::move(j));", "if (counts_.jobs % 97) queue_.push_back(std::move(j));")]
    with tempfile.TemporaryDirectory(prefix="texel-pool-") as tmp:
        def run(i, text, rounds, extra=()):
            d = Path(tmp) / str(i)
            d.mkdir()
            (d / "texel_pool.h").write_text(text, encoding="utf-8")
            (d / "t.cpp").write_text(FIXTURE.replace("ROUNDS", str(rounds)), encoding="utf-8")
            subprocess.run([cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-pthread", *extra, str(d / "t.cpp"), "-o", str(d / "t")], check=True, timeout=120)
            try:
                r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=60)
            except subprocess.TimeoutExpired:
                return False, "stuck"
            return r.returncode == 0 and "ok" in r.stdout and "WARNING" not in r.stderr, r.stdout + r.stderr[:3000]
        good, said = run("good", head, 1500)
        if not good:
            raise SystemExit(said)
        if a.tsan:
            good, said = run("tsan", head, 300, ("-fsanitize=thread",))
            if not good:
                raise SystemExit(said)
        for i, (what, old, new) in enumerate(broken):
            assert head.count(old) == 1, what
            if run(i, head.replace(old, new), 300)[0]:
                raise SystemExit("not caught: " + what)
    replay, texture = ((ROOT / "gpu/vk" / n).read_text(encoding="utf-8") for n in ("vk_replay.cpp", "vk_texture.cpp"))
    for fn, before in (("void submit_recording(Recording& r, bool signal_value = true, uint64_t signal_at = 0) {", "vkEndCommandBuffer("), ("bool replay_flush_upload(VkCommandBuffer& cur) {", "vkEndCommandBuffer(")):
        body = replay[replay.index(fn):]
        body = body[:body.index("\n}\n")]
        assert "texture_texels_finish();" in body and body.index("texture_texels_finish();") < body.index(before), fn
    assert "void texture_texels_finish() {" in texture and "SW(RX_VK_TEXEL_THREADS," in (ROOT / "gpu/vk/switches.def").read_text(encoding="utf-8")
    print("PASS: texels laid out by helpers, and %d broken variants caught" % len(broken))


if __name__ == "__main__":
    main()
