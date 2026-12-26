// (Longshot Trinity v0.8.96) The GPU's own small ranges copied for a frame's tail (gpu/vk/vk_memory.cpp, CoCarry; tests/test_tail_carry.py cuts it out) over a made-up
// GPU: frames of random writes and reads with the tail begun anywhere, and the game writing its next frame over every range the moment it is let on. Each read must
// find what the frame's own order says lies there
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <random>
#include <vector>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using VkBuffer = uint64_t; using VkCommandBuffer = uint64_t; using VkDeviceSize = uint64_t; using VmaAllocation = void*; using VkBufferUsageFlags = uint32_t;
#define VK_NULL_HANDLE 0
enum { VK_BUFFER_USAGE_TRANSFER_DST_BIT = 1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT = 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT = 4, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT = 8, VK_BUFFER_USAGE_INDEX_BUFFER_BIT = 16, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT = 32 };
struct VkBufferCopy { VkDeviceSize srcOffset, dstOffset, size; };
struct BufferRef { VkBuffer buffer = 0; uint64_t offset = 0, size = 0, address = 0; explicit operator bool() const { return buffer != 0; } };
void logf(const char*, ...) {}
constexpr uint64_t kGame = 1, kCarry = 2, kBase = 0x100000;
constexpr size_t kGameWords = 256 << 10;
std::vector<uint32_t> game(kGameWords), carry, shadow(kGameWords);   // (the shadow: the frame's own order, as it is recorded)
std::vector<std::function<void()>> ops;
bool pass_open = false, barrier_due = false;
void end_pass(VkCommandBuffer) { pass_open = false; }
void full_barrier(VkCommandBuffer, const char*) { CHECK(!pass_open); barrier_due = false; }
bool create_buffer(uint64_t n, uint32_t, bool, VkBuffer& b, VmaAllocation&, void*) { carry.assign(n / 4, 0xdeadbeef), b = kCarry; return true; }
void vkCmdCopyBuffer(VkCommandBuffer, VkBuffer from, VkBuffer to, uint32_t n, const VkBufferCopy* r) {
    CHECK(from == kGame && to == kCarry && n == 1 && !barrier_due && !pass_open);
    ops.push_back([c = *r] { std::copy_n(&game[c.srcOffset / 4], c.size / 4, &carry[c.dstOffset / 4]); });
}
struct Range { uint64_t guest, size; bool written = false; };
std::vector<Range> ranges;
void write(std::vector<uint32_t>& m, const Range& r, uint32_t v) { for (size_t i = 0; i < r.size / 4; i++) m[(r.guest - kBase) / 4 + i] = v * 0x9E3779B9u + (uint32_t)i; }
bool memory_gpu_written(uint64_t guest, uint64_t size) { for (auto& r : ranges) if (r.written && guest < r.guest + r.size && r.guest < guest + size) return true; return false; }
BufferRef gpu_buffer_bind(uint64_t gpu, uint64_t size, bool) { return {kGame, gpu - kBase, size, 0}; }
bool g_co_tail = false; uint64_t g_co_writes = 0;
struct { uint32_t frame = 1; struct { void note(uint64_t, uint64_t) {} } gpu; struct Pages { bool hit(uint64_t, uint64_t) { return true; } } at, *pages = &at; } co_t;
#include "carry.inc"
int main() {
    std::mt19937 rng(20261225);
    const auto under = [&](uint32_t n) { return rng() % n; };
    uint64_t at = kBase;
    for (uint64_t size : {128u, 256u, 4096u, 64u << 10, 80u << 10, 1024u, 16u, 512u, 2048u, 768u, 8192u, 336u, 12288u}) ranges.push_back({at, size}), at += (size + 4095) & ~4095ull;
    uint32_t value = 1;
    int64_t reads = 0, bound = 0, quiet_n = 0, noted_tail = 0;
    for (int frame = 0; frame < 6000; frame++) {
        ops.clear();
        if (frame % 100 == 99) co_t.frame += 1801;   // (what was held may be tried again)
        const size_t works = 30, tail_at = under((uint32_t)works + 8);
        const uint32_t busy = 1 + under(8);   // (with few of them in use, all of them fit)
        size_t let_on = 0;
        for (size_t w = 0; w < works; w++) {
            if (w == tail_at) {
                memory_co_carry(7);
                g_co_tail = true, let_on = ops.size();   // (the parts before the tail count whole)
            }
            Range& r = ranges[(frame / 1500 * 3 + under(busy)) % ranges.size()];
            if (under(4) == 0 && (w < 8 || under(60) == 0)) {   // the GPU writes there, in place: most of it early in a frame
                const uint32_t v = value++;
                r.written = true;
                co_gpu_wrote(r.guest, r.size);
                write(shadow, r, v);
                ops.push_back([r, v] { write(game, r, v); });
                if (g_co_tail) let_on = ops.size();
                continue;
            }
            uint64_t from = r.guest, size = r.size;
            if (under(3) == 0) from += (under((uint32_t)(size / 16)) * 16ull), size = std::min<uint64_t>(r.guest + r.size - from, 16 + under(8) * 16);
            BufferRef b;
            bool quiet = false;
            const bool own = memory_gpu_written(from, size);
            if (own) b = carry_bind(from, from, size, under(2) ? 16 : 256, &quiet);
            CHECK(!b || g_co_tail);
            CHECK(!(quiet && g_co_tail));   // (in the tail every bind that is no copy is noted)
            bound += b.buffer == kCarry, quiet_n += quiet, reads++;
            const bool in_place = !b;
            if (!b) b = gpu_buffer_bind(from, size, false);
            const std::vector<uint32_t> want(&shadow[(from - kBase) / 4], &shadow[(from - kBase) / 4] + size / 4);
            ops.push_back([b, want] { const auto& m = b.buffer == kCarry ? carry : game; CHECK(std::equal(want.begin(), want.end(), &m[b.offset / 4])); });
            if (g_co_tail && in_place && !quiet) let_on = ops.size(), noted_tail++;
        }
        if (!g_co_tail) let_on = ops.size();
        // the GPU, and the game's next frame over everything as soon as it is let on
        const uint32_t next = value++;
        for (size_t i = 0; i <= ops.size(); i++) {
            if (i == let_on) std::fill(game.begin(), game.end(), next);
            if (i < ops.size()) ops[i]();
        }
        std::fill(game.begin(), game.end(), next), std::fill(shadow.begin(), shadow.end(), next);
        for (auto& r : ranges) r.written = false;
        g_co_tail = false, memory_co_carry_drop(), co_t.frame++;
    }
    printf("%lld reads, %lld from copies in the tail, %lld left where they lie there, %lld before it that hold it back no more, %lld copies too old by then\n", (long long)reads, (long long)bound, (long long)noted_tail, (long long)quiet_n, (long long)co_carry.late);
    CHECK(bound > 1000 && noted_tail > 3000 && quiet_n > 500 && co_carry.late > 20);
    puts("OK");
}
