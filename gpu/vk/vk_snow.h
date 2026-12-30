// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) The Christmas event's snow on the ground, after Longshot PC's coat (its vk_coat.cpp): it lies inside the game's own lit programs
// (coat_spirv.h), so it takes the scene's sun, shadows and lamps, on whatever faces the sky. What such a program reads of the snow is here: a
// descriptor set of its own with the camera's block, the shelter map and a small noise. Which draws take it, and their pipelines: draw_snow.h, of
// vk_draw.cpp. Off, it costs a look at one flag a draw.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "vk_internal.h"

namespace mkwvk::snow {

extern std::atomic<bool> live;   // (it lies somewhere, and what it is drawn with is made)
inline bool wanted() { return live.load(std::memory_order_relaxed); }

/// Once a present, after festive::tick: how much lies, and the share of the shelter map that is looked at now
void tick();
/// The snow into a fragment module, as set 1. False: left as it was (any thread)
bool patch(std::vector<uint32_t>& spirv, bool plant, const char** why);
/// The set's layout, made once (null: it could not be; any thread)
VkDescriptorSetLayout set_layout();
/// The block of a scene's camera in this frame, for a target of this size, as slot: one that is there (-1: none, or something is to be brought up to date first)
int slot_of(uint64_t camera, uint32_t width, uint32_t height);
/// The same made where there is none: outside a pass (it ends the open one), with a dispatch of its own. -1: not now
int slot_make(VkCommandBuffer cmd, uint64_t camera, uint64_t camera_size, uint32_t width, uint32_t height);
/// The set of a slot, at a step (0 to kSteps - 1) of a pipeline that comes in; the recording that binds it is noted
constexpr int kSteps = 8;
VkDescriptorSet set_of(int slot, int step);

/// (vk_draw.cpp, draw_snow.h) The pipelines with the snow in them let go: it is off for good
void pipelines_let_go();
/// (the same) What there is of them, and why some programs take none, in words for the log; frames: since it last said so
std::string pipelines_said(double frames);

}   // namespace mkwvk::snow
