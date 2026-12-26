// tests/test_console_order.py: the frame loop in the console's order (gpu/vk/console_order.h), its rules, and vk_replay.cpp's waits (the text between
// the check's two marks, included as co_waits.inc) over a made-up GPU.
#include "console_order.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

static int failures;
#define CHECK(what, cond) do { if (!(cond)) { std::printf("FAIL: %s (%s:%d)\n", what, __FILE__, __LINE__); failures++; } } while (0)

// ---- the renderer around the waits, made up ----
static std::string log_text;
static void logf(const char* f, ...) {
    char b[2048];
    va_list a;
    va_start(a, f);
    std::vsnprintf(b, sizeof b, f, a);
    va_end(a);
    log_text += b;
    log_text += '\n';
}
namespace fps_stats { enum { kWaitRender, kGpuWait }; }
struct FpsWait { explicit FpsWait(int) {} ~FpsWait() {} };
enum { FR_WAIT };
enum { MKWVK_CO_FRAME_WAIT, MKWVK_CO_OWED, MKWVK_CO_PAY, MKWVK_CO_PENDING, MKWVK_CO_RESET, MKWVK_CO_SUMS, MKWVK_CO_ON };
#define MKWVK_CO_RESET_BYTES 0x90
static std::atomic<uint64_t> gpu_done{0}, parts_done{0};
static std::mutex gpu_mu;
static std::condition_variable gpu_cv;
static int plain_waits, flushes;
static uint64_t completed() { return gpu_done.load(); }
static int64_t gf_now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static int wait(uint64_t f, uint64_t ns) {
    plain_waits++;
    std::unique_lock lk(gpu_mu);
    return gpu_cv.wait_for(lk, std::chrono::nanoseconds(ns), [f] { return gpu_done.load() >= f; });
}
static void gpu_reach(uint64_t v) {
    { std::lock_guard lk(gpu_mu); gpu_done.store(std::max(gpu_done.load(), v)); }
    gpu_cv.notify_all();
}
static void part_reach(uint64_t p) {
    { std::lock_guard lk(gpu_mu); parts_done.store(std::max(parts_done.load(), p)); }
    gpu_cv.notify_all();
}
static void gate_need_value(uint64_t) {}
static uint64_t queue_flush_for(int, uint64_t = 0) { flushes++; return 0; }
static int ab_side = 1;
struct Host {
    int (*ab_value)(const char*, int) = [](const char* name, int normal) { return std::string(name) == "RX_VK_CONSOLE_ORDER" && !ab_side ? 0 : normal; };
    uint64_t (*gpu_guest)(uint64_t) = [](uint64_t g) { return g; };
    int (*gpu_read)(uint64_t, void*, uint64_t) = [](uint64_t g, void* d, uint64_t n) { std::memset(d, (int)(g & 0xff), n); return 1; };
};
static Host host_;
static Host* host = &host_;
static bool console_order_wanted() { return true; }
static bool co_ab_side() { return host->ab_value("RX_VK_CONSOLE_ORDER", 1) != 0; }
static int rec_timeline = 1;
static bool per_queue_fences_off() { return false; }
struct Written { uint64_t value = 0, part = 0; };
static std::map<uint64_t, Written> written;   // (a range by its address: the newest submission that wrote it, its writer's part)
static uint64_t memory_writeback_value(uint64_t g, uint64_t, bool* ever, uint64_t* part = nullptr, uint64_t* whole = nullptr) {
    uint64_t none = 0;
    if (!part) part = &none;
    if (!whole) whole = &none;
    *part = 0, *whole = 0;
    const auto it = written.find(g);
    *ever = it != written.end();
    if (!*ever) return 0;
    *whole = it->second.value;
    return it->second.value;
}
static std::vector<uint64_t> waited;
static void memory_rb_waited(uint64_t g, uint64_t) { waited.push_back(g); }
static uint64_t memory_in_place_writer_part(uint64_t g, uint64_t, uint64_t whole) { return written[g].value == whole ? written[g].part : 0; }
static console_order::InPlaceParts in_place;   // (as vk_memory.cpp keeps it)
static bool memory_co_tail_part(uint64_t value, uint64_t* part) { return in_place.upto(value, part); }
static bool wait_recorded_part(uint64_t part, uint64_t, int* ok) {
    std::unique_lock lk(gpu_mu);
    *ok = gpu_cv.wait_for(lk, std::chrono::seconds(5), [part] { return parts_done.load() >= part; });
    return true;
}
static void memory_co_log(double) {}
static uint64_t apart = 0, taken_through = 0;
static bool memory_sums_apart(uint64_t g) { return apart && g == apart; }
static int memory_sums_take(uint64_t, uint64_t through, uint32_t out[4]) { taken_through = through; out[0] = 7; return 1; }
using VkCommandBuffer = int;
struct Put { uint64_t gpu; uint8_t first; uint64_t n; };
static std::vector<Put> puts_;
static void gpu_write(VkCommandBuffer, uint64_t g, const void* d, uint64_t n) { puts_.push_back({g, *(const uint8_t*)d, n}); }
static int barriers;
static void full_barrier(VkCommandBuffer, const char*) { barriers++; }
static bool co_reset_due = false;
void co_reset_record(VkCommandBuffer cmd);
static std::atomic<uint64_t> co_recorded{0};
static std::mutex co_rec_mu;
static std::condition_variable co_rec_cv;
static std::atomic<bool> signal_open{false};
#include "co_waits.inc"
bool co_signal_due() { return signal_open.load(); }
bool co_signal_open() { return signal_open.load(); }

static void rules() {
    using console_order::Read;
    using console_order::read_rule;
    CHECK("nothing wrote it", read_rule(0, 10, 0) == Read::Nothing);
    CHECK("its writer is done", read_rule(10, 10, 12) == Read::Nothing);
    CHECK("nothing owed: the frame in flight's is read as it is", read_rule(11, 10, 0) == Read::Newer);
    CHECK("what was owed is done: the same", read_rule(12, 11, 11) == Read::Newer);
    CHECK("the frame let on ahead of wrote it: its writer", read_rule(11, 10, 12) == Read::Writer);
    CHECK("its last submission too", read_rule(12, 10, 12) == Read::Writer);
    CHECK("a newer one over it: all that is owed", read_rule(13, 10, 12) == Read::Owed);

    console_order::FrameFences f;
    CHECK("no frame yet", !f.ends_frame(0) && !f.ends_frame(5));
    f.submit(4), f.submit(5), f.present(6), f.submit(7);
    CHECK("a present's value and its last submission's end a frame", f.ends_frame(6) && f.ends_frame(5));
    CHECK("another's do not", !f.ends_frame(4) && !f.ends_frame(7));

    console_order::InPlaceParts p;
    uint64_t part = 77;
    CHECK("nothing recorded: not known", !p.upto(5, &part));
    p.note(3), p.recorded(4), p.note(6), p.note(5), p.recorded(9), p.recorded(10), p.note(8);
    CHECK("the newest such part when that submission was recorded", p.upto(4, &part) && part == 3 && p.upto(9, &part) && part == 6);
    CHECK("a later submission with none of its own: the same", p.upto(10, &part) && part == 6);
    CHECK("one in between is in the recording of the next", p.upto(7, &part) && part == 6);
    CHECK("one not recorded yet is not known", !p.upto(11, &part) && !p.upto(0, &part));
    for (uint64_t v = 11; v < 300; v++) p.note(v * 2), p.recorded(v);
    CHECK("an old one: a later part than it needs, never an earlier", p.upto(20, &part) && part >= 40);

    // a frame: the scene (programs 1 to 3; 3 follows pointers), then four passes over the picture, the third with program 5 again
    console_order::Tail t;
    int64_t works = 0, after = 0;
    const auto frame = [&](int scene, bool copied) {   // (the work the tail began before, from 1; 0: none)
        int began = 0, n = 0;
        const auto one = [&](uint64_t prog, bool pointers) {
            n++;
            if (t.due(prog)) t.begin(), began = n;
            t.work(prog, pointers || (t.began() && !copied && prog == 6));
        };
        for (int i = 0; i < scene; i++) one(1, false), one(5, false), one(3, true), one(2, false), one(3, true);
        one(4, false), one(5, false), one(6, false), one(5, false);
        t.frame_end(&works, &after);
        return began;
    };
    CHECK("the first frame has no tail", frame(4, true) == 0 && works == 24 && after == 4);
    CHECK("the next one's begins after the last work that reads in place", frame(4, true) == 21 && t.begins() == 1);
    CHECK("with fewer draws before it too", frame(2, true) == 11 && frame(7, true) == 36);
    CHECK("a pass that could not be a copy, once: the frame after has no tail to speak of", frame(4, false) == 21 && after == 1 && frame(4, true) == 0);
    CHECK("then it has again", frame(4, true) == 21);
    CHECK("twice: that program is left before the tail for a while", frame(4, false) == 21 && frame(4, false) == 0 && frame(4, false) == 0 && frame(4, false) == 0);
    for (int i = 0; i < 1800; i++) frame(1, true);
    CHECK("and tried again after it", frame(4, true) == 21);

    auto pages = std::make_unique<console_order::WindowPages>();
    using W = console_order::WindowPages;
    pages->frame_end();   // (the first frame's binds are noted from here on)
    CHECK("noted at the start", pages->noting() && !pages->any());
    pages->note(0x100000, 0x100), pages->note(0x205ff0, 0x20), pages->note(0x100000, 0x100);
    pages->frame_end();
    const uint32_t wrote[] = {0x300, 0x100, 0x206};
    CHECK("the pages the frame before had bound are learned, each once", pages->window(wrote, 3) == 2 && pages->learned() == 2 && pages->any());
    CHECK("a bind that touches one is told", pages->hit(0x100000, 1) && pages->hit(0xff000, 0x1001) && pages->hit(0x206000, 0x10));
    CHECK("its neighbours are not", !pages->hit(0xff000, 0x1000) && !pages->hit(0x101000, 0x1000) && !pages->hit(0x300000, 0x1000));
    CHECK("a wide one over 1 GB finds it", pages->hit(0, 1ull << 30) && !pages->hit(0x40000000, 1ull << 31));
    CHECK("known already: none new", pages->window(wrote, 3) == 0);
    for (uint64_t i = 0; i < W::kForget + 600; i++) pages->frame_end();
    CHECK("one not written for a minute is let go", !pages->any() && !pages->hit(0x100000, 1));
    int noted = 0;
    for (int i = 0; i < 700; i++) noted += pages->noting(), pages->frame_end();
    CHECK("one frame in seven noted in steady play", noted >= 99 && noted <= 101);

    auto recent = std::make_unique<console_order::RecentPages>();
    recent->note(0x44e48b010, 0x100000), recent->note(0x100fff, 2);
    CHECK("the pages of a range, its last one too", recent->any(0x44e48b000, 1) && recent->any(0x44e58b000, 1) && recent->any(0x44e4c0000, 0x10) && recent->any(0x100000, 1) && recent->any(0x101000, 1));
    CHECK("not the ones beside it", !recent->any(0x44e48a000, 0x1000) && !recent->any(0x44e58c000, 0x1000) && !recent->any(0xff000, 0x1000) && !recent->any(0x102000, 0x10000));
    CHECK("a range over it", recent->any(0x44e400000, 0x8c000) && !recent->any(0x44e400000, 0x8b000) && recent->any(0, 1ull << 36));
    for (int i = 0; i < 63; i++) recent->frame_end();
    recent->note(0x5000, 1), recent->frame_end();
    for (int i = 0; i < 63; i++) recent->frame_end();
    CHECK("kept for 64 frames at least", recent->any(0x5000, 1) && recent->any(0x100000, 1));
    recent->frame_end();
    CHECK("and let go after 128", !recent->any(0x5000, 1) && !recent->any(0x44e48b000, 1));
}

// (vk_internal.h's look before a bind, included as co_bind.inc: which binds go on to the pages' own list)
struct BufferRef { int buffer = 0; explicit operator bool() const { return buffer != 0; } };
bool g_co_watch = false, g_co_note = false, g_co_tail = false;
uint64_t g_co_near[256]{};
BufferRef memory_co_bind_slow(uint64_t, uint64_t, uint64_t) { return {1}; }
#include "co_bind.inc"
static void near_look() {
    const auto asked = [](uint64_t at, uint64_t n) { return (bool)memory_co_bind(at, n, 16); };
    CHECK("nothing watched: no look", !asked(0, 1ull << 30));
    g_co_watch = true;
    const uint64_t page = 0x12345;
    g_co_near[page >> 6 & 255] |= 1ull << (page & 63);
    CHECK("the page itself, by its first and last byte", asked(page << 12, 1) && asked((page << 12) + 4095, 1));
    CHECK("not its neighbours", !asked((page - 1) << 12, 4096) && !asked((page + 1) << 12, 4096));
    CHECK("a range that ends on it, or begins on it", asked((page - 3) << 12, 3 * 4096 + 1) && asked((page << 12) + 4000, 300 * 4096));
    CHECK("ranges beside it", !asked((page - 300) << 12, 300 * 4096) && !asked((page + 1) << 12, 700 * 4096));
    CHECK("a wide one over it", asked((page - 500) << 12, 1000 * 4096));
    CHECK("wider than the look: always", asked((page + 1) << 12, (4ull << 20) + 1));
    g_co_tail = true;
    CHECK("in a frame's tail: always", asked((page + 1) << 12, 16));
    g_co_tail = false, g_co_note = true;
    CHECK("a noted frame's: always", asked((page + 1) << 12, 16));
}

static void waits() {
    using namespace std::chrono_literals;
    // frame N-2: submission 1, present 2, whose last part that reads the game's memory where it lies is 3; N-1: submission 3, present 4 (behind a signal)
    co_fence_submit(1), co_fence_present(2), co_fence_submit(3), co_fence_present(4);
    in_place.note(3), in_place.recorded(1), in_place.recorded(2), in_place.note(9);
    co_recorded = 2, signal_open = true;
    {
        std::thread gpu([] { std::this_thread::sleep_for(20ms); part_reach(3); });
        CHECK("recorded, its signal to come: let on ahead of the GPU", co_hook(MKWVK_CO_FRAME_WAIT, 2, 0) == 2 && completed() == 0 && plain_waits == 0);
        CHECK("and past the last part that reads the game's memory where it lies", parts_done == 3);
        gpu.join();
    }
    CHECK("the frame's second wait, for one before it: still owed", co_hook(MKWVK_CO_FRAME_WAIT, 1, 0) == 2 && co.owed == 2 && completed() == 0 && plain_waits == 0);
    CHECK("what was held back is on its way", flushes == 1);
    CHECK("the signal still open: nothing to pay yet", !co_hook(MKWVK_CO_OWED, 0, 0));
    // the game's reads between the two
    written[0x10] = {2, 5};
    {
        std::thread gpu([] { std::this_thread::sleep_for(20ms); part_reach(5); });
        co_read(0x10, 64);
        CHECK("a read of that frame's result waits for its writer's part, not for the frame", parts_done == 5 && completed() == 0 && co.owed == 2);
        CHECK("and its range is remembered, so that its writers end their parts", waited.size() == 1 && waited[0] == 0x10);
        gpu.join();
    }
    written[0x30] = {1, 1};
    gpu_reach(1);
    CHECK("the second wait, for one the GPU has done: nothing is paid for it", co_hook(MKWVK_CO_FRAME_WAIT, 1, 0) == 1 && co.owed == 2 && plain_waits == 0);
    const int64_t t0 = gf_now();
    co_read(0x30, 64);
    CHECK("a finished one waits for nothing", gf_now() - t0 < 5000000);
    // the signal, and the rest of the wait after it
    signal_open = false;
    CHECK("the signal made: owed", co_hook(MKWVK_CO_OWED, 0, 0) == 1);
    std::thread other([] { CHECK("owed by the thread that was let on alone", co_hook(MKWVK_CO_OWED, 0, 0) != 1); });
    other.join();
    {
        std::thread gpu([] { std::this_thread::sleep_for(20ms); gpu_reach(2); });
        co_hook(MKWVK_CO_PAY, 0, 0);
        CHECK("the game goes on with that frame done on the GPU, as on the console", completed() >= 2 && co.owed == 0);
        gpu.join();
    }
    CHECK("past the signal, nothing owed any more", co_hook(MKWVK_CO_OWED, 0, 0) == 2);
    CHECK("and it is the newest frame waited for", co.paid == 2);
    written[0x40] = {4, 9};
    const int64_t t1 = gf_now();
    co_read(0x40, 64);
    CHECK("a result of the frame in flight is read as it is", gf_now() - t1 < 5000000 && completed() == 2);

    // (from here on no part but those done reads in place)
    for (uint64_t v = 3; v < 60; v++) in_place.recorded(v);
    part_reach(9);

    // the next frame's: not recorded for longer than it is given, then no signal due, then a fence that ends no frame
    signal_open = true, co_recorded = 2;
    CHECK("not recorded in time: the plain wait", co_hook(MKWVK_CO_FRAME_WAIT, 4, 0) == 0 && co.owed == 0);
    co_recorded = 4, signal_open = false;
    CHECK("no signal to come: the plain wait", co_hook(MKWVK_CO_FRAME_WAIT, 4, 0) == 0 && co.owed == 0);
    co_fence_submit(5), co_fence_submit(6), co_recorded = 6, signal_open = true;
    CHECK("a fence in a frame's middle: the plain wait", co_hook(MKWVK_CO_FRAME_WAIT, 5, 0) == 0 && co.owed == 0);
    gpu_reach(4);
    CHECK("done already", co_hook(MKWVK_CO_FRAME_WAIT, 4, 0) == 1 && co.owed == 0);
    co_fence_submit(70), co_fence_present(71), co_recorded = 71;
    CHECK("its last part in place not known: the plain wait", co_hook(MKWVK_CO_FRAME_WAIT, 71, 0) == 0 && co.owed == 0);
    co_recorded = 6;

    // a signal that never comes: the next wait pays; and a read with a newer writer over the range pays it all
    co_fence_present(7), co_recorded = 7;
    CHECK("let on", co_hook(MKWVK_CO_FRAME_WAIT, 7, 0) == 2);
    written[0x50] = {8, 12};
    {
        std::thread gpu([] { std::this_thread::sleep_for(20ms); gpu_reach(7); });
        co_read(0x50, 64);
        CHECK("a newer writer over it: the whole frame", completed() == 7 && co.owed == 0);
        gpu.join();
    }
    co_fence_submit(8), co_fence_present(9), co_fence_submit(10), co_fence_present(11), co_recorded = 11;
    CHECK("let on again", co_hook(MKWVK_CO_FRAME_WAIT, 9, 0) == 2);
    {
        std::thread gpu([] { std::this_thread::sleep_for(20ms); gpu_reach(9); });
        CHECK("its signal never came: paid at the next wait", co_hook(MKWVK_CO_FRAME_WAIT, 11, 0) == 2 && completed() == 9 && co.owed == 11);
        gpu.join();
    }
    gpu_reach(11);
    signal_open = false;
    co_hook(MKWVK_CO_PAY, 0, 0);

    // what the game reads and writes at a frame's end by its own hooks (game/oot_gpu_results.c)
    written[0x60] = {12, 1};
    CHECK("the GPU has yet to write it", co_hook(MKWVK_CO_PENDING, 0x60, 64) == 1);
    CHECK("it has written this, and never that", !co_hook(MKWVK_CO_PENDING, 0x10, 64) && !co_hook(MKWVK_CO_PENDING, 0x70, 64));
    CHECK("the hook is in use", co_hook(MKWVK_CO_ON, 0, 0) == 1);
    CHECK("two blocks to be filled anew, one of them twice", co_hook(MKWVK_CO_RESET, 0x1000, 0x21) && co_hook(MKWVK_CO_RESET, 0x2000, 0x22) &&
                                                               co_hook(MKWVK_CO_RESET, 0x1000, 0x23) && !co_hook(MKWVK_CO_RESET, 0x3001, 0x24));
    CHECK("not before the signal's job", !co_reset_due);
    co_reset_take();
    CHECK("due then", co_reset_due);
    co_reset_record(0);
    CHECK("each once, the newest bytes, before the work that follows", puts_.size() == 2 && puts_[0].gpu == 0x1000 && puts_[0].first == 0x23 && puts_[0].n == 0x90 &&
                                                                           puts_[1].gpu == 0x2000 && barriers == 1 && !co_reset_due);
    apart = 0x60;
    const int64_t t2 = gf_now();
    co_read(0x60, 0x1040);
    CHECK("the exposure's block, read from its copies, waits for nothing", gf_now() - t2 < 5000000 && completed() == 11);
    uint32_t w[4];
    CHECK("its sums: of the newest frame waited for", co_hook(MKWVK_CO_SUMS, 0x60, (uint64_t)(uintptr_t)w) == 1 && w[0] == 7 && taken_through == 11);

    // an event the frames wait for that nothing signals: three frames paid late, then each at its first signal
    signal_open = true;
    for (uint64_t f = 12; f < 20; f += 2) co_fence_submit(f), co_fence_present(f + 1);
    co_recorded = 21;
    CHECK("let on", co_hook(MKWVK_CO_FRAME_WAIT, 13, 0) == 2);
    for (uint64_t f = 15; f < 20; f += 2) {
        co.met = true;
        CHECK("the signal still open: not paid", !co_hook(MKWVK_CO_OWED, 0, 0));
        gpu_reach(f - 2);
        CHECK("let on again", co_hook(MKWVK_CO_FRAME_WAIT, f, 0) == 2);
    }
    CHECK("a signal made, and one that never comes: paid at the first", !co_hook(MKWVK_CO_OWED, 0, 0) && (co.met = true, co_hook(MKWVK_CO_OWED, 0, 0) == 1));
    gpu_reach(19);
    co_hook(MKWVK_CO_PAY, 0, 0);

    // HOS_AB's other side: the plain waits
    ab_side = 0;
    co_fence_submit(22), co_fence_present(23), co_recorded = 23, signal_open = true;
    CHECK("the A/B's other side: the plain wait", co_hook(MKWVK_CO_FRAME_WAIT, 23, 0) == 0 && co.owed == 0);
    co_log(600);
    CHECK("the log's line", log_text.find("vk: the console's order (600 presents): the game let on ahead of the GPU 8 times") != std::string::npos);
}

int main() {
    rules();
    near_look();
    waits();
    if (failures) return std::printf("%d failed\n", failures), 1;
    std::puts("ok");
}
