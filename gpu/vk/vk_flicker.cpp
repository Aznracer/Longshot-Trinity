// (Longshot Trinity v0.8.91, diagnostics) RX_VK_FLICKER_LOG=1: far rocks in Hyrule Field go black for a frame now and then, too seldom
// for a dump and too short to say what was on the screen. Each present's picture is copied small (640 x 360) into host memory, and a few
// presents on compared with the ones around it (flicker_find.h). One found: its frame's number, where, what the frames around it drew,
// and the notes the renderer made while it replayed them (flicker_note: textures sampled with nothing in them, made, let go), 40 times;
// and the three pictures side by side as flicker/<n>.png in the title's folder, 10 of them. A copy is ~0.05 ms of GPU time, the look
// ~0.1 ms of the replay's.
#include "vk_flicker.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>

#include "flicker_find.h"
#include "vk_dump.h"      // (write_png)
#include "vk_texture.h"
#include "vk_work.h"   // (after the others: counts the commands that do GPU work, for full_barrier)

namespace mkwvk {
bool flicker_on = false;
int64_t draw_stats_dummies();
void draw_stats(int64_t* draws, int64_t* skipped, int64_t* dispatches, int64_t* pipes);
void draw_stats2(int64_t* passes, int64_t* mesh, double* pipeline_ms);
void draw_stats3(int64_t* pending_skips, int64_t* waits, double* wait_ms);
namespace {
using namespace flicker_find;
constexpr uint32_t kSlots = 8;   // (the GPU is two or three presents behind, and three are held at a time)
struct Counts {
    int64_t draws = 0, skipped = 0, dispatches = 0, passes = 0, mesh = 0, not_ready = 0, dummies = 0;
};
struct Slot {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    void* map = nullptr;
    uint64_t value = 0, frame = 0;
    Counts did;   // (that frame's own)
};
Slot slots[kSlots];
VkImage small = VK_NULL_HANDLE;
VmaAllocation small_alloc = nullptr;
bool small_ready = false, broken = false;
uint64_t recorded = 0, looked = 2;   // (presents recorded; the next one to look at, as the last of three)
Counts total;

struct Note {
    uint64_t frame = 0;
    char text[136] = "";
};
std::mutex notes_mu;
std::vector<Note> notes;
uint64_t note_at = 0;

Counts counts_now() {
    Counts c;
    int64_t pipes, waits;
    double ms;
    draw_stats(&c.draws, &c.skipped, &c.dispatches, &pipes);
    draw_stats2(&c.passes, &c.mesh, &ms);
    draw_stats3(&c.not_ready, &waits, &ms);
    c.dummies = draw_stats_dummies();
    return c;
}
void image_to(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = from, b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}
bool make() {
    if (small || broken) return !broken;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {kW, kH, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    bool ok = create_image(ci, small, small_alloc);
    for (Slot& s : slots)
        ok = ok && create_buffer_cached((uint64_t)kW * kH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, s.buffer, s.alloc, &s.map) && s.map;
    if (!ok) {
        broken = true;
        logf("vk: flicker log: no memory for its pictures: off");
    }
    return ok;
}
void say(const Slot& a, const Slot& b, const Slot& c, const Found& f) {
    static int told = 0, pictures = 0;
    static uint64_t last = 0;
    if (told >= 40) return;
    const bool near = last && b.frame < last + 30;   // (a flicker that goes on: one picture of it)
    last = b.frame;
    const int n = ++told;
    logf("vk: flicker %d: frame %llu black from %u%% to %u%% across, %u%% to %u%% down (%u cells; brightness %u, %u, %u)", n,
         (unsigned long long)b.frame, f.x0, f.x1, f.y0, f.y1, f.cells, f.before, f.now, f.after);
    for (const Slot* s : {&a, &b, &c})
        logf("vk: flicker %d:   frame %llu: %lld draws, %lld skipped (%lld not ready), %lld mesh, %lld dispatches, %lld passes, %lld samples of no "
             "image", n, (unsigned long long)s->frame, (long long)s->did.draws, (long long)s->did.skipped, (long long)s->did.not_ready,
             (long long)s->did.mesh, (long long)s->did.dispatches, (long long)s->did.passes, (long long)s->did.dummies);
    {
        std::lock_guard lk(notes_mu);
        int lines = 0;
        const size_t have = notes.size();
        for (size_t i = 0; i < have && lines < 90; i++) {
            const Note& x = notes[(note_at + i) % have];
            if (!x.text[0] || x.frame + 2 < b.frame || x.frame > c.frame) continue;
            lines++;
            logf("vk: flicker %d:   %llu: %s", n, (unsigned long long)x.frame, x.text);
        }
        if (!lines) logf("vk: flicker %d:   nothing noted in those frames", n);
    }
    if (near || pictures >= 10) return;
    const int picture = ++pictures;
    auto side = std::make_shared<std::vector<uint8_t>>((size_t)kW * 3 * kH * 4);
    int k = 0;
    for (const Slot* s : {&a, &b, &c}) {
        for (uint32_t y = 0; y < kH; y++)
            std::memcpy(side->data() + ((size_t)y * kW * 3 + (size_t)k * kW) * 4, (const uint8_t*)s->map + (size_t)y * kW * 4, (size_t)kW * 4);
        k++;
    }
    for (size_t i = 3; i < side->size(); i += 4) (*side)[i] = 255;
#ifdef __PROSPERO__
    const std::string dir = "/app0/flicker";
#else
    const std::string dir = "flicker";
#endif
    std::thread([side, dir, n, picture] {
        mkdir(dir.c_str(), 0777);
        const std::string path = dir + "/" + std::to_string(picture) + ".png";
        const bool ok = write_png(path.c_str(), side->data(), kW * 3, kH);
        logf("vk: flicker %d: the frames before, in and after it: %s%s", n, path.c_str(), ok ? "" : " (not written)");
    }).detach();
}
}  // namespace

void flicker_init() {
    const char* e = getenv("RX_VK_FLICKER_LOG");
    if (!e || atoi(e) == 0) return;
    notes.resize(2048);
    flicker_on = true;
    logf("vk: flicker log: on (RX_VK_FLICKER_LOG): parts of the picture black for one frame are told, with what that frame did");
}
void flicker_note(const char* fmt, ...) {
    if (!flicker_on) return;
    Note n;
    n.frame = texture_frame_no();
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(n.text, sizeof n.text, fmt, ap);
    va_end(ap);
    std::lock_guard lk(notes_mu);
    notes[note_at++ % notes.size()] = n;
}
void flicker_present(VkCommandBuffer cmd, VkImage src, uint32_t w, uint32_t h, uint64_t value, uint64_t frame) {
    if (!flicker_on || !src || !w || !h || !make()) return;
    // the ones the GPU is past, three at a time
    const uint64_t done = vk_timeline_completed();
    while (looked < recorded && slots[looked % kSlots].value <= done) {
        const Slot &a = slots[(looked - 2) % kSlots], &b = slots[(looked - 1) % kSlots], &c = slots[looked % kSlots];
        if (a.frame + 1 != b.frame || b.frame + 1 != c.frame) {   // (a present left out between them)
            looked++;
            continue;
        }
        if (const Found f = black((const uint8_t*)a.map, (const uint8_t*)b.map, (const uint8_t*)c.map); f.cells) say(a, b, c, f);
        looked++;
    }
    const Counts now = counts_now();
    Counts did{now.draws - total.draws, now.skipped - total.skipped, now.dispatches - total.dispatches, now.passes - total.passes,
               now.mesh - total.mesh, now.not_ready - total.not_ready, now.dummies - total.dummies};
    total = now;
    if (recorded >= looked - 2 + kSlots) return;   // (the oldest is still to be looked at: this present is left out)
    Slot& s = slots[recorded % kSlots];
    image_to(cmd, small, small_ready ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    small_ready = true;
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {(int32_t)w, (int32_t)h, 1};
    b.dstOffsets[1] = {(int32_t)kW, (int32_t)kH, 1};
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_GENERAL, small, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
    image_to(cmd, small, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {kW, kH, 1}};
    vkCmdCopyImageToBuffer(cmd, small, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.buffer, 1, &c);
    VkBufferMemoryBarrier2 read{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    read.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, read.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    read.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, read.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    read.srcQueueFamilyIndex = read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    read.buffer = s.buffer, read.size = (VkDeviceSize)kW * kH * 4;
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.bufferMemoryBarrierCount = 1, d.pBufferMemoryBarriers = &read;
    vkCmdPipelineBarrier2(cmd, &d);
    s.value = value, s.frame = frame, s.did = did;
    recorded++;
}
}  // namespace mkwvk
