#pragma once
// (Longshot Trinity v1.4.4) RX_VK_UNITS_TEST: how much of the GPU works, timed as the renderer starts. Included once, in vk_main.cpp (where
// the commands are Vulkan's own, not the recorder's: vk_work.h).
//
// Whether a PS5 Pro's 60 compute units all take part cannot be read off the driver's source: it describes one GPU for both consoles, a base PS5's with 36, and sends the
// masks that say which units may take pixels and vertices as 0, which the hardware is said to ignore. So it is measured. The same arithmetic, and nothing else, is done for
// every pixel of a 2560 x 1440 image, by a compute shader and by a pixel shader (shaders/units.comp and .frag), three times each, and the quickest counts. A unit does 64
// multiply-adds a clock, so the time says how many were at it. Some 30 ms of the start.
//
// (v1.4.5) A Pro's answer: compute shaders had all 60, pixel shaders the worth of 30. So pixels are timed in waves of 32 too, as the game's own shaders run, and both kinds
// are looked at from within: which engine, array, unit and SIMD each wave ran on, and how many waves there were at once (shaders/units_where.*; gl_CoreIDARM is the console's
// own number for it, ps5/mesa-patches/0007). And where pixels have less than compute shaders do, what may be the reason is changed and the time taken again: the register that
// says how the screen is dealt out to the arrays (PA_SC_TILE_STEERING_OVERRIDE), which the driver leaves as it finds it, and the units' masks. Such state goes behind each
// submission's own preamble (radv_ps5_set_state_words). The console's own value of the register, from its library's table of defaults, is tried at once. Others that a chip of
// this family might want are guesses, tried only when asked for (RX_VK_UNITS_TRY=1, or trinity_run.py's question), since a wrong one might stop the GPU. A picture is drawn and checked with each. The one
// that is right and at least a tenth quicker stays for the run. What was begun is written down first (longshot_gpu_state.txt, in the shader cache folder): one that the game
// did not come back from is never tried again, and the best of the guesses is taken up again at the next start.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif
#include "shaders/clear_vert_spv.h"
#include "shaders/units_check_comp_spv.h"
#include "shaders/units_comp_spv.h"
#include "shaders/units_frag_spv.h"
#include "shaders/units_plane_frag_spv.h"
#include "shaders/units_plane_vert_spv.h"
#include "shaders/units_where_comp_spv.h"
#include "shaders/units_where_frag_spv.h"

namespace mkwvk { namespace gpu_units {
constexpr uint32_t kWide = 2560, kHigh = 1440, kTurns = 208, kAddsATurn = 32, kTimes = 3;
constexpr double kAdds = (double)kWide * kHigh * kTurns * kAddsATurn;
/// The compute units' worth of a pass of ns, at that many GHz
constexpr double units(double ns, double ghz) { return ns > 0 ? kAdds / ns / (64 * ghz) : 0; }
/// The ways the work is done; the first three are timed against each other
enum Way : int { kCompute, kPixels32, kPixels64, kWhereCompute, kWherePixels, kPicture, kCheck, kWays };
/// What the log says of the three (ns)
inline int say(char* out, size_t cap, const double* ns) {
    return std::snprintf(out, cap, "vk: the GPU's own speed, timed (RX_VK_UNITS_TEST): the same work takes compute shaders %.2f ms, pixel shaders %.2f ms (in waves of 64: %.2f ms): "
                                   "%.1f, %.1f and %.1f compute units' worth at 2.17 GHz (a PS5 Pro has 60, a base PS5 36)",
                         ns[kCompute] / 1e6, ns[kPixels32] / 1e6, ns[kPixels64] / 1e6, units(ns[kCompute], 2.17), units(ns[kPixels32], 2.17), units(ns[kPixels64], 2.17));
}

/// Which units ran the waves (shaders/units_where.glsl): by the console's own number, its bits from the eighth on: SIMD 0-1, WGP 2-5, array 8, engine 10-11
struct Seen { uint32_t waves, ticks, bad, other, unit[4096]; };
/// ... for the log, a line for all of them and one for each array that took part. ns: the pass; tick: the clock's
template <class F> void say_where(const Seen& s, const char* what, double ns, double tick, F&& line) {
    char text[640];
    uint32_t simds = 0, wgps = 0;
    for (uint32_t w = 0; w < 1024; w++) {
        uint32_t here = 0;
        for (uint32_t k = 0; k < 4; k++) here += s.unit[w * 4 + k] != 0;
        simds += here, wgps += here != 0;
    }
    std::snprintf(text, sizeof text, "vk: the GPU's units: %s ran on %u SIMDs of %u double units (a PS5 Pro has 120 of 30), %.0f waves at once", what, simds, wgps, ns > 0 ? s.ticks * tick / ns : 0);
    line(text);
    for (uint32_t a = 0; a < 8; a++) {
        int at = std::snprintf(text, sizeof text, "vk: the GPU's units: %s, engine %u array %u:", what, a >> 1, a & 1);
        bool any = false;
        for (uint32_t w = 0; w < 16; w++) {
            const uint32_t* const u = s.unit + ((a >> 1) << 10 | (a & 1) << 8 | w << 2);
            if (!(u[0] | u[1] | u[2] | u[3]) || at > (int)sizeof text - 64) continue;
            at += std::snprintf(text + at, sizeof text - at, " %s%u: %u %u %u %u", any ? "| " : "", w, u[0], u[1], u[2], u[3]), any = true;
        }
        if (any) line(text);
    }
}

/// What may set the other half to work. steering: PA_SC_TILE_STEERING_OVERRIDE (how many scan converters, 1 << bits 12-13; render backends to each, bits 16-17; packers to
/// each, bit 20), 0: left as it is; masks: every unit named in every mask
struct Trial { const char* name; uint32_t steering; bool masks; };
constexpr Trial kGuesses[] = {
    {"packers", 0x122000, false},          // (four converters, one an array, with four backends and two packers each: the family's first, Navi 10)
    {"one-packer", 0x022000, false},
    {"eight-backends", 0x132000, false},   // (as a Pro may have them)
    {"two-backends", 0x112000, false},
    {"eight-converters", 0x123000, false},
    {"eight-by-two", 0x113000, false},
    {"masks", 0, true},
    {"packers-masks", 0x122000, true},
};
constexpr uint32_t kMostWords = 32;
/// The packets that set it, behind a submission's preamble
inline uint32_t words_of(const Trial& t, uint32_t* w) {
    uint32_t n = 0;
    const auto set = [&](uint32_t op, uint32_t base, uint32_t reg, uint32_t value) { w[n++] = 3u << 30 | 1u << 16 | op << 8, w[n++] = (reg - base) / 4, w[n++] = value; };
    if (t.steering) set(0x69, 0x28000, 0x2835C, t.steering);   // (SET_CONTEXT_REG)
    if (t.masks) {                                             // (SET_SH_REG: the pixel stage's two, the vertex and the hull stage's; the others' are in each shader's own registers)
        set(0x76, 0xB000, 0xB01C, 0x003FFFFF), set(0x76, 0xB000, 0xB004, 0x0000FFFF);
        set(0x76, 0xB000, 0xB118, 0x003FFFFF), set(0x76, 0xB000, 0xB104, 0x0000FFFF);
        set(0x76, 0xB000, 0xB41C, 0xFFFF003F), set(0x76, 0xB000, 0xB404, 0x0000FFFF);
    }
    return n;
}

/// What was tried before, a line for each step: "began NAME" before a trial, "ended NAME NS BAD" after it, "use NAME" for the best of the guesses; "run NAME" where the game goes
/// on with one, "well NAME" when it still ran half a minute later
struct Notes {
    std::string text;
    bool has(const std::string& line) const {
        for (size_t at = 0; (at = text.find(line, at)) != std::string::npos; at++)
            if ((!at || text[at - 1] == '\n') && (at + line.size() == text.size() || text[at + line.size()] == '\n' || text[at + line.size()] == ' ')) return true;
        return false;
    }
    /// The game did not come back from it, or ended soon with it three times in a row
    bool fatal(const char* name) const {
        if (has(std::string("began ") + name) && !has(std::string("ended ") + name)) return true;
        const std::string run = std::string("run ") + name + "\n", well = std::string("well ") + name + "\n";
        const size_t last = text.rfind(well);
        int runs = 0;
        for (size_t at = last == std::string::npos ? 0 : last; (at = text.find(run, at)) != std::string::npos; at++) runs += !at || text[at - 1] == '\n';
        return runs >= 3;
    }
    /// A line more in the file: on the disk before what may end the game
    static bool add(const std::string& path, const std::string& line) {
        FILE* const f = std::fopen(path.c_str(), "ab");
        if (!f) return false;
        const bool ok = std::fwrite((line + "\n").data(), 1, line.size() + 1, f) == line.size() + 1 && !std::fflush(f);
#ifndef _WIN32
        fsync(fileno(f));
#endif
        return !std::fclose(f) && ok;
    }
    bool tried(const char* name) const { return has(std::string("began ") + name); }
    /// The best of the guesses so far (the last line that says so)
    bool chosen(const char* name) const {
        size_t at = text.rfind("\nuse ");
        at = at != std::string::npos ? at + 5 : text.compare(0, 4, "use ") ? std::string::npos : 4;
        return at != std::string::npos && text.compare(at, text.find('\n', at) - at, name) == 0 && !fatal(name);
    }
};
/// Whether a trial is worth staying with: right, and pixels at least a tenth quicker than they were
constexpr bool better(double was, double is, uint32_t bad) { return !bad && is > 0 && is < was / 1.1; }

#ifndef GPU_UNITS_TEST
#ifdef __PROSPERO__
extern "C" __attribute__((weak)) bool radv_ps5_set_state_words(const uint32_t* words, uint32_t count);   // (ps5/mesa-patches/0007)
extern "C" __attribute__((weak)) uint32_t radv_ps5_set_cu_en(VkPhysicalDevice physicalDevice, uint32_t mask);
extern "C" void* sceAgcGetRegisterDefaults(void);
extern "C" int32_t sceKernelQueryMemoryProtection(void* address, void** start, void** end, uint32_t* protection);
#endif

/// The passes' objects, on the renderer's queue before anything else is
struct Rig {
    struct Image { VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; } to, picture, depth;   // (what is drawn to and written; the picture that is checked, and its depth)
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    Seen* seen = nullptr;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipes[kWays] = {};
    VkQueryPool times = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    static constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    static constexpr uint32_t kQueries = 2 * 3 * kTimes;

    static bool memory_for(const VkMemoryRequirements& need, VkMemoryPropertyFlags want, VkDeviceMemory* out) {
        VkPhysicalDeviceMemoryProperties kinds;
        vkGetPhysicalDeviceMemoryProperties(dev.physical, &kinds);
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mi.allocationSize = need.size;
        while (mi.memoryTypeIndex < kinds.memoryTypeCount && !((need.memoryTypeBits >> mi.memoryTypeIndex & 1) && (kinds.memoryTypes[mi.memoryTypeIndex].propertyFlags & want) == want)) mi.memoryTypeIndex++;
        return mi.memoryTypeIndex != kinds.memoryTypeCount && vkAllocateMemory(dev.device, &mi, nullptr, out) == VK_SUCCESS;
    }
    static bool image_of(Image& i, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect) {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D, ii.format = format, ii.extent = {kWide, kHigh, 1}, ii.mipLevels = ii.arrayLayers = 1, ii.samples = VK_SAMPLE_COUNT_1_BIT, ii.usage = usage;
        if (vkCreateImage(dev.device, &ii, nullptr, &i.image) != VK_SUCCESS) return false;
        VkMemoryRequirements need;
        vkGetImageMemoryRequirements(dev.device, i.image, &need);
        if (!memory_for(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &i.memory) || vkBindImageMemory(dev.device, i.image, i.memory, 0) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = i.image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = format, vi.subresourceRange = {aspect, 0, 1, 0, 1};
        return vkCreateImageView(dev.device, &vi, nullptr, &i.view) == VK_SUCCESS;
    }
    /// The passes' pipelines. salt: another number makes them anew, whatever the driver kept of the ones before (the masks go into a shader's registers as it is made)
    bool pipelines(uint32_t salt) {
        struct Module {
            VkShaderModule m = VK_NULL_HANDLE;
            Module(const uint32_t* words, size_t bytes, uint32_t salt) {
                std::vector<uint32_t> own(words, words + bytes / 4);
                own[2] = salt ? salt : own[2];   // (the word that names the compiler)
                VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                sm.codeSize = bytes, sm.pCode = own.data();
                if (vkCreateShaderModule(dev.device, &sm, nullptr, &m) != VK_SUCCESS) m = VK_NULL_HANDLE;
            }
            ~Module() { if (m) vkDestroyShaderModule(dev.device, m, nullptr); }
        };
#define UNITS_MODULE(name) Module(name, sizeof name, salt)
        const Module full = UNITS_MODULE(CLEAR_VERT_SPV), plane = UNITS_MODULE(UNITS_PLANE_VERT_SPV), work = UNITS_MODULE(UNITS_FRAG_SPV), where = UNITS_MODULE(UNITS_WHERE_FRAG_SPV);
        const Module place = UNITS_MODULE(UNITS_PLANE_FRAG_SPV), comp = UNITS_MODULE(UNITS_COMP_SPV), where_comp = UNITS_MODULE(UNITS_WHERE_COMP_SPV), check = UNITS_MODULE(UNITS_CHECK_COMP_SPV);
#undef UNITS_MODULE
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfo lanes[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO}};
        lanes[0].requiredSubgroupSize = 32, lanes[1].requiredSubgroupSize = 64;
        const auto stage = [&](const Module& m, VkShaderStageFlagBits of, int size) {
            VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            st.stage = of, st.module = m.m, st.pName = "main";
            if (size && (dev.sg32_stages & of)) st.pNext = &lanes[size / 64];
            return st;
        };
        const auto compute = [&](Way w, const Module& m) {
            VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.stage = stage(m, VK_SHADER_STAGE_COMPUTE_BIT, 0), ci.layout = layout;
            return m.m && vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipes[w]) == VK_SUCCESS;
        };
        const auto pixels = [&](Way w, const Module& vertex, const Module& m, int size) {
            const VkPipelineShaderStageCreateInfo st[2] = {stage(vertex, VK_SHADER_STAGE_VERTEX_BIT, 0), stage(m, VK_SHADER_STAGE_FRAGMENT_BIT, size)};
            VkPipelineVertexInputStateCreateInfo in{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            const VkViewport port{0, 0, (float)kWide, (float)kHigh, 0, 1};
            const VkRect2D area{{0, 0}, {kWide, kHigh}};
            VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vp.viewportCount = vp.scissorCount = 1, vp.pViewports = &port, vp.pScissors = &area;
            VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            ds.depthTestEnable = ds.depthWriteEnable = w == kPicture, ds.depthCompareOp = VK_COMPARE_OP_LESS;
            const VkPipelineColorBlendAttachmentState cb{VK_FALSE, {}, {}, {}, {}, {}, {}, 0xf};
            VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            bs.attachmentCount = 1, bs.pAttachments = &cb;
            const VkFormat color = VK_FORMAT_R8G8B8A8_UNORM;
            VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &color, ri.depthAttachmentFormat = w == kPicture ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_UNDEFINED;
            VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            gi.pNext = &ri, gi.stageCount = 2, gi.pStages = st, gi.pVertexInputState = &in, gi.pInputAssemblyState = &ia, gi.pViewportState = &vp, gi.pRasterizationState = &rs;
            gi.pMultisampleState = &ms, gi.pDepthStencilState = &ds, gi.pColorBlendState = &bs, gi.layout = layout;
            return vertex.m && m.m && vkCreateGraphicsPipelines(dev.device, VK_NULL_HANDLE, 1, &gi, nullptr, &pipes[w]) == VK_SUCCESS;
        };
        for (VkPipeline& p : pipes) if (p) vkDestroyPipeline(dev.device, p, nullptr), p = VK_NULL_HANDLE;
        return compute(kCompute, comp) && compute(kWhereCompute, where_comp) && compute(kCheck, check) && pixels(kPixels32, full, work, 32) && pixels(kPixels64, full, work, 64) &&
               pixels(kWherePixels, full, where, 32) && pixels(kPicture, plane, place, 32);
    }
    /// All of it. false: something was not to be had
    bool make() {
        const VkImageUsageFlags color = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (!image_of(to, VK_FORMAT_R8G8B8A8_UNORM, color | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_ASPECT_COLOR_BIT) || !image_of(picture, VK_FORMAT_R8G8B8A8_UNORM, color | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT) ||
            !image_of(depth, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT)) return false;
        VkBufferCreateInfo bu{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bu.size = sizeof(Seen), bu.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (vkCreateBuffer(dev.device, &bu, nullptr, &buffer) != VK_SUCCESS) return false;
        VkMemoryRequirements need;
        vkGetBufferMemoryRequirements(dev.device, buffer, &need);
        if (!memory_for(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &memory) || vkBindBufferMemory(dev.device, buffer, memory, 0) != VK_SUCCESS ||
            vkMapMemory(dev.device, memory, 0, VK_WHOLE_SIZE, 0, (void**)&seen) != VK_SUCCESS) return false;
        const VkDescriptorSetLayoutBinding binds[3] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, kStages, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kStages, nullptr}, {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, kStages, nullptr}};
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        si.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, si.bindingCount = 3, si.pBindings = binds;
        if (vkCreateDescriptorSetLayout(dev.device, &si, nullptr, &set) != VK_SUCCESS) return false;
        const VkPushConstantRange range{kStages, 0, 16};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = li.pushConstantRangeCount = 1, li.pSetLayouts = &set, li.pPushConstantRanges = &range;
        if (vkCreatePipelineLayout(dev.device, &li, nullptr, &layout) != VK_SUCCESS || !pipelines(0)) return false;
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = kQueries;
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = dev.queue_family;
        if (vkCreateQueryPool(dev.device, &qi, nullptr, &times) != VK_SUCCESS || vkCreateCommandPool(dev.device, &pi, nullptr, &pool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        bi.commandPool = pool, bi.commandBufferCount = 1;
        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        return vkAllocateCommandBuffers(dev.device, &bi, &cmd) == VK_SUCCESS && vkCreateFence(dev.device, &fi, nullptr, &fence) == VK_SUCCESS;
    }
    ~Rig() {
        if (fence) vkDestroyFence(dev.device, fence, nullptr);
        if (pool) vkDestroyCommandPool(dev.device, pool, nullptr);
        if (times) vkDestroyQueryPool(dev.device, times, nullptr);
        for (VkPipeline p : pipes) if (p) vkDestroyPipeline(dev.device, p, nullptr);
        if (layout) vkDestroyPipelineLayout(dev.device, layout, nullptr);
        if (set) vkDestroyDescriptorSetLayout(dev.device, set, nullptr);
        if (buffer) vkDestroyBuffer(dev.device, buffer, nullptr);
        if (memory) vkFreeMemory(dev.device, memory, nullptr);
        for (const Image& i : {to, picture, depth}) {
            if (i.view) vkDestroyImageView(dev.device, i.view, nullptr);
            if (i.image) vkDestroyImage(dev.device, i.image, nullptr);
            if (i.memory) vkFreeMemory(dev.device, i.memory, nullptr);
        }
    }

    /// Everything before it over, everything after it not begun; the images from nothing where `fresh`
    void barrier(bool fresh) {
        VkImageMemoryBarrier2 b[3];
        const Image* const all[3] = {&to, &picture, &depth};
        for (int i = 0; i < 3; i++) {
            b[i] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b[i].srcStageMask = b[i].dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, b[i].srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
            b[i].dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, b[i].oldLayout = fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL, b[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, b[i].image = all[i]->image;
            b[i].subresourceRange = {(VkImageAspectFlags)(i == 2 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
        }
        VkMemoryBarrier2 m{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        m.srcStageMask = m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.memoryBarrierCount = 1, di.pMemoryBarriers = &m, di.imageMemoryBarrierCount = 3, di.pImageMemoryBarriers = b;
        vkCmdPipelineBarrier2(cmd, &di);
    }
    void pass(Way w) {
        const bool compute = w == kCompute || w == kWhereCompute || w == kCheck;
        const VkPipelineBindPoint at = compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
        vkCmdBindPipeline(cmd, at, pipes[w]);
        const VkDescriptorImageInfo storage{VK_NULL_HANDLE, to.view, VK_IMAGE_LAYOUT_GENERAL}, sampled{VK_NULL_HANDLE, picture.view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorBufferInfo words{buffer, 0, sizeof(Seen)};
        VkWriteDescriptorSet write[3];
        for (uint32_t i = 0; i < 3; i++) {
            write[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write[i].dstBinding = i, write[i].descriptorCount = 1, write[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            write[i].pImageInfo = i == 0 ? &storage : i == 2 ? &sampled : nullptr, write[i].pBufferInfo = i == 1 ? &words : nullptr;
        }
        vkCmdPushDescriptorSetKHR(cmd, at, layout, 0, 3, write);
        const struct { float a, b; uint32_t turns, what; } push{0.999f, 0.001f, kTurns, 0};
        vkCmdPushConstants(cmd, layout, kStages, 0, sizeof push, &push);
        if (compute) {
            vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);
            return;
        }
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = w == kPicture ? picture.view : to.view, color.imageLayout = VK_IMAGE_LAYOUT_GENERAL, color.loadOp = w == kPicture ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE, color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        z.imageView = depth.view, z.imageLayout = VK_IMAGE_LAYOUT_GENERAL, z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, z.storeOp = VK_ATTACHMENT_STORE_OP_STORE, z.clearValue.depthStencil.depth = 1;
        VkRenderingInfo r{VK_STRUCTURE_TYPE_RENDERING_INFO};
        r.renderArea = {{0, 0}, {kWide, kHigh}}, r.layerCount = 1, r.colorAttachmentCount = 1, r.pColorAttachments = &color, r.pDepthAttachment = w == kPicture ? &z : nullptr;
        vkCmdBeginRendering(cmd, &r);
        vkCmdDraw(cmd, 3, w == kPicture ? 16 : 1, 0, 0);
        vkCmdEndRendering(cmd);
    }
    /// The ways one after another, each by itself, `turns` times over: the quickest of each, in ns. false: refused, or not back in two seconds
    bool time(const Way* ways, int n, int turns, double* ns) {
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkResetCommandPool(dev.device, pool, 0) != VK_SUCCESS || vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) return false;
        vkCmdResetQueryPool(cmd, times, 0, kQueries);
        barrier(true);
        for (int t = 0, q = 0; t < turns; t++)
            for (int i = 0; i < n; i++, q += 2) {
                vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, q);
                pass(ways[i]);
                barrier(false);
                vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, q + 1);
            }
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return false;
        VkCommandBufferSubmitInfo cs{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cs.commandBuffer = cmd;
        VkSubmitInfo2 sub{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        sub.commandBufferInfoCount = 1, sub.pCommandBufferInfos = &cs;
        if (vkResetFences(dev.device, 1, &fence) != VK_SUCCESS || vkQueueSubmit2(dev.queue, 1, &sub, fence) != VK_SUCCESS) return false;
        if (vkWaitForFences(dev.device, 1, &fence, VK_TRUE, 2'000'000'000ull) != VK_SUCCESS) {
            vkQueueWaitIdle(dev.queue);   // (what it uses goes next)
            return false;
        }
        uint64_t at[kQueries] = {};
        if (vkGetQueryPoolResults(dev.device, times, 0, 2 * n * turns, sizeof at, at, 8, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return false;
        for (int i = 0; i < n; i++) {
            ns[i] = 0;
            for (int t = 0; t < turns; t++)
                if (const uint64_t from = at[2 * (t * n + i)], till = at[2 * (t * n + i) + 1]; till > from)
                    if (const double is = (double)(till - from) * dev.props.limits.timestampPeriod; ns[i] == 0 || is < ns[i]) ns[i] = is;
        }
        return true;
    }
    bool one(Way w, double* ns) { return std::memset(seen, 0, sizeof *seen), time(&w, 1, 1, ns); }
    /// A picture of planes that go through each other, drawn and looked at: how many of its pixels are wrong. false: not to be had
    bool right(uint32_t* bad) {
        const Way both[2] = {kPicture, kCheck};
        double ns[2];
        std::memset(seen, 0, sizeof *seen);
        return time(both, 2, 1, ns) && (*bad = seen->bad, true);
    }
};

/// The trials, where pixels have less of the GPU than compute shaders do
struct Trials {
    Rig& rig;
    Notes notes;
    std::string path = cache_path("longshot_gpu_state.txt");
    double was, best;               // (the pixels' time before; and with the one that stands)
    const Trial* stands = nullptr;
    uint32_t salt = 0;
    bool masked = false;
    Trials(Rig& r, double pixels) : rig(r), was(pixels), best(pixels) {
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            char part[1024];
            for (size_t n; (n = std::fread(part, 1, sizeof part, f)) != 0;) notes.text.append(part, n);
            std::fclose(f);
        }
    }
    bool note(const std::string& line) { return notes.text += line + "\n", Notes::add(path, line); }
    /// The state from here on. null: as the driver has it
    bool set(const Trial* t) {
#ifdef __PROSPERO__
        if (!radv_ps5_set_state_words || !radv_ps5_set_cu_en) return false;
        uint32_t w[kMostWords];
        const bool masks = t && t->masks;
        radv_ps5_set_state_words(w, t ? words_of(*t, w) : 0);
        if (masks != masked) {
            static uint32_t before = 0;
            if (masks) before = radv_ps5_set_cu_en(dev.physical, ~0u);
            else radv_ps5_set_cu_en(dev.physical, before);
            masked = masks;
            return rig.pipelines(++salt);
        }
        return true;
#else
        return !t;
#endif
    }
    void attempt(const Trial& t, const char* why, bool guess) {
        if (notes.fatal(t.name)) return logf("vk: the GPU's units: \"%s\" is left alone: the game did not come back from it (%s)", t.name, path.c_str());
        if (!notes.tried(t.name) && !note(std::string("began ") + t.name)) return logf("vk: the GPU's units: %s cannot be written: no trials", path.c_str());
        const Way pixels = kPixels32;
        double ns = 0;
        uint32_t bad = ~0u;
        const bool ran = set(&t) && rig.time(&pixels, 1, kTimes, &ns) && rig.right(&bad);
        char line[160];
        std::snprintf(line, sizeof line, "ended %s %.0f %u", t.name, ns, bad);
        if (!notes.has(std::string("ended ") + t.name)) note(line);
        logf("vk: the GPU's units: with \"%s\" (%s; steering %#x%s) pixel shaders take %.2f ms (%.2f before), %.1f units' worth; %u of the picture's pixels wrong%s", t.name, why, t.steering, t.masks ? ", every unit named in the masks" : "",
             ns / 1e6, was / 1e6, units(ns, 2.17), bad, ran ? "" : " (it could not be run)");
        if (ran && better(was, ns, bad) && ns < best) {
            stands = &t, best = ns;
            if (guess && !notes.chosen(t.name)) note(std::string("use ") + t.name);   // (now, not at the end: the next one might stop the game)
        }
        set(stands);
    }
};
#ifdef __PROSPERO__
/// The console's own defaults of the GPU's registers (its library's tables), for the log; returns the one that deals the screen out, 0: not in it.
/// Laid out as PS5_Vulkan's probes found it: pointers to three tables, the context's, the shaders' and the user's, each an array of pointers to its groups of registers, which lie
/// one after another; how many there are is not known for sure, so they are read as far as the memory is mapped and they look like registers
inline uint32_t defaults() {
    struct Reg { uint16_t at, pad; uint32_t value; };
    const auto end_of = [](const void* p) -> uintptr_t {   // (where the readable memory it lies in ends; 0: none)
        void *start = nullptr, *end = nullptr;
        uint32_t prot = 0;
        return p && !((uintptr_t)p & 3) && !sceKernelQueryMemoryProtection((void*)p, &start, &end, &prot) && (prot & 1) ? (uintptr_t)end : 0;
    };
    const uint8_t* const d = (const uint8_t*)sceAgcGetRegisterDefaults();
    if (end_of(d) < (uintptr_t)d + 0x40) return logf("vk: the GPU's units: the console names no defaults of its registers"), 0;
    const Reg* first[3] = {};
    for (int k = 0; k < 3; k++) {
        const Reg* const* groups;
        std::memcpy(&groups, d + 8 * k, 8);
        if (end_of(groups) >= (uintptr_t)groups + 8) first[k] = groups[0];
    }
    static const char* const names[3] = {"context", "shaders", "user"};
    uint32_t steering = 0;
    bool there = false;
    for (int k = 0; k < 3; k++) {
        const uintptr_t end = end_of(first[k]);
        char line[480];
        int n = 0, count = 0;
        const auto send = [&] { if (n) logf("vk: the console's own register defaults, %s:%s", names[k], line), n = 0; };
        for (const Reg* r = first[k]; (uintptr_t)(r + 1) <= end && count < 700 && !r->pad && r->at < 0x1000; r++, count++) {
            if (count && (r == first[0] || r == first[1] || r == first[2])) break;   // (another table's)
            if (!k && r->at == (0x2835C - 0x28000) / 4) steering = r->value, there = true;
            n += std::snprintf(line + n, sizeof line - n, " %x=%x", r->at, r->value);
            if (n > (int)sizeof line - 24) send();
        }
        send();
    }
    uint32_t count;
    std::memcpy(&count, d + 0x20, 4);
    logf("vk: the GPU's units: the console's own way to deal the screen out: %s%#x (%u defaults)", there ? "" : "not named, ", steering, count);
    return steering;
}
#endif

/// As the renderer starts, its device made and nothing submitted yet
inline void at_start() {
#ifdef __PROSPERO__
    constexpr int normal = 1;
#else
    constexpr int normal = 0;
#endif
    if (!env_on_or("RX_VK_UNITS_TEST", normal) || !dev.push_descriptor) return;
    Rig rig;
    const Way timed[3] = {kCompute, kPixels32, kPixels64};
    double ns[3];
    if (!rig.make() || !rig.time(timed, 3, kTimes, ns) || !(ns[kCompute] > 0 && ns[kPixels32] > 0)) return logf("vk: the GPU's own speed could not be timed (RX_VK_UNITS_TEST)");
    char line[512];
    say(line, sizeof line, ns);
    logf("%s", line);
    const auto where = [&](Way w, const char* what) {
        double took = 0;
        if (rig.one(w, &took)) say_where(*rig.seen, what, took, dev.props.limits.timestampPeriod, [](const char* text) { logf("%s", text); });
    };
    where(kWhereCompute, "compute shaders"), where(kWherePixels, "pixel shaders");
    uint32_t bad = ~0u;
    if (!rig.right(&bad) || bad) logf("vk: the GPU's units: %u pixels of the picture that is drawn to be checked are wrong as it is: nothing is tried", bad);
#ifdef __PROSPERO__
    static Trial own{"own", defaults(), false};
    if (bad) return;
    if (ns[kPixels32] < ns[kCompute] * 1.25) return logf("vk: the GPU's units: pixel shaders have what compute shaders have: nothing to try");
    Trials trials(rig, ns[kPixels32]);
    if (own.steering) trials.attempt(own, "the console's own value", false);
    // (asked for by the switch, or once by a file that ps5/tools/trinity_run.py puts there: gone before anything is tried)
    const std::string note = cache_path("longshot_gpu_try.txt");
    bool guess = env_on_or("RX_VK_UNITS_TRY", 0);
    if (FILE* f = std::fopen(note.c_str(), "rb")) std::fclose(f), guess |= !std::remove(note.c_str());
    for (const Trial& t : kGuesses)
        if (trials.notes.chosen(t.name)) { trials.attempt(t, "the best one of an earlier trial", true); break; }
    if (guess)
        for (const Trial& t : kGuesses)
            if (!trials.notes.tried(t.name)) trials.attempt(t, "a guess", true);
    if (!trials.stands) return logf("vk: the GPU's units: pixel shaders have less of the GPU than compute shaders do, and nothing tried so far changes it%s", guess ? "" : " (RX_VK_UNITS_TRY=1 tries more: only with the console in reach)");
    logf("vk: the GPU's units: \"%s\" stays for this run: pixel shaders %.2f ms, %.2f before", trials.stands->name, trials.best / 1e6, trials.was / 1e6);
    where(kWherePixels, "pixel shaders");
    trials.note(std::string("run ") + trials.stands->name);
    std::thread([path = trials.path, name = std::string(trials.stands->name)] {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        Notes::add(path, "well " + name);
    }).detach();
#endif
}
#endif
} }   // namespace mkwvk::gpu_units
