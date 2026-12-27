// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 rimidalv333 (Longshot Oberon 4.5.0, TURBO5 / GB1) and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.5, after Longshot Oberon's barrier_lean.h) RX_VK_BARRIER_LEAN: what a barrier asks of the console's driver. The rules alone, no Vulkan calls:
// tests/test_barrier_lean.py.
//
// The renderer's barriers are memory barriers over everything, ~290 a frame outdoors. PS5_Mesa's RADV (radv_cmd_buffer.c, radv_src_access_flush) turns any write named
// as a barrier's source into RADV_CMD_FLAG_INV_L2: the GPU's whole 4 MB L2 cache written back and thrown away, since a barrier that names no image could be about one
// whose colour and depth caches do not go through L2. So after each of them shaders, descriptors, vertices and textures came from memory again. None of it is needed on
// this GPU: its colour and depth caches do go through L2 (16 slices for 16 render backends, can_skip_buffer_l2_flushes), and should an image that does not be drawn to
// (radv_image_is_pipe_misaligned: small levels), the driver has noted it (rb_noncoherent_dirty) and adds the flush from the destination's side.
//
// So a barrier's source is given no access: the same waits (they come of the stages), the same colour and depth flushes and new shader caches (the destination's side,
// radv_dst_access_flush), and L2 stays. What still writes L2 back and drops it, as before:
//  - the first whole barrier in a command buffer, and the first after a copy, a fill, an update, a marker, queries' results copied or another library's work (a query's
//    own words are the driver's to look after: it does, at the reset, the begin and the copy),
//  - every barrier towards the host (each recording ends with one) and the end of every submission (radv_ps5_completion_words: 0x30c), which make the GPU's results
//    the CPU's,
//  - every barrier in a command buffer that is not the replay's own: frame generation's, the display's.
// 2 (the default on the console): and a barrier with nothing drawn, cleared or copied since the last whole one (one compute pass after another) leaves the colour and
// depth caches alone, which that one left clean. 1: L2 alone. 0: as before
#pragma once
#include <cstdint>

#include <vulkan/vulkan_core.h>

namespace mkwvk::barrier_lean {

/// What was recorded into a command buffer since its last whole barrier (one from every stage with every write)
struct Since {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    bool memory = true;    // memory written by a copy, a fill, an update...: L2 is written back and dropped at the next one
    bool targets = true;   // colour or depth written: their caches are flushed at the next one
};

/// The two command buffers of the recording a thread is at: its own and its uploads'. Any other's barriers are left as they are
struct Slots {
    int mode = 0;
    bool cond = false;        // (conditional rendering is there: its reads are part of every read)
    uint32_t direct = 0;      // (rec::g_direct_work when last looked at: a library's own work)
    Since e[2];
    int64_t n = 0, lean = 0, no_targets = 0;   // (counts: barriers seen, those that kept L2, those that left the colour and depth caches alone too)
    Since* of(VkCommandBuffer cmd) {
        for (Since& s : e)
            if (s.cmd == cmd && cmd) return &s;
        return nullptr;
    }
    void begin(int m, bool conditional, VkCommandBuffer cmd, VkCommandBuffer upload) {   // (a new recording: afresh, whatever its handles held)
        mode = m, cond = conditional;
        e[0] = Since{cmd}, e[1] = Since{upload};
    }
    void note(VkCommandBuffer cmd, bool memory, bool targets) {
        if (!mode) return;
        if (Since* const s = of(cmd)) s->memory |= memory, s->targets |= targets;
    }
    void note_all() { for (Since& s : e) s.memory = s.targets = true; }   // (work recorded by a library, wherever)
};

constexpr VkAccessFlags2 kShaderWrites = VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
constexpr VkAccessFlags2 kTargetReads = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
/// VK_ACCESS_2_MEMORY_READ_BIT without the colour and depth caches' part
constexpr VkAccessFlags2 kReadsButTargets = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT |
                                            VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;

struct Masks {
    VkAccessFlags2 src, dst;
    bool changed;
};

constexpr bool whole(VkPipelineStageFlags2 src_stages, VkAccessFlags2 src) {
    return (src_stages & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT) && (src & VK_ACCESS_2_MEMORY_WRITE_BIT);
}

/// A memory (or buffer) barrier's access masks as this driver should be given them. cond: conditional rendering is on (its reads are part of every read)
constexpr Masks masks(VkAccessFlags2 src, VkPipelineStageFlags2 dst_stages, VkAccessFlags2 dst, int mode, const Since& s, bool cond) {
    const Masks as_is{src, dst, false};
    if (!mode || !src || s.memory) return as_is;
    if ((dst_stages & VK_PIPELINE_STAGE_2_HOST_BIT) || (dst & (VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_HOST_WRITE_BIT))) return as_is;
    if (src & ~(kShaderWrites | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT |
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT))
        return as_is;   // (a copy's, the host's: said on purpose)
    Masks m{VK_ACCESS_2_NONE, dst, true};
    if (mode >= 2 && !s.targets) {   // (nothing of theirs since they were last flushed)
        if (dst & VK_ACCESS_2_MEMORY_READ_BIT)
            m.dst = (dst & ~(VkAccessFlags2)VK_ACCESS_2_MEMORY_READ_BIT) | kReadsButTargets | (cond ? VK_ACCESS_2_CONDITIONAL_RENDERING_READ_BIT_EXT : 0);
        m.dst &= ~kTargetReads;
        return m;
    }
    // (the source's half of the flush, which goes with its access: asked for from the destination's side)
    if (src & (VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT)) m.dst |= VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
    if (src & (VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT)) m.dst |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    return m;
}

/// A dependency with its masks made lean, on the caller's stack
struct Lean {
    static constexpr uint32_t kMost = 4;
    VkDependencyInfo info;
    VkMemoryBarrier2 mem[kMost];
    VkBufferMemoryBarrier2 buf[kMost];
};

/// The dependency to record: d itself, or l made from it. What the barrier settles is noted in the slots
inline const VkDependencyInfo* lean(const VkDependencyInfo* d, VkCommandBuffer cmd, Slots& slots, Lean& l) {
    Since* const at = slots.mode ? slots.of(cmd) : nullptr;
    if (!at) return d;
    Since& s = *at;
    slots.n++;
    bool settles = false, meta = false, changed = false, bare = false;
    for (uint32_t i = 0; i < d->memoryBarrierCount; i++) settles |= whole(d->pMemoryBarriers[i].srcStageMask, d->pMemoryBarriers[i].srcAccessMask);
    // (a layout's change may have the driver clear or expand an image's metadata, with draws or dispatches of its own)
    for (uint32_t i = 0; i < d->imageMemoryBarrierCount; i++) meta |= d->pImageMemoryBarriers[i].oldLayout != d->pImageMemoryBarriers[i].newLayout;
    const uint32_t nm = d->memoryBarrierCount, nb = d->bufferMemoryBarrierCount;
    const VkDependencyInfo* out = d;
    if (nm + nb && nm <= Lean::kMost && nb <= Lean::kMost && !d->pNext) {
        l.info = *d;
        const auto one = [&](auto& b) {
            const Masks m = masks(b.srcAccessMask, b.dstStageMask, b.dstAccessMask, slots.mode, s, slots.cond);
            b.srcAccessMask = m.src, b.dstAccessMask = m.dst, changed |= m.changed, bare |= m.changed && slots.mode >= 2 && !s.targets;
        };
        for (uint32_t i = 0; i < nm; i++) one(l.mem[i] = d->pMemoryBarriers[i]);
        for (uint32_t i = 0; i < nb; i++) one(l.buf[i] = d->pBufferMemoryBarriers[i]);
        l.info.pMemoryBarriers = l.mem, l.info.pBufferMemoryBarriers = l.buf;
        if (changed) out = &l.info;
    }
    slots.lean += changed, slots.no_targets += bare;
    if (settles) s.memory = s.targets = false;
    if (meta) s.targets = true;
    return out;
}

}   // namespace mkwvk::barrier_lean
