// SPDX-License-Identifier: GPL-3.0-or-later
// The render thread's early start (vk_replay.cpp, its own text between the two marks) under a small model of the rest: streams of waits, signals and draws, a game's
// thread that hands them over and signals late, a queue of jobs. tests/test_early_start.py puts the text at its marks
#include "early_start.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
using namespace mkwvk;
static void failed(const char* what, int line) { printf("failed: %s (line %d)\n", what, line), fflush(stdout), std::_Exit(1); }
#define CHECK(x) ((x) ? (void)0 : failed(#x, __LINE__))

struct nvn_tex { int id = 0; };
struct nvn_prog { int id = 0; };
struct nvn_view { int v = 0; };
struct nvn_samp_par { int v = 0; };
struct nvn_p_wait_event { uint64_t gpu; int32_t mode; uint32_t value; };
struct EarlySettled { int64_t copies, copy_bytes, again, again_bytes, words, looked, changed, conditions, turned, writes, marks; };
struct Op { enum K { Wait, Signal, Draw, End } k; uint64_t ev = 0; int mode = 0; uint32_t value = 0; int id = 0; };
static std::map<uint64_t, std::vector<Op>> streams;   // (by handle; written before they are handed over)
static std::mutex streams_mu;
enum { NOP_DRAW = 1 };
static bool op_is_work(uint32_t) { return true; }
static void logf(const char*, ...) {}
static bool env_on(const char*) { return false; }
static bool env_on_or(const char*, bool d) { return d; }
struct Host { int (*ab_value)(const char*, int) = nullptr; } host_, *host = &host_;
static bool async_on() { return true; }
static bool g_co_on = true;
static bool gate_on() { return false; }
static bool pools_mirrored() { return false; }
static bool dump_on() { return false; }
static bool part_ends_before_draw() { return false; }
static bool temporal_wanted() { return false; }
static bool temporal_fg_inputs() { return false; }
namespace fsr3_inputs { static bool wanted() { return false; } }
namespace fps_stats { enum { kRtIdle }; }
struct FpsRtWait { explicit FpsRtWait(int) {} };
static int hold_ms() { return 8; }
static int64_t bh_now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static int64_t prof_now() { return bh_now(); }
static uint64_t completed() { return 0; }
static std::atomic<bool> g_early_on{false};
constexpr int kMaxParts = 32;
static int rec_parts = 0;
static int64_t part_work = 0;
static bool part_end_wanted = false;
static int recording = 0, *rec_cur = nullptr;
static std::mutex replay_mu;
struct UbUpdate { uint64_t dst; std::vector<uint8_t> bytes; };
static std::vector<UbUpdate> ub_updates;
static std::mutex ev_cpu_mu, held_mu, q_mu;
static std::unordered_set<uint64_t> cpu_events;
static std::unordered_map<uint64_t, uint32_t> ev_values;
static std::vector<nvn_tex> held_tex_releases;
static std::vector<nvn_prog> held_prog_releases;
static std::atomic<int64_t> st_held_releases{0};
static int64_t st_resume_captures = 0;
static std::atomic<int> blocked_n{0};
static std::chrono::steady_clock::time_point blocked_since;
static struct { int64_t job_ns[3]; } bh_st;
static struct { int64_t jobs_ns; } gs;   // (part_plan.h: the pace)
static std::vector<std::vector<uint64_t>> frame_submits;
static uint64_t frame_first_value = 0, burst_value = 0;
static std::condition_variable q_cv, q_idle;
static int captures = 0, memory_works = 0;
@JOB@
static std::deque<Job> q_jobs;
static uint64_t q_handed = 0, q_done = 0;
static int q_wanted = 0;
static std::atomic<uint64_t> q_handed_at{0};
@QUEUE@
static std::map<uint64_t, QueueRun> qruns;
static bool event_wait_met(uint32_t have, uint32_t mode, uint32_t want) { return mode == 0 ? have == want : (int32_t)(have - want) >= 0; }
static nvn_p_wait_event wait_at(const uint8_t* p) { const Op* o = (const Op*)p; return {o->ev, o->mode, o->value}; }
static bool wait_met_at(const uint8_t* p) { const nvn_p_wait_event w = wait_at(p); return event_wait_met(ev_values[w.gpu], w.mode, w.value); }
// ---- what is watched ----
static std::vector<int> drawn, sent;                     // (draws in the order recorded; handed to the GPU)
static std::map<int, int> frame_of;                      // (a draw's frame: streams_mu)
static bool in_step = true;                              // (mode 0: no frame goes on without its signal)
static int64_t starts = 0, settled_early = 0, lost = 0;
static void memory_early_start(void (*)(uint64_t, uint8_t*, uint64_t, size_t, size_t)) { CHECK(!g_early_on), g_early_on = true, starts++; }
static EarlySettled memory_early_settle() {
    g_early_on = false, settled_early++;
    return {};
}
static uint64_t captures_taken = 0;
static void memory_check_expect_capture(uint64_t seq) { CHECK(seq == ++captures_taken); }   // (in the order they were made: a submit's, a signal's)
static void memory_co_window() {}
static void memory_take_capture(uint64_t, uint64_t) { captures++; }
static void submit_memory_work(uint64_t) { memory_works++; }
static void occ_visible_ahead(const uint64_t*, int, int, const uint8_t*) {}
static int registered = 0, texels = 0, released = 0;
static void register_texture_copy(int, const nvn_tex&, const nvn_view*) { registered++; }
static void texture_texels_written(const nvn_tex*) { texels++; }
static void sampler_job(const Job& j) { registered += j.moves != JOB_DONE_BEFORE; }
static bool burst_open = false;
static std::vector<int> part;
static void part_out() {
    CHECK(!g_early_on);      // (nothing goes to the GPU before the signal: its job takes a capture)
    if (in_step) {
        std::lock_guard sl(streams_mu);
        for (const int id : part) CHECK(frame_of[id] <= captures);
    }
    sent.insert(sent.end(), part.begin(), part.end());
    part.clear(), part_work = 0;
}
static void burst_begin(uint64_t) { burst_open = true; }
static void burst_end() {
    burst_open = false;
    if (rec_cur) part_out(), rec_cur = nullptr;
}
void early_start_op(uint32_t op);
void early_start_tail();
static int64_t tails_apart = 0, tails_whole = 0;
static bool run_submit(const uint64_t* handles, int n, uint64_t value, uint64_t queue, bool memory_work, int cb, const uint8_t* p) {
    std::lock_guard lk(replay_mu);
    if (memory_work) submit_memory_work(value);
    if (!rec_cur) rec_cur = &recording, rec_parts = 0, part_work = 0, part_end_wanted = false;
    for (; cb < n; cb++, p = nullptr) {
        const Op* o;
        { std::lock_guard sl(streams_mu); o = p ? (const Op*)p : streams[handles[cb]].data(); }
        for (;; o++) {
            if (o->k == Op::End) break;
            if (o->k != Op::Wait && g_early_on) early_start_op(NOP_DRAW);
            if (part_end_wanted && o->k == Op::Draw) CHECK(rec_parts + 1 < kMaxParts), part_out(), rec_parts++, part_end_wanted = false;
            if (o->k == Op::Wait) {
                if (event_wait_met(ev_values[o->ev], o->mode, o->value)) continue;
                QueueRun& q = qruns[queue];
                q.waiting = true, q.handles.assign(handles, handles + n), q.cb = cb, q.p = (const uint8_t*)o, q.value = value;
                return false;
            }
            if (o->k == Op::Signal) { ev_values[o->ev] = o->value; continue; }
            if (o->value == 1) {   // (the frame's tail begins: replay(), co_tail_split)
                if (g_early_on) {
                    early_start_tail();
                    (g_early_on ? tails_whole : tails_apart)++;
                    if (!g_early_on) CHECK(rec_parts == 0);
                }
                if (rec_parts + 1 < kMaxParts && part_work) part_out(), rec_parts++, part_end_wanted = false;
            }
            drawn.push_back(o->id), part.push_back(o->id), part_work++;
            std::this_thread::sleep_for(std::chrono::microseconds(5));
            if (part_work >= 6 && rec_parts + 1 < kMaxParts) part_out(), rec_parts++;
        }
    }
    return true;
}
static void resume_queue(uint64_t queue, bool forced) {
    QueueRun& q = qruns[queue];
    for (;;) {
        if (q.waiting) {
            q.waiting = false;
            const std::vector<uint64_t> h = std::move(q.handles);
            q.handles.clear();
            if (!run_submit(h.data(), (int)h.size(), q.value, queue, false, q.cb, forced ? (const uint8_t*)((const Op*)q.p + 1) : q.p)) return;
            continue;
        }
        if (q.later.empty()) return;
        LaterSubmit s = std::move(q.later.front());
        q.later.pop_front();
        if (!run_submit(s.handles.data(), (int)s.handles.size(), s.value, queue, false, 0, nullptr)) return;
    }
}
static void schedule() {
    for (bool moved = true; moved;) {
        moved = false;
        for (auto& [queue, q] : qruns)
            if (q.waiting && wait_met_at(q.p)) resume_queue(queue, false), moved = true;
    }
}
static void update_blocked() {
    int n = 0;
    for (const auto& [queue, q] : qruns) n += q.blocked();
    if (n && !blocked_n) blocked_since = std::chrono::steady_clock::now();
    blocked_n = n;
    if (!n) released += (int)held_tex_releases.size() + (int)held_prog_releases.size(), held_tex_releases.clear(), held_prog_releases.clear();
}
int64_t st_word_n = 0, st_word_ns = 0;   // (v1.5.1: keep_cores_tick's)
@EARLY@
static std::vector<std::pair<int, size_t>> shown;   // (a present, and how many draws were sent before it)
static std::atomic<bool> over{false};
static void render_thread() {
    std::optional<Job> held;
    const auto present = [&](Job& j) { shown.push_back({(int)j.output_generation, sent.size()}); };
    const auto unmet = [] {
        for (const auto& [queue, q] : qruns) if (q.waiting && cpu_events.count(wait_at(q.p).gpu) && !wait_met_at(q.p)) return true;
        return false;
    };
    for (;;) {
        if (!held && early_start_due()) { early_start_run(); continue; }
        Job j;
        bool have = false;
        {
            std::unique_lock lk(q_mu);
            const auto some = [] { return !q_jobs.empty() || over; };
            if (held) q_cv.wait_for(lk, std::chrono::milliseconds(2), some);
            else if (blocked_n) q_cv.wait_until(lk, blocked_since + std::chrono::milliseconds(hold_ms()), some);
            else q_cv.wait(lk, some);
            if (!q_jobs.empty()) j = std::move(q_jobs.front()), q_jobs.pop_front(), have = true;
            else if (over) return;
        }
        if (blocked_n && std::chrono::steady_clock::now() >= blocked_since + std::chrono::milliseconds(hold_ms())) {   // (drain(3))
            burst_begin(0);
            for (;;) {
                schedule();
                uint64_t best = ~0ull, bq = 0;
                for (const auto& [queue, q] : qruns) if (q.blocked() && q.oldest() < best) best = q.oldest(), bq = queue;
                if (best == ~0ull) break;
                if (qruns[bq].waiting) lost++;
                resume_queue(bq, qruns[bq].waiting);
            }
            burst_end(), update_blocked();
        }
        if (!have) { if (held && !unmet()) present(*held), held.reset(); continue; }
        switch (j.kind) {
        case JOB_SUBMIT: {
            early.guard.submit();
            memory_check_expect_capture(j.cap_seq);
            QueueRun& q = qruns[j.queue];
            if (q.blocked()) { submit_memory_work(j.value), q.later.push_back({std::move(j.handles), j.value}); break; }
            burst_begin(j.value);
            run_submit(j.handles.data(), (int)j.handles.size(), j.value, j.queue, true, 0, nullptr);
            schedule(), burst_end();
            break;
        }
        case JOB_PRESENT:
            if (held) present(*held), held.reset();
            if (unmet()) held = std::move(j);
            else present(j);
            break;
        case JOB_TEXTURE_RELEASED: if (blocked_n) held_tex_releases.push_back(j.tex); else released++; break;
        case JOB_PROGRAM_RELEASED: if (blocked_n) held_prog_releases.push_back(j.prog); else released++; break;
        case JOB_REGISTER_TEXTURE: registered++; break;
        case JOB_REGISTER_SAMPLER: sampler_job(j); break;
        case JOB_TEXELS_WRITTEN: texels++; break;
        case JOB_EVENT_SIGNAL:
            { std::lock_guard ek(ev_cpu_mu); cpu_events.insert(j.ev_gpu); }
            memory_check_expect_capture(j.cap_seq), memory_take_capture(0, 0), early.guard.signal();
            ev_values[j.ev_gpu] = j.ev_value;
            burst_begin(0), schedule(), burst_end();
            break;
        }
        update_blocked();
        { std::lock_guard lk(q_mu); q_done++; }
        q_idle.notify_all();
        if (held && !unmet()) present(*held), held.reset();
    }
}
static void enqueue(Job&& j) {
    static uint64_t value = 0, caps = 0;
    std::lock_guard lk(q_mu);
    if (j.kind == JOB_SUBMIT || j.kind == JOB_PRESENT) j.value = ++value;
    if (j.kind == JOB_SUBMIT || j.kind == JOB_EVENT_SIGNAL) j.cap_seq = ++caps;
    q_handed++;
    q_jobs.push_back(std::move(j));
    q_handed_at.store(q_handed, std::memory_order_release);
    q_cv.notify_one();
}
int main(int argc, char** argv) {
    const int mode = argc > 1 ? atoi(argv[1]) : 0;   // 0: equal and reset by the stream; 1: at least, a signal late past hold_ms now and then
    std::mt19937 rng(5 + mode);
    in_step = !mode;
    const auto R = [&](int n) { return (int)(rng() % (unsigned)n); };
    std::thread render(render_thread);
    constexpr uint64_t kEv = 0x100, kA = 0x200, kB = 0x300;
    int id = 0, regs = 0, tex = 0, rels = 0, frames = 260;
    std::vector<int> want;
    std::vector<size_t> want_shown;
    uint64_t handle = 1, before = 0;   // (before: the jobs of the frames before)
    for (int f = 1; f <= frames; f++) {
        // two queues that pass the frame back and forth, the first command buffer behind the game's signal
        const int more = f % 61 == 60 ? 2 : 0;       // (a frame of more submissions than the last)
        const auto submit = [&](uint64_t queue, std::vector<Op> ops) {
            ops.push_back({Op::End});
            const uint64_t h = handle++;
            { std::lock_guard sl(streams_mu); streams[h] = std::move(ops); }
            Job j{JOB_SUBMIT};
            j.queue = queue, j.handles = {h};
            enqueue(std::move(j));
            if (R(3) == 0) std::this_thread::sleep_for(std::chrono::microseconds(R(120)));
        };
        const auto draws = [&](std::vector<Op>& o, int n) { std::lock_guard sl(streams_mu); for (int i = 0; i < n; i++) frame_of[++id] = f, o.push_back({Op::Draw, 0, 0, 0, id}); };
        const uint32_t v = (uint32_t)f;
        std::vector<Op> a1, a2, b1, b2;
        a1.push_back(mode ? Op{Op::Wait, kEv, 1, v} : Op{Op::Wait, kEv, 0, 1});
        if (!mode) a1.push_back({Op::Signal, kEv, 0, 0});
        draws(a1, 4 + R(20)), a1.push_back({Op::Signal, kA, 0, v});
        b1.push_back({Op::Wait, kA, 0, v}), draws(b1, 4 + R(20)), b1.push_back({Op::Signal, kB, 0, v});
        a2.push_back({Op::Wait, kB, 0, v}), draws(a2, 3 + R(9)), a2.push_back({Op::Signal, kA, 0, 1000000 + v});
        b2.push_back({Op::Wait, kA, 0, 1000000 + v}), draws(b2, 3 + R(9));
        b2[2].value = 1;   // (its second draw: where the tail begins)
        if (R(2)) submit(1, a1), submit(2, b1); else submit(2, b1), submit(1, a1);
        submit(1, a2), submit(2, b2);
        for (int i = 0; i < more; i++) {
            std::vector<Op> c;
            draws(c, 3);
            for (const int64_t t = bh_now(); !g_early_on && bh_now() - t < 2000000;) std::this_thread::sleep_for(std::chrono::microseconds(20));   // (while the frame is begun already)
            submit(2, c);
        }
        const auto other = [&] {
            const int k = R(24);
            Job j{k == 0 ? JOB_REGISTER_TEXTURE : k == 1 ? JOB_TEXELS_WRITTEN : k == 2 ? JOB_TEXTURE_RELEASED : JOB_PROGRAM_RELEASED};
            if (k > 3) return;
            regs += k == 0, tex += k == 1, rels += k >= 2;
            enqueue(std::move(j));
        };
        other();
        if (f > 1) {   // (step 1 of the console's order: the frame before is recorded, and the GPU all but done with it)
            std::unique_lock lk(q_mu);
            if (q_done < before) {   // (as wait_queue_empty)
                q_wanted++, q_cv.notify_all();
                CHECK(q_idle.wait_for(lk, std::chrono::seconds(20), [&] { return q_done >= before; }));
                q_wanted--;
            }
            CHECK(q_done <= q_handed);
        }
        std::this_thread::sleep_for(std::chrono::microseconds(R(5) ? 300 + R(900) : 6000));
        other();
        for (int i = R(3) ? 0 : 1 + R(12); i > 0; i--) {   // (already at the next frame's render targets when it signals)
            Job j{R(4) ? JOB_REGISTER_TEXTURE : JOB_REGISTER_SAMPLER};
            regs++, enqueue(std::move(j));
        }
        const bool early_present = R(6) == 0 && f > 1;   // (the first frame's: nothing says yet that the event is one the CPU signals)
        Job p{JOB_PRESENT};
        p.output_generation = (uint64_t)f;
        if (early_present) enqueue(Job(p));
        if (mode && f % 40 == 39) std::this_thread::sleep_for(std::chrono::milliseconds(25));
        Job s{JOB_EVENT_SIGNAL};
        s.ev_gpu = kEv, s.ev_value = mode ? v : 1, s.id = 1;
        enqueue(std::move(s));
        if (!early_present) enqueue(std::move(p));
        want_shown.push_back((size_t)id);
        std::lock_guard lk(q_mu);
        before = q_handed;
    }
    { std::unique_lock lk(q_mu); CHECK(q_idle.wait_for(lk, std::chrono::seconds(20), [&] { return q_done == q_handed; })); }
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    over = true, q_cv.notify_all(), render.join();
    printf("mode %d: %lld frames of %d began early, %lld draws before the signal, %lld recorded whole before it, %lld without it, %lld waits forced\n", mode, (long long)starts, frames,
           (long long)early.lead_works, (long long)early.late, (long long)early.lost, (long long)lost);
    printf("  %lld frames had their signal taken from behind registrations\n", (long long)early.passed);
    printf("  %lld frames waited at their tail, %.2f ms each, %lld for nothing; %lld went out in two, %lld whole\n", (long long)early.tails, (double)early.tail_ns / 1e6 / (double)std::max<int64_t>(1, early.tails),
           (long long)early.tails_missed, (long long)tails_apart, (long long)tails_whole);
    CHECK(!early.tails || early.tail_ns / early.tails < early_start::TailWait::kMostNs + 20000000);
    CHECK((int)drawn.size() == id && drawn == sent);
    std::vector<int> all = drawn;
    std::sort(all.begin(), all.end());
    for (int i = 0; i < id; i++) CHECK(all[(size_t)i] == i + 1);   // (each once)
    CHECK(starts == settled_early);
    CHECK(registered == regs && texels == tex && released == rels);
    CHECK((int)shown.size() == frames);
    for (int f = 0; f < frames; f++) CHECK(shown[(size_t)f].first == f + 1);
    if (!mode) {
        for (int f = 0; f < frames; f++) CHECK(shown[(size_t)f].second == want_shown[(size_t)f]);   // (a frame's draws all sent before it is shown, and none of the next's)
    }
    if (starts <= frames / 3 || early.lead_works <= 200 || !early.late || (mode && !early.lost) || tails_apart < 20 || early.passed < 10) return puts("too little of it"), 3;   // (a busy machine: run again)
    puts("OK");
}
