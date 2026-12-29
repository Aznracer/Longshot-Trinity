// (Longshot Trinity v0.8.91) RX_VK_FLICKER_LOG=1: finds a part of the picture that is black for one frame, and says what that frame did
// (vk_flicker.cpp)
#pragma once
#include <cstdint>

#include "vk_internal.h"

namespace mkwvk {
extern bool flicker_on;   // (set once, before the first frame is replayed)
void flicker_init();
/// The game's picture of the frame just replayed, in GENERAL, all it wrote done: copied small, looked at when the GPU is past `value`
void flicker_present(VkCommandBuffer cmd, VkImage src, uint32_t w, uint32_t h, uint64_t value, uint64_t frame);
/// (v1.5.0) A picture on its way to the screen (src in GENERAL, all that wrote it done), the game's or one frame generation made: the same looks at what is shown, one after another. Under
/// the present's lock, as its caller is
void flicker_shown(VkCommandBuffer cmd, VkImage src, uint32_t w, uint32_t h, const int crop[4], bool made);
/// (v1.5.0) Another place: its flickers are told anew
void flicker_place();
/// What a frame did that is worth a line if it turns out black somewhere
[[gnu::format(printf, 1, 2)]] void flicker_note(const char* fmt, ...);
}  // namespace mkwvk
