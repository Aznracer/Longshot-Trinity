// (Longshot Trinity v0.8.91, diagnostics) RX_VK_FLICKER_LOG=1: far rocks in Hyrule Field go black for a frame now and then, too seldom
// for a dump and too short to say what was on the screen. Each present's picture is copied small (640 x 360) into host memory, and a few
// presents on compared with the ones around it (flicker_find.h). One found: its frame's number, where, what the frames around it drew,
// and the notes the renderer made while it replayed them (flicker_note: textures sampled with nothing in them, made, let go), 40 times;
// and the three pictures side by side as flicker/<n>.png in the title's folder, 10 of them. A copy is ~0.05 ms of GPU time, the look
// ~0.1 ms of the replay's.
#include "vk_flicker.h"

#include <atomic>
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

#include "../../host/test_build.h"
#include "flicker_find.h"
#include "vk_dump.h"      // (write_png)
#include "vk_present_rect.h"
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
/// src (GENERAL) into a small picture and that into host memory
void copy_small(VkCommandBuffer cmd, VkImage src, int x, int y, uint32_t w, uint32_t h, VkImage small, bool& ready, VkBuffer buffer) {
    image_to(cmd, small, ready ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    ready = true;
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[0] = {x, y, 0}, b.srcOffsets[1] = {x + (int32_t)w, y + (int32_t)h, 1};
    b.dstOffsets[1] = {(int32_t)kW, (int32_t)kH, 1};
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_GENERAL, small, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
    image_to(cmd, small, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {kW, kH, 1}};
    vkCmdCopyImageToBuffer(cmd, small, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &c);
    VkBufferMemoryBarrier2 read{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    read.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, read.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    read.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, read.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    read.srcQueueFamilyIndex = read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    read.buffer = buffer, read.size = (VkDeviceSize)kW * kH * 4;
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.bufferMemoryBarrierCount = 1, d.pBufferMemoryBarriers = &read;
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
/// The three side by side, written by a thread of its own: flicker/<name>.png in the title's folder
void picture_out(const void* a, const void* b, const void* c, int n, const std::string& name) {
    auto side = std::make_shared<std::vector<uint8_t>>((size_t)kW * 3 * kH * 4);
    int k = 0;
    for (const void* map : {a, b, c}) {
        for (uint32_t y = 0; y < kH; y++)
            std::memcpy(side->data() + ((size_t)y * kW * 3 + (size_t)k * kW) * 4, (const uint8_t*)map + (size_t)y * kW * 4, (size_t)kW * 4);
        k++;
    }
    for (size_t i = 3; i < side->size(); i += 4) (*side)[i] = 255;
#ifdef __PROSPERO__
    const std::string dir = "/app0/flicker";
#else
    const std::string dir = "flicker";
#endif
    std::thread([side, dir, n, name] {
        mkdir(dir.c_str(), 0777);
        const std::string path = dir + "/" + name + ".png";
        const bool ok = write_png(path.c_str(), side->data(), kW * 3, kH);
        logf("vk: flicker %d: the frames before, in and after it: %s%s", n, path.c_str(), ok ? "" : " (not written)");
    }).detach();
}
int faint_n = 0, black_n = 0;   // (v1.5.0: how many of each)
std::atomic<int> place_n{0};    // (v1.5.0: the places so far: 40 of each kind were gone in Hyrule Field before the graveyard's fog)
void say(const Slot& a, const Slot& b, const Slot& c, const Found& f, bool faint) {
    static int told_black = 0, told_faint = 0, pictures = 0, every = 0, place = 0, place_pictures = 0;
    static uint64_t last = 0;
    if (const int now = place_n.load(std::memory_order_relaxed); now != place) place = now, told_black = told_faint = place_pictures = 0;
    int& told = faint ? told_faint : told_black;
    if (told >= 10 || every >= 200) return;
    const bool near = last && b.frame < last + 30;   // (a flicker that goes on: one picture of it)
    if (faint && near) return;                       // (and one line: fire and lightning go on)
    last = b.frame;
    told++;
    const int n = ++every;
    if (faint)
        logf("vk: flicker %d: frame %llu a little %s from %u%% to %u%% across, %u%% to %u%% down (%u parts of %u; brightness %.1f, %.1f, %.1f)", n, (unsigned long long)b.frame,
             f.now > f.before ? "lighter" : "darker", f.x0, f.x1, f.y0, f.y1, f.cells, kZw * kZh, f.before / 10.0, f.now / 10.0, f.after / 10.0);
    else logf("vk: flicker %d: frame %llu black from %u%% to %u%% across, %u%% to %u%% down (%u cells; brightness %u, %u, %u)", n,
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
    if (near || pictures >= 16 || place_pictures >= 3) return;
    place_pictures++;
    const int picture = ++pictures;
    picture_out(a.map, b.map, c.map, n, std::to_string(picture));
}
}  // namespace

void flicker_init() {
#ifdef __PROSPERO__
    constexpr int normal = TRINITY_TEST_BUILD && TRINITY_TEST_FLICKER;
#else
    constexpr int normal = 0;
#endif
    if (!env_on_or("RX_VK_FLICKER_LOG", normal)) return;
    notes.resize(2048);
    flicker_on = true;
    logf("vk: flicker log: on (RX_VK_FLICKER_LOG): parts of the picture black, or a little lighter or darker, for one frame are told, with what that frame did");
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
void flicker_place() { place_n.fetch_add(1, std::memory_order_relaxed); }

// ---- (Longshot Trinity v1.5.0) what is shown ----
// The looks above are at the game's own pictures. With frame generation every other one on the screen is a made one, and a fog that these have a little lighter flickers though the game's
// never do. So the pictures are looked at once more as they go to the screen, in their order: how many of the made ones and of the game's are a little lighter or darker than both around
// them. A line every 3,600 of them and at every new place, the first of each kind as pictures
namespace {
struct Shown {
    static constexpr uint32_t kRing = 16, kBehind = kPresentSlotsMax + 1;   // (a present's copy is done so many presents later, as vk_imgui.cpp's kFramesLater)
    struct Slot {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation alloc = nullptr;
        void* map = nullptr;
        bool made = false;
        Means means;
    } slot[kRing];
    VkImage small = VK_NULL_HANDLE;
    VmaAllocation small_alloc = nullptr;
    bool ready = false, tried = false, ok = false;
    uint64_t taken = 0, looked = 0;
    int64_t of[2] = {}, off[2] = {};   // (the game's, made ones: looked at; and not between the two around them)
    int told[2] = {}, place = 0, pictures = 0;

    bool make() {
        if (tried) return ok;
        tried = true;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D, ci.format = VK_FORMAT_R8G8B8A8_UNORM, ci.extent = {kW, kH, 1}, ci.mipLevels = ci.arrayLayers = 1, ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        ok = create_image(ci, small, small_alloc);
        for (Slot& s : slot) ok = ok && create_buffer_cached((uint64_t)kW * kH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, s.buffer, s.alloc, &s.map) && s.map;
        return ok;
    }
    void line() {
        if (of[0] + of[1] >= 600)
            logf("vk: flicker, as shown: of %lld frames made in between %lld were a little lighter or darker than both around them, of %lld of the game's own %lld", (long long)of[1],
                 (long long)off[1], (long long)of[0], (long long)off[0]);
        of[0] = of[1] = off[0] = off[1] = 0;
    }
    void look() {
        for (; looked + kBehind <= taken; looked++) {
            Slot& c = slot[looked % kRing];
            c.means = means((const uint8_t*)c.map);
            if (looked < 2) continue;
            const Slot &a = slot[(looked - 2) % kRing], &b = slot[(looked - 1) % kRing];
            of[b.made]++;
            const Found f = faint(a.means, b.means, c.means);
            if (!f.cells) continue;
            off[b.made]++;
            if (told[b.made]++ >= 2) continue;
            static int n = 1000;
            logf("vk: flicker %d, as shown: %s a little %s from %u%% to %u%% across, %u%% to %u%% down (%u parts of %u; brightness %.1f, %.1f, %.1f)", ++n, b.made ? "a frame made in between" : "a frame of the game's",
                 f.now > f.before ? "lighter" : "darker", f.x0, f.x1, f.y0, f.y1, f.cells, kZw * kZh, f.before / 10.0, f.now / 10.0, f.after / 10.0);
            if (told[b.made] == 1 && pictures < 12) picture_out(a.map, b.map, c.map, n, "shown" + std::to_string(++pictures));
        }
    }
} shown;
}  // namespace
void flicker_shown(VkCommandBuffer cmd, VkImage src, uint32_t w, uint32_t h, const int crop[4], bool made) {
    if (!flicker_on || !src || !w || !h || !shown.make()) return;
    shown.look();
    if (const int now = place_n.load(std::memory_order_relaxed); now != shown.place) shown.line(), shown.place = now, shown.told[0] = shown.told[1] = 0;
    if (shown.of[0] + shown.of[1] >= 3600) shown.line();
    Shown::Slot& s = shown.slot[shown.taken % Shown::kRing];
    const PresentSourceRect r = present_source_rect(w, h, crop);
    if (!r.w || !r.h) return;
    full_barrier(cmd);
    copy_small(cmd, src, (int)r.x, (int)r.y, r.w, r.h, shown.small, shown.ready, s.buffer);
    full_barrier(cmd);
    s.made = made, shown.taken++;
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
        if (const Found f = black((const uint8_t*)a.map, (const uint8_t*)b.map, (const uint8_t*)c.map); f.cells) black_n++, say(a, b, c, f, false);
        else {
            static Means of[3];
            static uint64_t frames[3] = {UINT64_MAX, UINT64_MAX, UINT64_MAX};   // (each picture's means once)
            const Slot* s[3] = {&a, &b, &c};
            const Means* m[3];
            for (int i = 0; i < 3; i++) {
                const uint64_t k = s[i]->frame % 3;
                if (frames[k] != s[i]->frame) of[k] = means((const uint8_t*)s[i]->map), frames[k] = s[i]->frame;
                m[i] = &of[k];
            }
            if (const Found g = faint(*m[0], *m[1], *m[2]); g.cells) faint_n++, say(a, b, c, g, true);
        }
        if (looked % 18000 == 0) logf("vk: flicker log: %d black and %d faint ones in %llu frames so far", black_n, faint_n, (unsigned long long)looked);
        looked++;
    }
    const Counts now = counts_now();
    Counts did{now.draws - total.draws, now.skipped - total.skipped, now.dispatches - total.dispatches, now.passes - total.passes,
               now.mesh - total.mesh, now.not_ready - total.not_ready, now.dummies - total.dummies};
    total = now;
    if (recorded >= looked - 2 + kSlots) return;   // (the oldest is still to be looked at: this present is left out)
    Slot& s = slots[recorded % kSlots];
    copy_small(cmd, src, 0, 0, w, h, small, small_ready, s.buffer);
    s.value = value, s.frame = frame, s.did = did;
    recorded++;
}
}  // namespace mkwvk
