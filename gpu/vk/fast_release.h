// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v0.8.71, PS5) When the console's free memory is about to run out: the textures no present of the last few drew go
// at once, and again every few presents while it lasts (vk_texture.cpp evict_textures). A warp leaves an area drawn until its last
// frame, so the release of what 60 presents did not use found little there, and the game's load took 383 -> 110 MiB in under a second
// (v0.8.69, 4096 textures at 4K: the warps to Lake Hylia and back to the crater). Free of Vulkan: tests/test_ps5_fast_release.py
#pragma once
#include <cstdint>

namespace mkwvk::fast_release {
constexpr uint64_t kPresents = 8;   // (unused this long goes, and as long between two releases: 0.2 s at 40 fps)

/// Whether to: under `line`, and at half of it within the second at the rate it falls (bytes a second; rising counts as 0)
inline bool wanted(uint64_t room, long long fall, uint64_t line) {
    if (!line || room >= line) return false;
    const uint64_t taken = fall > 0 ? (uint64_t)fall : 0;
    return room <= line / 2 || room - line / 2 <= taken;
}
/// The next release's frame: every kPresents while wanted, else every 30 (a release asked for: v0.8.60)
inline bool due(uint64_t frame, uint64_t last, bool fast) {
    return !last || frame - last >= (fast ? kPresents : 30);
}
/// The oldest frame a texture may last have been used at and stay
inline uint64_t since(uint64_t frame, uint64_t quiet_from, bool fast) {
    uint64_t at = frame - 60;
    if (quiet_from > at) at = quiet_from;
    if (fast && frame - kPresents > at) at = frame - kPresents;
    return at;
}
}  // namespace mkwvk::fast_release
