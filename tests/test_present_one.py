"""The picture to an HDR10 screen in one step (fg_scale.comp's FG_SCALE_HDR with hdr_expand.glsl, vk_framegen.cpp framegen_present_hdr) against the three it replaces.

- hdr_expand.glsl is hdr_encode.comp's own words: its functions text for text, its Expanded path statement for statement;
- end_times.h, compiled as it is: a span's place in the ring is read before it is taken again; the trial takes each way as often as the other, in pairs of presents, and makes its
  pictures and its one line outside of that; the comparison counts by the largest channel's difference;
- with a Vulkan device (lavapipe does): both ways run over the same picture, noise, edges, ramps and a crop, scaled up as 1440p on a 4K screen, scaled down as 1440p over Remote Play, and at
  its own size, at three sharpnesses and two contrasts. With the picture between the steps kept in floats instead of 8 bits the three steps and the one are the same to 1 of 1,023 steps;
  as they are, the one step differs by what those 8 bits rounded off and no more;
- in the renderer: the one step only for an SDR picture expanded (never the game's own HDR, bars, the colour vision correction, menu sides, the split view or a CRT filter), the screen's
  image back in the layout the rest of the present expects, and a swapchain that is refused with the shader's writes asked for again without.
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{vulkan_headers}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/vk"
SHADERS = VK / "shaders"

PLAN = r"""
#include <cstdio>
#include <cstdlib>
#define VKAPI
struct Dev { void* device = nullptr; struct { struct { float timestampPeriod = 1; } limits; } props; } dev;
typedef void* VkQueryPool; typedef void* VkCommandBuffer;
#define VK_NULL_HANDLE nullptr
enum { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, VK_QUERY_TYPE_TIMESTAMP, VK_SUCCESS = 0, VK_QUERY_RESULT_64_BIT = 1, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT = 1 };
struct VkQueryPoolCreateInfo { int sType; int queryType = 0; unsigned queryCount = 0; };
static unsigned long long stamps[128]; static bool ready[128]; static unsigned long long now_at = 0; static int read_early = 0;
static int vkCreateQueryPool(void*, VkQueryPoolCreateInfo*, void*, VkQueryPool* p) { *p = stamps; return 0; }
static void vkCmdResetQueryPool(void*, VkQueryPool, unsigned first, unsigned n) { for (unsigned i = first; i < first + n; i++) ready[i] = false; }
static void vkCmdWriteTimestamp2(void*, int, VkQueryPool, unsigned i) { stamps[i] = now_at, ready[i] = true; }
static int vkGetQueryPoolResults(void*, VkQueryPool, unsigned first, unsigned n, size_t, void* out, unsigned, int) {
    for (unsigned i = 0; i < n; i++) { if (!ready[first + i]) return read_early++, 1; ((unsigned long long*)out)[i] = stamps[first + i]; }
    return 0;
}
static bool env_on_or(const char*, int) { return true; }
#include "end_times.h"
using namespace mkwvk::end_times;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
    Clock c;
    std::array<Sum, 2> s;
    for (int i = 0; i < 1000; i++) {   // (spans of 1 ms the one way, 3 ms the other; every tenth is begun and never ended, the last one too: its place was read)
        c.begin(&c), now_at += i & 1 ? 3000000 : 1000000;
        if (i % 10 != 9) c.end(&c, i & 1);
        now_at += 500;
    }
    CHECK(!c.take(2000, s) && c.take(500, s) && read_early == 0);
    CHECK(s[0].spans + s[1].spans == 900 - 63 && std::abs(s[0].mean() - 1.0) < 1e-9 && std::abs(s[1].mean() - 3.0) < 1e-9);
    CHECK(!c.take(1, s));
    Plan p;
    unsigned ways[2] = {}, kinds[2][2] = {}, starts = 0, said = 0, pictures = 0, due = 0;
    double drift[2] = {};
    for (; p.n < 60000; p.n++) {
        if (p.timed()) ways[p.one()]++, kinds[p.one()][p.n & 1]++, drift[p.one()] += p.n;
        else CHECK(p.one());
        starts += p.starts(), said += p.said(), due += p.picture_due();
        if (p.starts()) CHECK(p.n + Plan::kRing <= Plan::kFrom);
        if (p.picture()) { pictures++; CHECK(!p.timed() && pictures == due + 1); }
        if (p.said()) CHECK(!p.timed() && ways[0] == Plan::kTimed / 2);
    }
    CHECK(ways[0] == ways[1] && kinds[0][0] == kinds[1][0] && kinds[0][1] == kinds[1][1] && drift[0] == drift[1]);
    CHECK(starts == 1 && said == 1 && pictures == 2 && due == 2);
    const uint32_t a[5] = {0, 5u | 6u << 10 | 7u << 20, 100, 100u << 10, 0xc0000000u}, b[5] = {0, 5u | 7u << 10 | 5u << 20, 105, 120u << 10, 0};
    const Apart d = compare(a, b, 5);
    CHECK(d.same == 2 && d.close == 1 && d.some == 1 && d.far == 1 && d.largest == 20);
    std::printf("PASS: the end of a frame's clocks, the trial's turns and the comparison\n");
}
"""

RUN = r"""
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#define OK(x) do { const VkResult r_ = (x); if (r_ != VK_SUCCESS) { std::printf("FAIL: %s: %d\n", #x, r_); std::exit(1); } } while (0)
static VkInstance inst; static VkPhysicalDevice phys; static VkDevice dev; static VkQueue queue; static VkCommandPool pool;
static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties p; vkGetPhysicalDeviceMemoryProperties(phys, &p);
    for (uint32_t i = 0; i < p.memoryTypeCount; i++) if (bits >> i & 1 && (p.memoryTypes[i].propertyFlags & want) == want) return i;
    std::printf("FAIL: no memory\n"); std::exit(1);
}
struct Image { VkImage image; VkImageView view; uint32_t w, h; };
static Image image(uint32_t w, uint32_t h, VkFormat f) {
    Image i{}; i.w = w, i.h = h;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = f, ci.extent = {w, h, 1}, ci.mipLevels = ci.arrayLayers = 1, ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    OK(vkCreateImage(dev, &ci, nullptr, &i.image));
    VkMemoryRequirements r; vkGetImageMemoryRequirements(dev, i.image, &r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memory_type(r.memoryTypeBits, 0)};
    VkDeviceMemory m; OK(vkAllocateMemory(dev, &ai, nullptr, &m)); OK(vkBindImageMemory(dev, i.image, m, 0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = i.image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = f, vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    OK(vkCreateImageView(dev, &vi, nullptr, &i.view));
    return i;
}
static VkBuffer buffer(VkDeviceSize n, void** at) {
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; ci.size = n, ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer b; OK(vkCreateBuffer(dev, &ci, nullptr, &b));
    VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, b, &r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memory_type(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkDeviceMemory m; OK(vkAllocateMemory(dev, &ai, nullptr, &m)); OK(vkBindBufferMemory(dev, b, m, 0)); OK(vkMapMemory(dev, m, 0, n, 0, at));
    return b;
}
struct Pipe { VkPipeline pipe; VkPipelineLayout layout; VkDescriptorSetLayout set; uint32_t n; };
static VkSampler linear_;
static Pipe pipe(const std::string& file, uint32_t n, uint32_t push) {
    std::ifstream in(file, std::ios::binary | std::ios::ate); std::vector<uint32_t> w((size_t)in.tellg() / 4); in.seekg(0), in.read((char*)w.data(), (long)w.size() * 4);
    Pipe p{}; p.n = n;
    VkDescriptorSetLayoutBinding b[3]{}; for (uint32_t i = 0; i < 3; i++) b[i] = {i, i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; si.bindingCount = n, si.pBindings = b; OK(vkCreateDescriptorSetLayout(dev, &si, nullptr, &p.set));
    VkPushConstantRange r{VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; li.setLayoutCount = 1, li.pSetLayouts = &p.set, li.pushConstantRangeCount = 1, li.pPushConstantRanges = &r;
    OK(vkCreatePipelineLayout(dev, &li, nullptr, &p.layout));
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; mi.codeSize = w.size() * 4, mi.pCode = w.data(); VkShaderModule m; OK(vkCreateShaderModule(dev, &mi, nullptr, &m));
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT, ci.stage.module = m, ci.stage.pName = "main", ci.layout = p.layout;
    OK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p.pipe));
    return p;
}
static void barrier(VkCommandBuffer c, VkImage i = VK_NULL_HANDLE) {
    VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT, b.newLayout = VK_IMAGE_LAYOUT_GENERAL, b.image = i, b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &m, 0, nullptr, i ? 1 : 0, &b);
}
static void run(VkCommandBuffer c, VkDescriptorPool dp, const Pipe& p, const Image& in, const Image& out, const void* push, uint32_t bytes) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dp, 1, &p.set}; VkDescriptorSet s; OK(vkAllocateDescriptorSets(dev, &ai, &s));
    VkDescriptorImageInfo ii[3] = {{linear_, in.view, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, out.view, VK_IMAGE_LAYOUT_GENERAL}, {linear_, in.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet w[3]{}; for (uint32_t i = 0; i < p.n; i++) w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s, i, 0, 1, i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[i], nullptr, nullptr};
    vkUpdateDescriptorSets(dev, p.n, w, 0, nullptr);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipe); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &s, 0, nullptr);
    vkCmdPushConstants(c, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, bytes, push); vkCmdDispatch(c, (out.w + 7) / 8, (out.h + 7) / 8, 1); barrier(c);
}
int main(int, char** v) {
    const std::string dir = v[1];
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_2; VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ii.pApplicationInfo = &app;
    uint32_t n = 1;
    if (vkCreateInstance(&ii, nullptr, &inst) != VK_SUCCESS || vkEnumeratePhysicalDevices(inst, &n, &phys) < 0 || !n) return std::printf("SKIP: no Vulkan device\n"), 0;
    const float one = 1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueCount = 1, qi.pQueuePriorities = &one;
    VkPhysicalDeviceFeatures ft{}; ft.shaderStorageImageExtendedFormats = 1;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi, di.pEnabledFeatures = &ft; OK(vkCreateDevice(phys, &di, nullptr, &dev));
    vkGetDeviceQueue(dev, 0, 0, &queue); VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; OK(vkCreateCommandPool(dev, &pi, nullptr, &pool));
    VkSamplerCreateInfo sa{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sa.addressModeU = sa.addressModeV = sa.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, sa.maxLod = 0.25f, sa.magFilter = sa.minFilter = VK_FILTER_LINEAR; OK(vkCreateSampler(dev, &sa, nullptr, &linear_));
    const Pipe scale = pipe(dir + "/scale.spv", 3, 36), whole = pipe(dir + "/scale_f.spv", 3, 36), hdr = pipe(dir + "/hdr.spv", 2, 48), both = pipe(dir + "/both.spv", 3, 56);
    const uint32_t sw = 320, sh = 184;
    std::vector<uint32_t> px(sw * sh);
    uint32_t x = 1234567; const auto next = [&] { x ^= x << 13, x ^= x >> 17, x ^= x << 5; return x; };
    for (uint32_t j = 0; j < sh; j++) for (uint32_t i = 0; i < sw; i++) {
        uint32_t c[3];
        if (i < 80) for (auto& k : c) k = next() & 255;                                     // (noise)
        else if (i < 160) c[0] = c[1] = c[2] = (i / 7 + j / 5) & 1 ? 235 : 12;               // (edges)
        else if (i < 240) c[0] = (i - 160) * 3, c[1] = j, c[2] = (i - 160 + j) / 2;          // (ramps)
        else c[0] = c[1] = c[2] = (next() & 7) + (j > 90 ? 248 : 0);                         // (the darkest and the lightest)
        px[j * sw + i] = c[0] | c[1] << 8 | c[2] << 16 | 0xff000000u;
    }
    void *up, *down[3]; const VkBuffer ub = buffer(sw * sh * 4, &up); std::memcpy(up, px.data(), px.size() * 4);
    const uint32_t big = 512 * 512 * 4; VkBuffer db[3]; for (int k = 0; k < 3; k++) db[k] = buffer(big, &down[k]);
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2000}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000}}; VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dpi.maxSets = 1000, dpi.poolSizeCount = 2, dpi.pPoolSizes = ps;
    VkDescriptorPool dp; OK(vkCreateDescriptorPool(dev, &dpi, nullptr, &dp));
    const Image src = image(sw, sh, VK_FORMAT_R8G8B8A8_UNORM);
    int runs = 0; uint32_t worst_float = 0, worst_now = 0, worst_bound = 0; uint64_t same = 0, all = 0;
    // (the picture drawn into 320x180 of a target padded to 184, as the game's 1080 of 1088 is; to 3/2 of its size, to 3/4 of it, and as large)
    const uint32_t sizes[3][2] = {{480, 270}, {240, 135}, {320, 180}};
    for (const auto& [w, h] : sizes) for (const float sharp : {0.0f, 0.7f, 1.0f}) for (const float contrast : {1.0f, 1.3f}) for (const int mode : {3, 0}) {
        const Image mid = image(w, h, VK_FORMAT_R8G8B8A8_UNORM), midf = image(w, h, VK_FORMAT_R32G32B32A32_SFLOAT);
        Image out[3]; for (auto& o : out) o = image(w, h, VK_FORMAT_A2B10G10R10_UNORM_PACK32);
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer c; OK(vkAllocateCommandBuffers(dev, &ca, &c));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; OK(vkBeginCommandBuffer(c, &bi));
        for (const VkImage i : {mid.image, midf.image, out[0].image, out[1].image, out[2].image}) barrier(c, i);
        barrier(c, src.image);
        const VkBufferImageCopy uc{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {sw, sh, 1}}; vkCmdCopyBufferToImage(c, ub, src.image, VK_IMAGE_LAYOUT_GENERAL, 1, &uc); barrier(c);
        const struct { int mode; float sharp, x0, x1; int side; int crop[4]; float white, peak, knee, contrast, deband; } pc{mode, sharp, 0, 1, 0, {0, 0, 320, 180}, 200, 1000, 0.6f, contrast, 0};
        const struct { float uv[4]; float white, peak, knee, mode, contrast, exposure, colour_vision, pad; } hc{{0, 0, 1, 1}, 200, 1000, 0.6f, 0, contrast, 1, 0, 0};
        run(c, dp, scale, src, mid, &pc, 36), run(c, dp, hdr, mid, out[0], &hc, 48);
        run(c, dp, whole, src, midf, &pc, 36), run(c, dp, hdr, midf, out[1], &hc, 48);
        run(c, dp, both, src, out[2], &pc, 56);
        for (int k = 0; k < 3; k++) { const VkBufferImageCopy d{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}}; vkCmdCopyImageToBuffer(c, out[k].image, VK_IMAGE_LAYOUT_GENERAL, db[k], 1, &d); }
        barrier(c); OK(vkEndCommandBuffer(c));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1, si.pCommandBuffers = &c; OK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); OK(vkQueueWaitIdle(queue));
        const auto most = [&](int a, int b) {
            uint32_t m = 0;
            for (uint32_t i = 0; i < w * h; i++) for (int s = 0; s < 30; s += 10) { const int p = ((uint32_t*)down[a])[i] >> s & 1023, q = ((uint32_t*)down[b])[i] >> s & 1023; m = std::max(m, (uint32_t)std::abs(p - q)); }
            return m;
        };
        for (uint32_t i = 0; i < w * h; i++) all++, same += ((uint32_t*)down[0])[i] == ((uint32_t*)down[2])[i];
        const uint32_t f = most(1, 2), now = most(0, 2), bound = most(0, 1);
        if (f > 1 || now > bound + 1) { std::printf("FAIL: %ux%u sharp %.1f contrast %.1f mode %d: %u steps from the float way (at most 1), %u from the three steps (their 8 bits: %u)\n", w, h, sharp, contrast, mode, f, now, bound); return 1; }
        worst_float = std::max(worst_float, f), worst_now = std::max(worst_now, now), worst_bound = std::max(worst_bound, bound), runs++;
    }
    {   // the bands: a sky towards the sun in 8 bits, against the same sky in floats; and a grain of a few steps, a text's edges and a ramp beside it, which stay as they are
        const Image sky = image(sw, sh, VK_FORMAT_R8G8B8A8_UNORM), whole_sky = image(sw, sh, VK_FORMAT_R32G32B32A32_SFLOAT);
        void *u8, *uf; const VkBuffer b8 = buffer(sw * sh * 4, &u8), bf = buffer(sw * sh * 16, &uf);
        for (uint32_t j = 0; j < sh; j++) for (uint32_t i = 0; i < sw; i++) {
            const float dx = (float)i - 60, dy = (float)j - 90, r = std::sqrt(dx * dx + dy * dy) / 200;
            float v[3] = {0.985f - 0.030f * r, 0.965f - 0.036f * r, 0.90f - 0.030f * r};   // (bands of some 25 texels)
            if (i >= 224) for (float& k : v) k = i < 256 ? (120 + (float)(next() % 9)) / 255 : i < 288 ? ((i / 3 + j / 4) & 1 ? 0.92f : 0.1f) : (float)(j * 255 / sh) / 255;
            for (int k = 0; k < 4; k++) ((float*)uf)[(j * sw + i) * 4 + k] = k < 3 ? v[k] : 1.0f, ((uint8_t*)u8)[(j * sw + i) * 4 + k] = k < 3 ? (uint8_t)(v[k] * 255 + 0.5f) : 255;
        }
        Image out[3]; for (auto& o : out) o = image(480, 270, VK_FORMAT_A2B10G10R10_UNORM_PACK32);
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer c; OK(vkAllocateCommandBuffers(dev, &ca, &c));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; OK(vkBeginCommandBuffer(c, &bi));
        for (const VkImage i : {sky.image, whole_sky.image, out[0].image, out[1].image, out[2].image}) barrier(c, i);
        const VkBufferImageCopy uc{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {sw, sh, 1}};
        vkCmdCopyBufferToImage(c, b8, sky.image, VK_IMAGE_LAYOUT_GENERAL, 1, &uc), vkCmdCopyBufferToImage(c, bf, whole_sky.image, VK_IMAGE_LAYOUT_GENERAL, 1, &uc); barrier(c);
        for (int k = 0; k < 3; k++) {   // (in floats, as it was, debanded)
            const struct { int mode; float sharp, x0, x1; int side; int crop[4]; float white, peak, knee, contrast, deband; } pc{3, 0.7f, 0, 1, 0, {0, 0, 320, 180}, 200, 1000, 0.6f, 1, k == 2 ? 1.0f : 0.0f};
            run(c, dp, both, k ? sky : whole_sky, out[k], &pc, 56);
            const VkBufferImageCopy d{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {480, 270, 1}}; vkCmdCopyImageToBuffer(c, out[k].image, VK_IMAGE_LAYOUT_GENERAL, db[k], 1, &d);
        }
        barrier(c); OK(vkEndCommandBuffer(c));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1, si.pCommandBuffers = &c; OK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE)); OK(vkQueueWaitIdle(queue));
        const auto at = [&](int k, int i, int j) { return (int)(((uint32_t*)down[k])[j * 480 + i] >> 10 & 1023); };
        double edge[2] = {}; int blocks = 0;   // (a band is its edge: how much more two neighbouring squares of 6 x 6 differ than the smooth sky's do, squared: one step in one place shows, the same slowly does not)
        const auto mean = [&](int k, int i, int j) { double m = 0; for (int y = 0; y < 6; y++) for (int q = 0; q < 6; q++) m += at(k, i + q, j + y) / 36.0; return m; };
        for (int j = 30; j + 6 < 240; j += 6) for (int i = 30; i + 12 < 300; i += 6, blocks++)
            for (int k = 1; k < 3; k++) { const double d = (mean(k, i + 6, j) - mean(k, i, j)) - (mean(0, i + 6, j) - mean(0, i, j)); edge[k - 1] += d * d; }
        int changed = 0;
        for (int j = 0; j < 270; j++) for (int i = 340; i < 432; i++) changed += ((uint32_t*)down[1])[j * 480 + i] != ((uint32_t*)down[2])[j * 480 + i];
        std::printf("the bands' edges: %.2f of 1,023 steps before, %.2f after; %d of %d texels with detail changed\n", std::sqrt(edge[0] / blocks), std::sqrt(edge[1] / blocks), changed, 270 * 92);
        if (edge[1] > 0.25 * edge[0] || changed > 270 * 92 / 100) { std::printf("FAIL: the bands\n"); std::exit(1); }
    }
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(phys, &p);
    std::printf("PASS: %d pictures on %s: one step is the three with nothing rounded in between (at most %u of 1,023 steps apart); from the three as they were at most %u, their own 8 bits at most %u; %.0f %% of the texels the same\n",
                runs, p.deviceName, worst_float, worst_now, worst_bound, 100.0 * (double)same / (double)all);
}
"""


def tidy(text):
    return " ".join(re.sub(r"//[^\n]*", "", text).split())


def sources():
    encode, expand = (SHADERS / "hdr_encode.comp").read_text(encoding="utf-8"), (SHADERS / "hdr_expand.glsl").read_text(encoding="utf-8")
    for name in ("vec3 srgb_to_linear(vec3 c)", "vec3 pq(vec3 nits)", "float shoulder(float x, float m, float p)", "float grade(float y)"):
        assert tidy(block(encode, name)).replace("y * pc.exposure / 0.18", "y / 0.18") == tidy(block(expand, name)), name
    for const in re.findall(r"^const [^\n]*", encode[:encode.index("vec3 srgb_to_linear")], re.M):
        assert const in expand, const
    # (mode 0's statements, in their order, with exposure 1 and no colour vision correction taken as said)
    was = tidy(block(encode, "void main()"))
    was = was[was.index("const vec3 lin = "):]
    was = was.replace("} else { nits = pq_decode(c); }", "").replace(" || pc.exposure != 1.0", "").replace("(pc.contrast != 1.0)", "pc.contrast != 1.0").replace("pc.mode < 0.5 && ", "")
    was = re.sub(r"if \(cv_enabled.*?;", "", was)
    now = tidy(block(expand, "vec3 hdr_expanded(vec3 c)"))
    now = now[now.index("const vec3 lin = "):].replace("vec3 nits = max", "nits = max")
    was, now = (re.sub(r"\b(light|y)\b", "y", " ".join(t.split())) for t in (was, now))
    was = was.replace("imageStore(dst, at, vec4(pq(max(nits, vec3(0.0))), 1.0));", "return pq(max(nits, vec3(0.0)));")
    assert was == now, "\n%s\n%s" % (was, now)
    scale = (SHADERS / "fg_scale.comp").read_text(encoding="utf-8")
    assert "imageStore(dst, g, vec4(SHOWN(c), 1.0));\n}" in scale and "#define SHOWN(c) hdr_expanded(c)" in scale
    fg, replay, main = ((VK / n).read_text(encoding="utf-8") for n in ("vk_framegen.cpp", "vk_replay.cpp", "vk_main.cpp"))
    one = block(fg, "bool framegen_present_hdr(")
    for refused in ("split", "wide_now.load(std::memory_order_relaxed).side", "crt_policy::enabled(opts.crt_filter, false)", "!present_one_wanted()"):
        assert refused in one[:one.index("return false;")], refused
    present = block(replay, "void present_image_with_trial(VkImage src, uint32_t sw, uint32_t sh, const int crop[4], VkImageView view,\n                              bool source_srgb, bool allow_scale, OutputTrialSource trial, VkFormat framegen_format) {")
    asked = present[present.index("const bool one = ending.one("):present.index("bool direct = false;")]
    for needed in ("dev.hdr", "dev.swap_storage", "allow_scale", "!native_pq", "!has_bars", "!colour_vision::enabled(colour)", "dev.swap_views[index]"):
        assert needed in asked, needed
    there = present.index("VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);")
    back = present.index("VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);")
    assert there < present.index("direct = framegen_present_hdr(") < back < present.index("const VkImage scaled = !direct && ") < present.index("menu_record(f.cmd, index")
    assert "if (storage) {\n            storage_refused = true;" in main and "const bool storage = present_one_wanted() && !storage_refused && dev.hdr" in main
    print("PASS: hdr_expand.glsl is hdr_encode.comp's Expanded, and the present takes the one step only where it is the same")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    ap.add_argument("--headers", default="")
    ap.add_argument("--glslang", default="glslangValidator")
    a = ap.parse_args()
    sources()
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        def build(name, text, *flags):
            (d / f"{name}.cpp").write_text(text, encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", str(d / f"{name}.cpp"), "-o", str(d / name), *flags], check=True)
            return str(d / name)
        subprocess.run([build("plan", PLAN, f"-I{VK}")], check=True)
        def shader(out, comp, *defines, change=None):
            text = (SHADERS / comp).read_text(encoding="utf-8")
            (d / comp).write_text(change(text) if change else text, encoding="utf-8")
            subprocess.run([a.glslang, "-V", "--target-env", "vulkan1.2", *defines, f"-I{SHADERS}", "-o", str(d / out), str(d / comp)], check=True, capture_output=True)
        try:
            shader("scale.spv", "fg_scale.comp")
            shader("scale_f.spv", "fg_scale.comp", change=lambda t: t.replace("layout(binding = 1, rgba8)", "layout(binding = 1, rgba32f)"))
            shader("both.spv", "fg_scale.comp", "-DFG_SCALE_HDR")
            shader("hdr.spv", "hdr_encode.comp")
            exe = build("run", RUN, *([f"-I{a.headers}"] if a.headers else []), "-lvulkan")
        except (FileNotFoundError, subprocess.CalledProcessError) as e:
            return print("SKIP: both ways were not run: no glslangValidator or no Vulkan loader here (%s)" % type(e).__name__)
        r = subprocess.run([exe, str(d)], capture_output=True, text=True, timeout=600)
        print(r.stdout[-1500:], end="")
        if r.returncode:
            raise SystemExit(r.stderr[-1500:] or "FAIL: both ways")


if __name__ == "__main__":
    main()
