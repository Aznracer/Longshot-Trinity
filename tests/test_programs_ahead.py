"""Compute programs with many kept variants, read before the game makes them (gpu/vk/vk_programs.cpp LightsAhead, lights_reader): beside loads that come at any moment, each load gets
its program's variants once each and in the file's order, what was read ahead is not read again, nothing read is left behind for nobody, and nothing is read while a load is queued.
Variants of the code with one of its questions left out are caught. And the source: a load asks for them. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
BROKEN = {
    "a load that came while it was read": ("    if (l.empty() || lights.gone.count(key)) return;\n", "    if (l.empty()) return;\n"),
    "a load's program is nobody else's": ("    lights.gone.insert(key);\n", ""),
    "loads first": ("while (loads_queued()) std::this_thread::sleep_for(std::chrono::milliseconds(2));", ""),
    "by the record's place": ("if (at == d.at) return std::move(p);", "if (p) return std::move(p);"),
    "from how many on": ("if (n >= (learned ? kLightsLearned : kLightsOther))", "if (n)"),
    "those dispatched before first": ("a.learned != b.learned ? a.learned : ", ""),
    "how many in all": ("if (sum + o.n <= kLightsMost) ", ""),
}
FIXTURE = r"""
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)
using Clock = std::chrono::steady_clock;
double ms_between(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
struct Program { uint64_t key = 0, variant = 0; };
struct DiskRecord { int64_t at; size_t size; uint32_t kind; };
struct LoadJob { uint64_t key; };
std::mutex jobs_mu;
std::deque<std::shared_ptr<LoadJob>> job_queue;
std::unordered_map<uint64_t, std::vector<uint64_t>> index_compute_variants;
std::atomic<bool> index_ready{false};
std::atomic<int64_t> game_presents{0};
std::mutex disk_mu;
std::map<uint64_t, std::vector<DiskRecord>> disk_records;
std::vector<uint64_t> program_cache_compute_keys() { std::lock_guard lk(disk_mu); std::vector<uint64_t> k; for (auto& [key, r] : disk_records) if (!r.empty()) k.push_back(key); return k; }
std::vector<DiskRecord> program_cache_records(uint64_t key) { std::lock_guard lk(disk_mu); const auto it = disk_records.find(key); return it == disk_records.end() ? std::vector<DiskRecord>{} : it->second; }
FILE* own_handle(const std::string&, int) { return stdin; }
std::string program_cache_path() { return "x"; }
void logf(const char*, ...) {}
void SetThreadPriority(int, int) {} int GetCurrentThread() { return 0; } constexpr int THREAD_PRIORITY_BELOW_NORMAL = -1; void ub_thread_off() {}
struct { bool background = false; } use_counters;
std::atomic<int64_t> reads{0}, reads_queued{0};
std::atomic<uint64_t> reading{0};
std::vector<uint64_t> order;   // (the keys as the reader came to them)
thread_local bool is_load = false;
void load_at_the_last(uint64_t key, const DiskRecord& d);
std::unique_ptr<Program> program_cache_read_light(FILE*, std::mutex*, uint64_t key, const DiskRecord& d) {
    reads++;
    if (!is_load) {
        if (order.empty() || order.back() != key) order.push_back(key);
        reading = key;
        { std::lock_guard lk(jobs_mu); reads_queued += !job_queue.empty(); }
        std::this_thread::sleep_for(std::chrono::microseconds(30));
        load_at_the_last(key, d);
    }
    if (d.at % 41 == 0) return nullptr;   // (one that does not read that way)
    auto p = std::make_unique<Program>();
    p->key = key, p->variant = (uint64_t)d.at;
    return p;
}
@CUT@
int64_t at_the_last = 0;
/// (a load of some of the programs comes as the last of its variants is read)
void load_at_the_last(uint64_t key, const DiskRecord& d) {
    if (key % 25 != 0) return;
    std::lock_guard lk(disk_mu);
    auto& r = disk_records[key];
    if (r.empty() || r.back().at != d.at) return;
    r.clear(), at_the_last++;
    CHECK(lights_take(key).empty());
}
int main() {
    std::mt19937_64 rng{4};
    const auto under = [&](uint32_t n) { return (uint32_t)(rng() % n); };
    std::map<uint64_t, size_t> had;
    int64_t at = 1;
    size_t few = 0;
    for (uint64_t key = 1; key <= 260; key++) {
        const uint32_t n = key % 5 == 0 ? 64 : key % 5 == 1 ? 20 : 1 + under(6);
        for (uint32_t i = 0; i < n; i++) disk_records[key].push_back({at++, 10, 1});
        had[key] = n;
        if (key % 3 == 0) index_compute_variants[key] = {1};
        few += n < (key % 3 == 0 ? 4u : 16u);
    }
    CHECK(few > 50);
    std::thread reader(lights_reader);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(reads == 0);   // (not before the index is there, nor before the title is up)
    index_ready = true, game_presents = 119;
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(reads == 0);
    game_presents = 120;
    // the loads: a program at a time, whichever, now and then behind a queue
    is_load = true;
    std::vector<uint64_t> keys;
    for (auto& [key, n] : had) if (key % 25 != 0) keys.push_back(key);
    std::shuffle(keys.begin(), keys.end(), rng);
    int64_t none_read = 0, some = 0;
    for (size_t i = 0; i < keys.size() / 2; i++) {
        if (under(3) == 0)   // (the very one that is being read)
            for (size_t k = i; k < keys.size(); k++)
                if (keys[k] == reading) std::swap(keys[i], keys[k]);
        const uint64_t key = keys[i];
        const bool queue = under(4) == 0;
        if (queue) { std::lock_guard lk(jobs_mu); job_queue.push_back(std::make_shared<LoadJob>()); }
        if (queue) std::this_thread::sleep_for(std::chrono::microseconds(under(3000)));
        std::vector<DiskRecord> recs;
        { std::lock_guard lk(disk_mu); recs.swap(disk_records[key]); }
        CHECK(recs.size() == had[key]);
        const int64_t before = reads;
        LightsAhead::List ahead = lights_take(key);
        std::vector<uint64_t> got;
        int64_t own = 0;
        for (const DiskRecord& d : recs) {
            std::unique_ptr<Program> p = light_of(ahead, d);
            if (!p) p = program_cache_read_light(nullptr, nullptr, key, d), own++;
            if (d.at % 41 == 0) {
                CHECK(!p);
                continue;
            }
            CHECK(p && p->key == key && p->variant == (uint64_t)d.at);   // (the record's own, in the file's order)
        }
        for (auto& [w, p] : ahead) CHECK(!p);   // (each given once)
        size_t odd = 0;
        for (const DiskRecord& d : recs) odd += d.at % 41 == 0;
        if (!ahead.empty()) {   // (what was read ahead is not read again)
            CHECK(own == (int64_t)odd);
            some++;
        }
        if (queue) { std::lock_guard lk(jobs_mu); job_queue.clear(); }
        std::this_thread::sleep_for(std::chrono::microseconds(under(9000)));
        (void)before;
    }
    reader.join();
    CHECK(some > 20 && at_the_last == 10);
    CHECK(reads_queued <= (int64_t)keys.size() / 8);   // (one it was at as the load was queued, at most)
    // what is left is of programs no load came for, each whole; and the ones with few variants were not read
    size_t left = 0;
    for (auto& [key, l] : lights.of) {
        CHECK(!disk_records[key].empty() && had[key] >= (key % 3 == 0 ? 4u : 16u));
        left += l.size();
    }
    CHECK(left == (size_t)(lights.read - lights.used));
    for (size_t i = 1; i < order.size(); i++)
        if (order[i] % 3 == 0) CHECK(order[i - 1] % 3 == 0);   // (those play dispatched before come first)
    // no more than there is to be room for
    disk_records.clear(), lights.of.clear(), lights.gone.clear();
    for (uint64_t key = 1; key <= 200; key++) for (int i = 0; i < 64; i++) disk_records[key].push_back({at++, 10, 1});
    CHECK(lights_wanted().size() == kLightsMost / 64);
    printf("%lld read, %lld of them for the loads, %lld programs of %zu found ready\n", (long long)reads, (long long)lights.used, (long long)some, keys.size() / 2);
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    src = (ROOT / "gpu/vk/vk_programs.cpp").read_text(encoding="utf-8")
    cut = src[src.index("struct LightsAhead {"):src.index("/// The job's work, with no lock held that a draw holds")]
    work = block(src, "void load_work(LoadJob& job) {")
    assert work.index("lights_take(key)") < work.index("light_of(ahead, d)") < work.index("program_cache_read_light(in, nullptr, key, d)"), "a load reads what was read ahead"
    begin = block(src, "void programs_play_begin() {")
    assert "std::thread(lights_reader).detach()" in begin and 'env_on_or("RX_VK_LOAD_AHEAD", 1)' in begin

    def run(d, name, change=None):
        t = cut
        if change:
            assert t.count(change[0]) == 1, "%s: %r is there %d times" % (name, change[0], t.count(change[0]))
            t = t.replace(*change)
        w = Path(d) / name
        w.mkdir()
        (w / "t.cpp").write_text(FIXTURE.replace("@CUT@", t), encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-pthread", str(w / "t.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), (r.returncode, r.stdout[-400:], r.stderr[-400:])
        missed = [n for i, (n, c) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, c).returncode == 0]
        assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: programs read ahead of their loads, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
