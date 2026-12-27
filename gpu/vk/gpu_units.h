#pragma once
// (Longshot Trinity v1.4.4) RX_VK_UNITS_TEST: how much of the GPU works, timed once as the renderer starts. Included once, in vk_main.cpp (where
// the commands are Vulkan's own, not the recorder's: vk_work.h).
//
// Whether a PS5 Pro's 60 compute units all take part cannot be read off the driver's source: it describes one GPU for both consoles, a base PS5's with 36, and sends the
// masks that say which units may take pixels and vertices as 0, which the hardware is said to ignore. So it is measured. The same arithmetic, and nothing else, is done for
// every pixel of a 2560 x 1440 image, by a compute shader and by a pixel shader (shaders/units.comp and .frag), three times each, and the quickest counts. A unit does 64
// multiply-adds a clock, so the time says how many were at it. Some 20 ms of the start; nothing of it is kept.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include "shaders/clear_vert_spv.h"
#include "shaders/units_comp_spv.h"
#include "shaders/units_frag_spv.h"

namespace mkwvk { namespace gpu_units {
constexpr uint32_t kWide = 2560, kHigh = 1440, kTurns = 208, kAddsATurn = 32, kTimes = 3;
constexpr double kAdds = (double)kWide * kHigh * kTurns * kAddsATurn;
/// The compute units' worth of a pass of ns, at that many GHz
constexpr double units(double ns, double ghz) { return ns > 0 ? kAdds / ns / (64 * ghz) : 0; }
/// What the log says of the two (ns)
inline int say(char* out, size_t cap, double compute, double pixels) {
    return std::snprintf(out, cap, "vk: the GPU's own speed, timed (RX_VK_UNITS_TEST): compute shaders %.2f ms, pixel shaders %.2f ms for the same work: %.1f and %.1f compute units' worth at 2.17 GHz, "
                                   "%.1f and %.1f at 2.35 (a PS5 Pro has 60, a base PS5 36)", compute / 1e6, pixels / 1e6, units(compute, 2.17), units(pixels, 2.17), units(compute, 2.35), units(pixels, 2.35));
}
#ifndef GPU_UNITS_TEST
/// The whole of it on the renderer's queue, before anything else is. false: something was not to be had (nothing is left behind)
inline bool run(double out[2]) {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule modules[3] = {};
    VkPipeline pipes[2] = {};
    VkQueryPool times = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    const auto all = [&] {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D, ii.format = VK_FORMAT_R8G8B8A8_UNORM, ii.extent = {kWide, kHigh, 1}, ii.mipLevels = ii.arrayLayers = 1, ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (vkCreateImage(dev.device, &ii, nullptr, &image) != VK_SUCCESS) return false;
        VkMemoryRequirements need;
        vkGetImageMemoryRequirements(dev.device, image, &need);
        VkPhysicalDeviceMemoryProperties kinds;
        vkGetPhysicalDeviceMemoryProperties(dev.physical, &kinds);
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mi.allocationSize = need.size, mi.memoryTypeIndex = 0;
        while (mi.memoryTypeIndex < kinds.memoryTypeCount && !((need.memoryTypeBits >> mi.memoryTypeIndex & 1) && (kinds.memoryTypes[mi.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
            mi.memoryTypeIndex++;
        if (mi.memoryTypeIndex == kinds.memoryTypeCount || vkAllocateMemory(dev.device, &mi, nullptr, &memory) != VK_SUCCESS || vkBindImageMemory(dev.device, image, memory, 0) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = ii.format, vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(dev.device, &vi, nullptr, &view) != VK_SUCCESS) return false;
        const VkDescriptorSetLayoutBinding bind{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        si.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, si.bindingCount = 1, si.pBindings = &bind;
        if (vkCreateDescriptorSetLayout(dev.device, &si, nullptr, &set) != VK_SUCCESS) return false;
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 12};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = li.pushConstantRangeCount = 1, li.pSetLayouts = &set, li.pPushConstantRanges = &range;
        if (vkCreatePipelineLayout(dev.device, &li, nullptr, &layout) != VK_SUCCESS) return false;
        const struct { const uint32_t* words; size_t bytes; } code[3] = {{UNITS_COMP_SPV, sizeof UNITS_COMP_SPV}, {CLEAR_VERT_SPV, sizeof CLEAR_VERT_SPV}, {UNITS_FRAG_SPV, sizeof UNITS_FRAG_SPV}};
        for (int i = 0; i < 3; i++) {
            VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            sm.codeSize = code[i].bytes, sm.pCode = code[i].words;
            if (vkCreateShaderModule(dev.device, &sm, nullptr, &modules[i]) != VK_SUCCESS) return false;
        }
        const auto stage = [&](int i, VkShaderStageFlagBits of) {
            VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            st.stage = of, st.module = modules[i], st.pName = "main";
            return st;
        };
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = stage(0, VK_SHADER_STAGE_COMPUTE_BIT), ci.layout = layout;
        if (vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipes[0]) != VK_SUCCESS) return false;
        const VkPipelineShaderStageCreateInfo st[2] = {stage(1, VK_SHADER_STAGE_VERTEX_BIT), stage(2, VK_SHADER_STAGE_FRAGMENT_BIT)};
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
        const VkPipelineColorBlendAttachmentState cb{VK_FALSE, {}, {}, {}, {}, {}, {}, 0xf};
        VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        bs.attachmentCount = 1, bs.pAttachments = &cb;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &ii.format;
        VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gi.pNext = &ri, gi.stageCount = 2, gi.pStages = st, gi.pVertexInputState = &in, gi.pInputAssemblyState = &ia, gi.pViewportState = &vp, gi.pRasterizationState = &rs;
        gi.pMultisampleState = &ms, gi.pColorBlendState = &bs, gi.layout = layout;
        if (vkCreateGraphicsPipelines(dev.device, VK_NULL_HANDLE, 1, &gi, nullptr, &pipes[1]) != VK_SUCCESS) return false;
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 4 * kTimes;
        if (vkCreateQueryPool(dev.device, &qi, nullptr, &times) != VK_SUCCESS) return false;
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = dev.queue_family;
        if (vkCreateCommandPool(dev.device, &pi, nullptr, &pool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        bi.commandPool = pool, bi.commandBufferCount = 1;
        VkCommandBuffer cmd;
        if (vkAllocateCommandBuffers(dev.device, &bi, &cmd) != VK_SUCCESS) return false;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(dev.device, &fi, nullptr, &fence) != VK_SUCCESS) return false;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) return false;
        vkCmdResetQueryPool(cmd, times, 0, 4 * kTimes);
        const auto barrier = [&](VkImageLayout from) {   // (everything before it over, everything after it not begun)
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, b.oldLayout = from, b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, b.image = image, b.subresourceRange = vi.subresourceRange;
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.imageMemoryBarrierCount = 1, di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cmd, &di);
        };
        const struct { float a, b; uint32_t turns; } push{0.999f, 0.001f, kTurns};
        vkCmdPushConstants(cmd, layout, range.stageFlags, 0, sizeof push, &push);
        barrier(VK_IMAGE_LAYOUT_UNDEFINED);
        for (uint32_t t = 0; t < kTimes; t++)
            for (uint32_t which = 0; which < 2; which++) {
                vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, 4 * t + 2 * which);
                if (!which) {
                    const VkDescriptorImageInfo at{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
                    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                    w.descriptorCount = 1, w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, w.pImageInfo = &at;
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[0]);
                    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &w);
                    vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);
                } else {
                    VkRenderingAttachmentInfo to{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                    to.imageView = view, to.imageLayout = VK_IMAGE_LAYOUT_GENERAL, to.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, to.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    VkRenderingInfo r{VK_STRUCTURE_TYPE_RENDERING_INFO};
                    r.renderArea = area, r.layerCount = 1, r.colorAttachmentCount = 1, r.pColorAttachments = &to;
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[1]);
                    vkCmdBeginRendering(cmd, &r);
                    vkCmdDraw(cmd, 3, 1, 0, 0);
                    vkCmdEndRendering(cmd);
                }
                barrier(VK_IMAGE_LAYOUT_GENERAL);
                vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times, 4 * t + 2 * which + 1);
            }
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return false;
        VkCommandBufferSubmitInfo cs{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cs.commandBuffer = cmd;
        VkSubmitInfo2 sub{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        sub.commandBufferInfoCount = 1, sub.pCommandBufferInfos = &cs;
        if (vkQueueSubmit2(dev.queue, 1, &sub, fence) != VK_SUCCESS) return false;
        if (vkWaitForFences(dev.device, 1, &fence, VK_TRUE, 2'000'000'000ull) != VK_SUCCESS) {
            vkQueueWaitIdle(dev.queue);   // (what it uses goes next)
            return false;
        }
        uint64_t at[4 * kTimes] = {};
        if (vkGetQueryPoolResults(dev.device, times, 0, 4 * kTimes, sizeof at, at, 8, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return false;
        for (int which = 0; which < 2; which++) {
            out[which] = 0;
            for (uint32_t t = 0; t < kTimes; t++)
                if (const uint64_t from = at[4 * t + 2 * which], to = at[4 * t + 2 * which + 1]; to > from)
                    if (const double ns = (double)(to - from) * dev.props.limits.timestampPeriod; out[which] == 0 || ns < out[which]) out[which] = ns;
        }
        return out[0] > 0 && out[1] > 0;
    };
    const bool done = all();
    if (fence) vkDestroyFence(dev.device, fence, nullptr);
    if (pool) vkDestroyCommandPool(dev.device, pool, nullptr);
    if (times) vkDestroyQueryPool(dev.device, times, nullptr);
    for (VkPipeline p : pipes) if (p) vkDestroyPipeline(dev.device, p, nullptr);
    for (VkShaderModule m : modules) if (m) vkDestroyShaderModule(dev.device, m, nullptr);
    if (layout) vkDestroyPipelineLayout(dev.device, layout, nullptr);
    if (set) vkDestroyDescriptorSetLayout(dev.device, set, nullptr);
    if (view) vkDestroyImageView(dev.device, view, nullptr);
    if (image) vkDestroyImage(dev.device, image, nullptr);
    if (memory) vkFreeMemory(dev.device, memory, nullptr);
    return done;
}
/// As the renderer starts, its device made and nothing submitted yet
inline void at_start() {
#ifdef __PROSPERO__
    constexpr int normal = 1;
#else
    constexpr int normal = 0;
#endif
    if (!env_on_or("RX_VK_UNITS_TEST", normal) || !dev.push_descriptor) return;
    double ns[2];
    if (!run(ns)) return logf("vk: the GPU's own speed could not be timed (RX_VK_UNITS_TEST)");
    char line[512];
    say(line, sizeof line, ns[0], ns[1]);
    logf("%s", line);
}
#endif
} }   // namespace mkwvk::gpu_units
