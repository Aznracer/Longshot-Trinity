// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) The Christmas event, after Longshot PC's mod of omgitsgela's (ps5/christmas): falling snow, strings of lights and the props, drawn over
// the picture the gameplay upscale wrote and under the game's HUD (vk_festive.cpp). Off, it costs a look at one flag a draw.
#pragma once

#include <atomic>
#include <cstdint>

#include "vk_internal.h"

namespace mkwvk {
struct Texture;
namespace festive {
struct Map;
class Pack;

extern std::atomic<bool> live;   // (the row and the date, and a pack to draw: looked at each present)
inline bool wanted() { return live.load(std::memory_order_relaxed); }

/// Once a present: whether the event is on now; what it held given back a while after it went off
void tick();
/// The map Link is in, as the game names it (rx_vk_map's)
void map_is(const char* name);
/// That map in the pack, whatever the rows say; null: the event has nothing on it (the replay's thread)
const Map* map_now(const Pack** of);
/// Where the last frame's scene was seen from. False: no scene yet
bool eye(float (&at)[3]);
/// What the types of the actors that something is to ride on this map begin with (null: none), and one of them at its frame's start (game/oot_snow.c, any thread)
const char* rides();
void actor_at(uint64_t actor, const char* name, const float pos[3], const float rot[9]);
/// Whether a target of this size is one the picture can come from
bool scene_sized(uint32_t width, uint32_t height);
/// A draw into the scene's colour and depth, with the vertex stage's camera block: the frame's scene, where it is one
void note_scene_draw(const Texture* color, uint32_t width, uint32_t height, Texture* depth, uint64_t camera, uint64_t camera_size);
/// The picture the gameplay upscale writes: the scene's sizes follow from it
void note_output(uint32_t width, uint32_t height);
/// The event over that picture, just written (level: of the texture's). True: drawn, so the recording's bindings are others now
bool draw(VkCommandBuffer cmd, Texture* picture, uint32_t level);

}  // namespace festive
/// (vk_draw.cpp) A uniform block of the game's as a draw binds it: where the GPU reads it, the stream's updates to it in it
BufferRef uniform_bind(uint64_t addr, uint64_t n);
}  // namespace mkwvk
