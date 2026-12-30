// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) The Christmas event's snow on the ground (vk_snow.h): one descriptor set for every program that has it,
//     0  the snow's block (coat_spirv.h Block): the camera of the draw's scene. Made on the GPU from the game's own block of it, once a frame a camera, a copy
//        for each step a pipeline comes in over
//     1  the shelter map: what is over each square metre around the camera, and the water, as the game's collision has it (snow_shelter.h; cast in the
//        game's physics step, game/oot_snow.c)
//     2  a small tiled noise with its slope, made once
// All of it is made on a worker when the snow is first to lie, and let go ten seconds after it is off.
#include "vk_snow.h"

#include <bit>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>

#include "coat_view.h"
#include "festive_pack.h"
#include "shaders/snow_block_spv.h"
#include "snow_shelter.h"
#include "vk_builtin_spv.h"
#include "vk_draw.h"
#include "vk_festive.h"
#include "vk_jobs.h"
#include "vk_menu.h"
#include "vk_texture.h"
#include "vk_work.h"   // (after the others: its commands go through the recorder, as every other file's, and count for full_barrier)

namespace mkwvk::snow {
std::atomic<bool> live{false};

namespace {
constexpr VkFormat kMapFormat = VK_FORMAT_R16G16B16A16_SFLOAT, kNoiseFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t kNoiseSide = 128, kNoiseCells = 8, kNoiseLevels = 8;
constexpr uint32_t kStride = 256;   // (a block's place: minUniformBufferOffsetAlignment is at most that)
constexpr uint32_t kSlots = 16;     // (cameras: a frame has one or two; a slot is written again once the GPU is past the last recording that read it)
static_assert(coat_view::kFades == kSteps && coat_spirv::kShelterSide == (float)kSide && kNoiseSide >> (kNoiseLevels - 1) == 1);
constexpr float kColour[3] = {0.5395f, 0.6038f, 0.6514f};   // (the mod's #c2ccd3, linear)
constexpr uint64_t kCamera = 0x130;                          // (what is read of a scene's block)

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    VkImageView view = VK_NULL_HANDLE;
};
struct Made {
    Image map, noise;
    VkSampler clamped = VK_NULL_HANDLE, tiled = VK_NULL_HANDLE;
    VkBuffer blocks = VK_NULL_HANDLE;
    VmaAllocation blocks_memory = nullptr;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet sets[kSlots * kSteps]{};
    VkDescriptorSetLayout asks = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline block = VK_NULL_HANDLE;
};
enum class Step { None, Asked, Ready, Failed };

struct State {
    std::mutex layout_mu;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    bool set_tried = false;

    // (the rest is the thread's that replays and presents)
    std::atomic<int> step{(int)Step::None};
    Made made;
    bool noise_in = false, map_in = false;   // (uploaded once: in the shader's layout)
    bool map_new = false;
    std::vector<uint16_t> map;
    float map_corner[3] = {}, corner[3] = {};   // (of `map`; of the one in the image: the blocks name that one)
    struct Camera {
        uint64_t frame = ~0ull, at = 0;
        uint32_t width = 0, height = 0;
    } camera[kSlots];
    uint64_t used[kSlots] = {};   // (when the last recording that reads it is done: vk_retirement_value)
    uint32_t last = 0;            // (the last slot found or made)
    float amount = 0;
    std::chrono::steady_clock::time_point then{};
    double seconds = 0;
    uint64_t lay = 0;             // (the frame it last lay in)
    const void* where = nullptr;  // (the map it lies on: the pack's)
    std::vector<Roof> roofs;
    Field field;
    bool told_known = false;
    double began = 0;
    uint64_t said = 0;            // (the frame of the last line of how it goes)
    uint32_t blocks = 0;
    std::vector<std::pair<uint64_t, Made>> dead;
};
State& st() {
    static State& s = *new State;   // (never destroyed, as the event's)
    return s;
}
std::atomic<bool> looks{false};   // (whether the game's collision is to be looked at)
std::atomic<uint32_t> cast_n{0};
std::atomic<int64_t> cast_ns{0};
Columns& columns() {
    static Columns& c = *new Columns;
    return c;
}

bool make_image(Image& im, VkFormat format, uint32_t side, uint32_t levels) {
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D, ic.format = format, ic.extent = {side, side, 1}, ic.mipLevels = levels, ic.arrayLayers = 1;
    ic.samples = VK_SAMPLE_COUNT_1_BIT, ic.tiling = VK_IMAGE_TILING_OPTIMAL, ic.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!create_image(ic, im.image, im.memory)) return im = {}, false;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image = im.image, vc.viewType = VK_IMAGE_VIEW_TYPE_2D, vc.format = format, vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    return vkCreateImageView(dev.device, &vc, nullptr, &im.view) == VK_SUCCESS || (im.view = VK_NULL_HANDLE, false);
}
void destroy(Made& m) {   // (nothing of it in use any more)
    for (Image* im : {&m.map, &m.noise}) {
        if (im->view) vkDestroyImageView(dev.device, im->view, nullptr);
        if (im->image) destroy_image(im->image, im->memory);
    }
    for (VkSampler s : {m.clamped, m.tiled}) if (s) vkDestroySampler(dev.device, s, nullptr);
    if (m.blocks) destroy_buffer(m.blocks, m.blocks_memory);
    if (m.pool) vkDestroyDescriptorPool(dev.device, m.pool, nullptr);
    if (m.block) vkDestroyPipeline(dev.device, m.block, nullptr);
    if (m.layout) vkDestroyPipelineLayout(dev.device, m.layout, nullptr);
    if (m.asks) vkDestroyDescriptorSetLayout(dev.device, m.asks, nullptr);
    m = {};
}

/// (a worker's) Everything the sets name
bool make(Made& m) {
    const VkDescriptorSetLayout layout = set_layout();
    if (!layout || !dev.push_descriptor || !vkCmdPushDescriptorSetKHR) return false;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter = sc.minFilter = VK_FILTER_LINEAR, sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, sc.maxLod = VK_LOD_CLAMP_NONE;
    if (vkCreateSampler(dev.device, &sc, nullptr, &m.tiled) != VK_SUCCESS) return m.tiled = VK_NULL_HANDLE, false;
    sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev.device, &sc, nullptr, &m.clamped) != VK_SUCCESS) return m.clamped = VK_NULL_HANDLE, false;
    constexpr uint64_t kBytes = (uint64_t)kSlots * kSteps * kStride;
    if (!make_image(m.map, kMapFormat, kSide, 1) || !make_image(m.noise, kNoiseFormat, kNoiseSide, kNoiseLevels) ||
        !create_device_buffer(kBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, m.blocks, m.blocks_memory)) return false;
    constexpr uint32_t kSets = kSlots * kSteps;
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSets}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kSets}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.maxSets = kSets, pc.poolSizeCount = 2, pc.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(dev.device, &pc, nullptr, &m.pool) != VK_SUCCESS) return m.pool = VK_NULL_HANDLE, false;
    const std::vector<VkDescriptorSetLayout> layouts(kSets, layout);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = m.pool, ai.descriptorSetCount = kSets, ai.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(dev.device, &ai, m.sets) != VK_SUCCESS) return false;
    const VkDescriptorImageInfo images[2] = {{m.clamped, m.map.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {m.tiled, m.noise.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    for (uint32_t i = 0; i < kSets; i++) {
        const VkDescriptorBufferInfo block{m.blocks, (uint64_t)i * kStride, sizeof(coat_spirv::Block)};
        VkWriteDescriptorSet w[coat_spirv::kBindings]{};
        for (uint32_t b = 0; b < coat_spirv::kBindings; b++) {
            w[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, w[b].dstSet = m.sets[i], w[b].dstBinding = b, w[b].descriptorCount = 1;
            w[b].descriptorType = b == coat_spirv::kBlock ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        }
        w[coat_spirv::kBlock].pBufferInfo = &block, w[coat_spirv::kShelter].pImageInfo = &images[0], w[coat_spirv::kNoise].pImageInfo = &images[1];
        vkUpdateDescriptorSets(dev.device, coat_spirv::kBindings, w, 0, nullptr);
    }
    VkDescriptorSetLayoutBinding b[3]{};
    for (uint32_t i = 0; i < 3; i++) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, li.bindingCount = 3, li.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev.device, &li, nullptr, &m.asks) != VK_SUCCESS) return m.asks = VK_NULL_HANDLE, false;
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1, pi.pSetLayouts = &m.asks;
    if (vkCreatePipelineLayout(dev.device, &pi, nullptr, &m.layout) != VK_SUCCESS) return m.layout = VK_NULL_HANDLE, false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    const auto code = [&](const uint32_t* words, size_t size) { mi.pCode = words, mi.codeSize = size; };
    code(BUILTIN_SPV_ARGS(SNOW_BLOCK_SPV));
    VkShaderModule module = VK_NULL_HANDLE;
    if (extern_guarded_shader_module(&mi, &module) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    ci.layout = m.layout;
    const bool ok = extern_guarded_compute(VK_NULL_HANDLE, &ci, &m.block) == VK_SUCCESS;
    vkDestroyShaderModule(dev.device, module, nullptr);
    return ok || (m.block = VK_NULL_HANDLE, false);
}

/// Every level of an image from `bytes` (level 0 first, tightly packed), outside a pass. False: the recording's stream has no room now
bool upload(VkCommandBuffer cmd, const Image& im, const void* bytes, uint64_t size, uint32_t side, uint32_t levels, uint32_t texel) {
    const BufferRef src = stream_copy(bytes, size);
    if (!src) return false;
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    // (the frames before read it in their fragment stages: the copy waits for them, and the draws after it for the copy)
    b.srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image, b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1, di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &di);
    VkBufferImageCopy r[kNoiseLevels]{};
    uint64_t at = src.offset;
    for (uint32_t l = 0; l < levels; l++) {
        const uint32_t s = std::max(1u, side >> l);
        r[l].bufferOffset = at, r[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, r[l].imageExtent = {s, s, 1};
        at += (uint64_t)s * s * texel;
    }
    vkCmdCopyBufferToImage(cmd, src.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, r);
    b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &di);
    return true;
}

/// Everything given back, once the GPU is past it
void let_go() {
    State& s = st();
    pipelines_let_go();
    if (const uint64_t after = vk_retirement_value()) s.dead.emplace_back(after, s.made);   // (no value to go by: it stays, as nothing says when it is done with)
    s.made = {};
    s.noise_in = s.map_in = s.map_new = false;
    for (State::Camera& c : s.camera) c = {};
    std::fill(std::begin(s.used), std::end(s.used), 0);
    s.step.store((int)Step::None, std::memory_order_relaxed);
    logf("vk: Christmas event: the snow on the ground is off: what it held is given back");
}
}   // namespace

VkDescriptorSetLayout set_layout() {
    State& s = st();
    std::lock_guard lk(s.layout_mu);
    if (s.set_tried) return s.set;
    s.set_tried = true;
    VkDescriptorSetLayoutBinding b[coat_spirv::kBindings]{};
    for (uint32_t i = 0; i < coat_spirv::kBindings; i++)
        b[i] = {i, i == coat_spirv::kBlock ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = coat_spirv::kBindings, li.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev.device, &li, nullptr, &s.set) != VK_SUCCESS) s.set = VK_NULL_HANDLE;
    return s.set;
}

bool patch(std::vector<uint32_t>& spirv, bool plant, const char** why) {
    std::vector<uint32_t> out;
    if (!coat_spirv::patch(spirv, out, 1, plant ? coat_spirv::plants() : coat_spirv::Look{}, why)) return false;
    spirv.swap(out);
    return true;
}

void tick() {
    State& s = st();
    const auto t = std::chrono::steady_clock::now();
    const double dt = std::clamp(std::chrono::duration<double>(t - s.then).count(), 0.0, 0.25);
    s.then = t, s.seconds += dt;
    if (!s.dead.empty()) {
        const uint64_t done = vk_timeline_completed();
        std::erase_if(s.dead, [&](auto& d) { return done >= d.first && (destroy(d.second), true); });
    }
    const uint64_t frame = texture_frame_no();
    const festive::Pack* pack = nullptr;
    const festive::Map* const map = festive::map_now(&pack);
    const bool lies = festive::wanted() && opts.christmas_ground && map && map->snows;
    if (map != s.where && !lies) s.amount = 0.0f;   // (gone at once with its map)
    looks.store(lies, std::memory_order_relaxed);
    if (!lies && s.amount <= 0.0f) {   // (none, and none about to come)
        if (s.where) s.where = nullptr, s.field.reset(columns());
        live.store(false, std::memory_order_relaxed);
        const Step k = (Step)s.step.load(std::memory_order_acquire);
        if (frame - s.lay > 600 && (k == Step::Ready || k == Step::Failed)) k == Step::Ready ? let_go() : s.step.store((int)Step::None, std::memory_order_relaxed);
        return;
    }
    if (lies && s.where != map) {   // (another map's: whole at once, behind the load's black)
        s.amount = s.where ? 1.0f : 0.0f;
        s.where = map, s.roofs.clear(), s.told_known = false, s.began = s.seconds;
        for (uint32_t i = 0; i < map->rooms.count; i++) {
            float r[12];
            std::memcpy(r, pack->data() + pack->offset(festive::ROOMS) + (map->rooms.first + i) * sizeof r, sizeof r);
            roofs_of(r, s.roofs);
        }
        s.field.reset(columns());
    }
    s.amount = std::clamp(s.amount + (lies ? (float)dt : -(float)dt), 0.0f, 1.0f);   // (the switch: over a second)
    s.lay = frame;
    if (float eye[3]; festive::eye(eye)) {
        s.field.centre(eye);
        s.field.cast(eye, s.seconds, columns());
        if (s.field.square(s.roofs, s.seconds, s.map)) s.map_new = true, std::copy(std::begin(s.field.corner), std::end(s.field.corner), s.map_corner);
        if (s.field.known() && !s.told_known) {
            s.told_known = true;
            logf("vk: Christmas event: the snow on the ground of %s: what is over the %d m around the camera is known after %.1f s (%zu roofs of rooms)", map ? map->name : "?", kSide,
                 s.seconds - s.began, s.roofs.size());
        }
    }
    if (wanted() && frame - s.said >= 600) {   // (every ten seconds: how it goes)
        const uint32_t cast = cast_n.exchange(0);
        const int64_t ns = cast_ns.exchange(0);
        logf("vk: Christmas event: the snow on the ground, at %.1f: %s; its camera's block made %.2f times a frame; %u places looked at from above, %.1f us each", s.amount,
             pipelines_said((double)(frame - s.said)).c_str(), (double)s.blocks / (double)(frame - s.said), cast, 0.001 * (double)ns / std::max(1u, cast));
        s.said = frame, s.blocks = 0;
    }
    switch ((Step)s.step.load(std::memory_order_acquire)) {
    case Step::None:
        s.step.store((int)Step::Asked, std::memory_order_relaxed);
        jobs_push_serial([&s] {
            Made m;
            const bool ok = make(m);
            if (ok) s.made = m;
            else destroy(m), logf("vk: Christmas event: what the snow on the ground is drawn with was not made (memory?): none lies until it is switched off and on");
            s.step.store((int)(ok ? Step::Ready : Step::Failed), std::memory_order_release);
        }, [&s] { s.step.store((int)Step::Failed, std::memory_order_release); });
        break;
    case Step::Ready: live.store(true, std::memory_order_relaxed); break;
    default: break;
    }
}

int slot_of(uint64_t camera, uint32_t width, uint32_t height) {
    State& s = st();
    if (!s.noise_in || !s.map_in) return -1;
    const uint64_t frame = texture_frame_no();
    const auto is = [&](uint32_t i) {
        const State::Camera& c = s.camera[i];
        return c.frame == frame && c.at == camera && c.width == width && c.height == height;
    };
    for (uint32_t back = 0; back < 4; back++)   // (a frame's draws go back and forth between its cameras: the last ones first)
        if (const uint32_t i = (s.last + kSlots - back) % kSlots; is(i)) return (int)i;
    return -1;
}

int slot_make(VkCommandBuffer cmd, uint64_t camera, uint64_t camera_size, uint32_t width, uint32_t height) {
    if (const int there = slot_of(camera, width, height); there >= 0) return there;
    State& s = st();
    if ((Step)s.step.load(std::memory_order_acquire) != Step::Ready || !camera || camera_size < kCamera || (!s.map_in && !s.map_new)) return -1;
    const uint64_t retires = vk_retirement_value();
    const uint32_t i = coat_view::free_slot(s.used, kSlots, s.last, vk_timeline_completed());
    if (!retires || i == kSlots) return -1;
    const BufferRef from = uniform_bind(camera, kCamera);
    if (!from || (from.offset & 3)) return -1;
    end_pass(cmd);   // (from here on copies, barriers and one dispatch: nothing the game's draws have bound is another)
    if (!s.noise_in) {
        const std::vector<uint8_t> texels = coat_view::noise(kNoiseSide, kNoiseCells);
        if (!upload(cmd, s.made.noise, texels.data(), texels.size(), kNoiseSide, kNoiseLevels, 4)) return -1;
        s.noise_in = true;
    }
    if (s.map_new) {
        if (upload(cmd, s.made.map, s.map.data(), s.map.size() * 2, kSide, 1, 8)) {
            s.map_new = false, s.map_in = true;
            std::copy(std::begin(s.map_corner), std::end(s.map_corner), s.corner);
            for (State::Camera& c : s.camera) c = {};   // (the blocks from here on name this map)
        } else if (!s.map_in) {
            return -1;
        }
    }
    const float asked[12] = {(float)width, (float)height, s.amount, (float)kSide, s.corner[0], s.corner[1], s.corner[2], 0, kColour[0], kColour[1], kColour[2], 0};
    const BufferRef params = stream_copy_aligned(asked, sizeof asked, 256);
    if (!params) return -1;
    const VkDescriptorBufferInfo b[3] = {{from.buffer, from.offset, kCamera}, {params.buffer, params.offset, sizeof asked}, {s.made.blocks, (uint64_t)i * kSteps * kStride, kSteps * kStride}};
    VkWriteDescriptorSet w[3]{};
    for (uint32_t k = 0; k < 3; k++)
        w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, w[k].dstBinding = k, w[k].descriptorCount = 1, w[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w[k].pBufferInfo = &b[k];
    full_barrier(cmd, "Christmas event: the scene's camera, written before");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.made.block);
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.made.layout, 0, 3, w);
    vkCmdDispatch(cmd, 1, 1, 1);
    full_barrier(cmd, "Christmas event: the snow's block");
    descriptors_disturbed();
    s.camera[i] = {texture_frame_no(), camera, width, height};
    s.used[i] = std::max(s.used[i], retires), s.last = i, s.blocks++;
    return (int)i;
}

VkDescriptorSet set_of(int slot, int step) {
    State& s = st();
    if (const uint64_t v = vk_retirement_value(); v > s.used[slot]) s.used[slot] = v;
    return s.made.sets[slot * kSteps + std::clamp(step, 0, kSteps - 1)];
}

}   // namespace mkwvk::snow

/// (game/oot_snow.c, Link's update) What the event asks of the game now: 1 places looked at from above, 2 where the actors whose type begins with *type are
extern "C" int rx_snow_wants(const char** type) {
    *type = mkwvk::festive::rides();
    return (mkwvk::snow::looks.load(std::memory_order_relaxed) ? 1 : 0) | (*type ? 2 : 0);
}
extern "C" void rx_snow_actor(uint64_t actor, const char* name, const float pos[3], const float rot[9]) { mkwvk::festive::actor_at(actor, name, pos, rot); }
/// (game/oot_snow.c, the game's stepping thread) How many places are to be looked at from above, and a step's share of them: cast(ctx, column) casts one, x, z,
/// from, to in and the two heights out, for at most `us` microseconds past the first
extern "C" int rx_snow_columns(void) { return (int)mkwvk::snow::columns().left(); }
extern "C" void rx_snow_cast(void (*cast)(void* ctx, float column[6]), void* ctx, int us) {
    static_assert(sizeof(mkwvk::snow::Column) == 24);
    const auto t0 = std::chrono::steady_clock::now(), end = t0 + std::chrono::microseconds(us);
    uint32_t n = 0;
    mkwvk::snow::columns().step([&](mkwvk::snow::Column& c) { cast(ctx, &c.x), n++; }, [&] { return std::chrono::steady_clock::now() >= end; });
    mkwvk::snow::cast_n.fetch_add(n, std::memory_order_relaxed);
    mkwvk::snow::cast_ns.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed);
}
