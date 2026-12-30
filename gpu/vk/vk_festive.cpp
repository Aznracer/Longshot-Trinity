// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) The Christmas event (vk_festive.h). Longshot PC has it as a mod, drawn by its mods' world layer from a script that places every bulb and
// every snowflake each frame. Here the GPU does all of it: what stands in a map lies in one buffer from the start (festive_pack.h), the snow is
// made in the vertex shader, and the scene's camera is read where the game has it, so a frame costs the CPU a handful of calls.
//
// It is drawn into a layer of its own at twice the picture's size each way, in linear light with its own depth, hidden by the scene's depth in
// the fragment shader (shaders/festive.frag), and one dispatch puts the layer over the picture (festive.comp). The network never sees it:
// it would smear the snow, which has no motion of the game's.
//
// The pack is part of the title (ps5/build.py). Its textures and buffers are made when the event is first drawn, on a worker, and let go a few
// seconds after it is off.
#include "vk_festive.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <vector>

#include "festive_pack.h"
#include "shaders/festive_comp_spv.h"
#include "shaders/festive_frag_spv.h"
#include "shaders/festive_vert_spv.h"
#include "vk_builtin_spv.h"
#include "vk_draw.h"
#include "vk_gprof.h"
#include "vk_jobs.h"
#include "vk_menu.h"
#include "vk_temporal.h"
#include "vk_texture.h"
#include "vk_work.h"   // (after the others: its commands go through the recorder, as every other file's, and count for full_barrier)

#include "end_times.h"   // (after vk_work.h)

extern "C" __attribute__((weak)) const unsigned char trinity_christmas_pack[];
extern "C" __attribute__((weak)) const unsigned char trinity_christmas_pack_end[];

#ifdef __PROSPERO__
extern "C" void hos_ps5_notify(const char* text);   // (host/ps5/win32_ps5.c)
#endif

namespace mkwvk::festive {
std::atomic<bool> live{false};

namespace {
constexpr VkFormat kPicture = VK_FORMAT_B10G11R11_UFLOAT_PACK32, kLayer = VK_FORMAT_R8G8B8A8_SRGB, kDepth = VK_FORMAT_D32_SFLOAT;
constexpr uint32_t kMinCamera = 0x230;   // (a scene's block: the view, the view-projection, the projection, the target's size at 0x120)
constexpr int kKinds = 4;                // (shaders/festive.vert KIND)

struct Img {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    VkImageView view = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;
};
struct Buf {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
};

/// What the event draws with, made by a worker (make) and handed over whole
struct Made {
    Buf geometry, light, staging;
    Img textures, sprites;
    VkSampler repeat = VK_NULL_HANDLE, clamp = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE, over_set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE, over_layout = VK_NULL_HANDLE;
    VkPipeline pipe[kKinds]{}, over = VK_NULL_HANDLE;
    uint64_t textures_at = 0, sprites_at = 0;   // (in the staging buffer)
    double ms = 0;
};
enum class Step { None, Asked, Ready, Drawn, Failed };   // (Ready: its copies are to be recorded; Drawn: they were)

struct Scene {
    uint64_t camera = 0, frame = 0, gen = 0;
    Texture* depth = nullptr;
    uint32_t width = 0, height = 0;
};
struct Seen { VkImage image; uint32_t level; uint64_t gen; VkImageView view; };   // (a view of a texture of the game's)

struct State {
    // (the replay's alone)
    Scene scene;
    float eye[3] = {};
    bool seen = false;            // (eye is a scene's)
    uint32_t out_w = 0, out_h = 0;
    Img layer, depth;
    std::vector<Seen> views;      // (the picture's and the scene's depth's, of the last few images)
    std::chrono::steady_clock::time_point began{};
    uint64_t last = 0;            // (the frame it last drew)
    const char* why = nullptr;    // (why it did not, as last logged)
    int told_map = -2;
    std::atomic<int> step{(int)Step::None};
    Made made;
    struct Dead { uint64_t frame, value; std::function<void()> free; };
    std::vector<Dead> dead;
    std::mutex map_mu;
    char map[48] = {};
    Weather weather;
    double played = 0;            // (seconds of play with the event on: the storms' clock)
    float falls = 0;              // (how much falls now, on its way to the plan's)
    std::chrono::steady_clock::time_point then{};
    bool welcomed = false, hats = false;   // (said once)
    // what rides an actor, and where those are
    std::atomic<const char*> rides{nullptr};
    std::atomic<uint64_t> riders_told{0};   // (the last frame any actor was)
    std::mutex rider_mu;
    struct Rider { uint64_t actor = 0, frame = 0; uint32_t kind = 0; float pos[3], rot[9]; } rider[64];
};
State& st() {
    static State& s = *new State;   // (never destroyed, as the temporal chain's)
    return s;
}

const Pack& pack() {
    static const Pack p = [] {
        if (!trinity_christmas_pack || !trinity_christmas_pack_end) return Pack();
        const Pack q(trinity_christmas_pack, (size_t)(trinity_christmas_pack_end - trinity_christmas_pack));
        if (!q.ok()) logf("vk: Christmas event: its pack does not read: it is left out");
        return q;
    }();
    return p;
}

void later(std::function<void()> f) { st().dead.push_back({texture_frame_no(), vk_retirement_value(), std::move(f)}); }
void free_dead() {
    State& s = st();
    if (s.dead.empty()) return;
    const uint64_t now = texture_frame_no(), done = vk_timeline_completed();
    std::erase_if(s.dead, [&](State::Dead& d) { return now - d.frame > 4 && d.value && done >= d.value && (d.free(), true); });
}

bool not_drawn(const char* why) {
    State& s = st();
    if (s.why != why) logf("vk: Christmas event: not drawn: %s", why);
    return s.why = why, false;
}

bool make_image(Img& im, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, uint32_t levels, uint32_t layers, VkImageAspectFlags aspect, bool target) {
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D, ic.format = format, ic.extent = {w, h, 1}, ic.mipLevels = levels, ic.arrayLayers = layers;
    ic.samples = VK_SAMPLE_COUNT_1_BIT, ic.tiling = VK_IMAGE_TILING_OPTIMAL, ic.usage = usage;
    if (!create_image(ic, im.image, im.memory, target)) return im = {}, false;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image = im.image, vc.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, vc.format = format;
    vc.subresourceRange = {aspect, 0, levels, 0, layers};
    if (vkCreateImageView(dev.device, &vc, nullptr, &im.view) != VK_SUCCESS) return destroy_image(im.image, im.memory), im = {}, false;
    return im.width = w, im.height = h, true;
}
void drop(Img& im) {
    if (im.image) destroy_image_later(im.image, im.memory, im.view ? std::vector<VkImageView>{im.view} : std::vector<VkImageView>{});
    im = {};
}
void drop(Buf& b) {
    if (b.buffer) destroy_buffer(b.buffer, b.memory);
    b = {};
}
void destroy(Made& m) {   // (nothing of it in use any more)
    for (Buf* b : {&m.geometry, &m.light, &m.staging}) drop(*b);
    drop(m.textures), drop(m.sprites);
    for (VkPipeline p : m.pipe) if (p) vkDestroyPipeline(dev.device, p, nullptr);
    if (m.over) vkDestroyPipeline(dev.device, m.over, nullptr);
    for (VkPipelineLayout l : {m.layout, m.over_layout}) if (l) vkDestroyPipelineLayout(dev.device, l, nullptr);
    for (VkDescriptorSetLayout l : {m.set, m.over_set}) if (l) vkDestroyDescriptorSetLayout(dev.device, l, nullptr);
    for (VkSampler l : {m.repeat, m.clamp}) if (l) vkDestroySampler(dev.device, l, nullptr);
    m = {};
}

struct Push {
    float size[4], weather[4];
    uint32_t rooms[4];
};
static_assert(sizeof(Push) == 48);

bool make_layout(const VkDescriptorType* types, uint32_t n, VkShaderStageFlags stages, uint32_t push, VkDescriptorSetLayout& set, VkPipelineLayout& layout) {
    VkDescriptorSetLayoutBinding b[10]{};
    for (uint32_t i = 0; i < n; i++) b[i] = {i, types[i], 1, stages, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, li.bindingCount = n, li.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev.device, &li, nullptr, &set) != VK_SUCCESS) return set = VK_NULL_HANDLE, false;
    const VkPushConstantRange pr{stages, 0, push};
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1, pi.pSetLayouts = &set, pi.pushConstantRangeCount = 1, pi.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev.device, &pi, nullptr, &layout) != VK_SUCCESS) return layout = VK_NULL_HANDLE, false;
    return true;
}

VkShaderModule module_of(const uint32_t* code, size_t size) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = size, mi.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    return extern_guarded_shader_module(&mi, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

bool make_pipelines(Made& m) {
    const VkDescriptorType B = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, S = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, I = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    const VkDescriptorType shapes[10] = {B, B, B, B, B, B, B, S, S, S}, over[3] = {I, S, B};
    constexpr VkShaderStageFlags kBoth = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    if (!make_layout(shapes, 10, kBoth, sizeof(Push), m.set, m.layout) || !make_layout(over, 3, VK_SHADER_STAGE_COMPUTE_BIT, 8, m.over_set, m.over_layout)) return false;
    const VkShaderModule vert = module_of(BUILTIN_SPV_ARGS(FESTIVE_VERT_SPV)), frag = module_of(BUILTIN_SPV_ARGS(FESTIVE_FRAG_SPV)),
                         comp = module_of(BUILTIN_SPV_ARGS(FESTIVE_COMP_SPV));
    bool ok = vert && frag && comp;
    if (ok) {
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, comp, "main", nullptr};
        ci.layout = m.over_layout;
        ok = extern_guarded_compute(VK_NULL_HANDLE, &ci, &m.over) == VK_SUCCESS;
    }
    for (int32_t kind = 0; ok && kind < kKinds; kind++) {
        const VkSpecializationMapEntry entry{0, 0, sizeof kind};
        const VkSpecializationInfo spec{1, &entry, sizeof kind, &kind};
        const VkPipelineShaderStageCreateInfo stages[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", &spec},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", &spec}};
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL, rs.cullMode = VK_CULL_MODE_NONE, rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo dsi{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        dsi.depthTestEnable = VK_TRUE, dsi.depthWriteEnable = kind == 0, dsi.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;   // (nearer is more)
        VkPipelineColorBlendAttachmentState at{};
        at.blendEnable = VK_TRUE, at.colorWriteMask = 0xF;
        at.srcColorBlendFactor = at.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        at.dstColorBlendFactor = at.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1, cb.pAttachments = &at;
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2, ds.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &kLayer, ri.depthAttachmentFormat = kDepth;
        VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri};
        gi.stageCount = 2, gi.pStages = stages, gi.pVertexInputState = &vi, gi.pInputAssemblyState = &ia, gi.pViewportState = &vp;
        gi.pRasterizationState = &rs, gi.pMultisampleState = &ms, gi.pDepthStencilState = &dsi, gi.pColorBlendState = &cb, gi.pDynamicState = &ds;
        gi.layout = m.layout;
        ok = extern_guarded_graphics(VK_NULL_HANDLE, &gi, &m.pipe[kind]) == VK_SUCCESS;
    }
    for (VkShaderModule s : {vert, frag, comp}) if (s) vkDestroyShaderModule(dev.device, s, nullptr);
    return ok;
}

/// (a worker's) All of it, and the pack's bytes in the staging buffer
bool make(Made& m) {
    const auto t0 = std::chrono::steady_clock::now();
    const Pack& p = pack();
    m.textures_at = (p.geometry_bytes() + 255) & ~255ull;
    m.sprites_at = (m.textures_at + p.bytes(TEXTURES) + 255) & ~255ull;
    const uint64_t all = m.sprites_at + p.bytes(SPRITES);
    void* to = nullptr;
    if (!create_buffer(all, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, m.staging.buffer, m.staging.memory, &to, true) || !to ||
        !create_device_buffer(p.geometry_bytes(), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                              m.geometry.buffer, m.geometry.memory) ||
        !create_device_buffer(256, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, m.light.buffer, m.light.memory))
        return false;
    std::memcpy(to, p.data() + p.offset(VERTICES), p.geometry_bytes());
    std::memcpy((uint8_t*)to + m.textures_at, p.data() + p.offset(TEXTURES), p.bytes(TEXTURES));
    std::memcpy((uint8_t*)to + m.sprites_at, p.data() + p.offset(SPRITES), p.bytes(SPRITES));
    flush_mapped(m.staging.memory, all);
    constexpr VkImageUsageFlags kUse = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!make_image(m.textures, kTexels, kTexels, VK_FORMAT_BC7_SRGB_BLOCK, kUse, kTextureLevels, p.layers(), VK_IMAGE_ASPECT_COLOR_BIT, false) ||
        !make_image(m.sprites, kSpriteTexels, kSpriteTexels, VK_FORMAT_R8G8B8A8_SRGB, kUse, kSpriteLevels, kSprites, VK_IMAGE_ASPECT_COLOR_BIT, false))
        return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR, si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, si.maxLod = VK_LOD_CLAMP_NONE;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev.device, &si, nullptr, &m.clamp) != VK_SUCCESS) return m.clamp = VK_NULL_HANDLE, false;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if (dev.features.samplerAnisotropy) si.anisotropyEnable = VK_TRUE, si.maxAnisotropy = 8.0f;
    if (vkCreateSampler(dev.device, &si, nullptr, &m.repeat) != VK_SUCCESS) return m.repeat = VK_NULL_HANDLE, false;
    if (!make_pipelines(m)) return false;
    m.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

void image_barrier(VkCommandBuffer cmd, const Img& im, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from, b.newLayout = to, b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image, b.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1, di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &di);
}

/// The copies from the staging buffer, once; that buffer goes when the GPU is past them
void upload(VkCommandBuffer cmd, Made& m) {
    const Pack& p = pack();
    const VkBufferCopy bc{0, 0, p.geometry_bytes()};
    vkCmdCopyBuffer(cmd, m.staging.buffer, m.geometry.buffer, 1, &bc);
    vkCmdFillBuffer(cmd, m.light.buffer, 0, VK_WHOLE_SIZE, 0);
    const auto levels = [&](const Img& im, uint64_t at, uint32_t texels, uint32_t n, uint32_t layers, auto bytes) {
        image_barrier(cmd, im, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c[kTextureLevels]{};
        for (uint32_t l = 0; l < n; l++) {
            c[l].bufferOffset = at, at += bytes(l);
            c[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, layers};
            c[l].imageExtent = {texels >> l, texels >> l, 1};
        }
        vkCmdCopyBufferToImage(cmd, m.staging.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, c);
        image_barrier(cmd, im, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    };
    levels(m.textures, m.textures_at, kTexels, kTextureLevels, p.layers(), [&](uint32_t l) { return p.texture_bytes(l); });
    levels(m.sprites, m.sprites_at, kSpriteTexels, kSpriteLevels, kSprites, [](uint32_t l) { return Pack::sprite_bytes(l); });
    later([b = m.staging]() mutable { drop(b); });
    m.staging = {};
}

void drop_view(const Seen& v) { later([old = v.view] { vkDestroyImageView(dev.device, old, nullptr); }); }
/// A view of one of the game's textures, kept while no texture was destroyed since
VkImageView view_of(const Texture* t, VkFormat format, VkImageAspectFlags aspect, uint32_t level) {
    std::vector<Seen>& views = st().views;
    const uint64_t gen = texture_destroy_generation();
    std::erase_if(views, [&](const Seen& v) { return v.gen != gen && (drop_view(v), true); });
    for (const Seen& v : views)
        if (v.image == t->image && v.level == level) return v.view;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image = t->image, vc.viewType = VK_IMAGE_VIEW_TYPE_2D, vc.format = format, vc.subresourceRange = {aspect, level, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(dev.device, &vc, nullptr, &view) != VK_SUCCESS) return VK_NULL_HANDLE;
    if (views.size() >= 8) drop_view(views.front()), views.erase(views.begin());
    views.push_back({t->image, level, gen, view});
    return view;
}

/// The layer let go, once the GPU is past it
void drop_layer() {
    State& s = st();
    if (s.layer.image || s.depth.image) later([a = s.layer, b = s.depth]() mutable { drop(a), drop(b); });
    s.layer = {}, s.depth = {};
}

void let_go() {
    State& s = st();
    drop_layer();
    for (const Seen& v : s.views) drop_view(v);
    s.views.clear();
    later([m = s.made]() mutable { destroy(m); });
    s.made = {};
    s.step.store((int)Step::None, std::memory_order_relaxed);
    s.told_map = -2;
    logf("vk: Christmas event: off: what it held is given back");
}
}  // namespace

void tick() {
    State& s = st();
    static int when = -1, day = -1;
    static uint64_t looked = 0;
    const uint64_t now = texture_frame_no();
    if (when != opts.christmas || now - looked > 1800) {   // (the date: twice a minute)
        looked = now;
        const time_t t = time(nullptr);
        tm d{};
        localtime_r(&t, &d);
        const bool is = festive::on(opts.christmas, d.tm_mon + 1, d.tm_mday) && pack().ok();
        if (when != opts.christmas || day != d.tm_mday)
            logf("vk: Christmas event: %s (the console's day is %d-%02d)%s", opts.christmas == ALWAYS ? "always" : opts.christmas == DAYS ? "on Christmas days" : "off", d.tm_mon + 1,
                 d.tm_mday, is ? ": on" : opts.christmas && !pack().ok() ? ": this build has no pack" : "");
        when = opts.christmas, day = d.tm_mday;
        if (is && !wanted()) s.began = std::chrono::steady_clock::now(), s.last = now, s.why = nullptr;
        live.store(is, std::memory_order_relaxed);
    }
    {
        const Pack* p;
        const Map* const m = wanted() && opts.christmas_lights ? map_now(&p) : nullptr;
        s.rides.store(m && m->rider.count ? kRiderNames : nullptr, std::memory_order_relaxed);
    }
    free_dead();
    if (now - s.last <= 600) return;   // (ten seconds: a map with nothing of it gives the layer back, and switched off it gives back all)
    drop_layer();
    if (wanted()) return;
    const Step k = (Step)s.step.load(std::memory_order_acquire);   // (a worker still making it is waited for)
    if (k == Step::Ready || k == Step::Drawn) let_go();
    else if (k == Step::Failed) s.step.store((int)Step::None, std::memory_order_relaxed);
}

void map_is(const char* name) {
    State& s = st();
    std::lock_guard lk(s.map_mu);
    snprintf(s.map, sizeof s.map, "%s", name ? name : "");
}

const Map* map_now(const Pack** of) {
    State& s = st();
    static char last[sizeof s.map];
    static int at = -1;
    {
        std::lock_guard lk(s.map_mu);
        if (std::memcmp(last, s.map, sizeof last)) std::memcpy(last, s.map, sizeof last), at = -2;
    }
    const Pack& p = pack();
    if (at == -2) at = p.find(last);
    if (of) *of = &p;
    return at < 0 ? nullptr : &p.map((uint32_t)at);
}
bool eye(float (&at)[3]) {
    const State& s = st();
    std::copy(std::begin(s.eye), std::end(s.eye), at);
    return s.seen;
}
bool scene_sized(uint32_t width, uint32_t height) {
    const State& s = st();
    return width > height && width * 3u >= s.out_w && width <= s.out_w && height * 3u >= s.out_h && height <= s.out_h;
}

const char* rides() { return st().rides.load(std::memory_order_relaxed); }
void actor_at(uint64_t actor, const char* name, const float pos[3], const float rot[9]) {
    State& s = st();
    const uint64_t now = texture_frame_no();
    if (!std::isfinite(pos[0] + pos[1] + pos[2])) return;
    float as[9], turn[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // (upright where the game has no rotation there)
    std::memcpy(as, rot, sizeof as);
    rotation(as, turn);
    std::lock_guard lk(s.rider_mu);
    State::Rider* to = nullptr;
    for (State::Rider& r : s.rider) {
        if (r.actor == actor) { to = &r; break; }
        if (!to || r.frame < to->frame) to = &r;   // (else the one longest gone)
    }
    to->actor = actor, to->frame = now;
    to->kind = rider_kind(name), std::memcpy(to->pos, pos, sizeof to->pos), std::memcpy(to->rot, turn, sizeof to->rot);
    s.riders_told.store(now, std::memory_order_relaxed);
}

void note_output(uint32_t width, uint32_t height) {
    State& s = st();
    s.out_w = width, s.out_h = height;
}

void note_scene_draw(const Texture* color, uint32_t width, uint32_t height, Texture* depth, uint64_t camera, uint64_t camera_size) {
    State& s = st();
    // (as vk_temporal.cpp's temporal_note_scene_draw takes the scene: a size the picture can come from, the scene's format, the largest of the frame, and a
    // camera block of that very size with a perspective in it. Only those words are read here: the camera itself the GPU reads)
    if (!color || !depth || !camera || camera_size < kMinCamera || !scene_sized(width, height)) return;
    const uint64_t now = texture_frame_no();
    if (s.scene.frame == now && (uint64_t)width * height <= (uint64_t)s.scene.width * s.scene.height) return;
    if (!temporal_scene_format(color->format)) return;
    float size[2], w[4];
    if (!read_for_word(camera + 0x120, size, sizeof size) || size[0] != (float)width || size[1] != (float)height) return;
    if (!read_for_word(camera + 0xa0, w, sizeof w) || w[0] != 0.0f || w[1] != 0.0f || w[2] != -1.0f || w[3] != 0.0f) return;
    s.scene = {camera, now, texture_destroy_generation(), depth, width, height};
    if (float v[12]; read_for_word(camera, v, sizeof v)) {   // (the view, by rows: the eye is minus its last column, turned back. For what goes by where the camera is about)
        for (int i = 0; i < 3; i++) s.eye[i] = -(v[i] * v[3] + v[4 + i] * v[7] + v[8 + i] * v[11]);
        s.seen = std::isfinite(s.eye[0] + s.eye[1] + s.eye[2]);
    }
}

bool draw(VkCommandBuffer cmd, Texture* picture, uint32_t level) {
    if (!wanted() || !picture) return false;
    State& s = st();
    const uint64_t now = texture_frame_no();
    const Scene scene = s.scene;
    s.scene = {};
    if (scene.frame != now || !scene.depth) return false;   // (a film, or the pause screen)
    const Pack& p = pack();
    char name[sizeof s.map];
    {
        std::lock_guard lk(s.map_mu);
        std::memcpy(name, s.map, sizeof name);
    }
    const int at = p.find(name);
    if (at < 0) return s.told_map = -1, false;
    const Map& map = p.map((uint32_t)at);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.began).count();
    {   // (the storms' clock runs while the player plays; what falls follows it over a couple of seconds)
        const auto t = std::chrono::steady_clock::now();
        const float dt = (float)std::clamp(std::chrono::duration<double>(t - s.then).count(), 0.0, 0.25);
        s.then = t, s.played += dt;
        const float want = map.snows ? amount(opts.christmas_snow, s.weather, s.played) : 0.0f;
        s.falls = map.snows ? s.falls + std::clamp(want - s.falls, -dt / 2, dt / 2) : 0.0f;
    }
    const float falls = s.falls;
    const bool hung = opts.christmas_lights && (map.draws.count || map.bulbs.count || map.rider.count);
    if (!s.welcomed) {
        s.welcomed = true;
#ifdef __PROSPERO__
        hos_ps5_notify("Merry Christmas! Trinity's Christmas event is on.\nTurn it off with Christmas event, on the menu's Gameplay tab.");
#endif
    }
    if (falls <= 0.0f && !hung) return false;
    const uint32_t width = std::max(1u, picture->width >> level), height = std::max(1u, picture->height >> level);
    const Texture* depth = scene.depth;
    if (picture->format != kPicture || !(picture->usage & VK_IMAGE_USAGE_STORAGE_BIT) || picture->samples != VK_SAMPLE_COUNT_1_BIT || picture->type != VK_IMAGE_TYPE_2D)
        return not_drawn("the picture is of another kind");
    if (scene.gen != texture_destroy_generation() || !depth->image || !(depth->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) || !(depth->usage & VK_IMAGE_USAGE_SAMPLED_BIT) ||
        depth->samples != VK_SAMPLE_COUNT_1_BIT)
        return not_drawn("the scene's depth can not be read");
    if (!dev.push_descriptor || !vkCmdPushDescriptorSetKHR) return not_drawn("no push descriptors");
    s.last = now;
    switch ((Step)s.step.load(std::memory_order_acquire)) {
    case Step::None:
        s.step.store((int)Step::Asked, std::memory_order_relaxed);
        jobs_push_serial([&s] {
            Made m;
            const bool ok = make(m);
            if (ok) s.made = m;
            else destroy(m);
            s.step.store((int)(ok ? Step::Ready : Step::Failed), std::memory_order_release);
            if (ok) logf("vk: Christmas event: made ready in %.0f ms on a worker: %u textures, %.1f MB in all", s.made.ms, pack().layers(),
                         (pack().geometry_bytes() + pack().bytes(TEXTURES) + pack().bytes(SPRITES)) / 1e6);
            else logf("vk: Christmas event: what it draws with was not made (memory?): it is left out until it is switched off and on");
        }, [&s] { s.step.store((int)Step::Failed, std::memory_order_release); });
        return false;
    case Step::Asked:
    case Step::Failed: return false;
    default: break;
    }
    Made& m = s.made;
    const VkImageView onto = view_of(picture, kPicture, VK_IMAGE_ASPECT_COLOR_BIT, level);
    const VkImageView far = view_of(depth, depth->format, VK_IMAGE_ASPECT_DEPTH_BIT, 0);
    if (!onto || !far) return not_drawn("no view of the picture or of the scene's depth");
    const Size big = layer_size(width, height);
    if (s.layer.width != big.width || s.layer.height != big.height) {
        drop_layer();
        if (!make_image(s.layer, big.width, big.height, kLayer, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 1, 1, VK_IMAGE_ASPECT_COLOR_BIT, true) ||
            !make_image(s.depth, big.width, big.height, kDepth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 1, 1, VK_IMAGE_ASPECT_DEPTH_BIT, true)) {
            drop_layer();
            return not_drawn("no memory for its layer");
        }
    }
    const BufferRef camera = uniform_bind(scene.camera, 0xB0);
    if (!camera || (camera.offset & 3)) return not_drawn("the scene's camera is not where the GPU can read it");

    end_pass(cmd);
    const GprofSpan timed(cmd, "Christmas event");
    static end_times::Clock clock;   // (a test build's: what the layer costs, on this one thread; the snow on the ground is in the game's own passes)
    clock.begin(cmd);
    if ((Step)s.step.load(std::memory_order_relaxed) == Step::Ready) {
        upload(cmd, m);
        s.step.store((int)Step::Drawn, std::memory_order_relaxed);
    }
    texture_transition_layout(cmd, scene.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    scene.depth->last_frame = now;
    scene.depth->last_value = std::max(scene.depth->last_value, vk_retirement_value());
    full_barrier(cmd, "Christmas event: the picture and the scene, written before");
    image_barrier(cmd, s.layer, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    image_barrier(cmd, s.depth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = s.layer.view, ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.imageView = s.depth.view, da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {big.width, big.height}}, ri.layerCount = 1, ri.colorAttachmentCount = 1, ri.pColorAttachments = &ca, ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cmd, &ri);
    const VkViewport viewport{0, (float)big.height, (float)big.width, -(float)big.height, 0.0f, 1.0f};   // (upside down, as the game's own draws are: +y is up)
    const VkRect2D scissor{{0, 0}, {big.width, big.height}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    constexpr VkShaderStageFlags kBoth = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    Push push{};
    push.size[0] = (float)big.width, push.size[1] = (float)big.height;
    push.size[2] = (float)std::min(scene.width, depth->width), push.size[3] = (float)std::min(scene.height, depth->height);
    push.weather[0] = (float)std::fmod(seconds, 7200.0), push.weather[1] = falls, push.weather[2] = (float)kFlakes, push.weather[3] = (float)big.height / 1080.0f;
    push.rooms[0] = map.rooms.count;
    const auto part = [&](Section k, uint32_t first, uint32_t n) {   // (a range of the pack's; an empty one binds a whole piece, which nothing reads)
        return VkDescriptorBufferInfo{m.geometry.buffer, p.offset(k) - p.offset(VERTICES) + (uint64_t)first * kEach[k], std::max<uint64_t>(kSectionAlign, (uint64_t)n * kEach[k])};
    };
    const auto whole = [&](Section k) { return part(k, 0, p.count(k)); };
    const auto points = [&](const VkDescriptorBufferInfo& b) {
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstBinding = 3, w.descriptorCount = 1, w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w.pBufferInfo = &b;
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.layout, 0, 1, &w);
    };
    {
        const VkDescriptorBufferInfo b[7] = {whole(VERTICES), whole(MATERIALS), whole(INSTANCES), whole(BULBS), {m.geometry.buffer, 0, kSectionAlign},
                                             {camera.buffer, camera.offset, 0xB0}, {m.light.buffer, 0, 16}};
        const VkDescriptorImageInfo i[3] = {{m.repeat, m.textures.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {m.clamp, m.sprites.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                            {m.clamp, far, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}};
        const VkDescriptorBufferInfo rooms = map.rooms.count ? part(ROOMS, map.rooms.first, map.rooms.count) : b[4];
        VkWriteDescriptorSet w[10]{};
        for (uint32_t k = 0; k < 10; k++) {
            w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, w[k].dstBinding = k, w[k].descriptorCount = 1;
            w[k].descriptorType = k < 7 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            if (k < 7) w[k].pBufferInfo = k == 4 ? &rooms : &b[k];
            else w[k].pImageInfo = &i[k - 7];
        }
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.layout, 0, 10, w);
    }
    vkCmdPushConstants(cmd, m.layout, kBoth, 0, sizeof push, &push);
    uint32_t props = 0, triangles = 0;
    if (hung && map.draws.count) {   // (the props first: they hide each other, and what comes after is hidden by them)
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe[0]);
        vkCmdBindIndexBuffer(cmd, m.geometry.buffer, p.offset(INDICES) - p.offset(VERTICES), VK_INDEX_TYPE_UINT16);
        for (uint32_t k = 0; k < map.draws.count; k++) {
            const Draw d = p.draw(map.draws.first + k);
            vkCmdDrawIndexed(cmd, d.indices, d.instances, d.first_index, (int32_t)d.base_vertex, d.first_instance);
            props += d.instances, triangles += d.indices / 3 * d.instances;
        }
    }
    if (opts.christmas_lights && map.rider.count) {   // (a Tektite's hat: the pack's row turned and moved with each of them)
        const Draw d = p.draw(map.rider.first);
        const float* const row = reinterpret_cast<const float*>(p.data() + p.offset(INSTANCES) + d.first_instance * kEach[INSTANCES]);
        float rows[std::size(s.rider)][20];
        uint32_t n = 0;
        {
            std::lock_guard lk(s.rider_mu);
            for (const State::Rider& r : s.rider) {   // (one that is gone was not told of while others were)
                if (!r.actor || r.frame + 8 < s.riders_told.load(std::memory_order_relaxed)) continue;
                if (std::hypot(r.pos[0] - s.eye[0], r.pos[1] - s.eye[1], r.pos[2] - s.eye[2]) > 120.0f) continue;
                std::memcpy(rows[n], row, sizeof rows[n]);
                float own[12];
                std::memcpy(own, row, sizeof own);
                if (r.kind != map.rides) rider_row(own, map.rides, r.kind);
                for (int i = 0; i < 3; i++)
                    for (int k = 0; k < 4; k++) rows[n][i * 4 + k] = r.rot[i * 3] * own[k] + r.rot[i * 3 + 1] * own[4 + k] + r.rot[i * 3 + 2] * own[8 + k] + (k == 3 ? r.pos[i] : 0.0f);
                n++;
            }
        }
        const BufferRef at = n ? stream_copy_aligned(rows, n * sizeof rows[0], 256) : BufferRef{};
        if (at) {
            const VkDescriptorBufferInfo b{at.buffer, at.offset, n * sizeof rows[0]}, all = whole(INSTANCES);
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstBinding = 2, w.descriptorCount = 1, w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w.pBufferInfo = &b;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe[0]);
            vkCmdBindIndexBuffer(cmd, m.geometry.buffer, p.offset(INDICES) - p.offset(VERTICES), VK_INDEX_TYPE_UINT16);
            vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.layout, 0, 1, &w);
            vkCmdDrawIndexed(cmd, d.indices, n, d.first_index, (int32_t)d.base_vertex, 0);
            w.pBufferInfo = &all;
            vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.layout, 0, 1, &w);
            if (!s.hats) s.hats = true, logf("vk: Christmas event: hats on %u Tektites of %s", n, map.name);
        }
    }
    if (hung && map.bulbs.count) {
        points(part(CORDS, map.cords.first, map.cords.count));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe[1]);
        vkCmdDraw(cmd, map.cords.count * 6, 1, 0, 0);
        points(part(BULBS, map.bulbs.first, map.bulbs.count));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe[2]);
        vkCmdDraw(cmd, map.bulbs.count * 6, 1, 0, 0);
    }
    if (falls > 0.0f) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe[3]);
        vkCmdDraw(cmd, std::min(kFlakes, (uint32_t)std::ceil(falls * kFlakes)) * 6, 1, 0, 0);
    }
    vkCmdEndRendering(cmd);

    image_barrier(cmd, s.layer, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    full_barrier(cmd, "Christmas event: its layer drawn");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m.over);
    {
        const VkDescriptorImageInfo i[2] = {{VK_NULL_HANDLE, onto, VK_IMAGE_LAYOUT_GENERAL}, {m.clamp, s.layer.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        const VkDescriptorBufferInfo b{m.light.buffer, 0, 16};
        VkWriteDescriptorSet w[3]{};
        for (uint32_t k = 0; k < 3; k++) w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, w[k].dstBinding = k, w[k].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, w[0].pImageInfo = &i[0];
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, w[1].pImageInfo = &i[1];
        w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w[2].pBufferInfo = &b;
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m.over_layout, 0, 3, w);
    }
    const int32_t size[2] = {(int32_t)width, (int32_t)height};
    vkCmdPushConstants(cmd, m.over_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof size, size);
    vkCmdDispatch(cmd, (width + 7) / 8, (height + 7) / 8, 1);
    full_barrier(cmd, "Christmas event: the picture with it");
    clock.end(cmd, falls > 0.0f ? 1 : 0);
    if (std::array<end_times::Sum, 2> took; clock.take(1200, took))
        logf("vk: Christmas event: its layer at %ux%u takes %.2f ms of the GPU's time a frame with snow falling (%u), %.2f without (%u)", big.width, big.height, took[1].mean(), took[1].spans,
             took[0].mean(), took[0].spans);
    descriptors_disturbed();
    s.why = nullptr;
    if (s.told_map != at) {
        s.told_map = at;
        logf("vk: Christmas event: %s: %u props (%u triangles), %u bulbs on %u pieces of cord, %s; drawn at %ux%u over %ux%u, the scene %ux%u", map.name, props, triangles,
             hung ? map.bulbs.count : 0, hung ? map.cords.count : 0, falls > 0.0f ? "snow falls" : map.snows ? "no snow falls: off" : "no snow falls here", big.width, big.height,
             width, height, scene.width, scene.height);
    }
    return true;
}

}  // namespace mkwvk::festive
