#pragma once
// (Longshot Trinity v1.4.4 to v1.4.6) RX_VK_UNITS_TEST: how much of the GPU works, timed as the renderer starts. Included once, in vk_main.cpp (where the commands are Vulkan's own, not
// the recorder's: vk_work.h).
//
// Whether a PS5 Pro's 60 compute units all take part cannot be read off the driver's source: it describes one GPU for both consoles, a base PS5's with 36, and sends the masks that
// say which units may take pixels and vertices as 0, which the hardware is said to ignore. So it is measured: the same arithmetic, and nothing else, for every pixel of a 2560 x 1440
// image, by a compute shader and by a pixel shader. A unit does 64 multiply-adds a clock, so the time says how many were at it.
//
// A Pro's answers so far: compute shaders have all 60 (v1.4.4), pixel shaders the worth of 32. They run on all 60 too, on every SIMD alike and with as many waves at once (v1.4.5), and none of
// eight ways to deal the screen out changes a thing. So the units are not idle; something keeps each from doing more than half of what it does for compute shaders. What was not the
// same in the two: compute shaders ran in waves of 64, where a SIMD needs an instruction every second clock, pixels in waves of 32, where it needs one at every clock. So now both kinds
// are timed in both, with instructions of eight bytes and of four (an instruction not there in time would show in the first alone), and each wave says how many of its lanes were at
// work and how many clocks it took by the GPU's own count (shaders/units_where.glsl). Some 50 ms of the start.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include "../../host/test_build.h"
#include "shaders/clear_vert_spv.h"
#include "shaders/units_where_comp_spv.h"
#include "shaders/units_where_frag_spv.h"

namespace mkwvk { namespace gpu_units {
constexpr uint32_t kWide = 2560, kHigh = 1440, kTurns = 104, kAddsATurn = 32, kTimes = 3;
constexpr double kAdds = (double)kWide * kHigh * kTurns * kAddsATurn;
/// The compute units' worth of a pass of ns, at that many GHz
constexpr double units(double ns, double ghz) { return ns > 0 ? kAdds / ns / (64 * ghz) : 0; }
/// The ways the work is done: by which shader, in waves of how many lanes; each with long instructions and with short ones
enum Way : int { kCompute64, kCompute32, kPixels64, kPixels32, kWays };
constexpr const char* kNames[kWays] = {"compute shaders in waves of 64", "compute shaders in waves of 32", "pixel shaders in waves of 64", "pixel shaders in waves of 32"};
constexpr bool computes(int w) { return w < kPixels64; }
constexpr uint32_t lanes_of(int w) { return w & 1 ? 32 : 64; }

/// What the waves of a pass said (shaders/units_where.glsl): how many there were, their lanes at work, how long they took by the 100 MHz clock and by the GPU's own, and which
/// units ran them, by the console's own number (gl_CoreIDARM, ps5/mesa-patches/0007), its bits from the eighth on: SIMD 0-1, WGP 2-5, array 8, engine 10-11
struct Seen { uint32_t waves, lanes, ticks, clocks, unit[4096]; };   // (clocks: of 64 each)
/// ... for the log. ns: the pass; tick: the clock's
inline int say_way(char* out, size_t cap, const char* what, const Seen& s, double ns, double tick) {
    uint32_t simds = 0, wgps = 0;
    for (uint32_t w = 0; w < 1024; w++) {
        uint32_t here = 0;
        for (uint32_t k = 0; k < 4; k++) here += s.unit[w * 4 + k] != 0;
        simds += here, wgps += here != 0;
    }
    const double n = s.waves ? s.waves : 1, time = s.ticks * tick;
    char clock[64] = "its own clock says nothing";
    if (s.clocks && time > 0) std::snprintf(clock, sizeof clock, "%.2f GHz by its own clock", s.clocks * 64.0 / time);
    return std::snprintf(out, cap, "vk: the GPU's units: %s: %u waves of %.1f lanes at work, on %u SIMDs of %u double units (a PS5 Pro has 120 of 30), %.0f at once, %.1f us each; %s", what, s.waves,
                         s.lanes / n, simds, wgps, ns > 0 ? time / ns : 0, time / n / 1000, clock);
}
/// What the log says of the times (ns), with long instructions and with short ones
inline int say(char* out, size_t cap, const double (&ns)[2][kWays]) {
    int n = std::snprintf(out, cap, "vk: the GPU's own speed, timed (RX_VK_UNITS_TEST), in ms and compute units' worth at 2.17 GHz (a PS5 Pro has 60, a base PS5 36):");
    for (int w = 0; w < kWays && n < (int)cap; w++)
        n += std::snprintf(out + n, cap - (size_t)n, "%s %s %.2f (%.1f), with short instructions %.2f (%.1f)", w ? ";" : "", kNames[w], ns[0][w] / 1e6, units(ns[0][w], 2.17), ns[1][w] / 1e6,
                           units(ns[1][w], 2.17));
    return n;
}

#ifndef GPU_UNITS_TEST
/// The passes' objects, on the renderer's queue before anything else is
struct Rig {
    struct Image { VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; } to;   // (what is drawn to and written)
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
    bool pipelines() {
        VkShaderModule m[3] = {};
        const auto module_of = [&](int i, const uint32_t* words, size_t bytes) {
            VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            sm.codeSize = bytes, sm.pCode = words;
            return vkCreateShaderModule(dev.device, &sm, nullptr, &m[i]) == VK_SUCCESS;
        };
        bool ok = module_of(0, CLEAR_VERT_SPV, sizeof CLEAR_VERT_SPV) && module_of(1, UNITS_WHERE_COMP_SPV, sizeof UNITS_WHERE_COMP_SPV) && module_of(2, UNITS_WHERE_FRAG_SPV, sizeof UNITS_WHERE_FRAG_SPV);
        for (int w = 0; w < kWays && ok; w++) {
            VkPipelineShaderStageRequiredSubgroupSizeCreateInfo lanes{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO};
            lanes.requiredSubgroupSize = lanes_of(w);
            const auto stage = [&](int i, VkShaderStageFlagBits of) {
                VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
                st.stage = of, st.module = m[i], st.pName = "main";
                if (i) st.pNext = &lanes;
                return st;
            };
            if (computes(w)) {
                VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
                ci.stage = stage(1, VK_SHADER_STAGE_COMPUTE_BIT), ci.layout = layout;
                ok = vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipes[w]) == VK_SUCCESS;
                continue;
            }
            const VkPipelineShaderStageCreateInfo st[2] = {stage(0, VK_SHADER_STAGE_VERTEX_BIT), stage(2, VK_SHADER_STAGE_FRAGMENT_BIT)};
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
            const VkPipelineColorBlendAttachmentState cb{VK_FALSE, {}, {}, {}, {}, {}, {}, 0xf};
            VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            bs.attachmentCount = 1, bs.pAttachments = &cb;
            const VkFormat color = VK_FORMAT_R8G8B8A8_UNORM;
            VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &color;
            VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            gi.pNext = &ri, gi.stageCount = 2, gi.pStages = st, gi.pVertexInputState = &in, gi.pInputAssemblyState = &ia, gi.pViewportState = &vp, gi.pRasterizationState = &rs;
            gi.pMultisampleState = &ms, gi.pDepthStencilState = &ds, gi.pColorBlendState = &bs, gi.layout = layout;
            ok = vkCreateGraphicsPipelines(dev.device, VK_NULL_HANDLE, 1, &gi, nullptr, &pipes[w]) == VK_SUCCESS;
        }
        for (VkShaderModule x : m) if (x) vkDestroyShaderModule(dev.device, x, nullptr);
        return ok;
    }
    /// All of it. false: something was not to be had
    bool make() {
        if (!image_of(to, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) return false;
        VkBufferCreateInfo bu{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bu.size = sizeof(Seen), bu.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (vkCreateBuffer(dev.device, &bu, nullptr, &buffer) != VK_SUCCESS) return false;
        VkMemoryRequirements need;
        vkGetBufferMemoryRequirements(dev.device, buffer, &need);
        if (!memory_for(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &memory) || vkBindBufferMemory(dev.device, buffer, memory, 0) != VK_SUCCESS ||
            vkMapMemory(dev.device, memory, 0, VK_WHOLE_SIZE, 0, (void**)&seen) != VK_SUCCESS) return false;
        const VkDescriptorSetLayoutBinding binds[2] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, kStages, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kStages, nullptr}};
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        si.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, si.bindingCount = 2, si.pBindings = binds;
        if (vkCreateDescriptorSetLayout(dev.device, &si, nullptr, &set) != VK_SUCCESS) return false;
        const VkPushConstantRange range{kStages, 0, 16};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = li.pushConstantRangeCount = 1, li.pSetLayouts = &set, li.pPushConstantRanges = &range;
        if (vkCreatePipelineLayout(dev.device, &li, nullptr, &layout) != VK_SUCCESS || !pipelines()) return false;
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 2;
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
        if (to.view) vkDestroyImageView(dev.device, to.view, nullptr);
        if (to.image) vkDestroyImage(dev.device, to.image, nullptr);
        if (to.memory) vkFreeMemory(dev.device, to.memory, nullptr);
    }

    /// Everything before it over, everything after it not begun; the image from nothing where `fresh`
    void barrier(bool fresh) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, b.oldLayout = fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL, b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, b.image = to.image, b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkMemoryBarrier2 m{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        m.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_2_HOST_BIT;   // (the words are read here afterwards)
        m.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.memoryBarrierCount = di.imageMemoryBarrierCount = 1, di.pMemoryBarriers = &m, di.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &di);
    }
    void pass(int w, bool small) {
        const VkPipelineBindPoint at = computes(w) ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
        vkCmdBindPipeline(cmd, at, pipes[w]);
        const VkDescriptorImageInfo storage{VK_NULL_HANDLE, to.view, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorBufferInfo words{buffer, 0, sizeof(Seen)};
        VkWriteDescriptorSet write[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        write[0].descriptorCount = write[1].descriptorCount = write[1].dstBinding = 1;
        write[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, write[0].pImageInfo = &storage, write[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, write[1].pBufferInfo = &words;
        vkCmdPushDescriptorSetKHR(cmd, at, layout, 0, 2, write);
        const struct { float a, b; uint32_t turns, small; } push{0.999f, 0.001f, kTurns, small};
        vkCmdPushConstants(cmd, layout, kStages, 0, sizeof push, &push);
        if (computes(w)) return vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = to.view, color.imageLayout = VK_IMAGE_LAYOUT_GENERAL, color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo r{VK_STRUCTURE_TYPE_RENDERING_INFO};
        r.renderArea = {{0, 0}, {kWide, kHigh}}, r.layerCount = 1, r.colorAttachmentCount = 1, r.pColorAttachments = &color;
        vkCmdBeginRendering(cmd, &r);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }
    /// A way by itself, once: its time in ns, and what its waves said in `seen`. false: refused, or not back in two seconds
    bool time(int w, bool small, bool first, double* ns) {
        std::memset(seen, 0, sizeof *seen);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkResetCommandPool(dev.device, pool, 0) != VK_SUCCESS || vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) return false;
        vkCmdResetQueryPool(cmd, times, 0, 2);
        barrier(first);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, 0);
        pass(w, small);
        barrier(false);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, 1);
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
        uint64_t at[2] = {};
        if (vkGetQueryPoolResults(dev.device, times, 0, 2, sizeof at, at, 8, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS || at[1] <= at[0]) return false;
        return *ns = (double)(at[1] - at[0]) * dev.props.limits.timestampPeriod, true;
    }
};

/// As the renderer starts, its device made and nothing submitted yet
inline void at_start() {
#ifdef __PROSPERO__
    constexpr int normal = TRINITY_TEST_BUILD && TRINITY_TEST_UNITS;
#else
    constexpr int normal = 0;
#endif
    if (!env_on_or("RX_VK_UNITS_TEST", normal) || !dev.push_descriptor || (dev.sg32_stages & Rig::kStages) != Rig::kStages) return;
    Rig rig;
    bool ok = rig.make(), first = true;
    double ns[2][kWays] = {};
    char lines[2][kWays][320] = {};
    // (in turn, not three times over each: the GPU's clock may change as it warms up)
    for (uint32_t t = 0; t < kTimes && ok; t++)
        for (int small = 0; small < 2 && ok; small++)
            for (int w = 0; w < kWays && ok; w++) {
                double is = 0;
                ok = rig.time(w, small != 0, first, &is), first = false;
                if (!ok || (ns[small][w] > 0 && is >= ns[small][w])) continue;
                ns[small][w] = is;
                char what[96];
                std::snprintf(what, sizeof what, "%s, %s instructions", kNames[w], small ? "short" : "long");
                say_way(lines[small][w], sizeof lines[small][w], what, *rig.seen, is, dev.props.limits.timestampPeriod);
            }
    if (!ok) return logf("vk: the GPU's own speed could not be timed (RX_VK_UNITS_TEST)");
    char line[900];
    say(line, sizeof line, ns);
    logf("%s", line);
    for (const auto& k : lines) for (const auto& l : k) logf("%s", l);
}
#endif
} }   // namespace mkwvk::gpu_units
